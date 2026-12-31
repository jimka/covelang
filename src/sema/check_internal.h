// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <array>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "program.h"
#include "sema/check.h"
#include "sema/copies.h"
#include "sema/types.h"
#include "support/diag.h"

// Private to the type checker: the Checker class shared by check.cpp (traversal, statements, must-use),
// check_expr.cpp (expression types, auto-deref), check_type.cpp (semantic types, member lookup), check_impl.cpp
// (trait conformance, method calls), check_compose.cpp (composed fields, designated initializers) and
// check_results.cpp (multiple return values), check_inline.cpp (inlining), check_constant.cpp (the values of integer
// constants), check_exact.cpp ([[exact]] parameters), check_infer.cpp (type-argument inference), check_c_names.cpp
// (Cove's C names against the C files) and check_copies.cpp (what generic bodies need of their type arguments).

namespace cove {

/**
 * An integer constant expression's value as the checker knows it (spec 7.13): Known, None for an expression that is no
 * constant Cove evaluates, or why a constant has no value Cove can give: C leaves it undefined (Undefined), C leaves it
 * to the implementation, which may choose differently from another (Implementation), or Cove does not evaluate what it
 * depends on (Unevaluated).
 */
struct ConstantValue {
    enum class State : uint8_t { None, Known, Undefined, Implementation, Unevaluated };
    State state = State::None;
    WideInt value = 0;              // Known
    const SemType *type = nullptr;  // Known: its C type, an integer builtin or an enum
};

/** An enumerator's value for its readers (spec 7.13), and as the C compiler has it, which its enum's type needs. */
struct EnumeratorValue {
    ConstantValue value{};          // Cove's, or in_c where that is `exact`; its type is Checker::enumerator_type
    std::optional<WideInt> in_c{};  // none for a value C or Cove cannot tell
    const SemType *type = nullptr;  // its type (C23 6.7.3.3), inside its enum until that is decided; or why no in_c
    bool exact = true;              // in_c is a constant to clang, the same wherever the enumerator stands
};

/**
 * Names in [[exact]] messages: `argument 2 of 'same'`, `its [[exact]] parameter` and `argument`, or a default's; and
 * for a constant of an inferred call (spec 8.3), what was inferred and the call to write, put before the citation.
 */
struct ExactNames { std::string value; std::string parameter; std::string noun; std::string fix = ""; };

struct InferredTypeArgs;  // check_infer.cpp: what inference has found for one call's type parameters (spec 8.3)

/**
 * The byte of a character constant without a prefix that holds one byte or one escape sequence, `'a'`, `'\n'` or
 * `'\xC3'` (C23 6.4.4.5); nullopt for any other, as `'ab'`, `'é'` or `L'a'`.
 */
std::optional<unsigned char> single_character(std::string_view text);

/**
 * The code point of the one character of a prefixed character constant, `u'é'`, `L'\x41'` (C23 6.4.4.5), written as a
 * simple, octal, hexadecimal or universal escape, or one UTF-8 sequence; nullopt for no character or several.
 */
std::optional<uint32_t> prefixed_character(std::string_view text);

/** The length of an unprefixed string literal: its pieces' bytes and a null (C23 6.4.5); nullopt for a malformed one. */
std::optional<uint64_t> string_length(const Expr &literal);

/** Report that `value`, the constant at `leaf`, has no value if C gives one of `state` none (spec 7.13); true if so. */
bool report_no_value(const Expr *leaf, ConstantValue::State state, const std::string &value);

/**
 * The declaration whose parameters a call of `function` names, marks and defaults: a trait impl's function's is its
 * trait's (spec 3.3, 7.16) where both have `self` or neither and as many parameters, else its own; null for a callee
 * that is no Cove function (spec 7.13).
 */
const Decl *declaration_of(const Symbol *function);

/** Whether parameter `index` of the function `decl` declares, a method's `self` being 0, is [[exact]]. */
bool exact_parameter(const Decl *decl, size_t index);

/** The first type parameter `type` is or holds, through pointers, function types and instances; else null. */
const SemType *type_param_in(const SemType *type);

/**
 * The struct whose impl an operator trait's operator with the operand types `left` and `right`, either null, calls
 * (spec 8.8): `left` when it is a struct, else `right` when it is one, else null.
 */
const SemType *operator_struct(const SemType *left, const SemType *right);

/** True for a struct, union, array or vector type, whose initializer list item needs braces of its own (spec 5.5). */
bool is_aggregate(const SemType *type);

/** What `expr` is under parentheses and unary `-` and `+`, each `-` toggling `sign` between empty and `-`. */
const Expr *under_signs(const Expr *expr, std::string &sign);

/**
 * The number literal `expr` is, under parentheses and unary `-` or `+`, of a type a `T` may take, and no unsigned one
 * under `-`; else null (spec 8.4).
 */
const Expr *adoptable_literal(const Expr *expr);

/**
 * True if `float` keeps the floating literal `text`, of type `float` or `double`, finite, and nonzero unless it is zero
 * (spec 8.4).
 */
bool float_keeps_literal(std::string_view text);

/** True if Checker::convert_to_item would convert `expr`, checked and not converted, to a `Str` (spec 7.7). */
bool converts_to_str(const Expr *expr);

/** True if Checker::convert_to_item converts `expr`, checked, to a slice of `element` (spec 7.14). */
bool converts_to_slice(const Expr *expr, const SemType *element);

/** True if `expr`, checked, is an lvalue by C's rules (C23 6.3.2.1). */
bool is_lvalue(const Expr *expr);

/** True if `decl`, or without one `param`, has no attribute C sees and no `alignas`, so that its type says all of it. */
bool is_plain(const Decl *decl, const Param *param);

/** The type of the object `.m` or `->m` reads its member of, after auto-deref (spec 4.1). */
const SemType *member_object(const Expr *member);

/** True if `type` is or holds a struct, union or enum, through pointers, arrays and functions. */
bool holds_tag(const SemType *type);

/** True if `arg`, a macro argument or a part of one, is kept as written: not looked up by C, or not checked by its role. */
bool kept_as_written(const Expr *arg);

/**
 * True if C must see a block's tag to read `type`: it is such a tag or made of one, as a pointer to it or a struct
 * without a name that has a member of it, whose fields are built.
 */
bool needs_block_tag(const SemType *type);

/** An expression being checked (Checker::check_expr), and the one whose check needs it. */
struct Checking {
    const Expr *expr = nullptr;
    const Checking *outer = nullptr;
};

/** The C a question writes before its probe for the Cove names, types and locals it reaches (spec 2.4). */
struct MacroQuestion {
    std::vector<TagInfo *> tags;     // the Cove tags its arguments reach (CQuestion::tags)
    std::vector<TagInfo *> defined;  // those it defines: held by value, reached through a
                                     // value's pointers, or without a name
    std::string declarations;        // `struct main__Node;` per tag with a name
    std::string definitions;         // `struct main__Node { … };` or `typedef struct { … } main__Pair;` per defined
                                     // tag, inner ones first
    std::string block_declarations;  // the same of the tags that only a block declares, whose names a header may have too,
    std::string block_definitions;   // and of those made of them, as a struct without a name that has one
    std::string stand_ins;           // `typedef struct vec_point __cove_arg_0;` per stand-in (add_stand_in)
    size_t stand_in_count = 0;
    std::string locals;              // the stand-ins of the locals an expansion names, first in the function's body
    std::string subject;             // what a constant is written for, `the value of 'N'`; empty in other questions
    std::unordered_map<const void *, std::string> objects;  // by Decl or Param, its value or its name in `locals`
    bool unevaluated = false;        // what is being written is an operand of `sizeof`
    std::string unwritten;           // what it holds whose value C may need but a stand-in lacks; empty for none
    bool for_constant = false;       // a stand-in took the place of an operand that may be a constant
    bool exact = true;               // all it writes for Cove's part is as the program has it
    bool asks_constant = false;      // it asks `__builtin_constant_p`, whose answer an initializer decides
    bool standing = false;           // what it asks about is written where it stands, as the program prints it
    bool split = false;              // in it, what it writes is in the argument of a macro that takes that apart
    const Checking *checking = nullptr;  // the operator asked about, marked, and what holds it; for `standing`
    const Initializer *counted = nullptr;  // the brace list it asks the number of items of; null in its designators
    bool unaligned = false;          // an object in it may have an alignment that its stand-in lacks
    bool folds = false;              // clang may fold what it asks about, so a `const` number has its initializer
    bool declaring = false;          // about a call that declares names, whose unknown arguments are `__cove_any__`
    const SemType *blocking = nullptr;  // the unknown or generic type of what the question cannot write

