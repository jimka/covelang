#include "sema/resolve.h"

#include <unordered_map>

#include "support/diag.h"

namespace cove {

namespace {

/** A block-scope name. Locals are never mangled; `spelling` is how a local type is written in C. */
struct Local {
    bool is_type = false;
    std::string spelling;
    LocalRef ref;
};

/** Resolves the names of one module. */
class Resolver {
public:
    explicit Resolver(Module &module) : _module(module), _scope(module.scope) {}

    void run() {
        for (DeclGroup *group : _module.ast.items) {
            resolve_group(group, false);

            for (Decl *decl : group->decls) {
                if (decl->body != nullptr) {
                    resolve_function_body(decl);
                }
            }
        }
    }

private:
    // ---- declarations

    /**
     * Resolve one declaration group's specifiers, declarators and initializers.
     *
     * @param declares_locals - declare the declared names in the current block scope (block-level groups).
     */
    void resolve_group(DeclGroup *group, bool declares_locals) {
        if (group->kind == GroupKind::StaticAssert) {
            resolve_expr(group->assert_cond);

            return;
        }

        if (group->kind == GroupKind::Directive) {
            return;
        }

        resolve_base(group->base);
        resolve_type(group->align_type);
        resolve_expr(group->align_expr);

        for (Decl *decl : group->decls) {
            resolve_derived(decl->type);
            resolve_expr(decl->bit_width);

            if (declares_locals) {
                bool is_typedef = (group->storage & STORAGE_TYPEDEF) != 0;
                declare_local(decl->name, is_typedef, decl->name.name, LocalRef{.decl = decl});
            }

            resolve_initializer(decl->init);
        }
    }

    void resolve_function_body(Decl *function) {
        _function_depth++;
        push_scope();

        for (Param &param : function->type->params) {
            if (!param.name.name.empty()) {
                declare_local(param.name, false, param.name.name, LocalRef{.param = &param});
            }
        }

        resolve_stmt(function->body);
        pop_scope();
        _function_depth--;
    }

    // ---- types

    /** Resolve a complete type: its derived layers and its base. */
    void resolve_type(Type *type) {
        if (type == nullptr) {
            return;
        }

        resolve_derived(type);

        while (is_derived(type->kind)) {
            type = type->base;
        }

        resolve_base(type);
    }

    /** Resolve only the layers a declarator added (pointers, arrays, functions), stopping at the shared base. */
    void resolve_derived(Type *type) {
        while (type != nullptr && is_derived(type->kind)) {
            if (type->kind == TypeKind::Array) {
                resolve_expr(type->array_size);
            } else if (type->kind == TypeKind::Function) {
                resolve_params(type);
            }

            type = type->base;
        }
    }

    /** Parameters are in scope for the parameters after them, as in `int n, int a[n]`. */
    void resolve_params(Type *function) {
        push_scope();

        for (Param &param : function->params) {
            resolve_type(param.type);

            if (!param.name.name.empty()) {
                declare_local(param.name, false, param.name.name, LocalRef{.param = &param});
            }
        }

        pop_scope();
    }

    void resolve_base(Type *type) {
        switch (type->kind) {
        case TypeKind::Builtin:
            resolve_expr(type->bitint_width);
            break;
        case TypeKind::Named:
            resolve_type_name(type->name);
            break;
        case TypeKind::Tag:
            resolve_tag(type->tag);
            break;
        case TypeKind::Typeof:
            resolve_expr(type->typeof_expr);
            resolve_type(type->typeof_type);
            break;
        case TypeKind::AtomicSpecifier:
            resolve_type(type->base);
            break;
        case TypeKind::Inferred:
        case TypeKind::Pointer:
        case TypeKind::Array:
        case TypeKind::Function:
            break;
        }
    }

