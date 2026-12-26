---
depends-on: [smaller-tree-records]
---

# Expression Extents — Implementation Plan

## Overview

An expression records one place, its operator's for `a + b`, and not where it begins or ends. So extract variable matches a selection by a rule of its own and refuses some whole expressions, and the error for an array length cannot quote its operand. This plan records both ends in the parser, and then removes five smaller duplications around the tree:

1. Every `Expr` has its **extent**, `begin` and `end`.
2. One function lists the **children** of an expression.
3. A **declaration group** holds one declaration or none, as Cove's grammar has it, not a list.
4. The `?:`s that **wait for a target** are one list, not two.
5. The parser records the **words in attributes**, which unused imports finds today with a scanner of its own.
6. A check for a **missing C reader**, which is always there, goes.

The work is in `src/parse/`, `src/sema/` and `src/backend/`. Only the results listed below change.

**Size budget (hard), `src/`:** at most **190** added lines, and at least **70** more removed than added. All lines count: code, comments, blank lines and lines with only a brace. If a limit is missed, stop and report.

| Step | Net lines, about |
|---|---|
| 1, 2 Extents | −38 |
| 3 Children | −3 |
| 4 Declaration groups | −10 |
| 5 Waiting `?:` | −13 |
| 6 Attribute words | −10 |
| 7 C reader | 0 |

The memory and CPU limits of [smaller-tree-records](smaller-tree-records.md) hold for this plan too: `sizeof(Expr)` at most 384 with the 8 bytes of the extent, 245,000 KB, and no more CPU time than its tip.

Line numbers are those of `feature/import-bindings` at e61b23ff. Two plans are merged before this one, so find each place by its symbol.

---

## Wrong or Missing Results Today

Each row was run with the release build of the base.

| # | Program | Today | After |
|---|---|---|---|
| 1 | extract `sizeof(int)`, `alignof(long)`, `(P){}` or `id<int>` in a statement | `Select a whole expression of a statement.` | extracted |
| 2 | extract the whole of `"%" PRId64 "\n"` | `An array would become a pointer in a variable.` | the same, now matched as one expression |
| 3 | `int a[s.n + 1];` with a variable `s` | `this operand keeps this array's length from being a constant, …` | `'s.n' keeps this array's length …` |
| 4 | `int f(int a = ((int[]){nope})[0]);` | `'nope' is not declared`, and a second, false error that the default is no constant | the first error only |

---

## Architecture Decisions

### The parser records the extent

`Expr` gets `uint32_t begin` and `end`, byte offsets in the module's file: of the first token, and after the last one. Parentheses belong to the extent of the `Paren`, not to that of the expression in it.

| Source | Node | Extent |
|---|---|---|
| `(n + 1) * 2` | `Binary` `*` | `(n + 1) * 2` |
| | `Paren` | `(n + 1)` |
| | `Binary` `+` | `n + 1` |
| `p?.next.name` | `Chain`, and the last `Member` | `p?.next.name` |
| `v[1:3]` | `Index` | `v[1:3]` |
| `F()`, an empty argument of a macro | `MacroTokens` | empty: `begin == end` |

