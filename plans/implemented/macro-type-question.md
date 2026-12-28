# A Macro's Type Does Not Depend on the Header's Other Macros — Implementation Plan

## Overview

A C header with `#define FIRST counts[0]` and `#define TABLE counts`, where `counts` is an exported Cove array, makes Cove report `'TABLE' is a type, not a value`. The program is correct C. It is the known gap `gap:macro-type-of-a-name-another-macro-indexes`.

Cove asks libclang about all object-like macros of a C file in one parse. After the headers it writes a few declarations per macro, called probes here, and reads which of them C accepts. One of them, `typedef FIRST __cove_type_FIRST;`, asks whether the macro names a type. C reads `typedef counts[0] …` as the declaration of a typedef named `counts`. Every later probe then finds a type of that name.

This plan writes that probe as a struct member, which cannot declare a name outside its struct. It also closes the two other ways found in which one probe changes the answer of another. The change is in [c_macros.cpp:98](../src/sema/c_macros.cpp#L98) (`probe_text`), [c_macros.cpp:455](../src/sema/c_macros.cpp#L455) (`read_probes`) and [c_declarations.cpp:651](../src/sema/c_declarations.cpp#L651) (`tag_of`). Line numbers are those of commit 95452000c.

**Size budget (hard): `src/` grows by at most 35 lines net,** comments and blank lines included. A working prototype grows it by 28, before its comments are complete. If the change does not fit, stop and report.

---

## Architecture Decisions

### Ask for the type with a struct member

For each object-like macro `M`, the typedef probe becomes:

```c
struct __cove_type_M { M *type; };
```

`M` names a type when the struct's last member is called `type` and is valid. The type is what the member points to.

- **Nothing leaks.** Between the braces C can only declare members, so whatever text `M` has, no typedef, variable or function appears at file scope.
- **Every type fits.** C allows a pointer to any type, so `void`, a function type, an incomplete struct and an array typedef need no case of their own.
- **Tags stay where they are.** A struct or enum that `M` itself defines is still declared at file scope, since C gives a struct no scope for tags. `struct own` in one macro and in another remain one type.

Not chosen: `typeof`, a function parameter, and a second parse.[^other-forms]

The precedent is `probe_text` itself and the marker structs of the argument questions (`marker_structs`, [c_questions.cpp:84](../src/sema/c_questions.cpp#L84)). Both put C after the module's C file and read what libclang made of it. The new probe belongs in the same place and replaces the old one.

| `M` expands to | Today | After |
|---|---|---|
| `num`, `struct s`, `unsigned long`, `const char *`, `void`, `typeof(x)`, `_Atomic int`, `_BitInt(17)`, `__builtin_va_list` | that type | same |
| a typedef of an array or of a function | that type | same |
| `int __attribute__((aligned(16)))`, a vector attribute | that type | same |
| `[[deprecated]] int`, `_Alignas(16) int`, `static int`, `extern int`, `_Thread_local int` | `int` | same |
| `int[4]` | `int[4]` | same |
| `int (*)(void)` | no type[^function-pointer] | same |
| `const`, `static`, `*`, `1`, nothing | no type | same |
| `__extension__ long long` | no type | `long long` |
| `struct own { int q; }` | a struct without a name or readable members | `struct own` |
| `counts`, `on_a`, after a macro that starts with the name | a type | no type |
| `constexpr int` | `const int` | `int` (see _Accept one loss_) |

### Ask for the type before the value

The struct probe goes before the two value probes of the same macro. Today `(struct own { int q; })` in the value probe defines `struct own` first. The type probe then defines it a second time, clang rejects that, and the macro's type is a broken struct: `OWN o; o.q` is the false error `'struct <anonymous>' has no member named 'q'`. With the type first, the macro has `struct own`.

### Probe no macro that has a `;` outside braces

`MacroShape` gets a field `split`: a `;` stands in the replacement list outside every `{ }`. Such text is neither an expression nor a type, so it gets no type probe and no value probe.

Without this rule the value probe leaks. In `static __auto_type … = (int before; int totals);` clang gives up at the `;` and reads `int totals` as a new declaration. A later `#define TOTALS totals` then has type `int`, although `totals` is an exported Cove array.

`split` is a field of its own and not part of `balanced`. A macro with several definitions is also expanded once so that libclang tells which definition is in effect. That must keep working for a split macro:

| Macro with several definitions | Expanded by |
|---|---|
| object-like, balanced, not split | its value probe, as today |
| object-like, balanced, split | a function after the batch: `void __cove_call_STEP(void) { STEP; }` |
| function-like, balanced, split or not | such a function, as today: `void __cove_call_F(void) { F(,); }` |

### Ask for the type only where the text can start one

`MacroShape` gets a second field, `worded`: the first token of the replacement list that is no comment is a word or `[`. In C every type starts with a word or with an attribute, `[[`. A macro such as `3`, `(-1)` or `"text"` therefore needs no type probe, and still gets its value probes.

This rule is there for speed only. A rejected struct member costs clang more error messages than a rejected typedef. Without the rule, reading simdutf's headers took about 6 % more processor time than today; with it, about 2 %.

| Replacement list | `worded` |
|---|---|
| `number`, `/* a comment */ number`, `[[maybe_unused]] int`, `counts` | yes |
| `3`, `"text"`, `(x)`, `-1`, `*`, nothing | no |

### Name a macro's unnamed struct by its probe

Cove identifies a C tag by libclang's USR, a text that names a declaration. The typedef probe gave an unnamed struct a stable one, `c:@SA@__cove_type_ANON`. Inside the new probe the USR holds the struct's offset in Cove's in-memory C file, `c:@S@__cove_type_ANON@S@cove-c-headers.c@168`. That offset differs between modules.

`tag_of` therefore takes the USR of the outermost declaration that holds the tag, which is the probe struct `__cove_type_ANON`. It does so only for a tag without a name in the in-memory file of a context's parse. The digest of the members and the place in the macro's text, both already part of the key, tell nested tags apart. This also gives a nested unnamed struct a stable identity, which it lacks today.

The check `!spelling.starts_with(TYPE_PROBE_PREFIX)` in `tag_of` goes away: no typedef names such a struct any more.

### Accept one loss: `constexpr` in a macro's type

clang drops the `const` that `constexpr` implies when the word stands before a struct member. With `#define FIXED constexpr int` and `FIXED limit = 3;`, Cove no longer reports `int *p = &limit;` itself; the C compiler warns about it. An assignment to `limit` is still an error of the C compiler. It becomes a known gap with a case.[^constexpr]

### The header cache needs no change

The names of cached files hold `reader_identity()` ([c_cache.cpp:1070](../src/sema/c_cache.cpp#L1070)), which is taken from the build ID of the running `cove`. A rebuilt compiler therefore never reads an older one's entries. The file format stays as it is.

### `#define LOG log` stays a gap

`gap:macro-that-names-an-export-of-a-builtin-name` has another cause. clang declares its built-in `log` when any probe or question looks the name up, so no form of the type question matters. The new probe does not change that case.[^log]

---

## Internal Structure

`probe_text`, per macro (the rest of the loop is unchanged):

```cpp
bool probed = !shape.function_like && shape.balanced && !shape.split;
append("#ifdef " + macro.name + "\n");

if (probed) {
    if (shape.worded) {
        append("struct " + std::string(TYPE_PROBE_PREFIX) + macro.name + " { " + macro.name + " *type; };\n");
    }

    if (macro.several) {
        probe.expansions.emplace(next_line(), macro.name);  // the value probe's line, so after the struct
    }
    // the value probe and the address probe, as today; no typedef
}
…
if (macro.several && shape.balanced && !probed) {
    calls.push_back(&macro);
}
```

`macro_shape`, in the loop over the replacement list, as a branch before the one for closing brackets:

```cpp
} else if (text[i] == ";") {
    shape.split = shape.split || open.find('{') == std::string::npos;
}
```

and before that loop:

```cpp
size_t first = close + 1;

while (first < text.size() && kinds[first] == CXToken_Comment) {
    first++;
}

shape.worded = first < text.size() && (identifier(first) || text[first] == "[");
```

`read_probes`, in place of the `CXCursor_TypedefDecl` branch:

```cpp
} else if (name.starts_with(TYPE_PROBE_PREFIX)) {
    std::vector<CXCursor> members = of_kind(children_of(probe), CXCursor_FieldDecl);

    if (!members.empty() && take(clang_getCursorSpelling(members.back())) == "type" &&
        clang_isInvalidDeclaration(members.back()) == 0) {
        MacroProbes &found = out.probes[name.substr(TYPE_PROBE_PREFIX.size())];
        found.type_name = convert(clang_getPointeeType(clang_getCursorType(members.back())));
        found.references = references_of(members.back());
    }
}
```

Test the last member, not that there is only one: `#define TWO int a,` in `TWO b = 1;` is `int` today and stays so.

`tag_of`, where the tag has no name:

```cpp
CXCursor holder = declaration;  // of a macro's type, its probe, as the tag's own USR has its offset in the C file

while (_record != nullptr && place_of(shown).file == _path &&
       clang_getCursorKind(clang_getCursorSemanticParent(holder)) != CXCursor_TranslationUnit) {
    holder = clang_getCursorSemanticParent(holder);
}

met.usr = take(clang_getCursorUSR(holder)) + " " + members_digest(shown);
```

Two traps: compare the file by name as shown, because `_own_file` belongs to the first parse and not to the probe parse. And use `clang_getCursorSemanticParent`: `clang_getCursorLexicalParent` is not among the libclang functions Cove loads, so it does not link.

---

## Ordered Implementation Steps

Before each build, check that `free -m` shows more than 6 GB available. For `make test`, run `export PKG_CONFIG_PATH=/home/jika/cpp/covelang/build/simdutf/lib/pkgconfig` and pass `DOCS_VENV=/home/jika/cpp/covelang/build/docs-venv` on the command line. Commits carry no AI co-author line.

1. **Write the failing test** `tests/run/macro_neighbours/` with `names.h`, `main.cove` and `expected.txt`, from _Expected Behaviour_. Build with `make PROFILE=release` and run `make test ONLY='run/macro_neighbours'`. It must fail with errors at `EVENT`, `LIMIT`, `TOTALS` (its `[0]`), `WIDE` and `OWN_REF`.
2. **Write the test that passes today and must keep passing,** `tests/run/macro_split_definitions/`, from _Expected Behaviour_. Check that it passes on the unchanged compiler.
3. **[c_reader.h:81](../src/sema/c_reader.h#L81):** add `bool split = false;` to `MacroShape` after `balanced`, with the comment `// a ';' stands outside each '{ }' of it, so it is no expression and no type`, and `bool worded = false;` with `// it starts with a word or '[[', as every type does`. Correct the comments of `TYPE_PROBE_PREFIX` (line 72: the probe struct) and of `visit_probe` (line 340).
4. **[c_macros.cpp:227](../src/sema/c_macros.cpp#L227), `macro_shape`:** set `split` and `worded` as shown.
5. **[c_macros.cpp:98](../src/sema/c_macros.cpp#L98), `probe_text`:** write the probes as shown. In the loop over `calls`, write `(` and the commas and `)` only for a function-like macro. Rewrite the function's doc comment to say what is written now, the order, and why.
6. **[c_macros.cpp:260](../src/sema/c_macros.cpp#L260), `visit_probe`:** a type probe is a `CXCursor_StructDecl` with `TYPE_PROBE_PREFIX`, or a `CXCursor_TypedefDecl` with `CLANG_TYPE_PROBE_PREFIX`.
7. **[c_macros.cpp:488](../src/sema/c_macros.cpp#L488), `read_probes`:** read the member as shown. Check: `grep -n '"typedef " + macro' src/sema/c_macros.cpp` finds nothing.
8. **[c_declarations.cpp:683](../src/sema/c_declarations.cpp#L683), `tag_of`:** remove the `TYPE_PROBE_PREFIX` condition and take the USR as shown.
9. **Build and run** `make test ONLY='run/macro_neighbours run/macro_split_definitions'`. Both pass.
10. **Gaps.** In `tests/gaps/macro-calls.txt` and `.agents/ssot/macro-calls.md`:
    - remove the case and the entry `macro-type-of-a-name-another-macro-indexes`;
    - add the cases and entries `constexpr-in-a-macro-type` and `macro-that-splits-by-another-macro`, from _Expected Behaviour_. Write the cases' output with `python3 tests/gaps.py build/release/cove tests/gaps/macro-calls.txt --write`, and read it;
    - leave `macro-that-names-an-export-of-a-builtin-name` as it is.
11. **Notes and architecture,** as _Documentation Impact_ lists.
12. **Run the targeted checks** of _Verification_, then compare `git diff --numstat 95452000c -- src` with the budget.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/run/macro_neighbours/names.h`, `main.cove`, `expected.txt` |
| Create | `tests/run/macro_split_definitions/steps.h`, `main.cove`, `expected.txt` |
| Modify | `src/sema/c_reader.h` |
| Modify | `src/sema/c_macros.cpp` |
| Modify | `src/sema/c_declarations.cpp` |
| Modify | `tests/gaps/macro-calls.txt` |
| Modify | `.agents/ssot/macro-calls.md` |
| Modify | `.agents/ssot/checked-names.md` |
| Modify | `architecture/6-c-headers.md` |

---

## Expected Behaviour

All cases are tested automatically.

### Bugs: `tests/run/macro_neighbours`

`names.h`. The macros starting with `A_` disturb the ones after them. The names matter: Cove writes the probes in the order of the macros' names.

```c
typedef int number;
typedef int row[4];
typedef int handler(int);
struct point { int x; };

#define A_FIRST counts[0]
#define A_BOTH on_a, on_b
#define A_KNOWN __builtin_constant_p(limit)
#define A_SPLIT int before; int totals
#define TABLE counts
#define EVENT on_a
#define LIMIT limit
#define TOTALS totals

#define NUMBER /* a comment */ number
#define ROW row
#define HANDLER handler
#define POINT struct point
#define LONGS unsigned long
#define TEXT const char *
#define FOUR int[4]
#define ALIGNED _Alignas(16) int
#define MARKED int __attribute__((unused))
#define OLD [[maybe_unused]] int
#define SAME typeof((short)0)
#define SHARED _Atomic int
#define WIDE __extension__ long long
#define KEPT static int
#define PAIR struct { int a; int b; }
#define KIND enum { KIND_A = 4 }
#define OWN struct own { int q; }
#define OWN_REF struct own
```

`main.cove`:

```cove
// What an object-like macro names does not depend on the header's other macros, whatever they expand to (spec 2.4).
import std::io;
import c "names.h";

[[export("counts")]] int counts[] = { 1, 2, 3 };
[[export("totals")]] int totals[] = { 7, 8 };
[[export("limit")]] int limit = 9;

[[export("on_a")]] int on_a(int n) {
    return n + 1;
}

[[export("on_b")]] int on_b(int n) {
    return n + 2;
}

int main() {
    int (*event)(int) = EVENT;
    int *limits = &LIMIT;
    io::printf("%d %d %d %d\n", TABLE[1], TOTALS[0], event(1), *limits);

    NUMBER number = 1;
    ROW row = { 1, 2 };
    HANDLER *handler = on_b;
    POINT point = { 3 };
    LONGS longs = 4;
    TEXT text = "text";
    ALIGNED aligned = 5;
    MARKED marked = 6;
    OLD old = 7;
    SAME same = 8;
    SHARED shared = 9;
    WIDE wide = 10;
    KEPT kept = 11;
    io::printf("%d %d %d %d %lu %s\n", number, row[1], handler(0), point.x, longs, text);
    io::printf("%d %d %d %d %d %lld %d %zu\n", aligned, marked, old, same, shared, wide, kept, sizeof(FOUR));

    PAIR pair = { 1, 2 };
    KIND kind = 4;
    OWN own = { 5 };
    OWN_REF *ref = &own;
    io::printf("%d %d %d\n", pair.b, (int)kind, ref->q);

    return 0;
}
```

Output, which the prototype prints:

```text
2 7 2 9
1 2 2 3 4 text
5 6 7 8 9 10 11 16
2 4 5
```

| Bug | Disturbed by | Today |
|---|---|---|
| `EVENT` | `A_BOTH` | `'EVENT' is a type, not a value` |
| `LIMIT` | `A_KNOWN` | `'LIMIT' is a type, not a value` |
| `TOTALS[0]` | `A_SPLIT`, its value probe | `'[]' takes a pointer or an array and an integer, … not 'int' and 'int'` |
| `OWN_REF *ref = &own` | the value probe of `OWN` | `cannot convert 'struct <anonymous> *' to 'struct own *'` |
| `WIDE` | nothing; the typedef form has no place for `__extension__` | `'WIDE' is not a type` |

`TABLE` after `A_FIRST` is the reported bug. Its error appears once those above are gone; the gap case that step 10 removes shows it alone.

### Works today and must keep working: `tests/run/macro_split_definitions`

```c
#define STEP run(1)
#undef STEP
#define STEP run(1); run(2)
#define TWICE(x) run(x)
#undef TWICE
#define TWICE(x) run(x); run(x)
```

An `inline void copied()` holds `STEP;` and `TWICE(3);`, `main` calls it, and `run` is a Cove function with `[[export("run")]]` that prints its argument. The program prints `1`, `2`, `3`, `3`, one a line. `cove check` prints nothing, above all no warning that Cove cannot tell which definition of `STEP` or `TWICE` is in effect. The prototype gave that warning while `split` was part of `balanced`.

### New gap cases

| Case | Header | Program | Result |
|---|---|---|---|
| `constexpr-in-a-macro-type` | `#define FIXED constexpr int` | `FIXED limit = 3; int *p = &limit;` in `main` | `cove check` prints nothing; right would be the error about the discarded `const` |
| `macro-that-splits-by-another-macro` | `#define END ;`, `#define COUNTERS int before END int totals`, `#define TOTALS totals` | an exported `int totals[]`, and `TOTALS[0]` | the false error `'[]' takes a pointer or an array …`, as today |

---

## Verification

- `make PROFILE=release`, then `make test ONLY='run/* errors/* diagnostics/* gaps/* project/test_c_* project/*cache* project/*index* project/test_vscode*'`.
- `project/test_index_caches` compares an index written with and without the cache for every header of the tests. It is the check of the tags' identity.
- **Time and memory.** Compare the compiler built from 95452000c with the new one, taking turns, each run with an empty `XDG_CACHE_HOME`, at least five runs each, by `/usr/bin/time -f '%U %M'`. Use `cove check` on a file that imports `std::text::simdutf`, and on one that imports `stdio.h`, `stdlib.h`, `math.h`, `pthread.h`, `sys/socket.h`, `netinet/in.h` and `signal.h`. The prototype took 2.56 s against 2.51 s of processor time and 178 MB against 177 MB for simdutf. For the C headers it took 0.12 s against 0.11 s, which is within the noise, and 105 MB both times. Stop and report if either grows by more than 5 %.
- `make lint` for the three changed sources.
- Size: `git diff --numstat 95452000c -- src` shows at most 35 lines more added than removed.

---

## Documentation Impact

No Cove syntax or API changes, and the spec already says that a macro has the type C gives it, so the spec, the tour and the rationale stay as they are.

- [architecture/6-c-headers.md:94](../architecture/6-c-headers.md#L94) and [:98](../architecture/6-c-headers.md#L98): the struct probe in place of the typedef, its order, that a macro with `;` outside braces gets no probe and one that starts with no word no type probe, and that a split macro with several definitions is expanded in a function (line 96).
- [architecture/6-c-headers.md:132](../architecture/6-c-headers.md#L132): the USR of an unnamed tag that a macro's probe makes is the probe's.
- `.agents/ssot/macro-calls.md`: the two gap changes of step 10, and one line under the plan choices: the type probe is a struct member, because it can declare nothing outside.
- [.agents/ssot/checked-names.md:34](../.agents/ssot/checked-names.md#L34): the form of the probe.

---

## Potential Challenges

- **Reading order.** libclang gives the `struct` probe as a `StructDecl` whose children may include a struct that the macro defines. `of_kind(…, CXCursor_FieldDecl)` leaves it out.
- **The recorded line.** `probe.expansions` must hold the line of the value probe. Call `next_line()` after the struct probe is appended, or no macro with several definitions is told.

---

## Critical Files

- [src/sema/c_macros.cpp](../src/sema/c_macros.cpp): the probes, the precedent for the new form.
- [src/sema/c_declarations.cpp:651](../src/sema/c_declarations.cpp#L651): `tag_of`, and `tag_key` below it.
- [src/sema/c_questions.cpp:84](../src/sema/c_questions.cpp#L84): `marker_structs`.
- [tests/CLAUDE.md](../tests/CLAUDE.md), Known gaps.

---

## Non-Goals

- **A `;` that comes from another macro** (`#define END ;`). The text of `COUNTERS` does not show it. Following macros through macros to find it costs more than the case is worth; it is recorded as a gap.
- **Tags and enumerators that a macro defines.** They stay at file scope, as C puts them for every use of the macro after the first. `#define COL enum { RED }` still makes `RED` known to the probes of macros that come later by name. Where the program never uses `COL`, the C compiler reports `RED`.
- **`#define LOG log`,** as decided above.
- **`int[4]` as a declaration's type.** `FOUR x;` passes `cove check` and fails in the C compiler, today and after this change.
- **A macro-defined struct as a type argument.** `List<OWN>` passes `cove check` and fails in the C compiler, today and after this change.
- **The questions about function-like calls,** `typedef <call> __cove_type__;`. Each is asked about one call in a parse of its own, so it cannot change another macro's answer.

## Implementation Notes

- **The probe's member has the probe's name,** `struct __cove_type_M { M *__cove_type_M, __cove_type_M_; };`, not `type`. A header may define a macro of any plain name: with `#define type int` the plan's probe reads `M *int;`, and no macro of the header is a type any more. A macro with the text `int *type` would also have been a type, as its own member has the name. `macro_neighbours` has `#define type int`, which failed with the plan's form.
- **The probe has a second member,** `__cove_type_M_`, without the `*` (found by the review). GNU's `mode` replaces the whole type of what it declares: in `int __attribute__((mode(DI))) *p`, clang reports an error, keeps `p` valid and gives it the type `unsigned long`. The plan's probe then has no pointee, and cove crashed on every header with such a macro. The second member has the right type, and is read only where the first is no pointer. `macro_neighbours` has `SIZED`, which failed before the fix.
- **`split` and `worded` are asked of every definition,** not of the last (found by the review): a `#pragma pop_macro` can restore an earlier one, which is known only after the parse. `ProbedMacro::split` holds when each definition is split, and `typable` when one is. `macro_split_definitions` has two such macros, `NUMBER` and `WHOLE`, which failed before the fix. A macro split in one definition only gets a value probe as before the plan; its case is `macro-split-in-one-of-its-definitions`.
- **`split` decides only about the value probes, and the parse whether a text with a `;` names a type** (found by the review). The plan's probe takes `int a; int` for the type `int`, and `split` was all that kept it out, read from the text: it missed a `;` from another macro and one in the last of several definitions, so `X v;` in a Cove struct also declared `a`, without a message. The probe's member must now start where the struct's first member does. The rule holds for every way to write the `;`. `tests/diagnostics/macro_of_several_declarations` failed before the fix. A text such as `int; long`, whose first declaration has no member, names `long`, which is what `X v;` declares in C.
- **`worded` became `typable`:** the text starts with neither a literal nor `(`. It is the same rule for speed, one line instead of seven, and never wrong for a digraph such as `<:<:`. A text with a digraph brace, `<%`, is never `split`.
- **`tests/diagnostics/macro_struct_of_two_modules`** is added. No test of the plan failed without the change to `tag_of`: two modules that import the same header after different ones then have two types for one macro's unnamed struct, a false error in `cove check`. The test failed on a build without that change.
- **`#define BITS int a : 3,`** now names a type, `int`, as `int a,` does today and after the change; the typedef form refused it. The declaration `BITS b;` is C only among a struct's members. `int *,` and `_Pragma("unroll") int` name one too, and the C compiler rejects their declarations, where Cove said before that they are no types.
- **Four more gaps** came out of the reviews and are recorded with cases in `.agents/ssot/macro-calls.md`: a `;` in one definition only, an undeclared function before C23 and a pragma in a macro's text, all older than this plan, and an unnamed member under `-fms-extensions`, which is new.
- **Real headers.** The index of 936 programs, one per system header of `/usr/include` and its `sys`, `linux`, `net*`, `arpa` and `asm` directories, and of each test program was compared before and after. One header differs, `linux/ioam6.h`, where the old form took three constants for types: the text of `IOAM6_U32_UNAVAILABLE` is `U32_MAX`, which no header the program imports defines, and that of an earlier macro `(U32_MAX >> 8)`, whose typedef declares `U32_MAX`.

---

## Notes

[^other-forms]: All were tried with libclang 20 on 60 macros.
    `typedef __typeof__(M *) name;` declares nothing either, but it only takes a type name, so `static int`, `_Alignas(16) int` and `[[deprecated]] int` would no longer be types.
    A parameter, `void f(M *type);`, gives a tag that the macro names the scope of that one function. `struct node` would then be another type in each macro, and false errors would follow.
    Keeping the typedef but writing it only for macros that a first parse found to be types would need a second parse of every header.

[^function-pointer]: `int (*)(void)` can only stand where C takes a type name, such as a cast. As the start of a declaration, `FP x;`, it is no C. Cove reports `'FP' is not a type` today, and this plan leaves it so.

[^constexpr]: `constexpr` is new in C23, so headers with such a macro are rare. Looking for the word in the macro's text would be a rule for one case, and would miss it behind another macro.

[^log]: Tried on the prototype: ignoring each value probe that refers to a function without a file changed neither the error nor anything else. Closing the gap needs a plan of its own about clang's built-in functions.