    /** Resolve a type name used without a keyword: a typedef, or a struct tag used as a type name (spec 7.1). */
    void resolve_type_name(NamePath &path) {
        if (!path.is_qualified()) {
            if (const Local *local = find_local(path.segments[0].name)) {
                if (!local->is_type) {
                    error(path.loc(), "'" + path.spelling() + "' is not a type");
                }

                path.c_name = local->spelling;
                path.local = local->ref;

                return;
            }
        }

        Symbol *sym = lookup_file_scope(path);

        if (sym == nullptr) {
            return;
        }

        if (!sym->is_type()) {
            error(path.loc(), "'" + path.spelling() + "' is not a type");

            return;
        }

        path.sym = sym;
        path.c_name = sym->kind == SymbolKind::Tag ? std::string(tag_keyword(sym->tag_kind)) + " " + sym->c_name : sym->c_name;
    }

    void resolve_tag(TagDecl *tag) {
        bool local_definition = _function_depth > 0 && tag->has_body;

        if (tag->has_name() && local_definition) {
            const Ident &name = tag->name.segments[0];
            declare_local(name, true, std::string(tag_keyword(tag->kind)) + " " + name.name, LocalRef{.tag = tag});
        } else if (tag->has_name()) {
            resolve_tag_reference(tag);
        }

        for (DeclGroup *member : tag->members) {
            resolve_group(member, false);
        }

        for (Enumerator &enumerator : tag->enumerators) {
            resolve_expr(enumerator.value);

            if (_function_depth > 0) {
                declare_local(enumerator.name, false, enumerator.name.name, LocalRef{.enumerator = &enumerator});
            }
        }
    }

    /** Resolve `struct X`: a local tag, a module-level tag, or (unresolved) a tag from C. */
    void resolve_tag_reference(TagDecl *tag) {
        NamePath &path = tag->name;

        if (!path.is_qualified()) {
            if (const Local *local = find_local(path.segments[0].name)) {
                path.local = local->ref;

                return;
            }
        }

        Symbol *sym = lookup_file_scope(path);

        if (sym == nullptr) {
            return;
        }

        if (sym->kind != SymbolKind::Tag || sym->tag_kind != tag->kind) {
            error(path.loc(), "'" + path.spelling() + "' is not a " + std::string(tag_keyword(tag->kind)));

            return;
        }

        path.sym = sym;
        path.c_name = sym->c_name;
    }

    // ---- name lookup

    /**
     * Look up a name at file scope: the module's own symbols, then selective imports, or `module::name` through a
     * module binding. Returns null for unknown unqualified names (assumed to be from C) and after errors.
     */
    Symbol *lookup_file_scope(const NamePath &path) {
        if (path.is_qualified()) {
            return lookup_qualified(path);
        }

        const std::string &name = path.segments[0].name;

        if (Symbol *own = _scope.find_own(name)) {
            return own;
        }

        if (auto it = _scope.imported.find(name); it != _scope.imported.end()) {
            return it->second;
        }

        if (_scope.module_bindings.count(name) > 0) {
            error(path.loc(), "'" + name + "' is a module; name one of its declarations as '" + name + "::name'");
        }

        return nullptr;
    }

    Symbol *lookup_qualified(const NamePath &path) {
        const std::string &first = path.segments[0].name;
        auto binding = _scope.module_bindings.find(first);

        if (binding == _scope.module_bindings.end() || path.segments.size() > 2) {
            report_unresolvable_qualified(path);

            return nullptr;
        }

        Module &target = *binding->second;
        const Ident &member = path.segments[1];
        Symbol *sym = target.scope.find_own(member.name);

        if (sym == nullptr) {
            error(member.loc, "module '" + target.name + "' has no declaration named '" + member.name + "'");

            return nullptr;
        }

        if (sym->is_static) {
            error(member.loc, "'" + member.name + "' is static in module '" + target.name + "'");

            return nullptr;
        }

        return sym;
    }

    /** Explain why a qualified name cannot resolve: impl-related forms are not implemented yet, others are unknown. */
    void report_unresolvable_qualified(const NamePath &path) {
        const std::string &first = path.segments[0].name;

        // `geo::Vec2::new` (a bound module plus two segments) and `Vec2::new` (a type head) both name impl functions.
        bool names_impl_function = _scope.module_bindings.count(first) > 0 ? path.segments.size() > 2
                                                                           : names_type_at_file_scope(first);

        if (names_impl_function) {
            error(path.loc(), "'" + path.spelling() + "' names an impl function, but impl blocks are not implemented "
                              "yet (spec 3.4)");
        } else {
            error(path.loc(), "unknown module '" + path.segments[0].name + "' in '" + path.spelling() +
                                  "'; is it imported?");
        }
    }

