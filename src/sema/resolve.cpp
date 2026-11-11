#include "sema/resolve.h"

#include <span>
#include <unordered_map>

#include "sema/lookup.h"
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
    Resolver(Module &module, const ImplTable &impls) : _module(module), _scope(module.scope), _impls(impls) {}

    void run() {
        for (DeclGroup *group : _module.ast.items) {
            if (group->kind == GroupKind::Impl) {
                resolve_impl(*group->impl);

                continue;
            }

            if (group->kind == GroupKind::Trait) {
                resolve_trait(*group->trait);

                continue;
            }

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

    /** Resolve an impl block's signatures and bodies, with `Self` naming its struct (spec 3.1). */
    void resolve_impl(ImplDecl &impl) {
        _self_sym = impl.target.sym;

        for (DeclGroup *item : impl.items) {
            resolve_group(item, false);

            for (Decl *decl : item->decls) {
                if (decl->body != nullptr) {
                    resolve_function_body(decl);
                }
            }
        }

        _self_sym = nullptr;
    }

    /** Resolve a trait's declarations, with `Self` naming the trait's placeholder (spec 3.3). */
    void resolve_trait(TraitDecl &trait) {
        _self_sym = trait.sym;

        for (DeclGroup *item : trait.items) {
            resolve_group(item, false);
        }

        _self_sym = nullptr;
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
        case TypeKind::Results:
            for (Type *element : type->results) {
                resolve_type(element);
            }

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
        // `Self` is the impl's struct, or in a trait the trait itself, which has no C spelling (spec 3.1).
        if (!path.is_qualified() && path.segments[0].name == "Self") {
            path.sym = _self_sym;
            path.c_name = _self_sym != nullptr && _self_sym->kind == SymbolKind::Tag ? "struct " + _self_sym->c_name : "";

            return;
        }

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
     * module binding (spec 2.5). Returns null for unknown unqualified names (assumed to be from C) and after errors.
     */
    Symbol *lookup_file_scope(const NamePath &path) {
        const std::string &first = path.segments[0].name;
        bool binds_module = _scope.module_bindings.count(first) > 0;

        if (!path.is_qualified()) {
            Symbol *sym = lookup_module_level(_module, path.segments);

            if (sym == nullptr && binds_module) {
                error(path.loc(), "'" + first + "' is a module; name one of its declarations as '" + first + "::name'");
            }

            return sym;
        }

        if (!binds_module) {
            error(path.loc(), "unknown module '" + first + "' in '" + path.spelling() + "'; is it imported?");

            return nullptr;
        }

        if (path.segments.size() > 2) {
            report_not_module_level(path);

            return nullptr;
        }

        return lookup_module_level(_module, path.segments);
    }

    /** Report a qualified name with too many segments to be `module::name`. */
    static void report_not_module_level(const NamePath &path) {
        error(path.loc(), "'" + path.spelling() + "' is not a module-level name; qualified names have the form "
                          "'module::name' (spec 2.5)");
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

        if (path.is_qualified() && resolve_impl_path(path)) {
            return;
        }

        Symbol *sym = lookup_file_scope(path);

        if (sym == nullptr) {
            return;
        }

        if (sym->is_type() || sym->kind == SymbolKind::Trait) {
            error(path.loc(), "'" + path.spelling() + "' is a " + (sym->is_type() ? "type" : "trait") + ", not a value");

            return;
        }

        path.sym = sym;
        path.c_name = sym->c_name;
    }

    // ---- impl functions (spec 3.4)

    /**
     * Resolve the impl forms of a qualified value name (spec 3.4): `T::f`, `T::Tr::f` and `Tr::m`, where `T` and `Tr`
     * may be module-qualified and `T` may be `Self`. Returns false for a plain `module::name`, which the caller resolves.
     */
    bool resolve_impl_path(NamePath &path) {
        std::span<const Ident> segments = path.segments;
        bool is_self = segments[0].name == "Self";
        size_t head_length = is_self ? 1 : reference_length(_module, segments);

        if (head_length == segments.size()) {
            return false;
        }

        Symbol *head = is_self ? _self_sym : lookup_module_level(_module, segments.first(head_length));
        std::span<const Ident> rest = segments.subspan(head_length);

        if (head == nullptr) {
            if (head_length == 1) {
                report_unknown_head(path);
            }
        } else if (head->kind == SymbolKind::Trait) {
            resolve_trait_method_path(path, *head, rest);
        } else if (Symbol *type = struct_behind(*head)) {
            resolve_static_path(path, *type, rest);
        } else {
            error(path.loc(), "'" + head->name + "' in '" + path.spelling() + "' is not a struct or trait (spec 3.4)");
        }

        return true;
    }

    /** Explain a qualified name whose first segment is neither a module-level struct or trait nor a module. */
    void report_unknown_head(const NamePath &path) const {
        const std::string &first = path.segments[0].name;

        if (find_local(first) != nullptr) {
            error(path.loc(), "'" + first + "' in '" + path.spelling() + "' is not a struct, trait or module");
        } else {
            error(path.loc(), "unknown module '" + first + "' in '" + path.spelling() + "'; is it imported?");
        }
    }

    /** Resolve `T::f` or `T::Tr::f` to a static function of the struct `type` (spec 3.4). */
    void resolve_static_path(NamePath &path, const Symbol &type, std::span<const Ident> rest) {
        if (rest.size() == 1) {
            resolve_type_function(path, type, rest[0].name);
        } else {
            resolve_trait_function_of_type(path, type, rest);
        }
    }

    /** `T::f`: the static function `name`, inherent first, then exactly one trait impl (spec 3.4). */
    void resolve_type_function(NamePath &path, const Symbol &type, const std::string &name) {
        ImplLookup found = lookup_impl_function(_impls, type, name, _module, ImplFunctionKind::Static);

        switch (found.outcome) {
        case ImplLookup::Outcome::Found:
            bind_function(path, *found.function);
            break;
        case ImplLookup::Outcome::Ambiguous:
            report_ambiguous_static(path, type, name, found.candidates);
            break;
        case ImplLookup::Outcome::NotFound:
            report_no_static_function(path, type, name, found.out_of_scope);
            break;
        }
    }

    /** `T::f` found no static function: explain a method of that name, else report it missing (spec 3.1, 3.5). */
    void report_no_static_function(const NamePath &path, const Symbol &type, const std::string &name,
                                   const Symbol *out_of_scope) const {
        ImplLookup methods = lookup_impl_function(_impls, type, name, _module, ImplFunctionKind::Method);
        const Symbol *method = methods.any();

        if (method != nullptr && trait_declares_static(*method)) {
            report_static_in_trait(path, name, *method->impl->trait);
        } else if (method != nullptr) {
            error(path.loc(), "'" + name + "' is a method of '" + type.name + "', not a static function; call it on a "
                              "value, as in 'x." + name + "()' (spec 3.4)");
        } else {
            const Symbol *hidden = out_of_scope != nullptr ? out_of_scope : methods.out_of_scope;
            std::string hint = hidden != nullptr ? out_of_scope_hint(name, *hidden->impl->module) : "";
            error(path.loc(), "'" + type.name + "' has no static function named '" + name + "'" + hint);
        }
    }

    /** `T::f` where several trait impls in scope define `f` (spec 3.4 step 4). */
    static void report_ambiguous_static(const NamePath &path, const Symbol &type, const std::string &name,
                                        const std::vector<Symbol *> &candidates) {
        std::string traits;
        std::string calls;

        for (const Symbol *candidate : candidates) {
            const std::string &trait = candidate->impl->trait->name;
            traits += (traits.empty() ? "" : ", ") + trait;
            calls += (calls.empty() ? "" : " or ") + ("'" + type.name + "::" + trait + "::" + name + "()'");
        }

        error(path.loc(), "static function '" + name + "' of '" + type.name + "' is defined by more than one trait (" +
                              traits + "); call it as " + calls + " (spec 3.4)");
    }

    /** `T::Tr::f`: the static function `f` of `Tr`'s impl for `type` (spec 3.4). */
    void resolve_trait_function_of_type(NamePath &path, const Symbol &type, std::span<const Ident> rest) {
        size_t trait_length = reference_length(_module, rest);

        if (trait_length + 1 != rest.size()) {
            report_not_module_level(path);

            return;
        }

        const Symbol *trait = lookup_trait(path, rest.first(trait_length));
        const std::string &name = rest.back().name;

        if (trait == nullptr) {
            return;
        }

        const ImplInfo *impl = find_trait_impl(_impls, type, *trait);

        if (impl == nullptr || !impl_in_scope(_module, *impl->module)) {
            std::string hint = impl != nullptr ? out_of_scope_hint(name, *impl->module) : "";
            error(path.loc(), "'" + type.name + "' does not implement trait '" + trait->name + "'" + hint);

            return;
        }

        bind_trait_function(path, *impl, name);
    }

    /** Bind `T::Tr::f` to the static function `name` of `impl`, which this file can see (spec 3.4). */
    static void bind_trait_function(NamePath &path, const ImplInfo &impl, const std::string &name) {
        const Symbol &trait = *impl.trait;
        const Decl *declared = find_trait_function(*trait.trait_def, name);
        auto it = impl.functions.find(name);

        // The trait's declaration decides whether the name exists and is static (spec 3.3); an impl that disagrees
        // fails conformance, which resolution errors would otherwise hide.
        if (declared == nullptr) {
            error(path.loc(), "trait '" + trait.name + "' has no function named '" + name + "'");
        } else if (declared->has_self) {
            error(path.loc(), "'" + name + "' is a method; call it as '" + trait.name + "::" + name + "(p)' (spec 3.4)");
        } else if (it == impl.functions.end()) {
            error(path.loc(), "impl of trait '" + trait.name + "' for '" + impl.type->name + "' is missing '" + name +
                                  "' (spec 3.3)");
        } else if (it->second->decl->has_self) {
            report_static_in_trait(path, name, trait);
        } else {
            bind_function(path, *it->second);
        }
    }

    /** True if `function` is a method in a trait impl whose trait declares it static (spec 3.1, 3.3). */
    static bool trait_declares_static(const Symbol &function) {
        const Symbol *trait = function.impl->trait;

        if (trait == nullptr || !function.decl->has_self) {
            return false;
        }

        const Decl *declared = find_trait_function(*trait->trait_def, function.name);

        return declared != nullptr && !declared->has_self;
    }

    /** `T::f` or `T::Tr::f` names a function the trait declares static but the impl defines as a method. */
    static void report_static_in_trait(const NamePath &path, const std::string &name, const Symbol &trait) {
        error(path.loc(), "'" + name + "' is static in trait '" + trait.name + "' but not in this impl (spec 3.1)");
    }

    /** Look up the trait of `T::Tr::f`; reports at `path` and returns null if it is not one. */
    const Symbol *lookup_trait(const NamePath &path, std::span<const Ident> reference) const {
        Symbol *sym = lookup_module_level(_module, reference);
        std::string spelling = reference.size() == 1 ? reference[0].name : reference[0].name + "::" + reference[1].name;

        if (sym == nullptr) {
            if (reference.size() == 1) {
                error(path.loc(), "unknown trait '" + spelling + "'");
            }

            return nullptr;
        }

        if (sym->kind != SymbolKind::Trait) {
            error(path.loc(), "'" + spelling + "' is not a trait");

            return nullptr;
        }

        return sym;
    }

    /** `Tr::m`: check that the trait declares method `m`; the type checker picks the impl from the receiver. */
    static void resolve_trait_method_path(NamePath &path, Symbol &trait, std::span<const Ident> rest) {
        if (rest.size() != 1) {
            report_not_module_level(path);

            return;
        }

        const std::string &name = rest[0].name;
        const Decl *function = find_trait_function(*trait.trait_def, name);

        if (function == nullptr) {
            error(path.loc(), "trait '" + trait.name + "' has no function named '" + name + "'");
        } else if (!function->has_self) {
            error(path.loc(), "'" + name + "' is a static function of trait '" + trait.name + "'; call it through a "
                              "type, as in 'T::" + trait.name + "::" + name + "()' (spec 3.4)");
        } else {
            path.sym = &trait;
        }
    }

    /** Make `path` name impl function `function`. */
    static void bind_function(NamePath &path, Symbol &function) {
        path.sym = &function;
        path.c_name = function.c_name;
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

        // A destructuring declaration's call runs before its names exist (spec 6.3), so it is resolved first.
        for (DeclGroup *element : stmt->elements) {
            if (element != nullptr) {
                resolve_group(element, true);
            }
        }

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
    const ImplTable &_impls;

    /** Inside an impl, its struct; inside a trait, the trait; what `Self` names (spec 3.1). Null elsewhere. */
    Symbol *_self_sym = nullptr;

    std::vector<std::unordered_map<std::string, Local>> _locals;
    int _function_depth = 0;
};

} // namespace

bool resolve_names(Program &program) {
    int errors_before = error_count();

    for (const auto &module : program.modules) {
        Resolver(*module, program.impls).run();
    }

    return error_count() == errors_before;
}

} // namespace cove
