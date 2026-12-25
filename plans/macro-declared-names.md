---
depends-on: [silent-wrong-results, call-targets, shared-c-names, import-bindings]
---

# Names a Macro Call Declares — Implementation Plan

## Overview

A statement such as `DECLARE_INIT(n, 3);` declares what its expansion declares. Cove asks libclang, but reads only the variables and functions of the statement's own level. It also loses names where an argument holds a name that only Cove knows, since libclang then drops part of the statement.

After this plan the same question gives every name the call declares: variables, functions, typedefs, enumerators and tags, also those of inner blocks and of a loop's head, each with its scope. The statement after a loop macro, `FORI(i, n) { … }`, becomes the loop's body.

The work is in `src/sema/c_headers`, `src/parse/`, `src/sema/collect.cpp`, `src/sema/resolve.cpp` and `src/sema/check_macros.cpp`. Line numbers are those of `feature/call-targets` at 1c5d1d71. Two plans are merged before this one, so find each place by its symbol.

**Size budget (hard), `src/`:** at most **320** added lines, and at most **250** more added than removed. All lines count: code, comments, blank lines and lines with only a brace. If a limit is passed, stop and report.

| Step | Added, about |
|---|---|
| 1 What libclang tells | 120 |
| 2 The question | 45 |
| 3 Binding | 45 |
| 4 Tags | 35 |
| 5 Types that depend on arguments | 35 |
| 6 Loops | 40 |

**Step 6 is on hold.** A body after a loop macro is a new form of statement, which the user has not decided. Until then, leave out step 6 with its test row, documents and wording, keep today's error for `FORI(i, n) { … }`, record it as an open question in spec section 9, and hold the size to **280** added lines and **210** net.

Steps 4 and 6 can each be left out without changing the others.[^size]

---

## Wrong Results Today

Each row was run with the release build of the base. `helper` is a Cove function. `T.nm()` is a trait method that `int`, `long` and `char` implement.

| # | Macro | Program | Result |
|---|---|---|---|
| 1 | `#define FORI(i, n) for (int i = 0; i < (n); i++)` | `FORI(i, 3) { s += i; }` | `expected ';' after expression, found '{'` |
| 2 | `#define BLOCKUSE(t, e) do { int t = 4; sink(e); } while (0)` | `BLOCKUSE(t, t + 1);` | `'t' is not declared` |
| 3 | `#define PTRUSE(p, e) do { long p = 1; sink(e); } while (0)` | `int q; PTRUSE(q, q.nm());` | silent: the outer `int` is taken, and `int`'s method is called with a `long *` |
| 4 | `#define EV(n, a, v) enum n { a = 4 } v` | `EV(foo, A, v); v = A;` | `'A' is not declared` |
| 5 | the same | `EV(foo, hdr, v); int a[hdr];`, a header has `hdr = 9` | silent: Cove has `int[9]`, C has 4 elements |
| 6 | `#define TYDEF(n, T) typedef T n` | `TYDEF(num, long); num x;` | `'num' is not a declared type` |
| 7 | the same | the same, a header has `typedef char num;` | silent: `x` is a `char` to Cove |
| 8 | `#define TAGDEF(n) struct n { int x; }` | `TAGDEF(foo); struct foo f;` | `declaration declares nothing` |
| 9 | `#define TAGV(n, v, T) struct n { T x; } v` | `TAGV(pt, v, long); struct pt f = v; f.x.nm()`, a header has `struct pt { int x; }` | silent: the header's `pt` |
| 10 | the same | `TAGV(foo, v, int)` in one function, `TAGV(foo, v, long)` in the next | silent: the second `v` has the first's members |
| 11 | `#define ARRN(p, name) int arr[(p)], name = (p)` | `ARRN(helper(), k); k` | `'k' is not declared` |
| 12 | `#define DEF(n, v) int n = (int)(v)` | `DEF(n, sizeof n + helper());` | `'n' is not declared`; with an outer `n`, silent: the outer one |
| 13 | `#define TWICE(n, v) int a = (int)(v), n = (int)(v)` | `long n; { TWICE(n, n.nm()); }` | silent: C reads the outer `n` first and then the inner, Cove one of them |
| 14 | `#define DECL(T, n) T n` | `DECL(Node, x);`, `Node` a Cove struct | `'x' is not declared` |
| 15 | as 12 | `for (DEF(q, 0); q < 3; q++)` | `'DEF' expands to a statement, which has no value` |
| 16 | as 1 | `FORI(limit, m::limit)` | no error; the loop compares its variable with itself |