    bool names_type_at_file_scope(const std::string &name) const {
        if (const Local *local = find_local(name)) {
            return local->is_type;
        }

        const Symbol *own = _scope.find_own(name);
        auto imported = _scope.imported.find(name);

        return (own != nullptr && own->is_type()) || (imported != _scope.imported.end() && imported->second->is_type());
    }

    void resolve_value_name(NamePath &path) {
        if (!path.is_qualified()) {
            if (const Local *local = find_local(path.segments[0].name)) {
                if (local->is_type) {
                    error(path.loc(), "'" + path.spelling() + "' is a type, not a value");
                }

                path.local = local->ref;

                return;
            }
        }

        Symbol *sym = lookup_file_scope(path);

        if (sym == nullptr) {
            return;
        }

        if (sym->is_type()) {
            error(path.loc(), "'" + path.spelling() + "' is a type, not a value");

            return;
        }

        path.sym = sym;
        path.c_name = sym->c_name;
    }

    // ---- scopes

    void push_scope() {
        _locals.emplace_back();
    }

    void pop_scope() {
        _locals.pop_back();
    }

    /** Declare a block-scope name. Shadowing a module name is an error (spec 2.5). */
    void declare_local(const Ident &name, bool is_type, std::string spelling, LocalRef ref) {
        if (name.name.empty() || _locals.empty()) {
            return;
        }

        if (_scope.module_bindings.count(name.name) > 0) {
            error(name.loc, "'" + name.name + "' shadows the module name '" + name.name + "' (spec 2.5)");
        }

        _locals.back()[name.name] = Local{is_type, std::move(spelling), ref};
    }

    const Local *find_local(const std::string &name) const {
        for (auto scope = _locals.rbegin(); scope != _locals.rend(); ++scope) {
            if (auto it = scope->find(name); it != scope->end()) {
                return &it->second;
            }
        }

        return nullptr;
    }

    // ---- expressions and statements

    void resolve_expr(Expr *expr) {
        if (expr == nullptr) {
            return;
        }

        if (expr->kind == ExprKind::Name) {
            resolve_value_name(expr->name);

            return;
        }

        resolve_type(expr->type);
        resolve_initializer(expr->init);
        resolve_expr(expr->cond);
        resolve_expr(expr->lhs);

        // The right operand of `.` and `->` is a member name, kept in expr->member; it needs no resolution here.
        resolve_expr(expr->rhs);

        for (Expr *arg : expr->args) {
            resolve_expr(arg);
        }

        for (GenericAssoc &assoc : expr->assocs) {
            resolve_type(assoc.type);
            resolve_expr(assoc.expr);
        }
    }

    void resolve_initializer(Initializer *init) {
        if (init == nullptr) {
            return;
        }

        resolve_expr(init->expr);

        for (InitItem &item : init->items) {
            for (Designator &designator : item.designators) {
                resolve_expr(designator.index);
            }

            resolve_initializer(item.value);
        }
    }

    void resolve_stmt(Stmt *stmt) {
        if (stmt == nullptr) {
            return;
        }

        bool scoped = stmt->kind == StmtKind::Compound || stmt->kind == StmtKind::For;

        if (scoped) {
            push_scope();
        }

        if (stmt->decl != nullptr) {
            resolve_group(stmt->decl, true);
        }

        resolve_stmt(stmt->init);
        resolve_expr(stmt->expr);
        resolve_expr(stmt->inc);

        for (Stmt *item : stmt->items) {
            resolve_stmt(item);
        }

        resolve_stmt(stmt->body);
        resolve_stmt(stmt->else_body);

        if (scoped) {
            pop_scope();
        }
    }

    Module &_module;
    ModuleScope &_scope;
    std::vector<std::unordered_map<std::string, Local>> _locals;
    int _function_depth = 0;
};

} // namespace

bool resolve_names(Program &program) {
    int errors_before = error_count();

    for (const auto &module : program.modules) {
        Resolver(*module).run();
    }

    return error_count() == errors_before;
}

} // namespace cove
