---
depends-on: [editor-accuracy-debugger]
---

# Enum Integer Model — Implementation Plan

## Overview

The checker has two models of an enum's integer type. `TypeTable::promoted` makes every enum `int` ([src/sema/types.cpp:715](../src/sema/types.cpp#L715)), so `common_arithmetic`, every expression type, hover and the index say `int`. The constant evaluator instead computes with a Cove enum's fixed type (`integer_type_of`, [src/sema/check_constant.cpp:461](../src/sema/check_constant.cpp#L461)) and calls everything else implementation-defined or unevaluated. `check_exact_branches` patches the `?:` between the two ([src/sema/check_exact.cpp:141-157](../src/sema/check_exact.cpp#L141)). The results are false and missed errors, checked at the stack tip:

- `take_ulong(w + 0)` for `enum Wide : unsigned long` is an error naming `int`, and the narrowing `take_int(w + 0)` passes.
- `paint(f ? k : RED)` for `enum Color { RED, GREEN }` is "a '?:' whose type the implementation chooses", though gcc and clang both choose `unsigned int` and the call converts nothing.
- `take_int((enum Color)-1)` is "implementation-defined", where gcc and clang give 4294967295.
- `take_int(C_ONE + 0)` with `#define C_ONE ((enum c_color)1)` cannot tell, as a header enum's type is not kept.

A second fact of the same model is taken from the wrong source too: an enumeration constant's own type. C23 6.7.2.2 gives every constant of an enum with a value outside `int` the enum's type, as gcc 13 does. clang 18 instead types each constant that fits `int` as `int`. Cove types a Cove enum's constants by C23 and a header's by libclang, which is clang. So with gcc, `auto x = BN0; take_int(x);` for `enum { BN0 = -1, BN1 = 0x100000000 }` in a header passes, though `x` is a `long`-compatible enum; with clang 18, the same line for a Cove enum is a false error.

By the user's decision (2026-12-01) each enum's underlying type is recorded once, on its `TagInfo`, and every rule reads it. A fixed type is the one written. For any other, Cove asks the C compiler that the build uses, which is the only exact source, since gcc and clang differ (an enumerator beyond 64 bits is `unsigned __int128` to gcc and `unsigned long long` to clang 18) and flags change the choice (`-fshort-enums`). The same question asks the type of each constant that could differ: one whose value fits `int`, in an enum with a value outside `int`. The question is one `-fsyntax-only` run before type checking, in `src/backend/c_probe.cpp` beside the names probe, with answers kept in `cove-c-enums.cache`. Where Cove cannot ask, it says that it cannot tell.

**Size budget (hard).** `src/` grows by at most **270 code lines** net, about **470** in all with the doc comments and blank lines the conventions add. Lines are counted by `## Verification`'s formula: a line holding only a closing brace counts, blank lines and comments do not. The estimate is 312 code lines added and 79 removed.[^budget] Tests and documents are not counted.

---

## Architecture Decisions

### The underlying type lives on the tag, and `TypeTable::promoted` reads it

`TagInfo` gains `const SemType *underlying`: an unqualified integer builtin, or null where Cove cannot tell. A free function `integer_type_of(type)` in `types.cpp` returns it for an enum and the type itself for anything else. `promoted`, `common_arithmetic`, the evaluator's `computing`, conversions (`fit`) and `check_exact_branches` all read the type through it. The `?:` special case and the evaluator's Implementation and Unevaluated enum rules are deleted.[^one-field] The precedent is `TagInfo::fields`, built once per tag and read by every member rule ([src/sema/types.h:65](../src/sema/types.h#L65)).

### Every enum is decided before any module is checked

`check_types` calls `Checker::decide_enum_types` first. It lists:

- every header enum, which the header reader has already made;
- every Cove enum definition in each module's `ast.all<TagDecl>()`, file scope and block scope alike, as `unused_imports.cpp:397` lists tags.

A Cove enum with a fixed type gets it at once. Every other enum is asked of the C compiler, in rounds. A Cove enum's question needs every enumerator's value, and a value can need another enum's type. In this example, `NEXT` has no value until `enum Big`'s type is known:

```cove
enum Big { SMALL = 1, HUGE = 3000000000 }   // HUGE's type is enum Big (C23 6.7.2.2): round 1 asks it
enum Next { NEXT = HUGE + 1 }               // round 2 asks it, once enum Big is unsigned int
```

A round asks every enum whose question is complete. Then the cached enumerator values are dropped, so the next round computes them again with the new types. The loop ends when a round has nothing to ask. An enum no round asks keeps a null type, which Cove cannot tell.[^rounds]

### The checker asks through a function that `generate_c` passes in

Sema does not include the backend. `check_types` takes `const EnumTypeAnswers &`, a `std::function` from questions to types. `generate_c` passes a lambda over `probe_enum_types`.[^seam] The parser's `TypeOracle` ([src/parse/parser.h:22](../src/parse/parser.h#L22)) is the precedent: a stage asks a later layer through an interface that the stage defines.

### One question shape for every enum: a C type and the integer types it may be compatible with

Each question is one typedef and fourteen static assertions after a `#line`. Each assertion fails only on the candidate type the enum is compatible with:

```c
#line 1 "cove-enum-0-3"
typedef enum c_color cove_enum_3__;
_Static_assert(!_Generic((cove_enum_3__ *)0, bool *: 1, default: 0), "");
_Static_assert(!_Generic((cove_enum_3__ *)0, char *: 1, default: 0), "");
…                                     // one line per BuiltinKind from Bool to UnsignedInt128
_Static_assert(!_Generic((cove_enum_3__ *)0, uint128_t *: 1, default: 0), "");
```

The compiler reports one error, at `cove-enum-0-3:<n>`, and line `n` names `BuiltinKind` `n - 1`. Line 9 is `UnsignedInt` for gcc and for clang alike, as checked on both. A pointer to an enum is compatible with a pointer to its underlying type, and `_Generic` tells `char` from `signed char`. An incomplete enum matches no candidate, so it gives no error and cannot tell.[^pointer-form]

The typedef's type comes in two kinds:

| Enum | The typedef's type | Where the question is asked |
| --- | --- | --- |
| a header's, `enum c_color { C_RED, C_GREEN }` | `enum c_color`, its `TagInfo::name` | after the C file of the first module whose parse read the enum's file (`Context::files` holds `TagInfo::c_place.file`) |
| a header's, `typedef enum { … } mode_t;` | `mode_t`, its `TagInfo::name` | the same |
| a Cove one, `enum [[gnu::packed]] Color { RED, GREEN }` | `enum [[gnu::packed]] { cove_enum_3_0__ = 0, cove_enum_3_1__ = 1 }`, its attributes as `attributes_text` prints them and its values as literals | a file of `C_PRELUDE` alone |

A header enum is asked by name in its real context, so its fixed type, attributes and macros are all the compiler's own.[^header-names] A Cove enum is asked by its values and attributes. These are all the compiler's choice depends on, and its values as literals need no declaration from the module.[^cove-values] A value beyond 64 bits is spelled in `int128_t` arithmetic, `((int128_t)1 * 4294967296 * 4294967296 + 0u)` for 2 to the 64.

### The same question asks the constants whose type could differ

A constant can have a type other than C23's only where C23 gives it the enum's type although `int` holds its value. That is a constant whose value fits `int`, in an enum without a fixed type that has a value outside `int`. A constant whose value `int` does not hold has the enum's type on every compiler, and in an enum whose values all fit `int` every compiler types the constants `int`.[^constant-rule] For each such constant the question adds one line, which fails only where the compiler types it `int`:

```c
#line 16 "cove-enum-0-3"
_Static_assert(!_Generic((BN0), int: 1, default: 0), "");    // line 16 + j asks constant j of the question
```

A header constant is spelled by its name, in the same context as its enum's question. A Cove constant is the stand-in enumerator `cove_enum_<i>_<j>__` of the question's definition. `_Generic` cannot tell an enum from its underlying type, but that type is never `int` here, since the enum holds a value `int` does not.

`TagInfo` gains `constant_types`, the compiler's answer per asked constant, by name: `int`, the enum's type, or the unknown type where the compiler cannot tell. Every reader of a constant's type looks there first:

| Constant | Before | After, gcc 13 | After, clang 18 |
| --- | --- | --- | --- |
| Cove `SMALL` of `enum Big { SMALL = 1, HUGE = 3000000000 }` | `enum Big` (C23) | `enum Big` | `int` |
| header `BN0` of `enum { BN0 = -1, BN1 = 0x100000000 }` | `int` (libclang) | the enum | `int` |
| `HUGE`, `BN1` | the enum | the enum | the enum |
| `RED` of `enum Color { RED, GREEN }` | `int` | `int`, not asked | `int`, not asked |

The answers arrive with the enum's type, in the same round. Until then, an asked header constant reads as the enum's type, C23's answer, so a Cove enum whose value uses it waits for the next round instead of computing with libclang's guess.[^constant-rounds]

### Where Cove cannot ask, it cannot tell

`underlying` stays null in these cases:

- a header enum with no name and no typedef, `struct s { enum { A } kind; }`, which no C text can name;
- a Cove enum whose enumerator has a value Cove does not evaluate, `enum Sized { WORD = sizeof(int) }`;
- a question the compiler rejects, such as an enum that no integer type holds.

`promoted` then gives the unknown type, so arithmetic on such an enum has unknown type, and an `[[exact]]` argument made of it gets the existing cannot-tell error.

When the compiler cannot be started, or reports an error outside the questions, `probe_enum_types` reports one warning with the reason, as the names probe does for each name it cannot ask ([src/sema/names.cpp:148](../src/sema/names.cpp#L148)). It answers every asked question with a null type, and every asked constant with the unknown type. The rest of the check goes on and is exact; only what depends on those types says that Cove cannot tell:[^cannot-start]

| Use, with `enum Color { RED, GREEN }` and no compiler | Result |
| --- | --- |
| `take_int(k + 0)` | cannot tell the argument's type |
| `take_int((enum Color)-1)` | cannot tell the argument's value |
| `paint(f ? k : RED)`, `paint(k)`, `take_int(RED)` | pass: the same enum, its enumerator, and the value 0 |
| `take_int(k)` | error: has type 'enum Color', true whatever its underlying type |

The warning, without a place, as `error_general` reports an error: `cove: warning: Cove cannot tell the underlying types of enums or the types of their constants, since the C compiler cannot be asked: <reason> (spec 7.4)`. A new `warning_general` in `src/support/diag.cpp` prints it, beside `error_general` (diag.cpp:146), and `-Werror` makes it an error as it does every warning.

### A Cove enumerator its fixed type does not hold is an error

C23 6.7.2.2 requires a fixed underlying type to hold every value of its enum, and gcc rejects `enum Tiny : unsigned char { OVER = 300 }`. `check_tag` reports it at the enumerator, `enumerator 'OVER' has the value 300, which the fixed underlying type 'unsigned char' of its enum does not hold (C23 6.7.2.2)`. With that rule, every operand of the evaluator's `-e`, `~e` and shifts holds its value in its promoted type. So `unary_constant` and `binary_constant`'s shift take the operand's value as it is, which closes checked-test-conversions' note 18 ("Not taken").

### What else the integer model reads

- `Checker::add_cove_tags` declares a Cove enum in a libclang question as `: int` ([src/sema/check_macros.cpp:35-37](../src/sema/check_macros.cpp#L35)). It declares the enum with `: <underlying>` instead, and with no type where Cove cannot tell, so a question that needs the type cannot tell.
- `Checker::enumerator_type` gives `int` when its enum's constants' type is open ([src/sema/check_constant.cpp:527](../src/sema/check_constant.cpp#L527)). It gives the unknown type instead, since C23 makes such a constant `int` or the enum's by values Cove does not know.

---

## Public API

```cpp
// src/sema/types.h
struct TagInfo {
    // …
    /** An enum: its underlying type (spec 7.4), fixed or the C compiler's, an unqualified integer builtin; null where Cove cannot tell. */
    const SemType *underlying = nullptr;
    /**
     * An enum with a value outside `int`: the type the C compiler gives each of its constants whose value fits `int`,
     * by name, `int` or the enum's (spec 7.4); the unknown type where it cannot tell. Any other constant has C23's.
     */
    std::unordered_map<std::string, const SemType *> constant_types;
};

class TypeTable {
public:
    /** Every tag made so far, Cove's and the headers'. */
    std::deque<TagInfo> &tags() { return _tags; }
    // promoted's doc: "an enum its underlying type's promotion, unknown where Cove cannot tell it"
};

/** The integer type a value of `type` computes as (C23 6.7.2.2): an enum's underlying type, null where Cove cannot tell it; any other type itself. */
const SemType *integer_type_of(const SemType *type);

// src/sema/check.h
/** An enum whose underlying type the C compiler decides (spec 7.4): a header's by its name, a Cove one's by its values. */
struct EnumQuestion {
    TagInfo *tag = nullptr;
    std::vector<WideInt> values;         // a Cove enum's enumerator values, in order; empty for a header's
    std::vector<std::string> constants;  // the constants whose own type to ask, by name (spec 7.4)
};

/** The C compiler's answer to one question. */
struct EnumAnswer {
    const SemType *underlying = nullptr;          // an integer builtin, or null when it cannot tell
    std::vector<const SemType *> constant_types;  // per asked constant: `int`, the enum's type, or the unknown type
};

/** Per question, in order, the C compiler's answer. */
using EnumTypeAnswers = std::function<std::vector<EnumAnswer>(const std::vector<EnumQuestion> &)>;

bool check_types(Program &program, const EnumTypeAnswers &underlying_types);

// src/backend/c_probe.h
/**
 * Ask the C compiler of `cmd`, in one `-fsyntax-only` run over probe files in `c_dir`, each enum's underlying type
 * and the type of each asked constant (spec 7.4), through the answers `cove-c-enums.cache` keeps; one warning when it
 * cannot be asked.
 */
std::vector<EnumAnswer> probe_enum_types(Program &program, const CcCommand &cmd, const std::string &c_dir,
                                         const std::vector<EnumQuestion> &questions);

// src/support/diag.h
/** Report a warning that has no source location; `-Werror` makes it an error. */
void warning_general(const std::string &message);
```

`Checker` gains `void decide_enum_types(const EnumTypeAnswers &answers)` (public, beside `check_impls`), and privately `std::optional<EnumQuestion> enum_question(TagInfo &tag)`, `const SemType *c_value_type(const NamePath &path)` and `const SemType *constant_type(const Enumerator &enumerator)`. `Checker::integer_type_of` is removed.

---

## Internal Structure

`decide_enum_types`, in `check_constant.cpp`:

```cpp
void Checker::decide_enum_types(const EnumTypeAnswers &answers) {
    std::vector<TagInfo *> open;

    for (TagInfo &tag : _types.tags()) {  // before lower_tag below adds Cove tags to the deque
        if (tag.kind == TagKind::Enum && tag.def == nullptr) {
            open.push_back(&tag);
        }
    }

    for (const auto &module : _program.modules) {
        _module = module.get();

        for (const TagDecl &decl : module->ast.all<TagDecl>()) {
            // kind Enum with has_body: TagInfo &tag = *lower_tag(&decl)->tag;
            // a fixed type: tag.underlying = its lowered type without qualifiers when that is a Builtin integer that
            // is no _BitInt, else null (C23 6.7.2.2 allows no other); otherwise open.push_back(&tag)
        }
    }

    // Rounds: questions = enum_question(*tag) of every open tag that has one; stop when there are none; set each
    // asked tag's underlying and constant_types from answers(questions), by the question's constant names; erase the
    // asked tags from open; _enum_values.clear().
}
```

`enum_question(tag)` gives:

- for a header enum, `{&tag, {}, constants}`. Its constants come from every CName of `values` in the entries of each `Context` of `Program::c_contexts`, `names` and `hidden`, whose `enum_type` is this tag, once by name. When one has no `CName::constant` or a value outside `int`, the constants asked are those without a value or with one `int` holds. Each asked name is first set in `tag.constant_types` to the enum's type, C23's answer, until the compiler's arrives.
- for a Cove enum, nullopt unless every entry of `enum_values(*tag.def)` is Known; else `{&tag, values, constants}`, where `constants` names the enumerators whose value `int` holds when some value does not.

The two readers of a constant's type:

- `c_value_type(path)` for a C name: for an enumeration constant (`CName::enum_type`), the entry of its tag's `constant_types` under the name the path spells without `m::`, if any; else `CName::type`. `Checker::name_type` ([src/sema/check_expr.cpp:383](../src/sema/check_expr.cpp#L383)) and `named_constant` ([src/sema/check_constant.cpp:307](../src/sema/check_constant.cpp#L307)) call it.
- `constant_type(enumerator)` for a Cove one: its tag's `constant_types` entry for `enumerator.name.name`, if any, else `enum_constants_type(*enumerator.owner)`. `enumerator_type` and the branch of `enumerator_value` that is not building read it.

`probe_enum_types`, in `c_probe.cpp`, follows `probe_c_names` ([src/backend/c_probe.cpp:546](../src/backend/c_probe.cpp#L546)):

1. Per question, find its context (`enum_context`): a header enum's module as the table above says, or none for a Cove enum. A header enum whose `TagInfo::name` ends in ` <anonymous>`, the name `TypeTable::make_tag` gives one without a name (the header cache reads it the same way, [src/sema/c_headers.cpp:1654](../src/sema/c_headers.cpp#L1654)), or one without a context, answers null.
2. The context text is `c_file_prefix(module)` plus every chunk of `directive_chunks(module)` for a module, else `C_PRELUDE`. A question's digest is `text_digest(c_digest(context) + "\n" + type + "\n" + its constants)`. A cached answer is used. The others go into probe files of one context each, of at most `MAX_ENUM_SLOTS` (19) slots: a question takes one slot for its type and one per asked constant, since each line can give one error. A question that does not fit the current file goes on in the next as a piece of its own.
    - A piece's text (`enum_piece_text(k, i, question, first, count)`) is the `#line 1 "cove-enum-<k>-<i>"`, the typedef of the header enum's name or of the Cove enum's definition (with `attributes_text(def->attrs)` and its values by `c_integer_text`), the fourteen candidate lines in the question's first piece only, then `#line <16 + first>` and the lines of constants `first` to `first + count - 1`.
    - A Cove question's typedef is repeated in each piece, since its constants are declared there.
3. For a header question whose file has an unsaved text, call `warn_unsaved_headers({tag.c_place.file})`.
4. One run through `syntax_errors` (below). Each error line `cove-enum-<k>-<i>:<n>:` names a piece, and by it a question:
    - `n` from 2 to 15, alone for its question, answers `program.types.builtin(BuiltinKind(n - 1))`. Line 1, several of these lines, or none answer null.
    - `n` of 16 or more answers `int` for constant `n - 16`. An asked constant without an error has the enum's type, `program.types.tag_type(*tag)`. Every constant of a question whose line 1 failed is the unknown type.
    - Any other error line, or a run that cannot be started or fails without an error, sets the problem. It calls `warning_general` with the text of `## Architecture Decisions`, and answers every asked question null and its constants unknown.
5. Write the cache when anything was asked: under `cache_key(program, cmd)`, a line `<digest> <BuiltinKind number> [<index of each constant answered int>…]` per answer of this call with a type, cached or asked. The key holds the cove executable, so the numbering cannot drift.

`syntax_errors(cmd, c_dir, name, texts, problem)` is the part of `run_probe` ([src/backend/c_probe.cpp:253-326](../src/backend/c_probe.cpp#L253)) that does not know the questions. It builds the argv with the build's flags and `-fsyntax-only -w -Wno-fatal-errors -fmax-errors=0 -fdiagnostics-color=never`, writes `<c_dir>/<name><pid>-<k>.c`, runs, and returns the output's `error:` lines that are not excerpts. It sets `problem` for a compiler that cannot be started or fails without an error, and removes the files. `run_probe` keeps its answers on top of it. `probed_name_at` becomes `probe_line_at(line, prefix, file, index, number)`, and `run_probe` checks `number` against `USE_LINE` and `DECLARATION_LINE` itself.

`c_integer_text(WideInt v)` spells a value as a C expression of the same value:

| Value | Text |
| --- | --- |
| -5, 3000000000 | `-5`, `3000000000` |
| -9223372036854775808 | `(-9223372036854775807 - 1)` |
| 18446744073709551615 | `18446744073709551615u` |
| 2 to the 70 | `((int128_t)64 * 4294967296 * 4294967296 + 0u)` |

The last row is `high * 2^64 + low`, with `high = v >> 64` spelled by the first three rows and `low` in 0 to 2^64 - 1.

---

## Ordered Implementation Steps

1. **`src/sema/types.h`, `src/sema/types.cpp`: the field and its readers.**
    - Add `TagInfo::underlying` and `TypeTable::tags()` as in `## Public API`.
    - Add the free `integer_type_of`: `return is_enum(type) ? type->tag->underlying : type;`.
    - `promoted` ([types.cpp:716-718](../src/sema/types.cpp#L716)): for an enum, return `promoted(integer_type_of(type))` when that is not null, else `unknown()`.
    - `common_arithmetic`: after `left` and `right` ([types.cpp:751-752](../src/sema/types.cpp#L751)), return `unknown()` when either is unknown.
    - Fix the doc comments of `promoted` in types.h:157 and types.cpp:714.
    - Check: `grep -n -A2 'if (is_enum(type))' src/sema/types.cpp` shows no `BuiltinKind::Int`.
2. **`src/sema/check_internal.h`, `src/sema/check_constant.cpp`: the evaluator.**
    - Delete `Checker::integer_type_of` (check_constant.cpp:456-469 and its declaration at check_internal.h:295). Calls now reach the free function.
    - `fit_bits` (line 50): its first branch becomes `if (as == nullptr) return without_value(State::Unevaluated);` (an enum Cove cannot tell), then a signed `as` holds the value or is Implementation. Drop the `TypeTable &types` parameter from `fit_bits`, `fit`, `shift` and `arithmetic`, which nothing else uses, at every call. Update the `as` doc lines 47-48.
    - `computing` (line 441): `value.type = integer_type_of(value.type)`, and Unevaluated when that is null or wider than `WIDE_BITS`. Drop `c_enum` and the Implementation arm, and rewrite its doc comment (lines 435-440).
    - `unary_constant` line 352 and `binary_constant` line 407: use `operand.value` and `a.value` as they are, with a comment saying why: integer promotion keeps every value, and an enumerator its fixed type does not hold is an error (`check_tag`).
    - `enumerator_type` (line 530): `constant_type`, and `_types.unknown()` in place of `int`. Update its doc at check_internal.h:297. The branch of `enumerator_value` that is not building (line 550) reads `constant_type` too.
    - `computing`: also Unevaluated when `integer_type_of` gives a type that is not an integer, as the unknown type of a constant the compiler could not be asked about.
    - `named_constant` (line 307) types a C name by `c_value_type`.
    - Add `decide_enum_types`, `enum_question`, `c_value_type` and `constant_type` (`## Internal Structure`), declared in check_internal.h.
    - Check: `grep -n 'c_enum\|Checker::integer_type_of' src/sema/check_constant.cpp` finds nothing.
3. **`src/sema/check.h`, `src/sema/check.cpp`: the entry and the range error.**
    - Add `EnumQuestion` and `EnumTypeAnswers` to check.h, including `<functional>`, `<vector>` and `sema/types.h`. Change `check_types` (check.h:22, check.cpp:401) to take `underlying_types` and call `checker.decide_enum_types(underlying_types)` before `check_impls`.
    - `check_tag` (check.cpp:191-193): after the enumerators' `check_expr`, for an enum with a body and a fixed type whose `underlying` is set, report each Known value of `enum_values(*tag)` that `holds_integer(underlying, value)` refuses, with the message of `## Architecture Decisions`, at `enumerator.name.loc`.
4. **`src/sema/check_expr.cpp` and `src/sema/check_exact.cpp`: a C name's type, and the `?:` workaround deleted.**
    - `src/sema/check_expr.cpp:383`: a C name's type is `c_value_type(path)`.
    - Delete lines 141-157 (`left`, `right`, `enums` and the block); `common` is `leaf->sem` again.
    - Rewrite the doc comment at 131-136: the `?:`'s type is C's usual arithmetic type of its branches, an enum computing as its underlying type.
    - The Implementation message (224-228) ends "a conversion to a signed type that does not hold the value and a right shift of a negative value are implementation-defined (spec 7.13)".
    - Check: `grep -n 'implementation chooses' src/sema/check_exact.cpp` finds nothing.
5. **`src/sema/check_macros.cpp:34-37`.** Declare a Cove enum with `" : " + c_type_spelling(tag->underlying)` when `underlying` is set, else with nothing. Its comment cites spec 7.4.
6. **`src/backend/c_probe.cpp`, `src/backend/c_probe.h`: the probe.**
    - Extract `syntax_errors` from `run_probe` and generalize `probed_name_at` to `probe_line_at` (`## Internal Structure`); `probe_c_names` behaves as before.
    - Add `ENUM_CACHE_FILE = "cove-c-enums.cache"`, `ENUM_PROBE_NAME = "cove-enum-"`, `MAX_ENUM_SLOTS = 19` and `FIRST_CONSTANT_LINE = 16`. The slots' comment says: clang stops after 20 errors per file, and each slot's line gives at most one.
    - Add `c_integer_text`, `enum_piece_text`, `enum_context` and `probe_enum_types`.
    - `src/support/diag.h`, `diag.cpp`: add `warning_general`, which prints `cove: warning: <message>` through `report`, or an error with ` [-Werror]` under `-Werror`, as `warning` does.
    - `UNSAVED_HEADER` (line 31) says "which Cove asks about '#if' lines, enum types and names it cannot find".
    - Check: `grep -c 'cove-enum-' src/backend/c_probe.cpp` finds the constant once.
7. **`src/main.cpp:563`.** Pass `check_types` a lambda that calls `cove::probe_enum_types(program, cmd, c_dir, questions)`, with a comment: the C compiler decides the underlying type of each enum, which type checking reads (spec 7.4). Update `generate_c`'s doc comment (lines 504-519) to name the question.
8. **Tests**, the rows of `## Expected Behaviour`:
    - `tests/diagnostics/exact_parameters`: colors.h gains `struct c_box { enum { C_SMALL } kind; };` and `enum c_big { C_LITTLE = 1, C_LARGE = 3000000000 };`, and main.cove these rows after line 219 (`c_paint(0);`), declarations included, so that the earlier lines keep their numbers:

        ```cove
        enum Wide wv = BIGV;
        enum Sized sz = WORD;
        struct c_box cb = {};
        (void)same<unsigned long>(n, wv + 0);
        take_int(wv + 0);
        paint(f ? k : RED);
        take_int((enum Color)-1);
        take_int(sz + 0);
        take_int(cb.kind + 0);
        auto little = C_LITTLE;
        take_int(little);
        ```

        Regenerate expected.txt with `cove emit` and compare each changed line with `## Expected Behaviour`: rows 155 and 157 get the new message, rows 167 and 180 disappear, and the lines after row 219 move down.
    - `tests/diagnostics/expression_types`: `enum E e = A;` and the rows `(e + 0).x;`, `(B + 0).x;`, `(HUGE + 0).x;` and `(NEXT + 0).x;` before `return 0;`, and `enum Next { NEXT = HUGE + 1 }` after `main`, which Cove allows, so the earlier lines keep their numbers.
    - New `tests/diagnostics/enum_short_types/` with `main.cove`, `flags` holding `--cflag -fshort-enums`, and `expected.txt`.
    - New `tests/errors/enum_value_outside_fixed_type/`: main.cove with `enum Tiny : unsigned char { OVER = 300 }`, `enum Byte : unsigned char { TOP = 255, NEXT_BYTE }` and an empty `main`, and an `expect` of OVER's error.
    - New `tests/project/test_enum_types.sh`, with the license header and a counting compiler as in `test_c_probe.sh:12-21`. Its clang part runs only when `clang` is installed, as `test_vscode.sh` skips what is not.
    - `tests/project/test_check.sh` lines 12-13, 20-21 and 179-180 also exclude `cove-c-enums.cache`.
    - `tests/project/test_c_headers.sh:36` uses the new unsaved-header text.
9. **Documents** (`## Documentation Impact`), then ARCHITECTURE.md and `.agents/ssot`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_constant.cpp` |
| Modify | `src/sema/check_exact.cpp` |
| Modify | `src/sema/check_macros.cpp` |
| Modify | `src/backend/c_probe.h` |
| Modify | `src/backend/c_probe.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/support/diag.h` |
| Modify | `src/support/diag.cpp` |
| Modify | `src/main.cpp` |
| Modify | `tests/diagnostics/exact_parameters/main.cove` |
| Modify | `tests/diagnostics/exact_parameters/colors.h` |
| Modify | `tests/diagnostics/exact_parameters/expected.txt` |
| Modify | `tests/diagnostics/expression_types/main.cove` |
| Modify | `tests/diagnostics/expression_types/expected.txt` |
| Create | `tests/diagnostics/enum_short_types/main.cove` |
| Create | `tests/diagnostics/enum_short_types/flags` |
| Create | `tests/diagnostics/enum_short_types/expected.txt` |
| Create | `tests/errors/enum_value_outside_fixed_type/main.cove` |
| Create | `tests/errors/enum_value_outside_fixed_type/expect` |
| Create | `tests/project/test_enum_types.sh` |
| Modify | `tests/project/test_check.sh` |
| Modify | `tests/project/test_c_headers.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/build.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/exact-parameters.md` |
| Create | `.agents/ssot/enum-types.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

With gcc 13 or clang 18 and no flags, which choose alike for every enum below (checked on both):

| Code | Before | After |
| --- | --- | --- |
| `same<unsigned long>(n, wv + 0)`, `enum Wide wv`, `enum Wide : unsigned long` | error naming `int` | passes |
| `take_int(wv + 0)` | passes | error: has type 'unsigned long' |
| `paint(f ? k : RED)`, `enum Color { RED, GREEN }` | error: the implementation chooses | passes: the `?:` is `unsigned int`, which holds both |
| `same<long>(l, f ? HUGE : 1)`, `enum Big { SMALL = 1, HUGE = 3000000000 }` | error: the implementation chooses | passes |
| `take_int((enum Color)-1)` | error: implementation-defined | error: the constant 4294967295 |
| `take_int(C_ONE + 0)`, `#define C_ONE ((enum c_color)1)` | cannot tell the value | passes: 1 |
| `take_int(sz + 0)`, `enum Sized sz = WORD`, `WORD = sizeof(int)` | passes as `int` | cannot tell the argument's type |
| `take_int(cb.kind + 0)`, `struct c_box { enum { C_SMALL } kind; }` | passes as `int` | cannot tell the argument's type |
| `same<int>(i, (int)3000000000u)` | implementation-defined, message names enums | the same, message without enums |
| `(e + 0).x`, `enum E { A }` | 'int' | 'unsigned int' |
| `(B + 0).x`, `enum F : unsigned char { B }` | 'int' | 'int' |
| `(HUGE + 0).x` | 'int' | 'unsigned int' |
| `(NEXT + 0).x`, `enum Next { NEXT = HUGE + 1 }` | 'int' | 'unsigned int', asked in round 2 |
| `enum Tiny : unsigned char { OVER = 300 }` | no Cove error | error at `OVER` (tests/errors) |
| `enum Byte : unsigned char { TOP = 255, NEXT_BYTE }`, in the same tests/errors file | no Cove error | error at `NEXT_BYTE`, the value 256 |
| `auto little = C_LITTLE; take_int(little);`, header `enum c_big { C_LITTLE = 1, C_LARGE = 3000000000 }`, with gcc | passes: libclang's `int` | error: has type 'enum c_big' |
| `SMALL.x`, with gcc | 'enum Big' | 'enum Big': the compiler's answer, C23's |

With `--cflag -fshort-enums` (`tests/diagnostics/enum_short_types`):

| Code | Result |
| --- | --- |
| `(k + 0).x`, `enum Color { RED, GREEN }` | 'int': `unsigned char` promotes to `int` |
| `take_bool((enum Color)300)` | error: the constant 44, which 'bool' does not hold |
| `(m + 0).x`, `enum Mid { MID = 70000 }` | 'unsigned int': the first of `unsigned char`, `unsigned short` and `unsigned int` that holds 70000 |

`tests/project/test_enum_types.sh`, in the fixture with `source/modes.h` holding `enum c_mode { C_ON = 1u << 31 };` and a main.cove that includes it, declares `enum Color { RED, GREEN }` and calls `take_int(k + 0)` and `take_int(m + 0)`:

- The first `cove check --cc counting-cc` reports both calls as `unsigned int`, after one compiler run. `build/debug/c/cove-c-enums.cache` exists, and no `cove-enum-*` file is left.
- A second check runs no compiler and reports the same.
- With `--cflag -fshort-enums`, one more run; `take_int(k + 0)` passes, and `take_int(m + 0)` still reports `unsigned int`.
- With `--cc /nonexistent/cc`, the check prints the warning `cove: warning: Cove cannot tell the underlying types of enums or the types of their constants, since the C compiler cannot be asked: the C compiler '/nonexistent/cc' could not be started (spec 7.4)`, and both calls get "cannot tell whether argument 1 of 'take_int' converts to its [[exact]] parameter, since Cove does not know the argument's type". It reports no other error. The check fails by those two errors, and the warning alone does not fail it: with the two calls replaced by `take_int(k)`, the check reports the warning and the true error "has type 'enum Color'".
- When `clang` is installed, the test adds `enum Big { SMALL = 1, HUGE = 3000000000 }` and `auto s = SMALL; take_int(s);`, and checks with `--cc clang`. It compiles a C file of the same enum that prints `_Generic(SMALL, int: "int", default: "enum")`, and expects the call to pass when clang says `int` (clang 18) and the error "has type 'enum Big'" when it says `enum` (clang 20 and later), so it holds for every version.

All rows are testable through `make test`; none needs manual checking. The gcc rows are what `make test` checks with `cc`, which is gcc on the supported systems and in CI.

---

## Verification

- `make` builds with clang-tidy; `make test` through the guarded wrapper passes once.
- `grep -n -A2 'if (is_enum(type))' src/sema/types.cpp` shows no `BuiltinKind::Int`; `grep -n 'enums' src/sema/check_exact.cpp` finds nothing; `grep -n 'until plan C' .agents/ssot/*.md` finds nothing.
- Size: with `BASE` the branch this plan started from, `git diff -U0 "$BASE"...HEAD -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'`, added minus removed: at most 270.

---

## Documentation Impact

- `docs/spec.md` 7.4 (Lowering) gains a bullet, the rule: an enum computes as its underlying type (C23 6.7.2.2, 6.3.1.1), so `w + 0` is `unsigned long` for `enum Wide : unsigned long` and `int` for `enum Small : unsigned char`. The type is the fixed one, else the one the C compiler that the build uses chooses with the build's flags. Cove asks the compiler once per build: a header's enum by its name in the C file that declares it, a Cove enum by its values and attributes. So `-fshort-enums` makes `enum Color { RED, GREEN }` an `unsigned char`, which gcc and clang otherwise make `unsigned int`. A fixed type that does not hold one of the enum's values is an error. A constant's own type is the compiler's too, which can differ from C23 6.7.2.2 only for a constant that fits `int` in an enum with a value outside `int`: clang before 20 types it `int`. Cove asks about those constants in the same question. Cove cannot tell the type of a header enum with no name, a Cove enum with a value it does not evaluate, or an enum the compiler rejects, and arithmetic on such an enum's values has unknown type. A compiler that cannot be asked gives a warning, and every enum's type and asked constant's type is one Cove cannot tell.
- `docs/spec.md` 7.13 changes in four places:
    - The `?:` sentence (line 1076) says "An enum branch counts as its underlying type there (7.4)" and drops the error.
    - The enumerators bullet (1089): their type is the C compiler's (7.4), which is C23 6.7.2.2's but where clang before 20 types a constant that fits `int` as `int`; Cove cannot tell it while a value is one it does not evaluate. The header constants bullet (1091) says the same of a header's enumeration constants.
    - The operators bullet (1092) gives `(_BitInt(200))1 || 0`, which is 1 though arithmetic on a `_BitInt(200)` has no value, as its example in place of the enum without a fixed type.
    - The reasons paragraph (1094) drops "arithmetic on an enum without a fixed underlying type" from the implementation's list. In the cannot-tell list it replaces "arithmetic on a constant of a header enum's type" with "arithmetic on an enum whose underlying type Cove cannot tell (7.4)".
- `docs/rationale.md`, "Exact parameters" (line 1104):
    - Why: an enum's arithmetic follows its underlying type, which only the build's compiler knows for an enum without a fixed one.
    - Cost: one `-fsyntax-only` run when the enums change, kept in `cove-c-enums.cache`.
    - Not chosen: `int` for every enum; libclang's `clang_getEnumDeclIntegerType`; cannot tell for every enum without a fixed type; C23's constant types where the compiler gives others.
- `docs/build.md`: the `cove check` paragraph (line 240) gains a sentence on the enum question, its cache, and its warning when the compiler cannot be asked; the unsaved-header warning at line 264 gets the new text.
- `ARCHITECTURE.md`:
    - Item 4 (line 8): replace "an enum computing as its fixed underlying type (`integer_type_of`, through `computing`)" with `TagInfo::underlying`, which `decide_enum_types` records before any module (its rounds and `enum_question`), and which the free `integer_type_of`, `promoted` and `common_arithmetic` read; `TagInfo::constant_types`, read by `c_value_type` and `constant_type`. Also the range error in `check_tag`.
    - Item 5's probe paragraph (line 9): `probe_enum_types`, `syntax_errors`, the question shape and the cache.
    - `generate_c`'s stage list (line 11) names the enum question inside type checking.
- `.agents/ssot/exact-parameters.md`: in Plan choices, "an enum without a fixed underlying type computing as `int` only from 0 to `INT_MAX`…" becomes "an enum computing as its underlying type ([enum-types.md](enum-types.md))". The "Enums in arithmetic, until plan C" gap is deleted.
- New `.agents/ssot/enum-types.md`, with a line in `.agents/ssot/README.md`:
    - Decisions: the user's of 2026-12-01.
    - Decisions: the coordinator's revisions of 2026-12-02 under the cornerstones: a warning, not an error, for a compiler that cannot be asked; constants' types follow the compiler.
    - Plan choices: this plan's, open to change: the compiler asked for every enum without a fixed type and every header enum, Cove enums by values and attributes, the constants asked, rounds, the cases Cove cannot tell, the range error, the unknown constant type.
    - Known gaps: none of this plan's own; the cases Cove cannot tell are rules of spec 7.4.

---

## Potential Challenges

- **Diagnostic order.** `decide_enum_types` evaluates enumerator values before any module is checked, so an error that `lower_type` reports inside an enumerator's cast comes earlier. Errors are reported once by place and message, so only the order moves; check the diagnostics tests' order after step 8.
- **Warm header cache.** `TagInfo::c_place` and `Context::files` are restored from the header cache (`place` lines, c_headers.cpp:1662, and the context's files, line 1683), so `enum_context` works on a warm run; `test_enum_types.sh`'s second check covers it.
- **Tests that depend on the compiler's choice.** Every enum's underlying type in a test is one gcc and clang choose alike for (values within 64 bits). The constant rows (`C_LITTLE`, `SMALL`) give gcc's and clang 20's answer; `make test` uses `cc`, gcc in CI and on Ubuntu, and only `test_enum_types.sh` asks clang, against clang's own answer.
- **Header constants by name.** A header constant whose name is also a macro is not in `CDeclarations::values` (c_headers.h:91), so it is never asked and keeps the macro's type; a constant line names only constants Cove reads as values.
- **Iterating the tag deque.** `lower_tag` appends to `TypeTable::_tags`, so `decide_enum_types` collects the header enums before it walks the modules, as the snippet shows.

---

## Critical Files

- [src/backend/c_probe.cpp](../src/backend/c_probe.cpp): `probe_c_names` and `run_probe`, the precedent the enum probe follows and shares `syntax_errors` with.
- [src/sema/check_constant.cpp](../src/sema/check_constant.cpp): the evaluator, `enum_values` and `enum_constants_type`.
- [src/sema/types.cpp](../src/sema/types.cpp): `promoted`, `common_arithmetic`, `make_tag`.
- [src/sema/check_exact.cpp](../src/sema/check_exact.cpp): `check_exact_branches`, `fits_as_constant`.
- [src/parse/parser.h:22](../src/parse/parser.h#L22): `TypeOracle`, the precedent for a stage asking a later layer.
- [src/main.cpp:521](../src/main.cpp#L521): `generate_c`, the stage order.
- [plans/implemented/checked-test-conversions.md](implemented/checked-test-conversions.md), notes 5, 17 and 18: the workarounds this plan removes.

---

## Non-Goals

- **Macros' types from libclang.** An object-like macro, `#define C_ONE ((enum c_color)1)` included, keeps the type libclang's probe gives it, which is clang's; this plan asks only about enums.
- **Asking with an enum's real C.** A Cove enum whose value Cove does not evaluate, such as `sizeof`, could be asked as the backend prints it, but only once the module's C is printed, after checking.
- **A header enum without a name.** No C text names it outside its declaration.
- **Errors the C compiler reports in an enum,** such as values no type holds or a fixed type that is no integer type, stay the C compiler's (plan L). The question then answers null.

---

## Notes

[^budget]: Estimated code lines added (removed) by step: 1, types: 15 (3). 2, the evaluator: 80 (30), with `decide_enum_types` about 30, `enum_question` about 28 with the header constants, `c_value_type` 8 and `constant_type` 6, against `integer_type_of`, `computing`'s enum arms and `fit_bits`' null branch. 3, check.h and check.cpp: 26 (1). 4, check_exact and check_expr: 3 (17). 5, check_macros: 3 (3). 6, the probe and `warning_general`: 180 (24), with `probe_enum_types` about 90 with the pieces, `syntax_errors` about 28 replacing about 22 lines of `run_probe`, `c_integer_text` 10, `enum_piece_text` 22, `enum_context` 8, constants 4, `warning_general` 6. 7, main: 5 (1). That makes 312 added and 79 removed by this count, so 233 net, with 270 as the hard limit for what the estimate misses. The constants add about 85 of the 312.

[^one-field]: The report's group 7 names this as the missing piece: one underlying type that `promoted()`, `common_arithmetic` and `integer_type_of` all read. With the field, the `?:` block in `check_exact_branches`, `computing`'s split between Implementation for Cove enums and Unevaluated for C enums, and `fit_bits`' rule that an enum without a fixed type holds only 0 to `INT_MAX` all become one read.

[^rounds]: A cycle, such as `enum A { X = (enum B)1 }` beside `enum B { Y = (enum A)1 }`, never completes a question, so both stay null. C rejects it anyway, as a cast to an incomplete enum. Deciding lazily at each use was rejected. `TypeTable::promoted` has no way to ask, so every caller would need a Checker wrapper, and a lazy question costs one compiler run per enum on a cold check. In the common case one round asks every enum in one run.

[^seam]: An abstract class like `TypeOracle` would carry a single method here. `HeaderReader::read_type` already takes `std::function` callbacks for a caller-provided answer ([src/sema/c_headers.cpp:188](../src/sema/c_headers.cpp#L188)), and the seam is the same: the stage that needs the answer defines its shape, and the layer that can answer provides it.

[^pointer-form]: `_Generic((T)0, unsigned int: 1, …)` works too, but a cast to an incomplete enum is an error on every candidate line. Fourteen errors would pass clang's limit of 20 per file and stop the whole run. The pointer form gives no error there. Checked with gcc 13.3 and clang 18.1 under `-std=c2x -pedantic-errors -w`: `enum Pos { P0 }` fails only the `unsigned int *` line, and `enum Fwd;` fails none.

[^header-names]: libclang's `clang_getEnumDeclIntegerType`, the brief's candidate, was not chosen. It gives clang's choice, not the configured compiler's: for `enum W { W0 = (__int128)1 << 70 }` gcc 13 chooses `unsigned __int128` and clang 18 `unsigned long long`. And libclang 18 cannot say whether a type was fixed or chosen, so even its fixed answers could not be told apart. Asking the compiler by name answers fixed and chosen types alike, with every attribute and macro of the real definition.

[^cove-values]: gcc documents its choice as a function of the values, `-fshort-enums` and the `packed` attribute ("the type is unsigned int if there are no negative values in the enumeration, otherwise int"), and clang follows it. C23 6.7.2.2 frames the requirement by the values too. The Cove enum's printed definition would also be exact. But its enumerators may name other modules' symbols, constexpr objects and macros, whose declarations exist only in the printed C, which comes after checking.

[^cannot-start]: `decide_conditionals` stops with an error because without the compiler Cove cannot tell which code exists. Here every other check stays exact, so stopping every `cove check` would turn a narrow "cannot tell" into a broken tool (the coordinator's revision, 2026-12-02). The warning has no place, since it concerns every enum, header ones included; one warning per enum would repeat it for each enum of the system headers.

[^constant-rule]: C23 6.7.2.2: after the list, the constants have type `int` when every value fits it, else the enum's type, and a fixed type gives them the enum's type. Checked with gcc 13.3 and clang 18.1: `enum F : unsigned char { B }` gives `B` the enum's type on both, and `enum Bg { SM = 1, HG = 3000000000 }` gives `SM` the enum's type on gcc and `int` on clang, and `HG` the enum's type on both.

[^constant-rounds]: A constant's type changes values computed from it: `SMALL - 2` is 4294967295 as `enum Big` (`unsigned int`) and -1 as `int`. A Cove enum that uses an asked constant cannot compute before the answer, since C23's answer, the enum's type, needs the enum's underlying type, which is open in that round. So such an enum is asked in a later round, with the answer in place. The cost is in probe slots: each asked constant takes one, because clang 18 gives an error on each of them, while gcc and clang 20 give none. A flags enum with `1u << 31` and 31 smaller flags asks 31 constants, about two probe files; for a header enum each extra file parses the module's headers again, in the same compiler run. Only enums with a value outside `int` ask any.

---

## Implementation Notes

1. **No `warning_general`.** The plan adds `warning_general` to `src/support/diag.cpp`. `warning(Loc{}, message)` already prints `cove: warning: <message>` without a place and makes it an error under `-Werror`, the same output, so `probe_enum_types` calls it and diag.h and diag.cpp are unchanged.
2. **`probe_enum_types` takes the cache lines of earlier rounds.** With the plan's API each call writes only its own answers, so a program that asks in two rounds would overwrite round 1's answers with round 2's and the next check would ask again, one compiler run per check forever. `probe_enum_types` takes `std::set<std::string> &kept`, the lines of this check's earlier calls, adds its own and writes them all; `generate_c`'s lambda owns the set.
3. **`enum_question` takes the header constants.** The plan has `enum_question(TagInfo &)` scan every context's entries per header enum. `decide_enum_types` collects them once (`header_constants`, a `HeaderConstants` map from tag to its constants and values) and passes it in; `asked_constants`' rule is inline in `enum_question`.
4. **A header constant outside `int` has the enum's type.** The plan's table gives `BN1` and `HUGE` "the enum" before and after, but before this plan a header constant had libclang's type, and libclang, as clang 18's AST, gives a constant outside `int` the enum's underlying type (`C_LARGE` of `enum c_big { C_LITTLE = 1, C_LARGE = 3000000000 }` is `unsigned int`), a type compatible with the enum's, which no C text, `_Generic` included, can tell from it. So `enum_question` gives every constant of a header enum with a value outside `int` the enum's type, C23's and gcc's, which the asked ones then replace with the compiler's answer, and header and Cove constants agree. My choice pending the user's review.
5. **Stand-in names.** A Cove enum's stand-in enumerators are `cove_enum_<i>_<name>__`, by the enumerator's name, not `cove_enum_<i>_<j>__`, so a constant line spells its constant without looking up its index.
6. **`c_integer_text` and the least `long`.** The least `long` is spelled by the 128-bit form, `((int128_t)-1 * 4294967296 * 4294967296 + 9223372036854775808u)`, not `(-9223372036854775807 - 1)`, which saves a branch; the value is the same.
7. **`c_attributes_text`.** `attributes_text` reads the backend's active instances for its check of a mocked `cleanup` function, and there are none while checking, so the formatting moved to `c_attributes_text` (`src/backend/c_printer.cpp`), which `attributes_text` calls after its check and the probe calls alone.
8. **A cast to an enum Cove cannot tell.** `cast_constant` turns an Unevaluated cast into None (judged by its type) for a value WideInt cannot hold; for a cast to an enum whose underlying type Cove cannot tell, it keeps Unevaluated, so `take_int((enum Color)-1)` without a compiler is "cannot tell the argument's value", as the plan's table says, not a type error.
9. **The digest.** A question's digest is `c_digest` of its context followed by its first piece as file 0, piece 0 would print it, which holds the type, the values, the attributes and the constants the plan lists, and which no file number or place changes.
10. **The module of an open Cove enum.** `decide_enum_types` keeps each open Cove enum's module and sets `_module` to it before its question in a later round, as the plan's snippet sets it only while walking the modules.
11. **Audit round 1 fixes.**
    - *A header enum without a name* (`enum { C_FLAG = 0x80000000u };`): the plan's Non-Goal says no C text names it, and with note 4 its constant outside `int` had the enum's type with no underlying type, so `C_FLAG + 0` became one Cove cannot tell where libclang had answered. `__typeof__` of a constant outside `int` names it: that constant has the enum's type under gcc and C23 and its underlying type under clang 18 (checked: `B` of `enum { A = -1, B = 0x80000000u }` is `long` in clang 18's AST), compatible either way. Invariant: `EnumQuestion::spelling` is the only C text a header question names its enum by, set in `enum_question`; `enum_context` and `enum_piece_text` read it, and an empty one is never asked. An enum without a name whose values all fit `int`, as `struct c_box`'s member, still cannot tell, as the plan's row says; naming it through a member of a named record is a question for the user.
    - *Types memoized during the rounds*: `decl_type` and `check_expr` memoize, so a `constexpr auto H = HUGE + 0;` read in round 1 kept the unknown type for the whole check. Round 2 of the audit rejected a first fix that checked no expression while the types were decided, which left a type written through `typeof` unknown for good, and round 3 a second, two passes of rounds, as its second pass memoized again against the enums still open (under clang 18, `NX` of `enum Nx { NX = (typeof(S2))-1 }` came out 4294967295 where `S2` is an `int`). Invariant now: nothing a round computes with the types still open outlives the round. `check_expr` records each expression it types while `decide_enum_types` runs (`_round_exprs`), and the end of each round resets their `sem` and `auto_derefs`, beside `_enum_values` and `_decl_types`; each round first lowers the fixed types still unknown. An open enum has no underlying type, so what is derived from it in a round is unknown or Unevaluated, never a wrong value, and the next round computes it again with the answers. One limit remains: an error that a round reports while checking an expression in a `typeof`, as an `[[exact]]` call there, is reported with the types of that round; diagnostics are not held during the rounds, as `set_diagnostics_quiet` still counts the errors it holds.
    - *Answers without a type are cached*: an incomplete header enum, a rejected question or several candidate lines are a run's definite answer, so the cache keeps every answer of a run that held, as a verdict `<BuiltinKind or -1> <i, e or u per constant>` (`asked_verdict`, `verdict_answer`), which also merges the plan's three answer helpers into two. Invariant: a question has a verdict exactly when a cache line or a run without a problem answered it.
    - *A question's type is asked once*: `place_enum_question` starts a new file when a question's first piece could not hold its type and one constant, so no piece without constants takes the type slot.
    - *Tests*: `tests/errors/enum_value_outside_fixed_type` became `tests/diagnostics/enum_types`, which pins both range errors with their places, the second round through a `constexpr auto` object, the 64-bit spellings of `c_integer_text`, the header enum without a name, and `typeof` in a fixed type, a cast and a typedef, also through an enum decided in a later round; `test_enum_types.sh` pins two rounds cached, a header question split over two probe files, a constant of each asserted, under clang too, an answer without a type cached, gcc's `unsigned __int128` beyond 64 bits, clang's answer for a header constant, and clang 18's `int` for a constant read through `typeof` in a later round.
    - *Docs*: the one run per check is one per round in spec 7.4, build.md and the rationale.
12. **Size.** The plan's hard budget is 270 net code lines by its Verification formula; the branch adds about 377. The probe needs about 90 lines more than the plan estimated (pieces split over files, the shared `syntax_errors`, the verdicts), the evaluator about 50 more (`decide_enum_types`' module tracking, `header_constants`, the round fixes above), with `c_attributes_text` and the range error besides. Every line serves the plan or an audit fix; my choice pending the user's review, as a question in the report.
