---
depends-on: [release-lto, generic-results, const-self, std-error, std-io-errors, std-mem, std-vec, std-pool, string-update]
---

# Forced Inlining of Generic Calls — Implementation Plan

## Overview

`[[inline]]` before a statement forces the C compiler to inline the statement's Cove calls (spec 7.5). Today it refuses a generic callee, because "each module already has its own copy" ([src/sema/check_inline.cpp:45](src/sema/check_inline.cpp#L45)). A copy in the module lets the C compiler inline a call but does not make it: with 80 `push` sites in one loop, gcc left 23 of them as calls although `push` is written `inline`.

This plan lets `[[inline]]` force a generic call. The call calls a second copy of the generic for its type arguments, an *always-inline copy*, marked `gnu::always_inline` as the existing always-inline copies are. Unmarked calls keep the ordinary copy. The plan also documents two performance patterns: force the fast path and not the growth path, and split off a recursion's base case.

**Budget, hard:** at most 30 net lines of code in `src/` (no comments or blank lines) and at most 50 net lines in all. The prototype took 19 and 35.[^prototype] If the implementation needs more, stop and report.

Line numbers are those of `d83ec6f`. `std-pool` and `string-update` land before this plan and change some of the documents, so find each passage by its quoted words.

---

## Decisions Made by the User

On 2026-11-22 the user was given four recommendations and answered "Ok, go with the recommendations, and make the suggested plan.":

1. Keep the rule that Cove inlines nothing itself.
2. A small feature lets `[[inline]]` force a generic call's copy, reusing the existing `always_inline` mechanism.
3. The same plan documents the base-case pattern and "force the fast path, not the growth path".
4. It runs after `string-update` and before `mkdocs-site`.

Asked afterwards about the one choice that can break a build, the user answered "Yes" on 2026-11-22:

5. Keep the error when, inside a generic body, an instance's own function without type parameters replaces the callee of a marked call ("A replacement found while printing is an error"), although an impl elsewhere can then break a generic that compiled before. A call that is silently not forced and forcing the replacement were offered and not chosen.

Earlier decisions that stand:

- `inline` on a function is a hint, and `[[inline]]` at the call forces (2026-11-19).
- A generic's copies keep a written `inline` as a hint (2026-11-22).
- gcc and clang are both supported, and clang is the reference compiler for performance (2026-11-22).
- There is no second, clang-only lowering with statement-level attributes unless the copies become a problem.

Everything else in this plan, the design included, is a choice of the plan. Do not record it as a user decision.

---

## Architecture Decisions

### A marked generic call gets a copy of its own

