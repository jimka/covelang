// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/definition_order.h"

#include <algorithm>
#include <functional>
#include <unordered_map>
#include <utility>

#include "program.h"
#include "support/diag.h"

namespace cove {

namespace {

/** The error for `name`, whose declaration is met again while the declarations it names are ordered (spec 7.4). */
std::string cycle_message(const std::string &name) {
    return "'" + name + "' cannot be declared: Cove cannot order it before the declarations its type or initializer "
           "names (spec 7.4)";
}

/**
 * True if a `static` variable of this type cannot be declared before its definition: an unsized array, a type that
 * defines a struct, union or enum, which the checker rejects for a declaration a header prints (spec 7.4), or an
 * inferred type, which C23 gives only a definition (6.7.10).
 */
bool has_unrepeatable_type(const Type *type) {
    while (is_derived(type->kind)) {
        if (type->kind == TypeKind::Array && type->array_size == nullptr) {
            return true;
        }

        type = type->base;
    }

    return (type->kind == TypeKind::Tag && type->tag->has_body) || type->kind == TypeKind::Inferred;
}

/**
 * Orders the definitions of the types headers, type definitions and the constants that need nothing else, so each one
 * follows every definition it needs complete or defined.
 *
 * Struct and union tags are all forward-declared first, and so are the typedefs that name a struct or union as itself
 * or through pointers, and the typedefs of such typedefs (ahead_depth), so a definition only depends on what it uses by
 * value: a member of struct type, an array of one, a typedef name, an enum constant in an array size, or a constexpr
 * object in an expression, an initializer's designators included. Uses through pointers and in function types need no
 * ordering but for an enum, which cannot be forward-declared. A use of such a typedef through a pointer, or by value
 * where its own declarator is a pointer, needs no ordering either.
 */
class TypeOrder {
public:
    explicit TypeOrder(Program &program) : _program(program), _types(program.types) {}

    /**
     * The type definitions of every module, in build order, each after the definitions it needs complete, then the
     * instances of generic structs (Copies::instances).
     */
    std::vector<TypeDefinition> compute() {
        for (const auto &module : _program.modules) {
            for (const DeclGroup *group : module->ast.items) {
                _module_of.emplace(group, module.get());
            }
        }

        for (const std::vector<Module *> &component : _program.build_order) {
            for (const Module *module : component) {
                for (const DeclGroup *group : module->ast.items) {
                    if (in_types_header(group)) {
                        visit(group);
                    }
                }
            }
        }

        for (TagInfo *instance : _program.copies.instances) {
            visit_instance(instance);
        }

        return std::move(_order);
    }

private:
    enum class State : uint8_t {
        Unvisited,
        Visiting,
        Done,
    };

    void visit(const DeclGroup *group) {
        if (!enter(group, group->loc, defined_constant(*group))) {
            return;
        }

        std::vector<const Symbol *> deps;
        collect_group_deps(group, deps);
        report_self_containment(group, deps);
        visit_deps(group, deps);

        _path.pop_back();
        _state[group] = State::Done;
        _order.push_back({group, nullptr, _module_of.at(group)});
    }

    /**
     * Start visiting a group or an instance at `loc`, which defines `constant`, a file-scope constexpr object, or null;
     * false if it is done, or being visited, a cycle: through a constant, reported at the first one on the path from
     * the definition met again, else of definitions that hold each other by value, or need each other complete where
     * an expression makes an edge of it (_held).
     */
    bool enter(const void *definition, const Loc &loc, const Symbol *constant = nullptr) {
        State &state = _state[definition];

        if (state == State::Visiting) {
            auto met = std::ranges::find(_path, definition, &Visiting::first);
            auto through = std::find_if(met, _path.end(), [](const Visiting &entry) { return entry.second != nullptr; });
            bool named = through != _path.end();
            bool held = true;

            for (auto entry = met; entry != _path.end(); entry++) {
                const void *next = entry + 1 == _path.end() ? definition : (entry + 1)->first;
                held = held && std::ranges::count(_held, Edge(entry->first, next)) != 0;
            }

            std::string words = held ? "contain each other by value" : "need each other complete";
            error(named ? through->second->decl->group->loc : loc,
                  named ? cycle_message(through->second->name) : "type definitions " + words);
        }

        bool unvisited = state == State::Unvisited;

        if (unvisited) {
            state = State::Visiting;
            _path.emplace_back(definition, constant);
        }

        return unvisited;
    }

