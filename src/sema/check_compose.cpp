// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <optional>

#include "sema/check_internal.h"
#include "sema/names.h"
#include "support/diag.h"

// Composed fields (spec 5.1) and designated initializers, which resolve promoted names and are checked against the type
// they initialize (spec 5.5).

namespace cove {

namespace {

/** True if every member or element of `frame` has an item; never for an array of unknown length. */
bool finished(const InitFrame &frame) {
    return frame.count.has_value() && frame.next >= *frame.count;
}

/** Move `frame` past the member or element an item filled; a union's items fill one member (C23 6.7.10p17). */
void advance(InitFrame &frame) {
    bool is_union = frame.type->kind == SemKind::Tag && frame.type->tag->kind == TagKind::Union;
    frame.next = is_union ? *frame.count : frame.next + 1;
}

/** The type of the member or element `frame` fills next. */
const SemType *subobject(const InitFrame &frame) {
    return frame.element != nullptr ? frame.element : frame.members[frame.next].type;
}

/** True for the character types, `char`, `signed char` and `unsigned char` (C23 6.2.5). */
bool is_character(const SemType *type) {
    BuiltinKind kind = type->builtin;
    bool character = kind == BuiltinKind::Char || kind == BuiltinKind::SignedChar || kind == BuiltinKind::UnsignedChar;

    return type->kind == SemKind::Builtin && character;
}

/**
 * True if the expression `value` initializes an object of the aggregate type `aggregate` whole, where otherwise brace
 * elision would give it to the first member or element: a value of its type, or for an array a string literal of its
 * element type, or of a character type for an array of one (C23 6.7.10p15, p20).
 */
bool fills_whole(const SemType *aggregate, const Expr *value) {
    if (aggregate->kind != SemKind::Array) {
        return same_type(value->sem, aggregate);
    }

    const Expr *literal = strip_parens(value);
    const SemType *type = literal->kind == ExprKind::StringLiteral ? literal->sem : nullptr;
    bool array = type != nullptr && type->kind == SemKind::Array;
    bool characters = array && is_character(type->base) && is_character(aggregate->base);

    return array && (same_type(type->base, aggregate->base) || characters);
}

/** Where `cursor` points, as C's designators write it, `.e.key` or `[2].key`; an anonymous member adds none. */
std::string designator_path(const InitCursor &cursor) {
    std::string path;

    for (const InitFrame &frame : cursor.frames) {
        if (frame.element != nullptr) {
            path += "[" + std::to_string(frame.next) + "]";
        } else if (!frame.members[frame.next].name.empty()) {
            path += "." + frame.members[frame.next].name;
        }
    }

    return path;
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

/** Append an index designator's element to `out.steps`; false if its index is not known, which ends the path. */
bool record_index(std::optional<uint64_t> index, DesignatedFields &out) {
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

/**
 * Give `value` the place the top frame of `cursor` points to, and move past it. A literal converted to Str there,
 * `after_elision` or in a place brace elision reached, records the place's designators, since C would read its brace
 * list as the enclosing aggregate's, and gcc 13 as a vector's after an elided one (spec 7.7). A 3-lane vector's fourth
 * lane, which C stores and brace elision fills, is an error (spec 7.11).
 */
void take_place(InitCursor &cursor, Initializer &value, bool after_elision) {
    InitFrame &frame = cursor.frames.back();

    if (frame.type->kind == SemKind::Vector && frame.next >= frame.type->lanes) {
        error(value.loc, "this item fills the hidden fourth lane of '" + describe_type(frame.type) +
                             "', which C stores but Cove does not count; give the vector its own braces (spec 7.11)");
    }

    bool elided = (after_elision || cursor.frames.size() > 1) && !value.is_list && value.expr->str_literal != nullptr;
    value.placed_at = elided ? designator_path(cursor) : "";
    advance(frame);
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

/** The cursor at the start of a brace list for an object of type `target`, null when an error left it unknown. */
InitCursor Checker::start_cursor(const SemType *target) {
    InitCursor cursor;

    if (target == nullptr) {
        cursor.lost = "";
    } else if (is_unknown(target) && !target->scalar) {
        cursor.lost = "its type is one Cove cannot see";
    } else if (target->kind == SemKind::Param) {
        cursor.lost = "its type is type parameter '" + target->param->name.name +
                      "', which a generic body cannot look into";
    } else {
        cursor.frames.push_back(frame_for(target, nullptr));
    }

    return cursor;
}

/**
 * The members of `tag` that positional items fill, in order, as the module views them: each field, and for a run of
 * fields one anonymous member gives, that member (C23 6.7.2.1p15).
 */
std::vector<InitMember> Checker::init_members(TagInfo &tag) {
    std::vector<InitMember> members;
    const std::vector<Field> *fields = fields_of(tag);
    const TagInfo *run = nullptr;  // the anonymous member of the field before

    if (fields == nullptr) {
        return members;
    }

    for (const Field &field : *fields) {
        if (field.anonymous == nullptr) {
            members.push_back(InitMember{field.name, view(field.type)});
        } else if (field.anonymous != run) {
            members.push_back(InitMember{"", view(_types.tag_type(*field.anonymous))});
        }

        run = field.anonymous;
    }

    return members;
}

/**
 * The frame of an object of type `type` that a brace list fills: an array's elements, a vector's stored lanes, a
 * struct's or union's members, or a scalar in braces as its one element (C23 6.7.10p12). `instance` is the instance
 * whose struct holds the object, whose arguments an anonymous member's types, written with the generic's parameters,
 * take (spec 8.5).
 */
InitFrame Checker::frame_for(const SemType *type, const TagInfo *instance) {
    InitFrame frame;
    frame.type = type;

    if (type->kind == SemKind::Array || type->kind == SemKind::Vector) {
        frame.element = type->base;
        frame.count = type->kind == SemKind::Array ? type->length : stored_lanes(type->lanes);
    } else if (is_record(type)) {
        frame.instance = type->tag->type_args.empty() ? instance : type->tag;
        frame.members = init_members(*type->tag);
        frame.count = frame.members.size();
    } else {
        frame.element = type;
        frame.count = 1;
    }

    if (frame.instance != nullptr && frame.instance != type->tag) {
        const TagInfo &holder = *frame.instance;
        Substitution substitution = bind_type_params(holder.def->type_params, holder.type_args);

        for (InitMember &member : frame.members) {
            member.type = _types.substitute(member.type, substitution);
        }
    }

    return frame;
}

/**
 * Push the frame of `type`, the top frame's next member or element, which brace elision or a designator enters; false,
 * with the reason in `cursor.lost`, for an array whose length Cove cannot compute, which `subject` goes into.
 */
bool Checker::push_frame(InitCursor &cursor, const SemType *type, const std::string &subject) {
    if (type->kind == SemKind::Array && !type->length.has_value()) {
        cursor.lost = subject + " goes into an array whose length Cove cannot compute";

        return false;
    }

    cursor.frames.push_back(frame_for(type, cursor.frames.back().instance));

    return true;
}

/**
 * Place `value`, an item, at the top frame's next member or element, which brace elision enters until it reaches the
 * one the item initializes (C23 6.7.10p20), and move past it; the type it initializes, or null past the end, which the
 * C compiler reports, or when its place becomes unknown, with the reason in `cursor.lost`.
 */
const SemType *Checker::place_value(InitCursor &cursor, Initializer &value) {
    std::string item = "the item on line " + std::to_string(value.loc.line);
    bool after_elision = cursor.frames.size() > 1;  // the items before it left the place in an elided aggregate

    for (;;) {
        while (cursor.frames.size() > 1 && finished(cursor.frames.back())) {
            cursor.frames.pop_back();
            advance(cursor.frames.back());
        }

        if (finished(cursor.frames.back())) {
            return nullptr;
        }

        const SemType *sub = subobject(cursor.frames.back());
        bool aggregate = is_record(sub) || sub->kind == SemKind::Array || sub->kind == SemKind::Vector;

        if (!value.is_list && is_unknown(sub) && !sub->scalar) {
            cursor.lost = item + " initializes a member or element whose type Cove cannot see";

            return nullptr;
        }

        if (!value.is_list && aggregate) {
            check_expr(value.expr);
            convert_literal_to_str(value.expr, sub);
        }

        if (value.is_list || !aggregate || fills_whole(sub, value.expr)) {
            take_place(cursor, value, after_elision);

            return sub;
        }

        if (is_unknown(value.expr->sem) && !value.expr->sem->scalar) {
            cursor.lost = item + " has a type Cove cannot see, so it may fill '" + describe_type(sub) +
                          "' or start brace elision into it";

            return nullptr;
        }

        if (!push_frame(cursor, sub, item)) {
            return nullptr;
        }
    }
}

/**
 * The type a positional item of a brace list initializes, moving the cursor past it (C23 6.7.10p17); null when unknown.
 * An item right after a promoted designator is an error, because C would continue inside the composed field (spec
 * 5.5). Where the place is unknown for a reason, the first item whose meaning depends on it, a literal that would
 * become a Str or a brace list, is warned about.
 */
const SemType *Checker::positional_type(InitCursor &cursor, Initializer &value) {
    if (cursor.after_promoted != nullptr) {
        error(value.loc, "a positional initializer cannot follow the promoted designator '." +
                             cursor.after_promoted->name + "'; designate it as well (spec 5.5)");

        cursor.after_promoted = nullptr;
        cursor.lost = "";

        return nullptr;
    }

    check_expr(value.expr);

    if (cursor.lost.has_value() && !cursor.lost->empty() && (value.is_list || converts_to_str(value.expr))) {
        warning(value.loc, "Cove cannot tell which member or element this item initializes, so it is passed to C as "
                           "written: " + *cursor.lost + " (spec 5.5)");

        cursor.lost = "";
    }

    return cursor.lost.has_value() ? nullptr : place_value(cursor, value);
}

/**
 * Point `cursor` at the place a designated item's resolved `steps` name, from the list's own object (C23 6.7.10p18);
 * false, with `cursor.lost` set, when it cannot: empty where the C compiler reports the designator, else the reason.
 * `loc` is the first designator's.
 */
bool Checker::follow_steps(InitCursor &cursor, const Loc &loc, const std::vector<DesignatedStep> &steps) {
    std::string subject = "the designator on line " + std::to_string(loc.line);
    cursor.frames.resize(1);

    for (const DesignatedStep &step : steps) {
        if (&step != &steps.front() && !push_frame(cursor, subobject(cursor.frames.back()), subject)) {
            return false;
        }

        if (step.field == nullptr) {
            cursor.frames.back().next = step.index;
        }

        if (step.field != nullptr ? !enter_member(cursor, step.field->name) : finished(cursor.frames.back())) {
            cursor.lost = "";

            return false;
        }
    }

    return true;
}

/**
 * Point the top frame of `cursor` at its member `name`, entering the anonymous member that holds it, as C names an
 * anonymous member's members as its own (C23 6.7.2.1p15); false if no member has it.
 */
bool Checker::enter_member(InitCursor &cursor, const std::string &name) {
    auto holds = [&](const InitMember &member) {
        const std::vector<Field> *fields = member.name.empty() ? fields_of(*member.type->tag) : nullptr;

        return fields != nullptr && std::ranges::find(*fields, name, &Field::name) != fields->end();
    };

    for (;;) {
        InitFrame &frame = cursor.frames.back();
        auto named = std::ranges::find(frame.members, name, &InitMember::name);
        auto anonymous = named != frame.members.end() ? named : std::ranges::find_if(frame.members, holds);

        if (anonymous == frame.members.end()) {
            return false;
        }

        frame.next = static_cast<uint64_t>(anonymous - frame.members.begin());

        if (anonymous == named) {
            return true;
        }

        cursor.frames.push_back(frame_for(anonymous->type, frame.instance));
    }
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
            type = positional_type(cursor, *item.value);
        } else {
            DesignatedFields resolved;
            type = designated_type(item, target, resolved);

            // A designator starts from the list's own object, and the items after it continue from its place (C23
            // 6.7.10p18).
            if (!cursor.frames.empty()) {
                cursor.lost = resolved.lost;

                if (!cursor.lost && follow_steps(cursor, resolved.first, resolved.steps)) {
                    type = place_value(cursor, *item.value);
                }
            }

            cursor.after_promoted = resolved.promoted_at;
            designated.push_back(std::move(resolved));
        }

        check_initializer(item.value, type);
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

/**
 * The type a designated item initializes, walking its designators from `target`; null when unknown or invalid. Where
 * Cove cannot follow them, `out.lost` says why: a member whose type it cannot see or an index it cannot compute, or
 * nothing after an error.
 */
const SemType *Checker::designated_type(InitItem &item, const SemType *target, DesignatedFields &out) {
    const Designator &front = item.designators.front();
    out.first = front.is_field ? front.field.loc : front.index->loc;

    const SemType *current = target;
    const SemType *blind = nullptr;  // the type Cove cannot tell that the designators went into, for the names after it
    bool recording = true;

    for (Designator &designator : item.designators) {
        Loc loc = designator.is_field ? designator.field.loc : designator.index->loc;
        std::string subject = "the designator on line " + std::to_string(loc.line);

        // With nothing to look into, the rest prints as written, which a macro of the file reaches; a designator names
        // a field, whatever an earlier error left unknown.
        if (is_unknown(current)) {
            blind = current != nullptr ? current : blind;

            if (designator.is_field) {
                check_written_member(designator.field, nullptr, false, blind);
            }

            if (current != nullptr && !out.lost) {
                out.lost = subject + " goes into a member whose type Cove cannot see";
            }

            current = nullptr;

            continue;
        }

        if (designator.is_field) {
            current = is_record(current) ? designated_field(designator, current, out, recording) : nullptr;

            continue;
        }

        std::optional<uint64_t> index = constant_count(designator.index);

        if (!index && current->kind == SemKind::Array && !out.lost) {
            out.lost = subject + " has an index Cove cannot compute";
        }

        current = current->kind == SemKind::Array ? current->base : nullptr;
        recording = recording && record_index(index, out);
    }

    const Field *last = out.steps.empty() ? nullptr : out.steps.back().field;
    out.is_whole = recording && current != nullptr && last != nullptr && last->is_composed;

    if (current == nullptr && !out.lost) {
        out.lost = "";  // after an error, or a designator the C compiler reports
    }

    return current;
}

/**
 * Look up a field designator in `record` like `.` does (spec 5.5), recording its composed path. While `recording`, it
 * also extends `out.steps` with the composed fields it went through and the field itself.
 */
const SemType *Checker::designated_field(Designator &designator, const SemType *record, DesignatedFields &out,
                                         bool recording) {
    const std::string &name = designator.field.name;
    MemberLookup found = lookup_member(*record->tag, designator.field, false);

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

    return view(found.field->type);
}

} // namespace cove
