---
depends-on: [spelling-suggestions]
---

# Mistyped Pointer Declaration — Implementation Plan

## Overview

In a function body, `Ndoe *node = nodes;` with a misspelled type reads as the product of `Ndoe` and `node`. Cove then reports both names as undeclared values. The type gets no suggestion, and the correctly written `node` gets a wrong one, `nodes`, at the declaration and at each later use. The same happens with `FILE *file = nullptr;` where `FILE` is only not imported.

The fix is in the parser, [src/parse/parser.cpp:829](../src/parse/parser.cpp#L829), `Parser::at_declaration_start`. It reads such a statement as the declaration it is. All later stages then do what they already do for `Ndoe node = nodes[0];`: one error, `'Ndoe' is not a declared type (spec 2.4)`, with its suggestion and import fixes, and a declared `node` whose unknown type reports nothing more.

**Size budget (hard), added lines in `src/`:** **40 code lines**, **60 with comments and blank lines**. A changed line counts as one added.

---

## Architecture Decisions

### The parser decides, not the reporter

`at_declaration_start` already sets `force_type_name` for `Ndoe node`, which no expression can be, and for `Grid<Row> d` when nothing declares any of the three names. Function bodies are parsed after every module's declarations are collected, so `Parser::is_undeclared` ([src/parse/parser.cpp:917](../src/parse/parser.cpp#L917)) can say there whether anything declares a name. The new rule is one more case of the same decision.[^reporter]

### When a statement is a declaration

`T` is a name, `m::name` or `Name<…>` at the start of a block item, of a `for`'s first clause or of an element of a destructuring declaration. When nothing declares `T`, and a pointer declarator follows it, the item is a declaration if one of these holds:

1. `=` follows the declarator. C cannot assign to a product or to the result of a call, so no expression has this form.
2. `;` or `,` follows the declarator, and nothing declares the declared name either. Read as an expression, such a statement would multiply two unknown names and drop the result.

A pointer declarator is `*`, more `*`, `(` and qualifiers, a name, then array sizes and parameter lists; or `(*name)(`, a pointer to a function that returns `T`. A name directly followed by `(` is none, as in `cuont * area(n);`.

After a qualifier or a storage class, `const Ndoe *node` or `static Ndoe node`, no multiplication is possible. There, an unknown name followed by a name, `*` or `<` is always the type.

| Statement; `nodes`, `count` and `n2` are declared | Read as | Error |
|---|---|---|
| `Ndoe *node = nodes;`, `Ndoe **node = …;`, `Ndoe *node[4] = {};` | declaration | `'Ndoe' is not a declared type` |
| `Ndoe *node;`, `Ndoe **node;`, `Ndoe *node[4];` | declaration | the same |
| `Ndoe *(*make)(int) = …;`, `Ndoe (*make)(int);` | declaration | the same |
| `for (Ndoe *node = nodes; …; …)` | declaration | the same |
| `Ndoe *count = nullptr;` in an inner block | declaration that hides `count` | the same |
| `Ndoe *node, int n = f();` | destructuring declaration | the same |
| `Ndoe *a, *b;` | declaration | the one for `Node *a, *b;`: one name per declaration (spec 7.3) |
| `const Ndoe *node = …;`, `static Ndoe *node;`, `const Ndoe node = …;` | declaration; before, a syntax error, `expected a type` | `'Ndoe' is not a declared type` |
| `Ndoe node = nodes[0];` | declaration, as before | the same |
| `cuont * n2;` | product | `'cuont' is not declared`, did you mean `count`? |
| `Ndoe *count;` in an inner block | product, as the line above | `'Ndoe' is not declared` |
| `count * n3;`, `x = cuont * n3;`, `cuont * n3 + 4;`, `cuont * area(n3);` | product | each unknown name `is not declared` |
| `const x = 5;` | syntax error, as before | `expected a type, found x` |

---

## Ordered Implementation Steps

1. `tests/diagnostics/undeclared_types/`: a program of the forms above, and rows in `tests/project/test_index.sh` beside the other spelling rows. See them fail.
2. `src/parse/parse_decl.cpp` and `src/parse/parser_internal.h`: split `Parser::declared_name_at(ahead)`, the offset of a declarator's name, off `name_after_comma`.
3. `src/parse/parser.cpp`: add `Parser::at_pointer_declarator(ahead)` and use it in `at_declaration_start`, whose keyword branch also sets `force_type_name`.
4. Update the documents below.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/parser.cpp`, `src/parse/parse_decl.cpp`, `src/parse/parser_internal.h` |
| Create | `tests/diagnostics/undeclared_types/main.cove`, `tests/diagnostics/undeclared_types/expected.txt` |
| Modify | `tests/project/test_index.sh` |
| Modify | `docs/spec/2-modules.md`, `ARCHITECTURE.md`, `.agents/ssot/diagnostics.md` |

## Expected Behaviour

The table above, plus:

- `node->x`, `*node`, `node[0].x`, `node->f()` and `other = node + 1` after a declaration of unknown type report nothing.
- `FILE *file = nullptr;` beside `files` keeps the note that names the modules declaring `FILE`, with their import fixes, and `file` is not reported.
- `Strng *p = &s;` suggests `Strang` where that struct exists.
- A program without errors gives the same output and the same generated C.

## Verification

- `make test ONLY='errors/* diagnostics/* run/* format/* project/test_index project/test_vscode project/test_check project/test_c_names docs/* site'`, and clang-tidy on the changed sources.
- Size: `git diff <start> -- src | grep '^+' | grep -v '^+++'`, with and without comment and blank lines.
- Time of `cove check` of a program without errors against the start point's build.

## Documentation Impact

Spec 2.4 states how such a statement is read. `ARCHITECTURE.md` describes it in the parser's paragraph. `.agents/ssot/diagnostics.md` loses the gap on the wrong suggestion, and its line on missing suggestions keeps only what is left.

## Non-Goals

- `Ndoe *count;` where `count` is declared: `cuont * n2;` has the same form, and nothing tells them apart. The error is exact for both, without a suggestion of a type.
- A cast `(Ndoe *)p` and a declaration in the condition of an `if`, which Cove does not have.
- A prototype in a body, `Ndoe *make(int x);`.

## Implementation Notes

The first audit found two ways in which the plan's rule took an expression for a declaration. Both were fixed in `Parser::at_pointer_declarator`, without adding lines.

- **A `*` on a later line.** The plan reads every `T *name =` as a declaration. A name without its `;`, `tota`, followed by the line `*out = total;`, then became a declaration of `out`, and the misspelled `tota` was not reported. A `*` on a later line than `T` now makes the statement a product, as before the branch. The rule restored: a token on a later line may start a new statement, which `expect_semicolon` reads by too. Only `at_declaration_start` calls the function.
- **Only a declarator's own form counts.** The plan let any array sizes and parameter lists follow the name, so `cuont * (n3);`, `cuont * n3[1](2);` and `foo(*zz)(3);` gave syntax errors. Parentheses directly around the name, a call after an index and, before `;` or `,`, parameters that do not start with a type now make the statement an expression. `cuont * n3[count + 1];` with both names undeclared still reads as an array's declaration, since it has that form.

`m::Pont *p` is tested in `test_index.sh`, not in `undeclared_types`, as an unknown module or module member stops the check before the other names are reported.

---

## Notes

[^reporter]: Dropping the findings in `src/sema/names.cpp` instead would leave `node` undeclared, so each later use would need the same exception, and the C type of `node` would be the product's.