    /** Block the question for `why`, unless an earlier reason does; null blocks nothing. */
    void block(const SemType *why) {
        blocking = blocking != nullptr ? blocking : why;
    }

    /** Note if an object, or another value, `is_exact`: its text, attributes or place change no count of items. */
    void add_value(bool is_exact, bool object = true) {
        unaligned = unaligned || (object && !is_exact);  // but for an alignment (asked_length)
        exact = exact && (is_exact || counted != nullptr);
    }

    /** True when it writes nothing inexact, and no `__builtin_constant_p` that may read a stand-in's initializer. */
    bool written_exactly() const {
        return exact && !(asks_constant && stand_in_count > 0);
    }

    /** True when its C means what the program's does: written_exactly, and no error before the probes in `answer`. */
    bool told_exactly(const MacroAnswer &answer) const {
        auto head = std::ranges::count(in_function(CQuestion::Kind::Value, "").text, '\n') - 1;  // less the function's `}`

        return written_exactly() && std::ranges::none_of(answer.errors, [&](const auto &error) { return error.line <= head; });
    }

    /** Add the typedef `line` of a stand-in for `type`, beside the tags it needs, so that it names no other of their name. */
    void add_stand_in(const SemType *type, const std::string &line) {
        (needs_block_tag(type) ? block_definitions : stand_ins) += line;
        stand_in_count++;
    }

    /** The C of the types a probe names, before it. */
    std::string head() const {
        return declarations + definitions + stand_ins + block_declarations + block_definitions;
    }

    /**
     * The question of `kind` whose C is its file-scope tags and the stand-ins of them, whose types are there no
     * references of the expansion's (MacroAnswer), then the function of its kind taking `parameters`, in it a block's
     * tags and their stand-ins, which hide a header's tags of their names there as in the program, its locals, and
     * `body`.
     */
    CQuestion in_function(CQuestion::Kind kind, const std::string &body, const std::string &parameters = "void") const {
        CQuestion made = probe_question(kind, block_declarations + block_definitions + locals + body, parameters,
                                        declarations + definitions + stand_ins);
        made.tags = tags;
        made.untold_lengths = !written_exactly();

        return made;
    }

    /** What its answer says of a null pointer constant: a stand-in is never a constant, so a no then cannot tell. */
    NullAnswer null_answer(bool null_pointer) const {
        return null_pointer ? NullAnswer::Yes : for_constant ? NullAnswer::CannotTell : NullAnswer::No;
    }
};

/** The question for the value of `text` (check_macros.cpp), in a function taking `parameters`. */
CQuestion value_question(const std::string &text, const MacroQuestion &question = {},
                         const std::string &parameters = "void");

/** The outcome of looking up member `m` in a struct or union (spec 3.4 steps 2–5, 4.1 rule 3, 5.2). */
struct MemberLookup {
    enum class Outcome : uint8_t {
        Field,
        /** An impl function: the method, or failing that a static function, which the caller reports. */
        Method,
        /** A function a bound of the type parameter looked into declares (spec 8.7). */
        Bound,
        /** The type is complete, has no such field and no impl function in scope defines the name. */
        NotFound,
        /** Several trait impls in scope define the name (spec 3.4 step 4). */
        Ambiguous,
        /** Two or more structs at the same composition depth provide the name (spec 5.2). */
        Clash,
        /**
         * The members are unknown (a tag from C, a Cove tag never defined, or a tag whose fields are being built) and
         * no impl function was found.
         */
        Incomplete,
    };

    Outcome outcome = Outcome::NotFound;

    /** Field: the field. */
    const Field *field = nullptr;

    /** Method: the impl function. NotFound: an impl function of that name out of scope, for a hint (spec 3.5). */
    const Symbol *function = nullptr;

    /** Method: the receiver's type, an instance or a family's member for a generic impl's method (spec 8.6). */
    const SemType *owner = nullptr;

    /** Incomplete: the type of a member of a type Cove cannot tell, with its reason, reported where it warned. */
    const SemType *untold = nullptr;

    /** Ambiguous: the trait impls' functions. Default-initialized so designated initializers may omit it. */
    std::vector<const Symbol *> candidates{};

    /** Field, Method, Ambiguous: the composed fields the member was found through, outermost first; empty at 0. */
    std::vector<const Field *> path{};

    /** Clash: each candidate as a dotted path, `left.a.x`, in search order. */
    std::vector<std::string> clashes{};

    /** Bound: the bound, the trait's declaration of the function, and the type parameter's type looked into. */
    const NamePath *bound = nullptr;
    const Decl *declared = nullptr;
    const SemType *bound_type = nullptr;

