# Lowercase C Keywords — Implementation Plan

## Overview

Cove gets three keywords that spell C's `_Atomic`, `_Complex` and `_BitInt` in lowercase: `atomic` (both C forms, the qualifier `atomic int *p` and the specifier `atomic(int *) p`), `complex` (`double complex z;`) and `bitint` (`bitint(24)`, `unsigned bitint(24)`). Each lowers to C's spelling, so the generated C still writes `_Atomic`, `_Complex` and `_BitInt(N)`. The old spellings in a `.cove` file become lexer errors that say what to write, through the same table that rejects `_Bool` ([src/lex/lexer.cpp:68](src/lex/lexer.cpp#L68)). Messages, hover and instance names spell the types as Cove does (`atomic int *`, `double complex`, `bitint(24)`); mangled names already do. C headers read through libclang are unaffected.

The change touches the lexer's tables, the parser's keyword strings, the two shared type-spelling helpers (`builtin_spelling`, `qualifiers_text`), which gain a `Spelling` argument so each caller says whether it writes Cove or C, the keyword hover texts in `WORDS`, a handful of messages, the VS Code grammar and completion list, the docs, std's one `_Atomic` and the tests that write the old spellings. It builds on `feature/matrix-types`, which adds one more `_Atomic` message and spec text (step 1). Line numbers are those of `main` at 68735b08; on the matrix branch some shift, so find each place by the symbol named beside it.

**Budget (hard):** at most **85 added lines of code under `src/`** and **110 added lines in all** under `src/`, by the formulas in `## Verification`, where a changed line counts as added. The estimate is about 78 code lines and 94 in all; about 4 lines are deleted ([Addendum: Size estimate](#addendum-size-estimate)). Tests add at most 240 lines, most of them expected outputs whose spelling changes. If the implementation passes a limit, stop and report rather than trimming by special cases.

---

## Decisions made by the user (2026-12-18)

1. `atomic`, `complex` and `bitint(N)` are Cove keywords that lower to `_Atomic`, `_Complex` and `_BitInt(N)`.
2. The old spellings in Cove code are errors that say what to write, like `_Bool`, not warnings.
3. The spelling for `_BitInt(N)` is `bitint(N)`, and `unsigned bitint(N)` for the unsigned type.
4. No `weak_atomic` or other ordering qualifier: the operators on an `atomic` object keep C's sequentially consistent meaning. Explicit memory orders belong to std's planned atomics (ROADMAP's `std::thread` over `stdatomic.h`), out of scope here.

Everything below that is not one of these four is a choice of this plan.

---

## Architecture Decisions

### The old spellings join the lexer's table of rejected words

`_Atomic`, `_Complex` and `_BitInt` leave `KEYWORDS` ([src/lex/lexer.cpp:22](src/lex/lexer.cpp#L22)), and `atomic`, `bitint` and `complex` take their slots. The old words become entries of `UNSUPPORTED_WORDS` ([src/lex/lexer.cpp:68](src/lex/lexer.cpp#L68)), the precedent: `_Bool`, `_Alignas`, `_Alignof`, `_Static_assert` and `_Thread_local` are rejected there with message 0, `is C11's spelling, which Cove does not take: write '%s' (spec 7.1)`. `report_unsupported_tokens` ([src/lex/lexer.cpp:787](src/lex/lexer.cpp#L787)) already reports any identifier in that table, on every line, and the build stops after lexing, so no later stage meets the old words.

The three get a new message, appended as index 14: `is C's spelling, which Cove does not take: write '%s' (spec 7.1)`.[^c-message]

| Cove source | Error |
|---|---|
| `_Atomic(int *) slot;` | `'_Atomic' is C's spelling, which Cove does not take: write 'atomic' (spec 7.1)` |
| `double _Complex z;` | `'_Complex' is C's spelling, which Cove does not take: write 'complex' (spec 7.1)` |
| `unsigned _BitInt(8) small;` | `'_BitInt' is C's spelling, which Cove does not take: write 'bitint' (spec 7.1)` |
| `_Bool ok;` | unchanged: `'_Bool' is C11's spelling, …: write 'bool' (spec 7.1)` |

### The parser reads the new words where it read the old ones

Every string `"_Atomic"`, `"_Complex"` and `"_BitInt"` in the parser becomes `"atomic"`, `"complex"` and `"bitint"`. The grammar does not change: `atomic` followed by `(` is the specifier and otherwise a qualifier, exactly as `_Atomic` was ([src/parse/parse_decl.cpp:793](src/parse/parse_decl.cpp#L793), [:1027](src/parse/parse_decl.cpp#L1027)). The AST keeps `QUAL_ATOMIC`, `TypeKind::AtomicSpecifier`, `BuiltinKind::*Complex` and `BuiltinKind::*BitInt`, which name meanings, not spellings.

### Messages spell types as Cove does; the generated C as C does

This follows the vector precedent. `describe_type` writes a vector as Cove spells it, `float<4>` ([src/sema/types.cpp:911](src/sema/types.cpp#L911)), and `spelled` writes the C compiler's form, `typeof(float __attribute__((vector_size(…))))` ([src/sema/types.cpp:1256](src/sema/types.cpp#L1256)). The 128-bit precedent, `int128_t` in messages and C alike, needs only one spelling because `cove_types.h` typedefs that name; C has no way to spell `atomic`.[^one-spelling]

Both sides share two helpers in [src/parse/ast.cpp](src/parse/ast.cpp): `builtin_spelling` (line 56) and `qualifiers_text` (line 179). Each gains a `Spelling` argument, and every caller passes it explicitly:[^spelling-argument]

- `Spelling::Cove`: `describe_type` (messages, hover, instance names such as `struct Box<bitint(24)>`) and `mangled_type`.
- `Spelling::C`: the C printer ([src/backend/c_printer.cpp](src/backend/c_printer.cpp)), `spelled` (C questions and declarations) and the enum probe ([src/backend/c_probe.cpp:292](src/backend/c_probe.cpp#L292)).

| Type | Cove spelling (messages, hover) | C spelling (generated C) | Mangled (unchanged) |
|---|---|---|---|
| pointer to atomic `int` | `atomic int *` | `_Atomic int *` | `atomic_int_ptr` |
| atomic pointer to `int` | `int *atomic` | `int *_Atomic` / `_Atomic(int *)` | `int_ptr_atomic` |
| complex `double` | `double complex` | `double _Complex` | `double_complex` |
| 24-bit unsigned | `unsigned bitint(24)` | `unsigned _BitInt(24)` | `unsigned_bitint24` |

`mangled_type` already writes `atomic`, `double_complex` and `bitint24`. With `Spelling::Cove` it gets `double complex` from `builtin_spelling` directly, so its string replacement of `_Complex` by `complex` ([src/sema/types.cpp:1298](src/sema/types.cpp#L1298)) is deleted. No mangled name changes.

### complex.h's macro `complex` means the same type

`complex.h` defines `#define complex _Complex`. Once `complex` is a keyword, the lexer never hands it to name resolution, so the macro is never looked up, never typed and never guarded (`written_names` holds only resolved names). The generated C writes `_Complex`, so the macro is never expanded either. A module may import `complex.h` and write `double complex z = 3.0 + 4.0 * I;`, which today is the error `expected ';' after declaration, found 'z'`.[^complex-probe]

### A C name spelled like one of the new keywords cannot be named from Cove

This is what holds already for a C name spelled `defer`, `impl` or `self`: a use is a parse error such as `expected a name, found atomic`. No header on the machine declares `atomic`, `complex` or `bitint` as a name; `complex.h`'s macro is the only C use, and it means the same type (above). glib writes `atomic` only as a parameter name, which Cove never needs. The case is recorded as a known gap, not handled.[^c-names]

### std's planned atomics cannot be a module named `atomic`

A module path segment that is a keyword is rejected ([src/modules/module_graph.cpp:51](src/modules/module_graph.cpp#L51)), so `std::thread::atomic` or `std::atomic` can no longer be a module, and `atomic` no function or variable name. A generic struct `Atomic<T>` or functions such as `atomic_load` (one identifier) are unaffected. The ROADMAP row names no module, so nothing changes there; the ssot line records the constraint.

### The branch stacks on matrix-types

`feature/matrix-types` adds `a matrix cannot be '_Atomic': …` in `Checker::lower_type` (src/sema/check_type.cpp), spec 7.17's `_Atomic` text and a diagnostics test, and it edits the same `WORDS` entry for `float`. This plan renames those too (step 12), so it starts from a tree that has them.[^stack]

---

## Public API

Internal to the compiler; no Cove-facing API besides the keywords. In [src/parse/ast.h](src/parse/ast.h), replacing the declarations at lines 210-211 and 221-222:

```cpp
/** The language a type is written in: Cove's, for messages, hover and mangled names, or C's, for the generated C. */
enum class Spelling : uint8_t { Cove, C };

/**
 * A builtin type as `spelling` writes it, without a bit-precise width: `double complex` and `unsigned bitint` in Cove,
 * `double _Complex` and `unsigned _BitInt` in C; 128-bit integers as `cove_types.h` names them in both.
 */
std::string_view builtin_spelling(BuiltinKind kind, Spelling spelling);

/** Qualifier keywords as `spelling` writes them, each followed by a space: `const atomic ` in Cove, `const _Atomic `. */
std::string qualifiers_text(uint8_t quals, Spelling spelling);
```

Put `Spelling` just above `builtin_spelling`.

---

## Internal Structure

[src/parse/ast.cpp](src/parse/ast.cpp), the five cases that differ (lines 94-103), and the atomic line of `qualifiers_text` (line 184):

```cpp
    case BuiltinKind::FloatComplex:
        return spelling == Spelling::C ? "float _Complex" : "float complex";
    case BuiltinKind::DoubleComplex:
        return spelling == Spelling::C ? "double _Complex" : "double complex";
    case BuiltinKind::LongDoubleComplex:
        return spelling == Spelling::C ? "long double _Complex" : "long double complex";
    case BuiltinKind::BitInt:
        return spelling == Spelling::C ? "_BitInt" : "bitint";
    case BuiltinKind::UnsignedBitInt:
        return spelling == Spelling::C ? "unsigned _BitInt" : "unsigned bitint";
```

```cpp
    out += (quals & QUAL_ATOMIC) != 0 ? (spelling == Spelling::C ? "_Atomic " : "atomic ") : "";
```

[src/sema/types.cpp](src/sema/types.cpp), `builtin_text` (line 114):

```cpp
/** A builtin type as `spelling` writes it, with its width: `bitint(24)` in Cove, `_BitInt(24)` in C. */
std::string builtin_text(const SemType *type, Spelling spelling) {
    std::string width = is_bit_int(type) ? "(" + std::to_string(type->bits) + ")" : "";

    return std::string(builtin_spelling(type->builtin, spelling)) + width;
}
```

[src/lex/lexer.cpp](src/lex/lexer.cpp), the end of `UNSUPPORTED_MESSAGES` and of `UNSUPPORTED_WORDS` (let clang-format wrap the rows):

```cpp
    "is not Cove: write a '#pragma' line (spec 7.1)",
    "is C's spelling, which Cove does not take: write '%s' (spec 7.1)",
});
…
    {"__asm__", 12, ""}, {"__asm", 12, ""}, {"_Pragma", 13, ""}, {"_Atomic", 14, "atomic"},
    {"_Complex", 14, "complex"}, {"_BitInt", 14, "bitint"},
```

---

## Ordered Implementation Steps

0. **Branch.** If `git -C /home/jika/cpp/covelang merge-base --is-ancestor feature/matrix-types main` succeeds, branch `feature/lowercase-c-keywords` from `main`; otherwise branch it from `feature/matrix-types`'s tip, so it stacks on that branch. Before branching from the tip, `git -C /home/jika/cpp/covelang/.worktrees/matrix-types status --porcelain` must print nothing; if it prints anything, stop and report. Check: `grep -n "a matrix cannot be" src/sema/check_type.cpp` finds the matrix message.

1. **Spelling helpers.** In [src/parse/ast.h](src/parse/ast.h) add `Spelling` and change both declarations as `## Public API` shows. In [src/parse/ast.cpp](src/parse/ast.cpp) give `builtin_spelling` (line 56) and `qualifiers_text` (line 179) the `Spelling spelling` parameter and change the five cases and the atomic line as `## Internal Structure` shows. Check: the build fails at every caller, which steps 2-3 fix.

2. **C callers pass `Spelling::C`.** [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `unqualified_base_text` (line 777), `base_type_text` (805), `declarator_text` (825, 832), `typedef_ahead_text` (865), `function_base_text` (944). [src/backend/c_probe.cpp:292](src/backend/c_probe.cpp#L292). In [src/sema/types.cpp](src/sema/types.cpp) `spelled`: line 1233 (`qualifiers_text`), 1256 (the vector lane's `builtin_spelling`) and 1262 (`builtin_text`). Leave `TypeKind::AtomicSpecifier`'s `"_Atomic("` (c_printer.cpp:791) as it is: it writes C.

3. **Cove callers pass `Spelling::Cove`.** In [src/sema/types.cpp](src/sema/types.cpp): change `builtin_text` (line 114) as `## Internal Structure` shows; in `describe_type` (line 883) every `qualifiers_text(type->quals)` (lines 886, 888, 892, 905, 909, 911) and the `builtin_text(type)` of line 888 pass `Spelling::Cove`; in `mangled_type` (line 1279) the `builtin_spelling` of line 1296 passes `Spelling::Cove`, and delete the `if (is_complex(type)) { form.replace(…); }` block and its blank line (lines 1298-1300). Check: `grep -n "qualifiers_text\|builtin_spelling\|builtin_text" src -r` shows a `Spelling::` argument on every call; `make` builds.

4. **Lexer.** In [src/lex/lexer.cpp](src/lex/lexer.cpp): in `KEYWORDS` (line 31) replace `"_Atomic"`, `"_BitInt"`, `"_Complex"` by `"atomic"`, `"bitint"`, `"complex"` in the same slots; in `UNSUPPORTED_MESSAGES` change message 5 (line 54) to `use a 'complex' type` and append the new message 14; append the three `UNSUPPORTED_WORDS` entries. Extend the `KEYWORDS` doc comment (line 19): "… and the Cove keywords of spec 7.1, `atomic`, `bitint` and `complex` among them, which stand for C's `_Atomic`, `_BitInt` and `_Complex`." Check: the `static_assert` on `names_exactly` fails until step 5.

5. **Hover texts.** In [src/lex/words.h](src/lex/words.h) rename the entries `_Atomic`, `_BitInt` and `_Complex` (lines 268-284) to `atomic`, `bitint` and `complex`, in place, with these texts (each paragraph ends in `\n` but the last, as `well_formed` requires; wrap at the file's width):
    - `atomic`: "`atomic int`, a qualifier, or `atomic(T)`, a specifier, makes an atomic type: reads and writes of its objects are atomic, and so are the compound assignments, increments and decrements on them, each sequentially consistent. `atomic int *p` is a pointer to an atomic `int`, and `atomic(int *) p` an atomic pointer." / "It is C's `_Atomic`, which the generated C writes. For another memory order, call the `_explicit` functions of `stdatomic.h`." / "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.3.5, atomic type specifiers; C23 6.7.4, type qualifiers."
    - `bitint`: "`bitint(N)` is a signed integer type of exactly `N` bits, and `unsigned bitint(N)` an unsigned one: C's `_BitInt(N)`." / "In Cove `N` is a decimal literal, at least 2 for a signed type and 1 for an unsigned one. A bit-precise type is not promoted, so `bitint(8) + bitint(8)` is `bitint(8)`. No impl attaches to it." / "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); [spec 7.10](https://covelang.org/spec/7-10-128-bit-integers/); C23 6.7.3, type specifiers; C23 6.2.5, types."
    - `complex`: "`complex` makes a complex type of a real floating type, `float complex`, `double complex` or `long double complex`: C's `_Complex`." / the existing second paragraph / "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); [spec 7.10](https://covelang.org/spec/7-10-128-bit-integers/); C23 6.7.3, type specifiers; C23 6.2.5, types."
    - In the `double` entry (line 105) write `double complex`, and in the `float` entry (line 130, or the matrix branch's text) `float complex`.

    Check: `make` builds, so `names_exactly` and `well_formed` hold.

6. **Parser.** In [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp): `SPECIFIER_WEIGHTS` (line 48), `qualifier_bit` (line 148), `parse_decl_specifiers` (lines 793 and 798), the complex-integer message (line 832: `use 'double complex', or a struct of two integers`), `parse_bitint_width` (lines 1012-1014: `after bitint`, `to close bitint`), `parse_explicit_type_specifier` (line 1027) and `parse_atomic_specifier` (lines 1270-1272: `after atomic`, `to close atomic`). In [src/parse/parser.cpp](src/parse/parser.cpp): `TYPE_START_KEYWORDS` (lines 19-20) and the `QUALIFIERS` of `starts_after_operand` (line 566). Update the comments that describe Cove source: parse_decl.cpp lines 780, 1009 and 1271. Check: `grep -n '"_Atomic"\|"_Complex"\|"_BitInt"' src/parse/*.cpp` prints nothing.

7. **Messages.** [src/sema/check_type.cpp](src/sema/check_type.cpp) `lower_bit_int` (lines 110-113): `the width of 'bitint' must be a decimal literal, as in 'bitint(24)' (spec 7.1)`, `an unsigned 'bitint' needs at least 1 bit (spec 7.1)`, `a signed 'bitint' needs at least 2 bits (spec 7.1)`; its doc comment (line 100) and `lower_base`'s (line 53) name `bitint(N)` and `atomic(T)`. [src/sema/collect_impls.cpp:169](src/sema/collect_impls.cpp#L169): `… such as 'int' but 'bitint' and 'complex' ones, …`. [src/sema/check_expr.cpp](src/sema/check_expr.cpp) `note_slice_type` (line 405): `… but not 'atomic' (spec 7.14)`; `integer_literal_type` (line 872): `…, a bitint literal beyond 64 bits`. Leave every other comment under `src/` that names C's spelling as it is: those describe C23, libclang or the generated C. Check: `grep -rn "'_Atomic'\|'_Complex'\|'_BitInt'\|_BitInt literal" src` prints nothing.

8. **std.** [lib/std/test.cove:70](lib/std/test.cove#L70): `static atomic int failures;`. Doc comments: [lib/std/libc/limits.cove:248](lib/std/libc/limits.cove#L248) `bitint(N)`, [lib/std/libc/stdint.cove:97](lib/std/libc/stdint.cove#L97) `a wide bitint value`. Then `make PROFILE=release` and `make PROFILE=release api-docs`. Check: `git status docs/api` shows `std/libc/limits.md` and `std/libc/stdint.md` changed.

9. **Editor.** In [tools/vscode/gen_grammar.py](tools/vscode/gen_grammar.py) `KEYWORD_CLASSES`: `bitint` and `complex` replace `_BitInt` and `_Complex` in `storage.type.primitive.cove` (line 28), `atomic` replaces `_Atomic` in `storage.modifier.cove` (line 33). Regenerate: `python3 tools/vscode/gen_grammar.py src/lex/lexer.cpp > editors/vscode/syntaxes/cove.tmLanguage.json`. In [editors/vscode/completion.js:39](editors/vscode/completion.js#L39) `SPACED_KEYWORDS`: `complex` replaces `_Complex`; `atomic` and `bitint` stay out, as each may take `(`.

10. **Existing tests.** Rename the old spellings in Cove code, keep C headers (`tests/diagnostics/bit_precise_complex/bits.h`) as they are, and rename the identifiers that are now keywords:
    - `tests/errors/vector_atomic_lanes/main.cove` (line 1), `tests/run/file_scope_later_types/main.cove` (line 11), `tests/run/const_type_arguments/main.cove` (lines 3, 37, 39), `tests/run/macro_calls/main.cove` (line 78), `tests/diagnostics/exact_parameters/main.cove` (176, 179, 180), `tests/diagnostics/generics_bodies/main.cove` (93), `tests/diagnostics/unknown_reasons/main.cove` (comment, 70), `tests/diagnostics/builtin_impls/main.cove` (11, 12), `tests/diagnostics/bit_precise_complex/main.cove` (all), `tests/diagnostics/unsupported_declarations/main.cove` (7: `complex int z;`).
    - `tests/diagnostics/slice_conversions/main.cove`: `_Atomic` → `atomic`, and the parameter `atomic` (line 172, used at 174) → `shared`.
    - `tests/diagnostics/incompatible_conversions/main.cove`: line 125 `atomic int a;`, and the local `atomic` (lines 135, 152) → `shared`.
    - Regenerate each changed diagnostics test's `expected.txt` with `cove emit` as `tests/run.sh` runs it, and read the diff: every changed line differs only by a spelling (`_Atomic` → `atomic`, `_BitInt(N)` → `bitint(N)`, `T _Complex` → `T complex`) or by a column on a line whose source got shorter. Any other change is a defect.

11. **New tests.**
    - Append to `tests/diagnostics/unsupported_lexical/main.cove`, after line 24:
      ```text
      _Atomic(int *) slot;
      double _Complex z;
      unsigned _BitInt(8) small;
      ```
      and append the three errors of `## Expected Behaviour` case 1 to its `expected.txt`, after the `__typeof__` line.
    - `tests/diagnostics/lowercase_c_keywords/main.cove` and `expected.txt`, as case 3 gives them.
    - `tests/run/lowercase_c_keywords/main.cove`, `parts.cove` and `expected.txt`, as case 2 gives them.

12. **Matrix types.** `src/sema/check_type.cpp`, `Checker::lower_type`: the message becomes `a matrix cannot be 'atomic': C would load and store it through libatomic, which takes a hidden lock for any matrix over 16 bytes; guard it with a mutex instead (spec 7.17)`, and its comment `Where `atomic` is written`. `tests/diagnostics/matrix_types/main.cove` (lines 3, 14, 15) and its `expected.txt` (two lines, the first at column 15). `docs/spec/7-17-matrix-types.md`: `atomic` for each `_Atomic` of the Declaring bullet, and `bitint(8)<2,2>` in its table. `docs/rationale/matrix-types.md`: the `_Atomic` matrices bullet says `atomic` matrices. Check: `grep -rn "_Atomic\|_BitInt\|_Complex" src/sema/check_type.cpp tests/diagnostics/matrix_types docs/spec/7-17-matrix-types.md docs/rationale/matrix-types.md` prints nothing.

13. **Spec.** [docs/spec/7-1-supported-c.md](docs/spec/7-1-supported-c.md):
    - Line 9: "… `_Decimal128`, the C11 spellings `_Alignas`, `_Alignof`, `_Bool`, `_Static_assert` and `_Thread_local`, and `_Atomic`, `_BitInt` and `_Complex`, which Cove spells `atomic`, `bitint` and `complex` (below); `__int128` (7.10); Cove's keywords (below)."
    - Line 19: `atomic` for `_Atomic`. Lines 35-36: "`bitint(N)` and `unsigned bitint(N)` (7.10);" and "`float complex`, `double complex` and `long double complex`;". Line 57: "an `atomic int` member".
    - Table: after the `_Bool` row (line 69) add `| `_Atomic`, `_Complex`, `_BitInt` | `atomic`, `complex`, `bitint` (below) |`; line 74 ends "a `complex` floating type".
    - Line 104, New keywords: "… `int128_t` and `uint128_t` (7.10), and `atomic`, `complex` and `bitint` (below) are keywords."
    - Replace line 112 by: "**C's lowercase spellings.** `atomic`, `complex` and `bitint` are C's `_Atomic`, `_Complex` and `_BitInt`, with C's meanings: `atomic int *p` is a pointer to an atomic `int` and `atomic(int *) p` an atomic pointer, `double complex` a complex type, and `bitint(24)` and `unsigned bitint(24)` bit-precise types, whose width is a decimal literal. An operator on an `atomic` object is sequentially consistent, as in C; another memory order is a call of the `_explicit` functions of `stdatomic.h`. Diagnostics, hover and mangled names spell the types as Cove does, `atomic int *`, `int *atomic`, `double complex`, `bitint(24)`, and the generated C as C does. `complex.h`'s macro `complex` names the same type. A C name spelled `atomic`, `complex` or `bitint` cannot be named in Cove, as for every keyword."

    Elsewhere, spell the types as Cove does: [docs/spec/7-10-128-bit-integers.md:17](docs/spec/7-10-128-bit-integers.md#L17) (every `_BitInt`, `_Complex`), [docs/spec/7-13-exact-parameters.md](docs/spec/7-13-exact-parameters.md) lines 12, 16, 20, 26, 28, [docs/spec/7-14-arrays-as-slices.md](docs/spec/7-14-arrays-as-slices.md) lines 42 and 46, [docs/spec/3-impl-blocks-and-traits.md:187](docs/spec/3-impl-blocks-and-traits.md#L187), [docs/spec/8-generics.md:90](docs/spec/8-generics.md#L90), [docs/spec/9-open-questions.md:17](docs/spec/9-open-questions.md#L17).

14. **Other documents.** As `## Documentation Impact` lists: README, from-c, the supported-C rationale, the 128-bit rationale, `docs/std/hash.md`, ARCHITECTURE.md and `.agents/ssot/`.

15. **Size.** Run the formulas of `## Verification`; both must be within the budget before going on.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/c_probe.cpp` |
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/lex/words.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `lib/std/test.cove` |
| Modify | `lib/std/libc/limits.cove` |
| Modify | `lib/std/libc/stdint.cove` |
| Modify | `docs/api/std/libc/limits.md`, `docs/api/std/libc/stdint.md` (written by `make api-docs`) |
| Modify | `tools/vscode/gen_grammar.py` |
| Modify | `editors/vscode/syntaxes/cove.tmLanguage.json` (generated) |
| Modify | `editors/vscode/completion.js` |
| Modify | `tests/errors/vector_atomic_lanes/main.cove` |
| Modify | `tests/run/file_scope_later_types/main.cove`, `tests/run/const_type_arguments/main.cove`, `tests/run/macro_calls/main.cove` |
| Modify | `tests/diagnostics/{exact_parameters,generics_bodies,unknown_reasons,builtin_impls,bit_precise_complex,unsupported_declarations,slice_conversions,incompatible_conversions,unsupported_lexical,matrix_types}/main.cove` and the `expected.txt` of each whose output changes |
| Create | `tests/diagnostics/lowercase_c_keywords/main.cove`, `expected.txt` |
| Create | `tests/run/lowercase_c_keywords/main.cove`, `parts.cove`, `expected.txt` |
| Modify | `docs/spec/7-1-supported-c.md`, `7-10-128-bit-integers.md`, `7-13-exact-parameters.md`, `7-14-arrays-as-slices.md`, `7-17-matrix-types.md`, `3-impl-blocks-and-traits.md`, `8-generics.md`, `9-open-questions.md` (all under `docs/spec/`) |
| Modify | `docs/rationale/supported-c.md`, `docs/rationale/128-bit-integers.md`, `docs/rationale/matrix-types.md` |
| Modify | `docs/from-c.md`, `docs/std/hash.md`, `README.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/supported-c.md`, `.agents/ssot/bit-precise-and-complex-types.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

1. **Old spellings are lexer errors** (unit: `tests/diagnostics/unsupported_lexical`). With the three lines of step 11 at lines 25-27, `expected.txt` gains, after the `__typeof__` line:
    ```text
    main.cove:25:1: error: '_Atomic' is C's spelling, which Cove does not take: write 'atomic' (spec 7.1)
    main.cove:26:8: error: '_Complex' is C's spelling, which Cove does not take: write 'complex' (spec 7.1)
    main.cove:27:10: error: '_BitInt' is C's spelling, which Cove does not take: write 'bitint' (spec 7.1)
    ```
    Next to `::` none is looked up, as for every rejected word.

2. **The new spellings run** (unit: `tests/run/lowercase_c_keywords`; the strict C flags of `tests/run.sh` prove the C spellings). `parts.cove` has no `import c "complex.h"`, so a `complex` wrongly printed into its C would not compile:
    ```cove
    // The types in a module without complex.h, whose macro 'complex' would hide a wrong spelling in the generated C.

    float complex twice(float complex w) {
        return w * 2.0f;
    }

    bitint(25) widen(bitint(24) b) {
        return (bitint(25))b + 1;
    }
    ```
    `main.cove`:
    ```cove
    // Cove's lowercase spellings of three C keywords (spec 7.1): 'atomic' as a qualifier and as 'atomic(T)', 'float
    // complex' and 'double complex' beside complex.h's macro, and 'bitint(N)' signed and unsigned.
    import c "complex.h";
    import std::io;
    import parts;

    atomic int counter;
    atomic(int *) slot;
    atomic int *watched = &counter;

    int main(void) {
        counter += 2;
        counter++;
        *watched += 1;
        int plain = 5;
        slot = &plain;
        io::printf("%d %d\n", counter, *slot);

        double complex z = 3.0 + 4.0 * I;
        float complex w = 1.0f + 2.0f * I;
        io::printf("%g %g %g\n", cabs(z), crealf(w * 2.0f), cimagf(parts::twice(w)));

        bitint(24) big = 8388607;
        unsigned bitint(4) nibble = 15;
        nibble = nibble + 1uwb;
        io::printf("%ld %u %ld\n", (long)big, (unsigned)nibble, (long)parts::widen(big));

        return 0;
    }
    ```
    `expected.txt`:
    ```text
    4 5
    5 2 4
    8388607 0 8388608
    ```

3. **Messages spell the types as Cove does** (unit: `tests/diagnostics/lowercase_c_keywords`). `main.cove`:
    ```cove
    // Cove's lowercase spellings of three C keywords (spec 7.1): messages and instance names spell the types as Cove
    // does, and complex.h's macro 'complex' names the keyword's type.
    import c "complex.h";

    struct Box<T> {
        T value;
    }

    void show(void) {
        atomic int *pointee = nullptr;
        atomic(int *) shared = nullptr;
        int *atomic also_shared = nullptr;
        const atomic int fixed = 1;
        double complex z = 1.0 + 2.0 * I;
        long double complex v = 1.0;
        bitint(24) b = 1;
        unsigned bitint(7) u = 1;
        Box<bitint(24)> box;
        pointee.x;
        shared.x;
        also_shared.x;
        fixed.x;
        z.x;
        v.x;
        b.x;
        u.x;
        box.x;
    }
    ```
    `expected.txt` (each column is that of the `x`):
    ```text
    main.cove:19:13: error: '.x' needs a struct or union, but the operand has type 'atomic int *' (spec 4.1)
    main.cove:20:12: error: '.x' needs a struct or union, but the operand has type 'int *atomic' (spec 4.1)
    main.cove:21:17: error: '.x' needs a struct or union, but the operand has type 'int *atomic' (spec 4.1)
    main.cove:22:11: error: '.x' needs a struct or union, but the operand has type 'const atomic int' (spec 4.1)
    main.cove:23:7: error: '.x' needs a struct or union, but the operand has type 'double complex' (spec 4.1)
    main.cove:24:7: error: '.x' needs a struct or union, but the operand has type 'long double complex' (spec 4.1)
    main.cove:25:7: error: '.x' needs a struct or union, but the operand has type 'bitint(24)' (spec 4.1)
    main.cove:26:7: error: '.x' needs a struct or union, but the operand has type 'unsigned bitint(7)' (spec 4.1)
    main.cove:27:9: error: 'struct Box<bitint(24)>' has no member named 'x'
    ```

4. **The renamed messages** (unit, through the existing tests of step 10):

    | Source | Message |
    |---|---|
    | `complex int z;` | `a complex integer type is GCC's, not Cove's: use 'double complex', or a struct of two integers (spec 7.1)` |
    | `bitint(n) bad;` | `the width of 'bitint' must be a decimal literal, as in 'bitint(24)' (spec 7.1)` |
    | `bitint(1) one;` | `a signed 'bitint' needs at least 2 bits (spec 7.1)` |
    | `impl bitint(8) { … }` | `impl blocks attach to structs, to unqualified built-in arithmetic types such as 'int' but 'bitint' and 'complex' ones, …` |
    | `Slice<atomic int> t = plain;` | note: `… to which qualifiers such as 'const' may be added, but not 'atomic' (spec 7.14)` |
    | `(0x10000000000000000wb).x` | warning reason: `Cove does not evaluate '0x10000000000000000wb', a bitint literal beyond 64 bits` |
    | `static atomic Mat4 SHARED;` | `a matrix cannot be 'atomic': …` (matrix branch) |

5. **A keyword is no name** (manual, one `cove emit`): `int atomic = 1;` in a body is `expected a name, found atomic`, as for `int trait = 1;` today.

6. **Hover** (manual in VS Code, or `cove check --index` on a file holding the words): the `worddoc` lines for `atomic`, `bitint` and `complex` carry step 5's texts; `_Atomic` gets none, like `_Bool`. Hover over a variable `double complex z` shows `double complex`.

7. **Mangled names do not change** (unit: existing run tests with generic copies of complex and bit-precise types keep compiling and printing as before): `Box<bitint(24)>` is `…__bitint24`, `Box<double complex>` `…__double_complex`.

---

## Verification

Build and test under the user's standing rules: `make test` only through the memory guard, one heavy job at a time.

- `make` builds `build/debug_checked/cove`; `make lint` passes; `make PROFILE=release` builds.
- `make PROFILE=release api-docs` leaves `tools/docs/gen_api.py --check` clean.
- `python3 tools/vscode/gen_grammar.py src/lex/lexer.cpp | cmp - editors/vscode/syntaxes/cove.tmLanguage.json` prints nothing.
- The new and changed tests pass as `tests/run.sh` runs them: cases 1-3 and the renamed tests of step 10; then the full guarded `make test`.
- Grep invariants (the new tests' comments say "three C keywords" so that they hold):
    - `grep -rn "_Atomic\|_Complex\|_BitInt" --include=*.cove lib tests docs bench` prints only `tests/diagnostics/unsupported_lexical/main.cove` lines 25-27.
    - `grep -rn '"_Atomic"\|"_Complex"\|"_BitInt"' src` prints only the three `UNSUPPORTED_WORDS` entries.
    - `grep -rln "_Atomic\|_Complex\|_BitInt" docs --include=*.md | grep -v '^docs/api/'` prints only `docs/spec/7-1-supported-c.md`, `docs/from-c.md`, `docs/rationale/supported-c.md` and `docs/rationale/128-bit-integers.md`, each naming C's spelling on purpose.
- Size, against the commit the branch starts from (`<start>`): `git diff <start> -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` is at most 85, and `git diff <start> -- src | grep '^+' | grep -vc '^+++'` at most 110. With the new test files staged (`git add -N tests`), `git diff <start> -- tests | grep '^+' | grep -vc '^+++'` is at most 240.

---

## Documentation Impact

- **Spec:** step 13 and step 12's 7.17.
- **README.md:90**, the Supported C bullet, ends: "…, so every construct a file holds is one Cove's checks read, and C's `_Atomic`, `_Complex` and `_BitInt(N)` are spelled `atomic`, `complex` and `bitint(N)` ([why](docs/rationale/supported-c.md))."
- **docs/from-c.md:** the identifier row (line 137) adds `atomic`, `complex` and `bitint` to the names to rename. After the `_Bool` row (line 150) add: `| `_Atomic int`, `double _Complex`, `_BitInt(24)` | `atomic int`, `double complex`, `bitint(24)`; C headers keep C's spelling | [spec 7.1](spec/7-1-supported-c.md) |`.
- **docs/rationale/supported-c.md**, the feature's rationale page:
    - The `cove` example gains, after `bool ready = true;`, `atomic long hits;`, `double complex unit = 1.0;` and `bitint(24) sample = 0;`, and its first comment line names them: "`bool` for `_Bool`, `atomic`, `complex` and `bitint` for `_Atomic`, `_Complex` and `_BitInt`, …". The generated C gains `_Atomic long supported__hits;`, `double _Complex supported__unit = 1.0;` and `_BitInt(24) supported__sample = 0;` after `bool supported__ready = true;`. The block is a whole file that `make test` compiles.
    - **Why**, a bullet: "C23 spelled `bool`, `alignas`, `static_assert` and `thread_local` in lowercase but kept `_Atomic`, `_Complex` and `_BitInt`, reserved names that break no C program's identifiers. Cove has no such programs, so it takes the plain words for all of them, one spelling per type in code, messages and hover."
    - **Cost**, a sentence: "Porting renames three more words, which the error names; a C name spelled `atomic`, `complex` or `bitint` cannot be named in Cove, and `complex.h`'s macro `complex` means the same type."
    - **Not chosen**, three bullets: both spellings (two ways to write each type, and messages that would follow only one); a warning for the old spelling (the error names the fix, as for `_Bool`, and no file keeps two styles); an ordering qualifier such as `weak_atomic` (an operator keeps C's sequentially consistent order; explicit orders belong to std's planned atomics over `stdatomic.h`).
- **docs/rationale/128-bit-integers.md:** line 26 spells `bitint(N)`, `bitint(8)`, `bitint(64)`, `bitint(24) a` and `Box<bitint(24)>`; line 33 reads "`unsigned bitint(128)`: gcc 13 has no `_BitInt`."
- **docs/std/hash.md:115:** `bitint(N)`.
- **docs/tour.md, docs/conventions.md:** no change; neither covers these types or C's spellings.
- **ARCHITECTURE.md:** item 2 (Parser): "`atomic(` takes a type" for "`_Atomic(` takes a type", "the operand of `typeof`, `alignas` and `bitint`", and after the clause on `report_unsupported_tokens` add "`atomic`, `bitint` and `complex` are keywords in place of C's `_Atomic`, `_BitInt` and `_Complex`, which are rejected words". Item 5, after the sentence on `builtin_spelling` and 128-bit types: "`builtin_spelling` and `qualifiers_text` take a `Spelling`: `Spelling::C` in the C printer, `spelled` and the enum probe, which write `_Atomic`, `_Complex` and `_BitInt(N)`, and `Spelling::Cove` in `describe_type` and `mangled_type`, which write `atomic`, `complex` and `bitint(N)` (spec 7.1)."
- **.agents/ssot/supported-c.md:**
    - Decisions: "The user's decisions of 2026-12-18:" and the four decisions above, the fourth with its pointer to ROADMAP's `std::thread`.
    - Plan choices, "(`plans/implemented/lowercase-c-keywords.md`, 2026-12-18)": the old spellings are entries of `UNSUPPORTED_WORDS` with their own message, "is C's spelling", since `_Complex` and `_BitInt` are not C11's; `builtin_spelling` and `qualifiers_text` take a `Spelling`, Cove's for messages, hover and mangled names, C's for the generated C; both C forms of `atomic` stay; a module, function or variable cannot be named `atomic`, so std's atomics need another name, such as `Atomic<T>`.
    - Known gaps: "A C header's name spelled `atomic`, `complex` or `bitint`, like one spelled as any Cove keyword, cannot be named in Cove: a use is a parse error such as `expected a name, found atomic`. No system header declares one; `complex.h`'s `complex` is a macro for the same type (stopping rule: rare)."
- **.agents/ssot/bit-precise-and-complex-types.md:** line 3 reads "`bitint(N)` keeps its width; …"; a line under Decisions: "Spelled `bitint(N)` and `complex` in Cove since 2026-12-18 (supported-c.md)." The dated text below stays as written.
- **.agents/ssot/README.md:** line 13 appends "; `atomic`, `complex`, `bitint` for C's `_Atomic`, `_Complex`, `_BitInt`"; line 92 reads "`bitint(N)` keeps its width; …".

---

## Potential Challenges

- **Column shifts in expected outputs.** A shorter spelling moves every later column on its source line; read each regenerated line against step 10's rule rather than accepting the new file whole.
- **`bits.h` and other C headers.** They keep C's spelling; renaming one would break the C side of a test.
- **The matrix branch's `float` hover text** differs from main's; rename `float _Complex` in whichever text the branch has.
- **`clang-format` reflowing `KEYWORDS`.** The table is column-aligned by its longest word, which does not change, so it stays one row per six words.

---

## Critical Files

- [src/lex/lexer.cpp](src/lex/lexer.cpp): `KEYWORDS`, `UNSUPPORTED_MESSAGES`, `UNSUPPORTED_WORDS`, `unsupported_word_error`, `report_unsupported_tokens`, the precedent for the rejection.
- [src/sema/types.cpp](src/sema/types.cpp): `describe_type` and `spelled`, the vector precedent for Cove's and C's spellings; `mangled_type`.
- [src/parse/ast.cpp](src/parse/ast.cpp): `builtin_spelling`, `qualifiers_text`.
- [src/lex/words.h](src/lex/words.h): `WORDS`, `names_exactly`, `well_formed`.
- [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp): `parse_decl_specifiers`, `parse_bitint_width`, `parse_atomic_specifier`.
- [tests/diagnostics/unsupported_lexical/](tests/diagnostics/unsupported_lexical/): the precedent test for rejected words.
- [docs/spec/7-1-supported-c.md](docs/spec/7-1-supported-c.md) and [docs/spec/7-10-128-bit-integers.md](docs/spec/7-10-128-bit-integers.md).
- [tests/CLAUDE.md](tests/CLAUDE.md): what each kind of test requires.

---

## Non-Goals

- **Memory orders.** No `weak_atomic` or other ordering qualifier (user decision 4); explicit orders are std's planned atomics.
- **C headers.** libclang reads them as C; their `_Atomic`, `_Complex` and `_BitInt` are unchanged, and so is the generated C.
- **Naming C names that are keywords.** A C header's `atomic`, `complex` or `bitint` stays unreachable from Cove, as for every keyword (known gap above).
- **Hover entries for the old words.** `_Atomic`, `_Complex` and `_BitInt` get no `WORDS` entry, as `_Bool` has none: they are errors.
- **Rewriting dated decision records.** `.agents/ssot/` entries and `research/` reports keep the spelling they were written with.

---

## Addendum: Size estimate

Code lines, a changed line counted as added:

| File | Code | Comments | What |
|---|---|---|---|
| `src/parse/ast.h` | 3 | 4 | `Spelling`, two declarations and their doc comments |
| `src/parse/ast.cpp` | 8 | 0 | two signatures, five cases, the atomic line |
| `src/sema/types.cpp` | 12 | 1 | `builtin_text`, `describe_type` (6), `spelled` (3), `mangled_type` (1); 4 lines deleted |
| `src/backend/c_printer.cpp`, `c_probe.cpp` | 7 | 0 | one argument each |
| `src/lex/lexer.cpp` | 5 | 2 | `KEYWORDS`, two messages, three table entries |
| `src/lex/words.h` | 22 | 0 | three rewritten entries, `double` and `float` |
| `src/parse/parse_decl.cpp`, `parser.cpp` | 14 | 3 | keyword strings and messages |
| `src/sema/check_type.cpp`, `collect_impls.cpp`, `check_expr.cpp` | 7 | 5 | messages, the matrix one included |
| **Total** | **78** | **15** | **93 in all** |

The limits, 85 and 110, sit just above the estimate.[^budget]

---

## Notes

[^c-message]: Message 0 says "C11's spelling", true of `_Bool` and `_Atomic` but not of `_Complex` (C99) or `_BitInt` (C23), and C23 still spells all three so. One new message, "C's spelling", serves the three with no per-word wording; changing message 0 itself would rewrite `_Bool`'s message and its expected line for no gain.

[^one-spelling]: `cove_types.h` declares `typedef __int128 int128_t;`, so C reads `int128_t` and one spelling serves both. A `#define atomic _Atomic` or `#define bitint _BitInt` in the prelude would do the same for the new words, but the prelude comes before every `import c` header, and a header may use the word as a name: glib's `g_atomic_*` declarations name a parameter `atomic`, which such a macro would turn into `_Atomic`. `complex.h` makes the same choice for `complex` only because C reserves that name to it.

[^spelling-argument]: Without a default, a new caller cannot print one language's spelling into the other by forgetting the argument; a default of C would let a new message say `_Atomic` silently. Two functions per helper (`builtin_spelling` and `cove_builtin_spelling`) would duplicate the 23-case switch for five differing cases. Rewriting the text after the fact, as `mangled_type` did for `_Complex`, is the special case this design removes.

[^complex-probe]: Checked on 2026-12-18 with the main tree's `build/release/cove`: a module importing `complex.h` and writing `double complex z = 3.0 + 4.0 * I;` gets `expected ';' after declaration, found 'z'`, since `complex` is a macro name that the parser reads as a declarator's name. The same program with `double _Complex` ran and printed `cabs(z)` as 5. Spec 2.4's rule that a local, parameter, label or field may not be spelled like a macro concerns declared names; a keyword declares nothing, and `written_names` (`src/sema/resolve.cpp:718`, `:851`, `:1414`) records only names resolution binds, so no macro guard is written for it.

[^c-names]: `grep -rlwE bitint /usr/include` finds nothing; `#define complex` appears only in `complex.h` (glibc's and newlib's). Other hits for `atomic` are comments and parameter names. The existing behaviour for keywords: `int trait = 1;` in a body is `expected a name, found trait` (checked with `build/release/cove`).

[^stack]: The matrix branch edits `check_type.cpp`, `words.h`'s `float` entry, `builtin_impls`' expected output and several docs this plan also edits. Starting from its tree means one renaming pass over both features' text instead of a second plan or a merge conflict on each of those lines. The user's `merge.sh` merges a stack branch by branch once every branch passes.

[^budget]: The `words.h` texts are string literals, so they count as code; they are a third of the estimate. Everything else is a one-token change at an existing line, apart from `Spelling` itself and the four deleted lines of `mangled_type`. Tests: about 50 lines for the run test, 40 for the new diagnostics test, 6 for `unsupported_lexical`, about 35 renamed `.cove` lines and about 60 changed expected lines, matrix ones included, about 190 in all.

---

## Implementation Notes

- **Start point.** The branch starts from e3af01fd, this run's phase-1 tip on main e71ff3fa, which already holds `feature/matrix-types`, so step 0's stacking was not needed.
- **Callers the plan did not list.** Since the plan was written, the matrix and AVX branches added three callers of `builtin_spelling` that write C: the vector lane type of the C printer (`c_printer.cpp`), `matrix_spelling` and the prelude's matrix structs in `c_prelude` (`types.cpp`). All three pass `Spelling::C`; their element types are never complex or bit-precise, so no output changes.
- **`describe_type` computes its qualifiers once.** The plan called for `Spelling::Cove` at each of its `qualifiers_text` calls; matrix types added a seventh, and the longer calls would have wrapped two lines and passed the 85-line budget by two. One `quals` at the top, which the pointer case already had, serves every case, so the function is shorter and the budget holds: 85 code lines and 105 in all.
- **Old spellings the plan did not list.** `tests/diagnostics/type_parameter_defaults_lowering/main.cove` (`struct Bits<T, U = bitint(8)>`, from the type-parameter-defaults merge) and `docs/spec/2-modules.md` (`atomic` among the places a later type may stand) are renamed too. `integer_literal_type`'s doc comment in `check_expr.cpp` names a `bitint` literal, so that the plan's grep for `_BitInt literal` holds.
- **ARCHITECTURE.md, item 2.** The sentence on the new keywords is a parenthesis after "a word of `UNSUPPORTED_WORDS` not next to `::`", the clause that names the rejected words, rather than a clause of its own.
- **Expected behaviour 5.** `int atomic = 1;` is `expected a name, found =`, not `expected a name, found atomic`: `atomic` after `int` is read as the qualifier, as `const` is in `int const = 1;`, which gets the same error. A C name's use, `int x = atomic;`, is `expected an expression, found 'atomic'`, which the ssot gap line quotes instead; `int bitint = 1;` is `expected '(' after bitint` and `int complex = 1;` the complex-integer error. Each is a parse error, as for every keyword.
- **User answer, 2026-12-19, on `feature/cove-fmt`.** That branch's formatter lists `_Atomic` and `_BitInt` among its words written with no space before `(` (`src/format/format.cpp:40`). This chain merges first, and cove fmt's branch switches its list to `atomic` and `bitint` when it is rebased onto `main`.
