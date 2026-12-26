# Typed Macro Declarations — Implementation Plan

## Overview

A statement such as `DEF(n, 3);` declares what its C macro expands to. After this plan Cove knows every name such a call declares, with its scope and its exact type. Where a type cannot be known, Cove says why.

The work is split where the information is. The parser asks libclang which names a call declares, a question that needs no types. The checker asks for the types, with the typed stand-ins it already uses for every other macro call. The work is in [src/sema/c_headers.cpp](src/sema/c_headers.cpp), [src/parse/](src/parse/parser.cpp), [src/sema/resolve.cpp](src/sema/resolve.cpp) and [src/sema/check_macros.cpp](src/sema/check_macros.cpp).

This plan replaces `plans/macro-declared-names.md` and its implementation on branch `feature/macro-declared-names`. Start from `feature/simplification-docs`. Line numbers are those of 0e084d79.

**Size budget (hard), `src/`:** at most **480** added lines, and at most **290** more added than removed. All lines count: code, comments, blank lines and lines with only a brace. If a limit is passed, stop and report.[^size]

| Step | Added, about | Net, about |
|---|---|---|
| 1 Tags without a name | 30 | 25 |
| 2 Macro types over Cove's names | 80 | 70 |
| 3 The names question, reader | 95 | 35 |
| 4 The names question, parser | 85 | 60 |
| 5 Binding the names | 75 | 5 |
| 6 Types from the checker | 90 | 75 |
| 7 Tags a call declares | 25 | 20 |

Steps 1 and 2 fix two silent faults and can be merged alone.

---

## Wrong Results Today

Each row was run with the release build of the base. `nm` is a trait method implemented on several types.

| Program | Today | Right |
|---|---|---|
| `struct S1 { BUFFER(8) b; }` and `struct S2 { BUFFER(16) b; }`, slices of `b.bytes` | lengths 8 and 8, silent | 8 and 16 |
| `PAIR(int, long) a; BUFFER(8) b;` as fields, `b.bytes` | false error `'__cove_type__' has no member named 'bytes'` | the member |
| `EMB(struct Node) w; w.d[:].len`, where `EMB(T)` holds an array of `sizeof(struct { T x; int y; })` | 1, silent | 24 |
| `BUFFER(L)` with a `constexpr` local `L`; `PAIR(num, int)` with a local typedef `num` | false error `'struct <anonymous>' has no member named …` | the members |
| `TAGV(foo, v, int)` in one function, `TAGV(foo, v, long)` in another | the second `v.x` is an `int`, silent | `long` |
| `long t; BLOCKUSE(t, t.nm());`, where the macro declares `int t` in a block | calls `long`'s `nm`, silent | `int`'s |
| `DEF(n, sizeof n + helper())` with an outer `n` and a Cove function `helper` | the outer `n`'s type, silent | the declared `n`'s |
| `TYDEF(num, int); num x;` | `num` is not a type | an `int` |

---

## Architecture Decisions

### Two questions, each asked where its information is

