// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <optional>

#include "sema/check_internal.h"
#include "sema/fixes.h"
#include "sema/names.h"
#include "support/diag.h"

// Composed fields (spec 5.1) and designated initializers, which resolve promoted names and are checked against the type
// they initialize (spec 5.5).

namespace cove {

namespace {

/** The place in a list's own array, whose elements have one type, at an index Cove cannot compute: past any other. */
constexpr uint64_t UNTOLD_INDEX = UINT64_MAX / 2;

/** True if every member or element of `frame` has an item; never for an array of unknown length or place. */
bool finished(const InitFrame &frame) {
    return frame.count.has_value() && frame.next >= *frame.count && frame.next < UNTOLD_INDEX;
}

/** Move `frame` past the member or element an item filled; a union's items fill one member (C23 6.7.11p18). */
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
 * The member or element `cursor` points to, as a message names it: `'e'`, `'in.a'` or `'[2].key'`, as C's designators
 * write it without the first `.`, `'[…]'` for an UNTOLD_INDEX, or an anonymous struct or union member.
 */
std::string place_name(const InitCursor &cursor) {
    const InitFrame &top = cursor.frames.back();
    std::string path;

    if (top.element == nullptr && top.members[top.next].name.empty()) {
        bool is_union = top.members[top.next].type->tag->kind == TagKind::Union;

        return is_union ? "the anonymous union" : "the anonymous struct";
    }

    for (const InitFrame &frame : cursor.frames) {
        if (frame.element != nullptr) {
            path += "[" + (frame.next < UNTOLD_INDEX ? std::to_string(frame.next) : "…") + "]";
        } else if (!frame.members[frame.next].name.empty()) {
            path += "." + frame.members[frame.next].name;
        }
    }

    return "'" + path.substr(path.starts_with(".") ? 1 : 0) + "'";
}

/** The text of `item` as written. */
std::string written(const Initializer &item) {
    return item.loc.file->text.substr(item.loc.offset, item.end - item.loc.offset);
}

/** True for `{0}`, a list of the one item `0`, C's zero initializer for any object (C23 6.7.11). */
bool is_zero_list(const Initializer &list) {
    const InitItem *only = list.items.size() == 1 ? &list.items.front() : nullptr;
    const Expr *value = only != nullptr && only->designators.empty() ? only->value->expr : nullptr;

    return value != nullptr && value->kind == ExprKind::IntLiteral && value->text == "0";
}

/**
 * True for a type Cove cannot tell whether it is an aggregate: unknown and no scalar libclang read, or a parameter
 * without the bound `ops::Float`, whose arguments are scalars.
 */
bool is_unseen(const SemType *type) {
    return is_unknown(type) ? type == nullptr || !type->scalar : type->kind == SemKind::Param && !is_float_param(type);
}

/** True for a type an item without braces initializes as one value: a scalar, also one Cove does not model. */
bool takes_one_item(const SemType *type) {
    return !is_unseen(type) && !is_aggregate(type);
}

/** True if the object of `frames`, a list's, may hold a Str or slice, whose first field C would give a pointer. */
bool place_matters(const std::vector<InitFrame> &frames) {
    return frames.empty() || (frames[0].element != nullptr && !takes_one_item(frames[0].element)) ||
           !std::ranges::all_of(frames[0].members, takes_one_item, &InitMember::type);
}

/** Why Cove cannot tell what `type`, an unseen type, is: its reason, empty after an error, or its type parameter. */
std::string unseen_reason(const SemType *type) {
    if (type != nullptr && type->kind == SemKind::Param) {
        return "the type '" + type->param->name.name + "' is a type parameter, which a generic body cannot look into";
    }

    return type != nullptr ? type->reason : "";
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

} // namespace

bool is_aggregate(const SemType *type) {
    return is_record(type) || type->kind == SemKind::Array || type->kind == SemKind::Vector ||
           type->kind == SemKind::Matrix;
}

/**
 * True if the expression `value`, checked, initializes an object of the aggregate type `aggregate` whole, without
 * braces and without brace elision: a value of its type, a string literal for a `Str` (spec 7.7), what converts to a
 * slice, or a `?:` for a slice, which convert_to_item converts branch by branch (7.14), or for an array a string
 * literal of its element type, or of a character type for an array of one (C23 6.7.11p15, p21), or a macro C takes as
 * the object's initializer, as one that expands to a brace list or to such a literal (initializer_answer).
 */
bool Checker::fills_whole(const SemType *aggregate, Expr *value) {
    const SemType *element = slice_element(aggregate);

    bool slice = element != nullptr &&
                 (converts_to_slice(value, element) || strip_parens(value)->kind == ExprKind::Conditional);

    // A string literal is an array of integers, for which C takes no other array.
    bool text = aggregate->kind == SemKind::Array && is_integer(aggregate->base) &&
                aggregate->base->builtin != BuiltinKind::Bool;
    const MacroAnswer *macro = initializer_answer(value, aggregate, text);

    if ((is_std_str(aggregate) ? converts_to_str(value) : slice) || (macro != nullptr && macro->value != nullptr)) {
        return true;
    }

    if (aggregate->kind != SemKind::Array) {
        // A vector of as many lanes converts, or is that conversion's error (spec 7.11).
        bool vector = aggregate->kind == SemKind::Vector && value->sem->kind == SemKind::Vector;

        return same_type(value->sem, aggregate) || (vector && value->sem->lanes == aggregate->lanes);
    }

    const Expr *literal = strip_parens(value);
    bool untold = macro == nullptr && text && uses_macro(literal);
    const SemType *type = literal->kind == ExprKind::StringLiteral || untold ? literal->sem : nullptr;
    bool array = type != nullptr && type->kind == SemKind::Array;
    bool characters = array && is_character(type->base) && is_character(aggregate->base);

    return array && (same_type(type->base, aggregate->base) || characters);
}

/**
 * The first item of `list`, for an array `target`, where it initializes that whole as without the braces, as in
 * `{ "abc" }` (C23 6.7.11p15), more items being past its end; else null.
 */
Expr *Checker::whole_item(const Initializer &list, const SemType *target) {
    bool positional = target != nullptr && target->kind == SemKind::Array && !list.items.empty() &&
                      list.items[0].designators.empty();
    Expr *item = positional ? list.items[0].value->expr : nullptr;
    bool text = item != nullptr && (strip_parens(item)->kind == ExprKind::StringLiteral || uses_macro(item));

    return text && check_expr(item)->kind == SemKind::Array && fills_whole(target, item) ? item : nullptr;
}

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

/**
 * The cursor at the start of a brace list for an object of type `target`, null when an error left it unknown;
 * `instance` is as frame_for's.
 */
InitCursor Checker::start_cursor(const SemType *target, const TagInfo *instance) {
    InitCursor cursor;

    if (is_unseen(target)) {
        cursor.lost = unseen_reason(target);
    } else {
        cursor.frames.push_back(frame_for(target, instance));
    }

    return cursor;
}

/**
 * The members of `tag` that positional items fill, in order, as the module views them: each field, and for a run of
 * fields one anonymous member gives, that member (C23 6.7.3.2p15).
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
 * The frame of an object of type `type` that a brace list fills: an array's elements, a struct's or union's members,
 * or a scalar in braces as its one element (C23 6.7.11p12). `instance` is the instance whose struct holds the object,
 * whose arguments an anonymous member's types, written with the generic's parameters, take (spec 8.5).
 */
InitFrame Checker::frame_for(const SemType *type, const TagInfo *instance) {
    InitFrame frame;
    frame.type = type;

    if (type->kind == SemKind::Array) {
        frame.element = type->base;
        frame.count = type->length;
    } else if (type->kind == SemKind::Matrix) {    // a matrix's columns, as an array of them (spec 7.17)
        frame.element = type->base;
        frame.count = type->lanes;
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
 * Push the frame of `type`, the top frame's next member or element, which a designator enters; false,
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
 * Place item `index` of `list` at the top frame's next member or element, and move past it (C23 6.7.11p18); the type it
 * initializes, or null past the end, which the C compiler reports, or where Cove stops following the list. An item
 * without braces for an aggregate is an error unless it fills it whole, as Cove rejects brace elision, except in `{0}`;
 * where Cove cannot tell whether it needs braces, or it is several in a struct (several_items), it says so, and the
 * rest of the list is passed to C as written.
 */
const SemType *Checker::place_value(InitCursor &cursor, Initializer &list, size_t index) {
    Initializer &value = *list.items[index].value;

    while (cursor.frames.size() > 1 && finished(cursor.frames.back())) {
        cursor.frames.pop_back();
        advance(cursor.frames.back());
    }

    if (finished(cursor.frames.back())) {
        return nullptr;
    }

    InitFrame &frame = cursor.frames.back();
    const SemType *sub = subobject(frame);
    const SemType *item = value.is_list || is_zero_list(list) ? nullptr : check_expr(value.expr);

    if (item == nullptr || takes_one_item(sub) || fills_whole(sub, value.expr)) {
        if ((cursor.frames.size() > 1 || frame.element == nullptr) && several_items(value.expr) == true) {
            cursor.lost = "the item on line " + std::to_string(value.loc.line()) + ", '" + written(value) +
                          "', may be more than one to C";

            return nullptr;
        }

        advance(frame);

        return sub;
    }

    const SemType *unseen = is_unseen(sub) ? sub : is_unseen(item) ? item : nullptr;
    std::string reason = unseen != nullptr ? unseen_reason(unseen) : "";
    std::string fix;
    std::vector<Edit> braces;
    size_t at = index;

    // Where Cove cannot tell whether the item is elision, the list from here is C's, warned about where it matters.
    cursor.lost = reason.empty() ? "" : "the item on line " + std::to_string(value.loc.line()) + " may fill " +
                                            place_name(cursor) + " or need braces of its own, as " + reason;

    if (unseen == nullptr && !braced_fix(sub, frame.instance, list, at, fix, braces)) {
        fix = "{ " + written(value) + ", … }";
        braces.clear();
    }

    if (unseen == nullptr) {
        error(value.loc, place_name(cursor) + " needs braces of its own, as Cove rejects C's brace elision (C23 "
                                              "6.7.11): write '" + fix + "' for it (spec 5.5)");
        offer(*_at.module, "Add the braces", braces);
    }

    return nullptr;
}

/**
 * Append to `text` the items C's brace elision gives an object of type `type`, from item `at` on, the item that starts
 * it and the positional items after it (C23 6.7.11p21), with braces around each aggregate they fill, and move `at` past
 * them; false when Cove cannot count them. `braces` receives an insertion for each brace, and `instance` is as
 * frame_for's.
 */
bool Checker::braced_fix(const SemType *type, const TagInfo *instance, const Initializer &list, size_t &at,
                         std::string &text, std::vector<Edit> &braces) {
    const Initializer &item = *list.items[at].value;
    const SemType *value = item.is_list ? nullptr : check_expr(item.expr);
    size_t start = at;

    if (several_items(item.expr) != true && (value == nullptr || takes_one_item(type) || fills_whole(type, item.expr))) {
        text += written(item);
        at++;

        return true;
    }

    bool countable = type->kind == SemKind::Array ? type->length.has_value() : type->kind != SemKind::Vector;

    // A vector's lanes are counted as written and a vector item spreads (spec 7.11), which C's elision does not do.
    if (is_unseen(type) || is_unseen(value) || takes_one_item(type) || !countable) {
        return false;
    }

    InitFrame frame = frame_for(type, instance);
    text += "{ ";
    braces.push_back({.at = item.loc, .text = "{ "});

    while (!finished(frame) && at < list.items.size() && (at == start || list.items[at].designators.empty())) {
        text += at == start ? "" : ", ";

        if (!braced_fix(subobject(frame), frame.instance, list, at, text, braces)) {
            return false;
        }

        advance(frame);
    }

    text += " }";
    braces.push_back({.at = loc_at(*item.loc.file, list.items[at - 1].value->end), .text = " }"});

    return true;
}

/**
 * The type a positional item, item `index` of `list`, initializes, moving the cursor past it (C23 6.7.11p18); null
 * when unknown. An item right after a promoted designator is an error, because C would continue inside the composed
 * field (spec 5.5). Where the place is unknown for a reason, the first item whose meaning depends on it, a
 * brace list, an array or a pointer where a member may be a Str or slice (place_matters), is warned about.
 */
const SemType *Checker::positional_type(InitCursor &cursor, Initializer &list, size_t index) {
    Initializer &value = *list.items[index].value;

    if (cursor.after_promoted != nullptr) {
        error(value.loc, "a positional initializer cannot follow the promoted designator '." +
                             cursor.after_promoted->name + "'; designate it as well (spec 5.5)");

        cursor.after_promoted = nullptr;
        cursor.lost = "";

        return nullptr;
    }

    bool placed = value.is_list || _types.decayed(check_expr(value.expr))->kind == SemKind::Pointer;

    if (cursor.lost.has_value() && !cursor.lost->empty() && placed && place_matters(cursor.frames)) {
        warning(value.loc, "Cove cannot tell which member or element this item initializes, so it is passed to C as "
                           "written: " + *cursor.lost + " (spec 5.5)");

        cursor.lost = "";
    }

    return cursor.lost.has_value() ? nullptr : place_value(cursor, list, index);
}

/**
 * Point `cursor` at the place a designated item's resolved `steps` name, from the list's own object (C23 6.7.11p19);
 * false, with `cursor.lost` set, when it cannot: empty where the C compiler reports the designator, else the reason.
 * `loc` is the first designator's.
 */
bool Checker::follow_steps(InitCursor &cursor, const Loc &loc, const std::vector<DesignatedStep> &steps) {
    std::string subject = "the designator on line " + std::to_string(loc.line());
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
 * anonymous member's members as its own (C23 6.7.3.2p15); false if no member has it.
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

/**
 * Check a brace list for an object of type `target` (null when unknown), item by item (spec 5.5, 7.11); `instance` is
 * the instance whose struct holds the object, for an anonymous member's list (frame_for).
 */
void Checker::check_initializer_list(Initializer &list, const SemType *target, const TagInfo *instance) {
    list.columns = target != nullptr && target->kind == SemKind::Matrix;

    if (target != nullptr && target->kind == SemKind::Vector) {
        check_vector_list(list, target);

        return;
    }

    bool whole = whole_item(list, target) != nullptr;
    InitCursor cursor = start_cursor(whole ? nullptr : target, instance);
    std::vector<DesignatedFields> designated;

    for (size_t index = 0; index < list.items.size(); index++) {
        InitItem &item = list.items.edit()[index];

        for (Designator &designator : item.designators) {
            check_expr(designator.index);
        }

        const SemType *type = nullptr;

        if (item.designators.empty()) {
            type = whole && index == 0 ? target : positional_type(cursor, list, index);
        } else {
            DesignatedFields resolved;
            type = designated_type(item, target, resolved);

            // A designator starts from the list's own object, and the items after it continue from its place (C23
            // 6.7.11p19).
            if (!cursor.frames.empty()) {
                cursor.lost = resolved.lost;

                if (!cursor.lost && follow_steps(cursor, resolved.first, resolved.steps)) {
                    type = place_value(cursor, list, index);
                }
            }

            cursor.after_promoted = resolved.promoted_at;
            designated.push_back(std::move(resolved));
        }

        if (item.value->is_list) {
            check_initializer_list(*item.value, type, cursor.frames.empty() ? nullptr : cursor.frames.back().instance);
        } else {
            // `{0}`'s 0 fills the first scalar of any object, wherever C's elision takes it (C23 6.7.11).
            check_initializer(item.value, is_zero_list(list) ? nullptr : type);
        }
    }

    check_whole_and_promoted(designated);
}

/**
 * Check a brace list for a vector of type `target` (spec 7.11), each item against the lane type. A vector item without
 * designators spreads its lanes, which must be of the lane type where a type parameter is involved (spec 8.4), its
 * value held in a temporary unless it names a variable that is not volatile or is a swizzle; without designators, the
 * items may give no more lanes than `target` has.
 */
void Checker::check_vector_list(Initializer &list, const SemType *target) {
    size_t given = 0;
    bool designated = false;

    for (InitItem &item : list.items) {
        for (Designator &designator : item.designators) {
            check_expr(designator.index);
        }

        check_initializer(item.value, item.value->is_list ? target->base : nullptr);
        Expr *value = item.value->expr;
        bool spreads = !item.value->is_list && item.designators.empty() && value->sem->kind == SemKind::Vector;

        if (spreads) {
            check_type_parameter_conversion(target->base, value->sem->base, value->loc);

            if (!same_lanes(target->base, value->sem->base)) {
                const SemType *lanes = _types.vector(_types.without_quals(target->base), value->sem->lanes);
                error(value->loc, "'" + describe_type(value->sem) + "' gives no lanes of '" + describe_type(target) +
                                      "', which are of another type; " + lanes_advice(value->sem, lanes) +
                                      " (spec 7.11)");
            }
        } else if (!item.value->is_list) {
            convert_value(value, target->base, value->loc);
        }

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
        std::string subject = "the designator on line " + std::to_string(loc.line());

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
        bool indexed = current->kind == SemKind::Array || current->kind == SemKind::Matrix;

        if (!index && indexed && !out.lost && item.designators.size() > 1) {
            out.lost = subject + " has an index Cove cannot compute";
        }

        // A matrix the list's own braces do not open keeps its columns in its struct's array `c` (spec 7.17).
        designator.composed_path = current != target && current->kind == SemKind::Matrix ? "c" : "";
        current = indexed ? current->base : nullptr;
        recording = recording && record_index(index || item.designators.size() > 1 ? index : UNTOLD_INDEX, out);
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
        report_member_lookup(designator.field, record, found, nullptr, NameUse::Field);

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