    /** Visit the definitions `group` or an instance needs complete: the `deps` symbols and the instances collected. */
    void visit_deps(const DeclGroup *group, const std::vector<const Symbol *> &deps) {
        std::vector<TagInfo *> instances = std::move(_instance_deps);
        _instance_deps.clear();

        for (const Symbol *dep : deps) {
            if (dep->type_group != group && in_types_header(dep->type_group)) {
                visit(dep->type_group);
            }
        }

        for (TagInfo *instance : instances) {
            visit_instance(instance);
        }
    }

    /**
     * Visit an instance of a generic struct. What it needs complete comes from the generic's members, walked with the
     * instance's arguments bound (typedefs, enum constants and instances, in array sizes too), and from its fields with
     * the arguments put in (tags and instances by value).
     */
    void visit_instance(TagInfo *instance) {
        // One that find_copies left out, after an error, has no definition.
        if (!_program.copies.defined.contains(instance) || !enter(instance, instance->def->loc)) {
            return;
        }

        std::vector<const Symbol *> deps;
        _instance = instance;
        _substitution = bind_type_params(instance->def->type_params, instance->type_args);
        collect_tag_deps(instance->def, false, deps);
        _instance = nullptr;
        _substitution.clear();
        const std::vector<Field> *fields = _types.instance_fields(*instance);

        for (size_t i = 0; fields != nullptr && i < fields->size(); i++) {
            add_value_deps((*fields)[i].type, deps);
        }

        visit_deps(nullptr, deps);
        _path.pop_back();
        _state[instance] = State::Done;
        _order.push_back({nullptr, instance});
    }

    /**
     * Add what `type` needs of its user's place: the tag or instance it holds by value, through arrays, complete, and
     * each enum it names, also through pointers and in function types, as add_named_dep does for a type as written. A
     * tag is given by its symbol, or by the typedef that declares it without a name (TagDecl::typedef_sym).
     */
    void add_value_deps(const SemType *type, std::vector<const Symbol *> &deps, bool through_pointer = false) {
        bool indirect = type->kind == SemKind::Pointer || type->kind == SemKind::Function;

        if (indirect || type->kind == SemKind::Array) {
            add_value_deps(type->base, deps, through_pointer || indirect);

            for (const SemType *param : type->params) {
                add_value_deps(param, deps, true);
            }

            return;
        }

        if (type->kind != SemKind::Tag || (through_pointer && type->tag->kind != TagKind::Enum)) {
            return;
        }

        const TagDecl *def = type->tag->def;
        const Symbol *sym = type->tag->sym != nullptr ? type->tag->sym : def != nullptr ? def->typedef_sym : nullptr;

        if (!type->tag->type_args.empty()) {
            _instance_deps.push_back(type->tag);
            note_held(type->tag);
        } else if (sym != nullptr && sym->type_group != nullptr) {
            deps.push_back(sym);

            if (!through_pointer) {
                note_held(sym->type_group);
            }
        }
    }

    /** Note that the definition being visited holds `dep`, a group or an instance, by value, outside an expression. */
    void note_held(const void *dep) {
        if (!_in_expression) {
            _held.emplace_back(_path.back().first, dep);
        }
    }

