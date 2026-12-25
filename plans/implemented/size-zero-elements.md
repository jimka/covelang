# Compile-Time Error for Elements of Size 0 — Implementation Plan

## Overview

`List<Empty>`, with `struct Empty {}`, compiles today and crashes at the first `push`. After this change it is a compile-time error at the user's `push`. The same holds for every std generic that divides by the size of its element. Types and functions of std that work with size 0 keep working.

The change has two parts:

- **The compiler:** Cove judges a `static_assert` in a generic body for each copy of that body, and reports one that fails at the use that makes the copy. This extends an existing check, spec 8.4's needs of a generic body ([src/sema/check_copies.cpp:277](../src/sema/check_copies.cpp#L277)).
- **std:** eleven lines `static_assert(sizeof(T) > 0, "…");`, in the functions that need them.

**Size budget (hard), added lines**, a changed line counting as one, by the commands in Verification:

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **65** | **85** |
| `lib/` | **11** | **35** |

A working prototype has 55 and 64 lines in `src/`. If a count passes its limit, stop and report.[^prototype]

---

## Architecture Decisions

The user decided that a compile-time error is wanted. Everything below is a choice of this plan.

### The rule is written as `static_assert` in std, and Cove reports it at the use

std states the rule in C's own form. A `static_assert` in a generic body already compiles, and the C compiler already checks it in each copy. What is missing is a good report: clang names a line inside std and a mangled type, and `cove check` and the editor say nothing.[^plain]

The precedent is spec 8.4's needs. While Cove checks a generic body, it records what the body needs of its type arguments (`CopyNeed`, [src/sema/check_internal.h:325](../src/sema/check_internal.h#L325)). After every body, `check_copies_of` walks the copies each use makes, and reports a broken need at the use, with a note for each step to the line that needs it. A `static_assert` becomes one more kind of need. No other reporting code is added.[^alternatives]

### Cove decides only whether a size is 0

Cove does not compute sizes; the C compiler does. One size follows from a type's parts without any layout: 0. So in a copy's `static_assert`, `sizeof` of a type of size 0 has the value 0, and any other `sizeof` has no value Cove knows.

A condition with a value of 0 is reported by Cove. A condition Cove cannot value stays with the C compiler, which checks every `static_assert` as it does today. No assertion is lost and none is guessed.

| In the copy | Cove's value | Who reports |
|---|---|---|
| `sizeof(T) > 0`, `T` = `Empty` | 0 | Cove, at the use |
| `sizeof(T) > 0`, `T` = `int` | unknown | nobody: the C compiler finds it true |
| `sizeof(Pair<A, B>) != 0`, both `Empty` | 0 | Cove, at the use |
| `sizeof(T) <= 4`, `T` = `long` | unknown | the C compiler, as today |
| `8 / sizeof(T) > 0`, `T` = `Empty` | undefined | the C compiler, as today |
| `false` | 0 | Cove, at each use |

### What has size 0

| Type | Size 0 when |
|---|---|
| array | its length is 0 or not given (`int f[]` as a last member), or its element has size 0 |
| Cove struct or union, generic ones included | every member has size 0, and every unnamed bit-field has width 0 |
| struct or union of a C header | libclang gives its definition the size 0 |
| anything `atomic` | never: clang gives it at least a byte |
| any other type | never |

An alignment does not matter: 0 rounded up to any alignment is 0. A type alias has the size of its type.

An array whose length Cove does not compute counts as not 0. If its size is 0 after all, the C compiler's own `static_assert` error reports it.

Libclang's answer for a header's struct is recorded when the header is read, beside `TagInfo::transparent`, and kept in the header cache.[^c-tags]

### The error comes from the call, not from naming the type

`List<Empty> l = {};` alone stays accepted, and so do `l.len()` and `l.free()`, which work. The error comes from the first function that needs a size, such as `push`.

A `static_assert` among the members of `struct List<T>` cannot work. `struct Node { List<Node> children; }` is a common type, and `Node` is incomplete at the point where C defines `List<Node>`.[^member]

### Where std asserts

