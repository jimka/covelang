---
depends-on: [doc-examples-required]
---

# C Macros as Initializers and Array Lengths — Implementation Plan

## Overview

Two usual C forms get a warning in a `.cove` file, although the C is correct and the program builds:

- `struct in6_addr a = IN6ADDR_LOOPBACK_INIT;`, a macro that expands to a brace list;
- `char buf[CMSG_SPACE(sizeof(int))];`, a call of a function-like macro whose value is an integer constant expression.

Cove asks libclang only for the type of a macro's value. It never asks "does C take this as the initializer of that object?" or "is this a constant, and which one?". This plan adds those two questions, and lets the places that need an answer read it. No macro is named anywhere in the code. A length that is really not constant becomes an error instead of a warning, and where libclang cannot answer, the warning stays and says why.

The change is in the checker ([src/sema/check_macros.cpp](src/sema/check_macros.cpp), [src/sema/check_constant.cpp](src/sema/check_constant.cpp)) and the reader of libclang's answers ([src/sema/c_headers.cpp](src/sema/c_headers.cpp)). Start the branch from `feature/doc-examples-required` (dc9c401e) or a later tip that holds it, not from an older `main`: the std examples step 9 changes exist only there.

**Budget (hard):** the net change under `src/` is at most **+150 code lines** and **+230 lines in all**, comments and blank lines included, by the formula in `## Verification`. Tests: at most 170 added lines.[^budget]

### What happens today

Reproduced with the release build of `feature/doc-examples-required`.

