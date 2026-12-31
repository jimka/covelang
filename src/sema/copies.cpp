// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/copies.h"

#include <algorithm>
#include <map>
#include <ranges>

#include "program.h"
#include "sema/tests.h"
#include "support/diag.h"

namespace cove {

namespace {

/**
 * Something in a body that a copy's type arguments may decide: a site, a call or operator (`call`) or a name with type
 * arguments (`name`), of which one is set, or a type the generated C spells (`type`).
 */
struct CopyUse {
    const Expr *call = nullptr;
    const Expr *text = nullptr;  // the argument whose `text_view` the call is, made where a `%s` takes it (spec 7.6)
    const NamePath *name = nullptr;
    const SemType *type = nullptr;

    /** For a type: whether the instances among its parts are spelled too, not only its own. */
    bool whole = false;

    /** For a site: whether every copy of the body calls the same there. */
    bool concrete = true;

    Loc loc;

    /** What Copies::callees knows a site by. */
    const void *at() const { return call != nullptr ? static_cast<const void *>(call) : name; }
    bool is_site() const { return type == nullptr; }
};

/** The function `arg`, an argument of an `inline` parameter, may name, without parentheses and one `&` (spec 8.5). */
const NamePath *named_function(const Expr *arg) {
    const Expr *named = strip_parens(arg);
    named = named->kind == ExprKind::Unary && named->op == "&" ? strip_parens(named->lhs) : named;

    return named->kind == ExprKind::Name ? &named->name : nullptr;
}

/** The type arguments a name writes or has inferred: those before `::`, then its own. */
std::vector<const SemType *> written_arguments(const NamePath &name) {
    std::vector<const SemType *> args = name.rare->head_type_arg_types;
    args.insert(args.end(), name.type_arg_types.begin(), name.type_arg_types.end());

    return args;
}

/** The own type arguments of the name `call` calls; an operator has none, as its `lhs` is an operand. */
const NamePath &called_name(const Expr &call) {
    static const NamePath NONE;

    return call.kind == ExprKind::Call ? strip_parens(call.lhs)->name : NONE;
}

/**
 * Collects the uses of one body, a function's or a file-scope declaration's, in the order the printer meets them. It
 * follows the printer (c_printer.cpp, c_statements.cpp): what C spells is a use, what it does not is none. An error may
 * have left any part of the tree unset.
 */
class UseWalk {
public:
    UseWalk(Program &program, const Symbol *generic, std::vector<CopyUse> &uses)
        : _mocks(program.mocks), _types(program.types), _expansions(program.copies.expansions[generic]), _uses(uses) {}

    void group(const DeclGroup *group) {
        if (group == nullptr || group->kind == GroupKind::Directive) {
            return;
        }

        expr(group->assert_cond);
        expr(group->assert_message);
        type(group->align_type);
        expr(group->align_expr);

        // The declarator's type ends in the group's base; without a declarator, the base stands alone.
        const Decl *decl = group->decl;
        type(decl != nullptr ? decl->type : group->base);

        if (decl != nullptr) {
            expr(decl->bit_width);
            // A file-scope, static or constexpr object's value is fixed before a test runs (spec 7.9), but no use in a
            // types header follows a mock.
            bool fixed = decl->sym != nullptr ? !in_types_header(group)
                                              : (group->storage & (STORAGE_STATIC | STORAGE_CONSTEXPR)) != 0;
            bool outer = std::exchange(_in_fixed_value, fixed);
            initializer(decl->init);
            _in_fixed_value = outer;
            stmt(decl->body);
        }
    }

private:
    void type(const Type *type) {
        if (type == nullptr) {
            return;
        }

        if (type->kind == TypeKind::Tag) {
            tag(*type->tag);
        }

        if (type->kind == TypeKind::Named) {
            name(type->name, type->loc);
        }

        expr(type->bitint_width);
        expr(type->rare->typeof_expr);
        this->type(type->rare->typeof_type);
        this->type(type->base);

        for (const Param &param : type->params) {
            this->type(param.type);
        }

        for (const Type *result : type->results) {
            this->type(result);
        }

        expr(type->array_size);
    }

    void tag(const TagDecl &tag) {
        name(tag.name, tag.loc);
        type(tag.enum_base);

        for (const Enumerator &enumerator : tag.enumerators) {
            expr(enumerator.value);
        }

        for (const DeclGroup *member : tag.members) {
            group(member);
        }
    }

    void name(const NamePath &path, const Loc &loc) {
        const Symbol *sym = path.to.sym();

        if (path.to.type_param() != nullptr) {
            spell(_types.type_param(*path.to.type_param()));
        }

        if (sym == nullptr) {
            return;
        }

        if (path.type_arg_types.empty() && path.rare->head_type_arg_types.empty()) {
            // `Self` of an impl on a type with no tag symbol is spelled as the type (spec 3.8).
            if (path.rare->self_impl != nullptr && sym->type != nullptr) {
                spell(impl_type(_types, *path.rare->self_impl));
            }
        } else if (sym->kind == SymbolKind::Function) {
            site({.name = &path, .loc = loc}, written_arguments(path));
        } else if (sym->kind == SymbolKind::Tag && std::ranges::all_of(path.type_arg_types, is_known)) {
            _uses.push_back({.type = _types.tag_type(_types.instance_tag(*sym, path.type_arg_types)), .loc = {}});
        }
    }