    /**
     * True if the member prints as written, which a macro of the file reaches: a field, or a member of a type whose
     * members are unknown. A method prints as its mangled C name; the other outcomes are errors, which print no C.
     */
    bool prints_as_written() const {
        return outcome == Outcome::Field || outcome == Outcome::Incomplete;
    }
};

/** A struct the depth search reaches (spec 5.2): the composed fields leading to it, and its tag. */
struct ComposedStruct {
    std::vector<const Field *> path;
    TagInfo *tag = nullptr;
};

/** A member of a struct or union, for positional initializers: its name (empty for an anonymous member) and type. */
struct InitMember {
    std::string name;
    const SemType *type = nullptr;
};

/** One object a brace list is filling (C23 6.7.11p18): its type, the members or elements items fill, and the next. */
struct InitFrame {
    const SemType *type = nullptr;
    std::vector<InitMember> members;      // a struct's or union's members, an anonymous one as one member
    const SemType *element = nullptr;     // an array's element, or a scalar in braces itself
    std::optional<uint64_t> count;        // members or elements; none for an array of unknown length
    uint64_t next = 0;
    const TagInfo *instance = nullptr;    // the instance whose generic's types an anonymous member is written in
};

/** Where the next positional item of a brace list goes (C23 6.7.11p18-21). */
struct InitCursor {
    std::vector<InitFrame> frames;          // the list's own object first; empty when its type is unknown
    std::optional<std::string> lost;        // why the place is unknown: a reason to warn with, or empty for none
    const Ident *after_promoted = nullptr;  // the previous item's promoted designator, if it had one (spec 5.5)
};

/** One step of a designated item's resolved path: a field, or an array element with a known index (spec 5.5). */
struct DesignatedStep {
    const Field *field = nullptr;  // null for an array element
    uint64_t index = 0;            // array elements: the index
    bool inserted = false;         // fields: true if promotion inserted it
};

/** A designated item of a brace list after lookup (spec 5.5). */
struct DesignatedFields {
    std::vector<DesignatedStep> steps{};  // the path the designators reach, up to the first index not known
    const Ident *promoted_at = nullptr;   // the first designator resolved through promotion
    Loc first{};                          // where the first designator is
    bool is_whole = false;                // all designators resolved and recorded, the last one a composed field
    std::optional<std::string> lost;      // as InitCursor::lost, when the designators' place is unknown
};

/** True for a C11 anonymous struct or union member: no declarators and an unnamed tag definition. */
bool is_anonymous_member(const DeclGroup &group);

/** `path`'s field names joined with `.`, as in `outer.base`. */
std::string dotted_path(const std::vector<const Field *> &path);

/**
 * Why parameter `open` of `params` stays undecided by the bounds of those `args` decides (spec 8.3, 8.6): the first
 * bound of a decided parameter whose arguments hold it names the decided type and what it implements the trait with,
 * or that it is a type parameter without a bound naming the trait, has an impl of it that does not apply to it, or
 * the reason its question was answered no where it left one (ImplTable::cut_off), such as a cut-off's (spec 8.6), or
 * does not implement it; else that the parameter has no default. Defined in check_infer.cpp.
 */
std::string undecided_by_bounds(const ImplTable &table, TypeTable &types, const std::vector<TypeParam> &params,
                                const std::vector<const SemType *> &args, size_t open);

/**
 * How an operator stands to its operands, as Checker::operands_type looks up its rules: `Condition` is the first operand
 * of `?:` and what a statement tests, `Compound` an assignment with an operator, such as `+=`.
 */
enum class OperatorForm : uint8_t { Prefix, Postfix, Binary, Compound, Condition };

/** True for an expression that is no object C could write to or take the address of (check_operands.cpp). */
bool is_value(const Expr *expr);

/** True if C expands a macro at `expr`, a name or a call of one, or at an operand of it (check_operands.cpp). */
bool uses_macro(const Expr *expr);

/** True for lanes of a vector, `v[0]` or `v.xy`, which clang gives no address (check_operands.cpp, spec 7.11). */
bool is_lane(const Expr *object);

/** Advice to cast `value` to the pointer type `source` spells, `, as in '(int *)n'`; "" without a `source`. */
std::string cast_example(const Expr *value, const std::optional<std::string> &source);

/** How a message writes the address of `value`, checked, `'&x.a'`; "" for what has none, a macro or one over lines. */
std::string address_example(const Expr *value);

/**
 * How a note writes the struct that `value` is or points to, so that `.` may follow, or with `pointee` `[`: `x` for `x`
 * and `&x`, `(*p)` for an array or, with `pointee`, a pointer, in parentheses what needs them, `(…)` for lines or a `?.`.
 */
std::string object_example(const Expr *value, bool pointee);

/** What `expr` is, for a message, where C does not have it as written, by its form or what checking it found; or "". */
std::string own_form(const Expr *expr);

/** How tightly the operator `expr` holds its operands, one that is none, a macro's use too, as POSTFIX_HOLD does. */
char operator_hold(const Expr *expr);

/**
 * The use of a macro whose expansion `expr`, an operator checked with its operands, or an operator that an operand holds
 * without parentheses takes apart, as `-SUM` does `1 + 2`; or the call of a macro whose own expansion does so to its
 * argument, as `(char)x` to `a + 1`; null for none (check_operands.cpp).
 */
const Expr *taken_apart(const Expr *expr);

/** True if no operator beside `expr`, checked, can take a macro's expansion in it apart (check_operands.cpp). */
bool holds_together(const Expr *expr);

/** How an operand meets a type of an operator between two types (Checker::takes_operand, spec 8.8). */
enum class Fit : uint8_t { Exact, Lossless, AnyNumber };

/** An impl of an operator between two types, whether its right operand is the receiver, and what each one becomes. */
struct TurnedImpl {
    const ImplInfo *impl = nullptr;
    bool turned = false;
    const SemType *left = nullptr;
    const SemType *right = nullptr;
};

/** True for the unknown type an error that was reported leaves (TypeTable::unknown). */
bool after_error(const SemType *type);

/** What stands before and after the operator that Checker::as_c_reads asks about, which no C text holds. */
constexpr char OPERATOR_MARK = '\x02';

/** True if `expr` names a variable, a C one included, or a parameter, so reading it again has no effect. */
bool names_variable(const Expr *expr);

/**
 * The error for a use of `tag`, a C struct or union with no definition the module's C reads, that needs it complete
 * (spec 2.4): for a tag the module's C file declares only, naming each header that defines it by its last path
 * component; for one nothing declares, that C reads it as a new tag.
 */
std::string incomplete_c_tag_message(const TagInfo &tag);

/** The reason spec 7.17 gives where a matrix meets another type in a conversion, ending a message. */
inline constexpr const char *MATRIX_CONVERSION_RULE = "a matrix converts only to and from its own type (spec 7.17)";

/** The reason a pointer to another type is refused (C23 6.5.17.2), ending a message. */
inline constexpr const char *POINTER_CONVERSION_RULE =
    "a pointer converts only to 'void *' or a pointer to a compatible type without a cast";

/** The reason a header's transparent union parameter refuses an argument (spec 7.1), ending a message. */
inline constexpr const char *TRANSPARENT_UNION_RULE =
    "a transparent union parameter takes the union or a value that converts to one of its members' types, where a "
    "structure or union converts only to and from a compatible one, a pointer only to 'void *' or a pointer to a "
    "compatible type, a matrix only to and from its own type and a vector only to a vector of its lane count and type "
    "(C23 6.5.17.2, spec 7.1, 7.11, 7.17)";

/** The shape rule a conversion breaks: none, one a type parameter decides (spec 8.4), spec 7.17's or spec 7.11's two. */
enum class ShapeRule : uint8_t { None, Undecided, Matrix, Vector, Lanes };

/** The type of the object that `value`, checked, is or points to, no parameter declared as an array. */
const SemType *held_object(const Expr *value);

/** How a container gives a slice of its elements: by its impl of std::slice's `AsSliceMut` or `AsSlice` (spec 7.14). */
struct SliceView {
    const TraitFunctions *functions = nullptr;  // the impl's; null for a type that gives none
    std::string method;                         // `as_slice_mut` or `as_slice`
    const SemType *element = nullptr;           // the slice's element type, `const` for `as_slice`
};

/** A call in an `[[inline]]` statement (spec 7.5), checked once every body has been. */
struct InlineCall {
    Expr *call = nullptr;
    const Symbol *callee = nullptr;  // called_function's, which check_inline_calls asks once the mocks are known
    const Decl *caller = nullptr;    // the function whose body holds the call
};

/** Where a call stands, as far as what it calls depends on it (Checker::note_call). */
struct CallPlace {
    const Module *module = nullptr;
    const Decl *function = nullptr;
    const Stmt *inlined = nullptr;            // the `[[inline]]` statement; null in any other
    std::vector<const Stmt *> deferred_in{};  // the `defer`s, in a program with Program::exported_methods
};

/** A call with a `printf` or `scanf` format, checked against it once every body is (Checker::check_formats, spec 7.6). */
struct FormatCall {
    Expr *call = nullptr;
    std::string callee{};  // the C of a question up to the format: a declaration with one, or a C function's name
    size_t format = 0;     // the written argument that is the format
    size_t first = 0;      // the first one the format describes; the number of arguments where a va_list has them
    Stmt *statement = nullptr;  // where a `Str` under `%s` has its temporary; null where none may be passed
    CallPlace place{};          // for the `as_str` calls that judging the format finds
    const Param *own = nullptr;  // the function's parameter that is the format of a call that passes a va_list; or null
};

/** The C that asks libclang about formats (Checker::format_findings), with what of the source each line stands for. */
struct FormatQuestion {
    struct Line {
        Expr *expr = nullptr;  // an argument, or a piece of a format from the line's first column; or null
        const FormatCall *call = nullptr;
        Expr *literal = nullptr;  // for a piece, the string literal it is of; else null
        size_t start = 0;         // for a piece, its place in the literal's literal_text
    };

    std::string text{};
    std::vector<Line> lines{};
    const FormatCall *call = nullptr;  // the one being written

    void add(const std::string &line, Expr *expr = nullptr, Expr *literal = nullptr, size_t start = 0) {
        text += line + "\n";
        lines.push_back({expr, call, literal, start});
    }

