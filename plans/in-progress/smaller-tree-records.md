---
depends-on: [import-bindings]
---

# Smaller Tree Records — Implementation Plan

## Overview

The syntax tree is the largest part of cove's memory: 832 bytes for each `Expr` and 864 for each `Type` ([src/parse/ast.h](../src/parse/ast.h)). Most of their fields are empty in most nodes. This plan moves the fields that few nodes use into five records, which a node owns by pointer and makes only when it needs one. It is a memory change that also saves time, as less memory is cleared, filled and freed.

Nothing a user sees changes: generated C, diagnostics, index, extract and `cove fmt` output stay byte-identical.

**Numbers to reach**, for `cove check --tests` on std's tests, warm:

| | Now | After, measured on a trial layout | Limit |
|---|---|---|---|
| `sizeof(Expr)` | 832 | 376 | 384 |
| `sizeof(Type)` | 864 | 360 | 360 |
| `sizeof(NamePath)` | 272 | 168 | 168 |
| memory of the whole run (max RSS) | 296,500 KB | about 240,000 KB | 245,000 KB |
| CPU time | 0.57 s | about 0.54 s | not above the base |

**Size budget (hard), `src/`:** at most **560** added lines, and at most **65** more added than removed. All lines count: code, comments, blank lines and lines with only a brace. About 350 of the added lines are readers that gain a record's name, and 120 are fields that move. If a limit is passed, stop and report. The plan [expression-extents](expression-extents.md) follows on top and removes at least 70, so that the two together make `src/` smaller.

Line numbers are those of `feature/import-bindings` at e61b23ff. `macro-declared-names` is merged before this plan, so find each place by its symbol.

---

## What the Fields Hold Today

Std's tests make 109,539 `Expr` and 24,579 `Type` nodes. The table counts the nodes in which a field is set.

| Record | Fields | Nodes that need it |
|---|---|---|
| `Expr`, calls | `close`, `commas`, `arg_names`, `filled`, `method`, `receiver_type`, `bound_trait` | 14,861 calls and a few operators, 14% |
| `Expr`, members | `member`, `op_loc`, `composed_path`, `field` | 9,252, 8% |
| `Expr`, rare | `macro_arg_text`, `macro_answer`, `str_literal`, `converted_from`, `in_function`, `temporary_types` | about 3,400, 3% |
| `Type`, rare | `lanes`, `columns`, `macro_text`, `macro_answer`, `typeof_expr`, `typeof_type`, `typeof_unqual`, `star_loc`, `va_param` | about 350, 1.4% |
| `NamePath`, rare | `expansion_locals`, `self_impl`, `qualifiers`, `c_hidden`, `head_type_args`, `head_type_arg_types` | about 1,700 of 53,000 names written, 3% |

Every `Expr` and `Type` holds a `NamePath`, so its size counts in both.

---

## Architecture Decisions

### Five records, one rule

A field that few nodes set moves into the record of its row above. The field keeps its name, so a reader changes by one word:

| Before | After |
|---|---|
| `expr->method` | `expr->called->method` |
| `expr->member.name` | `expr->access->member.name` |
| `expr->macro_answer` | `expr->rare->macro_answer` |
| `type->lanes` | `type->rare->lanes` |
| `path.qualifiers` | `path.rare->qualifiers` |

No other representation changes.[^tricks]

### `Rare<T>` owns a record that is made when first written

A new class template in `ast.h`. Reading through `->` always works: a node without the record gives a shared empty one, with every field at its default. So no reader tests a pointer, and each reads the same value as today.

`->` gives a `const` record. A write needs `edit()`, which makes the record. A write in the old style, `expr->called->method = f`, does not compile, so no write can land in the shared empty record.

