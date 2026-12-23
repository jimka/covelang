# Transparent Union Parameters — Implementation Plan

## Overview

Under `-D_GNU_SOURCE`, glibc declares `bind`, `connect`, `accept`, `accept4`, `getsockname`, `sendto` and others with parameters of GCC transparent-union types, `__SOCKADDR_ARG` and `__CONST_SOCKADDR_ARG` (`typedef union { struct sockaddr *__restrict __sockaddr__; … } __SOCKADDR_ARG __attribute__ ((__transparent_union__));`). A C compiler takes, as the argument for such a parameter, the union itself or a value of one of its members' types. Cove's type checker takes only the union, so every Cove call of those functions fails with `cannot convert 'struct sockaddr *' to '__SOCKADDR_ARG'`, and `std::net` does not build under the flag ([.agents/ssot/std-net.md](.agents/ssot/std-net.md), Known gaps, first entry).

This plan makes Cove take exactly what clang takes at such a parameter. The header reader records on each C union whether clang keeps `transparent_union` on its definition (`TagInfo::transparent`, read in `HeaderReader::tag_of`, [src/sema/c_headers.cpp:2498](src/sema/c_headers.cpp#L2498), kept by the header cache). The one judge of record conversions, `Checker::check_conversion` ([src/sema/check_expr.cpp:442](src/sema/check_expr.cpp#L442)), learns whether it judges an argument, and for an argument at a transparent union also accepts a value that converts to one of the union's own members' types. It also undoes the tooling workaround std-net added to `tools/docs/gen_api.py`, which is no longer needed once `std::net` builds under the flag.

Budget: **60 lines of code** under `src/` (the `## Verification` formula: added lines that are neither blank nor comment-only, lines holding only a brace included), **110 added lines in all** with doc comments and blank lines. The estimate is about 50 code lines: 18 in `c_headers.cpp`, 25 in `check_expr.cpp`, 4 in headers, and message text in `parser.cpp` and `words.h`.

---

## Decisions Made by the User

1. The transparent-union gap that std-net found gets a compiler plan of its own after std-net (user, 2026-12-23): this plan.
2. Accurate developer information (user decision, 2026-11-30): diagnostics are exact or say plainly that they cannot tell; missing information is made available rather than guessed; one rule in one place.
3. Performance first, memory efficiency second (user, 2026-12-23); the simplest design under a hard source-line budget.
4. A feature change updates the spec, ARCHITECTURE.md's stage paragraphs and the documents CLAUDE.md's feature-change rule names, and closes the ssot gap lines it closes. The change touches `src/`, so the stack gets one `make test-checked` at its end, which the orchestrator runs.

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### Clang's rule, and the part Cove judges

Clang applies the transparent-union rule only to an argument for a parameter of a prototype, never to an initializer, `=` or `return`. It first converts the argument to the union itself; failing that, it tries each member in order, and the argument is taken if it converts to a member's type without any diagnostic, or, for a pointer member, if it is a `void *` or a null pointer constant.[^clang-rule]

Cove already divides conversions as if by assignment in two: where either side is a structure or union, Cove judges by `compatible`; every scalar and pointer conversion is the C compiler's, reported at the Cove line (spec 7.1, Conversions; [.agents/ssot/conversions.md](.agents/ssot/conversions.md), Known gaps). The transparent-union rule follows the same division, member by member:

| Argument for a `Target` parameter, with `typedef union { int *ints; const long *longs; struct Wrap wrap; } Target __attribute__((transparent_union));` | Cove | clang |
|---|---|---|
| `&i`, an `int *` | takes it: a pointer for a pointer member is the C compiler's | takes it (`ints`) |
| `&l`, a `long *` | takes it, as above | takes it (`longs`, `const` added) |
| `w`, a `struct Wrap` | takes it: compatible with member `wrap` | takes it |
| `t`, a `Target` | takes it: compatible with the union | takes it |
| `nullptr`, or a `const void *` | takes it, as above | takes it |
| `&u`, an `unsigned *` | takes it: a pointer conversion is the C compiler's | rejects it, an error at the Cove line |
| `o`, a `struct Other` | **error**: no member is a compatible structure | rejects it |
| `Target x = &i;`, `x = &i;`, `return &i;` | **error**, as today: not an argument | rejects it |

So Cove reports nothing clang takes, and what Cove leaves to clang is exactly the pointer and scalar conversions it leaves to clang everywhere else.[^pointer-gap]

### The information: `TagInfo::transparent`, read from libclang

`TagInfo` ([src/sema/types.h:90](src/sema/types.h#L90)) gets `bool transparent`, true for a C union whose definition clang keeps `transparent_union` on. `HeaderReader::tag_of` sets it from a new `bool MetTag::transparent`, which `register_tag` copies onto the tag it makes, and which the header cache writes on each `tag` line, so a section read back gives the same.

The precedent is `is_must_use` ([src/sema/c_headers.cpp:1310](src/sema/c_headers.cpp#L1310)), which reads a function's `warn_unused_result` from its attribute children. libclang exposes `transparent_union` only as an unexposed attribute with no name, so the new `is_transparent_union(CXCursor definition)` reads it from libclang's printing of the definition instead: `clang_getCursorPrettyPrinted` with `CXPrintingPolicy_TerseOutput`, which leaves the members out and spells each attribute by its canonical name, `__attribute__((transparent_union))` or `[[gnu::transparent_union]]`, whatever spelling or macro the header used. It asks only for a union definition with attributes (`clang_Cursor_hasAttrs`).[^attr-reading]

Clang accepts the attribute only on a union definition and drops it, with a warning, from one with no member or whose first member is floating, so a declaration it does not hold on never prints it, and `transparent` is false there.[^attr-reading]

### One judge: `check_conversion` learns it judges an argument

`check_conversion` and `convert_value` get a last parameter `bool argument = false`. `check_call_arguments` passes `true` at its one conversion of an argument ([src/sema/check_expr.cpp:626](src/sema/check_expr.cpp#L626)); every other caller keeps the default, as an initializer, `=`, `return` or destructuring is no argument.

Inside `check_conversion`, where the target, without qualifiers, is a union whose tag is `transparent` and `argument` is true, the compatibility is the best of `compatible(to, from)` and a new `transparent_member(to, from)`. `transparent_member` follows `union_member` ([src/sema/check_expr.cpp:2760](src/sema/check_expr.cpp#L2760)), the GNU cast's member check: it walks the union's own members, skipping those flattened from an anonymous member, and for each one judges as `check_conversion` judges a target, by `compatible` where the member or the value is a structure or union, else `Yes`, the C compiler's to judge. A value Cove cannot tell at all gives `Unknown` there, so the existing warning names its reason.[^one-judge]

### Rule changed: "a union takes only a compatible union"

The rule that a structure or union converts only to and from a compatible one now has one exception: an argument at a header's transparent union.

- **Readers of the rule:** one, `check_conversion`, the only judge of a conversion as if by assignment where a structure or union is involved. `check_record_cast` judges casts by C23 6.5.5's own rule, unchanged.
- **Readers of "is this an argument":** one, `check_call_arguments`, which every call form reaches: a call by name or pointer ([src/sema/check_expr.cpp:1858](src/sema/check_expr.cpp#L1858)), and method, static-function and trait calls ([src/sema/check_impl.cpp:442](src/sema/check_impl.cpp#L442), [450](src/sema/check_impl.cpp#L450), [614](src/sema/check_impl.cpp#L614), [704](src/sema/check_impl.cpp#L704)).
- **Tools outside the core:** none read conversions. The editor index, hover, `cove query` and `gen_api.py` carry types, not conversion judgments.

An `[[exact]]` parameter of such a type takes no conversion (spec 7.13) and stays so, through `check_exact_argument`. A default argument is checked as an `[[exact]]` argument (spec 7.15) and stays so too.

### The error names the rule it applied

At a transparent union, the error says what the parameter takes:

```text
cannot convert 'struct Other' to 'Target': a transparent union parameter takes the union or a value that converts to one of its members' types, and a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2, spec 7.1)
```

Any other record conversion keeps today's message, `…: a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)`.

### Cove source still rejects `[[gnu::transparent_union]]`, with an accurate message

The parser's error ([src/parse/parser.cpp:1048](src/parse/parser.cpp#L1048)) says the attribute "changes how C passes a type in a way Cove does not see", which stops being true. It becomes: `'[[gnu::transparent_union]]' has no Cove form: declare the union and the functions that take it in a C header (spec 7.1)`. The hover text of compiler attributes in `WORDS` ([src/lex/words.h:504](src/lex/words.h#L504)) changes the same way.[^cove-source]

### `gen_api.py`'s read under `--cflag` goes back to one read

Plan std-net reshaped `read_indexes`'s use in `tools/docs/gen_api.py` (its Implementation Notes, "Audit round 1, fix 1", pending the user's review): a `--cflag` run reads every module without the flags, then the named modules under them, so that `std::net`'s failure under `-D_GNU_SOURCE` would not stop `make test`'s `api/posix-gnu` check. With this plan `std::net` builds under the flag, and no other module of `lib/` fails under it.[^probe-lib] This plan restores the single read of every module under the flags, removes the test case that pinned the two reads, and restores the two records that describe it.[^revert]

---

## Public API

No language API changes beyond the rule. Internal signatures:

```cpp
// src/sema/types.h, in struct TagInfo, after c_declared_only
bool transparent = false;  // a C union whose definition clang keeps `transparent_union` on (spec 7.1)

// src/sema/c_headers.cpp, in struct MetTag, after too_large
bool transparent = false;  // a union definition clang keeps `transparent_union` on (is_transparent_union)

// src/sema/c_headers.cpp, a free function beside is_must_use
bool is_transparent_union(CXCursor definition);

// src/sema/check_internal.h, class Checker
Compatibility transparent_member(const SemType *to, const SemType *from);
bool check_conversion(const SemType *target, const SemType *value, const Loc &loc, bool argument = false);
void convert_value(Expr *value, const SemType *target, const Loc &loc, bool argument = false);
```

---

## Internal Structure

`is_transparent_union`, beside `is_must_use`:

```cpp
bool is_transparent_union(CXCursor definition) {
    if (clang_Cursor_hasAttrs(definition) == 0) {
        return false;
    }

    CXPrintingPolicy policy = clang_getCursorPrintingPolicy(definition);
    clang_PrintingPolicy_setProperty(policy, CXPrintingPolicy_TerseOutput, 1);
    std::string printed = take(clang_getCursorPrettyPrinted(definition, policy));
    clang_PrintingPolicy_dispose(policy);

    return printed.find("__attribute__((transparent_union))") != std::string::npos ||
           printed.find("[[gnu::transparent_union]]") != std::string::npos;
}
```

`transparent_member`, after `union_member`:

```cpp
Compatibility Checker::transparent_member(const SemType *to, const SemType *from) {
    const std::vector<Field> *fields = fields_of(*to->tag);

    if (fields == nullptr) {
        return Compatibility::Unknown;
    }

    bool untold = is_unknown(from) && from->spelling.empty();  // a spelled C type, as _Float16, is the C compiler's
    Compatibility found = Compatibility::No;

    // A member flattened from an anonymous one is none of the union's own members, which clang compares.
    for (const Field &field : *fields) {
        const SemType *member = _types.without_quals(field.type);

        if (field.anonymous == nullptr) {
            found = std::max(found, is_record(member) || is_record(from) ? compatible(member, from)
                                    : untold                              ? Compatibility::Unknown
                                                                          : Compatibility::Yes);
        }
    }

    return found;
}
```

The change in `check_conversion`, where it computes `compatibility` today:

```cpp
    // An argument for a header's transparent union parameter may also have a member's type (spec 7.1).
    bool transparent = argument && is_record(to) && to->tag->transparent;
    Compatibility compatibility = !judged      ? Compatibility::Yes
                                  : transparent ? std::max(compatible(to, from), transparent_member(to, from))
                                                : compatible(to, from);
```

and at the error, the rule text chosen by `transparent` (the message in _The error names the rule it applied_).

---

## Ordered Implementation Steps

1. **`src/sema/types.h`**: add `bool transparent = false;` to `TagInfo` after `c_declared_only` ([line 102](src/sema/types.h#L102)), with the trailing comment of `## Public API`. Put it beside the other `bool` so it fills existing padding. Check: `grep -n 'bool transparent' src/sema/types.h` gives one line.

2. **`src/sema/c_headers.cpp`, the reading**:
    - Add `bool transparent = false;` to `MetTag` after `too_large` ([line 565](src/sema/c_headers.cpp#L565)).
    - Add `is_transparent_union` after `is_must_use` ([line 1310](src/sema/c_headers.cpp#L1310)), as `## Internal Structure` shows, with a doc comment that says what it reads and why: libclang exposes the attribute only as an unexposed one, so its printing of the definition without members, which spells each attribute by its canonical name, is read; clang drops the attribute where it does not hold (spec 7.1).
    - In `tag_of`, after `met.too_large = …` ([line 2538](src/sema/c_headers.cpp#L2538)): `met.transparent = met.kind == TagKind::Union && met.defined && is_transparent_union(definition);`. Pass `definition`, not `declaration`: the attribute lives on the definition.
    - In `register_tag`, inside the `is_new` block, beside `c_definitions` ([line 2611](src/sema/c_headers.cpp#L2611)): `entry->second->transparent = met.transparent;`.

    Check: `grep -n 'transparent' src/sema/c_headers.cpp` shows the field, the function, its call in `tag_of` and the copy in `register_tag`.

3. **`src/sema/c_headers.cpp`, the header cache**: in `context_section`'s `tag` line ([line 3819](src/sema/c_headers.cpp#L3819)), write `static_cast<int>(met.transparent)` after `met.too_large`, separated by a space; in the reader ([line 3501](src/sema/c_headers.cpp#L3501)), read `met.transparent` right after `met.too_large` in the same `in.read(…)` call. The cache key holds the cove binary's digest, so no format version changes. Check: the two lines name `transparent` in the same position.

4. **`src/sema/check_internal.h`**: declare `transparent_member` after `union_member` ([line 498](src/sema/check_internal.h#L498)); add `bool argument = false` as the last parameter of `check_conversion` and `convert_value` ([lines 505–506](src/sema/check_internal.h#L505)).

5. **`src/sema/check_expr.cpp`**:
    - `check_conversion`: take `bool argument`; compute `transparent` and `compatibility` as `## Internal Structure` shows; at the error, choose the rule text by `transparent`, keeping the `to_str()` note logic as it is. Add to its doc comment: "for an argument (`argument`) at a header's transparent union, also a value that converts to one of its members' types (spec 7.1)".
    - `convert_value`: take `bool argument` and pass it to `check_conversion`; one clause in its doc comment.
    - `check_call_arguments`: at [line 626](src/sema/check_expr.cpp#L626), `convert_value(args[i], params[at], args[i]->loc, true);`.
    - `transparent_member`: after `union_member`, as `## Internal Structure` shows, with a doc comment saying what it judges: whether `from` converts, as if by assignment, to the type of one of the own members of the transparent union `to`, as an argument for its parameter may (spec 7.1), by `compatible` where either is a structure or union, else yes, a scalar or pointer conversion being the C compiler's, unless Cove cannot tell `from`.

    Check: `grep -n 'convert_value(.*true)' src/sema/*.cpp` gives exactly one line, in `check_call_arguments`.

6. **`src/parse/parser.cpp:1053`** and **`src/lex/words.h:504`**: the new message (`### Cove source still rejects …`), and in `WORDS`: "Cove rejects `gnu::mode`, which changes a type in a way Cove does not see, `gnu::transparent_union`, which only a C header declares, whose unions Cove's calls take as C's do, `gnu::cleanup`, for which Cove has `defer`, and `gnu::vector_size` anywhere but after a typedef's name." Update line 7 of [tests/diagnostics/unsupported_declarations/expected.txt](tests/diagnostics/unsupported_declarations/expected.txt#L7) to the new message. Check: `grep -rn 'changes how C passes' src tests` finds nothing.

7. **Build** `make PROFILE=release`, then **tests** (files in full under `## Test Files`):
    - `tests/run/transparent_unions/`: `main.cove`, `tu.h`, `expected.txt`: every accepted cell of the grid.
    - `tests/diagnostics/transparent_unions/`: `main.cove`, `tu.h`, `expected.txt`: Cove's errors.
    - `tests/project/test_transparent_unions.sh`: the header cache, the pointer clang rejects, and `std::net` under `-D_GNU_SOURCE`.

    Check: `make test ONLY='run/transparent_unions diagnostics/transparent_unions diagnostics/unsupported_declarations project/test_transparent_unions'` passes.

8. **Undo std-net's `gen_api.py` workaround** (no file has changed since std-net's commit "Read named modules under doc-format's flags over an unflagged read of lib/"; restore these texts by hand, since rebasing changes that commit's hash):
    - [tools/docs/gen_api.py:26](tools/docs/gen_api.py#L26): the module docstring's sentence goes back to "…These three read the files of the host's index, and name on stderr each target file of another architecture that they do not read." Delete the sentence starting "With `--cflag`, the index of every module comes from a check without the flags" through "…every module's internal names are known."
    - [tools/docs/gen_api.py:211](tools/docs/gen_api.py#L211): `read_indexes`'s docstring back to "Read the index of a program that imports every module, then that of each base file it lacks, checked alone, each check given `flags`, its `--cflag` options."
    - [tools/docs/gen_api.py:1567](tools/docs/gen_api.py#L1567): replace the lines from `files = read_indexes(cove, modules, [])` through `reference = Reference(files, modules)` with `reference = Reference(read_indexes(cove, modules, flags), modules)`.
    - [tests/project/test_api_docs.sh:475](tests/project/test_api_docs.sh#L475): delete the block from the comment "# Under --cflag, a module the flags break, …" through its last `[ "$plain" = … ]` line, 23 lines, which ends before "# --check names each page that is stale".
    - [tools/CLAUDE.md:6](tools/CLAUDE.md#L6): delete the parenthesis "(under `--doc-format`'s `--cflag` flags, also of one that imports the modules named, or every module when none is, read with the flags over the first)".
    - [.agents/ssot/api-reference.md:21](.agents/ssot/api-reference.md#L21): replace the clause "; under `--doc-format`'s `--cflag` flags it also reads, … stops no run" with "; under `--doc-format`'s `--cflag` flags it reads them with the flags, so a module the flags break stops the run (plan std-net's second, unflagged read was undone by plan transparent-union-parameters, 2026-12-23, once every module built under `-D_GNU_SOURCE`)".

    Check: `make test ONLY='project/test_api_docs api/posix-gnu api-docs'` passes.

9. **Documents and records** (`## Documentation Impact`).

10. **Size and lint**: the `## Verification` formula; `make lint`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/lex/words.h` |
| Modify | `tests/diagnostics/unsupported_declarations/expected.txt` |
| Create | `tests/run/transparent_unions/main.cove` |
| Create | `tests/run/transparent_unions/tu.h` |
| Create | `tests/run/transparent_unions/expected.txt` |
| Create | `tests/diagnostics/transparent_unions/main.cove` |
| Create | `tests/diagnostics/transparent_unions/tu.h` |
| Create | `tests/diagnostics/transparent_unions/expected.txt` |
| Create | `tests/project/test_transparent_unions.sh` |
| Modify | `tools/docs/gen_api.py` |
| Modify | `tests/project/test_api_docs.sh` |
| Modify | `tools/CLAUDE.md` |
| Modify | `.agents/ssot/api-reference.md` |
| Modify | `docs/spec/7-1-supported-c.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/std/net.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/conversions.md` |
| Modify | `.agents/ssot/std-net.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The grid, one row per kind of argument, one column per way a call reaches the parameter: `target_address`, a C function of `tu.h`; `own` a Cove function whose parameter has the header's type `Target`; `through` a `Reader *`, a pointer to `target_address`. "takes" means Cove reports nothing and the program prints that the function got the pointer.

| Argument | `target_address(x)` (C) | `own(x)` (Cove) | `through(x)` (pointer) | Test |
|---|---|---|---|---|
| `&i`, `int *` (member `ints`) | takes | takes | takes | run |
| `&l`, `long *` (member `const long *longs`) | takes | takes | takes | run |
| `w`, `struct Wrap` (member `wrap`) | takes | takes | takes | run |
| `t`, `Target` | takes | takes | takes | run |
| `nullptr` | takes | takes | takes | run |
| `v`, `const void *` | takes | takes | takes | run |
| `o`, `struct Other` | Cove error | Cove error | Cove error | diagnostics |
| `&u`, `unsigned *` | clang's error at the Cove line | — | — | project script |

Beside the grid:

- `spelled_address(&u)`, a union declared `union [[gnu::transparent_union]] Spelled { int *ints; unsigned *units; }`, takes `&u` (run test): the C23 spelling is read too.
- `Target t = &i;`, `t = &i;` and `return p;` (with `int *p`) in a function returning `Target` stay Cove's errors with today's message, as clang rejects them (diagnostics test).
- A union parameter without the attribute keeps today's error for a member-typed argument: its tag's `transparent` is false, so `check_conversion` judges the argument by `compatible` alone, as before.
- The same program checked again reads the union from the header cache and still takes `&i` (project script).
- `std::net` under `--cflag -D_GNU_SOURCE`: a program that binds a TCP listener and a UDP socket on `127.0.0.1:0`, reads the listener's address, connects, accepts and sends one datagram to itself builds and prints `ok` (project script).
- `make test`'s `api/posix-gnu` reads every module of `lib/` under `-D_GNU_SOURCE` and passes (step 8).

All of these are automated; nothing needs a manual check.

---

## Test Files

`tests/run/transparent_unions/tu.h` (a test fixture: no license header):

```c
struct Wrap { int *p; };
typedef union { int *ints; const long *longs; struct Wrap wrap; } Target __attribute__((__transparent_union__));
union [[gnu::transparent_union]] Spelled { int *ints; unsigned *units; };
typedef const void *Reader(Target);
static inline const void *target_address(Target t) { return t.ints; }
static inline const void *spelled_address(union Spelled s) { return s.ints; }
```

`tests/run/transparent_unions/main.cove`:

```cove
import c "tu.h";
import std::io;

/** The address `t` holds, through a Cove function's parameter of the header's type. */
const void *own(Target t) {
    return t.ints;
}

/** Print `name`, then `yes` if `got` is `want`, else `no`. */
void show(const char *name, const void *got, const void *want) {
    io::printf("%s %s\n", name, got == want ? "yes" : "no");
}

int main() {
    int i = 7;
    long l = 8;
    unsigned u = 9;
    struct Wrap w = { &i };
    Target t = { &i };
    const void *v = &i;
    Reader *through = target_address;

    show("c member", target_address(&i), &i);
    show("c const added", target_address(&l), &l);
    show("c struct member", target_address(w), &i);
    show("c union", target_address(t), &i);
    show("c nullptr", target_address(nullptr), nullptr);
    show("c void pointer", target_address(v), &i);
    show("cove member", own(&i), &i);
    show("cove const added", own(&l), &l);
    show("cove struct member", own(w), &i);
    show("cove union", own(t), &i);
    show("cove nullptr", own(nullptr), nullptr);
    show("cove void pointer", own(v), &i);
    show("pointer member", through(&i), &i);
    show("pointer const added", through(&l), &l);
    show("pointer struct member", through(w), &i);
    show("pointer union", through(t), &i);
    show("pointer nullptr", through(nullptr), nullptr);
    show("pointer void pointer", through(v), &i);
    show("spelled", spelled_address(&u), &u);

    return 0;
}
```

`expected.txt` holds the 19 names, in order, each followed by ` yes`.

`tests/diagnostics/transparent_unions/tu.h`:

```c
struct Wrap { int *p; };
struct Other { int *p; };
typedef union { int *ints; const long *longs; struct Wrap wrap; } Target __attribute__((__transparent_union__));
typedef const void *Reader(Target);
static inline const void *target_address(Target t) { return t.ints; }
```

`tests/diagnostics/transparent_unions/main.cove`, with line numbers for the expected positions:

```cove
import c "tu.h";

/** The address `t` holds. */
const void *own(Target t) {
    return t.ints;
}

/** A target made from `p` by `return`, which is no argument. */
Target made(int *p) {
    return p;
}

int main() {
    int i = 7;
    struct Other o = { &i };
    Reader *through = target_address;
    (void)target_address(o);
    (void)own(o);
    (void)through(o);
    Target t = &i;
    t = &i;
    (void)made(&i);

    return 0;
}
```

`expected.txt`, with `TRANSPARENT` standing for `a transparent union parameter takes the union or a value that converts to one of its members' types, and a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2, spec 7.1)` and `PLAIN` for `a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)`, each written out in full in the file:

```text
main.cove:10:12: error: cannot convert 'int *' to 'Target': PLAIN
main.cove:17:26: error: cannot convert 'struct Other' to 'Target': TRANSPARENT
main.cove:18:15: error: cannot convert 'struct Other' to 'Target': TRANSPARENT
main.cove:19:19: error: cannot convert 'struct Other' to 'Target': TRANSPARENT
main.cove:20:16: error: cannot convert 'int *' to 'Target': PLAIN
main.cove:21:7: error: cannot convert 'int *' to 'Target': PLAIN
```

Each error stands at the value, and the assignment's at its `=` (spec 7.1). If cove prints them in another order, keep cove's order; if it prints a position other than these, the position is a defect to fix, not to copy.

`tests/project/test_transparent_unions.sh` (with the three-line license header, then `source "$(dirname "$0")/lib.sh"`), in this order:

1. `export XDG_CACHE_HOME=$PWD/xdg`, with a comment that the second run below reads the union from this cache.
2. Write `tu/tu.h`: `typedef union { int *ints; long *longs; } Target __attribute__((__transparent_union__));` and `static inline const void *target_address(Target t) { return t.ints; }`; and `tu/main.cove`, which imports `tu.h` and `std::io`, declares `int i = 7;` and prints `yes` if `target_address(&i) == &i`, else `no`.
3. `prints yes "$COVE" run tu/main.cove`, twice: parsed, then from the header cache.
4. `sed -i 's/int i = 7;/unsigned i = 7;/' tu/main.cove`, then `fails "passing 'unsigned int *' to parameter of incompatible type 'Target'" "$COVE" run tu/main.cove`, then `[[ $stderr == *"main.cove:"* ]]`: clang's error at the Cove file.
5. Write `net.cove`: import `std::net` and `std::io`; parse `127.0.0.1:0`; `net::TcpListener::bind` it (bind); `listener.local_address()` (getsockname); `net::TcpStream::connect` to that address (connect); `listener.accept()` (accept4); `net::UdpSocket::bind` the parsed address; its `local_address()`; `send_to` 2 bytes to it (sendto); `receive_from` into a 2-byte buffer; close every socket; print `ok` if every `Error` is success and 2 bytes arrived, else `failed`, and return 1 then. Follow `tests/std/source/net_test.cove` for the calls' results and must-use rules. Then `prints ok "$COVE" run --cflag -D_GNU_SOURCE net.cove`.

---

## Verification

- `make PROFILE=release` builds; `make lint` passes on the rebuilt sources.
- `make test ONLY='run/transparent_unions diagnostics/transparent_unions diagnostics/unsupported_declarations project/test_transparent_unions project/test_c_header_cache project/test_api_docs api/posix-gnu api-docs'` passes.
- `make test ONLY='run/* errors/* diagnostics/*'` passes: `check_conversion` judges every conversion of those programs.
- `grep -n 'convert_value(.*true)' src/sema/*.cpp` gives one line, in `check_call_arguments`.
- `grep -rn 'changes how C passes\|-D_GNU_SOURCE` yet\|which Cove does not take' src docs .agents tests` finds nothing.
- Size, from the stack's base commit `BASE` of this branch: `git diff -U0 BASE -- src | grep '^+[^+]' | grep -vE '^\+\s*($|//|/?\*)' | wc -l` is at most 60, and `git diff -U0 BASE -- src | grep -c '^+[^+]'` at most 110.
- The orchestrator runs `make test-checked` once on the stack's tip.

---

## Documentation Impact

- **`docs/spec/7-1-supported-c.md:56`**, the Conversions paragraph: after the sentence ending "…(C23 6.5.17.2)`.", add: "An argument for a parameter whose type is a union a C header declares with `transparent_union`, as glibc's `__SOCKADDR_ARG` under `-D_GNU_SOURCE`, a GNU extension clang accepts, may also be a value that converts as if by assignment to the type of one of the union's own members, a member flattened from an anonymous one aside, as clang takes it. With `typedef union { int *ints; struct Wrap wrap; } Target __attribute__((transparent_union));` and `int f(Target t);`, `f(&i)` and `f(w)`, `w` a `struct Wrap`, are valid, and `f(o)`, `o` a `struct Other`, is an error: `cannot convert 'struct Other' to 'Target': a transparent union parameter takes the union or a value that converts to one of its members' types, and a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2, spec 7.1)`. A pointer for a pointer member is the C compiler's to judge, as every pointer conversion is: clang takes one to a member's type with qualifiers added, a `void *` or a null pointer constant. Only an argument takes a member's value: `Target t = &i;` is an error."
- **`docs/from-c.md`**, the porting table, after the `__attribute__((cold))` row: "| A union declared `__attribute__((transparent_union))` and the functions that take it | Both in a C header, brought in with `import c`; a Cove call passes a value of any member's type, as in C | [spec 7.1](spec/7-1-supported-c.md) |".
- **`docs/std/net.md:233`**: delete the paragraph "Under `-D_GNU_SOURCE`, glibc declares the socket functions with transparent-union parameters, which Cove does not take yet. …".
- **`ARCHITECTURE.md`**, item 4 (Type checker): in the `Checker::check_conversion` sentence, after "C23 6.5.17.2's by `compatible`", add "or, for an argument (`argument`, which `check_call_arguments` alone passes) at a header's transparent union (`TagInfo::transparent`), the best of that and `transparent_member`, which judges each own member's type as the target is judged, a scalar or pointer one the C compiler's, and whose error names the transparent union's rule". Item 6 (C headers): after "each with the members of its definition in `TagInfo::fields`", add "and, for a union, whether clang keeps `transparent_union` on its definition (`TagInfo::transparent`, `MetTag::transparent`, `is_transparent_union`: libclang exposes the attribute only as an unexposed one, so its printing of the definition with `TerseOutput`, which spells each attribute by its canonical name, is read)"; in the header cache's description of the `tag` line, "too-large flag" becomes "too-large and transparent flags".
- **`.agents/ssot/conversions.md`**: the summary line adds, after "(C23 6.5.17.2)", "an argument for a header's transparent union parameter also of a value converting to a member's type (2026-12-23)". Decisions: "Transparent union parameters (user, 2026-12-23): the gap std-net found gets a compiler plan after std-net, plan `transparent-union-parameters`." Plan choices: a paragraph "From plan `transparent-union-parameters` (2026-12-23), not the user's and open to change: `check_conversion` judges an argument (`argument`, from `check_call_arguments` only) at a union whose definition clang keeps `transparent_union` on by the best of the union and each own member's type, judged as a target, members flattened from an anonymous one aside, a scalar or pointer member against a value that is no structure or union the C compiler's; the error names the transparent union's rule; the attribute is read from libclang's printing of the definition (`TerseOutput`), which a string argument of another attribute holding its text could match, leaving the C compiler to judge; `[[gnu::transparent_union]]` stays an error in Cove source; `[[exact]]` parameters and default arguments take no member's value."
- **`.agents/ssot/std-net.md`**: the summary drops "; no `-D_GNU_SOURCE` yet"; in Decisions, "are a compiler gap (Known gaps), which plan `transparent-union-parameters` closes" becomes "were a compiler gap, closed by plan `transparent-union-parameters` (2026-12-23)"; delete Known gaps' first entry.
- **`.agents/ssot/README.md`**: line 20 (Conversions) adds "an argument for a header's transparent union parameter also of a member's type (2026-12-23)" after "(C23 6.5.17.2)"; line 41 (Networking) drops "; no `-D_GNU_SOURCE` yet".
- **Tour, README feature list, `docs/conventions.md`, `docs/std/` other than net, `docs/api/`**: no change. No rationale page covers conversions; none is added. `lib/` does not change, so `make api-docs` is not run.

---

## Potential Challenges

- **libclang's printing of a definition with no `TerseOutput` lists every member:** set `CXPrintingPolicy_TerseOutput` before printing, and dispose of the policy after; the call runs only for union definitions with attributes.
- **`fields_of` on the union:** a transparent union is always a definition whose members `tag_of` built, so `fields_of` returns them; the `Unknown` branch for `nullptr` only guards.
- **The diagnostics test's positions:** if cove's columns differ from the expected file, recheck against spec 7.1 (the value; an assignment's `=`) before changing the file.
- **`make lint`:** `std::max` over `Compatibility` is already used by `union_member`; the new code follows it.
- **`api/posix-gnu` after the revert reads every module under the flag:** if a module of `lib/` added later in the stack fails under `-D_GNU_SOURCE`, that check names it; that is a defect of that module to report, not a reason to bring back the second read.

---

## Critical Files

- [src/sema/check_expr.cpp](src/sema/check_expr.cpp) — `check_conversion` (line 442), `convert_value` (501), `check_call_arguments` (545, the conversion at 626), `check_record_cast` and `union_member` (2724, 2760), the precedent for walking a union's own members.
- [src/sema/c_headers.cpp](src/sema/c_headers.cpp) — `MetTag` (556), `is_must_use` (1310), the precedent for reading a header's attribute, `tag_of` (2498), `register_tag` (2582), the cache's `tag` line read (3501) and written (3819).
- [src/sema/types.h](src/sema/types.h) — `TagInfo` (90), `Compatibility`, `compatible`, `same_c_type` (340–355).
- [docs/spec/7-1-supported-c.md](docs/spec/7-1-supported-c.md) — Conversions and Casts paragraphs (56, 60).
- [.agents/ssot/conversions.md](.agents/ssot/conversions.md), [.agents/ssot/std-net.md](.agents/ssot/std-net.md), [.agents/ssot/api-reference.md](.agents/ssot/api-reference.md).
- [plans/implemented/std-net.md](plans/implemented/std-net.md) — Implementation Notes, "Audit round 1, fix 1", the workaround step 8 undoes.
- [tests/std/source/net_test.cove](tests/std/source/net_test.cove) — how std's tests call `std::net`, for the project script's program.

---

## Non-Goals

- **`[[gnu::transparent_union]]` in Cove source** stays an error, with the new message. Taking it would need Cove to know whether clang keeps the attribute on a Cove union and to print it.[^cove-source]
- **A pointer argument of no member's type** stays the C compiler's to judge, as every pointer conversion is (conversions.md, Known gaps); clang reports it at the Cove line.
- **`[[exact]]` parameters and default arguments** of a transparent union type take no member's value, by their own rules (spec 7.13, 7.15).
- **Hover and the editor index** do not say that a union is transparent; they show the type as today.
- **A `make bench-compare` row or a run-time measure:** the change costs nothing at run time; at compile time, one printing per union definition with attributes per header parse, kept by the header cache.

---

## Notes

[^clang-rule]: Clang 20's C initialization of a parameter (`SK_CAssignment` in `SemaInit.cpp`) calls `CheckSingleAssignmentConstraints` against the parameter's type, and only where that is not `Compatible` and the entity is a parameter, `CheckTransparentUnionArgumentConstraints`: for each field in order, a pointer field takes a `void *` (any qualifiers) or a null pointer constant, and any field takes a value for which `CheckAssignmentConstraints(field type, value)` is exactly `Compatible`, so a conversion that would only warn elsewhere, as one discarding `const`, is refused. A probe on 2026-12-23 with clang 20 and `-std=c2x -pedantic-errors -Werror -Wall -Wextra` over the `Target` union of this plan took `&i`, `&l` (to `const long *`), `w`, `0`, `nullptr` and a `const void *`, and through a `typeof(&first)` pointer too; it refused `const int *`, `unsigned *` and `Target t = &i;`. The attribute itself raised no diagnostic under those flags.

[^pointer-gap]: Judging pointer conversions would mean modelling clang's pointer compatibility (qualifier addition, `void *`, null pointer constants, incompatible-pointer refusal), which Cove leaves to the C compiler for every conversion today, a known gap of conversions.md. Taking a pointer for a pointer member without judging it keeps that single division: clang still refuses an `unsigned *`, and reports it at the Cove line, as the project script checks.

[^attr-reading]: Probes with clang 20's libclang on 2026-12-23. The attribute appears as a `CXCursor_UnexposedAttr` child with an empty spelling. Tokenizing its extent gives `__transparent_union__` for glibc's header, but through a macro (`#define TU __attribute__((transparent_union))`) the extent runs from the macro's definition to its use, so tokens cannot tell it. `clang_getCursorPrettyPrinted` with `TerseOutput` printed `union __attribute__((transparent_union)) {` for glibc's `__SOCKADDR_ARG` and `__CONST_SOCKADDR_ARG`, for the macro case and for `__attribute__((aligned(8), transparent_union))` (as two attributes), and `union [[gnu::transparent_union]] A {` for both `[[gnu::transparent_union]]` and `[[__gnu__::__transparent_union__]]`. Clang warned and dropped the attribute on a declaration that is no definition, on a union whose first member is `double` and on one with no member; their printing had no attribute and `clang_Cursor_hasAttrs` was 0. So a union clang treats as transparent always prints the text, and one it does not never does, but for one case: another attribute's string argument holding that exact text (clang prints such a string unescaped). Cove then takes an argument clang refuses, and the C compiler reports it at the Cove line; no case makes Cove refuse what clang takes. The printing runs only for union definitions with attributes, a handful per header set, and the header cache keeps its answer.

[^one-judge]: The alternative, choosing in `check_call_arguments` the member an argument converts to and passing that as the target, would need Cove to tell which pointer member a pointer converts to, the judgment it leaves to clang, and would split the record rule between two functions. A parameter on the one judge keeps the rule in `check_conversion`. No extra "cannot tell" warning is needed for members: `compatible` gives `Unknown` against a member only for a type Cove cannot tell, and a header union's member has one only as a record clang declares itself that `CLANG_RECORDS` lacks, which clang 20 has none of; a value Cove cannot tell gives `Unknown` and `note_unknown`'s warning with its reason, as today.

[^cove-source]: Clang keeps the attribute only on a union definition with a member, whose first member is neither floating nor a vector and whose members match its size and alignment, and drops it with a warning otherwise. Cove would have to apply the same rules to a Cove union, or ask libclang, to know whether its own unions are transparent; a C header holds the union today with no loss, as spec 7.1's table says. The question is listed for the user.

[^probe-lib]: A probe on 2026-12-23: `cove check --cflag -D_GNU_SOURCE` of a project importing all 73 modules of `lib/` (as `gen_api.py`'s `find_modules` lists them, with `make simdutf`'s `PKG_CONFIG_PATH`), with the std-random branch's release cove, reported only `std::net`'s 8 transparent-union errors, at `net.cove` lines 524, 578, 600, 604, 655, 748, 772 and 775.

[^revert]: The reshaping made every `--cflag` run read `lib/` twice, and let a module that the flags break pass unseen in `api/posix-gnu`. With the gap closed, one read under the flags is simpler and faster, and it checks every module of `lib/` under `-D_GNU_SOURCE` again, which is how this gap would have been caught. Keeping the reshaping would keep 23 lines of test and two paragraphs of record for a case that no longer happens. The std-net plan named the alternative itself: ordering this plan first.

---

## Implementation Notes

- **Base drift (adapting).** The plan was drafted against 753dbe3c; plan posix-net-headers has since landed, so `lib/std/net.cove` imports `std::posix::socket`, `in`, `netdb` and `inet` and qualifies its calls (`socket::bind`). Those modules re-export the same glibc declarations, so the premise holds unchanged: every line number the plan names in `src/` matched the base, std-net's `gen_api.py` commit had no later change and was reverse-applied as is, and the project script's `std::net` program builds and runs under `--cflag -D_GNU_SOURCE`.
- **Project script layout.** `tests/project/test_transparent_unions.sh` puts its opening comment after the `source` line, as its neighbours do (`test_defer.sh`, `test_c_header_cache.sh`), not before it as the plan's order read.
- **The Verification grep.** `grep -rn '…\|which Cove does not take' src docs .agents tests` still finds lines: the lexer's messages for C11, GCC and C spellings and digraphs (`src/lex/lexer.cpp`, `tests/diagnostics/unsupported_lexical`), which predate this plan and are unrelated. No line about transparent unions or `-D_GNU_SOURCE` remains.
- **The plan's two open points, decided as the plan stands, pending the user's review:** `[[gnu::transparent_union]]` stays an error in Cove source, with the reworded message; std-net's `gen_api.py` workaround is undone (`api/posix-gnu` now reads every module of `lib/` under `-D_GNU_SOURCE` and passes).
- **Audit round 1, fix 1 (coverage).** Nothing pinned that a header union without the attribute still refuses a member-typed argument (Expected Behaviour, third bullet beside the grid): a reading of `transparent_union` that answered true for every union, or every union with some other attribute, would have passed the suite. The invariant: `TagInfo::transparent` is true only for a union clang keeps `transparent_union` on, and its one reader, `check_conversion`, widens the rule only there. `tests/diagnostics/transparent_unions` gains `Plain`, a union with `__attribute__((aligned(8)))` and no `transparent_union`, whose argument `&i` keeps the plain error; no code changed.
- **Final audit round, BLOCKING finding recorded, not fixed (pending the user's review).** `transparent_member` judges each member by the structure-or-union rule only, while `check_conversion` also applies `shape_rule` (spec 7.17's matrix rule, and `Undecided` for a type parameter, which records a `CopyNeed`). So a pointer to a matrix passed for a header transparent union's pointer member, directly or through a generic copy, is now clang's error at the Cove line, naming the generated C type, where it was Cove's own error before this branch and still is at a plain pointer parameter. The finding came in the third and last round, from code round 1 already reviewed, so by the review stopping rule (rare C: record it truthfully as a gap) the records were corrected instead: ARCHITECTURE.md item 4 and conversions.md's plan choice no longer say members are "judged as a target", and conversions.md's Known gaps names the case. The recommended fix, if the user wants it: one non-reporting judgment of `(target, value)` returning `Compatibility` (matrix shape gives No, a record `compatible`, anything else the C compiler's), used by `check_conversion` for the union and by `transparent_member` for each member, plus a `CopyNeed` carrying `argument` for `Undecided`; about 10 to 15 lines, roughly size-neutral.
- **Final audit finding fixed (user, 2026-12-23).** The user chose to fix the finding above. `transparent_member` is gone: `judge_conversion(target, value, members, undecided)` judges a conversion without reporting (a broken spec 7.17 or 7.11 shape rule gives No, a structure or union `compatible`, any other the C compiler's, a type Cove cannot tell Unknown), and with `members` also each own member of a header's transparent union by the same judgment. `check_conversion` takes its compatibility from it, and where a type parameter decides a member's shape rule records one `CopyNeed` for the union with `members`, which `broken_need` judges again by it; one need for the union, not one per member, since a copy's argument needs only one member to take it. The lane rule came along at no cost, as both are `shape_rule`'s answers. The error's reason is now `TRANSPARENT_UNION_RULE`, naming the matrix and lane rules too; spec 7.1 quotes it and says pointer members are judged as at a pointer parameter. `tests/diagnostics/transparent_unions` gains a `float<4,4> *` for `Target`, directly and through a generic copy, and a `float<4> *` for `Wide`, a union of one `float<8> *` member, which failed before the fix (no Cove error). The Known gaps line is removed; ARCHITECTURE.md item 4 and conversions.md's plan choice describe the judgment. Checks for the fix: `make lint`, `run/* errors/* diagnostics/*` and `project/test_transparent_unions`.
- **Checks run.** `make lint` passes; targeted checks: `run/* errors/* diagnostics/*`, the new tests, `project/test_c_header_cache`, `project/test_c_headers`, `project/test_api_docs`, `api/posix-gnu`, `api-docs`, the documents' blocks and `site`; std's `net_test` passes both plain and under `--cflag -D_GNU_SOURCE`, and `error_test` under the flag.