    void add_format(Expr *format);
};

/**
 * What a generic body needs of the argument of `param` (spec 8.4): with no `target`, a modifiable type, since the body
 * assigns to a value holding it; else no qualifier the pointee of `target`, the pointer type a `T *` converts to,
 * lacks; with `trait`, whose `method` takes it as `target`, a `Self *` or `const Self *`, only where the copy calls an
 * impl's function (bound_callee). With `value`, and no `param`, that converting `value` to `target` as if by
 * assignment keeps spec 7.11's and 7.17's rules and C's for pointers, with `members` for an argument at a header's
 * transparent union `target` by one of its members' types (Checker::judge_conversion). With `assertion`, and no
 * `param`, that this `static_assert` holds in the copy, as far as Cove can value its condition. With `op`, a comparison
 * or `-`, that the pointers `target` and `value` are ones it takes together (pointers_apart). For an `op` or an
 * assignment, `around` is its expression and those that hold it, innermost first, all in `statement`: where C may group
 * it otherwise or drop it, which as_c_reads tells for the copy. With a `format`, and no `param`, that the arguments of
 * its call fit its format in the copy (spec 7.6).
 */
struct CopyNeed {
    const TypeParam *param = nullptr;
    const SemType *target = nullptr;
    const Symbol *trait = nullptr;
    const Decl *method = nullptr;
    Loc loc;
    const SemType *value = nullptr;
    bool members = false;
    const DeclGroup *assertion = nullptr;
    std::string op{};
    const Checking *around = nullptr;
    Stmt *statement = nullptr;
    FormatCall format{};
};

/** A scope that jumps leave (spec 7.12): a block with the `defer`s passed so far, a loop, a switch or a deferred statement. */
struct JumpScope {
    const Stmt *stmt = nullptr;
    std::vector<const Stmt *> defers;
};

/** Sets a field to a value until the end of the scope, then gives it its earlier value back. */
template <typename T> class Scoped {
public:
    Scoped(T &field, std::type_identity_t<T> value) : _field(field), _outer(std::exchange(field, std::move(value))) {}
    ~Scoped() { _field = std::move(_outer); }
    Scoped(const Scoped &) = delete;

private:
    T &_field;
    T _outer;
};

/** Types every expression of the modules it is given. */
class Checker {
public:
    explicit Checker(Program &program);

    /**
     * Have every Cove enum's underlying type (TagInfo::underlying) recorded (spec 7.4), each when
     * tag_type first makes its type (decide_enum), as a value may need another enum's type.
     */
    void open_enums();

    /**
     * Decide each enum with a body, inside a function body or outside, that nothing asked for yet, and keep its values
     * for the index. One in a body is decided at its declaration, where what its values name is typed.
     */
    void decide_enums(bool in_body);

    /**
     * Decide `tag` once if it is an open Cove enum (_open_enums): its fixed type, else libclang's for an enum of values
     * that need as many bits as its own (enum_values), or why one of them has no value.
     */
    void decide_enum(TagInfo &tag);

    /** Lower every list of trait arguments, an impl head's or a bound's, before any bound is checked (spec 8.7). */
    void lower_trait_arguments();

    /** Check trait conformance and method/field clashes of every impl block (spec 3.3, 3.4). */
    void check_impls();

    /** Check every file-scope constexpr object of `module`, before check_module and place_constants (spec 7.4). */
    void check_constants(Module &module);

    /** Place every constant by what it names and calls, once check_constants has checked them (spec 7.4). */
    void place_constants();

    /** Check every other declaration and function body of `module`. */
    void check_module(Module &module);

    /** Check every call of an `[[inline]]` statement, once every body is checked, and mark the copies (spec 7.5). */
    void check_inline_calls();
    void check_named_inline_calls();

    /** Check the calls of `module` against their formats, once every enum is decided (spec 7.6). */
    void check_formats(const Module &module);
    void warn_unchecked_calls();

    /** List the program's copies, each checked against what its body needs of its arguments (find_copies, spec 8.4). */
    void list_copies();

    /** Check each Cove declaration's C name against the C of every module, once every type is known (spec 3.6). */
    void check_c_names();

    /** Report what a macro in a deferred statement names and a later declaration hides from its copies (spec 7.12). */
    void check_captures();

    /** Warn, once per tag and module, of a C tag that a module its imports reach lays out otherwise in C (spec 2.4). */
    void check_other_tags();

    /** Report each call of a method whose `[[export]]` name a local would hide from it in the generated C (spec 2.5). */
    void check_method_names();

private:
    /** Where the expression being checked stands. A field left out has the value it has outside every declaration. */
    struct Place {
        /** The module being checked; impl functions are looked up from it (spec 3.5). */
        const Module *module = nullptr;
        /** The file-scope constexpr object being checked; null elsewhere. */
        Symbol *constant = nullptr;
        /** The function whose body is being checked; it decides what `return` means (spec 6.2). */
        Decl *function = nullptr;
        /** The statement checked; `?.` and `??` record their temporaries on it (spec 7.4); null outside bodies. */
        Stmt *statement = nullptr;
        /** The declaration whose text its module's header prints, while its expressions are checked (spec 7.4). */
        const Decl *in_header = nullptr;
        /** Whether the expressions being checked are in `in_header`'s initializer, which only a definition prints. */
        bool in_initializer = false;
        /** The `constexpr` object whose initializer is checked, until a value in it is refused (spec 7.1); or null. */
        const DeclGroup *constexpr_object = nullptr;
        /** The `[[inline]]` statement whose expressions are checked, or null. */
        const Stmt *inline_statement = nullptr;
        /** The one call the statement being checked may hold with several values (spec 6.4), or null. */
        const Expr *multi_value_call = nullptr;
        /** The operand of `&`, `sizeof`, `alignof` or `typeof`, or a member's object, checked: C reads no value. */
        const Expr *unread = nullptr;
        /** The whole argument of a function-like macro's call being checked, which the macro places (spec 2.4). */
        const Expr *macro_argument = nullptr;
        /** The innermost expression being checked; null for what checks a statement or a declaration itself. */
        const Checking *checking = nullptr;
        /** The call whose callee is checked: there a generic infers its arguments, a builtin may stand (call_of). */
        const Expr *called_by = nullptr;
        /** True while an array's length is judged or computed, by macros that must mean the same to it. */
        bool in_length = false;
        /** The type arguments of the copy whose needs list_copies judges, and the module whose C file has it. */
        const Substitution *copy_args = nullptr;
        const Module *copied_into = nullptr;
        /** How many misplaced multi-value calls were reported, so a later error about the same value can be skipped. */
        int misplaced_calls = 0;
        /** The `?:`s that wait for a target: with a string literal beside a `Str`, or a slice (settle_conditionals). */
        std::vector<Expr *> waiting_conditionals{};
    };

    /**
     * Checks in `place` until the end of the scope, then settles the `?:`s that wait there and goes back. What is
     * declared `in_body` stays in the present place, as its declaration comes before every use of it.
     */
    class Enter {
    public:
        Enter(Checker &checker, Place place, bool in_body = false) : _checker(checker) {
            if (!in_body) {
                _outer.emplace(checker._at, std::move(place));
            }
        }

        ~Enter() {
            if (_outer.has_value()) {
                _checker.settle_conditionals();
            }
        }

    private:
        Checker &_checker;
        std::optional<Scoped<Place>> _outer;
    };

    // check_c_names.cpp: Cove's C names against the C files (spec 2.4, 3.6)
    void check_c_name(const Module &module, Symbol &sym, bool printed);
    std::string standing_declaration(const Symbol &sym, MacroQuestion &question);