| Cove | Today | Cause |
| --- | --- | --- |
| `struct in6_addr a = IN6ADDR_LOOPBACK_INIT;` | warning, `Cove cannot tell the type of this operand, so only the C compiler checks its conversion to 'struct in6_addr': libclang reports "expected ';' after expression" …` | `c_name_type` asks `__typeof__((MACRO))`, and `({ … })` is no C expression, so the type is unknown; `check_conversion` ([check_expr.cpp:504](src/sema/check_expr.cpp#L504)) warns for a struct target |
| `struct pt a = PAIR(1, 2);`, `#define PAIR(a, b) { (a), (b) }` | the same warning | the same, through `macro_call_type` |
| `(struct in6_addr)IN6ADDR_LOOPBACK_INIT` | **error**, `cannot cast a value Cove cannot tell the type of …` | parsed as a cast; C reads a compound literal, since the macro gives the braces |
| `Q q = { PAIR_INIT, "text" };`, `struct Q { In in; Str s; }` | warning at `"text"`, which is not converted to `Str` | `place_value` ([check_compose.cpp:340](src/sema/check_compose.cpp#L340)) cannot tell whether `PAIR_INIT` fills `in` |
| `int a[3] = THREE;`, `{ .lock = PTHREAD_MUTEX_INITIALIZER }` | accepted silently | only struct and union conversions are judged |
| `char b[CMSG_SPACE(sizeof(int))];` | warning, `Cove cannot tell whether this array's length is a constant, as it does not evaluate the macro call …` | `length_operand` ([check_constant.cpp:341](src/sema/check_constant.cpp#L341)) treats every macro call as untold and asks nothing |
| `char b[SPACE(n)];` with a parameter `n` | the same warning, though C makes a variable-length array | the same |
| `char b[TWICE_N];`, `#define TWICE_N (2 * N)`, a local `constexpr int N = 4;` | **error**, `'TWICE_N' keeps this array's length from being a constant` | `length_operand` ignores a macro whose expansion names a local, and falls through to "not constant" |

Macros of glibc and the kernel headers, by today's result:

| Kind | Warns (or errs) today | Works today |
| --- | --- | --- |
| Brace-list initializers | `IN6ADDR_ANY_INIT`, `IN6ADDR_LOOPBACK_INIT`, `PTHREAD_MUTEX_INITIALIZER`, `PTHREAD_COND_INITIALIZER`, `PTHREAD_RWLOCK_INITIALIZER`, `ONCE_FLAG_INIT`, `ATOMIC_FLAG_INIT` as a whole initializer | the same macros as an item of a brace list, when no later item's meaning depends on its place; `PTHREAD_ONCE_INIT`, which is `0` |
| Lengths | `CMSG_SPACE`, `CMSG_LEN`, `CMSG_ALIGN`, `NLMSG_SPACE`, `NLMSG_LENGTH`, `IP_MSFILTER_SIZE`, `offsetof`, `UINT64_C`, `INT32_C`, `WEXITSTATUS`, and `__builtin_offsetof`, `__CHAR_BIT__` | object-like ones with a value: `BUFSIZ`, `NLMSG_HDRLEN`, `INET6_ADDRSTRLEN` |
| Really not constant | — | `MB_CUR_MAX`, `SIGRTMIN` and the function `htons(1)` are errors, and must stay so |

---

## Architecture Decisions

### Ask libclang the question that decides, with the C the program will have

Both answers come from `CReader::ask`, as a macro's type does.[^precedent] A question is C written after the module's C file, holding *probes*: declarations whose validity or type is the answer. Two new question shapes are added; their text is in `## Internal Structure`.

### The constant question writes constant arguments as constants

A value question writes each argument as a *stand-in*, an lvalue of the argument's type such as `(*(__cove_arg_0 *)0)`. A stand-in is never a constant, so `SPACE(sizeof(int))` asked that way would never be one.

Cove already has a writer that keeps constants constant: `enum_value_text` ([check_constant.cpp:900](src/sema/check_constant.cpp#L900)), which writes an enumerator's value as C for the enum question. The constant question uses that writer. It is generalised to serve both, not copied.

| Argument in Cove | Written in the constant question |
| --- | --- |
| `4`, or a `constexpr int N = 4` | `((int)4)` |
| `sizeof(int)` | `sizeof(int)` |
| `sizeof(Msg)`, `Msg` a Cove struct | `sizeof(struct main__Msg)`, with the struct defined before it |
| `sizeof(fds)`, `int fds[3]` | `sizeof((*(__cove_value_0 *)0))`, the typedef being `int [3]` |
| `n`, a parameter | `(*(__cove_value_0 *)0)`, so the call is not constant |
| `p->len` | a stand-in of its checked type (new; the enum question goes on refusing it) |
| `s.x`, `s` a `constexpr` struct | not written: Cove cannot tell |
| `sizeof(T)` in a generic body | not written: Cove cannot tell, as it depends on `T` |

### Constant means what the C compiler makes of an array

The probe is `__typeof__(char[(call) ? 1 : 1]) *`. clang gives it a constant array type exactly when `call` is an integer constant expression to it, also for a negative or zero value; otherwise the type is a variable-length array.[^probe] The value comes from `probe_value`, which typed object-like macros already use.

### One place knows the value: `constant_value`

`constant_value` returns the value of a macro call, as it returns an object-like macro's. Everything that reads it follows:[^widening]

- the array's length in its type, so `Slice` bounds and `b[30]` are checked against 24;
- designators, `[IDX(1)] = 2`;
- enumerators, `enum { N = SPACE(4) };`;
- `[[exact]]` arguments and defaults (spec 7.13, 7.15) and inference (8.3), where spec 7.13's "C names with a value" now includes calls.

### A value is given only where the question is exact

Questions define a Cove struct from its fields without alignment, packing or bit-fields, and write an array of unknown length with one element. A size taken from such a type may be wrong. So when a constant question defines a Cove tag or writes such an array, Cove uses the answer "constant or not" but gives no value. The length is then one Cove does not compute, as `char b[sizeof(Msg)]` is today.

### An initializer is judged by initializing

For a macro use that C cannot type, the initializer question declares an object of the target's type with the macro as its initializer. If C accepts it, there is nothing to report. If not, the present warning stays, with the reason C gives for *this* initialization. It stays a warning because the question does not declare Cove's functions and variables, which a macro may name by their C names.

Three places ask it: a whole initializer, an item of a brace list, and `(T)MACRO`.

### `(T)MACRO` becomes a compound literal node

When C accepts the macro as `T`'s initializer, `cast_type` turns the `Cast` node into a `CompoundLiteral` whose initializer is the macro. The printed C is the same text, and the checks of a compound literal (it has an address, for one) apply without new code.

### Object-like macros with a value keep today's fast answer

`char b[BUFSIZ]` asks nothing. This keeps the user's decision of 2026-12-03 that a header macro which folds a `const` variable counts as constant. A *call* that reads such a variable is judged exactly, so it is an error.[^folded]

---

## Internal Structure

The constant question for `CMSG_SPACE(sizeof(int))`, and the initializer question for a local `struct in6_addr`:

```c
void __cove_value__(void) {
    __typeof__((CMSG_SPACE(sizeof(int)))) *__cove_result__;
    __typeof__(char[(CMSG_SPACE(sizeof(int))) ? 1 : 1]) *__cove_constant__;
    __typeof__((CMSG_SPACE(sizeof(int)))) __cove_integer__ = (CMSG_SPACE(sizeof(int)));
}
```
```c
void __cove_value__(void) {
    struct in6_addr __cove_object__ = IN6ADDR_LOOPBACK_INIT;
}
```

A macro that names a local `constexpr` declares it first, with its value: `constexpr int N = ((int)4);`.

New and changed declarations:

```cpp
// c_headers.h, struct MacroAnswer
/** `__cove_constant__`'s array has a constant length: the text is an integer constant expression; nullopt where C rejects it. */
std::optional<bool> constant;
/** The value of a `constant` text (`__cove_integer__`), where libclang gives one within 64 bits. */
std::optional<WideInt> integer;

// check_internal.h
struct MacroQuestion {              // changed members only
    std::string locals;             // the stand-ins of the locals an expansion names, first in the function's body
    std::string subject;            // what a constant is written for, `the value of 'N'` or `this use of 'SPACE'`; empty otherwise
    const Enumerator *at = nullptr; // the enumerator whose value is written, in an enum question
    bool untold_length = false;     // an array of a length Cove does not know was written with one element
    const SemType *blocking = nullptr;  // why the question cannot be asked; replaces `untold` and every `blocking` parameter
};

struct LengthOperand {
    const Expr *operand = nullptr;  // null for a constant length
    std::string untold;             // why Cove cannot tell; empty for an operand that is not constant
};

// Checker
std::string macro_use_text(Expr *use, MacroQuestion &question);
const MacroAnswer *constant_answer(const Expr *use, MacroQuestion &question);
ConstantValue called_constant(const Expr *call);
const MacroAnswer *initializer_answer(Expr *value, const SemType *target);
```

---

## Ordered Implementation Steps

Run `make` after each step that changes `src/`.

1. **Tests first.** Add the tests of `## Expected Behaviour`: `tests/run/macro_initializers/` (`main.cove`, `shapes.h`, `expected.txt`) for what must build without a warning and print the right values, and the added rows in `tests/diagnostics/variable_length_arrays` and `tests/diagnostics/brace_list_places`. They fail now.

2. **One reason per question.** In `check_internal.h`, replace `MacroQuestion::untold` by `blocking`, and remove the `const SemType *&blocking` parameter from `question_argument`, `enum_value_text`, `enum_name_text`, `enum_call_text`, `enum_stand_in` and `question_type_text`; each sets `question.blocking` when it is null. Update `macro_call_type`, `expansion_type`, `decide_enum` and `check_c_names.cpp:139`. `question_argument` still returns `0` and lets the later arguments be written. No behaviour changes. Check: `grep -rn 'question.untold\|\*&blocking' src/sema` finds nothing, and `make test ONLY='run/* errors/* diagnostics/*'` gives what it gave before, apart from step 1's tests.

3. **The writer serves any constant.** In `check_constant.cpp`, replace the parameter `const Enumerator &at` of the five functions by `question.at` and `question.subject`, and rename them `written_constant`, `written_name`, `written_call`, `written_stand_in` and `written_type`. `decide_enum` sets `at` and `subject = "the value of 'X'"` before each enumerator, so its messages do not change. Then:
    - `written_name` tests for an enumerator of the enum asked only when `question.at` is set.
    - `written_type` sets `question.untold_length` when a level of the type is an array without a known length.
    - A form the writer refuses (the code after the `switch` in `written_constant`) becomes `written_stand_in(expr->sem, question)` when `question.at` is null, `expr->sem` is set and known, and `runtime_operand(expr)` holds. Otherwise it blocks, as today.
    - The refusal of a macro whose expansion names a local moves into `written_name`. It applies when `question.at` is set; otherwise `written_name` calls `expansion_local_type` for each such local and returns the macro's name.

4. **Locals in a question.** `expansion_local_type` appends to `question.locals` instead of its `locals` parameter, skipping a declaration already there. For a constant question (`question.subject` not empty) and a scalar `constexpr` local with an initializer expression, it writes `constexpr <declaration> = <written_constant of the initializer>;`. Value questions keep the plain declaration.

5. **libclang's answers.** In `c_headers.h` and `c_headers.cpp`:
    - add `MacroAnswer::constant` and `integer`;
    - in `read_answer`, beside `__cove_null__`: a valid `__cove_constant__` sets `constant` to whether the canonical pointee's kind is `CXType_ConstantArray`; a valid `__cove_integer__` sets `integer` with `probe_value` when `constant` is true and the variable's type is an integer type; a valid `__cove_object__` sets `value` to its type;
    - write and read both fields in `encoded` and `decoded`, as one line `constant <0, 1 or -> <value or ->`, with the existing `constant_text` and `read_constant`. No version number is needed, as the cache's key holds the digest of the cove binary (`reader_identity`).

6. **The constant question.** In `check_constant.cpp`:
    - `constant_answer(use, question)` sets `question.subject` to `this use of '<name>'`, makes the module that spells the name (`spelling_module`, else `_module`) the current one while it works, as `decide_enum` does, writes the use with `written_call` or `written_name`, and asks. It returns null when `question.blocking` is set or there is no reader. It must not call `written_constant` on `use` itself, which would come back here through `constant_value`.
    - `called_constant(call)` returns `None` unless `calls_c(call)` holds and the callee is a function-like macro or a name no header declares. It returns the answer's `integer` with the type `answer.value` when that is an integer type, `question.defined` is empty and `untold_length` is false. `constant_value` calls it for `ExprKind::Call`.
    - `length_operand` keeps its rules for literals, operators, `sizeof`, enumerators, `constexpr` and object-like macros with a value. For any other name C gives (no Cove symbol and no local), or a call of one, except a C function, it asks `constant_answer`: constant gives `{}`; not constant gives the operand; no answer gives the operand and the reason, from `question.blocking` or `libclang reports "<problem>" for this use of '<name>'`. A name that nothing declares (`holds_undeclared`), and a silent unknown, give `{}`, as they have their own error.
    - `check_array_length`'s warning becomes `Cove cannot tell whether this array's length is a constant, as <reason>, so whether …`, the rest unchanged. The error's text does not change.

7. **The initializer question.** In `check_macros.cpp`:
    - Take the text of a macro use out of `macro_call_type` and `expansion_type` into `macro_use_text(use, question)`: a call with `question_argument`'s arguments, or a name with its locals in `question.locals`. Both callers and the next item use it.
    - `initializer_answer(value, target)` returns null unless `value` is a macro's name or a macro's call, without parentheses, with an unknown type that has a reason, and `target` is an aggregate (`is_aggregate`, moved from `check_compose.cpp`'s unnamed namespace) that depends on no type parameter and is no array without a known length. It writes the use, adds the target's tags with `add_cove_tags(target, true, question)`, returns null if that blocks, and asks the initializer question.
    - `check_initializer` ([check.cpp:464](src/sema/check.cpp#L464)): with an answer, call `convert_value` no more; when `answer->value` is null, call `note_unknown` with `libclang reports "<problem>" for '<name>' as its initializer` and the present wording `only the C compiler checks its conversion to '…'`.
    - `place_value`: an item whose answer has a value fills its member or element, beside `fills_whole`.
    - `cast_type` ([check_expr.cpp:2849](src/sema/check_expr.cpp#L2849)): for a `Cast`, after `type` is known and before `reject_vector_cast`, an answer with a value makes the node a `CompoundLiteral`: a new `Initializer` holds `lhs` as its `expr`, and `lhs` becomes null.

8. **Check the results** against `## Expected Behaviour`; update `expected.txt` of the two diagnostics tests and of `tests/diagnostics/exact_parameters` if a `TWICE(…)` row there changes, reading each changed line. An index test that lists an enumerator's value as not evaluated may now list the value.

9. **std's examples.** In `lib/std/posix/socket.cove`, delete `enum { ROOM = … };` from the examples at lines 858, 1198, 1238, 1284 and 1326 and write the length in the declaration: `alignas(struct cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};`, `[2 * CMSG_SPACE(sizeof(int))]` with its comment at 1238, and `[CMSG_SPACE(sizeof(fds))]` at 1326. In `lib/std/posix/in.cove:1559`, give the comment of `IN6ADDR_ANY_INIT` and `IN6ADDR_LOOPBACK_INIT` an `Example:` that declares one of each and checks them with `IN6_IS_ADDR_UNSPECIFIED` and `IN6_IS_ADDR_LOOPBACK`. Run `make PROFILE=release api-docs`, then `make test ONLY='api/*'`.

10. **Documents,** as `## Documentation Impact` lists.

11. **Lint, tests, size:** `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_constant.cpp`, `src/sema/check_macros.cpp`, `src/sema/check_c_names.cpp` |
| Modify | `src/sema/check.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_compose.cpp` |
| Modify | `src/sema/check.h` (the comment that names `enum_value_text`) |
| Create | `tests/run/macro_initializers/main.cove`, `shapes.h`, `expected.txt` |
| Modify | `tests/diagnostics/variable_length_arrays/{main.cove,vla.h,expected.txt}` |
| Modify | `tests/diagnostics/brace_list_places/{main.cove,half.h,expected.txt}` |
| Modify | `tests/diagnostics/exact_parameters/{main.cove,expected.txt}` |
| Modify | `lib/std/posix/socket.cove`, `lib/std/posix/in.cove`, `docs/api/` (generated) |
| Modify | `docs/spec/2-modules.md`, `docs/spec/5-composition.md`, `docs/spec/7-1-supported-c.md`, `docs/spec/7-13-exact-parameters.md`, `docs/spec/8-generics.md` |
| Modify | `docs/rationale/macro-calls.md`, `docs/rationale/supported-c.md`, `docs/from-c.md` |
| Modify | `ARCHITECTURE.md`, `.agents/ssot/README.md`, `.agents/ssot/{macro-calls,supported-c,brace-lists,exact-parameters}.md` |

---

## Expected Behaviour

All are testable by `make test`. The header of the tests holds:

```c
struct pt { int x; int y; };
#define SPACE(x) ((x) + 4)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define DROP(x) 8
#define CAT(a, b) a##b
#define TWICE_N (2 * N)
static const int k = 5;
#define KSPACE(x) ((x) + k)
#define PT_INIT { 1, 2 }
#define PAIR(a, b) { (a), (b) }
#define THREE { 1, 2, 3 }
#define WORDS_INIT { "a", "b" }
```

**Lengths,** in a function with `int n`, `constexpr int N = 4;`, `int table[6]`, `Buf *p` with `int items[3]; int len;`:

| Length | Result |
| --- | --- |
| `SPACE(4)`, `SPACE(N)`, `SPACE(sizeof(int))`, `SPACE(4) * 2` | no diagnostic; `sizeof` gives 8, 8, 8, 16 |
| `CMSG_SPACE(sizeof(int))`, `CMSG_LEN(3)`, `offsetof(struct pt, y)`, `UINT64_C(4)` | no diagnostic |
| `COUNT(table)`, `COUNT(p->items)`, `DROP(n)` | no diagnostic; 6, 3, 8 |
| `TWICE_N` | no diagnostic; 8 (a false error today) |
| `SPACE(sizeof(Msg))`, `Msg` a packed Cove struct | no diagnostic; the C compiler's size, and Cove states no length |
| `__builtin_offsetof(struct pt, y)`, `__CHAR_BIT__` | no diagnostic |
| `SPACE(n)`, `SPACE(p->len)`, `SPACE(4) + n` | error at the operand that is not constant |
| `KSPACE(4)` | error, as C makes a variable-length array |
| `COUNT` as an object-like macro for the variable `count` (the present test), `MB_CUR_MAX` | error, as today |
| `CAT(a, b)`, with neither `ab` nor a macro of that name | warning, with libclang's `use of undeclared identifier 'ab'` |
| `SPACE(sizeof(T))` in a generic body | warning: this use of `SPACE` depends on `T` |
| `SPACE(s.x)`, `s` a `constexpr` struct | warning: holds a member access |
| an undeclared `LOST(4)` | only the error that it is not declared |

The same lengths at file scope, in a struct member, a typedef and a parameter give the same results where the operand can stand there; test `SPACE(8)` in each.

**The value elsewhere:**

| Use | Result |
| --- | --- |
| `enum { A = SPACE(4), B };` | `B` is 9 |
| `int v[8] = { [SPACE(1)] = 2, 3 };` | `v[6]` is 3 |
| `[[exact]] unsigned char` given `SPACE(4)` / `SPACE(300)` / `SPACE(n)` | passes / error, does not fit / error, an `int` |

**Initializers:** one row per place, one column per kind of macro.

| Place | `PT_INIT` | `PAIR(n, 2)` | `WORDS_INIT` (strings for `int` members) |
| --- | --- | --- | --- |
| local `struct pt a = …;` | accepted | accepted | warning with C's reason |
| file scope or `static` | accepted | accepted for constant arguments | warning |
| a Cove struct `In`, an instance `Gen<int>` with two `int` fields | accepted | accepted | warning |
| item, `Q q = { …, "text" };` | accepted, `q.s` is a `Str` of length 4 | the same | warning at `"text"`, as today |
| designated item, `{ .in = … }` | accepted | accepted | warning |
| `(struct pt)…`, also under `&` and as an argument | accepted | accepted | error, as today |
| `a = …;`, `return …;`, a bare argument | warning, as today | the same | the same |
| `T t = …;` in a generic body | as today | as today | as today |

`int a[3] = THREE;` is accepted. `IN6ADDR_LOOPBACK_INIT`, `PTHREAD_MUTEX_INITIALIZER` and `ATOMIC_FLAG_INIT` are accepted for their types, whole and as items.

---

## Verification

- `make PROFILE=release`, then `make lint`.
- `make test ONLY='run/macro* run/c_* run/exact_parameters run/enum* diagnostics/* errors/* api/* project/test_vscode project/test_query'`, then one `make test` before the branch is done. `make test-checked` runs once, on the stack's tip.
- **Cost.** Time `cove check` of a file that imports `std::posix::socket` and has ten distinct macro-call lengths, with a cold and a warm answers cache, before and after. Warm must not change measurably; record the cold cost per question in the plan's notes. Compare the time of `make test FRESH=1 ONLY='std debug'` before and after, as `constant_value` now asks about macro calls in tests' arguments.
- **No special cases:** `grep -rnE 'CMSG|IN6ADDR|PTHREAD_|_INITIALIZER' src/` finds nothing new.
- **Size,** with `B` the branch's start point: `git diff B -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` minus the same count of `'^-[^-]'` lines (`'^-\s*(…)'`) is at most 150; `git diff --numstat B -- src/`, added minus deleted, is at most 230.
- `make docs`.

---

## Documentation Impact

- **Spec 7.1** ([docs/spec/7-1-supported-c.md:42](docs/spec/7-1-supported-c.md#L42)): a macro's call and a name only the C compiler knows are judged as libclang reads them; the warning is for where it cannot, with the enum constant as the way out.
- **Spec 2.4** ([docs/spec/2-modules.md:130](docs/spec/2-modules.md#L130)): a macro that expands to a brace list stands where C takes an initializer: an object's, an item's of a brace list, and after `(T)`. Anywhere else it has a type Cove cannot tell.
- **Spec 5.5** ([docs/spec/5-composition.md:96](docs/spec/5-composition.md#L96)): a macro that C takes as the member's initializer fills it; drop `PTHREAD_MUTEX_INITIALIZER` as the example of what Cove cannot tell.
- **Spec 7.13** ([docs/spec/7-13-exact-parameters.md:25](docs/spec/7-13-exact-parameters.md#L25)): "C names with a value" includes a function-like macro's call, except one whose size arguments reach a Cove struct; adjust "a call" in the paragraph after the list. **Spec 8.3** ([docs/spec/8-generics.md:122](docs/spec/8-generics.md#L122)): "a macro with a value" includes such a call.
- **Rationale:** `macro-calls.md` gains the two questions, and in **Not chosen** the reading of the macro's tokens for a `{`; `supported-c.md`'s **Cost** loses the sentence on the length warning.
- **From C:** one row in the macro table: `struct in6_addr a = IN6ADDR_ANY_INIT;` and `char b[CMSG_SPACE(sizeof(int))];`, the same in Cove.
- **`ARCHITECTURE.md`:** items 4 and 6: the renamed writer functions, `constant_answer`, `initializer_answer` and the new probes.
- **`.agents/ssot/`:** record the user's decision of 2026-12-24 in `macro-calls.md` and this plan's choices; delete the first known gap of `supported-c.md` and its `length_operand` line's old rule; narrow the first gap of `brace-lists.md`; add the gap of `## Potential Challenges`; update the index lines of the four areas.

---

## Potential Challenges

- **Constness that depends on a wrong size.** A macro that divides by an expression of a Cove struct's size may be constant with the question's layout and not with the real one. Record it as a known gap in `macro-calls.md`: it needs a zero divisor made from a packed or aligned struct's size, and no value is given there in any case.
- **Enums that name themselves.** `enum { A = sizeof(int), B = SPACE(A) };` asks about `A` while its enum is being decided. `_enumerators_in_progress` and `_open_enums` end the recursion with the silent unknown, so `B`'s value stays untold. Add this enum to the run test and check that it ends.
- **A length read before its operand is checked.** `lower_type` may compute a file-scope array's length before `check_expr` has typed its operand. The writer then refuses a form it needs the type of, and the length is one Cove does not know, as today; `check_array_length` runs after the check and is exact.
- **Rewriting a `Cast` node.** The resolver and the parser have already run, so only the checker, the index and the printer see the new node. Check hover on the macro in `(struct pt)PT_INIT` with `cove query show`.

---

## Critical Files

- `src/sema/check_constant.cpp`: `length_operand`, `constant_value`, `decide_enum` and `enum_value_text` with its helpers, the precedent this plan extends.
- `src/sema/check_macros.cpp`: `value_snippet`, `add_cove_tags`, `question_argument`, `macro_call_type`, `expansion_type`.
- `src/sema/c_headers.cpp`: `probe_value`, `read_answer`, `HeaderReader::ask`, `encoded`, `decoded`.
- `src/sema/check_compose.cpp`: `place_value`, `fills_whole`, `is_aggregate`.
- `docs/spec/7-13-exact-parameters.md` and `.agents/ssot/supported-c.md`, for the rules that must not change.

---

## Non-Goals

- Object-like macros that fold a `const` variable, in a length: the user's decision of 2026-12-03 stands.
- An error, instead of the warning, for a brace-list macro where C takes no initializer (`a = PT_INIT;`). The warning is true and the C compiler reports it.
- A macro that names a Cove function or variable by its C name: the question does not declare them, a gap already recorded.
- The length of `int a[] = THREE;`: accepted and printed as now, and Cove states no length for it.
- `sizeof` as a value in `[[exact]]` arguments, and constant arguments in the null pointer question (`NullAnswer::CannotTell`): spec 7.13 and 4.1 keep their rules.
- Members of `constexpr` structs in lengths, a recorded gap.

---

## Notes

[^budget]: Estimated from the steps: about 22 lines for the answers and their cache lines, 45 for the constant question and `length_operand`, 40 for the initializer question and its three places, 20 for locals and stand-ins in the writer, 15 for declarations, and about 10 fewer from merging the two reasons and dropping the parameters. That is about 130 net; steps 2 and 3 also change about 70 lines in place. The estimate comes from reading the code, not from a prototype.

[^precedent]: `value_snippet` and `CReader::ask` type a macro ([src/sema/check_macros.cpp:19](src/sema/check_macros.cpp#L19)), and `decide_enum` asks for an enum's type with its values written as C ([src/sema/check_constant.cpp:842](src/sema/check_constant.cpp#L842)). The gap entry in `.agents/ssot/supported-c.md` already named the fix: "a libclang question per call would answer it". Reading the macro's replacement for a leading `{`, or evaluating its tokens in Cove, was rejected: both repeat the preprocessor, and neither knows whether the list fits the type.

[^probe]: Tried on 2026-12-24 with libclang 20 and `-std=c2x`. Constant array: `CMSG_SPACE(sizeof(int))` (value 24), `SPACE(-9)` (value -5), `2 * N` with a local `constexpr` (8), `offsetof` (4), `__builtin_strlen("abc")` (3). Variable array: a macro that reads a `static const int`, an `extern` variable, a stand-in, `1/0`. An undeclared name makes the probe invalid. An enumerator, `enum { E = (call) };`, would not do: clang folds the `static const int` there with only a pedantic warning, while the array is variable. The initializer question accepted `IN6ADDR_LOOPBACK_INIT` and `PTHREAD_MUTEX_INITIALIZER` for their types, and rejected a string for an `int` member.

[^widening]: The alternative is to use the value for array lengths only. Then `enum { N = SPACE(4) }` and `char b[SPACE(4)]` would differ, and an `[[exact]]` parameter would take `SIZE` but not `SPACE(4)`, two answers to one question. The wider rule turns some errors into accepted code. It rejects one new thing: a macro call whose constant value an `[[exact]]` parameter or a checked index does not hold.

[^folded]: With `static const int k = 5;` and `#define K k`, `char b[K]` is silent today, and `-Wvla` shows that clang makes a variable-length array. The new question would tell it apart: `length_operand` would ask about every object-like macro that is not an enumeration constant, one cached question each, and the `valued` shortcut would go. That reverses a decision of the user's, so it is a question in this plan's report.

## Implementation Notes

- **A user decision changed the plan during the work** (2026-12-24): a length written with a header macro that reads a `const` object, `static const int k = 5;`, `#define K k`, `char b[K];`, is a fixed-length array in the generated C. The plan kept the behaviour of 2026-12-03. So `length_operand` now asks about every macro in a length but C's enumeration constants, `KSPACE(4)` is accepted with the length 9 instead of being the error of `## Expected Behaviour`, and a use C takes for no constant, but whose value clang knows without side effects, is computed by the C compiler (see "The C compiler judges the whole length" below). The decision covers the macro only, so the object's own name, a header's or Cove's, stays an error. The source budget grew by 25 code lines for it.
- **A macro's use in a constant question keeps the C of its arguments.** The plan wrote a part whose value Cove knows as that value. But then `SPACE(K)` would be constant to the question and a variable-length array in the program. So only Cove names are written by value there; an enum question writes as before.
- **Locals that a call's expansion names.** The plan declared them for object-like macros only. A call such as `PLUS_SHADOWED(1)`, whose expansion names a `constexpr` local spelled like a header's constant, would have got the header's value, a wrong length. `note_expansion_locals` now records them for a call's callee too (`src/sema/resolve.cpp`, `src/parse/ast.h`, not in the plan's table), and the constant and initializer questions declare them.
- **`{}` as a macro.** C reads `({})` as a `void` statement expression, so `struct pt p = PT_ZERO;` with `#define PT_ZERO {}` was a false error. `initializer_answer` asks for a `void` macro use too.
- **More than one initializer.** `#define M { 1, 2 }, more` would make `T x = M;` declare a second object, so libclang takes it. `read_answer` counts the line's declarations, and the warning says that the expansion is more than one initializer.
- **Anonymous members.** A question declares a Cove struct's fields flat, so a brace list for one with an anonymous member could be judged wrongly. `initializer_answer` asks nothing there and the present warning stays; a known gap.
- **`fills_whole` asks the initializer question,** not `place_value` alone, as `braced_fix` needs the same answer.
- **`__builtin_offsetof(struct pt, y)`** needed its member argument's text, which only a macro call's arguments had: `assign_untold_roles` now keeps it.
- **A value only where the question is exact.** The plan withheld a value for a Cove struct and an array of unknown length. Review rounds 1 and 2 found more that a question writes otherwise than the program has it: `__LINE__`, `__func__`, an object's `alignas`, a typedef's alignment, read by `alignof`, `offsetof` or `sizeof` of a struct around it. The generated C, which first held the question's value, then had a wrong length. Round 3 found the text a `#` reads and, the other way, valid lengths refused for `sizeof` of a Cove struct. So the C compiler now computes the length itself, and no value of Cove's reaches the generated C. For the values Cove still uses, in `[[exact]]`, slice bounds, designators and enumerators, a list of such cases does not end, so the rule is turned round: `MacroQuestion::exact` starts true, and every writer clears it for what it does not write exactly (`written_stand_in`, `written_type`, `written_object_type`, `written_call`, `declare_expansion_local`); a question with a Cove tag is never exact. A header's typedef is now written by its name, which is exact, and only the names whose value depends on their place are listed, which are made errors before the value's line (`refused_names`). Invariant: a value is used only where the question's C means what the program's does.
- **An array with a written length Cove does not compute, and an initializer,** `char a[sizeof(long) * 2] = {};`, was typed as if completed by its initializer, `char[0]`, on the base too. A question then wrote a wrong size, and `a[0:9]` was a false error. `completed_array` now completes only `[]` (`src/sema/check_type.cpp`, not in the plan's table).
- **A cast over a macro** is asked about whole where the macro alone is no constant, as `(int)RATE` with `#define RATE 2.5` is one to C.
- **Test changes the plan did not list:** `tests/diagnostics/enum_underlying_asked` had an enumerator `TWICE(1500000000u)` as one whose value Cove does not know; it is known now, so the row uses `sizeof`. `exact_parameters` did not change.
- **Cost, measured** with the release build: a new question takes about 5 ms with a cold answers cache, and nothing measurable with a warm one. `cove check` of a file that imports `std::posix::socket`: ten lengths `CMSG_SPACE(n)` 169 ms before and 221 ms after cold, 46 ms both warm; ten object-like macros as lengths 105 ms before and 161 ms after cold, 46 ms both warm; ten literal lengths 106 ms both cold. `cove check --tests` of `tests/std` asks 287 questions instead of 283, and its time does not differ beyond the noise, 14 to 17 s cold and 1.3 to 1.4 s warm.
- **The C compiler judges the whole length.** After round 3 each macro in a length printed as `(__builtin_constant_p((use)) ? (use) : -1)`. An independent review found that arithmetic around it absorbs the `-1`, `char b[K + 8]` with 7 elements where the value was not known, and that a generic body and a use whose question was not exact still printed the bare macro, a variable-length array. So `Type::computed_length` now marks the array, not the operand, wherever the question does not prove the length constant exactly as the program has it, the generic case and a deferred statement included, and the length prints as `sizeof(struct { char length[__builtin_constant_p(0) ? (L) : 0]; })`. clang computes `L` if it can and otherwise rejects the member. This differs from the reviewer's model, the same `?:` with `-1` around the whole length: that one expands the macro twice, which `__COUNTER__` and a macro that defines a tag do not take. The warning that Cove cannot tell, `LengthOperand` and the marking of each operand went away. The cost: `cove check` says nothing of such a length, and clang's error holds the printed struct's text.
- **Arguments of a designated brace list.** A second independent review found that `struct ops h = OPS(close);`, with `#define OPS(fn) { .close = fn, .flags = 3 }`, silently took libc's `close`, not the module's: the role probes called the macro only as a statement, where a designator is a syntax error that hides every marker, so the argument was kept as written. `role_probes` now calls it as an initializer too, which decides a piece not looked up where each statement view has a syntax error, and the argument is checked, lowered and named as any other. Where a syntax error still hides one, `misread` compares its names with what libclang's answer says C looks up. A third review found that an argument which is no expression, `.k = 7`, `<<` or `struct { … }`, then became a hard parse error, since a marker is a name, which fits wherever C takes one. So a role read only from the initializer is `MacroRole::perhaps`: `Parser::parses_as` tries the argument in a copy of the parser, with its diagnostics postponed and dropped, and one that does not parse is kept as written. That covers a braced argument too.
- **A slice without an end** printed Cove's value of the array's length, which is another where a deferred statement's copy or `__LINE__` gives the array another length. It first printed the C array's own length by `sizeof` everywhere, which is 0/0 for elements of size 0. Now `SemType::length` is unknown for an array sized by a macro whose value depends on its place, or by any in a deferred statement; only there is `sizeof` printed, 0 for elements of size 0, and constant bounds are checked at run time. Any other slice, a whole array's conversion included, has its count. That fixes the `__LINE__` faults of the base, a slice's length and a bound checked against a wrong one.
- **Review:** three rounds, each with a blocking finding on the same root, that a question's C is not the program's, then three independent ones, the notes above. A fourth independent one read the change that followed the last. It found that an array declared outside a deferred statement lost its known length, and with it its compile-time bounds, when the statement was the first to use it, as the checker asked where it was, not where the array is written: `Type::in_defer` now says that. It also found that `(*p)[1:3]` with a length Cove does not know failed in clang, and that nested macro calls were tried 2^n times. The coordinator fixed the three; no reviewer has read those fixes. The programs of all reviews give C's own values, or an error of the C compiler.
- **Size:** `src/` net +239 code lines, +445 in all, against +150 and +230, and the 25 code lines the user's decision added; 55 of them came with the last two reviews' fixes. The total is over, as the exactness rule and its writers carry comments. The tests add 522 lines against 170, since the lengths a header's `const` gives, the refused initializers and each thing a question cannot write exactly have rows of their own.