`int a[3]; long b = 5` and `int arr[(4)], name = (4)` in one call already work. Row 11 needs a length that names something only Cove knows.

---

## Architecture Decisions

### The question declares the names that only Cove knows

Clang drops a whole `for`, or the rest of a declaration, when an expression in it names something undeclared. So the question declares such names first, in a block around the call:

```c
typedef FORI(i, helper()) __cove_type__;
void __cove_declares__(void) {
#line 1 "<stand-ins>"
    struct __cove_untold__ i; struct __cove_untold__ helper;
#line 6 "<the question's file>"
    {
    FORI(i, helper());
    }
}
```

The struct is never defined, so each stand-in is an invalid declaration. Clang then takes each use as an expression of unknown type and keeps everything around it.[^stand-in] No type is guessed: `typeof(y)`, `sizeof y` as a length, and `y + 1` all come out as unknown. A name of a type gets `typedef struct __cove_untold__ Node;`.

Errors in the stand-in lines are not counted, as `read_answer` counts only those of the question's own file.

| Name in the arguments | Stand-in |
|---|---|
| a local or a parameter, also one that hides a header's name | value |
| a local typedef, a tag used as a type name, a type parameter | type |
| a Cove declaration of the file or an import | value or type |
| a name that neither Cove nor the C file knows | value |
| any other C name, or one that starts with `__` | none |

### Two questions exist already, and each gives what it can

No question is added.

| Question | Asked | Gives |
|---|---|---|
| the call as written (`CReader::macro_call`) | by the parser | names, kinds, scopes, uses in the arguments, and types that do not depend on Cove |
| the call with typed stand-ins (`Checker::macro_call_type`, `statement`) | by the checker | the types that do depend on Cove |

The checker's question holds `__cove_stmt__` already, and `read_answer` already reads its declarations. Nobody uses them today. Step 5 does.

### One list of declared names, each with its scope

`MacroAnswer::declares` keeps being the only list. It gains a scope:

| Scope | Example | Seen by the arguments | Seen after the call |
|---|---|---|---|
| `Block` | `n` of `DEF(n, 1);` | where C binds it | to the end of the block |
| `Body` | `i` of `FORI(i, 3)` | where C binds it | in the loop's body only |
| `Inner` | `t` of `BLOCKUSE(t, t)` | where C binds it | no |

An `Inner` name is kept only if the call's text has it as an identifier. Any other cannot matter to Cove.

The rule for `m::name` reads the same list, so it holds for all three scopes: `m::name` in a call that declares `name` is always an error.

### An argument that C reads in two ways has a type Cove cannot tell

Row 13: one `n` in the source stands for two variables. The answer marks such an occurrence. The resolver binds it to a name whose type is unknown, with this reason: `the expansion of 'TWICE' reads this 'n' as the one it declares and as the one outside it`. Only a use that needs the type warns.

### A name a macro declares is a C name