    // check.cpp: traversal, mirroring Resolver
    void check_definitions(DeclGroup *group);
    void note_impl_call(const Ident &use, const Symbol *function);
    void check_group(DeclGroup *group);
    Place place_of(const DeclGroup &group);
    /** `in_header` for an initializer of `group`: a reached `constexpr`'s is in the header, any other in the `.c`. */
    const Decl *initializer_header(const DeclGroup &group) const {
        return (group.storage & STORAGE_CONSTEXPR) != 0 ? _at.in_header : nullptr;
    }
    void check_type_exprs(Type *type);     // mirrors Resolver::resolve_type
    void check_type_args(const std::vector<Type *> &args);
    void check_derived_exprs(Type *type, bool declares_function = false, bool splits_copies = false,
                             bool takes_defaults = false);  // mirrors Resolver::resolve_derived
    void check_default(Param &param, bool allowed);
    const Expr *passed_default(Expr *value);
    void check_base_exprs(Type *type);     // mirrors Resolver::resolve_base
    void check_tag(TagDecl *tag);          // member groups and enumerator values
    void check_initializer(Initializer *init, const SemType *target);
    void refuse_constexpr_address(const Expr *value, const SemType *target);
    void check_stmt(Stmt *stmt);
    const Decl *header_declaration(const Decl &decl);
    void report_repeated_tag(const Decl &decl);

    // check_defer.cpp: deferred statements (spec 7.12)
    bool enter_jump_scope(Stmt *stmt);
    void leave_jump_scope(Stmt *stmt);
    void note_jump(Stmt *stmt);
    void note_loop_exit(Stmt *stmt);
    void check_case_label(const Stmt *stmt);
    void check_gotos();
    void check_goto(Stmt *jump, const std::vector<JumpScope> &from, const std::vector<JumpScope> &to);
    bool in_deferred_statement() const;
    static std::vector<const Stmt *> defers_leaving(const std::vector<JumpScope> &scopes, size_t first);

    // check.cpp: must-use (spec 6)
    void warn_if_discarded(const Expr *expr, const Loc *cast_at = nullptr);
    void warn_unused_result(const Expr *call, const Loc *cast_at);
    void warn_unused_operator(const Expr *expr);
    static bool is_discardable(const Symbol &function);

    // check_operands.cpp: C's rules for operands (C23 6.5, spec 7.1)
    const SemType *operands_type(OperatorForm form, const std::string &op, const Expr *left, const Expr *right,
                                 const Loc &loc);
    bool pointers_apart(const std::string &op, const SemType *a, const SemType *b);
    bool check_written(const Expr *target, const std::string &op, const std::string &clause, const Loc &loc);
    void check_scalar_cast(const Expr *cast, const SemType *operand, const SemType *type);
    bool reject_unaddressable(const Expr *operand, const std::string &op, const Loc &loc);
    void note_operands(OperatorForm form, const std::string &op, const Expr *left, const Expr *right, const Loc &loc);
    const SemType *as_c_reads(const Expr *operand = nullptr, const std::string &op = "",
                              const MacroAnswer **told = nullptr);

    // check_expr.cpp
    const SemType *check_expr(Expr *expr);    // memoized in expr->sem; null in, null out
    const SemType *check_unread(Expr *expr);
    const SemType *check_typeof(const Type &type);
    bool report_incomplete(const SemType *type, const Loc &loc, bool whole = true);
    bool report_pointer_step(const SemType *type, const Loc &loc);
    std::string other_kind_tag(const TagInfo &tag);
    const SemType *compute_type(Expr *expr);  // one switch over ExprKind, one helper call per case
    const SemType *name_type(NamePath &path);
    const SemType *generic_function_type(NamePath &path);
    const SemType *unary_type(Expr *expr);
    const SemType *binary_type(Expr *expr);
    const SemType *conditional_type(Expr *expr);
    bool literal_beside_str(const Expr *a, const Expr *b);
    void settle_conditionals();
    bool end_slice_wait(Expr *expr, const SemType *target);
    void check_slice_position(const Expr *position, const std::string &what);
    const SemType *branches_type(Expr *a, Expr *b, const Loc &loc, const std::string &op);
    const SemType *pointer_branches_type(const Expr *a_expr, const Expr *b_expr, const Loc &loc, const std::string &op);
    const SemType *refuse_branches(const Expr *a, const Expr *b, const Loc &loc, const std::string &problem);
    const SemType *common_slice(const SemType *a, const SemType *b);
    std::optional<bool> null_pointer_constant(const Expr *expr);
    bool runtime_operand(const Expr *expr, bool folds = false);
    const SemType *coalesce_type(Expr *expr);
    const SemType *chain_type(Expr *chain);
    void note_temporary(const Expr *expr);
    bool note_null_tests(Expr *member, const SemType *object);
    const SemType *vector_operator_type(Expr *expr, const SemType *left, const SemType *right);
    const SemType *matrix_operator_type(Expr *expr, const SemType *left, const SemType *right);
    void hold_matrix_operand(Expr *expr, const Expr *operand, VectorTemporary level, const SemType *element);
    MemberLookup swizzle_member(Expr *member, const SemType *vector);
    void swizzle_write(Expr *assign);
    void hold_temporary(Expr *expr, VectorTemporary level, const SemType *type);
    bool reject_lane_group_operation(const Expr *operand, const std::string &op);
    const SemType *comma_type(Expr *expr);
    const SemType *call_type(Expr *expr);
    std::string question_parameters() const;
    const SemType *macro_call_type(Expr *call, bool statement);
    const SemType *string_literal_type(Expr *literal);

    /**
     * `type` as the module being checked reads it (view_in), where a type from a declaration, a field or a struct's
     * member enters the module's checks (decl_type, each found field's type, init_members), so within one module a
     * type is one SemType.
     */
    const SemType *view(const SemType *type);

    /**
     * `type` as `module` reads it (spec 2.4): each C tag in it with no definition (undefined_c_tag) is the definition
     * `module`'s C reads: its C file's, else the Cove type its generated C defines under the tag's name
     * (printed_c_tag), as C has it in its translation unit, at any depth, an instance's arguments included. A C
     * name's type is read so in the module that spells it (name_type, lower_named), whichever module's check lowers
     * it first, as resolution binds `struct X` in it (Binding::c_tag).
     */
    const SemType *view_in(const Module *module, const SemType *type);

    /** The module whose file `loc` is in: the one that writes a declaration or spells a name there. */
    const Module *spelling_module(const Loc &loc) const;
    bool check_macro_call(Expr *call);
    void check_designator(Expr *arg, const Expr *base);
    static const Expr *macro_argument_at(const Expr *call, size_t piece);
    bool check_written_member(const Ident &member, const TagInfo *owner, bool called, const SemType *unknown = nullptr);
    std::string question_argument(Expr *arg, size_t index, MacroQuestion &question);
    std::string macro_use_text(const Expr *use, MacroQuestion &question);
    bool misread(const Expr *use, const MacroAnswer &answer);
    const MacroAnswer *initializer_answer(Expr *value, const SemType *target, bool string = false);
    bool fills_whole(const SemType *aggregate, Expr *value);
    std::optional<bool> several_items(Expr *item);
    Expr *whole_item(const Initializer &list, const SemType *target);
    const SemType *blocked_call_type(const SemType *blocking, const std::string &what);
    const MacroAnswer *macro_value(const NamePath &path);
    bool is_statement(const Expr *expr) const;
    void keep_answer(Expr *expr, const MacroAnswer &answer, const MacroQuestion &question);
    const SemType *used_name_type(Expr *expr);
    void add_cove_tags(const SemType *type, bool by_value, MacroQuestion &question);
    void add_value_tags(const SemType *type, MacroQuestion &question);
    std::string written_attributes(const Attributes &attrs, const Loc &loc, MacroQuestion &question);
    std::string written_members(const TagDecl &def, const Substitution &arguments, MacroQuestion &question);

