// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Type-argument inference (spec 8.3): a call may leave out the type arguments of its function's own type parameters,
// which its arguments then decide. Each argument's type is matched with its parameter's, part by part, without the
// qualifiers the parameter writes; constants decide only what no other argument does, and a parameter no argument
// decides takes its default. The list fills NamePath::type_arg_types, as a written one does, so the call is checked as
// its explicit form, except that a constant that decided nothing must keep its value in the type chosen (spec 7.13).

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "sema/check_internal.h"
#include "sema/lookup.h"
#include "support/diag.h"

namespace cove {

/** What inference has found so far for each own type parameter of one call (spec 8.3). */
struct InferredTypeArgs {
    const std::vector<TypeParam> &own;
    std::vector<const SemType *> types;  // per parameter: null until an argument decides it
    std::vector<size_t> by;              // per parameter: the index in Expr::args of the argument that decided it
    std::vector<bool> fixed;             // per parameter: decided by the first pass, which the second does not change
    std::vector<std::pair<size_t, size_t>> fitting;  // per fitted constant: its index in Expr::args, its parameter's
    std::vector<size_t> texts{};         // per parameter: the first string literal given for it, as in `by`
    const std::vector<const SemType *> *params = nullptr;  // the types of the function's parameters
    std::vector<size_t> objects{};       // the arguments that have an address where their parameter is a pointer
    size_t clash = SIZE_MAX;              // the first parameter two arguments decide differently
    size_t clash_by = 0;                  // the second of those arguments, an index in Expr::args
    const SemType *clash_type = nullptr;  // the type it gives
    // per parameter a bound decided (spec 8.7): the decided parameter's index in `own` and the bound's trait
    std::vector<std::pair<size_t, const Symbol *>> via = {};
};

namespace {

/** True if `type` holds an unknown type anywhere: one Cove cannot tell, or the silent unknown an error left. */
bool holds_unknown(const SemType *type) {
    return is_unknown(type) || std::ranges::any_of(type_parts(type), holds_unknown);
}

/** The index in `own` of the type parameter `type` is, qualifiers aside; SIZE_MAX for any other type. */
size_t own_index(const std::vector<TypeParam> &own, const SemType *type) {
    auto found = std::ranges::find(own, type->param, [](const TypeParam &param) { return &param; });

    return type->kind == SemKind::Param && found != own.end() ? static_cast<size_t>(found - own.begin()) : SIZE_MAX;
}

/**
 * Match `param`, a parameter's type, with `arg`, an argument's, part by part into `inferred` (spec 8.3): where `param`
 * is an own type parameter, it gets `arg` without the qualifiers `param` writes, unless the first pass fixed it; an
 * unknown `arg` is matched with each part of `param`; where both are of one kind and shape, their parts are matched in
 * turn; anything else decides nothing.
 *
 * @param by - the index in Expr::args of the argument whose type `arg` is or is part of.
 */
void match_type_args(TypeTable &types, const SemType *param, const SemType *arg, InferredTypeArgs &inferred,
                     size_t by) {
    size_t i = own_index(inferred.own, param);

    if (i != SIZE_MAX) {
        const SemType *type = types.with_quals(arg->plain, arg->quals & ~param->quals);
        const SemType *&found = inferred.types[i];

        if (inferred.fixed[i]) {
            return;
        }

        // An unknown, an earlier error's or one Cove cannot tell, wins and clashes with nothing.
        if (found == nullptr || is_unknown(type)) {
            found = type;
            inferred.by[i] = by;
        } else if (!same_arguments({found}, {type}) && inferred.clash == SIZE_MAX) {
            inferred.clash = i;
            inferred.clash_by = by;
            inferred.clash_type = type;
        }

        return;
    }

    // An argument of unknown type, after an error or one Cove cannot tell, gives its unknown to each type parameter its
    // parameter holds, so settle_type_args stays silent or says why rather than finding them undecided.
    if (is_unknown(arg)) {
        for (const SemType *part : type_parts(param)) {
            match_type_args(types, part, arg, inferred, by);
        }

        return;
    }

    bool same_shape = param->kind == arg->kind && param->params.size() == arg->params.size() &&
                      (param->kind != SemKind::Tag || param->tag->sym == arg->tag->sym);
    std::vector<const SemType *> params = type_parts(param);
    std::vector<const SemType *> args = type_parts(arg);

    for (size_t part = 0; same_shape && part < std::min(params.size(), args.size()); part++) {
        match_type_args(types, params[part], args[part], inferred, by);
    }
}

} // namespace

/**
 * Infer the type arguments of `own`, the type parameters of the function called by `call`, from its arguments (spec
 * 8.3): first from those that are no constants, then from the containers beside a slice parameter, whose conversion is
 * an error, and then from the constants, each for what those before left undecided. A constant whose parameter's type is
 * a type parameter an earlier pass decided is a fitted constant, which check_call_arguments then holds to that type.
 *
 * @param function - the function's type, the type parameters of its impl, or a trait's `Self`, already put in.
 * @param names - the declaration whose parameter names the call's named arguments spell (declaration_of).
 * @param out - receives every type argument, defaults included, as lower_type_args and fill_type_defaults give them.
 * @returns false after an error, or where an argument's type is the silent unknown.
 */
bool Checker::infer_type_args(const Expr &call, const SemType *function, const std::vector<TypeParam> &own,
                              const Decl &names, std::vector<const SemType *> &out) {
    const SemType *pointer = _types.decayed(function);

    if (pointer->kind != SemKind::Pointer || pointer->base->kind != SemKind::Function) {
        return false;
    }

    const std::vector<const SemType *> &params = pointer->base->params;
    InferredTypeArgs inferred{own, std::vector<const SemType *>(own.size()), std::vector<size_t>(own.size(), SIZE_MAX),
                              std::vector<bool>(own.size()), {}, std::vector<size_t>(own.size(), SIZE_MAX), &params};
    // A method's `self` takes no argument written in `x.m(…)`, but the first of `Tr::m(p, …)` (spec 3.4).
    size_t skipped = call.lhs->kind == ExprKind::Member && names.has_self ? 1 : 0;
    size_t first_named = call.args.size() - call.called->arg_names.size();

    // A named argument takes part by its parameter's name (spec 7.16); one not finished takes none.
    auto parameter_of = [&](size_t i) {
        const ArgName *named = i < first_named ? nullptr : &call.called->arg_names[i - first_named];
        auto found = named != nullptr ? std::ranges::find(names.type->params, named->name.name,
                                                          [](const Param &param) { return param.name.name; })
                                      : names.type->params.end();

        return named == nullptr ? skipped + i
               : named->finished ? static_cast<size_t>(found - names.type->params.begin())
                                 : SIZE_MAX;
    };

    for (Expr *arg : call.args) {
        check_expr(arg);
    }

    // A call with too few or too many arguments is reported as one with its type arguments written is (spec 7.6).
    if (check_argument_count(&call, *pointer->base, skipped, &names)) {
        return false;
    }

    // The passes, in order: the values, the containers, which must not decide before a value that converts, the constants.
    for (int pass : {0, 1, 2}) {
        for (size_t i = 0; i < call.args.size(); i++) {
            const Expr *arg = call.args[i];
            size_t at = parameter_of(i);

            // The arguments of `...`, and a type, which check_call_arguments reports, decide nothing.
            if (at >= params.size() || arg->kind == ExprKind::TypeArg) {
                continue;
            }

            const SemType *element = slice_element(params[at]);
            const SemType *container = element != nullptr ? sliced_container(arg) : nullptr;

            if (pass != (container != nullptr ? 1 : decides_late(arg) ? 2 : 0)) {
                continue;
            }

            if (is_pointer(params[at]) && !is_pointer(_types.decayed(arg->sem)) && !address_example(arg).empty()) {
                inferred.objects.push_back(i);
            }

            size_t given = own_index(own, _types.without_quals(params[at]));

            if (pass == 2 && given != SIZE_MAX && inferred.fixed[given]) {
                inferred.fitting.emplace_back(i, given);
            }

            if (given != SIZE_MAX && (converts_to_str(arg) || strip_parens(arg)->kind == ExprKind::StringLiteral)) {
                inferred.texts[given] = std::min(inferred.texts[given], i);
            }

            // An array beside a slice parameter is matched by its element (spec 7.14), and so is a container, for the
            // conversion's error, which shows its slice.
            const SemType *held = element != nullptr && arg->sem->kind == SemKind::Array ? arg->sem->base : nullptr;
            held = container != nullptr ? container->tag->type_args[0] : held;
            match_type_args(_types, held != nullptr ? element : params[at],
                            held != nullptr ? held : _types.without_quals(_types.decayed(arg->sem)), inferred, i);
        }

        inferred.via.resize(own.size(), {SIZE_MAX, nullptr});
        decide_by_bounds(_impls, _types, own, inferred.types, &inferred.via);

        // A parameter a bound decided is decided by the argument that decided the bound's parameter, in turn.
        for (size_t j = 0; j < own.size(); j++) {
            for (size_t k = j; inferred.by[j] == SIZE_MAX && inferred.via[k].first != SIZE_MAX;) {
                k = inferred.via[k].first;
                inferred.by[j] = inferred.by[k];
            }

            inferred.fixed[j] = inferred.types[j] != nullptr;
        }
    }

    return settle_type_args(call, inferred, names.name.name, out);
}

/**
 * decide_by_bounds' step for `bound`, of the decided parameter `j`: true if it filled an entry. With `why`, for an
 * impl's parameters, it leaves open a type too deep for a type argument, which ends a chain of ever larger decided
 * types (spec 8.5, 8.6), and gives each parameter it leaves open that reason, or the reason of a cut-off that answered
 * the bound's question no where the bound's arguments name the parameter.
 */
static bool decide_by_bound(const ImplTable &table, TypeTable &types, const std::vector<TypeParam> &params,
                            std::vector<const SemType *> &args, size_t j, const NamePath &bound,
                            std::vector<std::pair<size_t, const Symbol *>> *via, std::vector<std::string> *why) {
    std::string before = std::exchange(table.cut_off, "");
    // An unknown decided type, an earlier error's or one Cove cannot tell, gives its unknown.
    std::optional<std::vector<const SemType *>> implemented =
        is_unknown(args[j]) ? std::optional(std::vector(bound.type_arg_types.size(), args[j]))
                            : implemented_arguments(table, types, args[j], *bound.to.sym());
    std::string cut = std::exchange(table.cut_off, std::move(before));
    // A scratch inference, so a bound only fills what is open and its clashes are never recorded.
    InferredTypeArgs found{params, std::vector<const SemType *>(params.size()),
                           std::vector<size_t>(params.size(), SIZE_MAX), std::vector<bool>(params.size()), {}};
    bool filled = false;

    for (size_t k = 0; implemented.has_value() && k < implemented->size(); k++) {
        match_type_args(types, bound.type_arg_types[k], (*implemented)[k], found, 0);
    }

    for (size_t i = 0; i < params.size(); i++) {
        if (args[i] != nullptr) {
            continue;
        }

        bool deep = why != nullptr && found.types[i] != nullptr && nests_too_deep(found.types[i]);
        auto names = [&](const SemType *type) { return holds(type, params[i]); };

        if (found.types[i] == nullptr || deep) {
            if (why != nullptr && (*why)[i].empty() && (deep || std::ranges::any_of(bound.type_arg_types, names))) {
                (*why)[i] = deep ? "an impl's parameter '" + params[i].name.name + "', which trait '" +
                                       bound.to.sym()->name + "' decides, would nest more than " +
                                       std::to_string(MAX_TYPE_ARGUMENT_DEPTH) + " levels deep"
                                 : cut;
            }

            continue;
        }

        args[i] = found.types[i];
        filled = true;

        if (via != nullptr) {
            (*via)[i] = {j, bound.to.sym()};
        }
    }

    return filled;
}

void decide_by_bounds(const ImplTable &table, TypeTable &types, const std::vector<TypeParam> &params,
                      std::vector<const SemType *> &args, std::vector<std::pair<size_t, const Symbol *>> *via,
                      std::vector<std::string> *why) {
    std::vector<bool> asked(params.size());

    for (bool changed = true; std::exchange(changed, false);) {
        for (size_t j = 0; j < params.size(); j++) {
            // A decided parameter's bounds are asked once, as their answers depend on its type alone.
            if (args[j] == nullptr || asked[j]) {
                continue;
            }

            asked[j] = true;

            for (const NamePath &bound : params[j].bounds) {
                // Once nothing is left open, no impl is asked.
                if (bound.to.sym() != nullptr && std::ranges::find(args, nullptr) != args.end()) {
                    changed |= decide_by_bound(table, types, params, args, j, bound, via, why);
                }
            }
        }
    }
}

size_t undecided_parameter(const std::vector<TypeParam> &params, const std::vector<const SemType *> &args) {
    for (size_t i = 0; i < params.size(); i++) {
        auto names = [&](const SemType *type) { return holds(type, params[i]); };

        for (size_t j = 0; args[i] == nullptr && j < params.size(); j++) {
            for (const NamePath &bound : params[j].bounds) {
                if (args[j] != nullptr && std::ranges::any_of(bound.type_arg_types, names)) {
                    return i;
                }
            }
        }
    }

    return static_cast<size_t>(std::ranges::find(args, nullptr) - args.begin());
}

std::string undecided_by_bounds(const ImplTable &table, TypeTable &types, const std::vector<TypeParam> &params,
                                const std::vector<const SemType *> &args, size_t open) {
    auto holds_open = [&](const SemType *type) { return holds(type, params[open]); };

    for (size_t j = 0; j < params.size(); j++) {
        const SemType *decided = args[j];

        for (const NamePath &bound : params[j].bounds) {
            const Symbol *trait = bound.to.sym();

            if (decided == nullptr || trait == nullptr || std::ranges::none_of(bound.type_arg_types, holds_open)) {
                continue;
            }

            std::string before = std::exchange(table.cut_off, "");
            std::optional<std::vector<const SemType *>> implemented =
                implemented_arguments(table, types, decided, *trait);
            std::string cut = std::exchange(table.cut_off, std::move(before));
            std::string type = "'" + describe_type(decided) + "', the type of '" + params[j].name.name + "', ";

            const TraitFunctions *impl = functions_of(table, decided).implemented(*trait);

            return implemented.has_value()
                       ? type + "implements '" + trait->name + spelled_args(*implemented) +
                             "', which does not match '" + trait->name + spelled_args(bound.type_arg_types) + "'"
                   : !cut.empty()                    ? cut
                   : decided->kind == SemKind::Param ? type + "has no bound naming trait '" + trait->name + "'"
                   : impl != nullptr ? type + "has an impl of trait '" + trait->name + "' that does not apply to it"
                                     : type + "does not implement trait '" + trait->name + "'";
        }
    }

    return "it has no default";
}

/** The addresses of the arguments `objects` of `call`, or "" where the call with them, checked, has a problem. */
std::string Checker::call_with_addresses(const Expr &call, const std::vector<size_t> &objects) {
    auto copy = [this](const Expr &expr) { return &(*made_expr(expr.kind, expr.loc) = expr); };
    Expr *tried = copy(call);
    tried->lhs = copy(*call.lhs);
    tried->sem = tried->lhs->sem = nullptr;
    std::string shown;

    for (size_t i : objects) {
        Expr *address = tried->args.edit()[i] = made_expr(ExprKind::Unary, call.args[i]->loc);
        address->op = "&";
        address->lhs = call.args[i];
        shown += (shown.empty() ? "" : " and ") + address_example(call.args[i]);
    }

    std::vector<Diagnostic> found;
    DiagnosticScope scope(found, loc_at(*call.loc.file, call.begin), loc_at(*call.loc.file, call.end));
    Scoped allowed(_at.multi_value_call, tried);

    return !shown.empty() && !is_unknown(check_expr(tried)) && found.empty() ? shown : "";
}

/** True if `bound` is a trait of std::ops whose operators compare two values, `Eq` or `Ord` (spec 8.8). */
static bool compares_values(const NamePath &bound) {
    const OperatorTrait *row = bound.to.sym() != nullptr ? find_operator_trait(*bound.to.sym()) : nullptr;

    return row != nullptr && row->compares;
}

/** True if parameter `i` of `found`, all decided, compares the address of a string literal of `call` (spec 8.3). */
static bool compares_literal(const Expr &call, const InferredTypeArgs &found, size_t i) {
    // The literal's character type; `void` for a `?:` of it and a `void *`.
    const SemType *text = found.texts[i] == SIZE_MAX ? nullptr : strip_parens(call.args[found.texts[i]])->sem->base;

    return text != nullptr && !is_void(text) && is_pointer(found.types[i]) &&
           same_type(found.types[i]->base, text) && std::ranges::any_of(found.own[i].bounds, compares_values);
}

/**
 * The ending of compares_literal's error: the call with `Str`, left out where it may not compile or be the right one,
 * as where `str`, what `Str` means in the module, is something else than std::string's.
 */
static std::string text_fix(const NameMeaning &str, const Expr &call, const InferredTypeArgs &args) {
    const Expr *callee = strip_parens(call.lhs);
    const std::string &source = callee->loc.file->text;
    size_t eol = source.find('\n', callee->begin);
    size_t open = source.find('(', callee->end);  // past the callee's own parentheses, as in `(ops::compare)("b", "a")`
    bool right = eol >= callee->end && (str.cove.empty() ? !str.c->visible : is_std(str.sym(), "std::string", "Str"));
    std::string list;

    for (size_t i = 0; i < args.own.size(); i++) {
        bool text = compares_literal(call, args, i);
        const SemType *type = is_pointer(args.types[i]) ? args.types[i]->base : args.types[i];
        // `Str` fits no `Slice<T>` of C strings.
        auto fits = [&](const SemType *p) { return !text || own_index(args.own, p) == i || !holds(p, args.own[i]); };
        // A prefixed literal is no `Str`, a struct's name may need its module's, and another's bounds are not checked.
        right = right && (text ? type->builtin == BuiltinKind::Char : args.own[i].bounds.empty()) &&
                (type->kind == SemKind::Builtin || type->kind == SemKind::Param) && !is_void(args.types[i]) &&
                std::ranges::all_of(args.own[i].bounds, compares_values) && std::ranges::all_of(*args.params, fits);
        list += (list.empty() ? "" : ", ") + (text ? "Str" : describe_type(args.types[i]));
    }

    auto literal = [](const Expr *arg) { return strip_parens(arg)->kind == ExprKind::StringLiteral; };
    bool shown = eol >= call.end && std::ranges::all_of(call.args, literal);

    return (!right ? "" : "; to compare texts, write '" + source.substr(callee->begin, callee->end - callee->begin) +
                              "<" + list + (shown ? ">" + source.substr(open, call.end - open) + "'" : ">(…)', with "
                              "'string::view(s)' for a C string 's' given as a 'Str'")) + " (spec 8.3)";
}

/**
 * Finish the inference of `inferred` for `call` of the function `name` (spec 8.3): each parameter no argument decided
 * takes its default; then the first of these is reported, with the call to write: an argument whose type Cove cannot
 * tell, two arguments giving one parameter different types, a parameter that nothing decides, an argument giving a type
 * that cannot be a type argument, or a string literal whose address the function would compare. Then records the ending
 * of each fitted constant's 7.13 error in `_fitting_constants`.
 *
 * @param out - receives every type argument.
 * @returns false after an error, or where an argument or a default gave the silent unknown, an earlier error's.
 */
bool Checker::settle_type_args(const Expr &call, InferredTypeArgs &inferred, const std::string &name,
                               std::vector<const SemType *> &out) {
    std::vector<const SemType *> &types = inferred.types;
    size_t first_named = call.args.size() - call.called->arg_names.size();

    for (size_t i = 0; i < types.size(); i++) {
        types[i] = types[i] != nullptr ? types[i] : inferred.own[i].default_sem;
    }

    // A named argument is named as it is written (spec 7.16).
    auto label = [&](size_t i) {
        return i < first_named ? "argument " + std::to_string(i + 1)
                               : "argument '." + call.called->arg_names[i - first_named].name.name + "'";
    };

    // The call with its type arguments written, `int` for one that has no type, holds one Cove does not know or cannot
    // be a type argument.
    auto example = [&] {
        std::string list;

        for (const SemType *type : types) {
            bool usable = type != nullptr && !holds_unknown(type) && unusable_type_argument(type, true).empty();
            list += (list.empty() ? "" : ", ") + (usable ? describe_type(type) : std::string("int"));
        }

        return "'" + name + "<" + list + ">(…)'";
    };

    auto fail = [&](const Loc &loc, size_t i, const std::string &why, const std::string &addresses = "") {
        error(loc, "cannot infer type parameter '" + inferred.own[i].name.name + "' of '" + name + "': " + why +
                       (addresses.empty() ? "; write the type arguments after its name, as in " + example()
                                          : "; where the parameter is a pointer, pass " + addresses) + " (spec 8.3)");

        return false;
    };

    auto unusable = [&](size_t i) {
        return fail(call.args[inferred.by[i]]->loc, i,
                    label(inferred.by[i]) + " gives '" + describe_type(types[i]) +
                        "', which cannot be a type argument: " + unusable_type_argument(types[i], true));
    };

    // An unknown type ends inference before anything it may clash with: silently after the error that left it, an
    // argument's or a default's at its declaration, else saying that Cove cannot tell the argument's type.
    auto unknown = std::ranges::find_if(types, [](const SemType *type) { return type != nullptr && is_unknown(type); });
    auto at = static_cast<size_t>(unknown - types.begin());

    if (unknown != types.end()) {
        return !(*unknown)->reason.empty() && inferred.by[at] != SIZE_MAX && unusable(at);
    }

    if (size_t i = inferred.clash; i != SIZE_MAX) {
        return fail(call.args[inferred.clash_by]->loc, i,
                    label(inferred.by[i]) + " gives '" + describe_type(types[i]) + "' and " +
                        label(inferred.clash_by) + " gives '" + describe_type(inferred.clash_type) + "'");
    }

    if (auto missing = std::ranges::find(types, nullptr); missing != types.end()) {
        auto open = static_cast<size_t>(missing - types.begin());

        return fail(callee_ident(&call).loc, open,
                    "no argument decides it, and " + undecided_by_bounds(_impls, _types, inferred.own, types, open),
                    call_with_addresses(call, inferred.objects));
    }

    for (size_t i = 0; i < types.size(); i++) {
        if (inferred.by[i] != SIZE_MAX && !unusable_type_argument(types[i], true).empty()) {
            return unusable(i);
        }

        if (compares_literal(call, inferred, i)) {
            error(call.args[inferred.texts[i]]->loc,
                  label(inferred.texts[i]) + " of '" + name + "' passes a text in quotes, but '" +
                      inferred.own[i].name.name + "' is '" + describe_type(types[i]) + "', which '" +
                      std::ranges::find_if(inferred.own[i].bounds, compares_values)->to.sym()->name +
                      "' compares by address" + text_fix(meaning(*_at.module, "", "Str"), call, inferred));

            return false;
        }
    }

    for (auto [arg, j] : inferred.fitting) {
        auto [decided, trait] = inferred.via[j];
        // A bound decided it: the decided type implements the bound's trait, by its impl or, a parameter, its bound.
        std::string from = trait == nullptr ? label(inferred.by[j])
                                            : "'" + describe_type(types[decided]) + "', the type of '" +
                                                  inferred.own[decided].name.name + "', which implements '" +
                                                  trait->name +
                                                  spelled_args(*implemented_arguments(_impls, _types, types[decided],
                                                                                      *trait)) +
                                                  "'";
        _fitting_constants[call.args[arg]] = "; '" + inferred.own[j].name.name + "' of '" + name + "' is '" +
                                             describe_type(types[j]) + "', from " + from +
                                             ", so the constant must keep its value; write " + example() +
                                             " to convert it as C does";
    }

    out = std::move(types);

    return true;
}

/**
 * True if `arg` decides a type parameter only where no other argument does (spec 8.3): after parentheses and unary `+`
 * and `-`, a literal, or a constant constant_value evaluates, as an enumerator, a `constexpr` object or a macro with a
 * value.
 */
bool Checker::decides_late(const Expr *arg) {
    const Expr *leaf = strip_parens(arg);

    while (leaf->kind == ExprKind::Unary && (leaf->op == "+" || leaf->op == "-")) {
        leaf = strip_parens(leaf->lhs);
    }

    constexpr std::array<ExprKind, 6> LITERALS = {ExprKind::IntLiteral,    ExprKind::FloatLiteral,
                                                  ExprKind::CharLiteral,   ExprKind::StringLiteral,
                                                  ExprKind::BoolLiteral,   ExprKind::NullptrLiteral};

    return std::ranges::find(LITERALS, leaf->kind) != LITERALS.end() ||
           constant_value(arg).state != ConstantValue::State::None;
}

} // namespace cove