    /**
     * Report a struct or union that has itself as a by-value member, or needs itself complete in an expression, a cycle
     * of one definition, named by its tag or by the typedef that declares it.
     */
    void report_self_containment(const DeclGroup *group, const std::vector<const Symbol *> &deps) {
        for (const Symbol *dep : deps) {
            bool is_record_tag = dep->kind == SymbolKind::Tag && dep->tag_kind != TagKind::Enum;

            if ((is_record_tag || ahead_depth(*dep) >= 0) && dep->type_group == group) {
                std::string keyword = is_record_tag ? std::string(tag_keyword(dep->tag_kind)) + " " : "";
                bool held = std::ranges::count(_held, Edge(group, group)) != 0;
                std::string words = held ? "' contains itself by value" : "' needs itself complete";
                error(group->loc, "'" + keyword + dep->name + words);

                return;
            }
        }
    }

    void collect_group_deps(const DeclGroup *group, std::vector<const Symbol *> &deps) {
        if (group->kind == GroupKind::StaticAssert) {
            collect_expr_deps(group->assert_cond, deps);

            return;
        }

        if (group->kind != GroupKind::Declarations) {
            return;
        }

        // The declarator's type ends in the group's base, so the base counts by value only where the declarator uses it
        // so. With no declarator (a tag definition) the base is collected alone.
        if (group->decl == nullptr) {
            collect_type_deps(group->base, false, deps);
        }

        bool outer = std::exchange(_in_expression, true);  // `alignas(T)` is `alignas(alignof(T))`, which holds no T
        collect_type_deps(group->align_type, false, deps);
        _in_expression = outer;
        collect_expr_deps(group->align_expr, deps);

        if (const Decl *decl = group->decl; decl != nullptr) {
            collect_type_deps(decl->type, false, deps);
            collect_expr_deps(decl->bit_width, deps);
            collect_init_deps(decl->init, deps);
        }
    }

    void collect_type_deps(const Type *type, bool through_pointer, std::vector<const Symbol *> &deps) {
        if (type == nullptr) {
            return;
        }

        switch (type->kind) {
        case TypeKind::Builtin:
            collect_expr_deps(type->bitint_width, deps);
            break;
        case TypeKind::Named:
            add_named_dep(type->name.to.sym(), through_pointer, deps);
            note_instance(type->name, through_pointer);
            add_checked_deps(!through_pointer && type->name.to.type_param() != nullptr
                                 ? _types.type_param(*type->name.to.type_param())
                                 : nullptr,
                             deps);
            break;
        case TypeKind::Tag:
            collect_tag_deps(type->tag, through_pointer, deps);
            break;
        case TypeKind::Typeof:
            collect_expr_deps(type->rare->typeof_expr, deps);
            collect_type_deps(type->rare->typeof_type, through_pointer, deps);
            add_checked_deps(through_pointer || type->rare->typeof_expr == nullptr ? nullptr
                                                                                  : type->rare->typeof_expr->sem,
                             deps);
            break;
        case TypeKind::AtomicSpecifier:
            collect_type_deps(type->base, through_pointer, deps);
            break;
        case TypeKind::Macro:  // a C type, which the module's headers define (spec 2.4)
            break;
        case TypeKind::Pointer:
            collect_type_deps(type->base, true, deps);
            break;
        case TypeKind::Array:
            collect_expr_deps(type->array_size, deps);
            collect_type_deps(type->base, through_pointer, deps);
            break;
        case TypeKind::Function:
            collect_type_deps(type->base, true, deps);

            for (const Param &param : type->params) {
                collect_type_deps(param.type, true, deps);
            }

            break;
        case TypeKind::Inferred:
        case TypeKind::Results:  // only a function's return type, never in a type definition
            break;
        }
    }

    /** Need the instance of a generic struct that `path` names complete unless behind a pointer. */
    void note_instance(const NamePath &path, bool through_pointer) {
        if (through_pointer || path.type_arg_types.empty() || path.to.sym() == nullptr ||
            path.to.sym()->kind != SymbolKind::Tag) {
            return;
        }

        TagInfo &instance =
            _types.instance_tag(*path.to.sym(), _types.substitute_all(path.type_arg_types, _substitution));
        _instance_deps.push_back(&instance);
        note_held(&instance);
    }