    /** Add a type that C spells whole, with every instance among its parts. */
    void spell(const SemType *type) {
        if (type != nullptr && is_known(type)) {
            _uses.push_back({.type = type, .whole = true, .loc = {}});
        }
    }

    /** Add a site, whose callee `args`, its written type arguments, and what `use` calls decide. */
    void site(CopyUse use, const std::vector<const SemType *> &args) {
        use.concrete = std::ranges::none_of(args, holds_param);

        if (use.call != nullptr) {
            const Callee &callee = use.call->called->callee;
            // An argument that is an `inline` parameter names the function that the copy received for it.
            auto received = [](const Expr *arg) {
                const NamePath *name = named_function(arg);

                return name != nullptr && name->to.param() != nullptr && name->to.param()->is_inline;
            };
            bool decided = callee.receiver_type == nullptr || !holds_param(callee.receiver_type);
            use.concrete = use.concrete && decided && std::ranges::none_of(use.call->args, received);
        }

        _uses.push_back(use);
    }

    /** Add `expr`, a call or an operator, when a copy decides what it calls; false where C names the callee itself. */
    bool call_site(const Expr &expr) {
        const Callee &callee = expr.called->callee;
        const Symbol *function = called_function(expr);
        bool in_copy = function != nullptr && !expr.forwards_va &&
                       (function->is_generic() || expr.kind == ExprKind::Binary);

        if (callee.kind != Callee::Kind::Bound && !in_copy) {
            return false;
        }

        const Loc &loc = expr.kind == ExprKind::Call ? callee_ident(&expr).loc : expr.loc;
        site({.call = &expr, .loc = loc}, written_arguments(called_name(expr)));

        return true;
    }

    void call(const Expr &expr) {
        bool outermost = !_in_expansion && is_expansion_call(expr);
        _in_expansion = _in_expansion || outermost;

        if (outermost) {
            _expansions.push_back(&expr);
        }

        const Expr *callee = strip_parens(expr.lhs);

        if (expr.receiver == ReceiverKind::Temporary) {
            spell(expr.called->callee.receiver_type);
        }

        // A method's callee prints by its C name after its object, and a copy's by the copy's.
        if (expr.called->callee.has_receiver()) {
            this->expr(callee->kind == ExprKind::Member ? callee->lhs : nullptr);
            call_site(expr);
        } else if (!call_site(expr)) {
            this->expr(expr.lhs);
        }

        for (const Expr *arg : expr.args) {
            this->expr(arg);

            // In a generic body, known only once a copy is judged (check_formats.cpp).
            if (const Expr *view = arg->rare->text_view) {
                bool judged = !arg->rare->text_types.empty();
                _uses.push_back({.call = view, .text = arg, .concrete = judged, .loc = arg->loc});
            }
        }

        for (const Param *filled : expr.called->filled) {
            this->expr(filled != nullptr ? filled->default_arg : nullptr);
        }

        _in_expansion = _in_expansion && !outermost;
    }

    void expr(const Expr *expr) {
        if (expr == nullptr) {
            return;
        }

        if (const SemType *from = expr->rare->converted_from; from != nullptr) {
            spell(expr->sem);
            spell(from->kind != SemKind::Array ? from : nullptr);
        }

        for (const SemType *temporary : expr->rare->temporary_types) {
            spell(temporary);
        }

        if (expr->kind == ExprKind::Call) {
            call(*expr);

            return;
        }

        if (expr->kind == ExprKind::Name) {
            name(expr->name, expr->loc);

            if (_in_fixed_value && is_mocked_c_function(_mocks, expr->name)) {
                error(expr->name.loc(), "'" + expr->name.spelling() + "' is mocked by a test, and a static initializer " +
                                            "cannot follow a mock; put a Cove function in between and mock that " +
                                            "(spec 7.9)");
            }
        }

        if (expr->kind == ExprKind::Binary && call_site(*expr) &&
            (expr->receiver == ReceiverKind::Temporary || expr->rhs_receiver == ReceiverKind::Temporary)) {
            spell(expr->called->callee.receiver_type);
            spell(expr->called->callee.other_type);
        }

        type(expr->type);
        this->expr(expr->cond);
        this->expr(expr->lhs);
        this->expr(expr->rhs);
        initializer(expr->init);
    }

    void initializer(const Initializer *init) {
        if (init == nullptr) {
            return;
        }

        expr(init->expr);

        for (const InitItem &item : init->items) {
            for (const Designator &designator : item.designators) {
                expr(designator.index);
            }

            initializer(item.value);
        }
    }

