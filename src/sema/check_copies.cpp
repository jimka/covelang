// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <ranges>
#include <unordered_set>

#include "sema/check_internal.h"
#include "support/diag.h"

namespace cove {

/** Record that the body assigns to `target`: each type parameter it holds by value needs a modifiable argument. */
void Checker::note_assigned(const SemType *target, const Loc &loc) {
    for (const SemType *held : held_types(target)) {
        if (held->kind == SemKind::Param && (held->quals & QUAL_CONST) == 0) {
            note_copy_need(*held->param, nullptr, loc);
        }
    }
}

void Checker::note_copy_need(const TypeParam &param, const SemType *target, const Loc &loc) {
    _copy_needs[_at.function].push_back(CopyNeed{.param = &param, .target = target, .loc = loc});
}

/**
 * Record a need of `trait` for each `T *` that the bound's method `declared`, called by `call` on a `bound_type`, takes
 * as a `Self *` or `const Self *`: its `self` unless it is a temporary, whose copy is unqualified (spec 3.4), and each
 * argument; but for a `const T *` given for a `Self *`, the body's own error.
 */
void Checker::note_self_pointers(const Expr *call, const Decl &declared, const SemType *bound_type,
                                 const Symbol &trait) {
    const SemType *self = _types.type_param(trait.trait_def->self_param);
    const std::vector<const SemType *> &params = decl_type(&declared)->params;

    for (size_t i = call->receiver == ReceiverKind::Temporary ? 1 : 0; i < params.size() && i <= call->args.size();
         i++) {
        const SemType *given = i == 0 ? _types.pointer_to(bound_type) : _types.decayed(call->args[i - 1]->sem);
        bool to_self = params[i]->kind == SemKind::Pointer && _types.without_quals(params[i]->base) == self;
        bool param_pointer = given->kind == SemKind::Pointer && given->base->kind == SemKind::Param;

        if (to_self && param_pointer && (given->base->quals & ~params[i]->base->quals & QUAL_CONST) == 0) {
            const Loc &loc = i == 0 ? call->lhs->access->member.loc : call->args[i - 1]->loc;
            _copy_needs[_at.function].push_back(CopyNeed{given->base->param, params[i], &trait, &declared, loc});
        }
    }
}

/**
 * True if C evaluates the operator `around` starts with as Cove groups it, for each macro call that has it in an
 * argument: the expansion uses the argument, and nothing takes it apart.
 */
static bool stands_in_expansions(const std::vector<const Expr *> &around) {
    for (size_t i = 1; i < around.size(); i++) {
        const Expr *call = around[i];
        auto at = static_cast<size_t>(std::ranges::find(call->args, around[i - 1]) - call->args.begin());
        const MacroAnswer *answer = call->rare->macro_answer;

        if (call->kind == ExprKind::Call && at < call->args.size() && is_expansion_call(*call) &&
            (answer == nullptr || at >= answer->accesses.size() || answer->accesses[at] == '?')) {
            return false;
        }
    }

    return std::ranges::none_of(around, taken_apart);
}

void Checker::list_copies() {
    find_copies(_program, [this](const Symbol &function, const Substitution &args) -> std::optional<BrokenNeed> {
        for (const CopyNeed &need : _copy_needs[function.definition]) {
            Enter body(*this, {.module = spelling_module(need.loc)});

            if (std::string broken = broken_need(need, args); !broken.empty()) {
                std::string does = need.assertion != nullptr ? "asserts"
                                   : need.target == nullptr  ? "assigns"
                                   : need.op.empty()         ? "converts"
                                                             : "applies '" + need.op + "'";

                return BrokenNeed{need.loc, broken, does};
            }
        }

        return std::nullopt;
    });
}

/**
 * What `need` finds wrong with its argument in `substitution`, as the clause after "it" with its spec reference; empty
 * when nothing is.
 */
std::string Checker::broken_need(const CopyNeed &need, const Substitution &substitution) {
    if (need.assertion != nullptr) {
        const Expr *message = need.assertion->assert_message;
        Enter copy(*this, {.module = spelling_module(need.loc), .copy_args = &substitution});
        _copy_object_values.clear();
        ConstantValue value = constant_value(need.assertion->assert_cond);

        return value.state != ConstantValue::State::Known || value.value != 0
                   ? ""
                   : "fails a 'static_assert'" + (message != nullptr ? ", " + literal_text(*message) : "") +
                         " (spec 8.4)";
    }

    if (!need.op.empty()) {
        const SemType *left = _types.substitute(need.target, substitution);
        const SemType *right = _types.substitute(need.value, substitution);

        return !pointers_apart(need.op, left, right) || !stands_in_expansions(need.around)
                   ? ""
                   : "applies '" + need.op + "' to '" + describe_type(left) + "' and '" + describe_type(right) +
                         "', pointers to incompatible types; cast one first (spec 7.1)";
    }

    if (need.value != nullptr) {
        const SemType *target = _types.substitute(need.target, substitution);
        const SemType *value = _types.substitute(need.value, substitution);
        ShapeRule rule = shape_rule(target, value);
        bool undecided = false;
        std::string types = "converts a '" + describe_type(value) + "' to a '" + describe_type(target) + "', and ";

        return judge_conversion(target, value, need.members, undecided) != Compatibility::No ? ""
               : rule == ShapeRule::Matrix ? types + MATRIX_CONVERSION_RULE
               : rule == ShapeRule::Vector ? types + "a vector converts only to a vector of its lane count (spec 7.11)"
               : rule == ShapeRule::Lanes  ? types + "a vector converts only to a vector of its lane type (spec 7.11)"
                                           : types + TRANSPARENT_UNION_RULE;
    }

    auto bound = substitution.find(need.param);

    if (bound == substitution.end()) {
        return "";
    }

    const SemType *arg = bound->second;

    if (need.target == nullptr) {
        std::string why = (arg->quals & QUAL_CONST) != 0 ? "is const" : "has a const member";

        return modifiable(arg) ? "" : "assigns to a '" + describe_type(arg) + "', which " + why + " (spec 8.4)";
    }

    bool to_self = need.trait != nullptr;
    const SemType *self = _types.with_quals(_types.without_quals(arg), need.target->base->quals);
    const SemType *target = to_self ? _types.pointer_to(self) : _types.substitute(need.target, substitution);
    // C converts an `_Atomic T *` to `void *` without a diagnostic, but not to the impl's `Self *`.
    bool discards = (arg->quals & ~target->base->quals & (to_self ? ~0 : ~QUAL_ATOMIC)) != 0;

    // A type that satisfies the trait as C does calls no function there, so nothing converts (spec 8.8).
    if (discards && to_self) {
        discards = bound_callee(_impls, _types, _types.type_param(*need.param), *need.trait, need.method->name.name, {},
                                substitution).how == BoundCallee::How::Function;
    }

    return discards ? "converts a '" + describe_type(_types.pointer_to(arg)) + "' to a '" + describe_type(target) +
                          "', which discards its qualifiers (spec 8.4)"
                    : "";
}

/**
 * True if `type` has size 0, which GNU C gives an array without elements, a struct or union without members, and an
 * array, struct or union of only such parts; false for an array whose length Cove does not compute, and past the
 * `depth` spec 8.5 allows, so for a type that holds itself by value or grows without end, which the backend reports.
 */
bool Checker::has_size_zero(const SemType *type, size_t depth) {
    if (type->kind == SemKind::Array) {
        return type->length == 0 || (!type->length && !type->untold_length) || has_size_zero(type->base, depth);
    }

    // clang gives an atomic object at least a byte.
    if (!is_record(type) || (type->quals & QUAL_ATOMIC) != 0 || depth > MAX_TYPE_ARGUMENT_DEPTH) {
        return false;
    }

    // An instance's definition is its generic's; a C tag has none.
    TagInfo &tag = *type->tag;
    const TagDecl *def = tag.type_args.empty() ? tag.def : _types.tag_for_symbol(*tag.sym).def;
    const std::vector<Field> *fields = fields_of(tag);
    auto empty = [&](const Field &field) { return has_size_zero(field.type, depth + 1); };

    return def == nullptr ? tag.size_zero
                          : fields != nullptr && !has_unnamed_bits(*def) && std::ranges::all_of(*fields, empty);
}

/** True if `def` or an anonymous member of it has an unnamed bit-field with bits, which its fields leave out. */
bool Checker::has_unnamed_bits(const TagDecl &def) {
    return std::ranges::any_of(def.members, [this](const DeclGroup *group) {
        const Decl *decl = group->decl;

        return (decl != nullptr && decl->name.name.empty() && constant_count(decl->bit_width, nullptr) != 0) ||
               (is_anonymous_member(*group) && has_unnamed_bits(*group->base->tag));
    });
}

/**
 * `type` and all it holds by value: an array's elements and a struct's or union's fields, each type once, but nothing
 * inside a `const` one, where C reports a write in every copy. A type that holds itself so ends too, and one that
 * grows without end stops at the depth spec 8.5 allows; the backend reports both.
 */
std::vector<const SemType *> Checker::held_types(const SemType *type) {
    std::vector<const SemType *> held{type};
    std::unordered_set<const SemType *> met{type};

    for (size_t i = 0; i < held.size() && !nests_too_deep(held[i]); i++) {
        const SemType *holder = held[i];
        auto add = [&](const SemType *part) {
            if (met.insert(part).second) {
                held.push_back(part);
            }
        };

        if ((holder->quals & QUAL_CONST) != 0) {
            continue;
        }

        if (holder->kind == SemKind::Array) {
            add(holder->base);
        } else if (const std::vector<Field> *fields = is_record(holder) ? fields_of(*holder->tag) : nullptr) {
            std::ranges::for_each(*fields, add, &Field::type);
        }
    }

    return held;
}

/** True for a type an assignment can write (C23 6.3.2.1): neither `const` itself nor holding a `const` part. */
bool Checker::modifiable(const SemType *type) {
    return std::ranges::none_of(held_types(type), [](const SemType *held) { return (held->quals & QUAL_CONST) != 0; });
}

} // namespace cove