The precedent is the pair of an existing function and its `<C name>__always_inline__` copy: [`inline_copy_head`](src/backend/c_printer.cpp#L554) prints the copy, and only marked calls name it. A generic follows the same pattern per list of type arguments. Its always-inline copy is named `<copy name>__always_inline__`, is found while the C is printed like every generic copy ([`Instances::copy_name`](src/backend/instances.cpp#L159)), and is printed by [`emit_generic_copies`](src/backend/emit_c.cpp#L678) like the others.[^own-copy]

| Cove, in `main` | C name called | Head of the copy |
|---|---|---|
| `int b = gen::pick<int>(1, 2);` | `gen__pick__int` | `[[maybe_unused]] static int …`, as today |
| the same, with `pick` written `inline` | `gen__pick__int` | `[[maybe_unused]] static inline int …`, as today |
| `[[inline]] int a = gen::pick<int>(1, 2);` | `gen__pick__int__always_inline__` | `[[gnu::always_inline, maybe_unused]] static inline int …`, with or without a written `inline` |
| `[[inline]] c.put(a);` on a `Cell<int>` | `gen__Cell__put__int__always_inline__` | the same |

A module has a copy only of the kinds it calls. A program without a marked generic call gets the C it gets today.

### The other mechanisms follow from the copy's name

`emit_generic_copies` already derives two things from a copy's name, and neither needs code:

| Thing | For `vec__first__int__always_inline__` |
|---|---|
| Guard, for a copy in a header and in a `.c` file | `vec__first__int__always_inline____copy__` |
| Results struct of a return type list | `struct vec__first__int__always_inline____ret` |

The two copies of one function therefore return different structs. Every place spec 6.4 allows such a call takes the result through `auto` and reads its fields, so nothing converts between them.[^results]

### Forcing one call does not force the calls inside its body

An always-inline copy has the generic's body as written:

- An unmarked call in it calls what it calls in the ordinary copy. In a forced `push`, `self.reserve(…)` calls the ordinary `reserve` copy, which is a hint.
- A marked call in it calls an always-inline copy, for that copy's type arguments.

A marked call inside a generic body is thus supported: `[[inline]] self.put(a);` in `impl<T> Cell<T>` calls `…put__int__always_inline__` in the copy for `int`.

### What is in scope

| Callee of a marked call | Result |
|---|---|
| A generic function, `pick<int>(…)`, also `static` | forced |
| A method or static function of a generic impl, `c.put(x)`, `Cell<int>::make(x)`, `Self::make(x)` | forced |
| A function with type parameters of its own: a method, a static function, a trait impl's, one of an impl on a built-in | forced |
| A trait impl for every instance, through `x.m()` or `Tr::m(&x)` | forced |
| Any of these with a return type list, or in an exported `inline` function's body | forced |
| An instance's own function that the checker picks, `c.push('x')` with `impl Stack<char>` | forced as today: it is an ordinary function |
| A hiding function with type parameters of its own, found while a copy prints | forced: it is a generic |
| A hiding function without any, found while a copy prints | an error, below |
| A bound's method, an operator of an operator trait | not counted, as today |

### A replacement found while printing is an error

User decision 5.

An instance's own function can replace a generic impl's (spec 8.6). Inside a generic body the instance is known only when a copy prints. A replacing function without type parameters then has no always-inline copy, and its module's header may already be printed. A marked call that meets one is an error, never a silent ordinary call.[^hider]

```cove
impl<T> Box<T> {
    void set(T x) { self.value = x; }
    void reset(T x) { [[inline]] self.set(x); }
}

impl Box<char> { void set(char x) { self.value = x; } }
```

| Use in the program | Result |
|---|---|
| `reset` on a `Box<int>` | builds, `set` forced |
| `reset` on a `Box<char>` | `cannot inline 'set()': a function of an impl on one instance replaces it here (spec 7.5)` at the marked call's `(`, and a note `the replacing 'set' is here` |

### The refusals that remain

Only the "it is generic" reason goes. The others apply to a generic as to any function:

| Case | Message after `cannot inline '<name>()': ` |
|---|---|
| no body | `Cove sees no body for it` |
| variadic, or a named variadic parameter | `it takes a variable number of arguments` |
| the function the call is in, also with other type arguments (`count<long>` inside `count<T>`) | `a function cannot inline a call to itself` |
| a non-const `static` local, or a static name in an exported function | the existing copy-rule reasons, beside the spec 8.4 error the generic itself gets |

The error for a statement with nothing to force becomes `'[[inline]]' statement calls no Cove function it can inline (spec 7.5)`. The old text, "calls no Cove function", is false for a statement whose only call is a bound's method or a struct's operator.

### Cycles and conflicting attributes are left to the C compiler

- A cycle of only forced calls through several functions stays a known gap: gcc reports "inlining failed", and clang compiles calls. A generic whose type arguments grow along such a cycle meets the existing 32-level error of spec 8.5.
- A marked callee that carries `[[gnu::noinline]]` gets both attributes, as a non-generic one does today. gcc warns, and clang leaves a call at `-O0`.

### The patterns are a section of From C to Cove

`docs/from-c.md` gets the section "Inlining where it pays" with both patterns and their compiling examples. The spec states the rule, the rationale and `docs/std/vec.md` link to the section, and no page is added.[^doc-place]

---

## Public API

No syntax changes. The backend's internal signatures change:

```cpp
// src/backend/c_printer.h
constexpr const char *ALWAYS_INLINE_SUFFIX = "__always_inline__";
std::string generic_copy_head(const Decl &function, const std::string &name, bool always);

// src/backend/instances.h
struct FunctionCopy { const Symbol *generic; std::vector<const SemType *> args; std::string c_name; bool always_inline = false; };

std::string name_text(const NamePath &path, bool as_type, const Expr *inline_call = nullptr);
std::string method_copy_name(const Symbol &method, const SemType *receiver, const std::vector<const SemType *> &args,
                             const Expr *inline_call = nullptr);
std::string copy_name(const Symbol &generic, std::vector<const SemType *> args, const Expr *inline_call);   // private
std::set<std::tuple<const Symbol *, std::vector<const SemType *>, bool>> _function_keys;
```

`inline_call` is the marked call whose callee is being named, or null.

---

## Internal Structure

**What the checker records.** For a marked generic callee, `check_inline_calls` sets `Expr::inline_callee` and `Expr::always_inline` as for any callee. It leaves `Decl::forced_copy` false. That flag makes [`emit_header_copies`](src/backend/emit_c.cpp#L629) print a copy of the declaration itself, which a generic does not have.

**`call_text`** recognizes such a call and has its callee named with the call:

```cpp
const Expr *inline_call = expr->always_inline && expr->inline_callee->is_generic() ? expr : nullptr;
// in the callee's conditional: the generic-method branch passes inline_call to method_copy_name, and before the last one
: inline_call != nullptr ? active_instances().name_text(callee_name(expr), false, inline_call)
// after it: callee already is the copy's name, so inline_copy_name is only for a callee that is not generic
bool has_copy = expr->inline_callee != nullptr && inline_call == nullptr;
```

`callee_name(expr)` is a new helper above `call_text`: the `NamePath` of `expr->lhs` with its `ExprKind::Paren` levels stripped, since `(max<int>)(1, 2)` is a direct call too.

**`Instances::copy_name`** passes `inline_call` on when it recurses to a generic hider, reports a hider that is not generic, and keys and names the copy by its kind:

```cpp
if (inline_call != nullptr) {    // inside `if (hider != nullptr)`, before returning impl_function_name(*hider)
    error(inline_call->loc, "cannot inline '" + generic.name + "()': a function of an impl on one instance " +
                                "replaces it here (spec 7.5)");
    note(hider->loc, "the replacing '" + hider->name + "' is here");
}

bool always = inline_call != nullptr;
std::string name = copy_c_name(generic, args) + (always ? ALWAYS_INLINE_SUFFIX : "");
```

`emit_program` writes nothing after an error, and the diagnostics print a repeated error once, so the report needs nothing more.

---

## Ordered Implementation Steps

Write the tests of steps 2 and 3 before the code and see them fail.

1. **Check the base.** `test -f lib/std/pool.cove` succeeds, `plans/implemented/string-update.md` exists, and `grep -n 'it is generic, and each module already has its own copy' src/sema/check_inline.cpp` finds one line. `make test` passes; note its count.

2. **Extend the run and project tests** with the texts of [Addendum: Test texts](#addendum-test-texts).
   - `tests/run/inlining/calc.cove`, `main.cove` and `expected.txt` get the generic cases.
   - `tests/project/test_inlining.sh` gets the check that both compilers inline them at `-O0` and `-O2`.
   - Check: both tests fail with `cannot inline 'calc::picked()': it is generic`.

3. **Update the tests of the messages.**
   - Append the two functions of the addendum to `tests/diagnostics/inlining/main.cove`. In its `expected.txt`, the old "calls no Cove function" line gets the new text and the two new lines go where the addendum says.
   - In `tests/diagnostics/generics_bodies/expected.txt`, delete the line `main.cove:96:24: error: cannot inline 'id()': …`. `main.cove` is unchanged.
   - Create `tests/errors/inline_generic_replaced/main.cove` and `expect` from the addendum.

4. **Change the checker.**
   - [src/sema/check_inline.cpp:45](src/sema/check_inline.cpp#L45): delete the `is_generic()` block of `inline_refusal`.
   - [src/sema/check_inline.cpp:155](src/sema/check_inline.cpp#L155): `body->forced_copy = !inline_call.callee->is_generic();`, with the trailing comment `// a generic's copies are found while printing`.
   - [src/sema/check.cpp:231](src/sema/check.cpp#L231): the new message.
   - [src/parse/ast.h:316](src/parse/ast.h#L316): `forced_copy`'s comment says the function is not generic.
   - Check: `grep -rn 'already has its own copy' src tests` finds nothing.

5. **Share the copy's suffix and attributes** in `src/backend/c_printer.h` and `c_printer.cpp`.
   - Define `ALWAYS_INLINE_SUFFIX` above `inline_copy_name`'s declaration, with a comment, and use it in [`inline_copy_name`](src/backend/c_printer.cpp#L539).
   - Add `copy_attributes(bool always)` to the anonymous namespace at [line 434](src/backend/c_printer.cpp#L434): the two attribute strings `inline_copy_head` holds today. Use it in `inline_copy_head`.
   - Give [`generic_copy_head`](src/backend/c_printer.cpp#L560) its `always` parameter: the attributes are `copy_attributes(always)`, the specifiers `static inline ` when `always` or the group is `inline`. Keep the `typeof_unqual` fix below them as it is. Update the declaration's comment.
   - Check: `grep -rn '"__always_inline__"' src` finds only the constant.

6. **Register the second kind of copy** in `src/backend/instances.h` and `instances.cpp`, per Public API and Internal Structure: `FunctionCopy::always_inline`, the key's `bool`, `#include <tuple>`, and `inline_call` through `name_text`, `method_copy_name` and `copy_name`. `bound_callee` keeps calling `method_copy_name` without it. Update the comments of the three functions and of `FunctionCopy`.

7. **Print it.**
   - [`call_text`](src/backend/c_printer.cpp#L233): the changes of Internal Structure, and one clause in its comment.
   - [src/backend/emit_c.cpp:687](src/backend/emit_c.cpp#L687): `generic_copy_head(generic, copy.c_name, copy.always_inline)`.
   - Check: `make` is clean of clang-tidy errors, and `make test` passes with one test more than step 1 counted.

8. **Count the budget.** `git diff -- src` adds at most 30 net code lines and 50 net lines in all.

9. **Update the spec, the rationale, the tour, From C to Cove and the vec page** as [Documentation Impact](#documentation-impact) says. Check: `make test` passes with two tests more than step 7, the section's two examples.

10. **Update CLAUDE.md and NOTES.md** as Documentation Impact says. Check: `grep -rn 'cannot force a call of a generic' CLAUDE.md docs` finds nothing, and `make test` passes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_inline.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/instances.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `tests/run/inlining/calc.cove` |
| Modify | `tests/run/inlining/main.cove` |
| Modify | `tests/run/inlining/expected.txt` |
| Modify | `tests/project/test_inlining.sh` |
| Modify | `tests/diagnostics/inlining/main.cove` |
| Modify | `tests/diagnostics/inlining/expected.txt` |
| Modify | `tests/diagnostics/generics_bodies/expected.txt` |
| Create | `tests/errors/inline_generic_replaced/main.cove` |
| Create | `tests/errors/inline_generic_replaced/expect` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/std/vec.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

`README.md` stays: its Inlining line is still true. `lib/std/` stays: no std function marks a call.

---

## Expected Behaviour

Automated, with the addendum's programs:

| Case | Expected | Test |
|---|---|---|
| A marked generic function, generic static function, method, and function with a return type list | prints `8 7 2 3 4` as the last line | run, project |
| The same at `-O0` and `-O2`, gcc and clang, strict flags | no diagnostic, and no text symbol containing `__always_inline__` in any object | project |
| An unmarked call of the same generic | `calc__picked__int`, head `[[maybe_unused]] static int`, a symbol at `-O0` | project |
| A marked and an unmarked call in one generic body | `…put__int__always_inline__(self, a)` and `…put__int(self, b)` in the copy for `int` | project |
| A marked generic call in an exported `inline` function | the always-inline copy is in `calc.cove.h` too, guarded | project |
| A return type list | `struct calc__read__int__always_inline____ret` | project |
| `count<long>` marked inside `count<T>` | `a function cannot inline a call to itself` | diagnostics |
| A statement whose only call is a bound's | `calls no Cove function it can inline` | diagnostics |
| A replacement found while printing | the error above, exit status not 0 | errors |
| `[[inline]] int e = id<int>(1);` in `generics_bodies` | no error on that line | diagnostics |
| The documents' examples | compile under the strict flags | documents |

Forms of a `push`, which the documentation states and which need no code:

| Statement | Result |
|---|---|
| `[[inline]] vec::Error e = v.push(x);` | forced |
| `[[inline]] e = v.push(x);`, `[[inline]] return v.push(x);` | forced |
| `[[inline]] bool bad = v.push(f()).failed();` | `push`, `f` and `failed` forced |
| `[[inline]] if (v.push(x).failed()) { … }` | the existing error: `[[inline]]` applies to an expression statement, a declaration or a `return` |

Manual: see Verification.

---

## Verification

- `make test` passes, three tests more than at step 1.
- `make PROFILE=release` builds.
- **Unchanged C.** With the compiler of the start point and the new one, both using the same `lib/`, run `cove emit` on each `tests/run/*/main.cove` except `inlining` and compare the output directories with `diff -r -x cove-c-headers.cache`: no difference.
- **The test tests something.** With `copy_attributes(false)` temporarily in `generic_copy_head`, `project/test_inlining` fails at the symbol count. Put it back.
- **Both compilers are used.** `command -v gcc clang` finds both, since the project test skips a compiler that is missing.
- **Examples.** Build both programs of the new From C to Cove section with gcc and clang at `-O0` and at `-O2 -DNDEBUG` with the strict flags of `tests/run.sh`: no diagnostic and exit status 0.
- **Performance, by hand.** Run the programs of [Addendum: Measurements](#addendum-measurements) with the new compiler, `-O2 -DNDEBUG`, median of 7. The forced `push` is several times faster than the hint with gcc and no call of a `push` copy remains. With clang it is within noise. Record the numbers in the plan's Implementation Notes.

---

## Documentation Impact

### `docs/spec.md`

7.5 Inlining:

- In the bullet "**`[[inline]]` before a statement**", replace "The callee need not be `inline`. Calls of C functions, macros and function pointers are left alone." with: "The callee need not be `inline`, and may be generic (8.1, 8.6). Calls of C functions, macros and function pointers, a bound's methods (8.7) and operators (8.8) are left alone."
- In the next bullet, "on a statement that calls no Cove function" becomes "on a statement that calls no Cove function it can inline".
- Replace the bullet "A call that cannot be inlined is an error: …" with: "A call that cannot be inlined is an error: the callee has no body Cove sees, takes a variable number of arguments, or is the function the call is in, whatever its type arguments. So is a call in a generic body whose callee a function of an impl on one instance replaces (8.6), for a copy where it does, unless that function has type parameters of its own."
- After that bullet, add: "**A forced generic call** calls an always-inline copy for its type arguments, `<copy name>__always_inline__`, beside the ordinary copy that unmarked calls keep (8.5). Forcing a call forces nothing inside the callee's body: an unmarked call there stays as written, and a marked one is forced in each copy for that copy's types."

8.5 Lowering:

- At the end of "**A generic function**", add: "A call that `[[inline]]` forces calls a copy of its own, `[[gnu::always_inline, maybe_unused]] static inline`, named after the copy with `__always_inline__` appended: `box__max__int__always_inline__` (7.5). It is printed, guarded and, for several results, given its struct as any copy is, under that name."
- In "**Copies in headers:**", delete the last sentence, "`[[inline]]` cannot force a call of a generic function, which already has a copy in the module (7.5)."

Section 9 stays.

### `docs/rationale.md`, "Inlining"

- The first sentence's "inlines every Cove call in it" becomes "inlines every Cove call in it, a generic's too".
- Replace the pair of blocks with:

````markdown
```cove
// fast.cove
inline int twice(int x) { return 2 * x; }
T same<T>(T x) { return x; }

int main() {
    [[inline]] int a = twice(same<int>(2));
    return twice(a) - 8;
}
```
```c
// generated C, abridged
[[maybe_unused]] static inline int fast__twice__inline__(int x) {
    return 2 * x;
}
[[gnu::always_inline, maybe_unused]] static inline int fast__twice__always_inline__(int x) {
    return 2 * x;
}
int main(void) {
    int a = fast__twice__always_inline__(fast__same__int__always_inline__(2));
    return fast__twice__inline__(a) - 8;
}
[[gnu::always_inline, maybe_unused]] static inline int fast__same__int__always_inline__(int x) {
    return x;
}
```
````

- In **Why.**, before "Cove inlines nothing itself.", add: "A generic's call needs forcing as much as another: its copy in the module lets the compiler inline it but does not make it, and gcc stops after a number of call sites. So a forced generic call has a copy of its own, and the generic's other calls keep theirs."
- Append to **Cost.**: "A forced generic call adds one copy per module and list of type arguments. Forced code can be larger and slower, so force only where it pays ([From C to Cove](from-c.md#inlining-where-it-pays))."
- Append two items to **Not chosen.**:
  - "`always_inline` on a generic's one copy: it would force the calls nobody marked."
  - "A second, clang-only lowering with attributes on statements: it is worth its code only if the copies become a problem."

The Generics section stays: "A generic written `inline` passes the hint on" is still true.

### `docs/tour.md`, section 7

The paragraph "`[[inline]]` reports a call it cannot inline, such as one of the variadic `stdout.printf`." keeps its first words, which `plans/mkdocs-site.md` finds it by, and gets a second sentence: "It forces a generic's call too, as in `[[inline]] vec::Error e = v.push(x);`; [From C to Cove](from-c.md#inlining-where-it-pays) shows where that pays."

### `docs/from-c.md`

In the C-patterns table, the row of `__attribute__((always_inline))` gets the Cove form "`[[inline]]` before the calling statement, also for a generic's call".

Before "## Reading and debugging the generated C", add:

````markdown
## Inlining where it pays

`[[inline]]` forces the calls of one statement ([spec 7.5](spec.md#75-inlining)). Measure with your C compiler before keeping one, since a forced call can also make code larger and slower.

**Force the fast path, not the growth path.** Mark the call every element takes, such as `push`, and leave the rare one inside it, such as `reserve`, to the compiler. This pays most with gcc, which stops inlining a hinted `push` when a function has many of them; clang often inlines them all unasked.

```cove
// fill.cove
import std::vec { Vec };

vec::Error fill_squares(Vec<int> *out, int n) {
    for (int i = 0; i < n; i++) {
        [[inline]] vec::Error pushed = out.push(i * i);    // forced: push, but not the reserve inside it

        if (pushed.failed()) {
            return pushed;
        }
    }

    return (vec::Error){};
}

int main() {
    Vec<int> squares = {};

    if (fill_squares(&squares, 100).failed()) {
        return 1;
    }

    squares.free();

    return 0;
}
```

`[[inline]]` marks a declaration, an expression statement or a `return`, not an `if`, so give the result a name first. It forces every call written in its statement: `[[inline]] bool bad = v.push(next()).failed();` forces `next` and `failed` too.

**Split off a recursion's base case.** Put the test and the base case in one function and the recursive work in a second, and mark only the second one's calls of the first:

```cove
// build_tree.cove
struct Node { Node *left; Node *right; }

Node *branch(Node **next, int depth) {
    Node *node = (*next)++;
    [[inline]] node.left = build(next, depth - 1);     // forced: the test and the leaf
    [[inline]] node.right = build(next, depth - 1);

    return node;
}

Node *build(Node **next, int depth) {
    if (depth == 0) {
        Node *leaf = (*next)++;
        leaf.left = nullptr;
        leaf.right = nullptr;

        return leaf;
    }

    return branch(next, depth);    // not marked: the recursion needs one real call
}

int main() {
    Node nodes[15];    // a tree of depth 3
    Node *next = nodes;

    return build(&next, 3) == nodes ? 0 : 1;
}
```

A leaf then costs no call, only the test and its work. That helps when the calls for leaves are much of the work, as in building a tree, and little when the compiler already removes them, as it can in a plain traversal. The same split works for generic functions. A function cannot force a call of itself, and a cycle of only forced calls cannot be inlined.
````

### `docs/std/vec.md`

After "`push` and `reserve` are written `inline`, a hint: what to inline is the C compiler's choice.", add: "`[[inline]] vec::Error e = v.push(x);` forces that one `push` and leaves its `reserve` a hint; see [Inlining where it pays](../from-c.md#inlining-where-it-pays)."

### `CLAUDE.md`

- Architecture 4, after "the copies to emit in `Decl::forced_copy` and `Symbol::is_exported_inline()`": add "(a generic callee's call sets no `forced_copy`: the backend finds its copy while printing)".
- Architecture 5, directly before the sentence that starts "`emit_generic_copies` prints the copies found": add the sentence "An `[[inline]]` call of a generic passes itself to `Instances::name_text` or `method_copy_name`, which register an always-inline copy, `<copy name>__always_inline__` (`FunctionCopy::always_inline`), or report a hiding function that is not generic (spec 7.5)."
- Known gaps:
  - "`[[inline]]` cannot force a call of a generic function, and a header copy of a generic is guarded but `static`" becomes "`[[inline]]` cannot force a call in a generic body that an instance's own function without type parameters replaces, an error found while printing the copy, and a header copy of a generic is guarded but `static`".
  - After "compiled as ordinary calls by clang", add "; an `[[inline]]` callee with `gnu::noinline` gets both attributes, which gcc warns about and clang compiles as a call at `-O0`".
  - "Bounds: an `[[inline]]` statement does not count a bound call or a struct operator as a Cove call." stays.
- Decisions, "Inlining": after "Cove inlines nothing itself: it emits `static inline` copies for the C compiler", add "(confirmed 2026-11-22); `[[inline]]` forces a generic's call too, through an `always_inline` copy, and is an error where, inside a generic body, an instance's own function without type parameters replaces the callee (user decisions, 2026-11-22)". The rest of the bullet stays as the user decided it. Record no other part of this plan there.

### `NOTES.md`

- Add a row to the features table: "`[[inline]]` on generic calls: an always-inline copy", linking `plans/implemented/generic-inline.md`, branch `feature/generic-inline`.
- Update the test count.

---

## Potential Challenges

- **`forced_copy` on a generic** would print a broken copy with type parameters in its module's header. Step 4 keeps it false.
- **A symbol count can be wrong in both directions.** A forced function's `static const` local is a data symbol with the function's name in it, so count only text symbols (`[tT]`). `! grep` does not fail a `bash -e` script, so use `test "$(grep -c …)" = 0`.
- **A forced copy is defined after its use.** Its prototype carries the same attributes and `inline`, which both compilers accept at `-O0`. Print both from the one `head` string, as `emit_generic_copies` does.
- **Errors while printing** come after a clean check, so the replacement case needs a test directory of its own: beside other errors it would never be reached.

---

## Critical Files

- [src/sema/check_inline.cpp](src/sema/check_inline.cpp): the calls' check.
- [src/backend/c_printer.cpp:233](src/backend/c_printer.cpp#L233) `call_text`, and [554-578](src/backend/c_printer.cpp#L554): the precedent's copy heads.
- [src/backend/instances.cpp:159](src/backend/instances.cpp#L159): how copies are named, found and hidden.
- [src/backend/emit_c.cpp:678-696](src/backend/emit_c.cpp#L678): guards, results structs and `Instances::Scope`.
- [plans/implemented/inlining.md](plans/implemented/inlining.md): the precedent's plan.
- [tests/project/test_generic_impls.sh](tests/project/test_generic_impls.sh): how a project test uses a run test's modules and each compiler present.
- `docs/spec.md` 7.5, 8.5 and 8.6.

---

## Non-Goals

- **Forcing a bound's call or an operator.** The callee is known only per copy and is usually not generic, so it would need always-inline copies decided while printing, as the replacement case would.
- **Forcing a replacement found while printing**, for the same reason.
- **More statement forms** for `[[inline]]`, such as `if`.
- **Forcing nested calls**, a depth, or any inlining done by Cove.
- **Marking calls inside `lib/std/`.** Which calls pay depends on the caller.
- **Refusing cycles or `noinline` callees.** The C compiler reports them or calls.
- **A clang-only lowering with statement attributes.**
- **Editing `plans/mkdocs-site.md`.**

---

## Addendum: Test texts

All of these were run against the prototype.

`tests/run/inlining/calc.cove`, before `struct Counter { int n; }`:

```cove
/** A generic: an [[inline]] call has an always-inline copy of its own, beside the ordinary one (spec 7.5). */
T picked<T>(T a, T b, bool first) {
    if (first) {
        return a;
    }

    return b;
}

/** An inline body that forces a generic, so calc's header holds that copy. */
inline int magnitude(int x) {
    [[inline]] return picked<int>(x, -x, x > 0);
}

struct Cell<T> { T value; int puts; }

(T, int) read<T>(const Cell<T> *cell) {
    return cell.value, cell.puts;
}

impl<T> Cell<T> {
    static Cell<T> make(T value) { return (Cell<T>){ value, 0 }; }

    void put(T value) {
        self.value = value;
        self.puts++;
    }

    /** Forces one of its two calls, in each copy for that copy's T. */
    void put_twice(T a, T b) {
        [[inline]] self.put(a);
        self.put(b);
    }
}

```

`tests/run/inlining/main.cove`, before the final `return 0;` of `main`, and the line `8 7 2 3 4` at the end of `expected.txt`:

```cove
    [[inline]] int big = calc::picked<int>(8, 9, true);      // a generic function, forced
    int small = calc::picked<int>(6, 7, false);              // the ordinary copy
    [[inline]] calc::Cell<int> cell = calc::Cell<int>::make(big);
    [[inline]] cell.put(small);                              // a generic impl's method
    cell.put_twice(1, 2);
    [[inline]] int value, int puts = calc::read<int>(&cell);    // a generic with a return type list
    printf("%d %d %d %d %d\n", big, small, value, puts, calc::magnitude(-4));
```

Appended to `tests/project/test_inlining.sh`:

```sh
# [[inline]] forces a generic's call through an always-inline copy of its own, which gcc and clang leave no function of
# at any level, beside the ordinary copy, which an unmarked call still calls at -O0 (spec 7.5). The run test's modules.
run=$(dirname "$0")/../run/inlining
cp "$run/main.cove" "$run/calc.cove" "$run/ring.cove" source/
probe='int main(void) { double d = 1; auto p = &d; return (int)*p - 1; }'

for cc in gcc clang; do
    echo "$probe" | "$cc" -std=c2x -pedantic-errors -Werror -fsyntax-only -x c - 2>/dev/null || continue

    for level in -O0 -O2; do
        rm -rf build
        prints "$(cat "$run/expected.txt")" "$COVE" run --cc "$cc" --cflag "$level" --cflag -pedantic-errors \
            --cflag -Werror --cflag -Wall --cflag -Wextra
        nm build/debug/obj/*.o >symbols
        # Only text symbols: a forced function's static const local is data with the function's name in it.
        test "$(grep -c ' [tT] .*__always_inline__' symbols)" = 0

        if [ "$level" = -O0 ]; then
            grep -q ' calc__picked__int$' symbols
            grep -q ' calc__Cell__put__int$' symbols
        fi
    done
done

c=build/debug/c
grep -q '^\[\[maybe_unused\]\] static int calc__picked__int(.*) {' $c/main.c
grep -q '^\[\[gnu::always_inline, maybe_unused\]\] static inline int calc__picked__int__always_inline__(.*) {' $c/calc.cove.h
grep -q '^struct calc__read__int__always_inline____ret {' $c/main.c
sed -n '/calc__Cell__put_twice__int(.*) {/,/^}/p' $c/main.c >body
grep -q 'calc__Cell__put__int__always_inline__(self, a)' body
grep -q 'calc__Cell__put__int(self, b)' body
```

Appended to `tests/diagnostics/inlining/main.cove`, after its last line, with a blank line first:

```cove
int count<T>(T x, int n) {
    [[inline]] return n == 0 ? 0 : count<long>(1, n - 1);
}

trait Show { int show(); }

int shown<T: Show>(T x) {
    [[inline]] return x.show();
}
```

In its `expected.txt`:

```text
main.cove:18:7: error: '[[inline]]' statement calls no Cove function it can inline (spec 7.5)
main.cove:31:7: error: '[[inline]]' statement calls no Cove function it can inline (spec 7.5)
main.cove:25:36: error: cannot inline 'count()': a function cannot inline a call to itself (spec 7.5)
```

The first replaces the old line for 18:7. The second follows the line for 19:7. The third is the file's last line.

`tests/errors/inline_generic_replaced/main.cove`:

```cove
struct Box<T> { T value; }

impl<T> Box<T> {
    void set(T x) { self.value = x; }

    void reset(T x) {
        [[inline]] self.set(x);
    }
}

impl Box<char> {
    void set(char x) { self.value = x; }
}

int main() {
    Box<char> box = {};
    box.reset('x');

    return 0;
}
```

Its `expect`:

```text
cannot inline 'set()': a function of an impl on one instance replaces it here (spec 7.5)
```

---

## Addendum: Measurements

Taken 2026-11-22 with the prototype compiler, gcc 13.3 and clang 18.1.3, `-std=c2x -O2 -DNDEBUG`, median user seconds of 7 runs, on a machine with other load (clang's differences under about 15 % are noise).

**Pushes.** 80 sites in one loop body, 400 million pushes:

```cove
static int fill(Vec<uint32_t> *out, uint32_t count) {
    Vec<uint32_t> v = *out;
    for (uint32_t i = 0; i < count; i++) {
        // 80 times, with k from 0 to 79, a = 2k + 3 and b = k written out as numbers. The hinted variant writes
        //     if (v.push(i * a + b).failed()) { return 1; }
        { [[inline]] vec::Error e = v.push(i * a + b); if (e.failed()) { return 1; } }
    }
    *out = v;
    return 0;
}

// main, 20 times: v.clear(); fill(&v, 250000); sum += v.data()[r];
```

| Variant | gcc | clang | text, gcc | text, clang | gcc's calls left |
|---|---|---|---|---|---|
| copies without `inline` (edited C) | 1.409 | 0.143 | 5858 | 10410 | 80 `push` |
| today's hint | 0.490 | 0.133 | 11618 | 10410 | 23 `push`, 58 `grow` |
| the hint, written as a declaration without the marker | 0.511 | 0.131 | 11618 | 10410 | 23 `push`, 58 `grow` |
| `push` forced by `[[inline]]` | 0.081 | 0.153 | 7276 | 11034 | 20 `grow` |
| `push` and `reserve` forced (edited C) | 0.138 | 0.162 | 15698 | 11034 | 80 `grow` |

With clang the difference between hint and force is noise: a second round of 21 runs gave 0.123 and 0.128, and gcc 0.482 and 0.066.

Forcing `push` does not keep `reserve` out of line: gcc inlined that hint too, but could share the growth path between sites, 20 calls of `grow` in place of 80. Forcing both takes that choice away and doubles the code.

**Recursion.** Binary trees built in a static array, with this driver:

```cove
static Node nodes[1 << 23];

// main, for r from 0 to 99: build one tree, then walk its right spine so the work is kept
Node *next = nodes;
Node *volatile kept = build(&next, 20 + r % 2);
for (Node *n = kept; n; n = n.right) { sum += (uint64_t)(n - nodes); }
```

The split is `build` and `branch` as in the From C to Cove example. The plain program has `branch`'s body inside `build`, with unmarked calls of itself. The generic program has the same functions over a `Node<T>` whose `T value` each node stores, with a depth one less.

| Program | gcc plain | gcc split | clang plain | clang split |
|---|---|---|---|---|
| tree build, depth 20 and 21 | 1.265 | 0.705 | 1.252 | 0.687 |
| generic tree build, depth 19 and 20 | 0.576 | 0.364 | 0.562 | 0.370 |
| traversal only, 4 million nodes, 30 times | 0.109 | 0.099 | 0.012 | 0.009 |

The last row is why the documentation promises no general gain from the split.

---

## Notes

[^prototype]: The plan's code was applied to an export of `d83ec6f`. It built clean under clang-tidy, and with the addendum's tests and the documentation's code blocks, both copied out of this plan, `make test` gave 332 passed and 0 failed, against 329 at the start point. The C of all 57 run tests, before their change, was identical to the start point's. A program with generic functions, generic impls' methods and static functions, return type lists, a chain, a promoted method and a header copy built without a diagnostic under the strict flags with both compilers, at `-O0`, `-Og`, `-O1`, `-O2`, `-O3`, `-Os`, with LTO and with the sanitizers, and left no always-inline function. A second one, with type parameters on static functions, methods, trait functions and a built-in's method, did so at `-O0` and `-O2`. A `SmallVec` and a `Vec` with forced `push`, `pop` and `reserve` built likewise at `-O0` and `-O2`, without the `-Warray-bounds` warning of the known gap in that program.

[^own-copy]: Two simpler-looking shapes fail. `always_inline` on the one copy forces calls nobody marked, which breaks "forcing belongs to the call". An always-inline wrapper around the ordinary copy inlines only the wrapper, and the body stays a call. A copy per kind costs one `bool` in the registry's key, and everything else that a copy needs already follows from its name.

[^results]: `results_return_text` in `src/backend/c_statements.cpp` lowers `return g();` to an `auto` temporary and a field-by-field initializer of the caller's own struct, and both destructuring forms read an `auto` temporary's fields. The prototype built all three with a forced callee.

[^hider]: The backend prints each module's `.c` and header in turn, so when a copy finds the replacement, the header that would hold that function's always-inline copy may be finished, and `forced_copy` and the copy rules are settled by the checker. Two other answers were rejected: a silent ordinary call, which breaks "forces", and marking every possible replacement in the checker, which needs a search over instances and would refuse programs for copies they never make. The error is five lines, and the same call on every other instance still works.

[^doc-place]: From C to Cove is the guide organised by what a C programmer wants to do, and both patterns are advice of that kind. The rationale's sections have a fixed shape (what, code, why, cost, not chosen), and the vec page covers only one of the patterns. A new page would also change the navigation of `plans/mkdocs-site.md`.

---

## Implementation Notes

- **Drift.** None in the code: every function, line and message the plan names was found by its words at `461ab4a`. `make test` gave 335 there, 336 after the code commit and 338 after the documentation, the counts steps 7 and 9 predict.
- **`Pool::add` in the documents.** After the plan was written the user had `Pool<T>::add` written `inline`, a hint like `Vec::push`. Where the plan's documents name std's hinted functions, `add` is named too: the From C to Cove section's fast path reads "such as `push` or a pool's `add`", and `docs/std/pool.md`, which the plan's file table does not list, gets the sentence the plan gives `docs/std/vec.md`: forcing `p.add(x)` forces that one `add` and leaves the `push` inside it a hint. As on the vec page, the sentence states what `[[inline]]` does and the hint inside, and promises no inlining.
- **No `callee_name`.** The plan adds a helper that strips a callee's parentheses. The checker's `strip_parens` already does, but it was private to the checker (`src/sema/check_internal.h`), so it moved to `src/parse/ast.h`, beside the nodes it reads, and `call_text` calls it; the helper is gone (an advisory of audit round 1).
- **Budget.** `git diff 461ab4a -- src`, without comments and blank lines: 50 lines added, 38 removed, 12 net of 30. With them: 87 added, 55 removed, 32 net of 50. Before `strip_parens` moved, it was 19 and 43.
- **Manual checks** (Verification), with gcc 13.3 and clang 18.1.3, run on the code commit and again on its final form after the audit's fixes, with the same results.
  - `make PROFILE=release` builds.
  - *Unchanged C*: the start point built from `git archive 461ab4a` with `make PROFILE=release`, and the new compiler, both with `COVE_HOME` at the worktree's `lib/`, ran `cove emit` on the 57 `tests/run/*/main.cove` other than `inlining`; `diff -r -x cove-c-headers.cache` found no difference.
  - *The test tests something*: with `copy_attributes(false)` in `generic_copy_head`, `tests/project/test_inlining.sh` failed at line 45, the count of text symbols with `__always_inline__`. Put back.
  - `command -v gcc clang` finds both.
  - *Examples*: `fill.cove` and `build_tree.cove` built with `cove build`, the strict flags of `tests/run.sh`, gcc and clang, at `-O0` and at `-O2 -DNDEBUG`: no diagnostic, exit status 0, and no text symbol with `__always_inline__`.
- **Measurements**, the addendum's programs with the new compiler, `-std=c2x -O2 -DNDEBUG`, median user seconds of 7 runs pinned to CPU 3, load average 1.5 to 2.2 on 10 CPUs (clang's differences under about 15 % are noise).

  | Program | gcc | clang | text, gcc | text, clang | gcc's calls left |
  |---|---|---|---|---|---|
  | 80 `push` sites, the hint | 0.49 | 0.11 | 8900 | 8168 | 23 `push`, 58 `grow` |
  | 80 `push` sites, `push` forced | 0.06 | 0.13 | 4276 | 8792 | 20 `grow` |

  | Program | gcc plain | gcc split | clang plain | clang split |
  |---|---|---|---|---|
  | tree build, depth 20 and 21 | 1.10 | 0.70 | 1.09 | 0.71 |
  | generic tree build, `Node<int>`, depth 19 and 20 | 0.56 | 0.37 | 0.59 | 0.37 |

  The C of the four programs measured (both `push` variants and both split builds) is the same at the final commit, so the timings stand. The forced `push` is 8 times faster with gcc and leaves no call of a `push` copy; with clang the difference is noise. Text is the whole `.text` section, so it differs from the addendum's figures. One more plain tree build, which takes its node before the depth test (`Node *node = (*next)++;` first, then `if (depth == 0)`), ran 0.44 with gcc, faster than the split, because gcc inlined the recursion into itself (141 call sites); clang took 1.08. The From C to Cove section already says that the split helps little when the compiler removes the calls itself and asks the reader to measure, so it is unchanged.
- **Audit round 1's fix**, tests only. *Invariant*: a marked generic call either calls an always-inline copy or is the replacement error, never the ordinary copy, also through a replacing function with type parameters of its own (`copy_name` passes `inline_call` on when it recurses to it) and through a callee in parentheses (then `callee_name`, now `strip_parens`). These are read by `call_text`, `name_text`, `method_copy_name` and `copy_name`, and no code changed. The run test adds `count_twice<U>` in `impl<T> Cell<T>`, which forces `count_size<U>` twice, hidden in `impl Cell<char>` by a `count_size<U>` of its own, and a marked `(calc::picked<int>)(5, 6, true)`; the project test checks that the copy for `char` calls the replacing function's always-inline copy twice and that the parenthesized call names `calc__picked__int__always_inline__`. Passing `nullptr` in that recursion fails the project test at the count, and dropping the loop that stripped the parentheses crashes the run test, where before both passed the suite.
- **The advisories of rounds 1 and 2**, fixed at convergence as the user decided for this run, with their invariants.
  - *One `strip_parens`*: see "No `callee_name`" above. Its readers are the checker's files, which include `check_internal.h` and through it `program.h` and `ast.h`, and now `call_text`; the template is unchanged.
  - *The replacement test pins its place*: it moved from `tests/errors/inline_generic_replaced/` to `tests/diagnostics/inline_generic_replaced/`, whose `expected.txt` holds the error at the call's `(`, 7:28, and the note at the replacing `set`, 12:10. It is still a directory of its own, as Potential Challenges asks, and the plan's file table names the old path.
  - *The project test's C checks need no C compiler*: they read the C of a `cove emit` after the loop, in place of the last compiler's build, and also check the `#ifndef calc__picked__int__always_inline____copy__` guard in `calc.cove.h`, which Expected Behaviour calls guarded.
  - *The rationale's abridged C* has the prototype of `fast__same__int__always_inline__` before `main`, as the real output has, so the excerpt is valid C.
  - *`docs/build.md`*, not in the plan's file table, says that a generic's copies, forced or not, are in the C file of each module that uses it, so editing a generic recompiles those modules; it said that every copy an `[[inline]]` call names is in its module's header, and nothing of generics.
  - *From C to Cove's fast path* names `push` alone again, as the plan wrote it: the call inside a pool's `add` is `push`, which is not rare. `docs/std/pool.md` keeps its sentence on `add`.
  - *A test comment* says which function the copy for `char` forces.
- **The final round's advisories**, fixed as the user decided for this run and not reviewed again.
  - *Two more scope rows are tested*: a marked `Self::make(value)` in `impl<T> Cell<T>`'s static `made`, and a trait impl for every instance, `impl<T> Puts for Cell<T>`, marked through `other.puts_of()` and `calc::Puts::puts_of(&other)`; the run test prints `5 1 1`, and the project test checks that both call the always-inline copies. They go through `name_text` and `method_copy_name` into `copy_name`, as the tested rows do, and no code changed for them.
  - *One comment on the names' form*: the sentence on generated names is on `ALWAYS_INLINE_SUFFIX` only, no longer repeated in `inline_copy_name`.
  - *Left*: the replacement error names the callee by its declared name, `'set()'`, as the plan writes it, while the checker's refusals spell the call (`'lib::tally()'`), which would need the checker's `callee_ident` in the backend; a static function with type parameters of its own, a method of an impl on a built-in and a trait impl on one instance replacing the callee stay tested by hand only (the final round ran them), since they share the tested paths.