    /**
     * A typedef name needs its typedef first, unless its types header declares it ahead (ahead_depth), when it needs
     * its definition only where it is used by value and its own declarator is not a pointer; a tag needs its
     * definition only when used by value; an enum always.
     */
    void add_named_dep(const Symbol *sym, bool through_pointer, std::vector<const Symbol *> &deps) {
        if (sym == nullptr) {
            return;
        }

        bool ahead = ahead_depth(*sym) >= 0;
        bool by_value = !through_pointer && !(ahead && sym->decl->type->kind == TypeKind::Pointer);
        bool needs_complete =
            by_value || (sym->kind == SymbolKind::Typedef && !ahead) || sym->tag_kind == TagKind::Enum;

        if (needs_complete) {
            deps.push_back(sym);
        }

        if (by_value) {
            note_held(sym->type_group);
        }
    }

    void collect_tag_deps(const TagDecl *tag, bool through_pointer, std::vector<const Symbol *> &deps) {
        if (!tag->has_body) {
            add_named_dep(tag->name.to.sym(), through_pointer, deps);

            return;
        }

        for (const DeclGroup *member : tag->members) {
            collect_group_deps(member, deps);
        }

        for (const Enumerator &enumerator : tag->enumerators) {
            collect_expr_deps(enumerator.value, deps);
        }

        collect_type_deps(tag->enum_base, false, deps);
    }

    /**
     * Add the struct or union C needs complete where `expr` reads one, by its checked type, which its spelled types may
     * name only through a pointer: the one whose member it names through any pointers, `((Person *)nullptr)->name`,
     * the one `sizeof` measures, `sizeof(*p)`, the element a subscript reads and the one a pointer that `+` or `-`
     * moves points to (C23 6.5.2.1, 6.5.2.3, 6.5.3.4, 6.5.6); `typeof` by value adds its own (collect_type_deps).
     */
    void collect_value_deps(const Expr &expr, std::vector<const Symbol *> &deps) {
        const SemType *object = expr.kind == ExprKind::Member ? expr.lhs->sem : nullptr;

        while (object != nullptr && object->kind == SemKind::Pointer) {
            object = object->base;
        }

        add_checked_deps(object, deps);
        add_checked_deps(expr.kind == ExprKind::SizeofExpr ? expr.lhs->sem : nullptr, deps);
        add_checked_deps(expr.kind == ExprKind::Index ? expr.sem : nullptr, deps);
        bool additive = expr.kind == ExprKind::Binary && (expr.op == "+" || expr.op == "-");

        for (const Expr *operand : {expr.lhs, expr.rhs}) {
            bool pointer = additive && operand->sem != nullptr && operand->sem->kind == SemKind::Pointer;
            add_checked_deps(pointer ? operand->sem->base : nullptr, deps);
        }
    }

    /** Add what `type`, a checked type or null, needs, an instance's arguments put in (add_value_deps). */
    void add_checked_deps(const SemType *type, std::vector<const Symbol *> &deps) {
        if (type != nullptr) {
            add_value_deps(_types.substitute(type, _substitution), deps);
        }
    }

    void collect_expr_deps(const Expr *expr, std::vector<const Symbol *> &deps) {
        if (expr == nullptr) {
            return;
        }

        bool outer = std::exchange(_in_expression, true);

        if (expr->name.to.sym() != nullptr) {
            report_use(*expr->name.to.sym(), expr->loc, expr->name.spelling());
            deps.push_back(expr->name.to.sym());
        }

        if (expr->called->callee.kind == Callee::Kind::Method) {
            Ident callee = callee_ident(expr);
            report_use(*expr->called->callee.sym, callee.loc, callee.name);
        } else if (expr->called->callee.kind == Callee::Kind::Bound) {
            report_bound_call(*expr);
        }

        collect_type_deps(expr->type, false, deps);
        collect_value_deps(*expr, deps);
        collect_expr_deps(expr->lhs, deps);
        collect_expr_deps(expr->rhs, deps);
        collect_expr_deps(expr->cond, deps);

        for (const Expr *arg : expr->args) {
            collect_expr_deps(arg, deps);
        }

        collect_init_deps(expr->init, deps);
        _in_expression = outer;
    }

