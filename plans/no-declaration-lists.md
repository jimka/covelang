---
touches-shared: [src/parse/parser_internal.h, src/parse/parse_decl.cpp, src/parse/parse_stmt.cpp, src/parse/ast.h, src/backend/c_printer.cpp, src/backend/c_printer.h, src/backend/emit_c.h, docs/spec.md, docs/tour.md, CLAUDE.md]
---

# No Declaration Lists — Implementation Plan

## Overview

Cove stops accepting C declaration lists: a declaration has at most one declarator. A *declarator* is the part of a declaration that names one thing, such as `*p` or `a[3]` in `int *p, a[3];`. A *declaration list* is several comma-separated declarators sharing one set of specifiers. The rule covers file and block scope, the declaration in the first clause of a `for`, typedefs, function declarations, and struct and union members, bit-fields included. Parameter lists, enumerator lists, initializer lists, attribute lists, `_Generic` associations and the comma operator are not declaration lists and stay. This is a decision the user made, and it departs from C23 on purpose.

The change lives in the parser. Every declaration with declarators goes through `Parser::parse_declarators` ([src/parse/parse_decl.cpp:367](src/parse/parse_decl.cpp#L367)), which loops on `,`. It becomes `Parser::parse_one_declarator`, which parses one declarator and fails at a following `,` with a message that names the next declarator. A new `DeclContext::ForInit` lets the message for a `for` clause say "before the loop". No later stage changes: `DeclGroup::decls` simply never holds more than one entry from now on.

The spec gains section 7.3 "One declarator per declaration" and a row in the 7.1 table; "Lowering" moves to 7.4. Existing tests, spec, tour and CLAUDE.md examples that use lists are rewritten. Nine new tests pin the error.

---

## Architecture Decisions

### Reject the list in the parser, at the `,`, like declarators after a struct body

The parser rejects the `,` that would start a second declarator, with a fatal error at that `,`. This mirrors `Parser::finish_named_tag_definition` ([src/parse/parse_decl.cpp:346](src/parse/parse_decl.cpp#L346)), which rejects `struct A { … } a;` (spec 7.2) at the offending token, quotes the name the user should move, and cites the spec section. The test layout mirrors that rule's test, [tests/errors/struct_declarators](tests/errors/struct_declarators/main.cove): a one-line `main.cove` and an `expect` file holding the message.[^parser-not-sema]

### One seam for the comma after a declarator

`parse_one_declarator` is the only place a declaration sees a `,` after its declarator, and it hands that `,` to `reject_declarator_list(ctx)`. The planned follow-up, destructuring a multi-value call with `int n, Error e = f();`, replaces that one call for the contexts it supports. Nothing else in the parser needs to know about the `,`.[^follow-up-seam]

### `DeclGroup` keeps its `decls` vector

`DeclGroup::decls` stays a `std::vector<Decl *>`. Only its doc comment changes, to say it holds at most one declarator. Consumers that loop over it, `parse_trait_function` ([src/parse/parse_decl.cpp:527](src/parse/parse_decl.cpp#L527)) and `group_text` ([src/backend/c_printer.cpp:418](src/backend/c_printer.cpp#L418)), keep working unchanged and are left alone.[^keep-vector]

### A `ForInit` declaration context

`parse_for` passes the new `DeclContext::ForInit` instead of `DeclContext::Block` ([src/parse/parse_stmt.cpp:152](src/parse/parse_stmt.cpp#L152)). It behaves exactly like `Block` everywhere except the error hint. `check_specifiers_allowed` treats it like `Block`; `record_function_body` already rejects function definitions in every context other than `TopLevel` and `Impl`.[^for-init-context]

### The message names the next declarator

The message has a fixed prefix, `a declaration declares only one name in Cove (spec 7.3)`, followed by a hint. The hint quotes the name the next declarator declares, found by `name_after_comma()`: starting at the token after the `,`, skip `*`, `(` and qualifier keywords (`const`, `volatile`, `restrict`, `_Atomic`); if the token reached is an identifier, that is the name. Otherwise the hint uses a generic phrase.[^quote-name]

| Context | Source | Hint after `; ` |
|---|---|---|
| any but `ForInit` | `int a, b;` | `declare 'b' in a separate declaration` |
| any but `ForInit` | `typedef int A, *B;` | `declare 'B' in a separate declaration` |
| any but `ForInit` | `unsigned ready : 1, : 3;` (unnamed bit-field) | `declare each name in a separate declaration` |
| `ForInit` | `for (int i = 0, j = 3; …)` | `declare 'j' before the loop` |
| `ForInit` | `for (int i = 0, *p = 0; …)` | `declare 'p' before the loop` |
| `ForInit` | no identifier found | `declare the other names before the loop` |

The error location is the `,`. For `    int a = 1, b = 2;` that is column 14.

### Imported C headers and preprocessor lines are not affected

The rule applies only to declarations the Cove parser reads. `import c "h"` becomes `#include "h"` today and the frontend never reads the header; when headers are read through libclang, Clang parses them as C. Preprocessor lines are one `TokenKind::Directive` token each and pass through unread (`Parser::parse_directive`, [src/parse/parse_decl.cpp:291](src/parse/parse_decl.cpp#L291)), so a `#define` whose body holds a list is untouched. `#line` directives are only emitted by the backend, never parsed. The spec states the header and macro cases in 7.3.

### Spec placement: new 7.3, Lowering becomes 7.4

The rule goes in a new spec section 7.3, next to 7.2, the other "valid C rejected" rule, plus a row in the 7.1 table. "Lowering" moves from 7.3 to 7.4, and the four places that cite it as 7.3 are updated.[^spec-placement]

---

## Internal Structure

Replacement for `parse_declarators` in `src/parse/parse_decl.cpp`, plus the two helpers. `qualifier_bit` is the existing free function at [src/parse/parse_decl.cpp:208](src/parse/parse_decl.cpp#L208), in the same file's anonymous namespace.

```cpp
/**
 * Parse the one declarator of a declaration and its terminating `;`, or its function body.
 *
 * Cove has no declaration lists (spec 7.3), so a `,` after the declarator is an error. That `,` is the one place a
 * declaration could continue past its declarator.
 */
void Parser::parse_one_declarator(DeclGroup *group, DeclContext ctx) {
    Decl *decl = parse_init_declarator(group, ctx);
    group->decls.push_back(decl);

    if (decl->has_body) {
        return;
    }

    if (at(",")) {
        reject_declarator_list(ctx);
    }

    expect(";", "after declaration");
}

/**
 * Reject the `,` at the cursor, which would start a second declarator (spec 7.3).
 *
 * @param ctx - where the declaration appears; in the first clause of a `for`, the hint says to declare the other
 * names before the loop, since the clause holds only one declaration.
 */
void Parser::reject_declarator_list(DeclContext ctx) const {
    std::string name = name_after_comma();
    bool in_for = ctx == DeclContext::ForInit;
    std::string what = !name.empty() ? "'" + name + "'" : in_for ? "the other names" : "each name";
    std::string where = in_for ? " before the loop" : " in a separate declaration";

    fail_here("a declaration declares only one name in Cove (spec 7.3); declare " + what + where);
}

/** The name declared by the declarator after the `,` at the cursor, or empty if there is none to quote. */
std::string Parser::name_after_comma() const {
    size_t ahead = 1;

    while (at("*", ahead) || at("(", ahead) || qualifier_bit(peek(ahead)) != 0) {
        ahead++;
    }

    return at_identifier(ahead) ? std::string(peek(ahead).text) : "";
}
```

Declarations in `src/parse/parser_internal.h`, replacing line 124 (`void parse_declarators(DeclGroup *group, DeclContext ctx);`):

```cpp
    void parse_one_declarator(DeclGroup *group, DeclContext ctx);
    [[noreturn]] void reject_declarator_list(DeclContext ctx) const;
    std::string name_after_comma() const;
```

New enumerator in `enum class DeclContext` ([src/parse/parser_internal.h:16](src/parse/parser_internal.h#L16)), directly after `Block,`:

```cpp
    /** The declaration in the first clause of a `for` (C23 6.8.5.3). */
    ForInit,
```

---

## Ordered Implementation Steps

1. **Add the new tests** (they fail until step 5). Create each directory under `tests/` with the files below. Each `expect` file holds one line, ending in a newline.

   | Directory | `main.cove` | `expect` / `expected.txt` |
   |---|---|---|
   | `errors/declaration_list` | `int a, b;` | `a declaration declares only one name in Cove (spec 7.3); declare 'b' in a separate declaration` |
   | `errors/declaration_list_typedef` | `typedef int A, *B;` | `… declare 'B' in a separate declaration` |
   | `errors/declaration_list_function` | `int f(void), g(void);` | `… declare 'g' in a separate declaration` |
   | `errors/declaration_list_member` | `struct Point { float x, y; }` | `… declare 'y' in a separate declaration` |
   | `errors/declaration_list_bitfield` | `struct Flags { unsigned ready : 1, : 3; }` | `… declare each name in a separate declaration` |
   | `errors/declaration_list_unnamed_struct` | `struct { int x; } a, b;` | `… declare 'b' in a separate declaration` |
   | `errors/declaration_list_for` | see below | `… declare 'j' before the loop` |
   | `errors/declaration_list_trait` | see below | `… declare 'perimeter' in a separate declaration` |
   | `diagnostics/declaration_list_location` | see below | see below |

   `…` stands for the full prefix `a declaration declares only one name in Cove (spec 7.3); `. Write the full message in each file.

   `errors/declaration_list_for/main.cove`:

   ```
   int main() {
       for (int i = 0, j = 3; i < j; i++) {
       }
       return 0;
   }
   ```

   `errors/declaration_list_trait/main.cove`:

   ```
   trait Shape {
       float area(), perimeter();
   }
   ```

   `diagnostics/declaration_list_location/main.cove` (no `flags` file):

   ```
   // One declarator per declaration (spec 7.3): the error points at the ',' after the first declarator.
   int main() {
       int a = 1, b = 2;
       return a + b;
   }
   ```

   `diagnostics/declaration_list_location/expected.txt`:

   ```
   main.cove:3:14: error: a declaration declares only one name in Cove (spec 7.3); declare 'b' in a separate declaration
   ```

   Check: `make test` reports these nine as `FAIL`.

2. **`src/parse/parser_internal.h`:** add `ForInit` to `DeclContext` and replace the `parse_declarators` declaration with the three declarations, both as shown in _Internal Structure_.

3. **`src/parse/parse_decl.cpp`:**
   1. Replace `Parser::parse_declarators` (lines 367–382) with the three functions in _Internal Structure_, in that order.
   2. In `Parser::parse_declaration`, change `parse_declarators(group, ctx);` (line 285) to `parse_one_declarator(group, ctx);`.
   3. In `Parser::record_function_body`, change the condition at line 426 from `!decl->group->decls.empty() || (decl->group->storage & STORAGE_TYPEDEF) != 0` to `(decl->group->storage & STORAGE_TYPEDEF) != 0`.[^dead-check]
   4. In `Parser::check_specifiers_allowed`, add `case DeclContext::ForInit:` directly after `case DeclContext::Block:` (line 650), so it shares that `break`.

   Check: `grep -rn 'parse_declarators' src` — expect zero matches.

4. **`src/parse/parse_stmt.cpp`:** in `Parser::parse_for`, change `parse_declaration(DeclContext::Block, force_type_name)` (line 152) to `parse_declaration(DeclContext::ForInit, force_type_name)`. Leave `parse_block_item` (line 20) on `DeclContext::Block`.

5. **`src/parse/ast.h`:** in the `DeclGroup` doc comment (line 284), change `One declaration: shared specifiers plus zero or more declarators.` to `One declaration: specifiers plus at most one declarator, since Cove has no declaration lists (spec 7.3).`

   Check: `make` builds (clang-tidy is part of the build), and the nine tests from step 1 pass. The old tests that use lists now fail; step 6 fixes them.

6. **Rewrite existing tests that use lists.** Each is an exact replacement. Keep one-line struct definitions on one line, so the line and column numbers in `tests/diagnostics/compose_initializers/expected.txt` do not move.

   | File | Line | Before | After |
   |---|---|---|---|
   | `tests/errors/compose_index_mixing/main.cove` | 1 | `struct Shape { float x, y; }` | `struct Shape { float x; float y; }` |
   | `tests/diagnostics/compose_initializers/main.cove` | 2 | `struct Shape { float x, y; }` | `struct Shape { float x; float y; }` |
   | `tests/run/compose_index_designators/main.cove` | 4 | `struct Shape { float x, y; }` | `struct Shape { float x; float y; }` |
   | `tests/run/compose_rules/shapes.cove` | 4 | `struct Shape { float x, y; }` | `struct Shape { float x; float y; }` |
   | `tests/run/auto_deref/main.cove` | 4 | `struct Vec2 { float x, y; }` | `struct Vec2 { float x; float y; }` |
   | `tests/run/methods/geo.cove` | 4 | same `Vec2` line | same replacement |
   | `tests/run/shapes/geo.cove` | 5 | same `Vec2` line | same replacement |
   | `tests/run/tour/geo.cove` | 5 | same `Vec2` line | same replacement |
   | `tests/run/traits/geo.cove` | 2 | same `Vec2` line | same replacement |
   | `tests/run/composition/geo.cove` | 4 | same `Vec2` line | same replacement |
   | `tests/run/traits/geo.cove` | 14 | `struct Rect   { Vec2 pos; float w, h; }` | `struct Rect   { Vec2 pos; float w; float h; }` |
   | `tests/run/composition/geo.cove` | 22 | `struct Rect   { compose Body body; float w, h; }` | `struct Rect   { compose Body body; float w; float h; }` |
   | `tests/run/tour/geo.cove` | 48 | same `compose Body` line | same replacement |
   | `tests/run/cycle/b.cove` | 3 | `struct Point { int x, y; }` | `struct Point { int x; int y; }` |
   | `tests/run/compose_anonymous_typedef/main.cove` | 4 | `typedef struct { int x, y; } Point;` | `typedef struct { int x; int y; } Point;` |
   | `tests/run/c_core/main.cove` | 34 | same `typedef struct` line | same replacement |
   | `tests/run/c_core/main.cove` | 134 | `    struct Pair { Local a, b; }` | `    struct Pair { Local a; Local b; }` |
   | `tests/run/local_types/main.cove` | 12 | `    struct Pair { int a, b; };` | `    struct Pair { int a; int b; };` |

   Multi-line rewrites (each "after" line keeps the original 4-space indent, and the declarations keep their order, because each initializer refers to the one before):

   - `tests/run/c_core/main.cove` line 88: `Node c3 = { 3, nullptr }, c2 = { 2, &c3 }, c1 = { 1, &c2 };` becomes three lines `Node c3 = { 3, nullptr };`, `Node c2 = { 2, &c3 };`, `Node c1 = { 1, &c2 };`.
   - `tests/run/c_core/main.cove` line 102: `int total = 0, i = 0;` becomes `int total = 0;` and `int i = 0;`.
   - `tests/run/c_core/main.cove` line 106: `for (int j = 0, k = 10; j < k; j += 3, k--) {` becomes `int j;`, `int k;` and `for (j = 0, k = 10; j < k; j += 3, k--) {`.[^c-core-for]
   - `tests/run/auto_deref/main.cove` line 21: `Node c = { 3, nullptr }, b = { 2, &c }, a = { 1, &b };` becomes `Node c = { 3, nullptr };`, `Node b = { 2, &c };`, `Node a = { 1, &b };`.

   Check: `make test` — expect `111 passed, 0 failed` (102 existing plus 9 new).

7. **`docs/spec.md`** (line numbers are from before this step's edits):
   1. Line 33 (section 2 example): `struct Point { float x, y; }` → `struct Point { float x; float y; }`.
   2. Line 209 (section 5 example): `struct Shape { float x, y; }` → `struct Shape { float x; float y; }`.
   3. Section 7.1 table: insert this row directly after the 7.2 row (line 307):

      ```
      | One declarator per declaration (7.3) | `int a, b;`, `float x, y;` members and `for (int i = 0, j = n; …)` must be split into one declaration per name |
      ```

   4. Section 7.2: line 318 `struct Point { float x, y; }` → `struct Point { float x; float y; }`; in the bullet at line 324, `struct { int x, y; } origin;` → `struct { int x; int y; } origin;`.
   5. Change the heading `### 7.3 Lowering` (line 327) to `### 7.4 Lowering`, and insert this new section directly before it:

      ````
      ### 7.3 One declarator per declaration

      A declaration declares at most one name. C's declaration lists, where several comma-separated declarators share one set of specifiers, are an error.

      ```
      int a, b;                          // error
      int a;
      int b;

      struct Point { float x; float y; }   // not float x, y;
      ```

      - The rule applies wherever C allows a declaration list: file and block scope, the first clause of a `for`, typedefs (`typedef int A, *B;`), function declarations (`int f(void), g(void);`), and struct and union members, bit-fields included.
      - In a `for` loop, declare the second variable before the loop: `for (int i = 0, j = n; …)` becomes `int j = n;` followed by `for (int i = 0; …)`. The comma operator is not affected, so `for (i = 0, j = n; i < j; i++, j--)` still works.
      - Lists that are not declaration lists stay: parameter lists, enumerator lists, initializer lists, attribute lists and `_Generic` associations.
      - Declarations in imported C headers are C and keep their lists (2.4). Macro bodies are C too: a `#define` whose expansion holds a declaration list is not checked.
      - One name per declaration keeps a declaration's type in one place. In C, `int *a, b;` declares a pointer and an `int`.
      ````

   Check: `grep -n 'x, y\|w, h' docs/spec.md` — expect only the new 7.1 row and the new section's `// not float x, y;` comment.

8. **`docs/tour.md`:**
   1. Line 50: `struct Vec2 { float x, y; }` → `struct Vec2 { float x; float y; }`.
   2. Line 59: append to the paragraph `Note that `struct Vec2 { … }` needs no trailing semicolon, and the type is usable as plain `Vec2` with no typedef.` the sentence `Each declaration declares one name, so the fields are `float x; float y;` rather than C's `float x, y;`.`
   3. Line 156: `struct Rect   { Vec2 pos; float w, h; }` → `struct Rect   { Vec2 pos; float w; float h; }`.
   4. Line 227: `struct Rect   { compose Body body; float w, h; }` → `struct Rect   { compose Body body; float w; float h; }`.
   5. Line 301 (Porting C code): change `` `struct A { … } a;` declarations, identifiers containing `__` `` to `` `struct A { … } a;` declarations, declarations of several names at once (`int a, b;`), identifiers containing `__` ``.
   6. Cheat sheet: insert the row `` | `int a, b;` | `int a; int b;` | `` directly after the `` | `struct Vec2 { … };` | `struct Vec2 { … }` | `` row (line 348).

   Check: `grep -n 'x, y;\|w, h;' docs/tour.md` — expect only the line 59 sentence.

9. **`CLAUDE.md`:**
   1. Architecture item 2 (Parser, line 17): append `A declaration has at most one declarator: `Parser::parse_one_declarator` rejects a `,` after it (spec 7.3).`
   2. Decisions already made: insert after the "Struct/union/enum/impl/trait definitions end at `}`" bullet (line 31):

      ```
      - One declarator per declaration: C declaration lists (`int a, b;`, `float x, y;` members, `for (int i = 0, j = n; …)`, `typedef int A, *B;`) are rejected at the `,` (spec 7.3). Parameter, enumerator and initializer lists are unaffected. The `,` after a declarator is kept free for destructuring multiple return values (`int n, Error e = f();`), planned separately.
      ```

   3. Line 33: `(spec 3.4 step 6, 7.3)` → `(spec 3.4 step 6, 7.4)`.

10. **Renumber the remaining Lowering citations** from `spec 7.3` to `spec 7.4`: `src/backend/c_printer.cpp` line 156, `src/backend/c_printer.h` line 23, `src/backend/emit_c.h` line 14.

    Check: `grep -rn 'spec 7\.3' src CLAUDE.md` — expect matches only in `src/parse/parse_decl.cpp` (the new functions) and `src/parse/ast.h` (the `DeclGroup` comment), plus the two new CLAUDE.md lines.

11. Final check: `make && make test` — expect `111 passed, 0 failed`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parse_stmt.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/emit_c.h` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Create | `tests/errors/declaration_list/main.cove`, `expect` |
| Create | `tests/errors/declaration_list_typedef/main.cove`, `expect` |
| Create | `tests/errors/declaration_list_function/main.cove`, `expect` |
| Create | `tests/errors/declaration_list_member/main.cove`, `expect` |
| Create | `tests/errors/declaration_list_bitfield/main.cove`, `expect` |
| Create | `tests/errors/declaration_list_unnamed_struct/main.cove`, `expect` |
| Create | `tests/errors/declaration_list_for/main.cove`, `expect` |
| Create | `tests/errors/declaration_list_trait/main.cove`, `expect` |
| Create | `tests/diagnostics/declaration_list_location/main.cove`, `expected.txt` |
| Modify | `tests/errors/compose_index_mixing/main.cove` |
| Modify | `tests/diagnostics/compose_initializers/main.cove` |
| Modify | `tests/run/auto_deref/main.cove` |
| Modify | `tests/run/c_core/main.cove` |
| Modify | `tests/run/compose_anonymous_typedef/main.cove` |
| Modify | `tests/run/compose_index_designators/main.cove` |
| Modify | `tests/run/compose_rules/shapes.cove` |
| Modify | `tests/run/composition/geo.cove` |
| Modify | `tests/run/cycle/b.cove` |
| Modify | `tests/run/local_types/main.cove` |
| Modify | `tests/run/methods/geo.cove` |
| Modify | `tests/run/shapes/geo.cove` |
| Modify | `tests/run/tour/geo.cove` |
| Modify | `tests/run/traits/geo.cove` |

---

## Expected Behaviour

All rejected cases are fatal parse errors at the `,` with the prefix `a declaration declares only one name in Cove (spec 7.3); `. The cases marked with a test name are automated (step 1); the rest follow from the same code path and can be spot-checked with `cove emit`.

Rejected:

| Source | Hint | Test |
|---|---|---|
| `int a, b;` at file scope | `declare 'b' in a separate declaration` | `errors/declaration_list` |
| `int a = 1, b = 2;` in a block | `declare 'b' …`, at column 14 of `    int a = 1, b = 2;` | `diagnostics/declaration_list_location` |
| `typedef int A, *B;` | `declare 'B' …` | `errors/declaration_list_typedef` |
| `int f(void), g(void);` | `declare 'g' …` | `errors/declaration_list_function` |
| `struct Point { float x, y; }` | `declare 'y' …` | `errors/declaration_list_member` |
| `struct Flags { unsigned ready : 1, : 3; }` | `declare each name in a separate declaration` | `errors/declaration_list_bitfield` |
| `struct { int x; } a, b;` | `declare 'b' …` | `errors/declaration_list_unnamed_struct` |
| `for (int i = 0, j = 3; i < j; i++)` | `declare 'j' before the loop` | `errors/declaration_list_for` |
| `float area(), perimeter();` in a trait | `declare 'perimeter' …` | `errors/declaration_list_trait` |
| `for (int i = 0, *p = 0; …)` | `declare 'p' before the loop` | spot check |
| `extern int a, b;`, `static int a, b;` | `declare 'b' …` | spot check |
| `int (*fp)(int, int), x;` | `declare 'x' …` (the `,` inside the parameter list is not the error) | spot check |
| `struct S { struct { int a, b; } inner; }` | `declare 'b' …` (nested unnamed struct member) | spot check |
| `int a, f(void) { return 0; }` | `declare 'f' …` (rejected at the `,`, before the body) | spot check |

Accepted, unchanged (covered by the existing run tests once step 6 is done):

- Parameter lists: `int f(int a, int b);`, `static Vec2 new(float x, float y) { … }` in an impl.
- Enumerator lists: `enum Color { RED, GREEN, BLUE }`.
- Initializer lists and designators: `Point p = { .x = 1, .y = 2 };`, `int a[] = { 1, 2 };`.
- The comma operator in `for` clauses: `for (j = 0, k = 10; j < k; j += 3, k--)` (`tests/run/c_core`).
- Declarations with no declarator: `struct Fwd;`, an anonymous member `union { int raw; char bytes[4]; };`, `unsigned : 0;`.
- `typedef struct { int x; int y; } Point;` and `struct { int x; int y; } origin;`.
- `compose S a, b;` keeps its own compose error, `a compose member declares one field by value, as in 'compose T name;' (spec 5.1)` (`tests/errors/compose_one_field`), because `parse_compose_member` does not go through `parse_one_declarator`.
- A `#define` line whose body holds `int a, b` is passed through unread.

---

## Verification

- `make` — builds `build/debug_checked/cove` with clang-tidy as an error gate.
- `make test` — `111 passed, 0 failed`.
- `grep -rn 'parse_declarators' src` — zero matches.
- `grep -rn 'spec 7\.3' src` — only `src/parse/parse_decl.cpp` and `src/parse/ast.h`.
- `grep -n 'x, y\|w, h' docs/spec.md docs/tour.md` — only the new spec 7.1 row, the spec 7.3 comment and the tour line 59 sentence.
- Spot-check the rejected cases marked "spot check" above with `build/debug_checked/cove emit <file>.cove -d /tmp/out`.

---

## Documentation Impact

- `docs/spec.md`: new section 7.3, a 7.1 table row, rewritten examples in sections 2, 5 and 7.2, and Lowering renumbered to 7.4 (step 7).
- `docs/tour.md`: rewritten examples, one sentence in section 2, the porting bullet in section 7 and a cheat-sheet row (step 8). The tour's struct definitions mirror `tests/run/tour/geo.cove` and `tests/run/traits/geo.cove`, which step 6 changes the same way.
- `CLAUDE.md`: parser architecture note, a "Decisions already made" bullet and the 7.4 citation (step 9).
- `README.md` has no declaration lists and does not change.
- `NOTES.md` in the main tree is untracked and is not edited by this plan; see _Non-Goals_.

---

## Potential Challenges

- **Diagnostics with fixed columns:** `tests/diagnostics/compose_initializers/expected.txt` pins lines 15–20. Keep the line 2 rewrite on one line so nothing below it moves.
- **Declaration order in split initializers:** `Node c2 = { 2, &c3 };` needs `c3` declared first. Split in the original left-to-right order.
- **The `[[noreturn]]` helper:** `reject_declarator_list` ends in `fail_here`, which is `[[noreturn]]`. Mark the declaration `[[noreturn]]` as shown so clang-tidy and the compiler see that `parse_one_declarator` does not fall through to `expect(";")` after it.

---

## Critical Files

- [src/parse/parse_decl.cpp:346](src/parse/parse_decl.cpp#L346) — `finish_named_tag_definition`, the precedent for rejecting valid C at the offending token with a targeted message.
- [src/parse/parse_decl.cpp:262](src/parse/parse_decl.cpp#L262) — `parse_declaration`, the single entry point for declarations in every context.
- [src/parse/parse_decl.cpp:384](src/parse/parse_decl.cpp#L384) — `parse_init_declarator`, which `parse_one_declarator` calls once.
- [src/parse/parser_internal.h:16](src/parse/parser_internal.h#L16) — `DeclContext` and the `Parser` member declarations.
- [src/parse/parse_stmt.cpp:143](src/parse/parse_stmt.cpp#L143) — `parse_for`.
- [tests/errors/struct_declarators](tests/errors/struct_declarators/main.cove) — the precedent test layout.
- [tests/run.sh](tests/run.sh) — how `errors/` (`expect` substring) and `diagnostics/` (`expected.txt`, exact lines) tests are run.
- [docs/spec.md:301](docs/spec.md#L301) — section 7.1 and 7.2, the precedent spec wording.

---

## Non-Goals

- **Destructuring multiple return values** (`int n, Error e = f();`). That is the planned follow-up; this plan only frees the `,` and leaves one seam for it (`reject_declarator_list`).
- **Changing `DeclGroup::decls` to a single pointer.** Not needed for the rule; see the decision above.
- **Simplifying `parse_trait_function` and `group_text`,** which loop over `decls` and keep working with one entry.
- **Checking storage classes in a `for` declaration** (C23 allows only `auto` and `register` there). `ForInit` behaves like `Block`, as the `for` clause did before.
- **Editing `NOTES.md`.** It is the user's untracked working file in the main tree; the user can add the decision to its "Settled" list.
- **Rewriting historical plans** in `plans/implemented/`, which describe the code as it was.

---

## Notes

[^parser-not-sema]: The parser is the only stage that sees the `,`; after parsing, a list is just a `DeclGroup` with several `decls`, and a later check would have to rediscover where the comma was to point at it. Parse errors in this parser are all fatal (`Parser::fail` throws `FatalError`), so the rule is fatal too, like the 7.2 rule. The `__` rule in `Lexer::check_identifier` ([src/lex/lexer.cpp:298](src/lex/lexer.cpp#L298)) is the other "valid C rejected" precedent; it is non-fatal only because the lexer can keep going after a bad identifier, which does not apply to a parser that would have to guess how to recover from the comma.

[^follow-up-seam]: At the call to `reject_declarator_list`, the first declarator is fully parsed: `group->decls` holds it, `parse_init_declarator` has already called `declare` for its name, and its initializer, if any, is in `Decl::init`. The cursor is on the `,`. The destructuring follow-up gets exactly the state it needs to decide whether what follows is a second declaration with its own specifiers. Its multi-value form needs a different type per name, which one `DeclGroup` (one `base`) cannot express, so the follow-up will choose its own AST shape rather than reuse `decls`.

[^keep-vector]: Turning `decls` into a single `Decl *` would touch the collector, resolver, checker and printer for no change in behaviour, and the destructuring follow-up may want its own representation anyway. The vector costs nothing and keeps the change to the parser. The `DeclGroup` comment records the new rule so readers do not assume several entries.

[^for-init-context]: `DeclContext` already models "where a declaration appears", and its doc comment says so, so a `for` clause is a natural member. The alternative, a `bool in_for` parameter threaded through `parse_declaration` and `parse_one_declarator`, adds a parameter to every caller for one message. The only `switch` over `DeclContext` is in `check_specifiers_allowed`, and the only other context tests (`ctx == DeclContext::Member`, `ctx != DeclContext::Impl && ctx != DeclContext::Trait`, `ctx != DeclContext::TopLevel && ctx != DeclContext::Impl`) all treat `ForInit` the same as `Block`. A `for` clause cannot be split into two declarations, so "in a separate declaration" would be wrong advice there.

[^quote-name]: The 7.2 precedent quotes the name the user should move (`declare 'a' in a separate declaration`). The next declarator can start with `*`, a `(` for a nested declarator such as `(*fp)(int)`, or qualifiers after a `*` (`* const p`), so the scan skips those. It does not parse the declarator, because parsing could itself fail with a less helpful message. A bit-field with no name (`: 3`) or malformed input reaches no identifier, so the hint falls back to a generic phrase. This design was prototyped in a scratch copy of the compiler: with the tests from step 1 and the rewrites from step 6, the checked build passed clang-tidy and `make test` reported 111 passed, 0 failed.

[^spec-placement]: Section 7 is where the spec lists every place valid C is rejected, and 7.1 says its table is complete, so the rule needs a row there. A full subsection gives the rule's scope, the `for` idiom and the header and macro cases room, as 7.2 does for its rule. Putting it after Lowering would avoid renumbering, but would separate the two "rejected C" rules with an unrelated section; the renumbering costs four comment edits. The historical plans in `plans/implemented/` also cite "7.3" for Lowering and are left as they are.

[^dead-check]: `record_function_body` used `!decl->group->decls.empty()` to reject `int a, f(void) { … }`, a function body after another declarator. `parse_one_declarator` pushes the declarator only after `parse_init_declarator` returns, and is the only caller, so `decls` is always empty there now; the `,` before `f` is rejected first. The typedef half (`typedef int f(void) { … }`) still applies and stays.

[^c-core-for]: The original loop exercised a two-declarator `for` declaration plus the comma operator in the third clause. The rewrite keeps the comma operator in both the first and third clauses, which is the porting idiom spec 7.3 recommends and something no other test covers. A single-declarator `for` declaration is still covered elsewhere, for example by `for (int i = 0; i < 3; i++)` in `tests/run/tour/main.cove`. The loop's output is unchanged: `j` and `k` take the same values.