The assertion stands where the size is needed, once per path, not in every public function. The walk follows the calls, so `push` is reported through `reserve`.

| Function | Reached from |
|---|---|
| `List::reserve` | `push`, `extend`, `insert`, `resize`, `grow_for`; `Heap::push` and `Heap::reserve` |
| `SmallList::reserve` | the same functions of `SmallList` |
| `SegmentedList::capacity` | `push` |
| `SegmentedList::free`, `iter`, `iter_mut` | themselves: each divides by the size |
| `Deque::reserve` | `push_back`, `push_front` |
| `_Head::slots`, `_Head::edges` in `std::ordered` | every function of `OrderedMap` and `OrderedSet` that reaches a node |
| `Arena::make_n`, `Builder::start` | themselves |

`std::ordered` asserts the size of its slot `S`: the key of a set, the whole `Entry<K, V>` of a map. So `OrderedMap<int, Empty>` and `OrderedMap<Empty, int>`, which work today, keep working.

---

## Public API

No declaration changes. The message for the most common case, `List<Empty> l = {}; (void)l.push((Empty){});`, as the prototype prints it:

```text
main.cove:7:13: error: 'List<struct Empty>::push' cannot be copied: it fails a 'static_assert', "an element's size must not be 0" (spec 8.4)
    7 |     (void)l.push((Empty){});
      |             ^
<std>/std/list.cove:685:28: note: through 'List<struct Empty>::grow_for', used here
<std>/std/list.cove:652:21: note: through 'List<struct Empty>::reserve', used here
<std>/std/list.cove:599:9: note: 'List<struct Empty>::reserve' asserts here
```

The source line and caret under each note are left out here. A `static_assert` without a message gives `it fails a 'static_assert' (spec 8.4)`. The message is printed as the source writes it, quotes included (`literal_text`).

---

## Internal Structure

New members in `src/sema/check_internal.h`:

```cpp
// in struct CopyNeed
const DeclGroup *assertion = nullptr;  // with it, and no `param`: that this `static_assert` holds in the copy

// in class Checker
bool has_size_zero(const SemType *type);
bool has_unnamed_bits(const TagDecl &def);
const Substitution *_copy_args = nullptr;  // the type arguments of the copy whose `static_assert` is judged, else null
```

In `src/sema/check_copies.cpp`:

```cpp
// first in broken_need
if (need.assertion != nullptr) {
    const Expr *message = need.assertion->assert_message;
    _copy_args = &substitution;
    ConstantValue value = constant_value(need.assertion->assert_cond);
    _copy_args = nullptr;

    return value.state != ConstantValue::State::Known || value.value != 0
               ? ""
               : "fails a 'static_assert'" + (message != nullptr ? ", " + literal_text(*message) : "") + " (spec 8.4)";
}

bool Checker::has_size_zero(const SemType *type) {
    if (type->kind == SemKind::Array) {
        return type->length == 0 || (!type->length && !type->untold_length) || has_size_zero(type->base);
    }

    // clang gives an atomic object at least a byte.
    if (!is_record(type) || (type->quals & QUAL_ATOMIC) != 0) {
        return false;
    }

    // An instance's definition is its generic's; a C tag has none.
    TagInfo &tag = *type->tag;
    const TagDecl *def = tag.type_args.empty() ? tag.def : _types.tag_for_symbol(*tag.sym).def;

    if (def == nullptr) {
        return tag.size_zero;
    }

    const std::vector<Field> *fields = fields_of(tag);

    return fields != nullptr && !has_unnamed_bits(*def) &&
           std::ranges::all_of(*fields, [this](const Field &field) { return has_size_zero(field.type); });
}

bool Checker::has_unnamed_bits(const TagDecl &def) {
    return std::ranges::any_of(def.members, [this](const DeclGroup *group) {
        auto bits = [this](const Decl *decl) {
            return decl->name.name.empty() && constant_count(decl->bit_width, nullptr) != 0;
        };

        return std::ranges::any_of(group->decls, bits) ||
               (is_anonymous_member(*group) && has_unnamed_bits(*group->base->tag));
    });
}
```