    /**
     * Report what a definition of the types header names that the types header comes before: a function, a variable
     * that is no constexpr object, unless its module's C file, which the types header includes, declares it, and a
     * constant defined in place in its module's `.c`. Only a type definition can name one, as place_constants keeps a
     * constant that does out of the types header (spec 7.4).
     */
    static void report_use(const Symbol &sym, const Loc &loc, const std::string &spelling) {
        bool function = sym.kind == SymbolKind::Function;
        bool variable = sym.kind == SymbolKind::Variable && !sym.is_constexpr_object();

        if ((function || variable) && !sym.c_declared) {
            report_object(loc, spelling, function, "a type definition");
        } else if (sym.is_constexpr_object() && !sym.is_types_header_constant()) {
            error(loc, "'" + spelling + "' cannot be used in a type definition: it depends on '" + sym.object_use.name +
                           "', a function or variable, so it is defined in its module's '.c', after the types header " +
                           "(spec 7.4)");
        }
    }

    /** Report `name`, a function or else a variable, which `definition`, a type definition, cannot name (spec 7.4). */
    static void report_object(const Loc &loc, const std::string &name, bool function, const std::string &definition) {
        error(loc, "'" + name + "' is a " + (function ? "function" : "variable") + ", which " + definition + " cannot" +
                       " name: the types header defines types before any function or variable is declared (spec 7.4)");
    }

    /**
     * Report a bound's method or operator on a type parameter that calls an impl's function in an instance, by the type
     * argument bound, which the message names (spec 7.4, 8.7, 8.8).
     */
    void report_bound_call(const Expr &expr) {
        const CopyCallee *called = _program.copies.callee(_instance, &expr);

        if (called != nullptr && called->how == BoundCallee::How::Function) {
            Ident callee = callee_ident(&expr);
            report_object(callee.loc, callee.name, true,
                          "the instance '" + describe_type(_types.tag_type(*_instance)) + "'");
        }
    }

    /** collect_expr_deps for each expression of an initializer, its designators' indices included. */
    void collect_init_deps(const Initializer *init, std::vector<const Symbol *> &deps) {
        if (init == nullptr) {
            return;
        }

        collect_expr_deps(init->expr, deps);

        for (const InitItem &item : init->items) {
            for (const Designator &designator : item.designators) {
                collect_expr_deps(designator.index, deps);
            }

            collect_init_deps(item.value, deps);
        }
    }

    Program &_program;
    TypeTable &_types;

    /** The instances the groups being collected hold by value, for visit_deps. */
    std::vector<TagInfo *> _instance_deps;

    /** The instance whose generic's members are being collected, or null, and its arguments. */
    TagInfo *_instance = nullptr;
    Substitution _substitution;

    std::unordered_map<const void *, State> _state;
    std::vector<TypeDefinition> _order;

    /** A definition being visited, with the constant its group defines, or null. */
    using Visiting = std::pair<const void *, const Symbol *>;

    /** The definitions being visited, outermost first, the path a cycle closes. */
    std::vector<Visiting> _path;

    /** A definition and one it needs complete, a group or an instance each. */
    using Edge = std::pair<const void *, const void *>;

    /** The edges of definitions that hold the other by value, not only need it complete in an expression. */
    std::vector<Edge> _held;

    /** Whether the deps being collected come from an expression. */
    bool _in_expression = false;

