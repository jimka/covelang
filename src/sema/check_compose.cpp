// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <charconv>
#include <optional>
#include <string_view>

#include "sema/check_internal.h"
#include "sema/names.h"
#include "support/diag.h"

// Composed fields (spec 5.1) and designated initializers, which resolve promoted names and are checked against the type
// they initialize (spec 5.5).

namespace cove {

namespace {

/**
 * The type of the next positional item of a brace list, advancing the cursor. A positional item right after a
 * promoted designator is an error, because C would continue inside the composed field (spec 5.5).
 */
const SemType *positional_type(InitCursor &cursor, const InitItem &item) {
    if (cursor.after_promoted != nullptr) {
        error(item.value->loc, "a positional initializer cannot follow the promoted designator '." +
                                   cursor.after_promoted->name + "'; designate it as well (spec 5.5)");

        cursor.after_promoted = nullptr;
        cursor.lost = true;

        return nullptr;
    }

    if (cursor.lost) {
        return nullptr;
    }

    if (cursor.element != nullptr) {
        return cursor.element;
    }

    return cursor.next < cursor.members.size() ? cursor.members[cursor.next++].type : nullptr;
}

/** Move the cursor past a designated item: a single designator of the list's own object restarts it, as in C. */
void follow_designators(InitCursor &cursor, const InitItem &item, const DesignatedFields &resolved) {
    cursor.after_promoted = resolved.promoted_at;

    if (item.designators.size() == 1 && resolved.promoted_at == nullptr) {
        const Designator &designator = item.designators[0];

        if (!designator.is_field && cursor.element != nullptr) {
            cursor.lost = false;

            return;
        }

        for (size_t i = 0; designator.is_field && i < cursor.members.size(); i++) {
            if (cursor.members[i].name == designator.field.name) {
                cursor.next = i + 1;
                cursor.lost = false;

                return;
            }
        }
    }

    cursor.lost = true;
}

/** True if a non-list `value` for a subobject of `type` might fill it by brace elision (C11 6.7.9). */
bool might_elide_braces(const Initializer &value, const SemType *type) {
    if (value.is_list) {
        return false;
    }

    if (is_unknown(type)) {
        return true;
    }

    bool aggregate = is_record(type) || type->kind == SemKind::Array;

    return aggregate && (value.expr->sem == nullptr || !same_type(value.expr->sem, type));
}

/** `steps` as written in C, as in `outer.base` or `[0].base`. */
std::string designated_path(const std::vector<DesignatedStep> &steps) {
    std::string text;

    for (const DesignatedStep &step : steps) {
        if (step.field == nullptr) {
            text += "[" + std::to_string(step.index) + "]";
        } else {
            text += (text.empty() ? "" : ".") + step.field->name;
        }
    }

    return text;
}

/** True if `a` and `b` name the same subobject: the same field, or the same array element. */
bool same_step(const DesignatedStep &a, const DesignatedStep &b) {
    return a.field == b.field && a.index == b.index;
}

/** True if `part` goes through a composed field that `whole` initializes as a whole, with promotion inserting it. */
bool promotes_through(const DesignatedFields &part, const DesignatedFields &whole) {
    size_t length = whole.steps.size();

    return part.promoted_at != nullptr && part.steps.size() > length &&
           std::equal(whole.steps.begin(), whole.steps.end(), part.steps.begin(), same_step) &&
           part.steps[length - 1].inserted;
}

/**
 * The value of an index designator written as an integer literal, which is all the frontend can evaluate; empty for
 * any other expression (a macro, an arithmetic expression), so the mixing check skips that designator.
 */
std::optional<uint64_t> index_value(const Expr *index) {
    if (index == nullptr || index->kind != ExprKind::IntLiteral) {
        return std::nullopt;
    }

    std::string_view text = index->text;

    while (!text.empty() && std::string_view("uUlL").find(text.back()) != std::string_view::npos) {
        text.remove_suffix(1);
    }

    // C's integer literal prefixes (C23 6.4.4.1): `0x` hexadecimal, `0b` binary, a leading `0` octal.
    constexpr size_t PREFIX_LENGTH = 2;  // `0x` and `0b` are two characters
    constexpr int DECIMAL = 10;
    constexpr int HEXADECIMAL = 16;
    constexpr int BINARY = 2;
    constexpr int OCTAL = 8;

    int base = DECIMAL;
    bool has_letter_prefix = text.size() > PREFIX_LENGTH && text[0] == '0' &&
                             std::string_view("xXbB").find(text[1]) != std::string_view::npos;

    if (has_letter_prefix) {
        base = text[1] == 'x' || text[1] == 'X' ? HEXADECIMAL : BINARY;
        text.remove_prefix(PREFIX_LENGTH);
    } else if (text.size() > 1 && text[0] == '0') {
        base = OCTAL;
    }

    uint64_t value = 0;
    auto [end, status] = std::from_chars(text.data(), text.data() + text.size(), value, base);
    bool parsed = status == std::errc{} && end == text.data() + text.size() && !text.empty();

    return parsed ? std::optional<uint64_t>(value) : std::nullopt;
}

/** Append an index designator's element to `out.steps`; false if its index is not known, which ends the path. */
bool record_index(const Designator &designator, DesignatedFields &out) {
    std::optional<uint64_t> index = index_value(designator.index);

    if (index.has_value()) {
        out.steps.push_back(DesignatedStep{.index = *index});
    }

    return index.has_value();
}

/** Report each designated item that goes through a composed field another item initializes as a whole (spec 5.5). */
void check_whole_and_promoted(const std::vector<DesignatedFields> &items) {
    for (const DesignatedFields &part : items) {
        for (const DesignatedFields &whole : items) {
            if (!whole.is_whole || !promotes_through(part, whole)) {
                continue;
            }

            error(part.promoted_at->loc, "'." + part.promoted_at->name + "' is promoted through '" +
                                             designated_path(whole.steps) +
                                             "', which this initializer also initializes as a whole; use one form or "
                                             "the other (spec 5.5)");
            note(whole.first, "'" + designated_path(whole.steps) + "' is initialized as a whole here");

            break;
        }
    }
}

/** Why `type` cannot be composed, as the text that follows the type's name in the message. */
std::string composed_type_problem(const SemType *type) {
    std::string shown = describe_type(type);

    if (type->kind == SemKind::Unknown) {
        return ": its type is unknown, and compose needs a struct whose definition cove can see";
    }

    if (type->kind != SemKind::Tag || type->tag->kind != TagKind::Struct) {
        return ", which is '" + shown + "': compose needs a struct type";
    }

    if (type->quals != 0) {
        return ", which is '" + shown + "': compose needs an unqualified struct type";
    }

    return ": '" + shown + "' has no definition cove can see, and compose needs one";
}

} // namespace

/**
 * Check every `compose` member of `tag`: its type must be an unqualified struct with a definition, in Cove or in a C
 * header (spec 5.1).
 */
void Checker::check_composed_fields(const TagDecl &tag) {
    for (const DeclGroup *member : tag.members) {
        if (member->is_compose) {
            check_composed_type(*member->base);
        }
    }
}

/** Report `written`, the type of a composed field, unless it denotes a composable struct (spec 5.1). */
void Checker::check_composed_type(Type &written) {
    const SemType *type = lower_type(&written);

    if (composable_struct(type) != nullptr) {
        return;
    }

    const NamePath &path = written.kind == TypeKind::Tag ? written.tag->name : written.name;
    std::string name = (written.kind == TypeKind::Tag ? "struct " : "") + path.spelling();
    error(written.loc, "cannot compose '" + name + "'" + composed_type_problem(type) + " (spec 5.1)");
}

/** The cursor at the start of a brace list for an object of type `target`. */
InitCursor Checker::start_cursor(const SemType *target) {
    InitCursor cursor;

    if (is_unknown(target)) {
        cursor.lost = true;
    } else if (target->kind == SemKind::Array) {
        cursor.element = target->base;
    } else if (is_record(target) && target->tag->def != nullptr) {
        cursor.members = init_members(*target->tag);
    } else {
        cursor.lost = true;
    }

    return cursor;
}

/** The top-level members of `tag` that positional initializers fill, in order; a union has only its first. */
std::vector<InitMember> Checker::init_members(const TagInfo &tag) {
    std::vector<InitMember> members;
    Substitution substitution = bind_type_params(tag.def->type_params, tag.type_args);

    for (const DeclGroup *group : tag.def->members) {
        if (group->kind != GroupKind::Declarations) {
            continue;
        }

        if (is_anonymous_member(*group)) {
            members.push_back(InitMember{"", lower_tag(group->base->tag)});
        }

        for (const Decl *decl : group->decls) {
            if (!decl->name.name.empty()) {
                members.push_back(InitMember{decl->name.name, _types.substitute(lower_type(decl->type), substitution)});
            }
        }
    }

    if (tag.kind == TagKind::Union && members.size() > 1) {
        members.resize(1);
    }

    return members;
}

/** Check a brace list for an object of type `target` (null when unknown), item by item (spec 5.5, 7.11). */
void Checker::check_initializer_list(Initializer &list, const SemType *target) {
    if (target != nullptr && target->kind == SemKind::Vector) {
        check_vector_list(list, target);

        return;
    }

    InitCursor cursor = start_cursor(target);
    std::vector<DesignatedFields> designated;

    for (InitItem &item : list.items) {
        for (Designator &designator : item.designators) {
            check_expr(designator.index);
        }

        const SemType *type = nullptr;

        if (item.designators.empty()) {
            type = positional_type(cursor, item);
        } else {
            DesignatedFields resolved;
            type = designated_type(item, target, resolved);
            follow_designators(cursor, item, resolved);
            designated.push_back(std::move(resolved));
        }

        check_initializer(item.value, type);
        cursor.lost = cursor.lost || might_elide_braces(*item.value, type);
    }

    check_whole_and_promoted(designated);
}

/**
 * Check a brace list for a vector of type `target` (spec 7.11), each item against the lane type. A vector item without
 * designators spreads its lanes, its value held in a temporary unless it names a variable that is not volatile or is a
 * swizzle; without designators, the items may give no more lanes than `target` has.
 */
void Checker::check_vector_list(Initializer &list, const SemType *target) {
    size_t given = 0;
    bool designated = false;

    for (InitItem &item : list.items) {
        for (Designator &designator : item.designators) {
            check_expr(designator.index);
        }

        check_initializer(item.value, target->base);
        Expr *value = item.value->expr;
        bool spreads = !item.value->is_list && item.designators.empty() && value->sem->kind == SemKind::Vector;
        designated = designated || !item.designators.empty();
        given += spreads ? value->sem->lanes : 1;
        list.spread_type = spreads ? _types.without_quals(target) : list.spread_type;

        bool volatile_lanes = spreads && (value->sem->quals & QUAL_VOLATILE) != 0;

        if (spreads && (!names_variable(value) || volatile_lanes) && !value->swizzle) {
            hold_temporary(value, SPREAD_TEMPORARY, _types.without_quals(value->sem));
        }
    }

    if (!designated && given > target->lanes) {
        error(list.loc, "this brace list gives " + std::to_string(given) + " lanes, but '" + describe_type(target) +
                            "' has " + std::to_string(target->lanes) + " (spec 7.11)");
    }
}

/** The type a designated item initializes, walking its designators from `target`; null when unknown or invalid. */
const SemType *Checker::designated_type(InitItem &item, const SemType *target, DesignatedFields &out) {
    const Designator &front = item.designators.front();
    out.first = front.is_field ? front.field.loc : front.index->loc;

    const SemType *current = target;
    bool recording = true;

    for (Designator &designator : item.designators) {
        // With nothing to look into, the rest prints as written, which a macro of the file reaches; a designator names
        // a field, whatever an earlier error left unknown.
        if (is_unknown(current)) {
            if (designator.is_field) {
                check_written_member(designator.field, nullptr, false);
            }

            current = nullptr;

            continue;
        }

        if (designator.is_field) {
            current = is_record(current) ? designated_field(designator, current, out, recording) : nullptr;
        } else {
            current = current->kind == SemKind::Array ? current->base : nullptr;
            recording = recording && record_index(designator, out);
        }
    }

    const Field *last = out.steps.empty() ? nullptr : out.steps.back().field;
    out.is_whole = recording && current != nullptr && last != nullptr && last->is_composed;

    return current;
}

/**
 * Look up a field designator in `record` like `.` does (spec 5.5), recording its composed path. While `recording`, it
 * also extends `out.steps` with the composed fields it went through and the field itself.
 */
const SemType *Checker::designated_field(Designator &designator, const SemType *record, DesignatedFields &out,
                                         bool recording) {
    const std::string &name = designator.field.name;
    MemberLookup found = lookup_member(*record->tag, name);

    if (found.prints_as_written()) {
        check_written_member(designator.field, record->tag, false);
    }

    if (found.outcome == MemberLookup::Outcome::Method || found.outcome == MemberLookup::Outcome::Ambiguous) {
        const Symbol *function =
            found.outcome == MemberLookup::Outcome::Method ? found.function : found.candidates.front();

        error(designator.field.loc, "'" + name + "' names a function of '" + impl_type_spelling(*function->impl->type) +
                                        "', not a field; a designator names a field (spec 5.5)");

        return nullptr;
    }

    if (found.outcome != MemberLookup::Outcome::Field) {
        report_member_lookup(designator.field, record, found, nullptr);

        return nullptr;
    }

    designator.composed_path = dotted_path(found.path);
    designator.named_field = found.field;

    if (!found.path.empty() && out.promoted_at == nullptr) {
        out.promoted_at = &designator.field;
    }

    if (recording) {
        for (const Field *composed : found.path) {
            out.steps.push_back(DesignatedStep{.field = composed, .inserted = true});
        }

        out.steps.push_back(DesignatedStep{.field = found.field});
    }

    return found.field->type;
}

} // namespace cove