    void stmt(const Stmt *stmt) {
        if (stmt == nullptr) {
            return;
        }

        group(stmt->decl);
        this->stmt(stmt->init);
        expr(stmt->expr);
        expr(stmt->inc);

        for (const DeclGroup *element : stmt->elements) {
            group(element);
        }

        for (const Stmt *item : stmt->items) {
            this->stmt(item);
        }

        this->stmt(stmt->body);
        this->stmt(stmt->else_body);
    }

    const Mocks &_mocks;
    TypeTable &_types;
    std::vector<const Expr *> &_expansions;
    std::vector<CopyUse> &_uses;
    bool _in_expansion = false;    // whether in an expansion call
    bool _in_fixed_value = false;  // whether in the initializer of a file-scope, static or constexpr object
};

/**
 * Type arguments as C spells them, which tell two copies or instances of one generic apart: a C tag that one module's
 * C file only declares and another's defines is one C type (spec 2.4), spelled alike, though two TagInfos.
 */
std::string spelled_arguments(const std::vector<const SemType *> &args) {
    std::string text;

    for (const SemType *arg : args) {
        text += c_type_spelling(arg) + ";";
    }

    return text;
}

/**
 * The part of the C name of `copy`, one for functions, after its usual name: `__fn__` and the function's C name, or
 * `__fn__` alone, for each `inline` parameter in order (spec 8.5).
 */
std::string function_suffix(const FunctionCopy &copy) {
    std::string suffix;
    const std::vector<Param> &params = copy.generic->definition->type->params;

    for (size_t i = 0; i < copy.functions.size() && i < params.size(); i++) {
        suffix += params[i].is_inline ? "__fn__" + copy.functions[i].c_name() : "";
    }

    return suffix;
}

/** The uses of the definition of each generic function and struct. */
using GenericUses = std::unordered_map<const Symbol *, const std::vector<CopyUse> *>;

const std::vector<CopyUse> &uses_of(const GenericUses &uses, const Symbol &generic) {
    static const std::vector<CopyUse> NONE;
    auto found = uses.find(&generic);

    return found != uses.end() ? *found->second : NONE;
}

/** The instances of generic structs a program needs, each registered once (Copies::instances). */
class InstanceList {
public:
    InstanceList(Program &program, const GenericUses &uses) : _program(program), _types(program.types), _uses(uses) {}

    /**
     * Register `instance` unless its arguments nest too deeply, its own or those of an instance its definition leads
     * to, which is reported once (spec 8.5).
     */
    void add(TagInfo &instance);

    /** Register every instance `type` contains, behind a pointer or not. */
    void add_all(const SemType *type);

    /** Claim the C name of each instance (spec 3.6), once all are registered. */
    void claim_names();

private:
    std::vector<const SemType *> followed_types(const SemType *type);
    const Symbol *endless_generic(const SemType *type, size_t index);
    const Symbol *endless_named();

    Program &_program;
    TypeTable &_types;
    const GenericUses &_uses;

    std::unordered_set<const TagInfo *> _met;
    std::unordered_set<const SemType *> _added;  // the types add_all has taken

    /** The types endless_generic found to end, as their instances nest little enough; others are walked again. */
    std::unordered_set<const SemType *> _ends;

    /** The types the walk from the instance endless_generic was asked about has met; met again, each ends there. */
    std::unordered_set<const SemType *> _walked;

    /** The types endless_generic is in, from the instance it was asked about, each with its followed_types index. */
    std::vector<std::pair<const SemType *, size_t>> _path;
};

/** The types endless_generic follows from `type`: its parts (type_parts), then those an instance's definition names. */
std::vector<const SemType *> InstanceList::followed_types(const SemType *type) {
    std::vector<const SemType *> types = type_parts(type);

    if (type->kind == SemKind::Tag && !type->tag->type_args.empty() && type->tag->def != nullptr) {
        Substitution args = bind_type_params(type->tag->def->type_params, type->tag->type_args);

        for (const CopyUse &use : uses_of(_uses, *type->tag->sym)) {
            if (!use.is_site()) {
                types.push_back(_types.substitute(use.type, args));
            }
        }
    }

    return types;
}

/**
 * The generic spec 8.5's error names for the first instance whose arguments nest more than MAX_TYPE_ARGUMENT_DEPTH
 * levels among `type`, the `index`th of followed_types of the type before it on _path, and what it follows, followed
 * depth-first, so that an instance growing through its definition is found in as many steps as it is deep (endless_named);
 * null when there is none.
 */
const Symbol *InstanceList::endless_generic(const SemType *type, size_t index) {
    // A type that leads to an instance too deep is walked again, for the path from this instance; one this walk met
    // before ends here, as the walk follows what it leads to once.
    if (_ends.contains(type) || !_walked.insert(type).second) {
        return nullptr;
    }

    _path.emplace_back(type, index);
    bool instance = type->kind == SemKind::Tag && !type->tag->type_args.empty();
    const Symbol *found =
        instance && std::ranges::any_of(type->tag->type_args, nests_too_deep) ? endless_named() : nullptr;
    std::vector<const SemType *> followed = found == nullptr ? followed_types(type) : std::vector<const SemType *>{};

    for (size_t i = 0; found == nullptr && i < followed.size(); i++) {
        found = endless_generic(followed[i], i);
    }

    _path.pop_back();

    // A walk from the instance asked about that found none followed all its types lead to, so each ends.
    if (_path.empty()) {
        if (found == nullptr) {
            _ends.insert(_walked.begin(), _walked.end());
        }

        _walked.clear();
    }

    return found;
}

/** The generic spec 8.5's error names for the instances on _path, the last too deep (endless_generic_of). */
const Symbol *InstanceList::endless_named() {
    std::vector<GenericCopy> chain;
    std::vector<size_t> at;

    for (size_t i = 0; i < _path.size(); i++) {
        const SemType *type = _path[i].first;

        if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
            chain.push_back({type->tag->sym, type->tag->type_args});
            at.push_back(i);
        }
    }