The precedent is `resolve_value_name` ([src/sema/resolve.cpp:1012](../src/sema/resolve.cpp#L1012)): a declared variable is a `CName` in `Module::c_locals`, and the path gets it as `c_decl`. Typedefs and enumerators take the same way. Their readers then work unchanged: the type of a C typedef, the value of a C constant, the printer and the index.

### A tag of a question belongs to that question

`HeaderReader::tag_of` finds a tag by its USR and place. Two questions have equal ones, which gives row 10. It also registers the tag as the one of its name in the whole program. A named tag that a function of a question defines gets the question's digest in its key and is always a distinct tag.[^tag-key]

### A loop macro is a `for` whose first clause is the call

`FORI(i, 3) body` becomes a `StmtKind::For` with the call as `init`, no condition and no increment. All readers that treat a `for` as a loop or a scope stay as they are: `break` and `continue` with `defer`, the index's block, the `loop` rules of extraction. Only the parser, the resolver's `Body` names and the printer know the difference.[^loop]

Whether a call is a loop's head comes from libclang: in `FORI(i, 3);` the empty statement of the question's own `;` is the body of a `for` or `while` of the expansion. A macro that ends in `if (…)` alone is not one, and `;` or a body after it is as today.

---

## Internal API

[src/sema/c_headers.h](../src/sema/c_headers.h), in `MacroAnswer`:

```cpp
/** Where a name a call declares is seen: to the end of the block, in the loop's body after the call, or only inside. */
enum class MacroScope : uint8_t { Block, Body, Inner };

struct Declared {
    std::string name;
    CName c;                         // its type, kind, constant and enum_type; for a tag only the type, that of the tag
    bool tag = false;                // `struct name`, `union name` or `enum name`
    MacroScope scope = MacroScope::Block;
    std::vector<uint16_t> uses{};    // as today
    std::vector<uint16_t> mixed{};   // occurrences C binds to it in one place of the expansion and not in another
};

/** The call is a loop's head: the statement after it is the body (spec 2.4). */
bool loop = false;
```

```cpp
/** `names` holds the identifiers of the call to declare first, each with whether it names a type; null at file scope. */
const MacroAnswer &macro_call(const Module &module, const std::string &text, const std::map<std::string, bool> *names);
```

[src/parse/parser.h](../src/parse/parser.h): `TypeOracle::macro_call` gets a last parameter `const std::map<std::string, bool> *locals`: the call's identifiers that a block declares, and whether each is a type; null outside a function's body.

[src/parse/ast.h](../src/parse/ast.h), in `Stmt`:

```cpp
/** Parsing: the first clause of a `for` that is a loop macro's call; the `for` prints as the call and its body. */
bool heads_loop = false;

/** Resolution: what `macro_answer` declares, in its order, in Module::c_locals; null for a tag and an Inner name. */
std::vector<CName *> declared;
```

[src/program.h](../src/program.h), beside `c_locals`: `std::deque<TagDecl> c_local_tags;`, the tags that macro calls declare.

---

## Ordered Implementation Steps

Build with `make PROFILE=release`. Keep the compiler of the branch below, for the comparison.

1. **What libclang tells.** In [src/sema/c_headers.cpp](../src/sema/c_headers.cpp):
   1. Replace `declared_uses` (4244) by one function that reads the block of a call once: `read_declared(unit, block, answer)`. It collects three things.
      - *References:* per spelled offset, what stands there: the cursor a `DeclRefExpr` or `TypeRef` references, or "outside" for an `UnexposedExpr` without children whose type is dependent, which is how libclang shows a use of a stand-in.
      - *Declarations*, by a walk down the statements. At a `DeclStmt`, take its direct children that are a variable, function, typedef, struct, union or enum. Below a struct, union or enum, take enumerators and named tags too, as C puts them in the same scope. Skip a tag without a name, but not its enumerators. Do not look for tags below a variable: libclang shows the same tag there again.
      - *Tokens:* one `clang_tokenize` of the block, to number the occurrences of each declared name.
   2. The scope of a `DeclStmt`: `Block` when it is a child of the block; `Body` when it is a child of a statement that holds the question's own `;` as an empty statement below it; else `Inner`. That empty statement is a `NullStmt` whose expansion offset differs from that of the statement of the block it is in.
   3. `answer.loop` is true when a `for` or `while` is on the way from the block to that empty statement.
   4. An occurrence is a *use* when all that stands at its offset is this declaration, and *mixed* when something else stands there too.
   5. Fill `Declared::c` with `record` (1652) into a scratch `CDeclarations`, which already reads the type, the constant and the enum of each kind. Set the type to unknown where the declaration is invalid, as today. For a tag, set only `type`.
   6. `read_answer` (4419) calls `read_declared` for the block inside `__cove_declares__`, the last child of its body, and for the body of `__cove_stmt__`. The loop over probes at 4471 keeps only the value probes.
   7. `encoded` and `decoded`: the `declared` line gains the tag flag, the scope, the constant, the enum's type and the mixed occurrences; the `result` line gains `loop`.
   - Check: `grep -n 'declared_uses(' src/sema/c_headers.cpp` finds nothing.

2. **The question.**
   1. `CReader::macro_call` (5435) writes the C shown above. With `names` null it writes the `typedef` line only. Write `??` as `?:` and `?.` as `->` in the text of the block, so that C parses them and types them alike.
   2. `Parser::macro_answer` ([src/parse/parser.cpp:781](../src/parse/parser.cpp#L781)) passes, when `_in_body`, the identifiers of the call's text (`c_identifiers`) that a scope of `_scopes` has, the innermost one deciding.
   3. `ModuleTypeOracle::macro_call` ([src/sema/collect.cpp:905](../src/sema/collect.cpp#L905)) completes the map by the table above: for each other identifier of the text, `meaning(_module, "", name)`. It adds a name with a Cove meaning, a type by `names_type`, and one that no C name of the file is; it skips any that `is_reserved_c_name` names.
   4. In `convert_unqualified` (2683), a record spelled `struct __cove_untold__` is `_types.untold("it depends on an argument that libclang reads before Cove knows its type")`.
   5. In `read_answer`, `question_references` and the effects stay those of `__cove_type__`, `__cove_stmt__` and `__cove_value__`. The new probe has none.
   - Check: the error tests of `tests/errors/file_scope_macro_call` pass, as `macro_declares_at_file_scope` answers there.

3. **Binding.**
   1. `parse_block_item` ([src/parse/parse_stmt.cpp:12](../src/parse/parse_stmt.cpp#L12)): a declaration whose base is a `TypeKind::Macro` with a non-empty `declares` keeps that answer as `stmt->macro_answer` too. `parse_declaration` ([src/parse/parse_decl.cpp:299](../src/parse/parse_decl.cpp#L299)) accepts such a base without a declarator. One helper, `declare_macro_names(stmt, answer, scope)`, declares the names of a scope in the parser, a typedef as a type and a tag not at all.
   2. `parse_for` (355) keeps the answer of a first clause that is a macro call, by the same test as `parse_block_item`, and calls the helper.
   3. In `resolve_stmt` (1982), make the declared names before `resolve_group(stmt->decl)`, whose initializers may name an enumerator of the call. `declared_uses` runs only where `stmt->expr` is set, and binds a mixed occurrence to a `CName` of its own with the reason above. After the expression, add to `_locals.back()` the names of scope `Block`, and those of `Body` when `stmt->heads_loop`. Fill `stmt->declared`.
   4. `is_local_type` is true for a `c_name` of kind `Typedef`. `resolve_type_name` (386) asks `local_at` instead of `find_local`, and sets `c_decl` for a `c_name` as `resolve_value_name` does. Put those two lines in one helper that both call.
   5. `declares` (808) leaves out tags, which C keeps apart from other names, and goes through all scopes.
   6. `check_for_init` ([src/sema/check_results.cpp:23](../src/sema/check_results.cpp#L23)) passes an init with a `macro_answer` to `check_stmt`, so that its call is asked as a statement.
   7. `moves_for_declaration` ([src/backend/c_statements.cpp:187](../src/backend/c_statements.cpp#L187)) also holds for an init with a `macro_answer` that does not head a loop, and `statement_temporaries` writes that init with `for_init_text`.
   - Check: rows 2 to 7, 11, 12, 13, 15 and 16.

4. **Tags.**
   1. `HeaderReader::ask` keeps the digest of the question. In `tag_of` (2776), a tag with a name of its own in the question's own file, in a question that has a function, takes as `usr` the digest and its spelling, and line and column 0 in its place. The file stays, since a record without a file counts as clang's own. `register_tag` (2865) gives such a tag `distinct_c_tag` and does not note it as a definition of its name. Tags of a question at file scope stay as they are.
   2. In `resolve_stmt`, a declared tag becomes a `TagDecl` in `Module::c_local_tags` with its kind and `name.c_tag`, put in `_locals.back().tags`. Set the tag's `c_place` to the statement's place.
   3. In `resolve_tag_reference` (482), a tag found there with `name.c_tag` set gives `path.c_tag` and returns. `lower_tag` reads it already.
   4. `add_cove_tags` ([src/sema/check_macros.cpp:47](../src/sema/check_macros.cpp#L47)): a type that holds such a tag blocks the question, with the reason `'struct foo' is declared by a macro call, which Cove does not repeat to libclang`. Else the question would read a header's tag of that name. A flag on `TagInfo`, set by `register_tag`, tells.
   - Check: rows 8, 9 and 10.

5. **Types that depend on arguments.** In `macro_call_type` (263), where `statement` returns, go through `_at.statement->declared`. For each whose type holds an unknown (`holds_unknown`, moved from `check_infer.cpp` to `check_internal.h`), take the type of the declaration of that name in the answer just read:
   - the question was blocked: `blocked_call_type`, as for a value;
   - the declaration is valid: its type;
   - else the reason that `resolve_stmt` builds today, with this answer's problem. Move that text here, and leave in the resolver the type as it came.

   `convert_unqualified` gives an array of `CXType_VariableArray` an untold length, as a constant argument is no constant in this question.
   - Check: row 14; `long y; DECLT(n, y); n.nm()` with `typeof(v) n = (v)` calls `long`'s method.

6. **Loops.**
   1. `parse_unlabeled_statement` (207), before `parse_expression_statement`: when `macro_answer(0)` has `loop` and the token after the call's `)` is not `;`, call the new `parse_macro_loop`. It makes a `For`, pushes a scope, parses the name and the call's arguments only, and nothing after the `)`, since `FORI(i, 3) *p = i;` is no product. Split the call's part out of `parse_postfix_tail` (314) for this. It sets `init` to an expression statement with `macro_answer` and `heads_loop`, declares the `Body` names, and parses the body with `parse_body(BodyStart::Other)`.
   2. `emit_loop` ([src/backend/c_statements.cpp:351](../src/backend/c_statements.cpp#L351)) writes the call and the body when `init->heads_loop`.
   - Check: row 1; `defer` in the body with `break`; `cove fmt` keeps `FORI(i, 3) {` and adds braces to `FORI(i, 3) s += i;`.

7. **Tests, documents and gaps.** As below.

### Where the branches between meet these steps

Check each of these steps against the merged tip before starting it.

| Plan | Changes | Meets |
|---|---|---|
| [shared-c-names](shared-c-names.md) | `ContextRecord::tags` holds pointers, `tag_of` uses `_met_tags` while a C file is read, `tag_key` is a member that writes the file with `place_word` | step 1.7 (`encoded`, `decoded`) and step 4.1. The question's key must stay out of `_met_tags` and of each part, which it does, as a question is no C file. `record` keeps its signature. |
| [import-bindings](import-bindings.md) | a path keeps `m::`; `bind_c_name` and `lookup_file_scope` take and return a `Reference`; `c_module` goes | step 3.4: a name that a macro declares is unqualified, so its branch comes before the lookup and stays. `reject_hidden_by_local` may have other parameters; this plan does not touch it. `meaning` keeps its result in step 2.3. |

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/parse/ast.h`, `src/parse/parser.h`, `src/parse/parser_internal.h`, `src/parse/parser.cpp`, `src/parse/parse_stmt.cpp`, `src/parse/parse_decl.cpp`, `src/parse/parse_expr.cpp` |
| Modify | `src/program.h`, `src/sema/types.h`, `src/sema/collect.h`, `src/sema/collect.cpp`, `src/sema/resolve.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check_infer.cpp`, `src/sema/check_macros.cpp`, `src/sema/check_results.cpp` |
| Modify | `src/backend/c_statements.cpp` |
| Create | `tests/run/macro_declared_names/` (`main.cove`, `names.h`, expected output) |
| Create | `tests/diagnostics/macro_declared_names/` (`main.cove`, `names.h`, `expected.txt`) |
| Modify | `tests/diagnostics/c_name_hidden_by_local/`, `tests/diagnostics/unknown_reasons/expected.txt` |
| Modify | `docs/spec/2-modules.md`, `docs/rationale/macro-calls.md`, `docs/from-c.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/macro-calls.md`, `.agents/ssot/c-headers.md`, `.agents/ssot/re-exports.md` |

---

## Expected Behaviour

`tests/run/macro_declared_names` prints, for each cell, which method of a trait was called, so a wrong type or binding shows. An outer local, or a header's name, of the same spelling and another type stands beside each. "–" means the name is not seen there.

| Declared | in the call's arguments | after the call | in the loop's body |
|---|---|---|---|
| variable, `Block` | the declared one, also beside `helper()` | the declared one | |
| variable, `Body` | the declared one | – | the declared one |
| variable, `Inner` | the declared one | – | |
| variable after `int arr[(helper())]` | the declared one | the declared one | |
| enumerator | the declared one | value 4, as a length too | |
| typedef | the declared one | `long`, not the header's `char` | |
| tag | the declared one | its own members, not the header's or another function's | |

Also in the run test:

- `DECL(Node, x); x.value`, and a loop macro over a pointer to a Cove struct, whose `p.x` auto-derefs in the body.
- `for (DEF(q, 0); q < 3; q++)`.
- A loop macro with a body without braces, one nested in another, one after `if (…)`, and one whose body holds a `defer` and a `break`.
- `FORI(i, 3);` followed by a use of an outer `i`.

`tests/diagnostics/macro_declared_names`:

| Program | Message |
|---|---|
| `FORI(i, 3) { … } i` | `'i' is not declared` |
| `BLOCKUSE(t, 1); t` | `'t' is not declared` |
| row 13 | a warning with the reason of the mixed occurrence |
| `DECLT(n, v)` in a generic body, `v` a `T`, then `n.nm()` | a warning that the type depends on `T` |
| `VEC(int);`, which declares nothing | `declaration declares nothing`, as today |

`tests/diagnostics/c_name_hidden_by_local` gains three rows, each the error that names the declared one: `FORI(limit, m::limit)`, an enumerator, and `ARRN(m::limit, limit)`.

In `unknown_reasons`, the warning at `main.cove:20` goes: `DECLARE_LIKE(n, local_struct)` has the type of `local_struct` now.

---

## Verification

1. **Before and after.** With the compiler of the branch below and the new one, over each program of `tests/run`, `tests/errors` and `tests/diagnostics`, and a copy of `tests/std` (`--tests`): `cove emit`, `cove check` and `cove check --index`, compared with `diff -r`. Only the line of `unknown_reasons` named above may differ. Report any other.
2. **Targeted checks:** `make test ONLY='run/macro* run/c_* errors/file_scope_macro_call errors/macro* errors/declaration* diagnostics/macro* diagnostics/c_name* diagnostics/unknown_reasons diagnostics/anonymous* project/test_index* project/test_c_header* project/test_vscode project/test_fmt*'`.
3. **Cold and warm.** Run the new run test twice with an empty `XDG_CACHE_HOME`; both outputs and both indexes are equal. This covers `encoded` and `decoded`.
4. **Speed and cache.** `cove check --tests` in a copy of `tests/std`, one cold and nine warm runs of each compiler with nothing else running. Neither may be slower. At the base: 1.0 s warm, 16.3 s cold, 60 KB of answers with no `declared` line, as std has no call that declares.[^cost]
5. **Debug build:** `make`, then the two new tests with `build/debug_checked/cove`.
6. **Size:** `git diff --shortstat <the branch below> -- src`.
7. `make lint` for the changed files.

---

## Documentation Impact

- **`docs/spec/2-modules.md`, 2.4 (line 125):** what a call declares, with typedefs, enumerators and tags; the three scopes; the loop's body with one example; a call as a `for`'s first clause; the occurrence read in two ways. Line 216 (2.5): the rule for `m::name` holds for a name of an inner block too.
- **`docs/rationale/macro-calls.md`:** the paragraph on a statement that declares gets the loop, beside its generated C, and one sentence on the stand-ins. Under "Not chosen": a type for a stand-in, which would guess.
- **`docs/from-c.md`:** a row after line 193: a loop macro, `LIST_FOR(p, list) { … }`, is the same in Cove.
- **`ARCHITECTURE.md`:** stage 2 (macro answers in the parser), stage 6 (the question and `declares`).
- **`.agents/ssot/`:**

| Entry | Change |
|---|---|
| `re-exports.md:28`, a name a macro declares in a block of its own | removed; all four of its cases close |
| `macro-calls.md`, last gap, an unqualified name beside one only Cove knows | removed |
| `macro-calls.md:27`, "typedefs and tags it declares are not read" | corrected |
| `c-headers.md:37`, a declaring call's value arguments | corrected: all scopes, and mixed occurrences |
| `macro-calls.md`, new gaps | the bullets of Non-Goals marked with (gap) |

---

## Potential Challenges

- **A stand-in hides a header's name that the expansion itself reads.** This is right for a local, which C reads too. For a Cove function of the file with a C name's spelling, the type may come out unknown, and step 5 then asks with typed stand-ins, which hide nothing.
- **An identifier that is no name**, as `x` in `p.x`, gets a stand-in too. It is not used.
- **`macro_answer` is asked several times for one statement**, by `at_declaration_start`, `parse_block_item` and step 6. All give the same text, so libclang is asked once. If the parser shows in a profile, keep the last answer with its position.
- **The type probe and the block define the same tag** in `TAGDEF(foo) v;`. The key of step 4 has no place, so both are one tag.

---

## Critical Files

- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): `read_answer`, `declared_uses`, `record`, `tag_of`, `register_tag`, `CReader::macro_call`.
- [src/sema/resolve.cpp](../src/sema/resolve.cpp): `resolve_stmt`, `declared_uses`, `resolve_value_name`, `resolve_tag_reference`.
- [src/sema/check_macros.cpp](../src/sema/check_macros.cpp): `macro_call_type`, `add_cove_tags`, and `declare_expansion_local`, the precedent for a stand-in without a type.
- [src/parse/parse_stmt.cpp](../src/parse/parse_stmt.cpp): `parse_block_item`, `parse_for`.
- `plans/implemented/silent-wrong-results.md`: why a call is not rewritten into other C.

---

## Non-Goals

- **Arguments in Cove's own syntax that C cannot parse (gap)**, as `count<int>(xs)` or `f(.y = 2)`, in a loop macro. Clang drops the loop, so the error is today's `expected ';' after expression`. In a declaration the name is still found.
- **A macro whose expansion ends in `if (…)` or `switch (…)`, followed by a body (gap).** An `else` could follow, which needs another form of statement. The error is today's.
- **Macros that open a brace that another macro closes**, `BEGIN(x) … END`.
- **A macro call inside an expression (gap)**, as `r = MAXS(a, _a)` with GNU's `({ … })`. Its question asks for a value and reads no declarations, so `_a` still means the outer one.
- **Tags in a type inside an expression (gap)**, as `sizeof(TAGDEF(foo))`.
- **A member of a declared struct that has a Cove type (gap).** Cove says that it cannot tell the type.
- **Two tags of one name in two inner blocks of one macro (gap).** They count as one.
- **A name declared `extern` by a macro.** The gap in `re-exports.md:27` stays.

---

## Notes

[^size]: The aim was about 200 lines. The four reported cases need steps 1 to 3 (210). Step 4 is for tags, rare in real code, but rows 9 and 10 are silent and wrong. Step 5 is what gives a loop over Cove structs its types; without it each use of the loop's pointer warns. Step 6 is a new form of statement, and the most useful part for C code that is ported.

[^stand-in]: Tried with libclang 20, with the flags the questions already have. `for (int i = 0; i < (helper()); i++);` with `helper` undeclared leaves an empty block; with the stand-in, the loop, `i` and its uses are all there. `int arr[(y)], k = (y);` loses `k` without it and keeps it with it. An `int` stand-in would also keep the statements, but gives `typeof(y) n` the type `int`. An `extern` declaration of the incomplete type clashes with a header's variable of that name. Reading the "undeclared" errors instead would tell the uses, but not the names that clang drops.

[^tag-key]: The other way, to remove the question's tags from the reader's table after each question, would give the type probe and the block two different tags for one `struct foo`.

[^loop]: A statement kind of its own would need a case in each reader: `check_defer.cpp`, `extract.cpp` (four places), `index.cpp`, `resolve.cpp`, `check_results.cpp` and the printer.

[^cost]: CPU: the number of questions does not change. A question gets one line per name that only Cove knows, and the walk is over the call's own block, with one `clang_tokenize` where today there is one per declared name. Memory and cache: about 20 bytes more per declared name, and an `Inner` name only where the call's text has it. An answer that holds a tag of its own is not cached across runs, as today, so such a call is asked again in each run. Every declaring call is asked once more after the change, as the text of the question differs.
