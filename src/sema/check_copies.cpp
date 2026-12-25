// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <ranges>
#include <unordered_set>

#include "sema/check_internal.h"
#include "support/diag.h"

namespace cove {

/** `args` as a type argument list, `<const int, long>`, or empty when there are none. */
std::string spelled_args(const std::vector<const SemType *> &args) {
    std::string text;

    for (const SemType *arg : args) {
        text += (text.empty() ? "<" : ", ") + describe_type(arg);
    }

    return text.empty() ? "" : text + ">";
}

namespace {

/** True if `use` names its copy whatever the body around it is copied for: no type parameter in its arguments. */
bool is_concrete(const CopyUse &use) {
    return std::ranges::none_of(use.args, holds_param) && (use.receiver == nullptr || !holds_param(use.receiver));
}

/**
 * The copy as messages name it: `std::sort::swap<const int>` for a function, `List<const int>::push` for a generic
 * impl's function, with its own arguments after, and impl_function_spelling's form for any other impl function.
 */
std::string copy_spelling(TypeTable &types, const CopiedFunction &copy) {
    const Symbol &function = *copy.function;
    const std::vector<TypeParam> *head = function.impl_type_params();
    auto own = copy.args.begin() + static_cast<std::ptrdiff_t>(head != nullptr ? head->size() : 0);
    const SemType *type =
        head != nullptr ? owner_instance(types, *function.impl->type, {copy.args.begin(), own}) : nullptr;
    std::string owner = head != nullptr            ? without_keyword(describe_type(type)) + "::" + function.name
                        : function.impl != nullptr ? impl_function_spelling(function)
                                                   : function.module->name + "::" + function.name;

    return owner + spelled_args({own, copy.args.end()});
}

/** A copy the walk reached: `from` is the step whose body made the use at `loc`. */
struct CopyStep {
    CopiedFunction copy;
    size_t from = 0;
    Loc loc;
};

} // namespace

/** Record that the body assigns to `target`: each type parameter it holds by value needs a modifiable argument. */
void Checker::note_assigned(const SemType *target, const Loc &loc) {
    for (const SemType *held : held_types(target)) {
        if (held->kind == SemKind::Param && (held->quals & QUAL_CONST) == 0) {
            note_copy_need(*held->param, nullptr, false, loc);
        }
    }
}

void Checker::note_copy_need(const TypeParam &param, const SemType *target, bool to_self, const Loc &loc) {
    _copy_facts[_at.function].needs.push_back(CopyNeed{&param, target, to_self, loc});
}

/** Record a generic use: a concrete one is checked on its own (check_copy_needs), any other from each copy. */
void Checker::note_copy_use(CopyUse use) {
    (is_concrete(use) ? _copy_roots : _copy_facts[_at.function].uses).push_back(std::move(use));
}

/**
 * Record a `to_self` need for each `T *` without `const` that the bound's method `declared`, called by `call` on a
 * `bound_type`, takes as a `Self *`: its `self` unless it is const or a temporary, whose copy is unqualified (spec
 * 3.4), and each argument for a `Self *` parameter.
 */
void Checker::note_self_pointers(const Expr *call, const Decl &declared, const SemType *bound_type,
                                 const Symbol &trait) {
    const SemType *self_pointer = _types.pointer_to(_types.type_param(trait.trait_def->self_param));
    const std::vector<const SemType *> &params = decl_type(&declared)->params;

    for (size_t i = call->receiver == ReceiverKind::Temporary ? 1 : 0; i < params.size() && i <= call->args.size();
         i++) {
        const SemType *given = i == 0 ? _types.pointer_to(bound_type) : _types.decayed(call->args[i - 1]->sem);
        bool writable_param = given->kind == SemKind::Pointer && given->base->kind == SemKind::Param &&
                              (given->base->quals & QUAL_CONST) == 0;

        if (params[i] == self_pointer && writable_param) {
            note_copy_need(*given->base->param, nullptr, true, i == 0 ? call->lhs->member.loc : call->args[i - 1]->loc);
        }
    }
}

void Checker::check_copy_needs() {
    for (const CopyUse &root : _copy_roots) {
        Enter use(*this, {.module = spelling_module(root.loc)});
        check_copies_of(root);
    }
}

/**
 * Walk the copies `root` makes depth-first, each once, and report the first too deep for spec 8.5 at the generic
 * endless_generic_of names (endless_copy); when none is and one breaks a need, walk them again breadth-first and report
 * the nearest such one: an error at the root, a note per use on the way, and one where the body needs it (spec 8.4).
 */
void Checker::check_copies_of(const CopyUse &root) {
    std::vector<CopyStep> steps;
    CopySet seen;
    CopyChain chain;
    bool breaks = false;
    const Symbol *endless = endless_copy(root, {}, seen, chain, breaks);

    if (endless != nullptr) {
        error(endless->loc, endless_instantiation(*endless));
    }

    if (endless != nullptr || !breaks) {
        return;
    }

    seen.clear();

    // A function that is not generic is ordinary code.
    auto reach = [&](const CopyUse &use, const Substitution &substitution, size_t from) {
        std::optional<CopiedFunction> copy = copied_by(use, substitution);

        if (copy && copy->function->is_generic() && seen.insert({copy->function, copy->args}).second) {
            steps.push_back(CopyStep{*copy, from, use.loc});
        }
    };

    reach(root, {}, 0);

    // steps grows while it is read, so it is read by index.
    for (size_t i = 0; i < steps.size(); i++) {
        Substitution substitution = bind_function_type_args(*steps[i].copy.function, steps[i].copy.args);
        const CopyFacts &facts = _copy_facts[steps[i].copy.function->definition];

        for (const CopyNeed &need : facts.needs) {
            std::string broken = broken_need(need, substitution);

            if (broken.empty()) {
                continue;
            }

            error(root.loc, "'" + copy_spelling(_types, steps[0].copy) + "' cannot be copied: it " + broken);
            std::vector<size_t> path;

            for (size_t at = i; at != 0; at = steps[at].from) {
                path.push_back(at);
            }

            for (size_t at : std::views::reverse(path)) {
                note(steps[at].loc, "through '" + copy_spelling(_types, steps[at].copy) + "', used here");
            }

            std::string does = need.assertion != nullptr                 ? "asserts"
                               : need.target == nullptr && !need.to_self ? "assigns"
                                                                         : "converts";
            note(need.loc, "'" + copy_spelling(_types, steps[i].copy) + "' " + does + " here");

            return;
        }

        for (const CopyUse &use : facts.uses) {
            reach(use, substitution, i);
        }
    }
}

/**
 * The generic spec 8.5's error names for the first copy too deep that `use` makes with `substitution` put in
 * (endless_generic_of, given the chain to it: `chain`, the root's copy first, each with the use that made it); null
 * when no copy is too deep. The copies are walked depth-first, each once (`seen`), so that copies that branch reach the
 * limit in as many steps as it is deep. Sets `breaks` when a copy met needs of its arguments what they lack (spec 8.4).
 */
const Symbol *Checker::endless_copy(const CopyUse &use, const Substitution &substitution, CopySet &seen,
                                    CopyChain &chain, bool &breaks) {
    std::optional<CopiedFunction> copy = copied_by(use, substitution);

    if (!copy || !copy->function->is_generic()) {
        return nullptr;
    }

    if (std::ranges::any_of(copy->args, nests_too_deep)) {
        std::vector<GenericCopy> copies;

        for (const auto &[made_by, entered] : chain) {
            copies.push_back({entered->first, entered->second});
        }

        copies.push_back({copy->function, copy->args});

        std::map<std::pair<const CopyUse *, CopySet::value_type>, std::optional<CopiedFunction>> resolved;

        // The use that made copy i + 1, resolved from copy i's generic with `args` put in, as the walk resolves it,
        // once for each use, generic and arguments, as the stretches of a generic make the same ones again.
        auto step = [&](size_t i, const std::vector<const SemType *> &args) {
            const CopyUse &next = i + 1 < chain.size() ? *chain[i + 1].first : use;
            auto [entry, is_new] = resolved.try_emplace({&next, {copies[i].generic, args}});

            if (is_new) {
                entry->second = copied_by(next, bind_function_type_args(*copies[i].generic, args));
            }

            const std::optional<CopiedFunction> &made = entry->second;

            return made && made->function == copies[i + 1].generic ? std::optional(made->args) : std::nullopt;
        };

        return endless_generic_of(_types, copies, step);
    }

    auto [entered, is_new] = seen.insert({copy->function, copy->args});

    if (!is_new) {
        return nullptr;
    }

    chain.emplace_back(&use, entered);
    Substitution inner = bind_function_type_args(*copy->function, copy->args);
    const CopyFacts &facts = _copy_facts[copy->function->definition];
    auto broken = [&](const CopyNeed &need) { return !broken_need(need, inner).empty(); };
    breaks = breaks || std::ranges::any_of(facts.needs, broken);

    for (const CopyUse &next : facts.uses) {
        if (const Symbol *endless = endless_copy(next, inner, seen, chain, breaks)) {
            return endless;
        }
    }

    chain.pop_back();

    return nullptr;
}

/**
 * The copy `use` makes with `substitution` put in, as Instances::copy_name and bound_callee find it: for a bound's
 * method or an operator, the function of the impl for the receiver of the trait called_by_bound names, its instance's
 * arguments first when its impl is generic; none when no impl or function is found.
 */
std::optional<CopiedFunction> Checker::copied_by(const CopyUse &use, const Substitution &substitution) {
    std::vector<const SemType *> args;
    const Symbol *function = use.function;

    if (use.trait != nullptr) {
        const SemType *receiver = _types.without_quals(_types.substitute(use.receiver, substitution));
        BoundCall called = called_by_bound(_impls, _types, use.receiver, *use.trait, use.method, substitution);
        function = called.trait != nullptr ? trait_function(_impls, receiver, *called.trait, called.method) : nullptr;

        if (function == nullptr) {
            return std::nullopt;
        }

        std::optional<std::vector<const SemType *>> decided =
            impl_arguments(_impls, _types, *function->impl, receiver);

        if (!decided.has_value()) {
            return std::nullopt;
        }

        args = std::move(*decided);
    }

    for (const SemType *arg : use.args) {
        args.push_back(_types.substitute(arg, substitution));
    }

    return copied_function(_impls, _types, *function, std::move(args));
}

/**
 * What `need` finds wrong with its argument in `substitution`, as the clause after "it" with its spec reference; empty
 * when nothing is.
 */
std::string Checker::broken_need(const CopyNeed &need, const Substitution &substitution) {
    if (need.assertion != nullptr) {
        const Expr *message = need.assertion->assert_message;
        Enter copy(*this, {.module = spelling_module(need.loc), .copy_args = &substitution});
        ConstantValue value = constant_value(need.assertion->assert_cond);

        return value.state != ConstantValue::State::Known || value.value != 0
                   ? ""
                   : "fails a 'static_assert'" + (message != nullptr ? ", " + literal_text(*message) : "") +
                         " (spec 8.4)";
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
                                           : types + TRANSPARENT_UNION_RULE;
    }

    auto bound = substitution.find(need.param);

    if (bound == substitution.end()) {
        return "";
    }

    const SemType *arg = bound->second;

    if (need.target == nullptr && !need.to_self) {
        std::string why = (arg->quals & QUAL_CONST) != 0 ? "is const" : "has a const member";

        return modifiable(arg) ? "" : "assigns to a '" + describe_type(arg) + "', which " + why + " (spec 8.4)";
    }

    const SemType *target =
        need.to_self ? _types.pointer_to(_types.without_quals(arg)) : _types.substitute(need.target, substitution);
    // C converts an `_Atomic T *` to `void *` without a diagnostic, but not to the impl's `Self *`.
    bool discards = (arg->quals & ~target->base->quals & (need.to_self ? ~0 : ~QUAL_ATOMIC)) != 0;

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
        auto bits = [this](const Decl *decl) {
            return decl->name.name.empty() && constant_count(decl->bit_width, nullptr) != 0;
        };

        return std::ranges::any_of(group->decls, bits) ||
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