    // From instance i with `args`, the types the path followed to instance i + 1, by their indexes.
    auto step = [&](size_t i, const std::vector<const SemType *> &args) {
        const SemType *type = _types.tag_type(_types.instance_tag(*chain[i].generic, args));

        for (size_t p = at[i] + 1; type != nullptr && p <= at[i + 1]; p++) {
            std::vector<const SemType *> followed = followed_types(type);
            type = _path[p].second < followed.size() ? followed[_path[p].second] : nullptr;
        }

        bool reached = type != nullptr && type->kind == SemKind::Tag && type->tag->sym == chain[i + 1].generic &&
                       !type->tag->type_args.empty();

        return reached ? std::optional(type->tag->type_args) : std::nullopt;
    };

    return endless_generic_of(_types, chain, step);
}

void InstanceList::add(TagInfo &instance) {
    if (!_met.insert(&instance).second) {
        return;
    }

    if (const Symbol *endless = endless_generic(_types.tag_type(instance), 0)) {
        error(endless->loc, endless_instantiation(*endless));

        return;
    }

    _program.copies.instances.push_back(&instance);
    _program.copies.defined.insert(&instance);
}

void InstanceList::add_all(const SemType *type) {
    if (!_added.insert(type).second) {
        return;
    }

    if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
        add(*type->tag);
    }

    std::ranges::for_each(type_parts(type), [this](const SemType *part) { add_all(part); });
}

void InstanceList::claim_names() {
    for (TagInfo *instance : _program.copies.instances) {
        const Symbol &generic = *instance->sym;
        _program.printed_names.claim(copy_c_name(generic, instance->type_args), true,
                                     {&generic, spelled_arguments(instance->type_args),
                                      "the instance '" + describe_type(_types.tag_type(*instance)) + "'",
                                      generic.module, generic.loc});
    }
}

/** Lists the copies of one program (find_copies). */
class CopyFinder {
public:
    CopyFinder(Program &program, const JudgeNeeds &judge)
        : _program(program), _types(program.types), _copies(program.copies), _judge(judge),
          _instances(program, _generic_uses) {}

    void run() {
        for (const auto &module : _program.modules) {
            for (const DeclGroup *item : module->ast.items) {
                collect(*item);
            }
        }

        for (const Body &body : _bodies) {
            for (const CopyUse &use : body.uses) {
                if (use.is_site() && use.concrete) {
                    check_root(use);
                }
            }
        }

        // Ordinary code is printed, and the copies and instances it leads to, which the lists gain while they are read.
        size_t copies = 0;
        size_t instances = 0;

        for (const Body &body : _bodies) {
            if (body.generic == nullptr) {
                list_uses(body.uses, nullptr, {});
                list_forced(body.uses, nullptr, body.function);
            }

            while (copies < _copies.listed.size() || instances < _copies.instances.size()) {
                if (copies < _copies.listed.size()) {
                    const FunctionCopy &copy = *_copies.listed[copies++];
                    const std::vector<CopyUse> &uses = uses_of(_generic_uses, *copy.generic);
                    list_uses(uses, &copy, bind_function_type_args(*copy.generic, copy.args));
                    list_forced(uses, &copy, copy.generic);
                } else {
                    list_instance(*_copies.instances[instances++]);
                }
            }
        }

        _instances.claim_names();
        std::ranges::for_each(_copies.listed, [this](const FunctionCopy *copy) { claim_name(*copy); });
    }

private:
    /** The uses of a file-scope declaration, or of the definition of `generic`, a function or a struct. */
    struct Body {
        const Symbol *generic = nullptr;
        const Symbol *function = nullptr;  // the function or variable declared, if any
        std::vector<CopyUse> uses;
    };