One helper of the parser, `finish`, sets both, so no place computes an end by itself. The precedent is `CDoc::end`, which the parser sets from the last token it read ([parse_decl.cpp:399](../src/parse/parse_decl.cpp#L399)).

### A node that the checker makes has no extent

`Expr::made` tells such a node today, as the call `x.as_str()` made of `x`. It stands nowhere in the source, so its `begin` and `end` stay 0. The one reader of extents that can meet it, the search for a selection, looks through it at its operands, as it does now. A node that the checker changes in place, as `x[a:b]` into a call, keeps its extent.

### The rule that changes, and its readers

*An expression has one place and no end.* Three places work around this rule:

| Reader | Today | After |
|---|---|---|
| `find_selected`, `span`, `last_operand` ([extract.cpp:114](../src/sema/extract.cpp#L114)) | lexes the function and compares first and last operands | compares two offsets |
| `check_array_length` ([check_constant.cpp:487](../src/sema/check_constant.cpp#L487)) | quotes a name or a call | quotes the source text |
| the header comment of `extract.cpp` | explains the workaround | goes |

`span`, `last_operand` and the struct `Span` are removed.

### One list of children

`for_children(expr, f)` in `ast.h` calls `f` with each expression directly in `expr`: `cond`, `lhs`, `rhs`, `args`, and those of its initializer. It takes `for_initializer` along from `extract.cpp`. Three walks use it:

| Walk | Today |
|---|---|
| `operands` ([extract.cpp:88](../src/sema/extract.cpp#L88)), with its ten uses | the full list |
| `effect_of` ([index.cpp:2214](../src/sema/index.cpp#L2214)) | the full list, with a walk of initializers of its own |
| `holds_undeclared` ([check_expr.cpp:972](../src/sema/check_expr.cpp#L972)) | forgets initializers: row 4 |

`collect_expr_deps` in `emit_c.cpp` keeps its own walk. Its order decides the order of the structs in the generated C, and it also needs the indexes in designators, which are no children here.

### A group has one declaration or none

Cove's grammar allows one declarator per declaration, so `DeclGroup::decls` never holds two.[^one-decl] It becomes `Decl *decl`, null for none.

### One list of waiting `?:`

`Place::literal_beside_str` and `Place::slice_conditionals` become `Place::waiting_conditionals`. A helper, `has_slice_branch`, tells which rule settles an entry. A `?:` with both a string literal beside a `Str` and a slice branch cannot exist, as neither a literal nor a `Str` is a slice.

The errors of one statement then come in the order of the source. Today those for literals come first, so the order changes for a statement that has one of each kind.

### The parser records the words in attributes

`parse_attribute` already finds the arguments of an attribute. It adds their token range to `Module::attribute_arguments`. The precedent is `Module::type_words` ([src/program.h:168](../src/program.h#L168)). The names of a doc statement, `[[doc(memcpy)]];`, do not go through `parse_attribute`; `Ast::c_docs` has them.

The index's scanner `words()` ([index.cpp:580](../src/sema/index.cpp#L580)) stays. It also labels attributes after a syntax error, which the parser never reaches.

---

## Internal API

[src/parse/ast.h](../src/parse/ast.h):

```cpp
struct Expr {
    /** Parser: the offsets of its first token and of the end of its last (Parser::finish); 0 for a `made` node. */
    uint32_t begin = 0;
    uint32_t end = 0;
};

struct DeclGroup {
    /** What it declares; null for a tag alone, `struct S { … };`, and for no declaration. */
    Decl *decl = nullptr;
};

/** Call f with each expression of an initializer, through its brace lists; designators are left out. */
template <typename F> void for_initializer(const Initializer *init, F &&f);

/** Call f with each expression directly in `expr`: its condition, operands, arguments and initializer's. */
template <typename F> void for_children(const Expr &expr, F &&f);
```

`src/parse/parser_internal.h`:

```cpp
/** Set the extent of `expr`, whose last token was just read: from its own place or its first operand's. */
Expr *finish(Expr *expr) const;
```

```cpp
Expr *Parser::finish(Expr *expr) const {
    const Expr *first = expr->cond != nullptr && expr->kind == ExprKind::Conditional ? expr->cond : expr->lhs;
    expr->begin = first != nullptr ? std::min(expr->loc.offset, first->begin) : expr->loc.offset;
    expr->end = std::max<uint32_t>(expr->begin, previous_end());

    return expr;
}
```

`previous_end()` exists: the offset after the last token read. An `Index` has a `cond` too, the `b` of `x[a:b]`, which is why the kind is asked.

[src/program.h](../src/program.h), beside `type_words`:

```cpp
/** The arguments of each attribute, as ranges of indexes in `tokens`: C text that nothing resolves. */
std::vector<std::pair<size_t, size_t>> attribute_arguments;
```

---

## Ordered Implementation Steps

Build with `make PROFILE=release`. Keep the compiler of the branch below for the comparison. One commit per step.

1. **Record the extents.** Add the fields and `finish`. In [parse_expr.cpp](../src/parse/parse_expr.cpp), each function that makes an `Expr` returns `finish(node)`, called when its last token is read:

   | Function | Where |
   |---|---|
   | `parse_expression`, `parse_binary` | in the loop: `expr = finish(comma)`, `lhs = finish(binary)` |
   | `parse_assignment`, `parse_conditional`, `parse_coalesce`, `parse_cast`, `parse_unary`, `parse_sizeof` (3), `parse_alignof` | at `return` |
   | `parse_compound_literal` | before `parse_postfix_tail(finish(literal))` |
   | `parse_postfix_tail` | the four `expr = …`: index, call, member, post-increment |
   | `end_chain` | at `return`; `_pos` is after the chain there |
   | `parse_call_argument`, `parse_macro_argument` (2) | at `return` |
   | `parse_argument_name` | the empty value |
   | `parse_primary` | paren, literal, name, and the empty operand |
   | `parse_number`, `parse_self` | at `return` |
   | `parse_string` | each piece after its `advance()`, and the whole |

   - An empty node, as an argument not typed yet, stands before a token that is not read. Its last token read ends before `begin`, and `finish` gives it an empty extent.
   - The `static_assert` of the plan below already allows the 384 bytes.
   - **Check against the tip:** if step 6 of `macro-declared-names` was carried out, `parse_macro_loop` makes nodes too.
   - Check: `grep -c 'make<Expr>' src/parse/parse_expr.cpp` equals the number of `finish(` calls in it. A temporary assertion in `resolve_expr` that `begin <= loc.offset && begin <= end` and that each child is inside its parent holds for `make test ONLY='run/*'`; remove it again.

2. **Read the extents.**
   1. In [extract.cpp](../src/sema/extract.cpp), `find_selected` takes `begin` and `end`. It returns when something is found, or when the node is not `made` and `[begin, end)` is not inside its extent. It has found the node when both offsets are equal and the node is not `made`. The outermost comes first, as today.
   2. `write_variable` (322) passes the selection on. Remove `Span`, `span`, `last_operand`, and the part of the header comment on how a selection is matched. `NONE` stays, as extract function reads it (388-416).
   3. `check_array_length` quotes `text.substr(e->begin, e->end - e->begin)` for whatever operand `length_operand` gives.
   4. Add the rows of Expected Behaviour to `tests/project/test_extract.sh`, and the array lengths there to `tests/diagnostics/variable_length_arrays`.
   - Check: `make test ONLY='project/test_extract diagnostics/variable_length_arrays'`.

3. **Children.** Move `for_initializer` to `ast.h` and add `for_children`, in the order `cond`, `lhs`, `rhs`, `args`, initializer.
   1. `operands`: the edge of a child is `Unevaluated` as today; else `Macro` for each child but `lhs` of a macro call; else `Later` for `lhs` or `rhs` by the two flags; else `Plain`.
   2. `effect_of`: for `lhs`, 0 in a macro call, else with `addressed` as today. Remove `initializer_effect`.
   3. `holds_undeclared` visits all children. Add row 4 of the first table to `tests/diagnostics/default_arguments`.
   - Check: `grep -rn 'initializer_effect' src` finds nothing.

4. **Declaration groups.** Replace `decls` by `decl` in its about 80 places:

   | Form | Becomes |
   |---|---|
   | `for (Decl *decl : group->decls) { … }` | `if (Decl *decl = group->decl; decl != nullptr) { … }` |
   | the same with `continue` in it | the condition turned around, as in `parser.cpp:58`, `check_impl.cpp:299` |
   | `group.decls.empty() ? nullptr : group.decls.front()` | `group.decl` |
   | `group.decls.empty()`, `group.decls.front()` | `group.decl == nullptr`, `group.decl` |

   - Take care of these: `check_impl.cpp` 275-325 (a `continue` or `break` that belonged to the loop over declarations), `fixes.cpp:1007` (a view that joins the lists; use a loop), `emit_c.cpp:1454` (two `all_of`), `c_printer.cpp:1530` (a loop with separators), `resolve.cpp:461` (an empty vector for a directive).
   - Local variables named `decl` in those places may clash with nothing else, but look for shadowing, which the build reports.
   - Check: `grep -rnE '(\.|->)decls\b' src` finds nothing.

5. **Waiting `?:`.** In [check_internal.h](../src/sema/check_internal.h) (498-501, 584-591) and [check_expr.cpp](../src/sema/check_expr.cpp):
   1. `conditional_type` (1525) adds a `?:` once, for either reason.
   2. `settle_conditionals` moves to `check_expr.cpp` and replaces `report_literals_beside_str` and `settle_slice_conditionals`. It takes the list, collects the inner `?:`s that a slice conversion settles with the outer one, and goes through it in order: with a slice branch, what `settle_slice_conditionals` does; else the error for a literal, if the `?:` still has an unknown type.
   3. `convert_to_item` (2032) erases from one list. `end_slice_wait` (2184) ends only the wait of a `?:` with a slice branch: it tests `has_slice_branch` before it erases. A `?:` with a literal must stay in the list, or its error is lost.
   4. `check_constant.cpp` (929-930) keeps one list aside, not two.
   - Check: `make test ONLY='diagnostics/* errors/*'`. `tests/diagnostics/conditional_branch_types` has the messages.

6. **Attribute words.**
   1. `parse_attribute` ([parser.cpp:1193](../src/parse/parser.cpp#L1193)) appends `{pieces->front().begin, pieces->back().end}`.
   2. `attribute_words` ([unused_imports.cpp:415](../src/sema/unused_imports.cpp#L415)) calls `c_text` with each identifier token in those ranges, and with the name, and the member if there is one, of each entry of `_module.ast.c_docs`.
   - Add no undo for a trial parse (`parses_as`): it reads the same tokens again, and the words are a set.
   - Check: `make test ONLY='*/unused_imports*'`.

7. **C reader.** In `assign_untold_roles` ([resolve.cpp:1871](../src/sema/resolve.cpp#L1871)) remove `_program.c_reader == nullptr ||`. It is the last such test, and [src/program.h](../src/program.h) says that the reader is always set.
   - Check: `grep -rn 'c_reader [!=]= nullptr' src` finds nothing.

8. **Documents,** as listed under Documentation Impact.

9. **Compare and measure,** as Verification says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/`: `ast.h`, `ast.cpp`, `parser.cpp`, `parser_internal.h`, `parse_expr.cpp`, `parse_decl.cpp`, `parse_stmt.cpp` |
| Modify | `src/program.h` |
| Modify | `src/sema/`: `check.cpp`, `check_constant.cpp`, `check_copies.cpp`, `check_expr.cpp`, `check_impl.cpp`, `check_inline.cpp`, `check_internal.h`, `check_results.cpp`, `check_type.cpp`, `collect.cpp`, `collect_impls.cpp`, `extract.cpp`, `fixes.cpp`, `impls.cpp`, `index.cpp`, `resolve.cpp`, `unused_imports.cpp` |
| Modify | `src/backend/`: `c_printer.cpp`, `c_statements.cpp`, `emit_c.cpp` |
| Modify | `tests/project/test_extract.sh` and its fixture; `main.cove` and `expected.txt` of `tests/diagnostics/variable_length_arrays` and `tests/diagnostics/default_arguments` |
| Modify | `ARCHITECTURE.md`, `docs/editors/limits.md`, `.agents/ssot/supported-c.md`, `.agents/ssot/editor-refactoring.md`, `.agents/ssot/default-arguments.md` |

---

## Expected Behaviour

Extract variable, all by `tests/project/test_extract.sh`:

| Selection | Result |
|---|---|
| `sizeof(int)`, `alignof(long)` | extracted |
| `(P){}` | extracted |
| `id<int>` without a call | extracted, or refused for its type, but not as "no whole expression" |
| `"%" PRId64 "\n"` | `An array would become a pointer in a variable.` |
| `id<int>(n)`, `(n + 1)`, `n++`, `a[0]`, `g((n + 1))` | as today |
| `(name)` where the parentheses are the call's, `("a", name)`, `name ==`, `== name` | `Select a whole expression of a statement.`, as today |
| `n + 1` in `2 * n + 1` | refused, as today, since it is no expression there[^sub] |
| a type's or a designator's expression, `int a[n + 1]` | refused, as today |

Other results:

| Program | Result |
|---|---|
| array length `s.n + 1` | the error quotes `s.n` |
| `v[0] * 2` | `v[0]` |
| `(k, 2)` | `k, 2` |
| `k++` | `k++` |
| `k`, `g()` | as today: `k`, `g()` |
| `int f(int a = ((int[]){nope})[0]);` | one error, `'nope' is not declared` |
| a statement with a slice `?:` error, then a literal `?:` error | both, in the order of the source |
| `[[gnu::cleanup(f)]]` or `[[doc(memcpy)]];` as the only use of an import | the import is used, as today |

---

## Verification

1. **Same output but for the named changes.** As in [smaller-tree-records](smaller-tree-records.md), with both compilers: `emit` on `tests/run`, `check` on `tests/errors` and `tests/diagnostics`, `check --tests --index` on `tests/std` and `tests/project/fixture`, `fmt` on `lib/std`. Allowed differences: the quoted array length operands, the removed second error of a default, and the order of `?:` errors. List each in the report.
2. **Extract:** ask both compilers for a `variable` at the extent of every expression of `tests/project/fixture`'s functions. An answer may change only from `Select a whole expression of a statement.` to another one.
3. **Targeted tests:** `make test ONLY='run/* errors/* diagnostics/* project/*'`, which has `test_vscode`, as extract and index output is touched.
4. **Memory and CPU** as in the plan below, against its tip.
5. **Size:** `git diff --numstat feature/smaller-tree-records -- src`, added and removed summed. The sum over both plans must be below zero.

---

## Documentation Impact

| Place | Change |
|---|---|
| `.agents/ssot/supported-c.md`, line 53, "quotes no text, 'this operand'" | closed: remove the entry |
| `.agents/ssot/editor-refactoring.md`, line 108, "`last_operand` cannot match" | narrowed: only an expression in a type or a designator is refused |
| the same file, line 55, "no end place recorded in the parser" | corrected: a selection is matched by the extent the parser records |
| `.agents/ssot/default-arguments.md`, line 24, on `holds_undeclared` | says that it looks at initializers too |
| `docs/editors/limits.md`, line 18 | the list of refused expressions is cut to a type's and a designator's |
| `ARCHITECTURE.md`, parser, checker and driver paragraphs | `Expr::begin` and `end`; `DeclGroup::decl`; the one list of `?:`; the text on `last_operand` and `span` goes |

The spec does not change.

---

## Potential Challenges

- **An operand quoted over several lines.** The source text of a length may hold a line break or a comment. This is rare in an array length, and the text is exact, so it is printed as it is.
- **`>>` that closes two lists.** `finish` runs after the token is read. No expression ends at its first half, as only a type argument list ends there.
- **A `made` node with written operands.** The search must go into it whatever its extent is. The refused selection `(name)` in `test_extract.sh` checks the reverse.

---

## Critical Files

- [src/parse/parse_expr.cpp](../src/parse/parse_expr.cpp)
- [src/sema/extract.cpp](../src/sema/extract.cpp)
- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp), 1525-1600, 2032-2060, 2184-2205
- [src/parse/parse_decl.cpp](../src/parse/parse_decl.cpp), `parse_c_doc`, the precedent for an end offset
- [src/sema/unused_imports.cpp](../src/sema/unused_imports.cpp)
- [tests/project/test_extract.sh](../tests/project/test_extract.sh)

---

## Non-Goals

- **A kind of its own for `x[a:b]`.** Only seven places test `op == ":"`. A new kind would add a case to about ten walks and tests that treat both as subscripts.
- **`judge_conversion` that returns its reason.** It has two readers, saves no lines, and one single reason would change which errors a conversion reports.
- **One list of the forms a function is printed in.** No disagreement between the places was found, and no form was added since the report. It waits for the next form.
- **`Expr::close`.** It stays: an unfinished call, `f(a, b;`, has an end but no `)`.
- **Extents for statements and types.** Nothing asks for them.

---

## Notes

[^one-decl]: Of the 9,925 groups in std's tests, 9,490 have one declaration and 435 none. The parser appends to the
    list in two places, [parse_decl.cpp:438](../src/parse/parse_decl.cpp#L438) and 1438, once per group.

[^sub]: `2 * n + 1` is `(2 * n) + 1`, so `n + 1` is the text of no expression.

---

## Implementation Notes

- **Base.** `macro-declared-names` was set aside, so `parse_macro_loop` and its mark fall away. Size and output are compared with `feature/smaller-tree-records`.
- **The limit of added lines is passed, pending review.** `src/` gains 291 lines and loses 365, 74 net, against at most 190 added and at least 70 net. The plan counted 80 places of `decls`, but not that each changed line is also an added one: step 4 alone adds 124. With `smaller-tree-records`, which adds 104 net, `src/` is 30 lines larger, so the sum over both plans is not below zero.
- **Reached.** `Expr` 384 bytes; the warm `cove check --tests` on std's tests 239,456 KB from 238,356, which is the 8 bytes per node, and 0.46 s of CPU time against 0.47 (medians of 11).
- **A made operand of an array length.** In `int a[name == "n"]` the checker has replaced `name` by the call `name.as_str()`, which has no extent, so quoting it would print nothing. `check_array_length` looks through a made node to the operand it is made of, as the search for a selection does, and quotes `name`.
- **An empty selection.** An empty argument of a macro has an empty extent, so `write_variable` asks for `begin < end`; else a cursor in `F()` would select it.
- **`(P){}` before `.x`** is refused as used in place, as every object of a `.`; the test extracts it as an argument.
- **One kind of refusal changed that the plan did not name.** The old search ignored type arguments and types, so `twice` in `twice<f4>(v)` counted as a whole expression. It is refused now as no whole expression. The other changes found by asking for 3,600 selections in four test programs all go from that refusal to an exact one, or to an extraction, such as `line[1:]`. A type given to a clang builtin or a macro, as `const long` in `__builtin_types_compatible_p(int, const long)`, is a `TypeArg` node with an extent, so `find_selected` leaves it out: the base took a one-word type for an expression (audit, advisory).
- **The literal's error in `settle_conditionals`** is asked by `literal_beside_str`, not by the unknown type of the `?:`: an outer `?:` whose inner slice conversion failed has an unknown type too, but no literal.
- **`[[gnu::cleanup(f)]]` is an error in Cove,** so `tests/diagnostics/attribute_word_imports` uses `[[gnu::malloc(f, 1)]]`.
- **Simplified on the way:** `parse_sizeof` makes one node instead of three, and four tests of a group's kind beside a test for a declaration went, as only a declaration's group has one.