`has_unnamed_bits` is needed because `fields_of` leaves unnamed bit-fields out: `struct { int : 5; }` has no fields and a size of 1.

In `Checker::constant_value` (`src/sema/check_constant.cpp`), before its last `return`:

```cpp
// In a copy's `static_assert`, the one size Cove knows: 0 (has_size_zero).
if (_copy_args != nullptr && (expr->kind == ExprKind::SizeofType || expr->kind == ExprKind::SizeofExpr)) {
    const SemType *type = expr->kind == ExprKind::SizeofType ? lower_type(expr->type) : expr->lhs->sem;

    return has_size_zero(_types.substitute(type, *_copy_args)) ? known(0, _types.builtin(BuiltinKind::UnsignedLong))
                                                              : ConstantValue{};
}
```

The test of `_copy_args` keeps `sizeof` as it is everywhere else, such as in array lengths, which are read before every type is known.

---

## Ordered Implementation Steps

Start branch: `feature/size-zero-elements` from `main`. Line numbers are of 375d94be; find each place by its symbol.

1. **Tests first.** Add `tests/diagnostics/generic_static_asserts/` (`main.cove`, a header `sizes.h`, `expected.txt`) for the first two tables of Expected Behaviour, with a generic of its own, not std's. Add `tests/project/test_std_size_zero.sh` for the std table, in the form of [tests/project/test_std_sort.sh](../tests/project/test_std_sort.sh), with the license header. Check: both fail.
2. **`src/sema/types.h`, `src/sema/c_headers.cpp`:** add `bool size_zero` beside `transparent` in `TagInfo` ([types.h:116](../src/sema/types.h#L116)) and in `MetTag` ([c_headers.cpp:599](../src/sema/c_headers.cpp#L599)). Follow `transparent` through its four other places in `c_headers.cpp`: where it is set (`met.size_zero = met.defined && clang_Type_getSizeOf(clang_getCursorType(definition)) == 0;`), where `register_tag` copies it to the `TagInfo`, and where the cache's `tag` line is read and written, `size_zero` directly after `transparent` in both. The cache needs no version change, as its key holds cove's build ID. Check: `grep -c 'size_zero' src/sema/c_headers.cpp` gives 5 lines or more, one per place.
3. **`src/sema/check_internal.h`:** add the members shown in Internal Structure, and describe `assertion` in `CopyNeed`'s comment.
4. **`src/sema/check.cpp`, `Checker::check_group`:** in the `StaticAssert` branch, after both `check_expr` calls and when `_function` is not null, add `CopyNeed{.loc = group->loc, .assertion = group}` to `_copy_facts[_function].needs`.
5. **`src/sema/check_constant.cpp`:** the addition to `constant_value`.
6. **`src/sema/check_copies.cpp`:** the addition to `broken_need`, the two new functions, and the verb of the last note in `check_copies_of` ([check_copies.cpp:160](../src/sema/check_copies.cpp#L160)): `asserts` for a need with `assertion`, tested before the other two. Check: `tests/diagnostics/generic_static_asserts` passes, and no other `tests/diagnostics` output changes.
7. **`lib/std`:** add the assertion as the first statement of each function, followed by a blank line:

    | File | Functions | Line |
    |---|---|---|
    | `list.cove` | `List::reserve`, `SmallList::reserve`, `SegmentedList::capacity`, `free`, `iter`, `iter_mut` | `static_assert(sizeof(T) > 0, "an element's size must not be 0");` |
    | `deque.cove` | `Deque::reserve` | the same |
    | `mem/arena.cove` | `Builder<T>::start` | the same |
    | `mem/arena.cove` | `Arena::make_n` | `static_assert(sizeof(T) > 0, "a value's size must not be 0");` |
    | `ordered.cove` | `_Head::slots`, `_Head::edges` | `static_assert(sizeof(S) > 0, "the size of a set's key or a map's entry must not be 0");` |

    Check: `grep -rn 'static_assert(sizeof(\w) > 0' lib/std` gives 11 lines, and `test_std_size_zero.sh` passes.
8. **`lib/std/ordered.cove`, `OrderedMap`'s doc comment:** the item of `V` becomes ``- `V`: the value kept for a key, whose size may be 0 only when `K`'s is not; `insert` gives a new key a zero-initialized one.`` The other doc comments already state the rule and stay as they are.
9. **Documents:** the changes of Documentation Impact, then `make api-docs`.
10. **Checks:** the commands of Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/diagnostics/generic_static_asserts/main.cove`, `sizes.h`, `expected.txt` |
| Create | `tests/project/test_std_size_zero.sh` |
| Modify | `src/sema/types.h`, `src/sema/c_headers.cpp`, `src/sema/check_internal.h`, `src/sema/check.cpp`, `src/sema/check_constant.cpp`, `src/sema/check_copies.cpp`, `src/lex/words.h` |
| Modify | `lib/std/list.cove`, `lib/std/deque.cove`, `lib/std/ordered.cove`, `lib/std/mem/arena.cove` |
| Modify | `docs/spec/8-generics.md`, `docs/rationale/generics.md`, `docs/conventions.md`, `docs/std/list.md`, `docs/std/ordered.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generics.md`, `.agents/ssot/containers.md` |
| Generated | `docs/api/` (`make api-docs`) |

---

## Expected Behaviour

All cases are automated. "error" means Cove's error at the use.

**Which types have size 0**, one use each of `size_t bytes<T>() { static_assert(sizeof(T) > 0, "no size"); return sizeof(T); }` (`tests/diagnostics`). `emit` runs no C compiler, so "accepted" is no line in `expected.txt`:

| `T` | Cove's own definition | the same in `sizes.h` |
|---|---|---|
| `struct Empty {}`, also through a typedef and as `const Empty` | error | error |
| `union None {}` | error | error |
| `struct { int a[0]; }` | error | error |
| `struct { Empty e[4]; }` | error | error |
| anonymous struct and union members that hold only an `Empty` | error | error |
| `struct { Empty e; int f[]; }` | error | error |
| `struct { int : 0; }` | error | error |
| `struct { int : 5; }`, also as an anonymous member's | accepted | accepted |
| `struct { alignas(16) Empty e; }` | error | error |
| `struct { atomic Empty e; }` | accepted | — |
| `struct { Empty e; char c; }` | accepted | accepted |
| `Boxed<Empty>` / `Boxed<int>`, with `struct Boxed<T> { T v; }` | error / accepted | — |
| `struct Node { Boxed<Node *> next; }`, `Empty *`, `int` | accepted | — |

**Which conditions Cove judges** (same test):

| Case | Result |
|---|---|
| no message | `… cannot be copied: it fails a 'static_assert' (spec 8.4)` |
| the message `"no " "size"` | printed as written: `"no " "size"` |
| `sizeof *p > 0` with `const T *p` | error, as for `sizeof(T)` |
| `sizeof(Pair<A, B>) != 0` for `<Empty, Empty>` / `<Empty, int>` | error / accepted |
| a generic that calls the asserting one | error at the outer use, one `through` note |
| `sizeof(T) <= 4` for `long` | no line from Cove |
| a failing assertion in a generic nobody uses | no line |

**std** (`tests/project/test_std_size_zero.sh`). "works" runs with `--cflag -fsanitize=undefined --cflag -fno-sanitize-recover=all` and prints the right count. The key types need impls of `ops::Eq`, `ops::Ord` and `hash::Hash` on `Empty`.

| Use with `Empty` | Today | After |
|---|---|---|
| `List`: `push` | crashes | error |
| `List`: `len`, `pop`, `free` of an empty one | works | works |
| `SmallList<Empty, Cap8>`: `push` | works for 8, crashes at the 9th | error |
| `SegmentedList`: `push`, `capacity`, `iter`, `free` | crashes, `free` of an empty one too | error |
| `Deque`: `push_back`, `push_front` | crashes | error |
| `Heap`: `push` | crashes | error |
| `OrderedSet<Empty>`, `OrderedMap<Empty, Empty>` | clang's error inside std, on a member's array length | error |
| `OrderedMap<int, Empty>`, `OrderedMap<Empty, int>` | works | works |
| `Arena::make_n` | aborts, or runs on into other memory at `-O2` | error |
| `Builder::start` | crashes or aborts | error |
| `Arena::make`, `ref`, `at` | works | works |
| `Map`, `Set`, `Pool`, `Slice`, `std::sort`, `heapify`, `Rng::shuffle` | works | works |

Also in the script:

- `cove check` alone, not only a build, prints the error for `List<Empty>`'s `push`, at the user's line.
- With a header's `struct CEmpty {};`, `cove check` prints the same error twice in a row, the second time with the struct read from the header cache.

---

## Verification

```sh
make PROFILE=release
make test ONLY='diagnostics/* errors/* run/macro_initializers project/test_std_size_zero project/test_std_sort'
make test ONLY='std* project/test_vscode api/*'
make lint
make api-docs && make docs
# added lines: all, then code; the same two with `lib`
base=$(git merge-base HEAD main)
added=$(mktemp)
git diff -U0 "$base" -- src | grep '^+' | grep -v '^+++' | tee "$added" | wc -l
grep -vcE '^\+\s*($|//|/\*|\*)' "$added"
```

Before calling the branch done, run the full `make test`, and `make test-checked` once, as `CLAUDE.md` says.

---

## Documentation Impact

- **`docs/spec/8-generics.md`, 8.4:** a row in the table of needs: "`static_assert(sizeof(T) > 0, "…");`: a `static_assert` whose condition Cove can value in the copy" with the need "an argument for which the condition is not 0". After the table's paragraph, the rule: Cove knows of a `sizeof` in such a condition only whether it is 0, by the table _What has size 0_ above, and leaves any other condition to the C compiler. Add the `List<Empty>` message as an example, with `…` for places in std, as the example there does.
- **`docs/rationale/generics.md`:** one item in the list of what the check records, and one sentence on why: clang would name a line of std and a mangled type, and the editor would show nothing.
- **`docs/conventions.md`:** below the table in _What a type parameter's item says_, one sentence: where no bound can state the rule, the body states it too, with a `static_assert` in the function that relies on it, which Cove reports at the use.
- **`docs/std/list.md`:** "is not supported: growth divides by the size" becomes "is an error where the list would grow, as growth divides by the size". Say there that this holds for a `Deque` and a `Heap` too.
- **`docs/std/ordered.md`:** one bullet: a set's key and a map's entry must not have size 0; a map's value alone may.
- **`src/lex/words.h`:** one sentence in the entry of `static_assert`: "In a generic body each copy checks it, and one that fails is reported at the use where Cove can tell."
- **`ARCHITECTURE.md`, stage 4:** `CopyNeed::assertion`, `has_size_zero` and `TagInfo::size_zero`, where it describes the needs.
- **`.agents/ssot/generics.md`:** the user's decision (2026-12-25: a compile-time error for elements of size 0), this plan's choices, and the gap of Non-Goals. **`.agents/ssot/containers.md`:** one line naming the functions that assert.

No feature is added to the README, the tour or `docs/from-c.md`.

---

## Potential Challenges

- **`-pedantic-errors`:** std's tests and `tests/run` reject an empty struct, so the new cases cannot go there. `tests/diagnostics` and `tests/project` use no such flag.
- **Several errors for one mistake:** three `push` calls on a `List<Empty>` give three errors. This is how spec 8.4's needs already behave.
- **Hover test:** `tests/project/test_vscode.sh` checks that the item of `T` of `List` starts with "`T`: an element, whose size must not be 0." Leave that sentence.
- **Tests with fixed line numbers of std:** the new lines move code in four files. Run the checks above before adjusting any expected output.

---

## Critical Files

- [src/sema/check_copies.cpp](../src/sema/check_copies.cpp): the precedent, the whole file.
- [src/sema/check_constant.cpp:477](../src/sema/check_constant.cpp#L477): `constant_value`.
- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): every use of `transparent`.
- [docs/spec/8-generics.md](../docs/spec/8-generics.md), 8.4.
- [tests/project/test_std_sort.sh](../tests/project/test_std_sort.sh) and [tests/diagnostics/const_type_arguments/](../tests/diagnostics/const_type_arguments/main.cove): the forms of the tests.

---

## Non-Goals

- **Making the containers work with size 0.** The user chose an error.
- **Computing any size but 0.** `static_assert(sizeof(T) <= 4)` keeps clang's error inside the generic's file, in a build only. This is a gap to record in `.agents/ssot/generics.md`.
- **A `static_assert` among a generic struct's members.** It stays with the C compiler.

---

## Notes

[^prototype]: Built in a scratch copy of the repository at 375d94be on 2026-12-25, with the changes of steps 2 to 7. All 191 programs of `tests/diagnostics` printed their expected lines, and std's 741 tests passed in debug. `cove check --index` of `tests/std` took 0.29 s of user time before and 0.30 s after.

[^plain]: With the eleven assertions and today's compiler, the common case prints `<std>/std/list.cove:599:19: error: static assertion failed due to requirement 'sizeof(struct main__Empty) > 0': an element's size must not be 0`, a note `expression evaluates to '0 > 0'`, and `cove: error: C compiler … failed`. The user's file and line appear nowhere.

[^alternatives]: Three others were considered.
    A bound, such as `struct List<T: ops::Sized>`, gives a short error where the type is named. But bounds do not pass through generics: every generic of a user that takes a `List<T>` would have to repeat it, which costs everyone for a rare mistake.
    A need inferred from a division by `sizeof(T)` needs no line in std. But std divides in functions that are not generic and get the size as a value (`_grow`), and `std::sort` divides behind a test for 0.
    A special error for `List` and the others in the compiler would name std's types there, and would not serve a user's generics.

[^c-tags]: `fields_of` leaves unnamed bit-fields out of a header's struct, and its definition is not kept, so `struct { int : 5; }` would look empty. Libclang gives the exact size at the moment the header is read, for about seven lines.

[^member]: Tried on 2026-12-25: with the assertion as a member of `struct L<T>`, `struct Node { L<Node> next; }` gives clang's `invalid application of 'sizeof' to an incomplete type`.

---

## Implementation Notes

- **Size:** `src/` adds 57 code lines and 82 with comments and blank lines, `lib/` 11 and 24.
- **`has_size_zero`** ends in one `return` for a C tag and a Cove one, where the plan returned early for a C tag. The answers are the same, and it keeps the size within the budget with the line of `src/lex/words.h`.
- **More cases tested than the plan lists:** a composed member of size 0, a `constexpr` local that holds the size, and `sizeof(Self)` in a generic impl, all judged by Cove.
- **A walk that ends:** `has_size_zero` takes a `depth`, which the plan lacked, and answers false past spec 8.5's limit. Without it cove crashed on a struct that holds itself by value and on an instance that grows through its fields (audit, round 1). Its one reader is a copy's `sizeof`. False there means no value, so the backend still reports the error about the type, as before. Tests: `tests/errors/contains_self_static_assert` and `endless_instance_static_assert`.
- **A `sizeof` Cove does not know is `Unevaluated`,** not `None` as in the plan. It is a constant without a value Cove can give, so `sizeof(A) > 0 && sizeof(B) > 0` is 0 once `A` has size 0, as spec 7.13 has it.
- **Left as it was, for the user:** `Checker::modifiable` has the same endless walk, so `List<Tree>`'s `push` with `struct Tree { Tree left; }` crashes cove on `main` and here. `held_params` has it too, for a generic struct that holds itself. They need an answer of their own at a cycle, and lines beyond this plan. The gap is in `.agents/ssot/generics.md`.
- **More forms left to the C compiler than the plan names:** a `?:`, an enumerator of the body and a macro's call that hold a `sizeof` of a type parameter have no value Cove knows (`constant_value`). The gap in `.agents/ssot/generics.md` names them.
- **`.agents/ssot/README.md`** names the rule in the line of `generics.md`, which the plan's table of files does not list.
- **Checks:** the targeted ones only, as the run's rules say. The full `make test` and `make test-checked` run once on the stack's tip.