The precedent is the split the compiler already has. The parser asks `macro_roles` how a call uses each argument, without types, and the checker asks `macro_call_type` with stand-ins ([check_macros.cpp:254](src/sema/check_macros.cpp#L254)). This plan adds a names part to the parser's question, and reads the declared types from the checker's existing statement question.[^split]

| | Asked by | Tells |
|---|---|---|
| Names question | parser | each name, its kind, its scope, and which arguments see it |
| Statement question | checker | each name's type and an enumerator's value |

The names question gives no types. The checker's question gives no scopes and no uses.

### The names question replaces every value and type by a neutral one

In the names question each argument of the call stands on a line of its own, written by its role (`MacroRole`):

| Role | Written as |
|---|---|
| Value | `(P(a), P(b), __cove_any__)`, one `P` per identifier `a`, `b` of the argument |
| Type | `__cove_anyt__`, a complete struct |
| Member, Other, Unknown, or an empty argument | its tokens, unchanged |

`P(x)` is `(void)__builtin_types_compatible_p(typeof(x), void)`. It is valid for a value of any type and for a type name. libclang records which declaration `x` means. `__cove_any__` is a variable of an incomplete type. clang takes its value as one of unknown type, and keeps the statement around it.[^any]

The probe skips a member name after `.`, `->` or `?.`, both parts of `m::name`, and a macro's name. `struct foo` in a value is written `(struct foo *)0`.

Example, `DEF(n, sizeof n + helper())` beside a local `n`:

```c
#line 1 "cove-names"
void __cove_names__(void) {
struct __cove_untold__ __cove_any__; int n; int helper;
{ DEF(
n
,
(P(n), P(helper), __cove_any__)
)
;
} }
```

- `__cove_any__` is declared **inside** the function. At file scope clang drops `(int)(v)` together with its references.
- A name C does not know, or that a local hides, is declared first: `int x;` for a value, `typedef int x;` for a type. So are the locals that the macro's own body names (`names_through`, [c_headers.h:373](src/sema/c_headers.h#L373)).
- The part has a file name of its own, `cove-names`. `read_answer` counts only errors of `QUESTION_FILE`, so its errors never become the call's problem.

Cove-only syntax in an argument, such as `count<int>(xs)`, `f(.y = 2)` or `a ?? b`, needs no C form, since only its identifiers are written.

### A use is told per argument

A declared name carries one letter per argument of the call.[^letters]

| Letter | Meaning | Example, `n` in the last argument |
|---|---|---|
| `d` | each `n` there is the declared one | `DEF(n, sizeof n)` |
| `-` | none is | `FORI(i, n)` for `i` |
| `?` | the expansion reads the argument twice, once with each | `TWICE(n, n.nm())` |

The resolver binds a `d` name in that argument to the declared one. A `?` name has a type Cove cannot tell. The reason is the first attempt's text: `the expansion of 'TWICE' reads this 'n' both as the one it declares and as the one outside it`.

### Scopes

| Scope | Names | After the call |
|---|---|---|
| `Block` | those of the statement's own level | visible to the end of the block |
| `Inner` | those of an inner block or a loop's head, kept only when the call's text spells them | not visible |

### Types come only from the checker's statement question

The checker types the names in this order:

1. If no argument has a `d` or `?` letter: check the arguments and ask the statement question, as today.
2. Else check the arguments without such a letter. Ask the statement question with `__cove_any__` for the others, and type the names. Then check the others, which can now read the names, and ask the full question.
3. If the first of the two questions told every name's type, keep those types. Else the full question's types replace them.

Example: `DEF(n, sizeof n + helper())` asks `DEF(n, __cove_any__)`, which tells `n` is an `int`. Then `sizeof n + helper()` is checked.

### One rule for an answer that cannot be trusted

A question is *untrusted* when it has an error of its own, or when an argument is written `__cove_any__`. libclang then still answers, but makes parts up.[^madeup] An untrusted question tells a name's type only when the type *stands alone*. A type does not stand alone when it:

- has an unknown part, or
- has an array part, or
- reaches a tag the question itself defines.

An enumerator of an untrusted question never stands alone. Any other name has a type Cove cannot tell, with the reason: the blocking argument's (`blocked_call_type`) or libclang's error.

| Call, with `u` an argument of unknown type | Told |
|---|---|
| `DEF(n, u)`, `int n = (int)(u)` | `n` is an `int` |
| `DECLT(n, u)`, `typeof(u) n = (u)` | cannot tell: `u`'s reason |
| `ARRN(u, n)`, `int arr_n[(u)], n = …` | `n` is an `int`; `arr_n` cannot be told |
| `UNTAGGED(v, U)`, `struct { U x; } v` | cannot tell |

### A type call is asked again when it names something of Cove's

The parser asks about `VEC(int)` without knowing Cove's names. Its answer stands when the call names nothing of Cove's and libclang reports no error. Otherwise the checker asks `typedef <call> __cove_type__` again, with stand-ins for the names, through `MacroQuestion`. The parser's answer then says only that the call is a type.

### A tag of a question belongs to that question

libclang gives the unnamed structs of two questions the same identity, since both questions have the same file name and line. The digest of the question, which `ask` already computes, becomes part of the key of such a tag. From step 7 this also holds for a named tag that is defined inside a question's function.

### Changed rules and their readers

| Rule | Readers | Now |
|---|---|---|
| "A declared name's uses are counted by occurrence" | `declared_uses` in `c_headers.cpp` and `resolve.cpp`, the cache's `declared` line | removed; the letters |
| "The parser's answer types the declared names" | `resolve_stmt`, `macro_call_text` in `resolve.cpp` | `Stmt::declared`, typed by the checker |
| "`Type::macro_answer->type` is the type of a macro type" | [check_type.cpp:106](src/sema/check_type.cpp#L106), [lookup.cpp:179](src/sema/lookup.cpp#L179) | `lower_type` answers; `head_type` reports a problem where the parser's answer had an error |

`unused_imports.cpp:492` reads the answer's references, not its type. It reads the checker's answer where there is one.

---

## Internal Structure

```cpp
// src/sema/c_headers.h
struct MacroAnswer {
    enum class Scope : uint8_t { Block, Inner };

    /** `void __cove_names__(void) { … }`: a name the call declares; no type. */
    struct Named {
        std::string name;   // a tag's as `struct foo`
        CKind kind;         // Variable, Function, Typedef, Constant; a tag's is told by its name
        Scope scope;
        std::string args;   // `d`, `?` or `-` per argument
    };

    std::vector<Named> names;

    struct Declared { std::string name; const SemType *type; CKind kind; std::optional<WideInt> constant; };
    std::vector<Declared> declares;   // the statement question's, at any depth
};

// src/parse/parser.h
struct CallPiece {
    std::string text;                                    // the argument as the question writes it
    std::vector<std::pair<std::string, bool>> stand_ins; // each name to declare, true for a type
};

virtual const MacroAnswer *macro_call(std::string_view module, std::string_view name, const std::string &text,
                                      const std::vector<CallPiece> &pieces) const = 0;

// src/parse/ast.h, Stmt
std::vector<CName *> declared;   // Resolution: one per MacroAnswer::names, in Module::c_locals; typed by the checker
// The rare part of Type has the same field, for a declaration's macro type, `TAGDEF(foo) v;`.
```

`Declared::uses` is removed.

---

## Ordered Implementation Steps

Copy test programs from branch `feature/macro-declared-names`, checked out in `.worktrees/macro-declared-names`. Do not copy its source code.

1. **Tags without a name.** In `c_headers.cpp`, store the digest that `ask` computes (:4649) in a member `_question_digest` while the answer is read. In `tag_key` (:2866) add it to the key of a tag whose place is in `QUESTION_FILE` and that has no name of its own. The files of the header cache hold no such tag, so their format stays.
   Check: the first two rows of _Wrong Results Today_.

2. **Macro types over Cove's names.**
    - `resolve.cpp`, `TypeKind::Macro` (:340): call `note_expansion_locals` for the type's path. Seed its worklist with the identifiers of `macro_text` as well as the macro's own. Record the exported Cove names it meets (`exported_c_symbol`, and `printed_c_tag` for `struct X`).
    - `check_type.cpp:106`: when something was recorded, or the parser's answer has a problem, ask again. A field's question is at file scope, a body's in the function (`MacroQuestion::in_function`). Set `question.subject`, so that a `constexpr` name is written with its value.
    - `check_macros.cpp`, `local_type` (:333): return a local tag's type instead of null, so that `declare_expansion_local` declares it.
    - `lookup.cpp:179`: `head_type` sets `read.problem`, as its `typeof` case does, where the parser's answer has a problem.
    - A type that libclang still rejects is one Cove cannot tell, with libclang's error.

    Check: rows 3 and 4 of _Wrong Results Today_.

3. **The names question, reader.** In `c_headers.cpp`:
    - `CReader::macro_call` (:5703) writes the type probe as today, now followed by `__cove_names__` in place of `__cove_stmt__`.
    - `read_answer` (:4503) walks `__cove_names__` once. It collects every `VarDecl`, `FunctionDecl`, `TypedefDecl`, `EnumConstantDecl` and named tag at any depth below the call's block. A declaration directly in that block is `Block`, another `Inner`.
    - The letters come from the references inside `P(…)`: the reference's spelling line gives the argument, and its declaration gives `d` or `-`. Both in one argument give `?`.
    - Delete `declared_uses` (:4328) and `visit_reference` (:4314).
    - Replace the `uses` field in `encoded` and `decoded` by a `named` line. The cache's key holds the compiler's build (`reader_identity`), so no old answer is read.

    Check: `grep -n 'declared_uses\|visit_reference\b' src/sema/c_headers.cpp` — expect no match.

4. **The names question, parser.**
    - `parser.cpp:778`, `macro_answer`: split the call with `macro_pieces`, take the roles from `_oracle.macro_roles`, and write each `CallPiece`. `_scopes` says whether a name is a local's, and whether it is a type. `ModuleTypeOracle::macro_call` ([collect.cpp:909](src/sema/collect.cpp#L909)) drops the stand-ins of names C declares and no local hides.
    - Move the code that keeps the answer from `parse_block_item` ([parse_stmt.cpp:52](src/parse/parse_stmt.cpp#L52)) to `parse_expression_statement` (in the same file), so that the body of an `if` and the first clause of a `for` get it too. `declare` each `Block` name, with `true` for a typedef.
    - `parse_decl.cpp:1253`: a declaration whose type is a macro call, `TAGDEF(foo) v;`, declares the call's names too.
    - A type call directly followed by `;` that declares a name, `TAGDEF(foo);`, is parsed as a call statement. `VEC(int);` keeps its error `declaration declares nothing`.
    - `for_init_text`, `moves_for_declaration` and `check_for_init` treat a `for` clause that declares by a macro as a declaration.

    Check: `TYDEF(num, int); num x;` parses.

5. **Binding the names.** In `resolve.cpp`:
    - `resolve_stmt` (:1965) makes one `CName` in `Module::c_locals` per name, and stores them in `Stmt::declared`. The case `TypeKind::Macro` of `resolve_type` does the same for a declaration's macro type in a body.
    - `resolve_call_arguments` (:1751), for the declaring call's argument `j`, pushes a `BlockScope` with the names whose letter `j` is `d`, or a `CName` with the untold type for `?`. The ordinary lookup then binds them. Pop it after the argument.
    - After the call, add the `Block` names to the current scope. A `LocalRef` with a `c_name` of kind `Typedef` counts as a type in `is_local_type` (:27).
    - `reject_hidden_by_local` (:807) reads the names of every scope. Its message "this call declares" comes first when both messages fit.
    - Delete `declared_uses` (:1715), `local_at` (:1547), `macro_call_text` (:1851) and `_declared_uses` (:2132).

    Check: `grep -n 'declared_uses\|local_at' src/sema/resolve.cpp` — expect no match.

6. **Types from the checker.**
    - `check_macros.cpp`: `question_argument` (:145) writes `__cove_any__`, not `0`, for an untyped argument of a declaring call. Declare `__cove_any__` in the function, on a line marked `#line 1 "cove-names"`, so that its own error is not the call's problem.
    - `ask_statement` in `macro_call_type` puts the call in a block of its own, so that a declared name may equal a stand-in's.
    - `read_answer` fills `declares` with typedefs and enumerators too, at any depth.
    - A new function `type_declared(stmt, answer, untrusted)` sets the type of each `Stmt::declared` by the rule for untrusted answers. This function is the only place that holds the rule.
    - `call_type` ([check_expr.cpp:1911](src/sema/check_expr.cpp#L1911)) checks the arguments in the two rounds described above.

    Check: the rows with `BLOCKUSE` and `DEF` of _Wrong Results Today_.

7. **Tags a call declares.**
    - `resolve.cpp`: a name such as `struct foo` becomes a `TagDecl` in a new `Module::c_local_tags`, whose `name.c_decl` is its `CName`. Add it to the scope's tags.
    - `check_type.cpp:469`, `lower_tag`: return that `CName`'s type.
    - `check_type.cpp:106`: a macro type in a body that declares names is always asked again, as `{ typedef <call> __cove_type__; }` in the function. `read_answer` finds the type and the tag in that one block, so `TAGDEF(foo) v;` and a later `struct foo b;` have the same tag.
    - `c_headers.cpp`, `tag_key` and `register_tag` (:2877): a named tag of a question whose semantic parent is a function also gets the digest in its key, is registered by `anonymous_c_tag`, and is not noted as a definition of the shared tag.
    - `check_macros.cpp:46`, `add_cove_tags`: write such a tag as a block's tag, from its fields.

    Check: the `TAGV` row, and `TAGDEF(foo) lv = {}; struct foo b;` still compiles.

8. **Tests and documents**, as listed below. Update each `.agents/ssot` entry in the same commit as the code that changes it.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/parse/ast.h`, `src/parse/parser.h`, `src/parse/parser_internal.h`, `src/parse/parser.cpp`, `src/parse/parse_stmt.cpp`, `src/parse/parse_decl.cpp` |
| Modify | `src/sema/collect.h`, `src/sema/collect.cpp`, `src/sema/resolve.cpp`, `src/sema/lookup.cpp`, `src/program.h` |
| Modify | `src/sema/check_internal.h`, `src/sema/check_macros.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_type.cpp`, `src/sema/check_results.cpp`, `src/sema/unused_imports.cpp` |
| Modify | `src/backend/c_statements.cpp` |
| Create | `tests/run/macro_declared_names/`, `tests/run/macro_type_shapes/`, `tests/diagnostics/macro_declared_names/`, `tests/errors/macro_names_only_a_type/` |
| Modify | `tests/diagnostics/c_name_hidden_by_local/`, `tests/diagnostics/unknown_reasons/expected.txt` |
| Modify | `docs/spec/2-modules.md`, `docs/from-c.md`, `docs/rationale/macro-calls.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/macro-calls.md`, `.agents/ssot/re-exports.md`, `.agents/ssot/c-headers.md` |

---

## Expected Behaviour

All cases are automatic tests. The grid is one program, `tests/run/macro_declared_names`, with one line of output per cell. Each cell calls `nm`, which prints the type.

| Kind, call | Used after the call | Used in an argument of the call | `m::` name of the same spelling in the argument |
|---|---|---|---|
| variable, `DEF(n, …)` | `int` | `int` | error: this call declares `n` |
| function, `DECLARE_FN(f)` | its result's type | — | error |
| typedef, `TYSIZE(t, long, v, sizeof(t))` | names `long` | `t` is `long` | error |
| enumerator, `ENUMV(a, a, v)` | `int`, value 4 | `int` | error |
| tag, `TAGSIZE(foo, v, sizeof(struct foo))` | `struct foo b;` has the members | size 7 | — |
| inner variable, `BLOCKUSE(t, …)` | the outer `t` | the inner `t` | error |
| loop variable, `LOOPUSE(i, 3, …)` | the outer `i`, or `'i' is not declared` | the loop's `i` | error |

| Other case | Result |
|---|---|
| the call as an `if` body, after a label, and as `for (DEF(q, 0); …)` | the names are typed the same |
| an argument with `count<int>(xs)`, `f(.y = 2)`, `a ?? b`, or a cast to a Cove struct | the names are still found |
| `TWICE(n, n.nm())` | warning with the reason of the letter `?` |
| `DECLT(n, x)` in a generic body, `x` of type `T` | warning: the type depends on `T` |
| `DEF(n, x)` in a generic body | `n` is an `int` |
| `VEC(int);` | error `declaration declares nothing` |
| `VEC(struct Node)`, `BUFFER(L)`, `PAIR(num, int)`, `EMB(struct Node)`, `BUFFER(8)` beside `BUFFER(16)` | right members and lengths (`tests/run/macro_type_shapes`) |
| `SIZED(T)` in a generic body | cannot tell, with the reason; no false `has no member` |

---

## Verification

- Before step 1, save the generated C, diagnostics and `cove check --index` output of every program in `tests/run`, `tests/diagnostics` and `tests/errors`, made with the base's release build. Compare after steps 2 and 7. Expected differences: only calls whose declared names or macro types were wrong or unknown before. List each one in the commit message.
- `make test ONLY='run/macro* diagnostics/macro* diagnostics/c_name_hidden_by_local diagnostics/unknown_reasons errors/macro* project/test_query project/test_extract'`
- `git diff --stat feature/simplification-docs -- src/` against the budget.
- Time `cove check` on `tests/std` before and after. The number of questions the parser asks does not change. A call whose argument sees a declared name asks one more.

---

## Documentation Impact

- `docs/spec/2-modules.md`: the rule for a statement that declares (:125) covers every kind of name, its scope, and a name seen in an argument. The rule for a macro type (:124) says its arguments may name Cove's types and constants. The limits at :131 and :149 lose the cases that now work.
- `docs/from-c.md` (:191–194): the macro rows.
- `docs/rationale/macro-calls.md`: what a declaring call tells Cove.
- `ARCHITECTURE.md`, stages 2, 3, 4 and 6: the two questions.
- `.agents/ssot/re-exports.md`: remove the gap "A name that a macro declares in a block of its own hides `m::name`". The `extern` gap stays.
- `.agents/ssot/macro-calls.md`: remove the last gap, "An unqualified name in an argument …", and the plan choice that typedefs and tags are not read. Narrow the gap of a macro that names a Cove function or variable by its C name: a constant in a macro type now works.
- `.agents/ssot/c-headers.md`: replace the choice that counts occurrences.
- New gap: a type call over `typeof` of a local, `TYPEOF(x) y;`, is still read as an expression by the parser when `x` is Cove's, so it is a syntax error, not a wrong answer.

---

## Potential Challenges

- **A loop's condition that names an undeclared identifier makes clang drop the loop.** The stand-ins of step 4 prevent this for every name of the arguments, and `names_through` for the macro's own.
- **An argument can be valid only as tokens.** Such an argument has the role Other or Unknown and stays as written.
- **A type can come from the first of two questions and a tag from the second.** Keep the first question's types whenever it told all, as decided above, so that one tag has one identity.
- **`answer.problem` is read in many places.** Only the file name `cove-names` separates the errors. Never write a user's tokens of the statement question under that name.

---

## Critical Files

- `src/sema/check_macros.cpp` — the path to reuse: `MacroQuestion`, `question_argument`, `declare_expansion_local`.
- `src/sema/c_headers.cpp` — `ask`, `read_answer`, `tag_of`.
- `src/sema/resolve.cpp` — `resolve_stmt`, `resolve_call_arguments`, `note_expansion_locals`.
- `tests/` on branch `feature/macro-declared-names` — the list of cases.

---

## Non-Goals

- A body after a loop macro, `FORI(i, n) { … }`: plan `loop-macro-bodies`.
- Two uses of one macro type with the same text, `VEC(int) a; VEC(int) b;`, stay one type to Cove. This is a listed gap.
- Declarations by a macro call outside a function stay an error.
- A macro that names a Cove function or variable in its own body stays a type Cove cannot tell.
- `LIST_HEAD(head, item) list;` as an exported file-scope variable defines its tag in both the header and the `.c` file. The C compiler reports it, as today.

---

## Notes

[^size]: The first attempt took 595 added and 388 net lines, with a budget of 280 and 210. This plan is about 20% smaller in added lines and 25% smaller net, not a fraction of it. The estimate counts about 190 deleted lines: the two `declared_uses`, their helpers, `resolve_stmt`'s typing and the parser's statement probe. The names part alone, steps 3 to 7, is about 370 added and 195 net. The rest of the size is there because steps 1 and 2 also type macro types over exported and local constants and tags, which the first attempt left as gaps.

[^split]: The first attempt asked for the types while parsing, when the types of Cove's own names are unknown. Its stand-ins were guesses, so libclang's answers were partly made up, and each kind of made-up answer needed a rule. The user decided on 2026-12-26 to find names and scopes while parsing and to ask for types in the checker.

[^any]: Probed with clang 20 on `DEF`, `FORI`, a declaration followed by a loop, a loop ending in `if`, and a typedef. With `__cove_any__` declared in the function, clang reports one error, on that declaration, and keeps every statement, declaration and reference. With it at file scope clang reports 13 errors, and drops the initializer of `int n = (int)(v)` with its references. A `typeof` of an unknown value used as a type argument makes clang drop casts such as `(T *)0` with their statement, so a type argument is a complete struct.

[^letters]: One argument's tokens are placed as a whole, so all its uses of a name mean the same declaration at one place of the expansion. Only an expansion that reads the argument twice can mix them. Counting single occurrences, as today, needs a tokenizer pass in the reader and a matching count in the resolver.

[^madeup]: Probed with clang 20: a struct field of an unknown type is reported as `int`, an enumerator with an unknown value stays `int` with a made-up value, and an array of unknown length has no length. None of the three gives an error of its own. A named type or a pointer to one is always read from the macro's own text.