    /** The copies a walk has entered from its root, each with the use that made it. */
    using Chain = std::vector<std::pair<const CopyUse *, const FunctionCopy *>>;

    /** Add the bodies of a file-scope declaration or an impl; a trait prints nothing. */
    void collect(const DeclGroup &group) {
        if (group.kind == GroupKind::Impl) {
            for (const DeclGroup *item : group.impl->items) {
                collect(*item);
            }

            return;
        }

        const TagDecl *tag = group.decl == nullptr ? group.defined_tag() : nullptr;
        const Symbol *sym = group.decl != nullptr ? group.decl->sym : tag != nullptr ? tag->name.to.sym() : nullptr;
        bool generic = tag != nullptr ? !tag->type_params.empty() : sym != nullptr && sym->is_generic();

        // Copies are made of the definition.
        if (group.kind == GroupKind::Trait || (generic && tag == nullptr && sym->definition != group.decl)) {
            return;
        }

        Body body{.generic = generic ? sym : nullptr, .function = sym, .uses = {}};
        UseWalk(_program, body.generic, body.uses).group(&group);

        if (!body.uses.empty()) {
            _bodies.push_back(std::move(body));
        }

        if (generic && !_bodies.empty() && _bodies.back().generic == sym) {
            _generic_uses[sym] = &_bodies.back().uses;
        }
    }

    /**
     * What `site` calls with `substitution` put in, a function that hides a generic impl's in its place (spec 8.6); none
     * after an error in it.
     */
    std::optional<BoundCallee> called(const CopyUse &site, const Substitution &substitution) {
        const NamePath &name = site.call != nullptr ? called_name(*site.call) : *site.name;
        const Symbol *function = site.call != nullptr ? called_function(*site.call) : name.to.sym();
        std::vector<const SemType *> args = name.rare->head_type_arg_types;

        const SemType *text = site.text != nullptr ? _types.substitute(site.text->sem, substitution) : nullptr;

        if (site.text != nullptr && (is_std_str(text) || !site.text->rare->text_types.contains(text))) {
            return std::nullopt;
        }

        if (!std::ranges::all_of(name.type_arg_types, is_known) || !std::ranges::all_of(args, is_known)) {
            return std::nullopt;
        }

        if (site.call != nullptr && site.call->called->callee.kind == Callee::Kind::Bound) {
            const Callee &callee = site.call->called->callee;

            return bound_callee(_program.impls, _types, callee.receiver_type, *callee.sym,
                                callee.declaration->name.name, name.type_arg_types, substitution);
        }

        if (site.call != nullptr && site.call->called->callee.kind == Callee::Kind::Method) {
            auto decided = impl_arguments(_program.impls, _types, *function->impl,
                                          site.call->called->callee.receiver_type);

            if (!decided.has_value() || !std::ranges::all_of(*decided, is_known)) {
                return std::nullopt;
            }

            args = *decided;
        }

        args.insert(args.end(), name.type_arg_types.begin(), name.type_arg_types.end());
        const std::vector<TypeParam> *head = function->impl_type_params();
        const std::vector<TypeParam> *own = function->type_params();
        size_t params = (head != nullptr ? head->size() : 0) + (own != nullptr ? own->size() : 0);

        if (function->is_generic() && args.size() != params) {
            return std::nullopt;
        }

        return BoundCallee{BoundCallee::How::Function, copied_function(_program.impls, _types, *function,
                                                                       _types.substitute_all(args, substitution))};
    }

    /**
     * What the arguments of `call` name for the `inline` parameters of the generic function it calls, by parameter,
     * argument `i` meeting parameter `skipped + call.argument_position(i)`, after `self` (spec 7.16): a function, a copy,
     * or what an `inline` parameter of `copy` received (spec 8.5). Empty when they name nothing.
     */
    std::vector<PassedFunction> passed_functions(const Expr &call, const FunctionCopy *copy, const Substitution &args) {
        const Symbol *callee = called_function(call);
        const std::vector<Param> *params =
            callee != nullptr && callee->definition != nullptr ? &callee->definition->type->params.get() : nullptr;

        if (params == nullptr || std::ranges::none_of(*params, &Param::is_inline)) {
            return {};
        }

        size_t skipped = call.receiver != ReceiverKind::None ? 1 : 0;
        std::vector<PassedFunction> functions(params->size());

        for (size_t i = 0; i < call.args.size(); i++) {
            size_t at = skipped + call.argument_position(i);

            if (at < params->size() && (*params)[at].is_inline) {
                functions[at] = function_named(call.args[i], copy, args);
            }
        }

        return std::ranges::count(functions, PassedFunction{}) < std::ssize(functions) ? functions
                                                                                       : std::vector<PassedFunction>{};
    }

