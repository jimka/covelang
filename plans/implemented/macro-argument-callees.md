# Macro Argument Callees — Implementation Plan

## Overview

A function-like macro's name expands only where `(` follows it. Since merge 284d093d Cove applies that rule everywhere but in another function-like macro's argument. There every name still counts as expanded (`Resolver::_macro_argument`). So with `#define ID(x) x` and `#define TWICE(x) ((x) * 2)`, `int a = ID(TWICE);` passes `cove check`, and then clang fails with `use of undeclared identifier 'TWICE'`. This plan makes the argument case exact. libclang's role question for a call learns, per argument, whether the expansion puts `(` after it. The parser turns that answer into one fact on each name, `NamePath::followed`. The resolver binds a function-like macro only where that fact holds, so `ID(TWICE)` and `BOTH(TWICE)` become the existing `Unexpanded` error. `APPLY(TWICE, 3)` with `#define APPLY(f, x) f(x)`, forwarding through other macros and `ID(TWICE)(3)` stay valid. The checker's rule for a local that a function-like macro replaces reads the same fact, so `APPLY(halve, 4)` with a parameter named `halve` is reported, as `halve(4)` already is.

The code changes are in [src/sema/c_headers.cpp](src/sema/c_headers.cpp) (the role probe and its reading), [src/parse/ast.h](src/parse/ast.h), [src/parse/parser_internal.h](src/parse/parser_internal.h) and [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp) (the fact), [src/sema/resolve.cpp](src/sema/resolve.cpp) and [src/sema/check_expr.cpp](src/sema/check_expr.cpp) (its two readers). Tests: `tests/diagnostics/parenthesized_callees`. Docs: spec 2.4, `docs/rationale/checked-macro-calls.md`, `ARCHITECTURE.md` items 2, 3, 4 and 6, and `.agents/ssot`.

**Budget (hard): at most 52 added lines of code in `src/`, and at most 80 added lines in all, comments and blank lines included, counting a changed line as added.** A prototype of this design measured 48 code lines and 62 lines in all, before the doc-comment updates of steps 2 and 3 (about 10 lines); it deletes 24.[^prototype] `lib/` and `editors/` gain no line. If the implementation passes a limit, stop and report instead of trimming.

---

## Architecture Decisions

### The role question gets two more views, with callable markers