The precedent for a part owned by `std::unique_ptr` is `Module::file` ([src/program.h:151](../src/program.h#L151)). The empty record is new.[^rare]

### Flags stay in the node

The `bool`, enum and `uint8_t` fields and `auto_derefs` stay in `Expr` and `Type`. They are declared one after another behind `loc` and `kind`, so that no space is lost between them.

### What stays where it is

| Field | Why |
|---|---|
| `NamePath::type_args`, `type_arg_types` | 147 places for about 6 MB; see the note[^type-args] |
| `Expr::op`, `Expr::text` | a `string_view` saves 1.75 MB each, and `text` is sometimes built |
| `Expr::args`, `lhs`, `rhs`, `cond`, `type`, `init` | many kinds use them |
| `Type::params`, `results`, `commas`, `end_loc`, `array_size`, `attrs` | they serve common kinds, or cost little |

---

## Internal API

[src/parse/ast.h](../src/parse/ast.h), before `NamePath`:

```cpp
/**
 * A part of a node that few nodes have, made by the first write. `->` reads it, or an empty one where the node has
 * none, so a reader never asks which.
 */
template <typename T> class Rare {
public:
    Rare() = default;
    Rare(Rare &&) = default;
    Rare &operator=(Rare &&) = default;
    Rare(const Rare &other) : _value(other._value ? std::make_unique<T>(*other._value) : nullptr) {}
    Rare &operator=(const Rare &other) { return *this = Rare(other); }

    const T *operator->() const { return _value ? _value.get() : &NONE; }

    /** The part to write to, made if there is none. What `->` gave before may be the empty one: read it again. */
    T &edit() {
        if (!_value) {
            _value = std::make_unique<T>();
        }

        return *_value;
    }

    /** Set `member` to `value`, without making a part only to hold the default. */
    template <typename M> void set(M T::*member, std::type_identity_t<M> value) {
        if (_value || value != M{}) {
            edit().*member = std::move(value);
        }
    }

private:
    static inline const T NONE{};
    std::unique_ptr<T> _value;
};
```

The records and the fields that hold them:

```cpp
struct NameDetails { … };    // NamePath::rare
struct TypeDetails { … };    // Type::rare
struct CallDetails { … };    // Expr::called: a call, or an operator that calls an impl's function
struct MemberDetails { … };  // Expr::access: a Member
struct ExprDetails { … };    // Expr::rare
```

Each field moves with its doc comment. Copying is needed because `va_variant_head` ([src/backend/c_printer.cpp:1174](../src/backend/c_printer.cpp#L1174)) copies a `Type` and a `Decl`. No `Expr` is copied.

Define each record directly before the struct that holds it, as `NONE` needs a complete `T`. `TypeDetails` holds a `Param` and so comes after that struct.

---

## When to Use `edit()` and `set()`

| The write | Use | Example |
|---|---|---|
| always gives the field a real value | `edit()` | `call->called.edit().method = &function;` |
| may give null or an empty list | `set()` | `path.rare.set(&NameDetails::self_impl, is_self ? _self_impl : nullptr);` |
| changes a list in place | `edit()`, once it is known that there is something to change | `path.rare.edit().expansion_locals.emplace_back(name, *local);` |

These writes run for many nodes with an empty value. With `edit()` they would make a record in each, and the memory gain would be lost:

| Place | Field |
|---|---|
| [resolve.cpp:756](../src/sema/resolve.cpp#L756) | `c_hidden` |
| [resolve.cpp:372](../src/sema/resolve.cpp#L372), 1053, 1106 | `self_impl` |
| [resolve.cpp:1055](../src/sema/resolve.cpp#L1055), 1217-1220 | `head_type_args`, `head_type_arg_types` |
| [check_expr.cpp:1031](../src/sema/check_expr.cpp#L1031) | `macro_answer` |
| [check_expr.cpp:2266](../src/sema/check_expr.cpp#L2266) | `converted_from` |
| [check_expr.cpp:2538](../src/sema/check_expr.cpp#L2538), [check_compose.cpp:672](../src/sema/check_compose.cpp#L672), 716 | `composed_path`; the record exists for a `Member` |
| [check_expr.cpp:809](../src/sema/check_expr.cpp#L809) | `filled`; the record exists for a call |

---

## Ordered Implementation Steps

Build with `make PROFILE=release`. Keep the compiler of the branch below as `cove.base`, for the comparison. Make one commit per step from 2 on; step 1 goes with step 2.

1. **`Rare`.** Add the template to `ast.h`, with `#include <memory>` and `#include <type_traits>`.

2. **`NamePath::rare`**, about 62 places.
   1. Move the six fields to `NameDetails`. `Qualifier` must come before it.
   2. In `resolve.cpp`, follow the table above. Where `qualifiers.assign` is called (1038, 1115), take `std::vector<Qualifier> &qualifiers = path.rare.edit().qualifiers;` first and use it for the writes below it. Lines 1183 and 1315 write to a list that exists.
   3. `generic_function_type` ([check_expr.cpp:1100](../src/sema/check_expr.cpp#L1100)) runs for each use of a generic function, mostly without head arguments. Copy `head_type_arg_types` to a local `heads`, use `heads` in the whole function, and `set` the field from it twice: after `heads_usable` is known, and after `decided` is taken. The first `set` must come before the return for an undecided parameter.
   4. `names.cpp` (374, 377), `index.cpp` (2527), `fixes.cpp` and `unused_imports.cpp` only read.
   - **Check against the tip of `macro-declared-names`:** its step 3 adds a writer of `expansion_locals` or `c_decl` near `declared_uses` and `resolve_value_name`.
   - Check: it compiles; `sizeof(NamePath)` is 168.

3. **`Type::rare`**, about 50 places.
   1. Move the nine fields to `TypeDetails`. `struct Type` keeps its section comments for the fields that stay. Group the flags.
   2. Writers: [parse_decl.cpp](../src/parse/parse_decl.cpp) 1090-1095, 1263-1264, 1482-1488, 1628 and 1709. At 1482, `typeof_unqual` is part of a `typeof`, so `edit()` is right.
   3. [resolve.cpp:273](../src/sema/resolve.cpp#L273) declares `va_param` as a local that points to the parameter. Do it only when `function->has_va_param()`, and pass `&function->type->rare.edit().va_param`, whose address stays the same from then on. `declare_local` does nothing for an empty name today, so the test changes no result.
   4. [check.cpp:95](../src/sema/check.cpp#L95) gives `va_param` to a function that sets its `sem`. It has the test already, and needs `edit()`.
   5. `va_variant_head` ([c_printer.cpp:1180](../src/backend/c_printer.cpp#L1180)) appends its copy's `va_param` to `params`: a read.
   - **Check against the tip of `macro-declared-names`:** its steps 3.1 and 3.2 read `Type::macro_answer` of a `TypeKind::Macro` in `parse_block_item`, `parse_declaration` and `parse_for`. `Stmt::macro_answer` is another field and stays.
   - Check: `sizeof(Type)` is 360.

4. **`Expr::called`**, about 95 places.
   1. Move the seven fields to `CallDetails`. `argument_position` stays a member of `Expr`.
   2. In `parse_postfix_tail` ([parse_expr.cpp:314](../src/parse/parse_expr.cpp#L314)) write through `call->called.edit()`. The parser always sets `close`, so each written call has its record.
   3. The checker changes elements of `arg_names` in three places ([check_expr.cpp:667](../src/sema/check_expr.cpp#L667), 689, 829). A call has its record, so take `call->called.edit().arg_names` there. The call that `made_expr` makes has none, and gets one from its `method`.
   4. Operators that call an impl's function are written in [check_impl.cpp:896](../src/sema/check_impl.cpp#L896).
   - **Check against the tip of `macro-declared-names`:** its step 6 splits the call's part out of `parse_postfix_tail`, if the step was carried out.
   - Check: `grep -rnE 'expr->(method|bound_trait|filled)\b' src` finds nothing.

5. **`Expr::access`**, about 85 places.
   1. Move the four fields to `MemberDetails`.
   2. Other structs have a `member` or `field` too: `CDocEntry`, `CallTarget` and the checker's own. The compiler tells which are meant, as those of `Expr` are gone.
   3. `for_initializer`'s designators hold `Member` nodes, which `check_compose.cpp` writes.
   - Check: it compiles.

6. **`Expr::rare`** and the order of the flags, about 62 places.
   1. Move the six fields to `ExprDetails`, and group the flags and `auto_derefs` after `kind`.
   2. `hold_temporary` ([check_expr.cpp:1822](../src/sema/check_expr.cpp#L1822)) writes a level; line 2603 clears the list, with `set()`.
   3. Line 2059 reads `converted_from` and writes it: read first, then `edit()`.
   4. [check_macros.cpp](../src/sema/check_macros.cpp) 269 and 317 write `macro_answer`; `parse_macro_arguments` ([parse_expr.cpp:557](../src/parse/parse_expr.cpp#L557)) and [resolve.cpp:1882](../src/sema/resolve.cpp#L1882) write `macro_arg_text`.
   - **Check against the tip of `macro-declared-names`:** its step 5 works where `macro_call_type` writes `macro_answer`.
   - Check: `sizeof(Expr)` is at most 384.

7. **Hold the sizes.** After `struct Expr` in `ast.h`, add `static_assert(sizeof(Expr) <= 384 && sizeof(Type) <= 360);` with a line of comment that says what one byte costs: a run on std's tests makes 110,000 expressions.[^assert]

   In a commit of its own, also free the unused capacity of `Module::tokens`, about 5 MB, where the lexer has filled it (`shrink_to_fit`, or a better first size), if it costs no measurable CPU; else leave it out.

8. **Names in text.** Change `Expr::<field>`, `Type::<field>` and `NamePath::<field>` of each moved field to the record's name, as `CallDetails::method`, in `ARCHITECTURE.md`, `.agents/ssot/` and the comments of `src/`. The search is under Documentation Impact.

9. **Compare and measure,** as Verification says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h`, `ast.cpp`, `parser.cpp`, `parse_decl.cpp`, `parse_expr.cpp` |
| Modify | `src/format/format.cpp`, if it reads a moved field |
| Modify | `src/sema/`: `check.cpp`, `check_*.cpp`, `collect.cpp`, `collect_impls.cpp`, `extract.cpp`, `fixes.cpp`, `impls.cpp`, `index.cpp`, `lookup.cpp`, `names.cpp`, `resolve.cpp`, `unused_imports.cpp`, where the compiler reports a moved field |
| Modify | `src/backend/`: `c_printer.cpp`, `emit_c.cpp`, `instances.cpp`, `mocks.cpp` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/`: `asserts.md`, `bounds-and-operator-traits.md`, `checked-names.md`, `default-arguments.md`, `editor-index.md` |

No test is added: no output changes, and the existing tests cover every reader.

---

## Expected Behaviour

| Case | Result |
|---|---|
| read a field of a node without the record | the default the field has today |
| `edit()` twice | the same record |
| `set()` with null or an empty list on a node without the record | no record is made |
| `set()` with null on a node that has the record | the field is null |
| copy a `Type` | its own copy of the record; changing one leaves the other |
| `expr->called->method = f;` | does not compile |

---

## Verification

1. **Same output.** Run both compilers and compare every byte:
   - `emit` on each `tests/run/*/main.cove`, each with a directory of its own;
   - `check` on each of `tests/errors` and `tests/diagnostics`;
   - `check --tests --index` on `tests/std` and `tests/project/fixture`;
   - `fmt` on copies of `lib/std` and `tests/std/source`.
2. **Targeted tests:** `make test ONLY='run/* errors/* diagnostics/* project/*'`.
3. **One sanitized run of the parts with new pointers:** `make`, then `build/debug_checked/cove check --tests --index` on `tests/std`. A reference kept over an `edit()` shows here.
4. **Memory:** `/usr/bin/time -v cove check --tests` in a copy of `tests/std`, after one run to warm the cache. The largest of three runs is at most 245,000 KB.
5. **CPU:** the same command, user and system time added, the two compilers in turn, seven runs each. The median is not above that of `cove.base`.
6. **Size:** `git diff --numstat feature/macro-declared-names -- src`, added and removed summed.

Give all runs an `XDG_CACHE_HOME` of their own.

If memory is above the limit, count the records: a node kind with far more records than the table under "What the Fields Hold Today" has a writer that should use `set()`.

---

## Documentation Impact

No user documentation changes. The names in text are found by:

```sh
grep -rnE '(Expr|Type|NamePath)::(expansion_locals|self_impl|qualifiers|c_hidden|head_type_args|head_type_arg_types|lanes|columns|macro_text|macro_answer|typeof_[a-z]+|star_loc|va_param|close|arg_names|filled|method|receiver_type|bound_trait|member|op_loc|composed_path|field|macro_arg_text|str_literal|converted_from|in_function|temporary_types)\b' ARCHITECTURE.md .agents src
```

`Expr::commas` moves and `Type::commas` stays, so look at `commas` by hand. `ARCHITECTURE.md`'s paragraph on the parser gets one sentence about `Rare`.

---

## Potential Challenges

- **A reference into the empty record.** `const auto &q = path.rare->qualifiers;` followed by an `edit()` still sees the empty list. Take the reference after the write, or from `edit()`.
- **A record made for nothing.** It is no error, only memory. The table of `set()` places and the memory limit guard against it.
- **Conflicts with `macro-declared-names`.** Start from its finished tip. The four marked places are the ones where it writes moved fields.

---

## Critical Files

- [src/parse/ast.h](../src/parse/ast.h)
- [src/program.h](../src/program.h), the precedent for `std::unique_ptr`
- [src/sema/resolve.cpp](../src/sema/resolve.cpp), most of the writes that may be empty
- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp)
- [src/backend/c_printer.cpp](../src/backend/c_printer.cpp), `va_variant_head`
- [plans/macro-declared-names.md](macro-declared-names.md)

---

## Non-Goals

- A type of its own per kind of expression, or a `std::variant`: every reader would change its shape, not one word.
- `Decl`, `Stmt`, `Initializer` and `TagDecl`: together they hold about an eighth of the tree today. `TagDecl` shrinks by the `NamePath` it holds.
- Where an expression ends, and the list of its children: [expression-extents](expression-extents.md).

---

## Notes

[^tricks]: The trial layout was compiled, and a program that makes as many nodes as std's tests, with the same share of
    records, went from 119.4 MB and 55 ms to 63.0 MB and 28.5 ms. The whole run has 296 MB, so about 240 MB is
    expected. `research/compiler-simplification.md` says that nothing shows the size to cost time; this measurement does.

[^rare]: A plain `std::unique_ptr` field would need a null test at about 350 readers. `std::optional` takes the room of
    the record in each node. An index into a table beside the tree needs the table at each reader.

[^type-args]: `type_args` and `type_arg_types` are set in about 4% of the paths, and moving them would save another 48
    bytes per node, 2% of the run. They have 147 readers and writers, many of which fill the list in place, so the
    change would grow by half for a ninth of the gain. It can be made later in the same way.

[^assert]: `src/` has none of these yet. Without it, the next field added to `Expr` undoes the plan unseen, one
    field at a time, which is how the node got to 832 bytes.

---

## Implementation Notes

- **Base.** `macro-declared-names` was set aside and comes later in the stack, so the four places marked "check against the tip" were applied to the code of `import-bindings`, and size and output are compared with that branch.
- **Reached.** `Expr` 376 bytes, `Type` 360, `NamePath` 168; the warm run on std's tests 238,388 KB from 296,904, and 0.48 s of CPU time from 0.54. Output is identical on all 574 test programs, on std's index and in `cove fmt`.
- **The size budget is passed, pending review.** `src/` gains 664 lines and loses 560, 104 net, against the plan's 560 and 65. `ast.h` accounts for 67 of the net: `Rare` and the five records. The rest is lines the longer names push over 120 columns, and locals taken to avoid that. About 60 of the added lines are the flags of `Expr` moved together. Nothing was added beyond the plan's design. With `expression-extents` removing about 70, the two together leave `src/` some 34 lines larger, not smaller.
- **Locals instead of long paths.** Where a function read a member's name and place several times, it takes both with `const auto &[name, loc] = member->access->member;`. `reject_dangling_slice` reads its two fields once, as the static analyzer does not see that two reads through `Rare` give the same record.
- **`Module::tokens` left as it is.** `shrink_to_fit` in `tokenize` saved 1.3 MB of the peak, not 5, so it was left out.