    /**
     * Warn at `loc` that Cove cannot tell `type`, an unknown type with a reason, so `use`, and why (spec 2.4); nothing
     * for one a warning already gave (SemType::reported), and for any other type, as an error was reported where the
     * silent unknown came from.
     */
    void note_unknown(const SemType *type, const std::string &use, const Loc &loc);
    const SemType *c_name_type(const NamePath &path);
    const Expr *call_of(const NamePath &path) const;
    bool holds_undeclared(const Expr *expr, const std::string &name = "");
    const SemType *expansion_type(Expr *expr);
    const SemType *macro_type(Type *type);
    void type_call_names(const std::vector<CName *> &names, const MacroAnswer &call, const MacroAnswer &answer,
                         const MacroQuestion &question, const std::string &what);
    const SemType *local_type(const Binding &local);
    void declare_expansion_locals(const NamePath &path, MacroQuestion &question, const Expr *call = nullptr);
    void declare_expansion_local(const NamePath &path, const std::string &name, const Binding &local,
                                 MacroQuestion &question);
    const SemType *prefixed_character_type(std::string_view text);
    ConstantValue prefixed_constant(std::string_view text);
    const SemType *function_result(const SemType *callee);
    static void check_forwarding(Expr *call);
    const SemType *index_type(Expr *expr);
    const SemType *member_type(Expr *expr);
    const SemType *field_type(const Expr *member, const Field &field);
    const SemType *member_target(Expr *expr, const SemType *object);
    void reject_arrow(const Expr *member, const SemType *object);
    MemberLookup find_member(Expr *member, bool called, bool expands);
    void report_arrow_promotion(const Expr &member, const MemberLookup &found);
    std::vector<std::string> method_modules(const Ident &member, const SemType *target, const Expr *access,
                                            NameUse use);
    void report_member_lookup(const Ident &member, const SemType *target, const MemberLookup &found,
                              const Expr *access, NameUse use);
    void suggest_member(const Ident &member, const SemType *target, NameUse use);
    const SemType *assign_type(Expr *expr);
    const SemType *sizeof_type(Expr *expr);
    const SemType *cast_type(Expr *expr);
    bool reject_vector_cast(const Expr *cast, const SemType *operand, const SemType *type);
    void check_record_cast(const Expr *cast, const SemType *operand, const SemType *type);
    Compatibility union_member(const SemType *to, const SemType *from);
    Compatibility pointers_convert(const SemType *to, const SemType *from);
    Compatibility judge_conversion(const SemType *target, const SemType *value, bool members, bool &undecided);
    const SemType *operand_type(Expr *expr);
    static bool reject_type_parameter(const SemType *operand, const SemType *other, const Loc &loc,
                                      const std::string &what);
    ShapeRule shape_rule(const SemType *target, const SemType *value);

    /**
     * True if two vectors' lane types `a` and `b` hold the same values (spec 7.11), as `long` and `long long` do and, on a
     * target whose `char` is signed, `char` and `signed char`; or one is a type parameter, which spec 8.4 judges.
     */
    bool same_lanes(const SemType *a, const SemType *b);

    /** What to write where the vector or pointer type `value` meets `target`, of other lanes, ending an error (spec 7.11). */
    std::string lanes_advice(const SemType *value, const SemType *target);
    bool check_type_parameter_conversion(const SemType *target, const SemType *value, const Loc &loc);
    bool check_conversion(const SemType *target, const SemType *value, const Loc &loc, bool argument = false,
                          const Expr *written = nullptr);
    bool convert_value(Expr *value, const SemType *target, const Loc &loc, bool argument = false);
    void note_slice_refusal(const Expr *value, const SemType *element, const Loc &loc);
    void note_slice_type(const SemType *type, const SemType *element, const Loc &loc);
    std::string composed_part(const Expr *value, const SemType *target);
    std::optional<std::vector<std::string>> sub_slice_imports(const SemType *type);
    const SemType *pointed_element(const Expr *value);
    void note_element(const Expr *value, const Loc &loc, std::optional<bool> fits);
    static bool element_converts(const SemType *from, const SemType *to);
    std::optional<bool> element_member(const Expr *member, bool called);
    void convert_destructured(const SemType *target, const SemType *value, const Loc &loc);
    void check_call_arguments(Expr *call, const SemType *function, size_t skipped, const Decl *declaration);
    bool place_arguments(Expr *call, size_t skipped, const Decl &declaration);
    bool name_arguments(Expr *call, size_t skipped, const Decl &declaration, std::vector<bool> &passed);
    static bool check_argument_count(const Expr *call, const SemType &function, size_t skipped,
                                     const Decl *declaration);
    static void report_argument_count(const Expr *call, size_t least, size_t needed, size_t given, bool at_least);
    const SemType *integer_literal_type(std::string_view text);
    const SemType *float_literal_type(std::string_view text);
    void convert_to_item(Expr *expr, const SemType *target);
    void adopt_literal(Expr *expr, const Expr *literal, const SemType *target);
    bool view_as_str(Expr *&value, const Loc &place);
    SliceView slice_view(const SemType *type, bool writable);
    void view_as_slice(Expr *&value, const SemType *target, const Loc &place);
    bool view_as_key(Expr *&value, const SemType *form, const Symbol &key, const Loc &place);
    Expr *made_member(Expr *object, const std::string &method, const Loc &place);
    void check_view_scope(const Expr *value, const TraitFunctions &found, const std::string &method,
                          const std::string &form);
    void call_text_view(const Expr *arg, const TraitFunctions &found, const CallPlace &place);
    bool make_view(Expr *&value, const TraitFunctions *found, const std::string &method, const std::string &form,
                   const Loc &place);

    /**
     * Convert the operand beside a type parameter bounded by `ops::Float`, `a` or `b`, to it, as a binary operator or
     * `?:` does (spec 8.4). True if either is one, so the conversion has been checked.
     */
    bool convert_to_float_param(Expr *a, Expr *b, const Loc &loc);
    Expr *made_expr(ExprKind kind, const Loc &loc);
    const SemType *sub_slice_type(Expr *expr);
    std::optional<bool> constant_bounds_within(const Expr *expr, uint64_t length);

    // check_exact.cpp: [[exact]] parameters (spec 7.13)
    void check_exact_argument(const Expr *arg, const SemType *param, const ExactNames &names);
    void check_adopted_literal(const Expr *leaf, const SemType *param, const ExactNames &names);
    void check_exact_branches(const Expr *leaf, const SemType *param, const ExactNames &names);
    bool fits_lanes(const Expr *scalar, const SemType *lane);
    bool fits_as_constant(const Expr *leaf, const SemType *to, const ExactNames &names);
    const SemType *untold_constant_type(const Expr *name);

    // check_infer.cpp: type-argument inference (spec 8.3)
    bool infer_type_args(const Expr &call, const SemType *function, const std::vector<TypeParam> &own,
                         const Decl &names, std::vector<const SemType *> &out);
    std::string call_with_addresses(const Expr &call, const std::vector<size_t> &objects);
    bool settle_type_args(const Expr &call, InferredTypeArgs &inferred, const std::string &name,
                          std::vector<const SemType *> &out);
    bool decides_late(const Expr *arg);