The precedent is the role probe itself ([src/sema/c_headers.cpp:1214](src/sema/c_headers.cpp#L1214) `role_probes`, [:1244](src/sema/c_headers.cpp#L1244) `read_roles`). It calls the macro once per view with one marker per argument and reads the errors libclang reports at each marker. This plan adds views 3 and 4 to the same question. In both, argument `i` is the callable marker `__cove_fn_<i>__`, a function-like macro defined as `#define __cove_fn_<i>__(...) __cove_arg_<i>__(__VA_ARGS__)`. The preprocessor expands it exactly where it would expand a real function-like macro passed there. So a use the expansion calls is reported under the argument marker's name, and a use it leaves bare under the callable marker's own name.[^probe-texts] View 4 is view 3 with `()` after the call.[^why-view-4]

An argument is *called* in a view when that view reports it under the argument marker at least once and under the callable marker never. `MacroRole` gets two facts: `called` from view 3, and `called_if_followed` from view 4.

| Macro | Expansion of the probe | View 3 reports | `called` | `called_if_followed` |
|---|---|---|---|---|
| `#define APPLY(f, x) f(x)` | `__cove_fn_0__(__cove_fn_1__)` | `__cove_arg_0__`, `__cove_fn_1__` | `f`: yes, `x`: no | `f`: yes, `x`: no |
| `#define FWD(f, x) APPLY(f, x)` | the same, through `APPLY` | the same | the same | the same |
| `#define ID(x) x` | `__cove_fn_0__` | `__cove_fn_0__` | no | yes |
| `#define BOTH(f) (f(1) + sizeof f)` | a called use and a bare one | both | no | no |
| `#define TWICE(x) ((x) * 2)` | `((__cove_fn_0__) * 2)` | `__cove_fn_0__` | no | no |

The markers' `#define` lines go before a `#line 1`, so the line arithmetic of every view keeps `ROLE_PROBES_START` at 2; `ROLE_VIEWS` becomes 5. The views add no question: they are two more lines of the question each call shape already asks.[^cost]

### The parser marks each name `(` follows, in one field

The rule "a function-like macro expands where `(` follows its name" changes: `(` can now come from another macro's expansion. Its readers, found by searching for `replacing_macro`, `_callee`, `_macro_argument` and `called` in `src/`:

| Reader | Today | After this plan |
|---|---|---|
| [src/sema/resolve.cpp:1621](src/sema/resolve.cpp#L1621) `resolve_value_name(expr->name, expr == _callee \|\| _macro_argument)` | callee, or anywhere in a macro argument | `expr->name.followed` |
| [src/sema/check_expr.cpp:1831](src/sema/check_expr.cpp#L1831) a local callee a function-like macro replaces | the callee of a call | moves to `name_type`, on `path.followed` |
| [src/sema/resolve.cpp:335](src/sema/resolve.cpp#L335) a type macro `VEC(int)` | always `true` | unchanged: the parser saw its `(` |
| `check_written_name` (declarations), [src/sema/check_type.cpp:916](src/sema/check_type.cpp#L916) and [src/sema/check_macros.cpp:537](src/sema/check_macros.cpp#L537) (member calls) | a declarator or a member, no `NamePath` | unchanged (Non-Goals) |

`NamePath::followed` is the one answer for a name in an expression. `parse_primary` sets it when the next token is `(`, or when the name's last token is one the expansion of an enclosing macro call puts `(` after. `parse_macro_arguments` records those tokens in `Parser::_followed_tokens` before it parses the arguments: the last token of each piece whose role says `called`, or `called_if_followed` when `(` follows the call's own `)`. That `)` is followed when the next token is `(`, or when it is itself in `_followed_tokens`, which an outer call put there.[^token-rule] The marks are per piece, as the preprocessor passes each piece apart, so an argument that spans pieces needs nothing more.

| Call | Why | `TWICE` |
|---|---|---|
| `APPLY(TWICE, 3)` | piece 0 is `called` | expands |
| `APPLY(4 + TWICE, 3)` | `TWICE` ends piece 0 | expands |
| `ID(TWICE)(3)` | `(` after `)`, piece 0 is `called_if_followed` | expands |
| `APPLY(ID(TWICE), 3)` | `ID`'s `)` ends `APPLY`'s piece 0, so `ID`'s call is followed | expands |
| `ID(TWICE)` | `;` after `)` | Unexpanded |
| `(ID(TWICE))(3)` | `)` after the call's `)` | Unexpanded |
| `ID(use(TWICE))` | `TWICE` does not end the piece | Unexpanded (unchanged) |
| `APPLY((TWICE), 3)` | piece 0 ends at `)` | Unexpanded |

Replacing `expr == _callee` by the next token changes no call of a name the parser built from `name(`.[^callee]

### `Resolver::_macro_argument` goes; `Checker::_macro_argument` stays

The resolver's bool is deleted with its two `std::exchange` lines, as `NamePath::followed` answers its question. The checker's `_macro_argument` holds the whole argument being checked, for a different question: whether the outer macro places a statement macro's call (spec 2.4, `FD_ZERO`). It also keeps the builtin rule's known gap.[^checker-argument]

### The local rule moves to `name_type`

The error for a local or parameter that a function-like macro replaces moves from `call_type` to the top of the local branches of `Checker::name_type` ([src/sema/check_expr.cpp:900](src/sema/check_expr.cpp#L900)), on `path.followed`, with the same message (`macro_collision_message(…, true)`). A local callee keeps its error; a local named last in a called macro argument gets it too.[^local-move]

### The roles word gets two letters; the cache needs no version

`role_word` appends `c` for `called` and `f` for `called_if_followed` to each role's word (`vc`, `vcf`, `m0f`); `read_role_word` reads them. No cache version changes.[^cache]

---

## Public API

```cpp
// src/parse/ast.h
struct MacroRole {
    // … Kind kind; uint8_t base; as today
    bool called = false;              // `(` follows the argument at each use C looks up: `f` in `APPLY(f, x)`
    bool called_if_followed = false;  // the same where `(` follows the call, as after `ID(f)` in `ID(f)(x)`
};

struct NamePath {
    // … after by_c_name
    /**
     * Parser: for a name in an expression, `(` follows its last token once macros expand: the next token is `(`, or the
     * name ends an argument of a function-like macro whose expansion puts `(` after it (spec 2.4).
     */
    bool followed = false;
};

// src/parse/parser_internal.h, class Parser, before _statement_start
/** The tokens a macro's expansion puts `(` after, each ending a macro argument (parse_macro_arguments). */
std::unordered_set<size_t> _followed_tokens;

// src/sema/c_headers.cpp
constexpr std::string_view CALLABLE_MARKER = "__cove_fn_";
std::string argument_marker(size_t i, std::string_view prefix = ARGUMENT_MARKER);  // gains `prefix`
```

`MacroRole::operator==` stays defaulted, so it compares the new facts too: an argument spanning pieces that the macro calls differently keeps the existing warning that the macro uses the pieces in different ways.

---

## Internal Structure

The role question for `APPLY` with shape `aa`, as `marker_structs` and `role_probes` write it after the question's `#line 1 "cove-question"`:

```c
#define __cove_fn_0__(...) __cove_arg_0__(__VA_ARGS__)
#define __cove_fn_1__(...) __cove_arg_1__(__VA_ARGS__)
#line 1
struct __cove_of_0 { char __cove_none__; }; struct __cove_of_1 { char __cove_none__; };
void __cove_roles_0_0(void) { APPLY(__cove_arg_0__, __cove_arg_1__); }
void __cove_roles_0_1(void) { extern struct __cove_of_0 __cove_arg_0__; extern struct __cove_of_1 __cove_arg_1__; { APPLY(__cove_arg_0__, __cove_arg_1__); } }
void __cove_roles_0_2(void) { typedef struct __cove_of_0 __cove_arg_0__; typedef struct __cove_of_1 __cove_arg_1__; { APPLY(__cove_arg_0__, __cove_arg_1__); } }
void __cove_roles_0_3(void) { APPLY(__cove_fn_0__, __cove_fn_1__); }
void __cove_roles_0_4(void) { APPLY(__cove_fn_0__, __cove_fn_1__)(); }
```

An empty piece gets no marker in views 3 and 4 either, as in the others.

Reading views 3 and 4 in `read_roles`, before the existing per-marker loop, which is limited to `view < 3`:

```cpp
enum : uint8_t { CALLED = 1, BARE = 2 };  // how a view's expansion uses a callable marker, both for both
std::vector<std::vector<std::array<uint8_t, 2>>> uses;  // per piece and callable view, sized beside `roles`
// …
// In views 3 and 4 a callable marker the expansion calls is reported as the marker it expands to.
for (size_t i = 0; view >= 3 && i < probes[p].shape.size(); i++) {
    uses[p][i][view - 3] |= quoted == argument_marker(i)                    ? CALLED
                            : quoted == argument_marker(i, CALLABLE_MARKER) ? BARE
                                                                            : 0;
}
// … after the diagnostics loop, before the Unknown fill:
roles[p][i].called = uses[p][i][0] == CALLED;
roles[p][i].called_if_followed = uses[p][i][1] == CALLED;
```

The marking in `parse_macro_arguments`, after `call->preprocessor_split = true;`:

```cpp
// `(` follows a piece's last token where the expansion calls its argument, by the call's own `)` (spec 2.4).
size_t close = pieces.empty() ? 0 : pieces.back().end;
bool followed = close > 0 && (_tokens[close + 1].is("(") || _followed_tokens.contains(close));

for (size_t m = 0; m < pieces.size(); m++) {
    if (followed ? roles[m].called_if_followed : roles[m].called) {
        _followed_tokens.insert(pieces[m].end - 1);
    }
}
```

---

## Ordered Implementation Steps

1. **`src/parse/ast.h`.** Add `called` and `called_if_followed` to `MacroRole` ([:695](src/parse/ast.h#L695)) after `base`, and `followed` to `NamePath` after `by_c_name` ([:150](src/parse/ast.h#L150)), as in Public API. Check: `grep -n 'called_if_followed\|bool followed' src/parse/ast.h` gives two lines.

2. **`src/sema/c_headers.cpp`, the probe.**
    - After `ARGUMENT_MARKER` ([:91](src/sema/c_headers.cpp#L91)) add `CALLABLE_MARKER = "__cove_fn_"` with the doc comment `The function-like macro a role probe passes as argument i where it asks whether ( follows it: __cove_fn_0__.` Set `ROLE_VIEWS` ([:100](src/sema/c_headers.cpp#L100)) to 5.
    - `argument_marker` ([:1060](src/sema/c_headers.cpp#L1060)) takes `std::string_view prefix = ARGUMENT_MARKER`; its doc names the callable form.
    - `marker_structs` ([:1068](src/sema/c_headers.cpp#L1068)): in its loop, also append `"#define " + argument_marker(k, CALLABLE_MARKER) + "(...) " + argument_marker(k) + "(__VA_ARGS__)\n"` to a `defines` string; return `defines + "#line 1\n" + text + "\n"`. Rewrite its doc comment to say so.
    - `role_probes` ([:1214](src/sema/c_headers.cpp#L1214)): build `callable` beside `call`, with `argument_marker(i, CALLABLE_MARKER)` where `call` has a marker and nothing for an empty piece; append the lines `<name>3(void) { <callable>); }` and `<name>4(void) { <callable>)(); }`. Its doc comment says five functions and what views 3 and 4 hold.
    - `read_roles` ([:1244](src/sema/c_headers.cpp#L1244)): as Internal Structure. The existing per-marker loop gets `view < 3 &&` in its condition, so its Member branch (`view > 0`) never reads views 3 and 4. Its doc comment gains one sentence: in views 3 and 4 a marker reported by its argument marker is called and by its own name bare, and an argument is `called` (view 3) or `called_if_followed` (view 4) where every report of that view is called.
    - `role_word` ([:1079](src/sema/c_headers.cpp#L1079)) appends `"c"` and `"f"`; `read_role_word` ([:1091](src/sema/c_headers.cpp#L1091)) sets the facts from `part.find('c', 1)` and `part.find('f', 1)`. `std::stoul` of a Member's base stops at the letter. Update `role_word`'s doc comment.
    - Check: `make PROFILE=release` builds.

3. **The parser.** In `src/parse/parser_internal.h` add `#include <unordered_set>` and `_followed_tokens` before `_statement_start` ([:332](src/parse/parser_internal.h#L332)). In `src/parse/parse_expr.cpp`, `parse_macro_arguments` ([:515](src/parse/parse_expr.cpp#L515)) marks the tokens as in Internal Structure, and its doc comment adds that it records the tokens the expansion puts `(` after. In `parse_primary`, after the `generic_head` block ([:621](src/parse/parse_expr.cpp#L621)) and before the type arguments are parsed, add `name->name.followed = at("(") || _followed_tokens.contains(_pos - 1);`. Check: `grep -n '_followed_tokens' src/parse/*.cpp src/parse/*.h` gives four lines.

4. **`src/sema/resolve.cpp`.** At [:1621](src/sema/resolve.cpp#L1621) call `resolve_value_name(expr->name, expr->name.followed)`. In `resolve_call_arguments` ([:1694](src/sema/resolve.cpp#L1694)) delete `bool outer = std::exchange(_macro_argument, …);` and `_macro_argument = outer;` with the blank line after it. Delete the member `_macro_argument` and its doc comment ([:1976](src/sema/resolve.cpp#L1976)). Keep `_callee`, which `resolve_type_args` still reads. Check: `grep -n '_macro_argument' src/sema/resolve.cpp` prints nothing.

5. **`src/sema/check_expr.cpp`.** Delete the local check in `call_type` ([:1831–1839](src/sema/check_expr.cpp#L1831), the comment, `local`, `replacing` and its `if`). In `name_type`, before `if (path.local.decl != nullptr)` ([:924](src/sema/check_expr.cpp#L924)), add:

    ```cpp
    // A local or parameter prints as written, so a function-like macro replaces it where `(` follows it (spec 2.4).
    const Ident &name = path.segments[0];
    const CName *replacing = path.followed && path.local != LocalRef{} ? replacing_macro(_program, *_module, name, true)
                                                                       : nullptr;

    if (replacing != nullptr && replacing->function_like) {
        error(name.loc, macro_collision_message("'" + name.name + "'", *replacing, true));
    }
    ```

    Check: `make PROFILE=release` and `make lint` pass.

6. **The test, `tests/diagnostics/parenthesized_callees`.**
    - `callees.h`: append a blank line, `#define FWD(f, x) APPLY(f, x)` and `#define BOTH(f) (f(1) + sizeof f)`.
    - `main.cove`: replace the header comment's last line, `// name the module does not see; in another macro's argument it is left to that macro, but not in a call there.`, by:

        ```text
        // name the module does not see. In another macro's argument it expands where that macro's expansion puts `(` after
        // it, also through the macros the expansion passes it to and before a `(` after the call, and a local there is
        // replaced as at a call.
        ```

        Before `int main(void) {` add:

        ```cove
        int pass(int (*halve)(int)) {
            return APPLY(halve, 4);
        }

        ```

        After `int n = ID(use(TWICE));` add:

        ```cove
            int o = ID(TWICE);
            int q = BOTH(TWICE);
            int r = FWD(TWICE, 3);
            int s = ID(TWICE)(3);
            int t = APPLY(4 + TWICE, 3);
            int u = APPLY(ID(TWICE), 3);
            int (*v)(int) = ID(halve);
            int w = ID(ID(TWICE));
            int x = (ID(TWICE))(3);
        ```

        and make the `return` two lines:

        ```cove
            return a + b + c + d + e + half(2) + f + g + h + i + j + k + l + fourth(4) + m + n + o + q + r + s + t + u + v(2) +
                   w + x + pass(halve);
        ```

    - `expected.txt` becomes exactly (checker errors first, then `report_names`' findings, as today):

        ```text
        main.cove:36:18: error: 'halve' is called here, but 'callees.h' defines it as a function-like macro, which the C preprocessor expands at this call (spec 2.4)
        main.cove:44:16: error: 'get' is a method of 'struct P'; call it, as in 'x.get()' (spec 3.4)
        main.cove:55:26: error: 'quarter' takes 1 argument, but 2 were given
        main.cove:47:14: error: 'TWICE' names only a function-like macro, which C expands only where '(' follows its name (spec 2.4)
        main.cove:48:13: error: 'TWICE' names only a function-like macro, which C expands only where '(' follows its name (spec 2.4)
        main.cove:50:22: error: 'TWICE' names only a function-like macro, which C expands only where '(' follows its name (spec 2.4)
        main.cove:52:14: error: 'THRICE' names only a function-like macro, which C expands only where '(' follows its name (spec 2.4)
        main.cove:53:14: warning: 'quarter' is not visible here: 'wrapped.h' declares it, which 'wrapper.h' includes but does not make visible (spec 2.4)
        main.cove:54:26: warning: 'quarter' is not visible here: 'wrapped.h' declares it, which 'wrapper.h' includes but does not make visible (spec 2.4)
        main.cove:55:14: warning: 'quarter' is not visible here: 'wrapped.h' declares it, which 'wrapper.h' includes but does not make visible (spec 2.4)
        main.cove:56:20: error: 'TWICE' names only a function-like macro, which C expands only where '(' follows its name (spec 2.4)
        main.cove:57:16: error: 'TWICE' names only a function-like macro, which C expands only where '(' follows its name (spec 2.4)
        main.cove:58:18: error: 'TWICE' names only a function-like macro, which C expands only where '(' follows its name (spec 2.4)
        main.cove:64:19: error: 'TWICE' names only a function-like macro, which C expands only where '(' follows its name (spec 2.4)
        main.cove:65:17: error: 'TWICE' names only a function-like macro, which C expands only where '(' follows its name (spec 2.4)
        ```

    - Check: `make test ONLY='diagnostics/parenthesized_callees'` passes.

7. **Spec 2.4 (`docs/spec/2-modules.md`).**
    - Line 123: replace `In the argument of another function-like macro, which stands where that macro puts it, the name is left to C.` by: `In the argument of another function-like macro, the name is what that macro's expansion makes of it, as libclang tells for a call of the macro with marker arguments (below). It expands where the expansion puts '(' after it: in `APPLY(TWICE, 3)` with `#define APPLY(f, x) f(x)`, through the macros the expansion passes it to, as the last token of a longer argument, as in `APPLY(4 + TWICE, 3)`, and before a `(` that follows the call, as in `ID(TWICE)(3)` with `#define ID(x) x`. Anywhere else it is the declaration the macro hides, or the error above: in `ID(TWICE)`, in `(ID(TWICE))(3)`, and in `BOTH(TWICE)` with `#define BOTH(f) (f(1) + sizeof f)`, whose expansion also uses it without `(`.` (with backticks around the `(` of the second sentence, as the paragraph writes it).
    - Line 149: replace `a function-like one only where a `(` follows the name, at a call through a local, a parameter or a field, or a parameter declared `int cb(int)`` by `a function-like one only where a `(` follows the name: at a call through a local, a parameter or a field, where another macro's expansion puts `(` after a local or parameter passed to it, as `halve` in `APPLY(halve, 4)`, or at a parameter declared `int cb(int)``.
    - Check: `python3 tools/docs/prose_check.py docs/spec/2-modules.md` lists no sentence longer than before for these lines.

8. **`docs/rationale/checked-macro-calls.md`.** After the paragraph starting `So `lenght``, add: `A function-like macro's name in an argument expands only where the expansion puts `(` after it. Cove passes each argument once more as a function-like macro of its own, `#define __cove_fn_0__(...) __cove_arg_0__(__VA_ARGS__)`, which the preprocessor expands just where it would expand the real name. So `APPLY(TWICE, 3)` with `#define APPLY(f, x) f(x)` is valid, and `ID(TWICE)` with `#define ID(x) x` is an error, as C leaves `TWICE` unexpanded there.` In **Cost.**, add: `Those two views are two more lines of the same question.` In **Not chosen.**, add: `- Asking about the call with the real name in place of the marker: a question per name, and no answer for a macro that hides a function, as `isalpha`, which C takes expanded or not.`

9. **`ARCHITECTURE.md`.**
    - Item 2 (line 6): after `any other `parse_call_argument` (`parse_macro_argument`).` add: `Before it parses them, it records in `Parser::_followed_tokens` the last token of each piece whose role says the expansion puts `(` after it, `MacroRole::called`, or `called_if_followed` where `(` follows the call's `)`, in the source or because that `)` is such a token itself; `parse_primary` sets `NamePath::followed` on a name whose next token is `(` or whose last token is one of them.`
    - Item 3 (line 7): replace `(`resolve_value_name`'s and `check_bound`'s `expanded`: the name is all of `Resolver::_callee`, or stands in a function-like macro's argument, `Resolver::_macro_argument`, from the call's `Expr::preprocessor_split`, or before a type macro's arguments)` by `(`resolve_value_name`'s and `check_bound`'s `expanded`: the name's `NamePath::followed`, item 2, or before a type macro's arguments)`.
    - Item 4 (line 8): after `and `name_type` an enumerator its `enumerator_type`.` add: ``name_type` reports a local or parameter whose `NamePath::followed` is set and that a function-like macro of the module's C file replaces (`replacing_macro`, `macro_collision_message`), as the preprocessor expands the macro there.`
    - Item 6 (line 10): replace `` `role_probes` writes three functions on three lines that call the macro with the markers `__cove_arg_<i>__` undeclared, declared as values of `struct __cove_of_<i>` and as its typedefs,`` by `` `role_probes` writes five functions on five lines that call the macro with the markers `__cove_arg_<i>__` undeclared, declared as values of `struct __cove_of_<i>` and as its typedefs, then twice with the callable markers `__cove_fn_<i>__`, which `marker_structs` defines before a `#line 1` as `#define __cove_fn_<i>__(...) __cove_arg_<i>__(__VA_ARGS__)`, the second time with `()` after the call,``; and replace `a Member of argument `k`, none Other, and the callee itself undeclared Unknown for every piece.` by `a Member of argument `k`, none Other, and the callee itself undeclared Unknown for every piece; in the callable views a marker reported by its argument marker is called and by its own name bare, and `MacroRole::called` and `called_if_followed`, a `roles` word's `c` and `f`, hold where every report of the view is called.`

10. **`.agents/ssot`.**
    - `checked-names.md`, Decisions: add `The user's request of 2026-12-23 (`plans/implemented/macro-argument-callees.md`): make `ID(TWICE)` exact. A name in another function-like macro's argument is no longer left to C: it expands where that macro's expansion puts `(` after it, which libclang tells.` Plan choices, the callee bullet: replace `in another function-like macro's argument (`Resolver::_macro_argument`, a call the parser split as the preprocessor does) it stays the macro, as only the expansion tells whether `(` follows it.` by `in another function-like macro's argument it expands where the expansion puts `(` after it, which the role question's views with callable markers tell (`MacroRole::called`, `called_if_followed`) and the parser marks on the name (`NamePath::followed`), the one fact both the resolver and the checker's rule for a local a function-like macro replaces read.` Known gaps: add the two gaps of Non-Goals, `APPLY(APPLY, 3)` and `APPLY(p.at, 1)`, each with what the C compiler then does.
    - `macro-calls.md`, Plan choices, the Roles bullet: replace `a probe calls the macro with one marker per piece, in three views (undeclared, values of marker structs, typedefs of them), and libclang 20's diagnostic texts say how each marker is looked up: a type, a value, a member of another argument, or nothing.` by `a probe calls the macro with one marker per piece, in five views (undeclared, values of marker structs, typedefs of them, and twice callable markers, function-like macros expanding to the argument marker, the second time with `()` after the call), and libclang 20's diagnostic texts say how each marker is looked up: a type, a value, a member of another argument, or nothing, and whether the expansion puts `(` after it at each use.`
    - `c-headers.md`, the Macro collisions bullet: after `An object-like macro counts anywhere, a function-like one before `(`` add `, also one another macro's expansion puts after a local passed to it (`NamePath::followed`)`.
    - `README.md`, the Checked names line: after `a callee's name in parentheses the same callee;` add ` a function-like macro in another macro's argument expanding where the expansion puts `(` after it (2026-12-23);`.

11. **Verification**, as below.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `tests/diagnostics/parenthesized_callees/callees.h` |
| Modify | `tests/diagnostics/parenthesized_callees/main.cove` |
| Modify | `tests/diagnostics/parenthesized_callees/expected.txt` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/rationale/checked-macro-calls.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/checked-names.md` |
| Modify | `.agents/ssot/macro-calls.md` |
| Modify | `.agents/ssot/c-headers.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

With `callees.h` of the test (`TWICE`, `APPLY`, `ID`, `FWD`, `BOTH`, and `halve` both a function and a macro). All rows are in the diagnostics test of step 6.

| Use | Result |
|---|---|
| `APPLY(TWICE, 3)` | valid, binds the macro (unchanged) |
| `FWD(TWICE, 3)` | valid |
| `ID(TWICE)(3)` | valid |
| `APPLY(4 + TWICE, 3)` | valid |
| `APPLY(ID(TWICE), 3)` | valid |
| `int (*v)(int) = ID(halve);` | valid, binds the function `halve` the macro hides |
| `ID(TWICE)` | `'TWICE' names only a function-like macro, …` |
| `BOTH(TWICE)` | the same |
| `ID(ID(TWICE))` | the same |
| `(ID(TWICE))(3)` | the same |
| `ID(use(TWICE))` | the same (unchanged) |
| `APPLY(halve, 4)`, `halve` a parameter | `'halve' is called here, but 'callees.h' defines it as a function-like macro, …` |
| `halve(4)`, `halve` a parameter | the same (unchanged) |
| `(TWICE)(3)`, `TWICE;` | Unexpanded (unchanged) |

The valid rows also compile and run: in a prototype, a program printing `APPLY(TWICE, 3)`, `FWD(TWICE, 3)`, `ID(TWICE)(3)`, `APPLY(4 + TWICE, 3)`, `APPLY(ID(TWICE), 3)` and `ID(halve)(8)` printed `6 6 6 10 6 4` under `cove run` (manual check, step 11).

---

## Verification

- Step 6's test: in a scratch copy of the directory, `<worktree>/build/release/cove emit main.cove` prints exactly `expected.txt`'s lines; `make test ONLY='diagnostics/parenthesized_callees'` passes.
- Manual: a scratch file importing `callees.h` that uses the six valid rows of Expected Behaviour in `io::printf` runs under `cove run` and prints `6 6 6 10 6 4`.
- Targeted checks: `make test ONLY='diagnostics/* errors/* run/*macro* run/c_* std?debug project/test_vscode project/test_c_header_cache'`. The prototype passed all of them (431 checks), `std debug` included, so std's and glibc's macro calls are unaffected.
- `make lint` passes (the prototype's did).
- Size: with `<base>` the commit the branch starts from, `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 52, and `git diff <base> -- src/ | grep -c '^+[^+]'` at most 80. `git diff --stat <base> -- lib/ editors/` prints nothing.
- Before calling the branch done: one full `make test` through the guard; `make test-checked` once on the stack's tip, as CLAUDE.md says for a stack that changes `src/`.

---

## Documentation Impact

- Spec 2.4 (step 7); `docs/rationale/checked-macro-calls.md` (step 8); `ARCHITECTURE.md` items 2, 3, 4 and 6 (step 9); `.agents/ssot` (step 10).
- Unchanged: spec 3.4, which describes callees in parentheses and points to 2.4; `README.md`, `docs/tour.md` and `docs/from-c.md`, which do not describe names in macro arguments; `docs/std/` and `docs/api/`, as `lib/` does not change.

---

## Potential Challenges

- **The `#line 1` after the defines.** It must come after every `#define` line and right before the marker structs' line, so that line 1 is the structs and the first view is line `ROLE_PROBES_START` (2), as today.
- **The existing Member branch.** It reads `view > 0`; without `view < 3` in its loop it would take a called marker in views 3 and 4 as a member.
- **The Unknown fill.** Set the two facts before `std::ranges::fill(roles[p], MacroRole{MacroRole::Unknown})`, which then clears them for an unknown callee, whose arguments are not resolved anyway.
- **`expected.txt` order.** The `halve` error at line 36 comes from the checker, so it prints first, before `report_names`' findings, which keep line order.

---

## Critical Files

- [src/sema/c_headers.cpp:1214](src/sema/c_headers.cpp#L1214) `role_probes`, [:1244](src/sema/c_headers.cpp#L1244) `read_roles`, [:1068](src/sema/c_headers.cpp#L1068) `marker_structs`, [:1079](src/sema/c_headers.cpp#L1079) `role_word`: the precedent this plan extends.
- [src/sema/c_headers.cpp:4825](src/sema/c_headers.cpp#L4825) `CReader::macro_roles`, which asks the question, and [:4301](src/sema/c_headers.cpp#L4301) `HeaderReader::ask`, whose digest of the snippet keys the cache.
- [src/parse/parse_expr.cpp:503](src/parse/parse_expr.cpp#L503) `parse_macro_arguments`, [:571](src/parse/parse_expr.cpp#L571) `parse_primary`, [:295](src/parse/parse_expr.cpp#L295) `parse_postfix_tail`, which recognizes a macro call.
- [src/sema/resolve.cpp:736](src/sema/resolve.cpp#L736) `bind_c_name`, [:881](src/sema/resolve.cpp#L881) `check_bound`, [:1022](src/sema/resolve.cpp#L1022) `resolve_value_name`, [:1615](src/sema/resolve.cpp#L1615) `resolve_expr`, [:1694](src/sema/resolve.cpp#L1694) `resolve_call_arguments`.
- [src/sema/c_headers.cpp:4659](src/sema/c_headers.cpp#L4659) `replacing_macro`.
- [src/sema/check_expr.cpp:900](src/sema/check_expr.cpp#L900) `name_type`, [:1810](src/sema/check_expr.cpp#L1810) `call_type`.
- `tests/diagnostics/parenthesized_callees/`, the test of merge 284d093d.

---

## Non-Goals

- **A macro passed to itself while it expands,** as `APPLY(APPLY, 3)`, or to a macro its own expansion goes through (`FWD(FWD, 3)`). C leaves such a name unexpanded (C23 6.10.5.4), so clang reports `use of undeclared identifier 'APPLY'`, while `cove check` passes, as it does today. A callable marker is a macro of its own, so the probe cannot show it. It becomes a known gap in `checked-names.md`.
- **A member a macro argument ends with,** as `at` in `APPLY(p.at, 1)` with `#define at(i) v[i]`: the expansion makes it the member call `p.at(1)`, which spec 2.4 reports at `q.at(1)`. `NamePath::followed` marks names, not members, so it passes `cove check`, as today, and becomes a known gap.
- **A builtin in a macro argument,** as `ID(__builtin_trap)`. Its known gap stays, and `Checker::_macro_argument` with it.[^checker-argument]
- **Names inside a macro's replacement text,** which stay C's (checked-names.md's first known gap).

---

## Addendum: Prototype

A prototype of steps 1 to 5 was built on main at 284d093d and discarded. It measured 48 added code lines and 62 added lines in all in `src/`, and 24 deleted lines (`c_headers.cpp` 40 of the added lines, `check_expr.cpp` 9 against 10 deleted, `resolve.cpp` 1 against 8 deleted), before the doc-comment updates that steps 2 and 3 ask for. It gave step 6's `expected.txt` verbatim, passed the targeted checks of Verification and `make lint`, and ran the valid rows as Expected Behaviour says.

---

## Notes

[^prototype]: See the Addendum: the prototype gave the counts and every test result this plan quotes.

[^probe-texts]: Checked with clang 20.1.2, the version Cove links, on the command line: `ID(__cove_fn_0__);` reports `use of undeclared identifier '__cove_fn_0__'`; `ID(__cove_fn_0__)(0);`, `APPLY(…)` and `FWD(…)` report `__cove_arg_0__`, with `__cove_fn_1__` for `x`; `BOTH(…)` reports both; `AP2(f, g)` with `#define AP2(f, g) f(g(1))` reports both argument markers. Cove's libclang reading uses `-std=c2x` (`C_STANDARD_FLAG`, [src/main.cpp:116](src/main.cpp#L116)), under which a called marker gives `use of undeclared identifier` too; a user's `-std=c17` gives `call to undeclared function` instead. Views 3 and 4 read any error that quotes a marker, whatever its text, so the `-std` does not matter. The callable marker keeps its arguments, `(__VA_ARGS__)`: one that dropped them would hide a marker passed inside, as `g` in `AP2`, since clang expands an argument only where the replacement uses it. Defining the existing markers of views 0 to 2 as macros was rejected: it changes their answers, as `#define FNPTR(T) T (*)(void)` would read `T` as called.

[^why-view-4]: `ID(TWICE)(3)` is valid C: `ID`'s expansion ends with `TWICE`, and the preprocessor takes the source's `(3)` after it. View 3 alone would make it an Unexpanded error. View 4 tells it apart from `ID(TWICE);` without a question of its own.

[^cost]: The question count stays the same, one per macro and shape. Timed with clang 20 on the command line against a precompiled header of ten system headers, a role question's parse took 22.0 ms with an empty file, 24.1 ms with three views and 24.8 ms with five, so at most about 0.7 ms more per question. A cold `cove check` of a file importing fourteen std modules asks 44 role questions; it took 5.36 to 5.99 s before and 4.49 to 5.45 s with the prototype, so the difference is below the noise. The largest answers file in this machine's header cache holds 22 role questions.

[^token-rule]: The last token of a piece, not a bare-name argument, is what the preprocessor's lookahead sees. `APPLY(4 + TWICE, 3)` expands to `4 + TWICE(3)`, valid C, and `APPLY((TWICE), 3)` to `(TWICE)(3)`, which is not. A call nested in an argument is followed when its `)` ends a called piece, as in `APPLY(ID(TWICE), 3)`, where the preprocessor substitutes `ID`'s result `TWICE` before `(3)`.

[^callee]: `expr == _callee` and "the next token is `(`" differ only for a call with type arguments, `f<int>(x)`. No macro is involved there: a macro name is no generic, and C would read its `<` as an operator.

[^checker-argument]: The builtin rule needs a different answer than the preprocessor's: clang accepts a builtin in parentheses as a callee, so `CALL((__builtin_trap))` with `#define CALL(f) f()` is valid C, while its last token is `)`. Using `NamePath::followed` there would turn that silent pass into a false error. Making the builtin rule exact is left to a plan of its own.

[^local-move]: The local check read "the callee of this call", which is "the next token is `(`" for a name. Moved onto `path.followed`, the same lines also cover a local that a macro's expansion calls. Every name reaches `name_type` through `used_name_type`, its only caller.

[^cache]: The answers cache keys each question by a digest of its text ([src/sema/c_headers.cpp:4301](src/sema/c_headers.cpp#L4301) `ask`), which the new views change, and the cache's identity includes the digest of the cove executable (`reader_identity`, [src/sema/c_headers.cpp:4778](src/sema/c_headers.cpp#L4778)). An old `roles` line is never read by the new binary.

---

## Implementation Notes

- **The design was replaced (user instruction, 2026-12-23).** The plan's callable views, and then a model with stand-in macros that drop their arguments, were each audited and each round found a new scenario they answered wrongly: `APPLY(CALL3, TWICE)`, `APPLY(DROP, TWICE)` and `JOIN(TWICE, (3))` in round 1, `APPLY(CALL3, ID(TWICE))` and `JOIN(TWICE, PAREN3)` in round 2. Root cause: a stand-in models what the preprocessor does with an argument's written tokens, while what another argument expands to decides too. The user asked to stop patching cases, to find why they keep coming and fix that root, and so to ask the preprocessor itself rather than model it. Now the parser asks, for each outermost macro call whose arguments hold a function-like macro's name that no `(` follows (`Parser::note_argument_uses`), one question (`CReader::macro_expansions`): the call as the generated C prints it (`printed_text`), with a `(…)` after it, and once per such name with its token replaced by `__cove_name_<i>__`, an alias macro, each stringized in a failing `_Static_assert`, whose message libclang reports. `copy_uses` reads each copy of the name, so a name both called and left bare, as in `BOTH(halve)`, counts as both (`MacroUse`). Audit round 1 replaced a count of the name in the two expansions with a marker before each copy, and audit round 2 replaced that with the alias and the printed spelling (both below). The role probe, `NamePath::followed`, `MacroRole::called`, `called_if_followed`, the stand-in views, `PAREN_START` and the Nested uses are gone: `role_probes` is main's again.
- **Readers.** The fact is `Expr::uses`, set by `Parser::token_uses` on a name and on a member. The resolver expands a function-like macro where it holds no `Bare`. The checker reports a local a function-like macro replaces where it holds `Called` (`used_name_type`), looks a member up as called there (`member_type`), so `check_written_member` reports `APPLY(q.at, 1)` as it reports `q.at(1)`, and warns at a name or member whose uses are `Untold` (`warn_untold`, from `check_expr`), in place of the plan's silence. The warning is a function of its own: as an `if` inside `check_expr` it changed the paths the Static Analyzer explores, which then lost `is_unknown`'s null test in `find_member` and failed `make lint` with a null dereference that cannot happen. The `UntoldExpansion` finding of the stand-in model is gone.
- **Known gaps closed.** `APPLY(APPLY, 3)` is the Unexpanded error, as `APPLY` stays a name in its own expansion, since audit round 2 with a warning that Cove cannot tell whether C expands it (below). The member gap, `APPLY(p.at, 1)`, is closed by the member rule above, as the coordinator asked: apply the existing rule where the answer tells exactly. Both were kept as known gaps by the user's decision of 2026-12-23; `checked-names.md` records them closed. Where the answer is `Untold`, a member is looked up as not called, after the warning.
- **One scanner of a C text's identifiers (user decision, 2026-12-23).** Counting names in an expansion needs a reader that skips literals and numbers, which the unused-imports pass (`text_words`) and the resolver (`note_written_text`) each had by hand. The user chose to share one, `c_identifiers` in `src/support/source.cpp`, in a commit of its own before the feature. It also fixes two small faults of the old copies: the resolver's read words inside literals, and both skipped the character after a word, so a literal after a prefix as `L"x"` was read as words.
- **Budget (user decisions, 2026-12-23), passed after audit round 1.** The budget was first raised to about 80 added code lines and about 115 in all for the stand-in model's cannot-tell warning, then, for this design with the shared scanner, to about 96 added code lines. Round 1 found it at 95 code lines for the feature commit. Its fixes brought the feature commit to 138 added code lines and 240 in all, blank lines included, and 12 and 24 removed; the scanner commit adds 40 code lines and 58 in all, and removes 26 and 38. Together: 178 code lines added and 38 removed, 298 lines added and 62 removed. The user approved about 138 added code lines for the feature commit on 2026-12-23, after the overrun was reported before the follow-up round, with the member gap closed beyond the plan's scope. The round's fixes add 73 code lines and remove 25: the per-copy reading and its check (about 25), the pp-number rule (5), `printed_macro` (6), the question's defines (8), and lines the wider signatures wrap. Audit round 2's root fix (below) adds 56 code lines and removes 31, so the feature commit added 163 code lines. The first round of the restarted audit's fixes add 32 code lines and remove 19, so the feature commit now adds 178 code lines and 313 in all, and removes 14 and 27: 40 code lines past the approved 138, which the report put to the user before the audit went on: the user approved about 178 added code lines for the feature commit (user decision, 2026-12-23). Together with the scanner: 218 code lines added and 40 removed, 371 lines added and 65 removed.
- **`Resolver::_callee`'s doc comment** dropped its clause that a function-like macro expands only where the name is all of the callee: `_callee` now serves only `resolve_type_args`. The plan did not list the line.
- **Spec 2.4.** The macro-argument rule is its own list item after the call item's sub-list, so the paragraph stays readable. The rationale says why the preprocessor is asked, and its Not chosen list names the stand-in model.
- **Test-first.** The plan's step 6 rows were written before the code, and the rows added since before their fixes, but for the stand-in model's `JOIN(TWICE, (3))` and `JOIN(ID(TWICE), (3))`, added with their code, whose failing run was not watched. The audit rounds' rows of the stand-in model stay as the grid: `APPLY(CALL3, TWICE)`, `APPLY(ID, TWICE)(3)`, `APPLY(DROP, TWICE)`, `APPLY(APPLY(ID, TWICE), 3)`, `AP2(ID, TWICE)`, `JOIN(TWICE, (3))`, `JOIN(ID(TWICE), (3))`, `JOIN(TWICE, 3)`, `APPLY(CALL3, ID(TWICE))`, `BOTH(halve)` and `APPLY(CALL3, halve)`. The rows for this design: `JOIN(TWICE, PAREN3)` and `JOIN(TWICE, ID((3)))`, valid; `APPLY(APPLY, 3)`, the Unexpanded error; a local `halve` in `JOIN(halve, PAREN3)`, the collision error. Run on the stand-in build, the grid gave the predicted differences: `APPLY(CALL3, halve)` became an error, not a warning, and the five warning rows lost their warnings. In `tests/diagnostics/member_macro_calls`, `APPLY(q.at, 1)`, `APPLY(po->twice, 3)` and `ID(o.twice)(4)` are the member error and `ID(o.twice)` is none; the first failed as predicted, with `'struct pt' has no member named 'at'`.
- **Verification.** Targeted checks (`diagnostics/* errors/* run/* project/test_vscode project/test_c_header_cache project/test_index std?debug`) pass, as do `make lint` and the docs site's strict build. A scratch program runs the valid rows `APPLY(CALL3, TWICE)`, `APPLY(ID, TWICE)(3)`, `APPLY(DROP, TWICE)`, `APPLY(APPLY(ID, TWICE), 3)`, `AP2(ID, TWICE)`, `JOIN(TWICE, (3))`, `JOIN(ID(TWICE), (3))`, `APPLY(CALL3, ID(TWICE))`, `JOIN(TWICE, PAREN3)`, `JOIN(TWICE, ID((3)))` and `APPLY(CALL3, use)` through a parameter: `6 6 0 6 2 6 6 6 6 6 3`. The `Untold` path was also run once with the question's answer forced empty: each name and member in question got the warning, and nothing else changed but `APPLY(q.at, 1)`, which also got `'struct pt' has no member named 'at'`, the lookup above. A test row reaches it: `JOIN(TWICE, LP)` with `#define LP (`, whose stringized expansion does not balance, so libclang gives no message (audit round 1 found the earlier note, which said no test reaches it, wrong). clang prints a `_Static_assert` message whole, at 2,600 characters too, with its literals' escapes, and every question is parsed with `-ferror-limit=0`, so a call with many names loses none.
- **Audit round 1 (fresh, on this design), fixed.** Each fix with the rule it restores and its readers:
    - **B1, a count stood in for each copy's fate.** `stays`, the name's count in the real expansion less that in the replaced one, was wrong where a called copy's expansion puts the name back, as glibc's `tolower` at `-O2` and `#define SELF(c) (0 ? SELF(c) : (c))`, and where a called copy takes another token of the name as its argument, as `TWO(DROPN, (DROPN))` with `#define TWO(f, a) f a + f`. Rule: each copy of the asked token is observed, behind the marker its stand-in macro expands to, and read by the token after it; where the marker changed the expansion or what follows is ambiguous, `Untold`. Readers: `token_uses`, so the resolver, `used_name_type`, `member_type` and `warn_untold`, all through `Expr::uses`, whose meaning is unchanged. One case stayed a known gap, a called copy whose expansion is empty followed directly by the same name from elsewhere; audit round 2 closed it.
    - **B2, two rules chose the printed names.** The scan asked only where `function_macro` gave a macro, which a Cove declaration of the name hides, while both checker rules decide by `replacing_macro`, so a local or member spelled like a Cove declaration and a header macro, as `twin` and `at` through `import util { … }`, was not asked about. Rule: one source, `replacing_macro`, through `TypeOracle::printed_macro`; `function_macro` stays for `m::name`, which the generated C prints without `m::`.
    - **B3, the scan stopped before the `(…)` after the call** that the question holds, so `ID(APPLY)(TWICE, 3)` was a false error. Rule: the scanned tokens are the question's; tokens that `(` follows or that start `m::` are skipped as before, and names that an outer call noted keep its answer.
    - **B4, `c_identifiers` read a digit separator's `'` as a character literal**, so `SUM3(1'000, TWICE, 'a')` lost `TWICE`. Rule: a pp-number runs through `.` and a digit separator (C23 6.4.8), its exponent's sign starting another number, which holds no identifier either. Readers: `note_argument_uses`, `note_written_text` and the unused-imports pass, which all want C's identifiers; this is folded into the scanner commit.
    - **B5, B6:** the `Untold` row above, and test rows for each scenario first: in `parenthesized_callees` the local `SELF`, `TWO(DROPN, (DROPN))`, `ID(APPLY)(TWICE, 3)`, `ID(APPLY)(halve, 4)` with a local, `SUM3(1'000, TWICE, 'a')`, `JOIN(TWICE, LP)`, `STR(TWICE)`, `CAT(TWICE, )`, `APPLY(macros::TWICE, 3)`, `macros::ID(macros::TWICE)` and a local `twin` beside `util`'s function `twin`; in `member_macro_calls` `APPLY(po->isdig, 3)` and `util`'s function `at` beside `APPLY(q.at, 1)`. On the round's build the rows of B1 to B4 gave the predicted wrong or missing diagnostics, and the others already passed.
    - **B7, B8:** `resolve.cpp`'s comment cited `Checker::name_type` for the warning, now `warn_untold`; the line totals above now count blank lines, as the plan's budget does.
- **Audit round 2 (follow-up), root fix (a deviation, under _Findings that keep coming_).** The round found three new scenarios the round-1 design answered wrongly: with `#define NONE(x)` and `#define J2(f, a) f a NONE`, a local `NONE` in `J2(NONE, (1))` was silent; with `#define pick(a) pick_impl(a)`, `APPLY(pick, 1)` got a false cannot-tell warning; `JOIN(twin, LP)` with `util`'s function `twin` was asked about, and `FA(TWICE, twin(3))` with `#define FA(f, a) ((void)(a), f a)` passed, where C fails. Root causes, two pieces of information the question approximated:
    - **Which tokens are the copy.** A marker before each copy showed where a copy starts, not what C made of it, so the reader guessed from the token after the marker, and each guess had a counter-example (an empty expansion followed by the name, an expansion that starts with a longer name). Root fix: the token is replaced by an alias, `#define __cove_name_<i>__(...) __cove_called__ <name>(__VA_ARGS__)`, so a copy C does not call stays the alias, `Bare`, and each copy C calls leaves `__cove_called__` before what the macro made of the call, `Called`. A copy `##` pastes into another name counts as neither. `Untold` stays where libclang gives no expansion and where the expansion without the markers is not the real one. Where the name and `(` follow `__cove_called__`, C calls the name, `Bare`, but whether the macro expanded there is `Untold`: a call C leaves as it is inside the macro's own expansion, as `APPLY(APPLY, 3)`, looks the same as a macro whose expansion starts with its own call. An end marker after the call was tried and dropped: it stood between a call's expansion and a `(` after it, so `APPLY(ID, TWICE)(3)` read as cannot-tell.
    - **What the generated C prints.** The question spelled the call as written, while the generated C prints a module-level Cove declaration's name as its C name, without `m::`. Root fix: `printed_text` spells the question's tokens as the backend prints them, through `TypeOracle::printed_name` (`find_unqualified`, or the one declaration `exported_declarations` gives for `m::name`); a local's (the parser's `_scopes`), a member's and any other token stay as written. The names asked about are those whose printed spelling a function-like macro replaces (`printed_macro`), so `function_macro`'s branch for `m::name` is gone, and an imported Cove `twin` is not asked about. A method call stays as written in the question, while C calls the method's C function; it differs only where a header's function-like macro has the method's name, which the member-call rule already reports as an error.
    - **The warning's text** said libclang gave no expansion, also where the expansion does not tell; it now says that libclang's expansion of the call does not show it, and spec 2.4's local sentence says the same.
    - **Rows, first:** in `parenthesized_callees`, `APPLY(choose, 1)` with `#define choose(a) choose_impl(a)`, valid, and through a local, the collision error; `PX(TWICE)` with `#define PX(f) (CAT(MY, f) + f(1))` and `#define MYTWICE 5`, the warning; `APPLY(twin, 2)` with `util`'s `twin`, valid; `FA(TWICE, twin(3))`, the Unexpanded error; a local `NONE` in `J2(NONE, (1))`, the collision error. On the round-2 build each gave the predicted wrong answer. A scratch program runs `APPLY(choose, 1)`, `APPLY(twin, 2)`, `APPLY(TWICE, 3)`, `APPLY(ID, TWICE)(3)`, `APPLY(APPLY(ID, TWICE), 3)`, `FA(TWICE, (twin(3)))` and `APPLY(twin2, 5)` through a parameter: `1 2 6 6 6 6 5`. `G3(NOP, NOP)` with `#define G3(f, g) f(1) + g` is the Unexpanded error at the second `NOP`, where C fails.
- **The restarted audit, round 1 (fresh, on the root fix), fixed.** Each fix with the rule it restores and its readers:
    - **B1, the question's layout changed `__LINE__`.** Each call stood on its own line, so a macro that expands `__LINE__`, `assert` among them, never matched the real expansion and every name read `Untold`; glibc's `major` and `minor` as locals in an `assert` warned. Rule: every call of the question stands at a `#line 1`, so `__LINE__` and `__FILE__` expand alike in each, and `read_answer` takes an expansion by the index after `EXPANSION_TAG` at the start of its message, not by its line (`EXPANSIONS_START` is gone). Readers: `macro_expansions` and the answers cache, whose `expansion <index> <text>` lines are unchanged. Only a message with the tag fills `expansions`, which also settles the earlier advisory that any failing `_Static_assert` filled them. `__COUNTER__` still counts on between the calls; a known gap in `checked-names.md` records its warning.
    - **B2, a doubled diagnostic for `APPLY(APPLY, 3)`.** Where the name and `(` follow the marker, C calls the name either way, so `Bare` is exact; whether the macro expanded there is read only by a local's rule (`used_name_type`) and a member's (`member_type`). Rule: `Untold` beside `Bare` stays only for a local's or a member's name (`Parser::local_or_member`, which `printed_text` now shares). The Unexpanded error's text no longer says C expands the macro wherever `(` follows; after the follow-up round it is `'X' names only a function-like macro, and C leaves it a name here, which nothing declares`, true also where the macro's expansion starts with its own call, as `APPLY(SELFC, 3)` with `#define SELFC(x) SELFC(x)`, where C expands it and calls the name. `string_pieces`, spec 2.4's example and `checked-names.md` follow it.
    - **B3, a call of a macro without parameters was not asked about**, so `G0()(TWICE, 3)` with `#define G0() APPLY` was a false error. Rule: every counted call asks, its range taken from the `(` just read, not from its first piece.
    - **B4, no cold/warm check of the `expansion` cache lines.** `test_c_header_cache.sh` now runs `parenthesized_callees` cold and warm, as it does the other answer kinds.
    - **Docs the redesign left stale:** `checked-names.md`'s marker sentence, and the doc comments of both `macro_expansions`, which said the calls are as written. Long lines and a missing blank line in `encoded` were rewrapped.
    - **Rows, first:** `AT(TWICE, 3)` with `#define AT(f, x) (f(x) + __LINE__)`, valid; `CNT(TWICE, 3)` with `__COUNTER__`, the warning; `G0()(TWICE, 3)`, valid; a local `SELFC` in `APPLY(SELFC, 3)` with `#define SELFC(x) SELFC(x)`, the warning. On the round's build `AT` warned, `G0()` was the false error and `APPLY(APPLY, 3)` had both diagnostics, as predicted. The reviewer's `assert(major >= 1 && minor >= 0)` with `sys/sysmacros.h` now checks clean.
    - **Not changed (ADVISORY):** `substr(1)` in `note_argument_uses` drops `printed_text`'s leading space without a comment.
- **The user's answers after that round (user decisions, 2026-12-23).** `APPLY(APPLY, 3)` stays the Unexpanded error alone, and a local in that place keeps the cannot-tell warning, without a question that echoes the call's arguments to tell the two cases apart. A call through an object-like macro that names a function-like one, as `AP(TWICE, 3)` with `#define AP APPLY`, stays out of scope, a false Unexpanded error as on main, recorded as a known gap in `checked-names.md`. The user also set a limit for the remaining rounds: a finding that is another case where the question differs from the real compilation, or any new scenario class, is reported with its root cause rather than answered by growing the design; only plain bugs inside the model are fixed.
- **Rebased onto main 34f1f94b.** Main's `call_type` change (a called local a function-like macro replaces is taken as the macro's call, its arguments checked by their roles, the call unknown) met the move of that local's error to `used_name_type`: `call_type` keeps main's handling and no longer reports, as `used_name_type` does; ARCHITECTURE.md item 4 says both.
- **The restarted audit, round 2 (follow-up).** B1, B3, B4 and B5 closed; B2 partial: the reworded Unexpanded error said C does not expand the name, which is wrong where the macro's expansion starts with its own call. Fixed with one text true in every Unexpanded case (above), the row `APPLY(SELFC, 3)` with no declaration of `SELFC` written first and seen to give the wrong text; and `checked-names.md` still quoted the old text, now the new one. Not changed (ADVISORY, a decision for the user under the limit above): `#define __COUNTER__ 0` in the question's macros would make `__COUNTER__` exact; the tag string is built per diagnostic.
- **The restarted audit, round 3 (final): stopped on one open finding, by the user's limit.**
    - **B1, open: the question is not the generated C where the backend lowers a value argument.** `printed_text` changes only module-level names to their C names, while the backend prints a value argument lowered, after checking, by its types: `po?.twice` as `((cove_n = po) ? cove_n->twice : nullptr)`, `ps?.a ?? 0` likewise, an operator trait's `a + b` as a call, `s[i]` as a slice call, a method call as its C function, named and default arguments reordered. So `APPLY(po?.twice, 3)` with a header's `twice` macro is a false member error, which main does not give; `FA(TWICE, ps?.a ?? 0)` is a false Unexpanded error; and `FA(halve, ps?.a ?? 0)` with a local `halve` passes silently while C calls the macro. Root cause: the question needs the call as the backend prints it, which exists only after the checker types the arguments, while the parser asks before that; round 2 of the first audit (a Cove declaration's name as its C name) was another case of the same space. Exact fix: ask after checking, from the backend's printing of the call, which moves the expansion question and the resolver's decision for these names out of the parser, a stage restructure. Not fixed, by the user's limit for these rounds; the documents that say the question is the generated C are left as they are until the user decides.
    - **B2, fixed:** the member case of the cannot-tell warning had no test; `member_macro_calls` gets `CNT(o.twice, 1)` with `__COUNTER__` and `APPLY(so.SELFT, 3)` with `#define SELFT(x) SELFT(x)`, each the warning.
    - **B3, fixed:** a line of 133 characters and a `return` without a blank line before it in `parenthesized_callees/main.cove`.
    - Not changed (ADVISORY): `plain(marked, " ", "")` could be `std::erase`; `local_or_member` does not count `?.`, which B1 covers; three spellings of a macro call for libclang, which one printer after checking would replace.

- **Finished by the follow-up plan (2026-12-23).** The user asked for the exact fix of the final round's B1: `plans/implemented/macro-expansion-after-checking.md` moved the expansion question to the backend, which asks it from the call it prints, after checking, and settles each name in one place (`settle_expansion`). Its code folded into this branch's feature commit and its documents into the two document commits; the parse-time question, `Expr::uses` as the parser set it and the checker's three readers of it are gone. Its Implementation Notes give what changed against the notes above, among them that `APPLY(q.at, 1)` with a struct that lacks the member is again the error that it has none, a known gap left for the user's decision.