    /** What `arg` names in `copy`, whose arguments are `args`. */
    PassedFunction function_named(const Expr *arg, const FunctionCopy *copy, const Substitution &args) {
        const NamePath *name = named_function(arg);

        if (name == nullptr) {
            return {};
        }

        // A parameter of the copy: the function its argument named, which only a copy for functions has.
        if (name->to.param() != nullptr && copy != nullptr && !copy->functions.empty()) {
            const std::vector<Param> &params = copy->generic->definition->type->params;
            auto at = std::ranges::find(params, name->to.param(), [](const Param &param) { return &param; });

            return at != params.end() ? copy->functions[static_cast<size_t>(at - params.begin())] : PassedFunction{};
        }

        if (name->to.sym() != nullptr && name->to.sym()->kind == SymbolKind::Function) {
            std::optional<BoundCallee> named =
                written_arguments(*name).empty() ? std::nullopt : called({.name = name, .loc = {}}, args);
            const Symbol *function = named.has_value() ? named->copied.function : name->to.sym();
            bool copied = named.has_value() && function->is_generic();

            return {function, copied ? copy_of(named->copied, {}, false) : nullptr, ""};
        }

        const CName *c = name->to.c_name();

        return {nullptr, nullptr, c != nullptr && c->kind == CKind::Function ? name->segments.back().name : ""};
    }

    /** The copy of the generic `copied` for its arguments and `functions`, always-inline when `always`, made if new. */
    FunctionCopy *copy_of(const CopiedFunction &copied, std::vector<PassedFunction> functions, bool always) {
        FunctionCopy *&copy = _by_key[{copied.function, copied.args, functions, always}];

        if (copy == nullptr) {
            // An always-inline copy or one for functions tests its ordinary copy's hook, by that copy's type (spec 7.9).
            bool other = (always || !functions.empty()) && copied.function->decl->is_mocked;
            copy = &_copies.found.emplace_back(FunctionCopy{copied.function, copied.args, "", always,
                                                            std::move(functions),
                                                            other ? copy_of(copied, {}, false) : nullptr});
        }

        return copy;
    }

    /**
     * Walk the copies `root` makes depth-first, each once, and report the first too deep for spec 8.5 at the generic
     * endless_generic_of names; when none is and one breaks a need, report the nearest such one (report_nearest).
     */
    void check_root(const CopyUse &root) {
        _seen.clear();
        _breaks = false;
        Chain chain;
        const Symbol *endless = walk(root, nullptr, {}, chain);

        if (endless != nullptr) {
            error(endless->loc, endless_instantiation(*endless));
        } else if (_breaks) {
            report_nearest(root);
        } else {
            _clean.insert(_seen.begin(), _seen.end());
        }
    }

    /**
     * Find what `site` calls in `copy`, whose arguments are `args`, and in the copies it leads to that depend on them. The
     * generic spec 8.5's error names for the first copy too deep (endless_generic_of, given the `chain` to it); null when
     * none is. The copies are walked depth-first, each once, so that copies that branch reach the limit in as many steps
     * as it is deep. Sets `_breaks` when a copy's body needs of its arguments what they lack (spec 8.4).
     */
    const Symbol *walk(const CopyUse &site, const FunctionCopy *copy, const Substitution &args, Chain &chain) {
        Copies::Site key{copy, site.at()};

        if (!_copies.callees.contains(key)) {
            std::optional<BoundCallee> callee = called(site, args);

            if (!callee.has_value()) {
                return nullptr;
            }

            const CopiedFunction &copied = callee->copied;
            bool generic = copied.function != nullptr && copied.function->is_generic();

            if (generic && std::ranges::any_of(copied.args, nests_too_deep)) {
                return named_endless(site, copied, chain);
            }

            std::vector<PassedFunction> functions = generic && site.call != nullptr
                                                        ? passed_functions(*site.call, copy, args)
                                                        : std::vector<PassedFunction>{};
            bool always = site.call != nullptr && site.call->always_inline;
            _copies.callees[key] = {callee->how, copied.function,
                                    generic ? copy_of(copied, std::move(functions), always) : nullptr};
        }

        return enter(site, _copies.callees[key].copy, chain);
    }

    /** walk for `copy`, which `site` made, null for none, and for the copy whose hook it tests. */
    const Symbol *enter(const CopyUse &site, const FunctionCopy *copy, Chain &chain) {
        if (copy == nullptr || _clean.contains(copy) || !_seen.insert(copy).second) {
            return nullptr;
        }

        chain.emplace_back(&site, copy);
        Substitution args = bind_function_type_args(*copy->generic, copy->args);
        _breaks = _breaks || _judge(*copy->generic, args, chain.front().first->loc).has_value();
        const Symbol *endless = enter(site, copy->ordinary, chain);

        for (const CopyUse &next : uses_of(_generic_uses, *copy->generic)) {
            if (endless == nullptr && next.is_site() && !next.concrete) {
                endless = walk(next, copy, args, chain);
            }
        }

        chain.pop_back();

        return endless;
    }