    // check_constant.cpp: the values of integer constants (spec 7.13), and array lengths (spec 7.1)
    const Expr *length_operand(const Expr *e, bool &computed);
    void check_array_length(Type &array);
    ConstantValue constant_value(const Expr *expr);
    std::optional<uint64_t> constant_count(const Expr *expr, const Type *array = nullptr);
    ConstantValue named_constant(const NamePath &path);
    ConstantValue object_value(const Decl &object);
    ConstantValue cast_constant(const Expr *expr);
    ConstantValue unary_constant(const Expr *expr);
    ConstantValue binary_constant(const Expr *expr);
    ConstantValue logical_constant(const Expr *expr);
    ConstantValue computing(ConstantValue value);
    const std::vector<EnumeratorValue> &enum_values(const TagDecl &tag);
    const EnumeratorValue *built_value(const Enumerator &enumerator);
    EnumeratorValue next_value(const TagDecl &tag, const std::vector<EnumeratorValue> &values);
    EnumeratorValue written_value(const Enumerator &enumerator);
    std::string unknown_value(const TagDecl &decl, size_t index);
    void keep_enum_values(const TagDecl &decl);
    const SemType *c_value_type(const NamePath &path);
    const SemType *enumerator_type(const Enumerator &enumerator);
    ConstantValue enumerator_value(const Enumerator &enumerator);
    const Decl *constexpr_object(const NamePath &path);
    const MacroAnswer *constant_answer(const Expr *use, const NamePath &path, MacroQuestion &question);
    ConstantValue called_constant(const Expr *use);
    ConstantValue asked_constant(const Expr *use, const NamePath &path);
    std::string written_constant(const Expr *expr, MacroQuestion &question);
    std::string folded_value(const SemType *type, const Decl *decl, MacroQuestion &question);
    std::string written_form(const Expr *expr, MacroQuestion &question);
    bool names_param(const Expr *expr);
    std::optional<std::string> standing_operand(const Expr *expr, MacroQuestion &question);
    bool names_c_local(const NamePath &name) const;
    std::string written_name(const NamePath &path, MacroQuestion &question);
    std::string written_initializer(const Initializer &init, MacroQuestion &question);
    std::string written_object(const Decl &object, MacroQuestion &question);
    std::string written_call(const Expr *call, MacroQuestion &question);
    std::string written_stand_in(const SemType *type, MacroQuestion &question, const Type *written = nullptr);
    const SemType *declared_type(const NamePath &path);
    std::string written_type(const SemType *type, const std::string &name, MacroQuestion &question,
                             const Type *written = nullptr);
    std::string written_type(Type *type, MacroQuestion &question);
    std::string written_declarator(const Type *type, const SemType *sem, const std::string &name, MacroQuestion &question);
    std::string written_count(Expr *count, MacroQuestion &question);

    // check_type.cpp
    const SemType *lower_type(Type *type);
    const SemType *lower_base(Type *base);
    const SemType *lower_vector(Type *type);
    const SemType *lower_bit_int(const Type &base);
    const SemType *lower_named(NamePath &path);
    const SemType *lower_tag(const TagDecl *tag);
    std::vector<const SemType *> type_arguments(NamePath &path);
    bool lower_type_args(const std::vector<Type *> &written, std::vector<const SemType *> &out);
    static std::string unusable_type_argument(const SemType *type, bool top_level);
    void lower_trait_list(NamePath &trait, const SemType *self);
    static void mark_key_form(const NamePath &bound, std::span<TypeParam> params);
    std::unordered_set<const ImplInfo *> *module_bound_impls();
    void check_bounds(std::span<const TypeParam> params, const std::vector<const SemType *> &args, const Loc &loc,
                      const std::string &generic, Substitution binding = {});
    void check_type_defaults(const std::vector<TypeParam> &params, const std::string &generic);
    void check_function_bounds(const Symbol &function, const std::vector<const SemType *> &args, const Loc &loc);
    MemberLookup bound_member(const Ident &member, const SemType *target);
    std::optional<uint64_t> asked_length(const SemType *element, const Initializer &list);
    const SemType *completed_array(const SemType *type, Initializer *init);
    const SemType *decl_type(const Decl *decl);
    const SemType *param_type(Param &param);
    const SemType *va_list_type();
    const std::vector<Field> *fields_of(TagInfo &tag);
    void collect_fields(const TagDecl &def, std::vector<Field> &out);
    MemberLookup lookup_member(TagInfo &tag, const Ident &name, bool called);
    void warn_unseen_paste(const NamePath &path);
    MemberLookup lookup_own_member(TagInfo &tag, const std::string &name);
    ImplLookup lookup_type_impls(const SemType *type, const std::string &name, ImplFunctionKind kind);
    MemberLookup lookup_impl_member(const SemType *type, const std::string &name);  // methods only
    MemberLookup lookup_at_depth(const std::vector<ComposedStruct> &level, const std::string &name);
    std::vector<ComposedStruct> next_depth(const std::vector<ComposedStruct> &level, const TagInfo &root);
    MemberLookup lookup_unpromoted(TagInfo &tag, const Ident &name, bool called, const Symbol *hidden);
    const Field *macro_member(TagInfo &tag, const Ident &name, const CName &macro);

    // check_compose.cpp: composed fields and designated initializers (spec 5.1, 5.5)
    void check_composed_fields(const TagDecl &tag);
    void check_composed_type(Type &written);
    void check_initializer_list(Initializer &list, const SemType *target, const TagInfo *instance = nullptr);
    void check_vector_list(Initializer &list, const SemType *target);
    InitCursor start_cursor(const SemType *target, const TagInfo *instance);
    std::vector<InitMember> init_members(TagInfo &tag);
    InitFrame frame_for(const SemType *type, const TagInfo *instance);
    const SemType *positional_type(InitCursor &cursor, Initializer &list, size_t index);
    const SemType *place_value(InitCursor &cursor, Initializer &list, size_t index);
    bool braced_fix(const SemType *type, const TagInfo *instance, const Initializer &list, size_t &at,
                    std::string &text, std::vector<Edit> &braces);
    bool push_frame(InitCursor &cursor, const SemType *type, const std::string &subject);
    bool follow_steps(InitCursor &cursor, const Loc &loc, const std::vector<DesignatedStep> &steps);
    bool enter_member(InitCursor &cursor, const std::string &name);
    const SemType *designated_type(InitItem &item, const SemType *target, DesignatedFields &out);
    const SemType *designated_field(Designator &designator, const SemType *record, DesignatedFields &out,
                                    bool recording);

    // check_impl.cpp: impl blocks and method calls (spec 3.3, 3.4)
    bool same_signature(const Decl &expected, const Decl &actual, const Substitution &substitution);
    Substitution read_as(const Decl &expected, const Decl &actual);
    void check_replaced_arguments(const ImplInfo &impl);
    void check_decided_parameters(const ImplInfo &impl);
    void report_undecided_parameter(const ImplInfo &impl, const SemType *type, const Loc &loc,
                                    const std::string &function);
    void check_field_clashes(const ImplInfo &impl);
    void check_trait_conformance(const ImplInfo &impl);
    void check_trait_function(const ImplInfo &impl, const Decl &declared, const Decl &defined);
    void check_const_receiver(uint8_t quals, const Decl &method, const ImplInfo *impl, const Symbol *trait,
                              const Loc &loc, const char *copied = nullptr);
    const SemType *member_call_type(Expr *call, Expr *member);
    const SemType *method_call_type(Expr *call, const Symbol &function, const SemType *owner);
    const SemType *generic_call_type(Expr *call, NamePath &written, const Loc &loc, const Symbol &function,
                                     const SemType *receiver);
    bool own_type_arguments(NamePath &written, const Loc &loc, const std::string &name,
                            const std::vector<TypeParam> &own);
    const SemType *bound_method_call_type(Expr *call, const MemberLookup &found);
    bool same_bounds(const Decl &declared, const Decl &defined, const Substitution &trait);
    const SemType *bounded_operator_type(Expr *expr, const OperatorTrait &entry, const SemType *lhs,
                                         const SemType *rhs);
    bool takes_operand(const Expr *operand, const SemType *type, Fit fit);
    std::vector<TurnedImpl> impls_taking(const std::vector<const ImplInfo *> &impls, const Expr *expr, Fit widest,
                                         bool turn_any);
    std::string needs_cast(const Expr *value, const SemType *to);
    const SemType *two_type_operator(Expr *expr, const OperatorTrait &entry, const SemType *type);
    void report_no_impl(const Expr *expr, const OperatorTrait &entry, const std::vector<const ImplInfo *> &impls,
                        bool several);
    bool compares_views(const Expr *expr, const OperatorTrait &entry, const SemType *type);
    const SemType *struct_operator_type(Expr *expr, const OperatorTrait &entry, const SemType *type);
    const SemType *compared_struct(Expr *expr, const OperatorTrait &entry, const SemType *type);
    const SemType *record_operator(Expr *expr, const OperatorTrait &entry, const Symbol &trait, const SemType *type,
                                   const Symbol *function);
    const SemType *trait_call_type(Expr *call);
    void report_missing_trait_impl(const Expr *call, const SemType *type, const Symbol &trait,
                                   const ImplInfo *impl);

