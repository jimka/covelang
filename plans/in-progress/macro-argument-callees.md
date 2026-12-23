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
