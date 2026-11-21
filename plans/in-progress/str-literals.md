---
depends-on: [std-strings]
---

# String Literals as `Str` — Implementation Plan

## Overview

A string literal becomes a `std::string::Str` where the type checker sees that a `Str` is wanted. That covers an initializer, a call argument, a `return`, the right side of `=`, and a branch of `?:` in one of those places. The literal lowers to `(struct std__string__Str){ "…", sizeof("…") - 1 }`. When the literal is a whole initializer, it lowers to the braces alone, `{ "…", sizeof("…") - 1 }`, so static and file-scope objects work. Everywhere else a literal stays C's `char` array, so `printf("hi")` and every C call are unchanged.

```cove
Str key, Str value, bool found = line.cut("=");   // was line.cut(view("="))
static const Str keywords[] = { "if", "else" };   // was not possible
```

This plan follows [plans/std-strings.md](plans/std-strings.md), which adds `std::string` with `struct Str { const char *data; size_t len; }` and `string::view`. The compiler change sits in the type checker ([src/sema/check_expr.cpp](src/sema/check_expr.cpp), [src/sema/check.cpp](src/sema/check.cpp), [src/sema/check_results.cpp](src/sema/check_results.cpp)) and the C printer ([src/backend/c_printer.cpp](src/backend/c_printer.cpp)), with one new field on `Expr`. The spec gets a section 7.7. The rationale, tour, From C to Cove, README, `docs/std/string.md`, `docs/std/text.md` and CLAUDE.md get short additions.

**Size budget (hard).** About 50 lines of code in `src/` and about 85 with this repo's doc comments and blank lines. Limits for `git diff --shortstat main -- src/`: **at most 110 insertions and at most 15 deletions.** Code lines (neither blank nor comment) added under `src/` must stay at or below 65. If the implementation passes any limit, stop and report instead of trimming by special cases.[^budget] Tests are about 120 lines and docs about 120.

---

## Decisions Made by the User

These were made on 2026-11-21 and are not open.

1. The literal is typed by its context. A literal prefix (`s"…"`) and exported macros are rejected.
2. Only literals convert, never `char *` values. This is not a general implicit conversion.
3. Only std's `Str` (`std::string::Str`) gets the conversion. The checker knows it as a language item, as Rust's compiler knows `str`. A user-defined `Str` gets nothing.
4. The plan follows the std-strings plan. `string::view` stays for C strings, and existing `view("…")` code keeps compiling.
5. It is a language change, so the spec, rationale, tour, From C to Cove table, README feature list and `docs/std/string.md` all change in the same work, per CLAUDE.md.
6. Minimal design with a hard size budget (above).
7. A literal does not convert where a `Utf8` is wanted, for now; `utf8::validate("…")` is the way a literal becomes one. Converting with a compile-time check of the bytes is a future item, recorded in NOTES.md and the spec's open questions.

---

## Architecture Decisions

### The checker marks the literal; the printer prints it