    // check_results.cpp: multiple return values (spec 6.2–6.4)
    void check_for_init(Stmt *init);
    void check_statement_expr(Stmt *stmt);
    void check_condition(Expr *condition, const std::string &op);
    const SemType *check_expr_allowing(Expr *expr, const Expr *call);
    Expr *discarded_call(Expr *expr);
    const SemType *function_return();
    const SemType *function_results();
    void check_results_return(Stmt *stmt, const SemType *results);
    void check_destructuring_declaration(Stmt *stmt);
    void note_discard(const Stmt &stmt);
    bool check_destructuring_assignment(Stmt *stmt);
    static void check_destructured_count(const Expr *call, const SemType *results, size_t count);
    const SemType *multi_value_result(const Expr *call, const SemType *result);
    void reject_dangling_slice(const Expr *value, bool pointer = false);
    bool is_automatic(const Expr *expr) const;

    // check_inline.cpp: inlining (spec 7.5)
    const Attribute *inline_statement(const Stmt *stmt);
    static void reject_inline_attribute(const DeclGroup &group);
    CallPlace call_place();
    void note_call(Expr *expr, const CallPlace &place);
    void note_static_use(const NamePath &path);
    void note_static_local(const Stmt *stmt);
    static void check_inline_function(const Decl &function);
    static void check_cpu_function(const Decl &function, const SemType *type);
    static void check_generic_function(const Decl &function);

    // check_formats.cpp: calls with a format (spec 7.6)
    void note_format(Expr *call, const SemType &function, size_t skipped, const Decl *declaration);
    std::string format_type(const SemType *type);
    void add_format_call(const FormatCall &noted, FormatQuestion &question);
    std::optional<std::pair<Loc, std::string>> format_finding(const MacroAnswer::Error &found,
                                                              const FormatQuestion &question);
    std::vector<std::pair<Loc, std::string>> format_findings(const std::vector<FormatCall> &calls);
    bool only_forwards(const Symbol &function, const FormatCall &noted);

    // check_copies.cpp: what generic bodies need of their type arguments (spec 8.4)
    void add_copy_need(CopyNeed need);
    const SemType *in_copy(const SemType *type);
    void note_assigned(const SemType *target, const Loc &loc);
    void note_self_pointers(const Expr *call, const Decl &declared, const SemType *bound_type, const Symbol &trait);
    std::string broken_need(const CopyNeed &need, const Substitution &substitution);
    bool has_size_zero(const SemType *type, size_t depth = 0);
    bool has_unnamed_bits(const TagDecl &def);
    std::vector<const SemType *> held_types(const SemType *type);
    bool modifiable(const SemType *type);

    /** The program being checked, whose mocks check_mock records (spec 7.9). */
    Program &_program;

    TypeTable &_types;

    const ImplTable &_impls;

    /** Where the checker is now; only Enter and Scoped change it. */
    Place _at;

    /** While lower_trait_arguments runs, the bound checks that wait until every list of trait arguments is lowered. */
    std::vector<std::function<void()>> *_waiting_bounds = nullptr;

    /** Every file-scope constexpr object of the program, which check_constants checked. */
    std::vector<Symbol *> _constants;

    /** Whether place_constants has told which constants the types header defines (Symbol::object_use). */
    bool _constants_placed = false;

    /** The blocks, loops, switches and deferred statements around the statement being checked, outermost first. */
    std::vector<JumpScope> _jump_scopes;

    /** The scopes around each label of the function being checked, for its `goto`s (spec 7.12). */
    std::unordered_map<std::string, std::vector<JumpScope>> _label_scopes;

    /** Each `goto` of the function being checked, with the scopes around it; resolved after the body. */
    std::vector<std::pair<Stmt *, std::vector<JumpScope>>> _goto_scopes;

    /**
     * Each fitted constant of an inferred call, with the text its 7.13 error ends with (spec 8.3); check_call_arguments
     * takes an entry out when it checks the argument.
     */
    std::unordered_map<const Expr *, std::string> _fitting_constants;

    /** What each function body, by its declaration, needs of its copies' arguments (spec 8.4). */
    std::unordered_map<const Decl *, std::vector<CopyNeed>> _copy_needs;
    std::deque<Checking> _kept_checking;  // CopyNeed::around's, as Place::checking is on the stack

    /** The calls with a format of each module, in the order checked, but those that each copy judges (CopyNeed). */
    std::unordered_map<const Module *, std::vector<FormatCall>> _format_calls;

    /** By each call that passes its FormatCall::own to a format, that parameter and the kind, `printf` or `scanf`. */
    std::unordered_map<const Expr *, std::pair<const Param *, std::string>> _forwarded;

    /** The calls of `[[inline]]` statements that name what they call, in the order checked. */
    std::vector<InlineCall> _inline_calls;

    /** Every expression checked, its module and function, in a program with Program::c_tags_read_otherwise. */
    std::vector<std::tuple<const Expr *, const Module *, const Decl *>> _mentions;

    /** The calls of methods in a program with Program::exported_methods. */
    std::vector<std::pair<const Expr *, CallPlace>> _method_calls;

    /** The `[[inline]]` statements, in the order checked, and those that call a Cove function, a bound's among them. */
    std::vector<const Stmt *> _inline_statements;
    std::unordered_set<const Stmt *> _inlining;

    /** The `[[inline]]` statements with a format that each copy judges, as it may call an `as_str`: whether one has. */
    std::unordered_map<const Stmt *, bool> _judged;

    /** The type of each prefix of a character constant in each module, as libclang gives it (prefixed_character_type). */
    std::map<std::pair<const Module *, std::string>, const SemType *> _prefixed_types;

    /** Each Cove enum with a body not decided yet (decide_enum). */
    std::unordered_set<TagInfo *> _open_enums;

    /** Each enum's enumerator values, in order, filled by enum_values; partly built while one is evaluated. */
    std::unordered_map<const TagDecl *, std::vector<EnumeratorValue>> _enum_values;

    /** Which enumerator a value names before C declares it (built_value), for its reason, or empty. */
    std::string _named_early;

    /**
     * The value of each `constexpr` object asked about, by the object and whether an array's length was computed
     * (object_value).
     */
    std::map<std::pair<const Decl *, bool>, ConstantValue> _object_values;

    /** The same in the copy whose `static_assert` broken_need judges, where `sizeof` may be 0. */
    std::map<std::pair<const Decl *, bool>, ConstantValue> _copy_object_values;

    /** The `constexpr` objects whose initializers are being evaluated, so a cycle gives None (spec 7.13). */
    std::unordered_set<const Decl *> _constants_in_progress;
    std::vector<Binding> _declaring;  // by declare_expansion_locals: a macro in an array's length may spell its name

    /** The macro calls misread has warned about. */
    std::set<const Expr *> _misread;

    std::unordered_map<const Decl *, const SemType *> _decl_types;
    std::map<std::pair<const Module *, const SemType *>, const SemType *> _views;  // view's, by module and type
    std::unordered_set<const Decl *> _decls_in_progress;
    std::unordered_map<const Param *, const SemType *> _param_types;
};

} // namespace cove