    /** The module of each top-level group. */
    std::unordered_map<const DeclGroup *, const Module *> _module_of;
};

/**
 * The declarations of `module`'s functions and variables, for its `.c` when `statics`, else its header, in the order of
 * what each names: a definition after every function and variable it names, any other declaration after those its type
 * names. In a header, one that names another module's function or variable, an impl's function among them, and those
 * that name these come after the header's includes, which declare what they name. A declaration met again while what it
 * names is ordered is reported (spec 2.3, 7.4).
 */
std::vector<OrderedDeclaration> order_declarations(const Module &module, bool statics) {
    bool deferring = !statics;  // while a header's declarations that need no include are ordered
    std::vector<OrderedDeclaration> order;
    std::unordered_map<const Symbol *, bool> ordered;  // false while the declarations it names are ordered
    std::function<bool(const Symbol &)> declare = [&](const Symbol &sym) {  // false if deferred
        if (auto found = ordered.find(&sym); found != ordered.end()) {
            if (!found->second) {
                error(sym.decl->group->loc, cycle_message(sym.name));
            }

            return true;
        }

        bool definition = defined_with_declarations(sym, statics);
        ordered[&sym] = false;

        for (const DeclarationUse &use : sym.declaration_uses) {
            bool named = use.sym != &sym && (definition || !use.initializer);
            bool ready = !named || (use.sym->module == &module ? declare(*use.sym) : !deferring);

            if (!ready) {
                ordered.erase(&sym);

                return false;
            }
        }

        order.push_back({&sym, !deferring && !statics});
        ordered[&sym] = true;

        return true;
    };
    std::vector<const Symbol *> symbols = sorted_symbols(module);

    for (bool pass : {true, false}) {
        deferring = deferring && pass;

        for (const Symbol *sym : symbols) {
            declare(*sym);
        }
    }

    return order;
}

} // namespace

bool in_types_header(const DeclGroup *group) {
    if (group == nullptr || group->kind != GroupKind::Declarations) {
        return false;
    }

    const Symbol *constant = defined_constant(*group);

    if ((group->storage & STORAGE_TYPEDEF) != 0 || (constant != nullptr && constant->is_types_header_constant())) {
        return true;
    }

    // A generic struct prints nothing itself; its instances do (spec 8.5).
    return group->decl == nullptr && group->defined_tag() != nullptr && group->defined_tag()->type_params.empty();
}

int ahead_depth(const Symbol &sym) {
    std::vector<const Symbol *> chain;  // the typedefs followed, so a loop of them ends
    const Symbol *at = &sym;

    while (at != nullptr && at->kind == SymbolKind::Typedef && at->decl != nullptr &&
           std::ranges::find(chain, at) == chain.end()) {
        chain.push_back(at);
        const Type *held = under_pointers(at->decl->type);

        if (held->kind == TypeKind::Tag) {
            return held->tag->kind != TagKind::Enum ? static_cast<int>(chain.size()) - 1 : -1;
        }

        at = held->kind == TypeKind::Named && held->name.type_arg_types.empty() ? held->name.to.sym() : nullptr;
    }

    // A struct or union named by its tag; `sym` itself a tag leaves `chain` empty, so -1.
    bool record = at != nullptr && at->kind == SymbolKind::Tag && at->tag_kind != TagKind::Enum;

    return record ? static_cast<int>(chain.size()) - 1 : -1;
}

bool defined_with_declarations(const Symbol &sym, bool statics) {
    if (sym.is_constexpr_object()) {
        return !sym.is_types_header_constant() && sym.is_reached != statics;
    }

    const Decl *decl = statics && sym.kind == SymbolKind::Variable ? sym.decl : nullptr;

    return decl != nullptr && has_unrepeatable_type(decl->type) &&
           (sym.definition != nullptr || (decl->group->storage & STORAGE_EXTERN) == 0);
}

std::vector<const Symbol *> sorted_symbols(const Module &module) {
    std::vector<const Symbol *> symbols;

    for (const auto &[name, sym] : module.scope.symbols) {
        symbols.push_back(sym.get());
    }

    for (const auto &sym : module.scope.impl_functions) {
        symbols.push_back(sym.get());
    }

    std::sort(symbols.begin(), symbols.end(), [](const Symbol *a, const Symbol *b) { return a->loc.offset < b->loc.offset; });

    return symbols;
}

void order_definitions(Program &program) {
    program.type_definitions = TypeOrder(program).compute();

    for (const auto &module : program.modules) {
        module->header_declarations = order_declarations(*module, false);
        module->source_declarations = order_declarations(*module, true);
    }
}

} // namespace cove