The checker records the conversion on the literal's `Expr`, in a new field `Expr::str_literal` holding `Str`'s tag symbol. The printer reads that field and prints the `Str` value. This is how the checker already hands lowering decisions to the printer: `Checker::check_forwarding` ([src/sema/check_expr.cpp:364](src/sema/check_expr.cpp#L364)) records `Expr::va_callee`, and `call_text` prints it ([src/backend/c_printer.cpp:180](src/backend/c_printer.cpp#L180)). `Expr::inline_callee` works the same way.

The checker has no "expected type" that flows down into expressions: it types each expression bottom up and memoizes the result in `Expr::sem`. So the conversion is a step that runs after an expression is checked, at each place where the checker already knows the target type.[^bottom-up] Initializers already receive their target: `Checker::check_initializer(init, target)` ([src/sema/check.cpp:160](src/sema/check.cpp#L160)) gets the declared type, and brace lists pass each item the type that `InitCursor` or the designators reach ([src/sema/check_compose.cpp:273](src/sema/check_compose.cpp#L273)).

### `Str` is recognized by its symbol, not by how the program spells it

A target type is std's `Str` when it is a tag type whose symbol is named `Str` and belongs to the module `std::string`. Qualifiers and typedefs do not matter, since `SemType` has typedefs resolved and the check reads the tag. So `const Str`, `typedef Str Text;`, `string::Str` and `import std::string { Str as S };` all convert. No program can define another module named `std::string`, because `std::` modules come only from the system directory (spec 2.6), so the module name and symbol name identify the struct.[^lang-item]

### Where a literal converts

A literal converts in these places. Each is a place where C converts a value "as if by assignment" to a declared type.

| Place | Target | Hook |
| --- | --- | --- |
| Initializer of an object, at any scope | the declared type | `Checker::check_initializer` |
| Brace list item, positional or designated | the member or element type the list reaches (spec 5.5) | `Checker::check_initializer`, reached from `check_initializer_list` |
| Call argument | the parameter's type in the callee's prototype; not the arguments after `...` | `Checker::convert_literal_arguments`, from `Checker::check_expr` |
| `return e;` | the function's return type | `Checker::check_statement_expr` |
| `return a, b;` | each value's element type (spec 6.2) | `Checker::check_results_return` |
| `x = e` | the type of `x` (plain `=` only) | `Checker::assign_type` |
| A branch of `?:` | the target of the `?:` itself, when it is in one of the places above | inside `Checker::convert_literal_to_str` |

Parentheses around the literal make no difference. Call arguments include every form of spec 3.4: `f("x")`, `x.m("x")`, a promoted method such as `text.starts_with("Gr")` on a `Utf8`, `T::f("x")`, `Tr::m(p, "x")` and a call through a function pointer.

Nothing else converts: destructuring (its values come from a call), the comma operator, `_Generic`, casts (C does not allow a cast to a struct type), and `.` on a literal (`"abc".len` stays an error, spec 4.1).[^contexts]

### A literal item takes the whole `Str`, so brace elision never starts at it

In a brace list, a positional literal whose member or element is a `Str` converts and fills that whole member. It never starts brace elision into `Str`'s fields. *Brace elision* is C's rule that lets the items of a nested struct go without their own braces. A brace list for a `Str` object itself is unchanged, since its first member is `const char *`:

| Cove | Meaning |
| --- | --- |
| `static const Str words[] = { "if", "else" };` | two elements, lengths 2 and 4 |
| `struct Entry { Str key; int value; }` and `Entry e = { "one", 1 };` | `key` is `"one"` with length 3, `value` is 1 |
| `Str s = { "abc", 2 };` | C's meaning: `data` is `"abc"`, `len` is 2 |
| `Str s = { "abc" };` | C's meaning: `data` is `"abc"`, `len` is 0 |

The checker follows a brace list's position only as far as `InitCursor` can ([src/sema/check_compose.cpp:20](src/sema/check_compose.cpp#L20)). After the place is lost (an item whose type the frontend cannot see, a nested designator), a literal item is not converted and C's brace elision applies to it, as CLAUDE.md's known gaps already describe for designators.

### Which literals convert

A literal converts when its first piece is a plain literal, `"…"`. That is the same test that gives a literal its `char` array type today ([src/sema/check_expr.cpp:60](src/sema/check_expr.cpp#L60)). Later pieces may be literals or string macros (spec 2.4): `"%" PRId64 "\n"` converts. These do not convert and keep their C meaning, so the C compiler rejects them where a `Str` is wanted:

| Literal | Converts? | Why |
| --- | --- | --- |
| `"hi"`, `"a" "b"`, `"%" PRId64` | yes | first piece is a plain literal |
| `u8"hi"`, `u"hi"`, `U"hi"`, `L"hi"` | no | an encoding prefix; `u8` is `unsigned char` in C23 and the others are wide |
| `PRId64 "\n"` | no | first piece is a macro; write `"" PRId64 "\n"` |

A plain literal is already UTF-8 bytes: Cove sources are UTF-8, and gcc and clang keep them as UTF-8 bytes by default.[^prefixes]

### The length is `sizeof(literal) - 1`, counted by the C compiler

The printer writes the literal twice, once as the pointer and once under `sizeof`. `sizeof` gives the size of the literal's array as C reads it: escapes decoded, adjacent pieces joined, string macros expanded, the terminating null byte counted. Subtracting 1 removes that terminator, so `"a\0b"` has length 3 and `""` has length 0. `sizeof` does not evaluate its operand, so no second copy of the string exists in the program.[^length]

| Cove literal | `len` |
| --- | --- |
| `"hello"` | 5 |
| `""` | 0 (`data` points at the literal's null byte, never null) |
| `"a\0b"` | 3 |
| `"ab" "cd"` | 4 |
| `"\x41\n"` | 2 |
| `"%" PRId64` | the expanded literal's length, 3 with glibc on x86-64 (`"%ld"`) |

### Braces alone for a whole initializer, a compound literal elsewhere

When the literal itself, with no parentheses around it, is the whole initializer of an object or of a brace list item, the printer writes `{ "…", sizeof("…") - 1 }`. Everywhere else it writes the compound literal `(struct std__string__Str){ "…", sizeof("…") - 1 }`. The brace list is a constant expression, so `static` and file-scope objects work. A compound literal is not a constant expression in C23, so it cannot initialize a static object.[^braces]

| Cove | Generated C (module `m`) |
| --- | --- |
| `Str s = "hi";` | `struct std__string__Str s = { "hi", sizeof("hi") - 1 };` |
| `static const Str w[] = { "if" };` | `static const struct std__string__Str w[] = {{ "if", sizeof("if") - 1 }};` |
| `n = m::width("abc");` | `n = m__width((struct std__string__Str){ "abc", sizeof("abc") - 1 });` |
| `return c ? "yes" : "no";` | `return c ? (struct std__string__Str){ "yes", sizeof("yes") - 1 } : (struct std__string__Str){ "no", sizeof("no") - 1 };` |

The printer prints the C struct name from `Expr::str_literal`'s `c_name`. Every module's types go into `cove_types.h` (CLAUDE.md, Backend), so the struct is defined wherever the literal is printed, even in a module that does not import `std::string` itself but calls a function taking a `Str`.

### `Utf8`: no conversion (user decision 7)

A literal where a `std::text::utf8::Utf8` is wanted does not convert, because that would skip `utf8::validate`. `utf8::validate("Grüße")` converts its argument to `Str` and checks it. The user confirmed this on 2026-11-21. The spec records the compile-time-checked conversion in its open questions as a future item.[^utf8]

A brace list that builds a `Utf8` by hand, `(utf8::Utf8){ "x" }`, does convert the item, because the member `bytes` is a `Str`. Cove already cannot stop code from writing `(Utf8){ … }`. The std-strings docs say only `validate` makes one.

---

## Public API

The language change is spec 7.7, drafted under Documentation Impact. `std::string`'s API does not change.

`Expr` gets one field, placed after `va_callee` in [src/parse/ast.h](src/parse/ast.h) (struct at [line 463](src/parse/ast.h#L463)):

```cpp
/** Type checking: for a string literal converted to std::string's `Str` (spec 7.7), `Str`'s tag symbol. */
const Symbol *str_literal = nullptr;
```

`Checker` gets two private members, declared in the `// check_expr.cpp` block of [src/sema/check_internal.h:150](src/sema/check_internal.h#L150), after `float_literal_type`:

```cpp
void convert_literal_to_str(Expr *expr, const SemType *target);
void convert_literal_arguments(Expr *call);
```

---

## Internal Structure

### `src/sema/check_expr.cpp`

Add `is_std_str` to the anonymous namespace at the top, after `is_pointer` ([line 21](src/sema/check_expr.cpp#L21)):

```cpp
/** True for std::string's `Str` with any qualifiers: the struct a string literal converts to (spec 7.7). */
bool is_std_str(const SemType *type) {
    const Symbol *sym = type != nullptr && type->kind == SemKind::Tag ? type->tag->sym : nullptr;

    return sym != nullptr && sym->name == "Str" && sym->module != nullptr && sym->module->name == "std::string";
}
```

Add the two members after `Checker::check_forwarding`:

```cpp
/**
 * Convert `expr` to `target` when `target` is std::string's `Str` and `expr`, parentheses aside, is a string literal
 * whose first piece has no encoding prefix, or a `?:` whose branches may be such literals (spec 7.7). A converted
 * literal records Str's symbol for the emitter and takes Str as its type.
 */
void Checker::convert_literal_to_str(Expr *expr, const SemType *target) {
    if (expr == nullptr || !is_std_str(target)) {
        return;
    }

    expr = strip_parens(expr);

    if (expr->kind == ExprKind::Conditional) {
        convert_literal_to_str(expr->lhs, target);
        convert_literal_to_str(expr->rhs, target);
        expr->sem = conditional_type(expr);
    } else if (expr->kind == ExprKind::StringLiteral && expr->text.starts_with('"')) {
        expr->str_literal = target->tag->sym;
        expr->sem = _types.without_quals(target);
    }
}

/** Convert each string literal argument of `call` whose parameter in the callee's prototype is `Str` (spec 7.7). */
void Checker::convert_literal_arguments(Expr *call) {
    const SemType *callee = is_unknown(call->lhs->sem) ? nullptr : _types.decayed(call->lhs->sem);

    if (callee == nullptr || !is_pointer(callee) || callee->base->kind != SemKind::Function) {
        return;
    }

    // `x.m(a)` passes x as the generated first parameter `self` (spec 3.1); `Tr::m(p, a)` passes p as written.
    size_t first = call->method != nullptr && call->lhs->kind == ExprKind::Member ? 1 : 0;
    const std::vector<const SemType *> &params = callee->base->params;

    for (size_t i = 0; i < call->args.size() && first + i < params.size(); i++) {
        convert_literal_to_str(call->args[i], params[first + i]);
    }
}
```

Facts the code relies on:

- `call->lhs->sem` holds the callee's type after `compute_type` for every call form. A plain call checks its callee (`check_expr(expr->lhs)` in `call_type`). `member_call_type` sets `member->sem` to the method's function type, or to the field's type for a call through a field. `trait_call_type` sets `callee->sem`. Decaying turns a function type into a pointer to it, as `function_result` does ([line 350](src/sema/check_expr.cpp#L350)).
- A method's function type includes the generated `self` parameter, because pass 1 adds it to the declarator (`Parser::add_self_parameter`). So `x.m(a)` skips one parameter. `Tr::m(p, a)` also sets `call->method`, but its callee is a name and `p` is written as the first argument, so it skips none.
- Re-running `conditional_type` after converting the branches is safe: every operand is memoized, so it only recomputes the `?:` type, which becomes `Str` when both branches are `Str`. That keeps `might_elide_braces` ([src/sema/check_compose.cpp:69](src/sema/check_compose.cpp#L69)) from losing a brace list's place after a `?:` item.
- Setting the literal's `sem` to `Str` has the same effect for a literal item. `might_elide_braces` runs after `check_initializer(item.value, type)` ([src/sema/check_compose.cpp:293](src/sema/check_compose.cpp#L293)) and sees a `Str` value for a `Str` member, so the list keeps its place.

### The hooks

- [src/sema/check_expr.cpp:42](src/sema/check_expr.cpp#L42), in `check_expr`: after `check_forwarding(expr);` add `convert_literal_arguments(expr);`.
- [src/sema/check_expr.cpp:106](src/sema/check_expr.cpp#L106), in `assign_type`: after `check_expr(expr->rhs);` add

  ```cpp
  if (expr->op == "=") {
      convert_literal_to_str(expr->rhs, target);
  }
  ```

- [src/sema/check.cpp:165](src/sema/check.cpp#L165), in `check_initializer`: after `check_expr(init->expr);` add `convert_literal_to_str(init->expr, target);`. For a brace list `init->expr` is null, which the function accepts.
- [src/sema/check_results.cpp:50](src/sema/check_results.cpp#L50), at the end of `check_statement_expr`:

  ```cpp
  const SemType *function = _function != nullptr ? decl_type(_function) : nullptr;

  if (stmt->kind == StmtKind::Return && function != nullptr && function->kind == SemKind::Function) {
      convert_literal_to_str(stmt->expr, function->base);
  }
  ```

- [src/sema/check_results.cpp:111](src/sema/check_results.cpp#L111), in `check_results_return`: turn the range loop into an index loop that also converts each value when `i < results->results.size()`, with `results->results[i]` as the target. The lowering writes each value into a temporary of its element type ([src/backend/c_statements.cpp](src/backend/c_statements.cpp), `results_return_text`), where the compound literal is valid.

### `src/backend/c_printer.cpp`

Add `str_literal_text` to the anonymous namespace at the top, after the forward declaration of `initializer_text` ([line 12](src/backend/c_printer.cpp#L12)):

```cpp
/**
 * A string literal converted to std::string's `Str` (spec 7.7): `{ "…", sizeof("…") - 1 }` when it is a whole
 * initializer, else that list in a compound literal of Str's C type. `sizeof` counts the bytes as C reads the literal.
 */
std::string str_literal_text(const Expr *literal, bool whole_initializer) {
    std::string value = "{ " + literal->text + ", sizeof(" + literal->text + ") - 1 }";

    return whole_initializer ? value : "(struct " + literal->str_literal->c_name + ")" + value;
}
```

- In `expr_text` ([line 461](src/backend/c_printer.cpp#L461)), take `ExprKind::StringLiteral` out of the shared literal cases and return `expr->str_literal != nullptr ? str_literal_text(expr, false) : expr->text`.
- In `initializer_text` ([line 507](src/backend/c_printer.cpp#L507)), return `init->expr->str_literal != nullptr ? str_literal_text(init->expr, true) : expr_text(init->expr)` for a non-list initializer. A parenthesized literal is a `Paren` node without the field, so it falls through to `expr_text` and prints as a compound literal inside its parentheses.

---

## Ordered Implementation Steps

1. **Add `Expr::str_literal`** to [src/parse/ast.h](src/parse/ast.h) after `va_callee`, as in Public API. Check: `make` builds.
2. **Add the checker members** to [src/sema/check_internal.h](src/sema/check_internal.h) and [src/sema/check_expr.cpp](src/sema/check_expr.cpp) (`is_std_str`, `convert_literal_to_str`, `convert_literal_arguments`), per Internal Structure. Check: `make` builds with clang-tidy clean.
3. **Wire the hooks** in `check_expr`, `assign_type`, `check_initializer`, `check_statement_expr` and `check_results_return`, per "The hooks". Check: `grep -c 'convert_literal_to_str(' src/sema/check.cpp src/sema/check_results.cpp` prints 1 and 2, and `grep -n 'convert_literal_arguments(expr)\|convert_literal_to_str(expr->rhs, target)' src/sema/check_expr.cpp` shows the `check_expr` and `assign_type` hooks.
4. **Print the conversion** in [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `str_literal_text`, the `expr_text` case and `initializer_text`. Check: `make`; then `build/debug_checked/cove emit` of a scratch file holding `import std::string { Str }; Str g = "hi"; size_t f(Str s) { return s.len; } size_t h() { return f("abc"); }` prints `= { "hi", sizeof("hi") - 1 };` and `(struct std__string__Str){ "abc", sizeof("abc") - 1 }`.
5. **Create `tests/run/str_literals/`** (`main.cove`, `expected.txt`) covering the Expected Behaviour run cases. Check: `make test` passes `run/str_literals` and every other test.
6. **Update `lib/std/string.cove`**: replace the part of `view`'s doc comment about literals with "For a literal, write the literal itself where a `Str` is wanted (spec 7.7): it keeps every byte, `\0` included, and calls no `strlen`." Check: `grep -n 'spec 7.7' lib/std/string.cove` shows the line.
7. **Update the spec** (Documentation Impact): new section 7.7 and the open-question bullet. Check: `make test` compiles `labels.cove`.
8. **Update the rationale, tour, From C to Cove, README, `docs/std/string.md`, `docs/std/text.md`, CLAUDE.md and NOTES.md** (Documentation Impact). Check: `make test` passes, including the changed whole-file blocks; `grep -ln 'spec.md#77-string-literals-as-str\|rationale.md#string-literals-as-str' README.md docs/*.md docs/std/*.md` lists README.md, tour.md, from-c.md, string.md and text.md.
9. **Count the budget.** `git diff --shortstat main -- src/` must show at most 110 insertions and 15 deletions, and `git diff main -- src/ | grep -E '^\+' | grep -vE '^\+\+\+|^\+\s*$|^\+\s*(//|/\*\*|\*)' | wc -l` at most 65.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_results.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `lib/std/string.cove` |
| Create | `tests/run/str_literals/main.cove` |
| Create | `tests/run/str_literals/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/text.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

### Run cases (`tests/run/str_literals/`)

One `main.cove` with `import std::io;`, `import std::string { Str, view };`, `import std::text::utf8;` and `import std::libc::stdint;` (for `PRId64`), printing each result with `io::printf`, using `%.*s` with `(int)s.len, s.data` for contents and `%zu` for lengths. The generated C must compile under the test runner's `-pedantic-errors -Werror`, which also proves the static initializers are constant.

| Code | Result |
| --- | --- |
| file scope `Str greeting = "hello";` | `greeting.len` 5, contents `hello` |
| block scope `static const Str words[] = { "if", "else", "while" };` | 3 elements; lengths 2, 4, 5 |
| `Str empty = "";` | `len` 0, `data != nullptr` |
| `Str z = "a\0b";` | `len` 3, `z.data[2]` is `'b'` |
| `Str joined = "ab" "cd";`, `Str esc = "\x41\n";` | 4; 2 |
| `Str fmt = "%" PRId64;` | `fmt.len == strlen(fmt.data)` is true |
| `Str p = ("paren");` | 5 |
| `const Str c = "const";`, `typedef Str Text;` `Text t = "typedef";` | 5; 7 |
| `struct Entry { Str key; int value; }`, `Entry e = { "one", 1 };` | `e.key` `one` (3), `e.value` 1 |
| `Entry d = { .value = 2, .key = "two" };` | `d.key` `two` |
| `Str partial = { "abc", 2 };` | C's meaning: contents `ab` |
| `size_t width(Str s) { return s.len; }` called as `width("four")` | 4 |
| `size_t (*fp)(Str) = width;` then `fp("fives")` | 5 |
| `Str line = "key=value";` then `Str k, Str v, bool found = line.cut("=");` | `key`, `value`, 1 |
| `utf8::Utf8 text, bool ok = utf8::validate("Grüße");` then `text.starts_with("Gr")` | ok 1, true (promoted method) |
| `Str name() { return "cove"; }` | `name().len` 4 |
| `(Str, int) pair() { return "pair", 2; }` destructured | `pair`, 2 |
| `Str pick(bool b) { return b ? "yes" : "no"; }` | `pick(true)` `yes`, `pick(false)` `no` |
| `Str s = view("x"); s = "assigned";` | 8 |
| `e.key = "field";` and, through `Entry *ep = &e;`, `ep.key = "ptr";` | 5; 3 |
| `Str arr[2] = {}; arr[1] = "elem";` | 4 |
| `view("abc").len` | 3 (old code keeps compiling) |
| `const char *cp = "plain";` and `io::printf("%s\n", cp)` | unchanged C: prints `plain` |

### Checked by hand with `cove emit`

These cases leave the literal to C, so a run test cannot show them. Check each in a scratch file with `build/debug_checked/cove emit` and read the generated C:

| Code | Generated C |
| --- | --- |
| a module of the source root with its own `struct Str { const char *data; size_t len; }` and `size_t f(Str s)`, calling `f("x")` | `f("x")` unchanged (the call's C then fails to compile, as in C) |
| with std's `Str`: `width(u8"x")`, `width(L"x")` | literal unchanged |
| with std's `Str`: `printf("%zu\n", (size_t)3)` | unchanged |
| `utf8::Utf8 u = "x";` | literal unchanged; the C compiler rejects the initializer |

### Unchanged

Every existing test passes, including the std-strings tests that still use `view("…")`.

---

## Verification

- `make` then `make test`: all tests pass, including `run/str_literals` and the changed whole-file blocks of the spec, rationale, `docs/std/string.md` and `docs/std/text.md`.
- Run `tests/run/str_literals/main.cove` with `--cc clang-18 --cflag -fsanitize=address,undefined --cflag -fno-sanitize-recover=all`: same output, no report.
- The hand-checked `cove emit` cases above.
- No `strlen` at `-O0`: `cove emit` a file holding `import std::string { Str }; size_t f(void) { Str s = "hello"; return s.len; }`, compile its C with `gcc -std=c2x -O0 -S`, and check that the assembly stores the constant 5 and calls no `strlen`.
- Budget: step 9.

---

## Documentation Impact

CLAUDE.md requires a feature change to update the spec, and where they cover the feature the tour, the rationale section, the From C to Cove C-patterns table, the README feature list and the module's `docs/std/` page. Every new `cove` fence that starts with `// <path>.cove` must compile without warnings.

- **[docs/spec.md](docs/spec.md), new `### 7.7 String literals as Str`** after 7.6 (which ends at line 637, before `## 8. Open questions`). Content, in the spec's style:
  - Opening: `std::string::Str` (docs/std/string.md) is known to the compiler. A string literal converts to it where its value is converted to a `Str` as if by assignment. A struct named `Str` in any other module is an ordinary struct. Then this whole file:

    ```cove
    // labels.cove
    import std::string { Str };

    struct Label { Str text; int width; }

    static Str units[] = { "B", "KiB", "MiB" };

    Str unit(int i) {
        return i >= 0 && i < 3 ? units[i] : "?";
    }

    size_t measure(Str s) { return s.len; }

    int main() {
        Label total = { "total", 8 };
        Str nul = "a\0b";

        return measure("four") == 4 && nul.len == 3 && total.text.len == 5 && unit(1).len == 3 ? 0 : 1;
    }
    ```

  - Bullets: the places of the "Where a literal converts" table, in words (an initializer at any scope, including a brace list item whose position the compiler follows, 5.5; an argument whose parameter in the callee's prototype is `Str`, in any call form of 3.4, not after `...`; `return` in a function returning `Str`, and a value of `return a, b;` whose element type is `Str`, 6.2; the right operand of `=`; a branch of `?:` in one of these places; parentheses make no difference). The type is `Str` with any qualifiers, through any typedef.
  - A literal converts when its first piece has no encoding prefix; later pieces may be literals or string macros (2.4). The `u8`, `u`, `U` and `L` forms keep their C meaning.
  - The `Str`'s `data` points to the literal's array, which has static storage duration (C23 6.4.5), so it stays valid after the function returns. Its `len` counts every byte of the array but the terminating null character: `"a\0b"` has length 3, `""` has length 0.
  - A positional literal item for a `Str` member or element fills it whole, so brace elision never starts at it: the rows of the brace-elision table above. Where the compiler cannot follow a brace list's position (5.5), a literal item keeps its C meaning.
  - Everywhere else a literal is C's `char` array: `printf("hi")`, `const char *p = "hi";`. A literal never converts to a `Utf8` (section 8).
  - Lowering paragraph: the two forms and the table of "Braces alone…" (the first three rows). Then why they are C23-equivalent: the array converts to a pointer to its first element, which initializes `data` (C23 6.3.2.1, 6.7.10); `sizeof` of a string literal is the size of its array, terminator included (C23 6.4.5, 6.5.3.4), and its operand is not evaluated; a brace list of an address constant and an integer constant expression is a valid initializer for an object of static storage duration (C23 6.6, 6.7.10).
- **[docs/spec.md](docs/spec.md), Open questions** (section 8, or section 9 if [plans/generics.md](plans/generics.md) has landed): add after the "Inlining forwarding calls" bullet: `- [ ] **Literals as Utf8:** a string literal where a std::text::utf8::Utf8 is wanted does not convert (7.7), since that would skip utf8::validate. The compiler could check the literal's bytes at compile time and convert it.`
- **[docs/rationale.md](docs/rationale.md), new `## String literals as Str`** between "Named variadic parameters" and "Syntax changes" (line 341), in the layout of the other sections: one line with a link to spec 7.7; a whole-file `// lengths.cove` block (a file-scope `static const Str words[] = { "if", "else" };`, a function `size_t width(Str s)`, and a `main` that calls `io::printf("%zu %zu\n", words[1].len, width("a\0b"));` and returns 0); its generated C, abridged, copied from `cove emit`; then:
  - **Why.** `string::view("x")` runs `strlen`, which only an optimizing compiler folds, stops at an embedded `\0`, and is noise at every call. The checker already knows the target type of an initializer, argument, return or assignment, so it can make the literal a `Str` there, with the length C itself counts. A literal is never a `char *` value in disguise, so the conversion cannot hide a `strlen`.
  - **Cost.** None at run time: the length is a constant. The generated C writes each converted literal twice, the second time under `sizeof`, which creates no second string.
  - **Not chosen.** A prefix, `s"…"`: noise at every use, for a target type the compiler already knows. Exported macros: macros never cross modules, and making them do so would bypass the module system. Converting any `char *`: a hidden `strlen` per conversion. Any struct shaped like `Str`, or a user's own `Str`: only std's `Str` is known to the compiler, as Rust's compiler knows `str`. Converting to `Utf8`: it would skip validation.
- **[docs/tour.md](docs/tour.md), section 7**: in the **Strings** bullet that the std-strings plan adds after the `notes.cove` block, add: "A string literal becomes a `Str` wherever a `Str` is wanted, with its length counted at compile time: `Str key, Str value, bool found = line.cut("=");`. Elsewhere it stays a C string." Link `[spec 7.7](spec.md#77-string-literals-as-str)`.
- **[docs/from-c.md](docs/from-c.md), C-patterns table** (rows end at line 150): add `| A pointer and strlen("…"), or a macro using sizeof("…") - 1 | "…" where a Str is wanted, with import std::string; | [String literals as Str](rationale.md#string-literals-as-str) |`, with the code in backticks.
- **[README.md](README.md), feature list**: after the "Named variadic parameters" line (line 65), add `- String literals as Str: "…" becomes a pointer and a length where a Str is wanted ([why](docs/rationale.md#string-literals-as-str)).`, with the code in backticks.
- **`docs/std/string.md`** (created by the std-strings plan): in its `words.cove` example write `Str rest = "alpha,beta,gamma";` and `rest.cut(",")`, and import `std::string { Str, String }`. Replace the bullet "`view` folds for a literal, and an embedded `\0` needs `(Str){ … }`" with: "A literal converts to `Str` where one is wanted ([spec 7.7](../spec.md#77-string-literals-as-str)), with every byte, `\0` included, and no `strlen`. `view` is for C strings. `Str s = { "abc" };` is a brace list of `Str`'s fields, with length 0; write `Str s = "abc";`." In the functions table, the `view` row's Does column gains "for C strings; a literal converts by itself".
- **`docs/std/text.md`** (created by the std-strings plan): in its `letters.cove` example write `utf8::validate("Grüße, World")` and import `std::string { Str }`. Add a bullet: "A literal never becomes a `Utf8` by itself; `utf8::validate("…")` checks it ([spec 7.7](../spec.md#77-string-literals-as-str))."
- **[CLAUDE.md](CLAUDE.md)**:
  - Architecture item 4 (Type checker), at its end: "`Checker::convert_literal_to_str` (spec 7.7) records `Expr::str_literal` on a string literal whose target is std's `Str` (`is_std_str`: the tag `Str` of module `std::string`), at initializers (`check_initializer`), arguments (`convert_literal_arguments`), returns and `=`, and through `?:` branches."
  - Architecture item 5 (Backend), before its last sentence: "A literal converted to `Str` prints as `(struct std__string__Str){ "…", sizeof("…") - 1 }`, or as the braces alone when it is a whole initializer (`str_literal_text`)."
  - Decisions already made, after the Strings bullet the std-strings plan adds: "String literals as `Str` (spec 7.7, user decisions, 2026-11-21): a literal converts to std's `Str`, a language item recognized by its symbol, where the checker knows the target is a `Str`; never a `char *` value, never a user's `Str`, never `Utf8`; no literal prefix and no exported macros; the length is `sizeof` minus 1, so the C compiler counts it."
  - Known gaps, after the sentence about the parser's destructured names: "A string literal in parentheses as a whole static initializer of a `Str` prints as a compound literal, which C does not accept there; a literal whose later piece has an encoding prefix (`"a" L"b"`) is wide in C but converted as plain, and the C compiler reports the pointer type."
- **[NOTES.md](NOTES.md)**: in the status paragraph, add one clause saying a string literal converts to `std::string::Str` where one is wanted; in What is left, keep the "Literals as `Utf8`" item (added 2026-11-21); add a plan-table row for this plan when it is merged.

No page refers to a renamed or removed name.

---

## Potential Challenges

- **`Expr::sem` is memoized.** The conversion overwrites the literal's `sem` after it was first computed. Only the brace-list place tracking reads it again, and it wants `Str`. Do not call `check_expr` on a literal after converting it.
- **The C struct name.** Print `"struct " + c_name`. `Str` is a Cove struct, never a C struct (`Symbol::is_c_struct`), so it always takes the `struct` keyword.
- **`make test` writes all whole-file blocks of one document into one directory.** `labels.cove` (spec) and `lengths.cove` (rationale) are unused names there today; keep them unique.
- **The generics plans.** [plans/generics.md](plans/generics.md) checks generic bodies once against an opaque `T`, so a `T` parameter is not `Str` inside a body. Whether `f<Str>("x")` converts depends on whether the call's callee type has its parameters substituted. That plan decides it; this plan adds nothing for it.

---

## Critical Files

- [src/sema/check_expr.cpp](src/sema/check_expr.cpp): `check_expr`, `assign_type`, `conditional_type`, `function_result`, and `check_forwarding`, the precedent for recording a lowering on an `Expr`.
- [src/sema/check.cpp](src/sema/check.cpp): `check_initializer`.
- [src/sema/check_compose.cpp](src/sema/check_compose.cpp): `check_initializer_list`, `positional_type`, `might_elide_braces`.
- [src/sema/check_results.cpp](src/sema/check_results.cpp): `check_statement_expr`, `check_results_return`.
- [src/sema/check_impl.cpp](src/sema/check_impl.cpp): `member_call_type`, `method_call_type` and `trait_call_type`, which set the callee's `sem` that `convert_literal_arguments` reads.
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `expr_text`, `initializer_text`, and `call_text`'s use of `va_callee`.
- [plans/std-strings.md](plans/std-strings.md): the `Str` API and the docs pages this plan edits.
- [docs/spec.md](docs/spec.md) sections 2.4 (string macros), 5.5 (brace lists), 6.2 (multiple returns), 7.4 (lowering) and 7.6 (the layout of a section with its lowering).
- [tests/run.sh](tests/run.sh): the strict C flags and how doc blocks compile.

---

## Non-Goals

- **Conversion of `char *` values or of any struct but std's `Str`**: the user's decisions 2 and 3.
- **Literals with an encoding prefix, or a leading string macro**: they keep their C meaning (Which literals convert).
- **`(Str)"x"`, `"x".len`, a literal as a method receiver, the comma operator, `_Generic`**: no target type, or not valid C.
- **Conversion to `Utf8`**: not for now (user decision 7); a future item in the spec's open questions and NOTES.md.
- **Compile-time errors for a literal Cove leaves to C** (a `u8` literal, a user's `Str`): the C compiler reports them.
- **A parenthesized literal as a whole static initializer**: prints as a compound literal and fails in C; recorded in CLAUDE.md's known gaps.
- **Changing the std-strings tests** to literals: they keep `view("…")` and show that it still compiles.

---

## Notes

[^budget]: Per-file estimate of code lines (neither blank nor comment): `check_expr.cpp` 31 (`is_std_str` 4, `convert_literal_to_str` 13, `convert_literal_arguments` 11, the `check_expr` and `assign_type` hooks 4), `check_results.cpp` 8, `check.cpp` 1, `check_internal.h` 2, `ast.h` 1, `c_printer.cpp` 7. That is 50 code lines and about 85 in all. The limits leave room for clang-tidy's formatting and nothing else. A larger diff means the design took a wrong turn, such as passing an expected type down through `check_expr`.

[^bottom-up]: Passing an expected type down through `check_expr` was considered and rejected. Every `compute_type` helper would take an extra parameter, and the memoization in `Expr::sem` would then depend on the context. A step after checking touches only the places that already know their target, which is all a literal needs, since a literal has no subexpressions whose types would change.

[^lang-item]: Spec 2.6 reserves `std::` for the system directory, and the pre-pass looks `std::` modules up only there. Checking `Symbol::module->name` and `Symbol::name` therefore identifies the one struct, without a table of language items or a lookup at start-up. If the program does not contain `std::string`, no type can match and nothing converts.

[^contexts]: The places are those where C23 converts a value to a declared type: initialization (6.7.10), argument passing to a prototype (6.5.2.2), `return` (6.8.6.4) and simple assignment (6.5.16.1); a `return a, b;` value converts as if by assignment (spec 6.2). `?:` is included because its branches flow straight into the target, so `return ok ? "yes" : "no";` reads as two literals in a `Str` place; it costs three lines. Destructuring is left out because its values always come from a call. The comma operator was left out because a literal after a comma in a `Str` place is rare.

[^prefixes]: `u8"…"` has type `char8_t[]`, which is `unsigned char[]` in C23, so it would need a cast to `const char *`. Plain literals are already the UTF-8 bytes of the source, which Cove requires to be UTF-8, so `u8` adds nothing a `Str` needs. `u`, `U` and `L` literals are arrays of wider units, and `sizeof` would count bytes, not units. The leading-macro rule keeps today's typing, which already gives such a literal no Cove type; changing it would change what `.` and must-use see for every such literal.

[^length]: Counting the length in Cove would need an escape decoder (octal, hexadecimal, universal character names) and would still fail for string macros such as `PRId64`, which only the preprocessor expands. `sizeof` handles every case with no code in Cove. `sizeof` evaluates its operand only for a variable length array (C23 6.5.3.4), and a string literal is not one, so the literal under `sizeof` creates no object.

[^braces]: C23 6.7.10 requires the initializer of an object with static storage duration to be constant expressions or string literals. A compound literal is not one of the address constants of C23 6.6, so gcc rejects `static Str s = (Str){ "x", 1 };` under `-pedantic-errors` ("initializer element is not constant"). The braces alone are valid for a whole initializer at every scope, so the printer uses them there and the compound literal only where a value is needed. C23's `constexpr` compound literals were not used: a `constexpr` object may not hold a non-null pointer.

[^utf8]: Converting a literal to `Utf8` with a compile-time check would need Cove to decode the literal's escapes to know its bytes, and string macros would still be unknown, so it is not small. Leaving it out keeps `utf8::validate` the only way a literal becomes a `Utf8`, at the cost of one call.

## Implementation Notes

- The source follows the plan's Internal Structure and hooks as written. Budget, measured against the start point `4f831bc` (the plan says `main`, which lacks the std-strings branch but has the same `src/`, so both give the same numbers): 84 insertions and 4 deletions under `src/`, 55 code lines, after the audit fix below.
- `tests/run.sh` compiled with `-pedantic-errors -Werror` only when this was implemented; it now adds `-Wall -Wextra` (base branch `feature/strict-test-warnings`), with `cc` only. The generated C of `tests/run/str_literals` was also checked by hand, warning-free under `-Wall -Wextra -Werror -pedantic-errors`, at `-O0` and `-O2`, with gcc and clang-18: `cove run --cc <gcc|clang-18> --cflag -Wall --cflag -Wextra --cflag -Werror --cflag -O2 tests/run/str_literals/main.cove`. The ASan and UBSan run with clang-18 prints the same output with no report. The four cases of "Checked by hand with `cove emit`" printed what that section says, and at `-O0` the assembly stores the constant length with no `strlen` call.
- The view doc comment change of step 6 is in the code commit, since `lib/std/string.cove` is library code; the doc comment became two lines.
- `docs/from-c.md`'s table did not end at the inlining rows the plan saw: it goes on with variadic and module rows. The new row follows the `va_list` row, in feature order.
- Beyond the plan's listed edits, `docs/std/string.md`'s `cut` example in the methods table now reads `line.cut("=")`, and NOTES.md's "Literals as `Utf8`" item links the plans at their `plans/implemented/` paths, both to keep those pages consistent with the change.
- Audit round 1 found that a parenthesized literal as a brace list item, `{ ("x"), "yy" }`, or as a `?:` branch, `c ? ("x") : "z"`, lost the list's place: the plan's `convert_literal_to_str` stripped the parentheses, so the `Paren` nodes kept their `char` array type, `might_elide_braces` read it as possible brace elision, and the next literal item was left to C, filling `b.data`. Fixed by converting through each `Paren` and giving it its operand's new type, in place of `strip_parens`. Invariant: after a conversion, the literal and every `Paren` and `?:` around it up to the target have type `Str`; the readers are `might_elide_braces` and the rerun of `conditional_type`, which both want `Str`, and the printer, which never reads a `Paren`'s type. `tests/run/str_literals` now has the three parenthesized item forms.