    /** The generic spec 8.5's error names for the copy `last`, too deep, that `site` makes at the end of `chain`. */
    const Symbol *named_endless(const CopyUse &site, const CopiedFunction &last, const Chain &chain) {
        std::vector<GenericCopy> copies;

        for (const auto &[made_by, entered] : chain) {
            copies.push_back({entered->generic, entered->args});
        }

        copies.push_back({last.function, last.args});

        std::map<std::tuple<const CopyUse *, const Symbol *, std::vector<const SemType *>>, std::optional<BoundCallee>>
            resolved;

        // The use that made copy i + 1, resolved from copy i's generic with `args` put in, as the walk resolves it,
        // once for each use, generic and arguments, as the stretches of a generic make the same ones again.
        auto step = [&](size_t i, const std::vector<const SemType *> &args) {
            const CopyUse &next = i + 1 < chain.size() ? *chain[i + 1].first : site;
            auto [entry, is_new] = resolved.try_emplace({&next, copies[i].generic, args});

            if (is_new) {
                entry->second = called(next, bind_function_type_args(*copies[i].generic, args));
            }

            const std::optional<BoundCallee> &made = entry->second;
            bool same = made.has_value() && made->copied.function == copies[i + 1].generic;

            return same ? std::optional(made->copied.args) : std::nullopt;
        };

        return endless_generic_of(_types, copies, step);
    }

    /**
     * Walk the copies `root` makes again, breadth-first, and report the nearest that breaks a need: an error at the root,
     * a note per use on the way, and one where the body needs it (spec 8.4).
     */
    void report_nearest(const CopyUse &root) {
        /** A copy the walk reached: `from` is the step whose body made the use at `loc`. */
        struct Step {
            const FunctionCopy *copy = nullptr;
            size_t from = 0;
            Loc loc;
        };

        std::vector<Step> steps{{_copies.callee(nullptr, root.at())->copy, 0, root.loc}};
        std::unordered_set<const FunctionCopy *> seen{steps[0].copy};

        // steps grows while it is read, so it is read by index.
        for (size_t i = 0; i < steps.size(); i++) {
            const FunctionCopy &copy = *steps[i].copy;
            std::optional<BrokenNeed> broken =
                _judge(*copy.generic, bind_function_type_args(*copy.generic, copy.args), root.loc);

            if (!broken.has_value()) {
                for (const CopyUse &use : uses_of(_generic_uses, *copy.generic)) {
                    const CopyCallee *callee = use.concrete ? nullptr : _copies.callee(&copy, use.at());

                    if (callee != nullptr && callee->copy != nullptr && seen.insert(callee->copy).second) {
                        steps.push_back({callee->copy, i, use.loc});
                    }
                }

                continue;
            }

            error(root.loc, "'" + copy_spelling(_types, *steps[0].copy) + "' cannot be copied: it " + broken->why);
            std::vector<size_t> path;

            for (size_t at = i; at != 0; at = steps[at].from) {
                path.push_back(at);
            }

            for (size_t at : std::views::reverse(path)) {
                note(steps[at].loc, "through '" + copy_spelling(_types, *steps[at].copy) + "', used here");
            }

            note(broken->loc, "'" + copy_spelling(_types, copy) + "' " + broken->does + " here");

            return;
        }
    }

    /** List what the definition of `instance` names. A function it calls is an error, as no type can name one (7.4). */
    void list_instance(const TagInfo &instance) {
        const std::vector<CopyUse> &uses = uses_of(_generic_uses, *instance.sym);
        Substitution args = bind_type_params(instance.def->type_params, instance.type_args);

        for (const CopyUse &use : uses) {
            if (std::optional<BoundCallee> callee; use.is_site() && !use.concrete && (callee = called(use, args))) {
                _copies.callees[{&instance, use.at()}] = {callee->how, callee->copied.function, nullptr};
            }
        }

        list_uses(uses, &instance, args);
    }

    /** List what `uses`, those of `in`, a copy, an instance or null for ordinary code, with `args` put in, name. */
    void list_uses(const std::vector<CopyUse> &uses, const void *in, const Substitution &args) {
        for (const CopyUse &use : uses) {
            const CopyCallee *callee = use.is_site() ? _copies.callee(in, use.at()) : nullptr;
            const SemType *type = use.is_site() ? nullptr : _types.substitute(use.type, args);

            if (callee != nullptr) {
                list(callee->copy);
            } else if (type != nullptr && use.whole) {
                _instances.add_all(type);
            } else if (type != nullptr) {
                _instances.add(*type->tag);
            }
        }
    }

    /** List the forced calls among `uses`, those of `function`'s body in `copy`, or in ordinary code for null. */
    void list_forced(const std::vector<CopyUse> &uses, const FunctionCopy *copy, const Symbol *function) {
        for (const CopyUse &use : uses) {
            bool forced = use.call != nullptr && use.call->always_inline;
            const CopyCallee *callee = forced ? _copies.callee(copy, use.at()) : nullptr;

            if (callee != nullptr && callee->how == BoundCallee::How::Function) {
                _copies.forced.push_back({use.call, copy, function, *callee});
            }
        }
    }

