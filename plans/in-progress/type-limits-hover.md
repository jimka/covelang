# Type Limits on Hover — Implementation Plan

## Overview

Hovering a number type shows one more line: its size and its limits on the target the project is built for. A number type is `bool`, `char`, an integer type up to 128 bits, `float`, `double` or `long double`. The line shows at every keyword of the type, at a typedef's name and in completion's details. The text that is there today stays.

- **The compiler** asks clang for the sizes and limits with the build's own flags, and writes them into `cove check --index` as `limits` lines. A new `number` line says which keyword and which typedef means which number type.
- **The extension** joins the two lines and shows the text ([editors/vscode/index.js:374](../editors/vscode/index.js#L374), [editors/vscode/completion.js:205](../editors/vscode/completion.js#L205)).

**Size budget (hard), added lines**, a changed line counting as one, by the commands in Verification:

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **130** | **190** |
| `editors/vscode/` | **30** | **50** |

If a count passes its limit, stop and report.

---

## Architecture Decisions

### What hover shows

The line stands after the declaration and any `Type:` line, before the doc comment or the keyword's text. These texts were made by a trial program that asks libclang as this plan does, on x86-64 Linux:

| Hovered | The added line |
|---|---|
| `int` | `` `int`: 4 bytes, -2,147,483,648 to 2,147,483,647 on x86_64-pc-linux-gnu `` |
| `char` | `` `char`: 1 byte, -128 to 127 on x86_64-pc-linux-gnu `` |
| either word of `unsigned long` | `` `unsigned long`: 8 bytes, 0 to 18,446,744,073,709,551,615 on x86_64-pc-linux-gnu `` |
| `double` | `` `double`: 8 bytes, largest value 1.7976931348623157e+308, smallest normal value 2.2250738585072014e-308, 15 reliable decimal digits on x86_64-pc-linux-gnu `` |
| `size_t` | the same line as `unsigned long`, below `typedef __SIZE_TYPE__ size_t;` |
| `Id`, after `typedef unsigned int Id;` | `` `unsigned int`: 4 bytes, 0 to 4,294,967,295 on x86_64-pc-linux-gnu ``, below `typedef unsigned int Id;` |

With other flags, the same request gives:

| Flags | Hovered | The added line |
|---|---|---|
| `--target=aarch64-linux-gnu` | `char` | `` `char`: 1 byte, 0 to 255 on aarch64-unknown-linux-gnu `` |
| `-funsigned-char` | `char` | `` `char`: 1 byte, 0 to 255 on x86_64-pc-linux-gnu `` |
| `-mlong-double-64` | `long double` | `` `long double`: 8 bytes, largest value 1.7976931348623157e+308, smallest normal value 2.2250738585072014e-308, 15 reliable decimal digits on x86_64-pc-linux-gnu `` |

The line always names the type it describes, so a typedef's hover also says which type the typedef is. It always names the target, as the numbers hold only there.[^target]

### The values come from one small parse with the build's flags

A new function `number_limits` in `src/sema/c_headers.cpp` parses a C text held in memory, with the flags of the C compiler's command, packages' flags included. Its precedent is `c_target` ([src/sema/c_headers.cpp:5092](../src/sema/c_headers.cpp#L5092)), which learns the target by parsing an empty text.

- **Integers:** the text declares one variable of each type. libclang gives the variable's size and whether its type is signed. The limits follow from those two, as C23 requires two's complement; `bool` holds 0 and 1.
- **Floating types:** the text turns clang's macros `__DBL_MAX__`, `__DBL_MIN__` and `__DBL_DIG__` (and those of `FLT` and `LDBL`) into a string, which libclang evaluates.

No size or limit is written in Cove's source.[^source] The parse runs only for `cove check --index` and `cove query`. It takes about 1 ms.[^cost]

### Floating limits are shown as clang writes them

They are rounded to as many digits as give the same value back when read as that type, not to a shorter "about 1.8e308". The suffixes `F` and `L` are left out. "Reliable decimal digits" is C's `DBL_DIG`: a decimal number with that many digits survives being stored and printed.

### The parser records which keywords make a type

`long unsigned int` is three tokens and one type. Only the parser knows this, in `parse_decl_specifiers` ([src/parse/parse_decl.cpp:975](../src/parse/parse_decl.cpp#L975)), which adds the keywords up in any order and with `const` or `static` between them. It now records each such keyword's token with the type it made, in `Module::type_words`. The precedent is `Module::token_marks` ([src/program.h:164](../src/program.h#L164)), which the parser fills for `cove fmt`.

| Source | Keywords recorded | Type |
|---|---|---|
| `static const unsigned long k` | `unsigned`, `long` | `unsigned long` |
| `long const unsigned int n` | `long`, `unsigned`, `int` | `unsigned long` |
| `atomic long n` | `long` | `long` |
| `float<4> v` | `float` | `float`, the type of a lane |
| `double complex z` | `double`, `complex` | `double complex`, which has no limits line |
| `sizeof(long double)` | `long`, `double` | `long double` |

### One `number` line for keywords and names

A `number` line, six fields, is `number`, a place (file, line and column), a C name or nothing, and the number type:

- For a keyword, the place is the keyword's own, and the fifth field is empty.
- For a Cove typedef, the place is its declaration's, and the fifth field is empty, since an import may give the typedef another name.
- For a typedef of a C header, or a macro that names a type, the place is its declaration's and the fifth field is its name. One macro call in a header can declare several typedefs at one place.

A `limits` line, three fields, is `limits`, the type and its text:

```text
number|source/main.cove|3|12||unsigned long
number|source/main.cove|3|21||unsigned long
number|/usr/include/clang/20.1.2/include/__stddef_size_t.h|18|23|size_t|unsigned long
limits|unsigned long|8 bytes, 0 to 18,446,744,073,709,551,615 on x86_64-pc-linux-gnu
```

If two modules read one header place as two different number types, the extension shows no line there, as it cannot tell which one is meant.

### Which types take part

| Hovered | Line | Reason |
|---|---|---|
| `bool`, `char`, `short` to `long long`, signed and unsigned, `int128_t`, `uint128_t` | yes | one rule covers them |
| `float`, `double`, `long double` | yes | |
| a typedef of one of those, qualified or `atomic` too: `size_t`, `int32_t`, `char8_t`, `wchar_t`, `time_t` | yes | the line names the type without qualifiers |
| a C macro that names such a type | yes | hover treats it as a type already |
| the keyword in `float<4>` or `float<4,4>` | yes | the keyword names the type of a lane or element |
| the keyword in `enum E : unsigned char` | yes | it is written as a type |
| a typedef of a vector or matrix, a complex type | no | not one number; `float`'s own hover has the limits |
| `bitint(N)` | no | `N` states the range, which can have millions of digits |
| an enum | no | its hover lists its values |
| a variable, parameter or field | no | its hover gives the type's name; the type's own hover has the limits |
| a type parameter, `auto`, `typeof` | no | no one number type is written there |

### The index's build decides

Each index is of one build, so the line has that build's flags, as everything else hover shows. For a project that is the build the extension answers a file from: the debug profile for a program's files, the test build for a test file. A single file or a script has no project flags, so it shows the host's limits. If the release profile adds `-funsigned-char`, hover still shows the debug build's `char`. A file of std shows the limits of the project whose index holds it.

### Completion shows the same line

Completion's details take the line from the same function as hover. A keyword's item uses the type that the keyword names alone: `long` shows `long`'s limits, while `signed` and `unsigned` show none.

---

## Public API

```cpp
// src/sema/c_headers.h
/**
 * The size and limits of each type from `bool` to `long double`, as hover shows them after the type's name: `4 bytes,
 * -2,147,483,648 to 2,147,483,647`, as clang has them with `cflags`; empty when libclang cannot parse with them.
 */
std::vector<std::pair<BuiltinKind, std::string>> number_limits(const std::vector<std::string> &cflags);

// src/sema/index.h: `cflags`, the C compiler's flags, for the `limits` lines
void write_index(Program &program, const std::vector<std::string> &cflags, std::ostream &out,
                 const std::vector<UnusedImport> *unused);

// src/program.h, in Module, after token_marks
/** The type-specifier keywords, each its index in `tokens` and the type it is part of, for cove check --index. */
std::vector<std::pair<size_t, const Type *>> type_words;
```

---

## Internal Structure

The text `number_limits` parses, with one `extern` line per kind from `BuiltinKind::Bool` to `BuiltinKind::LongDouble` in the enum's order, spelled by `builtin_spelling(kind, Spelling::C)`, then one string per floating type:

```c
typedef __int128 int128_t;
typedef unsigned __int128 uint128_t;
#define __cove_written(x) #x
#define __cove_text(x) __cove_written(x)
extern bool __cove_macro_0;
extern char __cove_macro_1;
/* … */
extern long double __cove_macro_16;
const char *const __cove_macro_FLT = ", largest value " __cove_text(__FLT_MAX__) ", smallest normal value "
    __cove_text(__FLT_MIN__) ", " __cove_text(__FLT_DIG__) " reliable decimal digits";
/* the same for DBL and LDBL */
```

`visit_probe` ([src/sema/c_headers.cpp:1031](../src/sema/c_headers.cpp#L1031)) collects these variables in order, as their names start with `PROBE_PREFIX`. The last three kinds are the floating ones, so the string of kind number `i` is variable `i + 3`.

The integer part, where `type` is the variable's canonical type and `bytes` its size:

```cpp
bool is_unsigned = is_unsigned_kind(type.kind);
int value_bits = type.kind == CXType_Bool ? 1 : static_cast<int>(bytes) * CHAR_BIT - (is_unsigned ? 0 : 1);
WideMagnitude max = ~WideMagnitude{0} >> (WIDE_BITS - value_bits);  // WIDE_BITS is 128
text += ", " + (is_unsigned ? "0" : "-" + grouped_digits(max + 1)) + " to " + grouped_digits(max);
```

`grouped_digits(WideMagnitude)` writes decimal digits with a `,` between groups of three.

In the extension, one function serves hover and completion:

```js
/** The size and limits of the number type named at `place`, by `name` where a C file declares it; '' for none. */
function limitsOf(index, place, name) {
    const key = placeKey(place);
    const type = index.numbers.get(`${key}\t${index.cdecls.has(key) ? name : ''}`);

    return limitsText(index, type);
}
```

`limitsText(index, type)` gives `` `type`: text ``, or `''` where `index.limits` has no such type.

---

## Ordered Implementation Steps

1. **`src/sema/types.h`, `src/sema/types.cpp`:** move `WideMagnitude` and its comment from [types.cpp:275](../src/sema/types.cpp#L275) to below `WideInt` in [types.h:438](../src/sema/types.h#L438). Check: `make PROFILE=release` builds.
2. **`src/program.h`:** add `Module::type_words` as above.
3. **`src/parse/parser_internal.h`, `src/parse/parser.cpp`:** give `Parser` a reference member `_type_words` beside `_marks`, set from `module.type_words` in the constructor ([parser.cpp:248](../src/parse/parser.cpp#L248)).
4. **`src/parse/parse_decl.cpp`, `parse_decl_specifiers`:** add a local `std::vector<size_t> words`. In the branch that calls `specifier_weight(advance().text)` ([line 1009](../src/parse/parse_decl.cpp#L1009)), push `_pos` before the `advance()`. After `explicit_type->builtin = *kind;`, add `{at, explicit_type}` to `_type_words` for each `at` of `words`. Leave the `bitint` branch alone. A local list is needed because `alignas(long) int x` parses one type inside another.
5. **`src/sema/c_headers.cpp`, `c_headers.h`:**
    1. Move the parse of `c_target` into a helper that takes the flags, the text and a function to call with the unit, and disposes the unit and the index. `c_target` calls it with an empty text.
    2. Move the test for unsigned kinds out of `enum_constant_value` ([line 1088](../src/sema/c_headers.cpp#L1088)) into `is_unsigned_kind(CXTypeKind)`, and call it there.
    3. Add `grouped_digits` and `number_limits`. Return an empty list when there is no unit or the number of variables is not the one expected. Leave out a type whose size is not positive, and a floating type whose string libclang does not evaluate.
6. **`src/sema/index.cpp`:**
    1. Add `number_line(place, c_name, type)`. It keeps a `number` line in `_sorted` when `type` is a `SemKind::Builtin` whose kind is from `Bool` to `LongDouble`, and does nothing otherwise. The type's text is `builtin_spelling(type->builtin, Spelling::Cove)`, which has no qualifiers.
    2. In `module()`, after `words()` ([line 245](../src/sema/index.cpp#L245)), call it for each of `_module->type_words`, with the token's place and `_program.types.builtin(type->builtin)`.
    3. In `declarations()`, where `is_typedef` is true ([line 1113](../src/sema/index.cpp#L1113)), call it with `decl.name.loc` and `decl.sem`, if `spells(decl.name)`.
    4. Give `c_target` ([line 2459](../src/sema/index.cpp#L2459)) a second parameter, `const std::string &name`, as `CName` does not hold its name: `c_target(const CName &c, const std::string &name)`. In it, call `number_line` with `name` and `c.type` when `c.kind == CKind::Typedef || c.names_type`. Every use, import and listing of a C name goes through this function. Its eleven callers have the name at hand: `name` at lines 397, 412 and 430, `listed.name` at 866, `entry.name.name` at 941, `entry.name` at 992, `head.segments.back().name` at 1558, `key` at 1866, `last.name` at 2385, `name.segments.back().name` at 2449 and `ident.name` at 2520. C names are never renamed on import, so the spelled name is the declared one. Check: `grep -c 'c_target(' src/sema/index.cpp` still gives 12.
    5. In `names_end` ([line 294](../src/sema/index.cpp#L294)), leave `number` lines out as `type` lines are: `--names` has no `limits` lines to join them with.
    6. In `write_index`, write the `limits` lines directly before the `keyword` lines, each text followed by ` on ` and `program.target_triple`.
    7. Add `number` to the list of sorted lines in the comment of `members()`, and `limits` to `write_index`'s in `index.h`.
7. **`src/main.cpp`:** pass `cmd.cflags` to `write_index` ([line 821](../src/main.cpp#L821)). Check: `grep -rn 'write_index(' src` shows one caller. On a file holding `char c;`, `build/release/cove check --index FILE | grep -P '^(number|limits)\t'` prints one `number` line and 17 `limits` lines.
8. **`editors/vscode/index.js`:**
    1. `FIELDS`: `number: 6, limits: 3`.
    2. `parseIndex`: a Map `limits`, from a type to its text, and a Map `numbers`, from `<placeKey>\t<C name>` to a type, or to null once a second line gives the same key another type. Describe both in its comment.
    3. Add `limitsText` and `limitsOf`, and export them.
    4. `hoverAt`: after the `Type:` part and before the doc comment, append `limitsOf` of the target, or, with no target, of the hovered place, as the `macroCalls` lookup there builds it. Name the line in `hover`'s comment.
9. **`editors/vscode/completion.js`, `itemsFrom`:** put `limitsOf(index, at, m.name)` before `docTextOf`'s text, and `limitsText(index, m.name)` before a word's text, each followed by a blank line where it is not empty.
10. **Tests:** as in Expected Behaviour. Add `/^number|/d; /^limits|/d` to the `sed` of `index()` in [tests/project/test_index.sh:20](../tests/project/test_index.sh#L20), and name both kinds in the comment above it.
11. **Documentation:** as in Documentation Impact.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h`, `src/sema/types.cpp` |
| Modify | `src/program.h` |
| Modify | `src/parse/parser_internal.h`, `src/parse/parser.cpp`, `src/parse/parse_decl.cpp` |
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/sema/index.h`, `src/sema/index.cpp`, `src/main.cpp` |
| Modify | `editors/vscode/index.js`, `editors/vscode/completion.js` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md`, `docs/editors/checking-and-navigation.md`, `docs/editors/imports-and-completion.md` |
| Modify | `ARCHITECTURE.md`, `.agents/ssot/editor-index.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

**The index, in `test_index.sh`.** One file without imports, so that it can be checked for another target, holds every row. The expected `number` lines are one table:

| Written | `number` lines |
|---|---|
| `static const unsigned long k = 3;` | `unsigned long` at `unsigned` and at `long`, none at `static` and `const` |
| `long const unsigned int n` as a parameter | `unsigned long` at `long`, `unsigned` and `int` |
| `(unsigned char)x`, `sizeof(long double)` | the whole type at each keyword |
| `signed s`, `unsigned u` | `int`, `unsigned int` |
| `alignas(long) int a` | `long` at `long`, `int` at `int` |
| `atomic long`, `float<4>`, `enum E : unsigned char` | `long`; `float`; `unsigned char` twice |
| `double complex z`, `unsigned bitint(24) b`, `void *p` | none |
| `typedef const unsigned int Id;`, `typedef Id Id2;` | `unsigned int` at `Id` and at `Id2`'s declaration |
| `typedef Id *IdPointer;`, `typedef float<4> V;`, a typedef of an enum | none at the name |
| a typedef inside a function | as at file scope |

**The `limits` lines, in `test_index.sh`**, compared whole for these types, with the triple taken from a pattern on the host:

| Flags | Checked |
|---|---|
| `--cflag --target=x86_64-linux-gnu` | all 17 types |
| `--cflag --target=aarch64-linux-gnu` | `char` is `0 to 255`; `long double` has 33 digits; the line names `aarch64-unknown-linux-gnu` |
| `--cflag --target=x86_64-linux-gnu --cflag -funsigned-char` | `char` is `0 to 255`, `signed char` is unchanged |
| `--cflag --target=x86_64-linux-gnu --cflag -mlong-double-64` | `long double` has 8 bytes and 15 digits |
| a project whose debug profile alone has `-funsigned-char` | `0 to 255`; with `--release`, `-128 to 127` (both with the x86-64 target) |

**Hover and completion, in `test_vscode.sh`.** One table-driven test; a cell is the type whose line shows:

| Way | keyword | Cove typedef `Id` | C typedef `size_t` | macro `u8` of a header | variable |
|---|---|---|---|---|---|
| hover at a use | whole type | its type | `unsigned long` | `unsigned char` | none |
| hover at the declaration | — | its type | — | — | none |
| hover in an import's list | — | its type, also under `Id as Key` | `unsigned long` | — | none |
| completion's details | `long`: `long`; `unsigned`: none | its type | `unsigned long` | `unsigned char` | none |

Also:

- Hover on `long` in `unsigned long` still ends with `long`'s whole text from the `worddoc` lines, after the limits line.
- A header macro that declares `typedef int a_t; typedef long b_t;` in one call gives `int` for `a_t` and `long` for `b_t`.
- An index text with two `number` lines of one key and different types gives no line.

**By hand, in VS Code:** hover each row of the first table of _What hover shows_, in a dark and a light theme.

---

## Verification

```sh
make PROFILE=release
make test ONLY='project/test_index* project/test_vscode project/test_query project/test_target* project/test_c_header* project/test_fmt'
make test ONLY='api/* prose/*'
make lint
make docs
# added lines: all, then code; the same two with `editors/vscode`
base=$(git merge-base HEAD main)
added=$(mktemp)
git diff -U0 "$base" -- src | grep '^+' | grep -v '^+++' | tee "$added" | wc -l
grep -vcE '^\+\s*($|//|/\*|\*)' "$added"
```

Before calling the branch done, run the full `make test`, and `make test-checked` once, as `CLAUDE.md` says.

---

## Documentation Impact

- **`docs/build/editor-index.md`:** a paragraph for `number` lines and one for `limits` lines, with the example above; `number` in the list of sorted kinds and `limits` before the `keyword` lines in the paragraph on the order of lines. Say that the floating values are rounded to digits that read back as the same value.
- **`docs/editors/checking-and-navigation.md`:** in the Hover row, the line for a number type; below the table, a short paragraph with the `unsigned long` and `double` texts, that they are of the build whose index answers, and what "reliable decimal digits" and "smallest normal value" mean.
- **`docs/editors/imports-and-completion.md`:** one clause in the paragraph on an item's details.
- **`ARCHITECTURE.md`:** `Module::type_words` in stage 2, `number_limits` in stage 6.
- **`.agents/ssot/editor-index.md`:** the user's decision (2026-12-25: hover shows a number type's size and limits on the build's target, from clang), a section with this plan's choices, and the gaps of Non-Goals. The line in `.agents/ssot/README.md` gets a clause.

The language does not change, so the spec, tour, rationale and README stay as they are. `src/lex/words.h` stays as it is: its texts say what C guarantees everywhere.

---

## Potential Challenges

- **`bool` in the parsed text** needs `-std=c2x`. The flags `write_index` gets have it; those `c_target` gets do not, so do not merge the two calls.
- **Tests that compare a whole index** outside `index()` may see the new lines. Filter the two kinds there rather than listing them.
- **The host's triple** differs between machines (`x86_64-pc-linux-gnu`, `x86_64-unknown-linux-gnu`). Give `--target` in a test that compares it.
- **Std cannot be read for another target** without that target's C headers, so the tests with `--target` import nothing.

---

## Critical Files

- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): its `c_target`, the precedent for the parse, and `visit_probe`.
- [src/parse/parse_decl.cpp](../src/parse/parse_decl.cpp): `parse_decl_specifiers`.
- [src/sema/index.cpp](../src/sema/index.cpp): `words`, `declarations`, the `Indexer`'s own `c_target`, which gives a C name's place, `members`, `write_index`.
- [editors/vscode/index.js](../editors/vscode/index.js): `parseIndex`, `hoverAt`, `cdocOf`, whose key by place and name `numbers` follows.
- [docs/build/editor-index.md](../docs/build/editor-index.md): how each kind of line is described.

---

## Non-Goals

- **Sizes of structs**, unions, pointers, vectors and matrices, and alignments: not asked for now.
- **Limits of `bitint(N)`, enums and complex types:** see _Which types take part_.
- **Both profiles in one hover:** hover answers from one build.
- **`cove query`:** it shows no keyword's text either.
- **Completion of a typedef that is not imported yet:** its details show no limits, since that list comes from `--names`, which has no `limits` lines. Hover shows them once the name is imported.
- **The compiler's own size table** ([src/sema/types.cpp:237](../src/sema/types.cpp#L237)): the checker keeps its 64-bit sizes, as Cove targets 64-bit platforms only.

---

## Notes

[^target]: The target could be left out where it is the host's. The reader would then have to know that no target means the host, and a screenshot or a colleague's machine would show numbers without their condition. The triple is libclang's own text, `Program::target_triple`, not a shortened one that Cove would have to derive.

[^source]: Three other sources were compared. clang's macros alone (`__LONG_MAX__`, `__SIZEOF_LONG__`) give no maximum for unsigned types and need a table of macro names per type. A question per type written in the program, through the header reader, would run once per module and be cached per module for an answer that is one per build. Cove's own table (`integer_width`) assumes 64-bit Linux sizes and does not know whether `char` is signed. The trial program was run with the host's flags, `-funsigned-char`, `-mlong-double-64`, `-m32`, and the targets AArch64 Linux, RISC-V 64 Linux, Windows x86-64 and Apple Arm. Every answer was the platform's: `long` 4 bytes on Windows and with `-m32`, `char` unsigned on the two Linux targets, `long double` with 18, 33 or 15 digits.

[^cost]: Median of 200 parses with libclang 20: 0.96 ms with this text, 0.89 ms with the empty one that `c_target` parses today. An index of one small file takes about 20 ms, and that of std's test project about 3.2 s. That index has 300,173 lines in 29.5 MB. It gains a `number` line for each of its 4,174 type keywords and for each typedef, an estimated 2 % more lines at most.

---

## Implementation Notes

- **Size**, against the branch's start point `8120cf30`, as the branch stands on others not yet on `main`: `src/` adds 128 code lines and 190 with comments and blank lines, `editors/vscode/` 27 and 43.
- **The suffixes `F` and `L`** are removed from the evaluated strings in `floating_limits`. The plan says they are left out but not how, and clang's macros have them.
- **`grouped_digits`** calls itself per group of three digits, and the number types' range is two constants, to keep the size within the budget.
- **`bool` before C23** (audit, round 1): the plan took the build's flags to have `-std=c2x`, but a user's `-std=gnu17` comes later and wins, and clang then read the probe `bool` as `int`. The probes now define `bool` as `_Bool`, which every standard has, and a type whose probe declaration clang marks invalid gets no line. `number_limits` alone reads the probes.
- **`number_line`** takes a null type and does nothing, so its callers need no check of their own.
- **A gap the plan does not name:** a type keyword in an attribute's arguments, as `long` in `[[gnu::aligned(alignof(long))]]`, has no `number` line, since Cove does not parse those arguments. Its hover shows the keyword's text as before. The gap is in `.agents/ssot/editor-index.md`.
- **Measured cost:** CPU time of `cove check --index` on a file of one line, median of 200 runs taken in turn with the start point's build: 34.3 ms before, 36.1 ms after. The index of std's test project grows from 300,208 to 304,552 lines and from 34.9 to 35.2 MB; its time did not change measurably (median of 5 runs 7.59 s before, 7.60 s after, on a busy machine).
- **Checked by hand:** no VS Code window was opened, as the extension must not be installed for the user. The hover texts were read from the packaged extension with the tests' stub of VS Code. The look in a dark and a light theme is unchecked.
- **Checks:** the targeted ones only, as the run's rules say. The full `make test` and `make test-checked` run once on the stack's tip.
