---
depends-on: [typed-macro-calls]
---

# Stand-ins for Tags Without a Name — Implementation Plan

## Overview

When the type checker asks libclang for the type of a function-like macro's call, `Checker::macro_call_type` ([src/sema/check_macros.cpp:157](src/sema/check_macros.cpp#L157)) writes a C question: a definition or declaration of each Cove struct, union and enum the arguments reach (`Checker::add_cove_tags`, [src/sema/check_macros.cpp:30](src/sema/check_macros.cpp#L30)), then a stand-in for each argument. A Cove tag without a name, as the struct of `typedef struct { int a; int b; } Pair;`, is spelled there `struct <anonymous>`, its name in messages. libclang rejects that text ("declaration of anonymous struct must be a definition"), so every call with such an argument has a type Cove cannot tell. In [tests/run/c_macros/main.cove:50](tests/run/c_macros/main.cove#L50), `Pair p = va_arg(args, Pair);` warns although the program is fine.[^seen]

The user decided on 2026-12-16 to fix this warning. This plan gives each Cove tag without a name a C spelling of its own, in the field that already holds a spelling for a tag C cannot name by a tag (`TagInfo::c_spelling`, [src/sema/types.h:96](src/sema/types.h#L96)). A question then defines the tag under that spelling wherever it is held. So the call gets the type C gives it, the warning goes away, and the same holds for unions, enums, block-scope typedefs, local variables and struct members of such types. C header typedefs of records without a tag, as `div_t`, are not affected: they are already spelled by the typedef.[^c-typedefs]

It touches the AST ([src/parse/ast.h](src/parse/ast.h)), declaration collection ([src/sema/collect.cpp](src/sema/collect.cpp)), the type table ([src/sema/types.cpp](src/sema/types.cpp), [src/sema/types.h](src/sema/types.h)) and the question writer ([src/sema/check_macros.cpp](src/sema/check_macros.cpp), [src/sema/check_internal.h](src/sema/check_internal.h)), plus one new diagnostics test.

**Budget:** at most 22 added lines of code under `src/` (40 with comments and blank lines), counted by the formula in `## Verification`; at most 80 added test lines.

---

## Architecture Decisions

### A tag without a name is spelled as the generated C names it

The backend prints a file-scope typedef under its symbol's C name (`decl_name`, [src/backend/c_printer.cpp:718](src/backend/c_printer.cpp#L718)), so the generated C reads `typedef struct { … } main__Pair;` and names the struct `main__Pair` everywhere. The question mirrors it: a Cove tag without a name that a file-scope typedef declares as itself has the C spelling of that typedef, `main__Pair`. Two precedents carry the same shape:

- A C header's record without a tag is named by its typedef (`TypeTable::anonymous_c_tag`, [src/sema/types.cpp:751](src/sema/types.cpp#L751), called from `register_tag`, [src/sema/c_headers.cpp:2286](src/sema/c_headers.cpp#L2286)), which is why `div_t` already works.
- x86-64's `struct __va_list_tag`, which C source cannot name, gets a spelling in `TagInfo::c_spelling` when its `TagInfo` is made (`register_tag`, [src/sema/c_headers.cpp:2295](src/sema/c_headers.cpp#L2295)), and `spelled` prints it wherever Cove writes the type in C ([src/sema/types.cpp:1239](src/sema/types.cpp#L1239)).

This plan follows the second: `TypeTable::tag_for_definition` ([src/sema/types.cpp:722](src/sema/types.cpp#L722)), which makes the `TagInfo` of every Cove tag definition, sets `c_spelling` for a tag without a name. libclang spells a record that a typedef names by the typedef,[^libclang-spelling] so `HeaderReader::tag_of` ([src/sema/c_headers.cpp:2196](src/sema/c_headers.cpp#L2196)), which matches a question's Cove tags by `c_type_spelling`, finds the Cove tag in the answer with no change.

### Any other tag without a name gets a name that only questions use

A tag without a name that no file-scope typedef declares as itself has no name in C: a member's type (`struct { int w; int h; } size;`), a local variable's (`struct { int q; } loose;`), the target of a pointer typedef (`typedef struct { int a; } *PairPtr;`) and the tag of a block-scope typedef. Its `c_spelling` is `__cove_anonymous_<n>`, `n` the number of `TagInfo`s the type table holds once it is made, which no two tags share. The question defines it under that name, as it names its stand-ins `__cove_arg_<n>`.[^block-scope]

The spelling reaches only questions: a tag without a symbol cannot be a type argument (`unusable_type_argument`, [src/sema/check_type.cpp:304](src/sema/check_type.cpp#L304)) or have an impl, which are the two places generated C prints `c_type_spelling`.[^reach]

### The typedef is recorded on the tag when declarations are collected

`TagDecl` gains `typedef_sym`, the symbol of the file-scope typedef that declares the tag as itself. `collect_decl` ([src/sema/collect.cpp:289](src/sema/collect.cpp#L289)) sets it beside `sym->type_group = group;` ([src/sema/collect.cpp:322](src/sema/collect.cpp#L322)), when the typedef's declarator is the plain name, `decl->type == group->base`, the test `collect_tag_alias` uses ([src/sema/collect.cpp:338](src/sema/collect.cpp#L338)). The symbol's C name is already final then, and `tag_for_definition` runs only in the type checker, after collection.[^order]

| Declaration | `typedef_sym` | `c_spelling` |
|---|---|---|
| `typedef struct { int a; } Pair;` at file scope in `main` | `Pair` | `main__Pair` |
| `typedef struct { int a; } *PairPtr;` at file scope | null (declarator is a pointer) | `__cove_anonymous_<n>` |
| `typedef struct { int x; } Local;` in a function body | null (not collected) | `__cove_anonymous_<n>` |
| `struct Config { struct { int w; } size; }` | null, for the inner struct | `__cove_anonymous_<n>` |
| `struct Config { … }` | null (has a name) | empty, spelled `struct main__Config` as today |

### A question defines a tag without a name wherever it is held

C cannot declare a struct, union or enum without a tag, so `add_cove_tags` writes no declaration line for one. It defines it instead, also where it is reached only through a pointer, under its spelling:

```c
typedef struct {
    int a;
    int b;
} main__Pair;
typedef enum : unsigned int { __cove_enumerator_2 } main__Color;
```

A struct or union is written from its fields, as a named one is today, after the tags its fields need. An enum is written with its underlying type, which is what decides its type, and one enumerator, `__cove_enumerator_<k>`, `k` its position in `MacroQuestion::tags`, because C needs at least one.[^enumerator] An enum without a name whose underlying type Cove cannot tell is not written at all, so a question naming it fails and the call has a type Cove cannot tell, with libclang's reason; a named one is declared without a fixed type today, which leaves it incomplete to the same effect.[^untold-enum]

---

## Public API

No public API changes. Two fields change meaning or are new:

```cpp
// src/parse/ast.h, struct TagDecl
/**
 * Collection: for a definition without a tag at file scope, the typedef that declares it as itself, as `Pair` of
 * `typedef struct { … } Pair;`, whose C name C knows it by (TagInfo::c_spelling); else null.
 */
const Symbol *typedef_sym = nullptr;

// src/sema/types.h, struct TagInfo
std::string c_spelling;  // how C spells a tag it cannot name by a tag: `main__Pair`, x86-64's `struct __va_list_tag`
```

---

## Internal Structure

`TypeTable::tag_for_definition`, after `make_tag`:

```cpp
// C knows a tag without a name by the file-scope typedef that declares it, as the generated C names it; any other
// only a question names, as it names its stand-ins (spec 2.4).
if (!def.has_name()) {
    tag.c_spelling = def.typedef_sym != nullptr ? def.typedef_sym->c_name
                                                : "__cove_anonymous_" + std::to_string(_tags.size());
}
```

`Checker::add_cove_tags`, the parts that change (the rest stays as it is):

```cpp
std::string spelling = c_type_spelling(_types.tag_type(*tag));
bool unnamed = !tag->def->has_name();  // C cannot declare it, so a question defines it wherever it is held

if (std::ranges::find(question.tags, tag) == question.tags.end()) {
    question.tags.push_back(tag);
    // … `underlying` and `fixed` as today …
    std::string enumerator = " { __cove_enumerator_" + std::to_string(question.tags.size()) + " } ";
    question.declarations += unnamed ? "" : spelling + (tag->kind == TagKind::Enum ? fixed : "") + ";\n";
    question.definitions += unnamed && tag->kind == TagKind::Enum && !fixed.empty()
                                ? "typedef enum" + fixed + enumerator + spelling + ";\n"
                                : "";
}

const std::vector<Field> *fields = (by_value || unnamed) && tag->kind != TagKind::Enum ? fields_of(*tag) : nullptr;
// … the `defined` check and the member loop as today …
question.definitions += unnamed ? "typedef " + std::string(tag_keyword(tag->kind)) + " {\n" + members + "} " +
                                      spelling + ";\n"
                                : spelling + " {\n" + members + "};\n";
```

`tag->def` is never null here: the function returns before this point for a tag without a Cove definition.

---

## Ordered Implementation Steps

1. **AST field.** In [src/parse/ast.h](src/parse/ast.h), add `typedef_sym` to `struct TagDecl` after `enum_base` (line 406), with the doc comment of `## Public API`. Check: `grep -n "typedef_sym" src/parse/ast.h` finds one line.

2. **Record the typedef.** In `collect_decl` ([src/sema/collect.cpp:322](src/sema/collect.cpp#L322)), after the `if` that sets `sym->type_group = group;`, add:

    ```cpp
    // A typedef that declares a tag without a name as itself gives the tag its C name (TagInfo::c_spelling).
    if (TagDecl *tag = group->defined_tag(); kind == SymbolKind::Typedef && tag != nullptr && !tag->has_name() &&
                                             decl->type == group->base) {
        tag->typedef_sym = sym;
    }
    ```

    The branch that returns early for a redeclared name leaves `typedef_sym` null, so such a tag gets a question-only name. Check: `grep -n "typedef_sym" src/sema/collect.cpp` finds one assignment.

3. **The spelling.** In `TypeTable::tag_for_definition` ([src/sema/types.cpp:729](src/sema/types.cpp#L729)), after `make_tag` and `_definition_tags[&def] = &tag;`, set `c_spelling` as `## Internal Structure` shows. Change the trailing comment of `TagInfo::c_spelling` ([src/sema/types.h:96](src/sema/types.h#L96)) to the one in `## Public API`, and the doc comment of `tag_for_definition` in `types.cpp` to "The TagInfo of a block-scope or anonymous tag definition, an anonymous one with its C spelling (TagInfo::c_spelling)." Check: `grep -rn "tag_for_definition" src` lists only `types.cpp`, `types.h` and `check*.cpp` files, so no stage before the type checker makes such a tag.

4. **The question.** In `Checker::add_cove_tags` ([src/sema/check_macros.cpp:30](src/sema/check_macros.cpp#L30)), make the changes `## Internal Structure` shows: `unnamed`, no declaration line and an enum definition for an unnamed tag, `fields` taken also when `unnamed`, and the `typedef` form of the definition. Extend the doc comment (lines 25–29): "a struct, union or enum without a name, which C cannot declare, defined wherever it is held, under its C spelling (TagInfo::c_spelling), an enum with its underlying type and one enumerator, and not at all where Cove cannot tell that type". In `MacroQuestion` ([src/sema/check_internal.h:101](src/sema/check_internal.h#L101)), change the comment of `defined` to "those it defines: held by value, or without a name" and of `definitions` to "`struct main__Node { … };` or `typedef struct { … } main__Pair;` per defined tag, inner ones first".

5. **Build and the reported case.** In the worktree, `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock make`. Then `build/debug_checked/cove emit tests/run/c_macros/main.cove -d <scratch dir> 2>&1 | grep -c warning` prints `0`, where before it printed the warning at line 50.

6. **The diagnostics test.** Create `tests/diagnostics/anonymous_tag_macro_calls/` with `tags.h`, `main.cove` and `expected.txt` as `## Expected Behaviour` gives them. Write `expected.txt` from the build's output (the command in `## Verification`), then check each line against the table: an error or warning on each row marked so, none on the others. Check that the test fails without the fix: comment out the `c_spelling` assignment of step 3, rebuild, and see the error rows turn into `Cove cannot tell the type of this operand` warnings; restore it.

7. **Cross-target check.** Run the test's command again with `--cflag --target=aarch64-linux-gnu` and with `--cflag --target=riscv64-linux-gnu`; both print `expected.txt` exactly.

8. **Documentation.** Make the edits of `## Documentation Impact`.

9. **Lint, tests, size.** `make lint`; `make test` under the guarded-run rules; the size formula of `## Verification` within the budget.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/check_macros.cpp` |
| Modify | `src/sema/check_internal.h` |
| Create | `tests/diagnostics/anonymous_tag_macro_calls/main.cove` |
| Create | `tests/diagnostics/anonymous_tag_macro_calls/tags.h` |
| Create | `tests/diagnostics/anonymous_tag_macro_calls/expected.txt` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/macro-calls.md` |

---

## Expected Behaviour

All rows are pinned by `tests/diagnostics/anonymous_tag_macro_calls`, unit-testable through `cove emit`, and hold under the host's flags, `--cflag --target=aarch64-linux-gnu` and `--cflag --target=riscv64-linux-gnu`. "Before" is the build of `feature/typed-macro-calls`.

`tags.h`:

```c
#ifndef TAGS_H
#define TAGS_H
#define ID(x) (x)
typedef struct { int u; } c_pair;
struct holder { struct { int v; } in; };
#endif
```

`main.cove` holds these lines, in this order, after `import c "stdarg.h";` and `import c "tags.h";`, the typedefs `Pair` (`struct { int a; int b; }`), `Num` (`union { int i; float f; }`), `Color` (`enum { RED, GREEN }`) and `Small` (`enum : unsigned char { LOW }`), and `struct Config { struct { int w; int h; } size; int depth; }`. The first two rows are in `int first_a(int n, ...)` after `va_list args; va_start(args, n);`, the rest in `int main(void)`; it starts with a comment line that says what it tests (spec 2.4).

| # | Line | Before | After |
|---|---|---|---|
| 1 | `Pair p = va_arg(args, Pair);` | warning: cannot tell, "declaration of anonymous struct must be a definition" | nothing |
| 2 | `int *wrong = va_arg(args, Pair);` | the same warning | error: `cannot convert 'struct <anonymous>' to 'int *': a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)` |
| 3 | `Pair *pp = &p;` then `int a = ID(pp).a;` | warning | nothing: `.` auto-derefs the `Pair *` |
| 4 | `ID(pp).nope;` | warning | error: `'struct <anonymous>' has no member named 'nope'` |
| 5 | `Num u = {};` then `ID(u).nope;` | warning | error: `'union <anonymous>' has no member named 'nope'` |
| 6 | `Color c = RED;` then `ID(c).x;` | warning, "expected identifier or '{'" | error: `'.x' needs a struct or union, but the operand has type 'enum <anonymous>' (spec 4.1)` |
| 7 | `Small s = LOW;` then `ID(s).x;` | warning | the same error as row 6 |
| 8 | `struct Config cfg = {};` then `int w = ID(cfg.size).w + ID(cfg).depth;` | warning at `.w` | nothing |
| 9 | `ID(cfg.size).nope;` | warning | error: `'struct <anonymous>' has no member named 'nope'` |
| 10 | `typedef struct { int x; } Local;`, `Local l = {};`, then `ID(l).nope;` | warning | the same error as row 9 |
| 11 | `struct { int q; } loose = {};` then `ID(loose).nope;` | warning | the same error as row 9 |
| 12 | `c_pair cp = {};` then `ID(cp).nope;` | error naming `c_pair` | unchanged: C header typedefs already worked |
| 13 | `struct holder h = {};` then `ID(h.in).v;` | warning, "declaration of anonymous struct must be a definition" | unchanged: a C record with neither tag nor typedef is a known gap (`## Non-Goals`) |

`main` ends with `return a + w;`, `first_a` with `va_end(args);` and `return p.a + *wrong;`. Row 13's warning is `Cove cannot tell the type of this operand, so '.v' is printed as written: libclang reports "declaration of anonymous struct must be a definition" for this call of 'ID' with stand-ins for its arguments (spec 2.4)`.

Also, not pinned by a test (manual): `tests/run/c_macros` prints its `expected.txt` and `cove emit` gives no warning for it (step 5).

---

## Verification

Run every build and test under the project's guarded-run rules, heavy ones under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`.

- `make` builds `build/debug_checked/cove`; `make lint` passes for the changed sources.
- The new test: in `tests/diagnostics/anonymous_tag_macro_calls`, `../../../build/debug_checked/cove emit main.cove -d <scratch dir> 2>&1 | grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' | diff - expected.txt` prints nothing, and so does the same command with `--cflag --target=aarch64-linux-gnu` and with `--cflag --target=riscv64-linux-gnu` after `main.cove`.
- The reported case: `build/debug_checked/cove emit tests/run/c_macros/main.cove -d <scratch dir> 2>&1 | grep -c warning` prints `0`; `build/debug_checked/cove run <the STRICT_C flags of tests/run.sh> tests/run/c_macros/main.cove | diff - tests/run/c_macros/expected.txt` prints nothing.
- No other diagnostic changes: `make test` passes, so every other `tests/diagnostics/*/expected.txt` and `tests/errors/*/expect` still matches.
- Size: `git diff feature/typed-macro-calls -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` is at most 22, and `git diff feature/typed-macro-calls -- src | grep '^+' | grep -vc '^+++'`, every added line, at most 40. `git diff --stat feature/typed-macro-calls -- tests` adds at most 80 lines.

---

## Documentation Impact

- [docs/spec/2-modules.md:122](docs/spec/2-modules.md#L122), the bullet "Any other call is an expression of the type C gives it": after the sentence that ends "stand for themselves.", add: "An argument's type may be a struct, union or enum without a tag: with `typedef struct { int a; int b; } Pair;` and `va_list ap`, `va_arg(ap, Pair)` is a `Pair`, so `va_arg(ap, Pair).a` reads its member." A fragment, no whole-file block.
- [ARCHITECTURE.md](ARCHITECTURE.md), item 4 (`grep -n "a Cove enum with its fixed type (\`add_cove_tags\`" ARCHITECTURE.md`): after "a Cove enum with its fixed type", add "and defines a struct, union or enum without a tag wherever it is held, as `typedef struct { … } main__Pair;`, under its C spelling (`TagInfo::c_spelling`, which `TypeTable::tag_for_definition` sets): the C name of the file-scope typedef that declares it as itself, as the generated C names it (`TagDecl::typedef_sym`, set by `collect_decl`), else `__cove_anonymous_<n>`, a name only questions use; an enum with its underlying type and one enumerator, and none where Cove cannot tell that type".
- [.agents/ssot/macro-calls.md](.agents/ssot/macro-calls.md):
    - Under Decisions, after the "Typed calls" paragraph: "Stand-ins for tags without a name (user decision, 2026-12-16, "Plan a fix"): a macro call whose argument has a struct, union or enum without a tag, as `va_arg(args, Pair)` with `typedef struct { int a; int b; } Pair;`, gets the type C gives it, not a warning that Cove cannot tell. Its means are plan choices (`plans/implemented/anonymous-struct-stand-ins.md`)."
    - Under Plan choices, after the line that starts "A value question writes": "A Cove tag without a name has the C spelling of the file-scope typedef that declares it as itself, `main__Pair`, as the generated C names it, else `__cove_anonymous_<n>`, which only questions use (`TagInfo::c_spelling`, set by `TypeTable::tag_for_definition` from `TagDecl::typedef_sym`); C cannot declare such a tag, so a question defines it wherever it is held, `typedef struct { … } main__Pair;`, an enum as `typedef enum : <underlying> { __cove_enumerator_<k> } main__Color;`. Not chosen: a question-only name for every tag without a name, which would leave libclang's reasons naming `__cove_anonymous_<n>` where the generated C says `main__Pair`, and a name per question, which `HeaderReader::tag_of` could not match by `c_type_spelling`."
    - Under Known gaps: "A C record with neither a tag nor a typedef, as the type of a header struct's member `struct { int v; } in;`, is spelled `struct <anonymous>` in a question, so a call with an argument of that type has a type Cove cannot tell, with libclang's reason \"declaration of anonymous struct must be a definition\"; spelling it as C can, by `typeof` of the member or variable that has it, would need that path recorded where the headers are read (plan anonymous-struct-stand-ins)." And: "An enum without a tag whose underlying type Cove cannot tell is left out of a question, so a call with an argument of its type has a type Cove cannot tell, with libclang's \"unknown type name\" as the reason, where a named one is declared without a fixed type and gives libclang's incomplete-type error (plan anonymous-struct-stand-ins)."

The tour, `docs/from-c.md`, `docs/rationale/` and the README do not describe stand-ins, so they do not change. Every prose edit follows [WRITING.md](WRITING.md).

---

## Potential Challenges

- **Field order in a question.** A tag without a name is defined at its first meeting, after the tags its fields hold by value, through the same recursion and `MacroQuestion::defined` list as a named struct; the list stops a tag that reaches itself through a pointer from being defined twice.
- **`fields_of` returns null** for a tag whose fields are still being built; such a tag gets no definition, its name stays undeclared, and the call has a type Cove cannot tell, as a named struct gets today.
- **The macro answer cache.** Questions change text, so their digests change and `cove-c-macros.cache` answers for the old text are never read again; nothing to migrate.
- **libclang's reasons name the C spelling.** A warning for a call C rejects for another reason may now quote `main__Pair` or `__cove_anonymous_<n>`, as it quotes `struct main__Config` for a named struct today.

---

## Critical Files

- [src/sema/check_macros.cpp](src/sema/check_macros.cpp) — `add_cove_tags`, `question_argument`, `macro_call_type`.
- [src/sema/c_headers.cpp:2192](src/sema/c_headers.cpp#L2192) — `tag_of`, which maps an answer's record back to the question's Cove tag by `c_type_spelling`; and `register_tag` (line 2281), the `c_spelling` precedent.
- [src/sema/types.cpp:1213](src/sema/types.cpp#L1213) — `spelled`, `tag_spelling` and `c_type_spelling`.
- [src/sema/collect.cpp:289](src/sema/collect.cpp#L289) — `collect_decl` and `collect_tag_alias`.
- [src/backend/c_printer.cpp:718](src/backend/c_printer.cpp#L718) — `decl_name`, how the generated C names the typedef.
- [plans/implemented/typed-macro-calls.md](plans/implemented/typed-macro-calls.md) — the plan that added `c_spelling` and the test layout this plan follows.
- [tests/diagnostics/macro_calls](tests/diagnostics/macro_calls) — the diagnostics test this plan's test is shaped after.

---

## Non-Goals

- **Messages keep `struct <anonymous>`.** Naming a Cove tag without a name by its typedef in messages and hover, as a C header's is (`div_t`), would change other diagnostics; it is a separate decision.
- **C records with neither a tag nor a typedef** stay a type Cove cannot tell, with libclang's reason (row 13), recorded as a known gap with the restructuring that would close it.
- **An enum without a tag whose underlying type Cove cannot tell** stays a type Cove cannot tell, recorded as a known gap. No test pins it: every enum value tried in planning was one Cove evaluates.
- **The index's own search for the typedef that names a struct** ([src/sema/index.cpp:909](src/sema/index.cpp#L909)), which also covers block-scope typedefs, is not rewritten to read `typedef_sym`.

---

## Notes

[^seen]: Checked with the `feature/typed-macro-calls` build: `cove emit tests/run/c_macros/main.cove` prints `main.cove:50:24: warning: Cove cannot tell the type of this operand, so only the C compiler checks its conversion to 'struct <anonymous>': libclang reports "declaration of anonymous struct must be a definition" for this call of 'va_arg' with stand-ins for its arguments (spec 2.4)`. The question declares `struct <anonymous>;`, which clang reads as `struct` followed by no name and no body. A typedef of an anonymous union gives the same with "union", and one of an anonymous enum gives "expected identifier or '{'", from `enum <anonymous> : unsigned int;`. The same build also fails for a member of anonymous struct type (`ID(cfg.size).w`), a block-scope typedef and a local `struct { int q; } loose;`. A call on a named struct that holds such a member, as `ID(cfg).depth`, is typed today only because libclang recovers from the broken line before the value probe.

[^c-typedefs]: A C header's record without a tag is named by its typedef when the headers are read (`anonymous_c_tag`), so `spelled` writes `div_t`, which the header declares. With `div_t d = div(7, 2);`, `ID(d).rem` gives no warning on the `feature/typed-macro-calls` build. Only a C record with neither a tag nor a typedef is affected, which `## Non-Goals` leaves out.

[^libclang-spelling]: Checked with `c-index-test -test-print-type` of LLVM 20 on the question text this plan writes: the record of `typedef struct { … } main__Pair;` has type spelling `main__Pair`, the enum of `typedef enum : unsigned int { … } main__Color;` has `main__Color`, and `clang -std=c23 -fsyntax-only` accepts a `va_arg(…, __cove_arg_1)` with `typedef main__Pair __cove_arg_1;`. `tag_of`'s comment says the same of header records: "a typedef-named one `div_t`".

[^block-scope]: A block-scope typedef's name is printed as written inside its function, but a question defines tags at file scope, where that name could clash with a header's: `typedef struct { int x; } Vec;` in a function of a module whose header declares `Vec` would turn into a redefinition error and a wrong "cannot tell". A question-only name cannot clash. The file-scope typedef's C name is mangled (`main__Pair`), and a C file that declares it is already reported by the C-name check (`check_c_names`).

[^reach]: The other users of `spelled` and `c_type_spelling` are: generic copies and instances (`src/backend/instances.cpp`), which take only type arguments `unusable_type_argument` accepts, and it refuses every Cove tag without a symbol ("it is a struct declared without a tag or at block scope"); impl symbols for pointer and built-in types (`type_symbol`, `src/sema/collect_impls.cpp:57`), and `impl Pair`, `impl PairPtr` and `impl Pair *` are all errors today; `three_way_text`, which spells only types that satisfy `ops::Ord` as C does, scalars; and the C-name check's `standing_declaration`, itself a question, which also writes a valid declaration of such a typedef after this change.

[^order]: `grep -rn "tag_for_definition" src` lists `types.cpp`, `types.h`, `check.cpp` and `check_type.cpp`; the enum deciding pass that calls `lower_tag` first (`decide_enum_types`, `src/sema/check_constant.cpp:794`) belongs to the type checker too. Setting the spelling when the tag is made, not when the typedef is first lowered, matters because an anonymous enum's `TagInfo` is made by that pass before any typedef is lowered.

[^enumerator]: With a fixed underlying type, C23 6.7.3.3 gives the enum that type whatever its constants are, so the constants a question writes do not change any answer. Writing the real enumerators would need their C names and values; a Cove enumerator's C name, as `main__RED`, is not used by any macro of a header, which cannot see Cove names.

[^untold-enum]: Blocking the call with the enum's own reason, as an argument of unknown type is blocked (`question_argument`), would give a clearer warning but finds the enum only through pointers and arrays, not as a member of a struct held by value. Leaving the definition out covers every place the enum is held, and matches what a named enum without a known underlying type gets.

---

## Implementation Notes

- Step 6's check that the test fails without the fix was made with the build of `main` (2cab877a) before any change, not by commenting out the `c_spelling` assignment: that build gave the "Before" column, a `Cove cannot tell the type of this operand` warning on rows 1 and 3 to 11 and 13 and the `c_pair` error of row 12. Row 2 gave no warning there, where the plan expected one; after the fix every row is as the table says, under the host's flags and `--target=aarch64-linux-gnu` and `riscv64-linux-gnu`.
- The test writes `Color` and `Small` with each enumerator on a line of its own, by the conventions' layout (every block on lines of its own); the rows' lines are as the plan gives them.
- Audit round 1, finding 1: the C-name check (`Checker::check_c_name`) asked with `question.declarations` only, so after this change, which writes a tag without a name into `question.definitions` alone, its question named `main__Pair` undeclared: a header's `typedef int main__Pair;` clashing with Cove's `typedef struct { … } Pair;` was silent, and a clash of a variable of such a type gave libclang's "unknown type name" as its reason. The plan's [^reach] took `standing_declaration` for covered. Invariant restored: every question `add_cove_tags` feeds writes both its declarations and its definitions, before the text that uses them; the C-name check now writes the definitions after its `#undef` of the name, as the standing declaration itself, since a typedef's definition spells that name. The other readers of `MacroQuestion` (`macro_call_type`, `expansion_type`) already wrote both. Pinned by two cases in `tests/diagnostics/c_name_clashes` (`tagless.h`) and, for the object-like macro path through `expansion_local_type`, a `PV.nope` row in the new test.
- Size: 24 added lines of code under `src/`, 45 in all, against a budget of 22 and 40: the audit's fix changes one line of `check_c_names.cpp` and its doc comment, and corrects the comment of `MacroQuestion::declarations`. Tests add 105 lines against a budget of 80: the enums' layout, the `PV` row and the C-name check's two cases. User decision 2026-12-17: the overruns are accepted.
- The audit's final round (round 3) found that a question whose definition of a tag without a name is invalid C, as for `typedef struct { Me *next; int v; } Me;`, which names its own typedef inside its body, now gives a false error, `'struct <anonymous>' has no member named 'v'` for `ID(s).v`, where main warned that it cannot tell the type and the C compiler then reported `unknown type name 'main__Me'`: libclang spells the invalid record `struct (unnamed at …)`, so `HeaderReader::tag_of` cannot match it to the Cove tag and makes a C tag without members. The same would reach a struct without a name holding an enum without a name whose underlying type Cove cannot tell. User decision 2026-12-17: such code is valid Cove (spec 2.3: forward declarations are never needed), so the bug is the lowering, not the question: the generated `typedef struct { main__Me *next; int v; } main__Me;` is invalid C, and the backend's order of definitions counts pointers, which makes `typedef struct { B *b; } A; typedef struct { A *a; } B;` the older false error "type definitions contain each other by value". Both are to be lowered correctly in a plan of their own, self-referential-tagless-types, not in this branch; the false error of the question goes once that lowering gives libclang valid C. Recorded as known gaps in `.agents/ssot/generated-c.md` and `.agents/ssot/macro-calls.md`. Pending user review: the decision does not reach the enum case above, a struct without a name holding an enum without a name whose underlying type Cove cannot tell, which that lowering would not change — chose to leave it open here, with no gap line of its own, as no one has decided it.