    /** List `copy`, naming it, unless it is null, listed, or in an error of check_root. */
    void list(FunctionCopy *copy) {
        if (copy == nullptr || !copy->c_name.empty() || !_clean.contains(copy)) {
            return;
        }

        _copies.listed.push_back(copy);
        copy->c_name = copy_c_name(*copy->generic, copy->args) + function_suffix(*copy) +
                       (copy->always_inline ? ALWAYS_INLINE_SUFFIX : "");
        std::ranges::for_each(copy->args, [this](const SemType *arg) { _instances.add_all(arg); });
        list(copy->ordinary);
    }

    /** Claim the C name of `copy`, and that of its results struct if it has one (spec 3.6). */
    void claim_name(const FunctionCopy &copy) {
        const Symbol &generic = *copy.generic;
        std::string what = "the copy '" + generic.name + spelled_args(copy.args) + "'";
        PrintedName printed{&generic, spelled_arguments(copy.args), what, generic.module, generic.loc};
        _program.printed_names.claim(copy.c_name, false, printed);

        if (generic.decl->group->base->kind == TypeKind::Results) {
            printed.what = "the results struct of " + printed.what;
            _program.printed_names.claim(copy.c_name + "__ret", true, printed);
        }
    }

    Program &_program;
    TypeTable &_types;
    Copies &_copies;
    const JudgeNeeds &_judge;

    /** In source order, module by module, in a deque, which never moves its elements; and the uses of each generic's. */
    std::deque<Body> _bodies;
    GenericUses _generic_uses;

    InstanceList _instances;

    /** Each copy by its generic, arguments, functions and whether it is always-inline. */
    std::map<std::tuple<const Symbol *, std::vector<const SemType *>, std::vector<PassedFunction>, bool>,
             FunctionCopy *>
        _by_key;

    std::unordered_set<const FunctionCopy *> _seen;    // by the walk from the present root
    std::unordered_set<const FunctionCopy *> _clean;   // those that lead to no broken need and to no copy too deep
    bool _breaks = false;                              // whether the walk from the present root met a broken need
};

} // namespace

bool is_known(const SemType *type) {
    return (type->kind != SemKind::Unknown || !type->spelling.empty()) && std::ranges::all_of(type_parts(type), is_known);
}

std::string PassedFunction::c_name() const {
    return copy != nullptr       ? copy_c_name(*copy->generic, copy->args)
           : function != nullptr ? function->c_name
                                 : c_function;
}

const CopyCallee *Copies::callee(const void *in, const void *at) const {
    auto site = callees.find({nullptr, at});

    if (site == callees.end() && in != nullptr) {
        site = callees.find({in, at});
    }

    return site != callees.end() ? &site->second : nullptr;
}

const Symbol *called_function(const Expr &call) {
    const Symbol *twin = placed_twin(call.called->callee);

    return twin != nullptr ? twin : call.called->callee.function();
}

const Symbol *placed_twin(const Callee &callee) {
    const Symbol *written = callee.function();

    if (written == nullptr || !written->module->name.starts_with("std::") || written->decl->is_mocked) {
        return nullptr;
    }

    std::string name = "_" + written->name;
    const Symbol *twin = nullptr;

    if (written->impl == nullptr) {
        twin = written->module->scope.find_own(name);
    } else if (auto found = written->impl->defined.find(name); found != written->impl->defined.end()) {
        twin = found->second;
    }

    if (twin == nullptr || twin->kind != SymbolKind::Function) {
        return nullptr;
    }

    const std::vector<Param> &params = twin->decl->type->params;
    size_t own = written->decl->type->params.size();
    bool placed = params.size() == own + 2 && params[own].name.name == "file" && params[own + 1].name.name == "line";

    return placed ? twin : nullptr;
}

std::string spelled_args(const std::vector<const SemType *> &args) {
    std::string text;

    for (const SemType *arg : args) {
        text += (text.empty() ? "<" : ", ") + describe_type(arg);
    }

    return text.empty() ? "" : text + ">";
}

std::string copy_spelling(TypeTable &types, const FunctionCopy &copy) {
    const Symbol &function = *copy.generic;
    const std::vector<TypeParam> *head = function.impl_type_params();
    auto own = copy.args.begin() + static_cast<std::ptrdiff_t>(head != nullptr ? head->size() : 0);
    const SemType *type =
        head != nullptr ? owner_instance(types, *function.impl->type, {copy.args.begin(), own}) : nullptr;
    std::string owner = head != nullptr            ? without_keyword(describe_type(type)) + "::" + function.name
                        : function.impl != nullptr ? impl_function_spelling(function)
                                                   : function.module->name + "::" + function.name;

    return owner + spelled_args({own, copy.args.end()});
}

void find_copies(Program &program, const JudgeNeeds &judge) {
    CopyFinder(program, judge).run();
}

} // namespace cove
