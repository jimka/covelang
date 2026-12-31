---
depends-on: [std-json]
---
# Levels for the Loops of json::Reader — Implementation Plan

## Overview

A program that leaves a loop over a JSON object or array early should be able to go on with the loop around it. Today the outer loop then goes on inside the inner object, and can give a wrong value without an error.

`json::Reader`'s `enter_object()` and `enter_array()` will return the level that they opened, and `key(level)` and `item(level)` will take it. A deeper object or array that the program left is then read to its end first. The change is in [lib/std/json.cove](../lib/std/json.cove#L755); the tree and the writer do not change.

`std::json` is not in any release yet, so no released program breaks.

**Size budget:** `lib/` grows by at most 25 lines of code net, by the formula in `## Verification`, and by at most 60 lines with doc comments. A working prototype grew by 13. Tests, benchmarks and documents are outside the budget.

---

## Architecture Decisions

The user decided (2026-12-31) that the level must be given. Everything else here is a plan choice and open to change.

### What goes wrong today

A reader has one place in the text and does not know which loop asks for the next key. Both programs below leave the inner loop with a `break`:

| Text | Today | With levels |
|---|---|---|
| `{"a": {"x": 1, "port": 2}, "port": 80}`, leaving `a` after `x` and then taking `port` | port 2, and `finish()` reports no error | port 80 |
| `[{"done": true, "id": 4}, {"done": false, "id": 5}]`, leaving each object after `done` | an `assert` fails; without asserts, one object and `WRONG_TYPE` | two objects |

### The loop says which object or array it is over

A **level** is the number of objects and arrays that are open, the new one included. The outermost object is at level 1, and an object directly inside it is at level 2.

```cove
size_t top = r.enter_object();

while (r.key(top)) {
    if (r.is("tags")) {
        size_t tags = r.enter_array();

        while (r.item(tags)) {
            if (r.next() == json::STRING && r.is("open")) {
                open = true;
                break;    // the next key(top) reads the rest of the tags
            }
        }
    } else if (r.is("id")) {
        id = r.take_int();
    }
}
```

A `for` keeps the name inside the loop: `for (size_t row = r.enter_object(); r.key(row);) { … }`.

### The rules for a level

`key(level)` and `item(level)` first compare `level` with the open levels:

| The level | What happens |
|---|---|
| The innermost open one | as today: the value before is skipped if it was not read, then the next key or item is looked for |
| Open, with deeper ones inside | the deeper ones are read to their ends and checked, then as above |
| Not open any more, or never opened | false; nothing is read, and no error is kept |
| 0, which a failed `enter_object()` or `enter_array()` gives | false; nothing is read |
| An array's, given to `key()`; an object's, given to `item()` | an `assert` fails; without asserts, `WRONG_TYPE` is kept and the result is false, as today |

- An error in a part that the program left is found and kept, as `skip()` does. `finish()` returns it.
- A failed `enter_object()` keeps its error, as today. So a loop over level 0 ends at once, and the error is not lost.
- `if (r.enter_array())` still works, since a level that was opened is never 0.
- A level is a number, not the name of one object. Once an object has ended, a later one at the same depth has the same level. So use a level only in the loop that follows its `enter_…()`.

### The level must be given

`key()` and `item()` without a level do not compile. The compiler says ``'key' takes 1 argument, but 0 were given``.[^required]

The price is one name per loop, also in a program with a single flat object. In return, no program can meet the silent wrong value above by forgetting something.

### The level is public as `depth`

The field `_depth` becomes `depth`, as in `xml::Reader` of the plan [std-xml](std-xml.md). A program that reads with `next()` needs it: after a step that gave `OBJECT` or `ARRAY`, `size_t level = r.depth;` is the level to loop over.

Keep the level in a variable. `r.key(r.depth)` always asks for the innermost object, so it brings today's mistake back. The doc comment of `depth` says so.

`depth` stays a `uint32_t`, and the levels are `size_t`.[^width]

### Which rule goes away

"An object or array that the program entered must be read to its end" is stated in these places, and each is rewritten:

- `lib/std/json.cove`: the comments of `Reader`, `enter_object`, `enter_array`, `_misplaced`, `key` and `item`;
- `docs/std/json.md` and `docs/rationale/json.md`;
- `.agents/ssot/json.md`, as a choice and as a known gap, and `.agents/ssot/parsers.md`.

### What it costs

One compare per `key()` and `item()`. The time against the same code without levels is the same within the noise of the measurement.[^cost]

| Time with levels, without = 1.00 | canada | citm_catalog | twitter | records |
|---|---|---|---|---|
| all steps of `Reader` | 1.00 | 1.00 to 1.02 | 0.99 | 1.00 |
| four fields of each status, `skip()` | | | 0.97 to 0.98 | |
| the same, `skip_unchecked()` | | | 0.99 | |

---

## Public API

In `Reader` of `lib/std/json.cove`:

```cove
uint32_t depth;    // the open objects and arrays; right after an OBJECT or ARRAY, that one's level

[[discardable]] size_t enter_object();    // was bool: the level it opened, or 0
[[discardable]] size_t enter_array();     // was bool: the level it opened, or 0
bool key(size_t level);                   // was key()
bool item(size_t level);                  // was item()
```

---

## Internal Structure

```cove
/** Reads what is left of the objects and arrays deeper than `level`; whether `level` is then the innermost open one. */
[[gnu::cold, gnu::noinline]] bool _return_to(size_t level) {
    while (self.depth > level && level != 0 && self.next() != END) {}

    return self.depth == level && level != 0;
}

bool key(size_t level) {
    if (self.depth != level && !self._return_to(level)) {
        return false;
    }

    if (!self._in_object) {
        self._misplaced(level);

        return false;
    }

    // the rest as today
}
```

- **`item(level)`** starts with the same test. Its second test becomes `if (self._in_object || level == 0)`.
- **`_misplaced(size_t level)`** returns at once when `level` is 0. A failed `enter_…()` at the top of a text gives level 0 while `depth` is 0, so the first test lets it pass, and it must not fail the `assert`.
- **`gnu::cold` on `_return_to` is needed.** Without it, the four-fields loops were 2 to 5% slower. Say so in a comment.
- **`enter_object` and `enter_array`** return `self.depth` where they returned true, and 0 where they returned false.

---

## Ordered Implementation Steps

Run `make PROFILE=release` once at the start. Steps 1 to 3 are one commit, since the old calls do not compile after step 2.

1. **Tests.** In `tests/std/source/json_test.cove`, change every loop and call to the new form, and write the new tests of `## Expected Behaviour`. A test without a loop may write the level as a number, such as `r.item(1)`.
2. **`lib/std/json.cove`.** Rename `Reader`'s `_depth` to `depth`; `Writer` has a `_depth` of its own, which stays. Change the four functions and `_misplaced`, and add `_return_to`. Change the doc comments and their examples, the module's own included. Checks:
    - `grep -nE '\.(key|item)\(\)' lib/std/json.cove tests/std/source/json_test.cove` finds no call on a `Reader`.
    - `python3 tools/style_check.py lib`, `build/release/cove fmt --check lib/std/json.cove` and `python3 tools/docs/gen_api.py --doc-format build/release/cove std::json` pass.
    - `make test ONLY='std debug'` and the ASan run of `## Verification` pass.
3. **The benchmark's loop.** In `bench/compare/source/json_test.cove`, `fields_loop` takes the levels. Measure as `## Verification` says.
4. **Documents and records,** as in `## Documentation Impact`, then `make PROFILE=release api-docs`. Checks: `make test ONLY='api*'`, `make test ONLY='docs/std/json.md docs/tour/*'` and `make docs`.

The full `make test` belongs to the coordinator, once at the end of the chain.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/json.cove` |
| Modify | `tests/std/source/json_test.cove` |
| Modify | `bench/compare/source/json_test.cove` |
| Modify | `docs/std/json.md`, `docs/rationale/json.md`, `docs/tour/input-output-and-text.md` |
| Modify, generated | `docs/api/std/json.md` |
| Modify | `.agents/ssot/json.md`, `.agents/ssot/parsers.md` |

---

## Expected Behaviour

All cases are unit tests in `json_test.cove`.

**The mistakes of today.** The two rows of "What goes wrong today" come first. Write them against the new functions, with the results of the column "With levels", and `finish()` without an error.

**Leaving a loop,** as one table-driven test. Each cell leaves an inner loop and checks that the outer loop sees every one of its keys or items:

| Left | Object in object | Array in object | Object in array | Array in array |
|---|---|---|---|---|
| Before the first key or item | all seen | all seen | all seen | all seen |
| After a key or item whose value was not read | all seen | all seen | all seen | all seen |
| After a value that was read | all seen | all seen | all seen | all seen |
| Two levels down, both loops left | all seen | all seen | all seen | all seen |

**The rules for a level:**

| Case | Expected |
|---|---|
| `key(level)` again after it gave false | false, and `offset()` does not move |
| The outer level, after the inner object ended by itself | the next outer key |
| A level above `depth` | false, no error |
| `key(0)` and `item(0)`, before anything was read and inside an object | false, no `assert`, no error |
| `enter_object()` on `3` in `[3, 4]` | 0, and `finish()` gives `WRONG_TYPE` at 1 |
| `key(1)` when level 1 is an array; `item(1)` when it is an object | an `assert`; without asserts `WRONG_TYPE` |
| `[{"a": 1, "b": nul}, 2]`, leaving the object after `a` | the loop ends, and `finish()` gives `INVALID_SYNTAX` |
| The text cut short in the part that was left | `UNEXPECTED_END` |
| `next()` gave `ARRAY`; the loop is `item(level)` with `level = r.depth` | every item |
| Any call after an error | false or 0 |

`the_rest_of_a_loop_is_read_before_it_is_left` becomes the test of leaving without reading the rest. `item_inside_an_object_is_refused` and `key_outside_an_object_is_refused` pass a level of the wrong kind.

**Random documents.** A test builds nested arrays and objects with a fixed seed, walks each with loops that are left at random, and compares every key and item it sees with `tree::Document`. `finish()` must give no error and `offset()` the text's length. 2,000 documents are enough. The prototype passed 100,000, with 167,863 loops or values left early, under ASan and UBSan.

**By hand:** hover on `key` and `depth` in VS Code.

---

## Verification

- **Size:** `git diff main -- lib | grep -E '^\+[^+]' | sed 's/^+//' | grep -cvE '^\s*(//.*|/\*\*.*|\*|\* .*|\*/)?$'`, less the same count for the removed lines (`^-[^-]`), is at most 25.
- **ASan:** in `tests/std`, `../../build/release/cove test --filter json --cflag -fsanitize=address` passes.
- **Speed:** time stepping through each benchmark file and the four-fields rows of `bench/compare` on this commit and the one before, in turn. No row is more than 3% slower. If one is, check that `_return_to` is cold and not inlined.
- `git diff --stat main -- src lib/std/json` prints nothing.
- `make test-checked` is not needed, since nothing under `src/` changes.

---

## Documentation Impact

- **`docs/std/json.md`:**
    - the first example and the table of functions take the level;
    - the rule "Read an object or array that you entered to its end" goes, so "Four rules" becomes "Three rules";
    - "Leaving a loop early" keeps its heading, since other places link to it. It now says that a loop may be left at any time. `first_open.cove` loses its loop over the rest of the tags and prints the same;
    - a short paragraph gives the rules for a level, and says to keep it in a variable.
- **`docs/rationale/json.md`:** the paragraph "An object that is entered is read to its end" becomes "A loop names its level": what went wrong without it, and the price of one name per loop.
- **`docs/tour/input-output-and-text.md`:** the short example.
- **`.agents/ssot/json.md`:** the choice on reading to the end is replaced, and the known gap on a loop left early is removed.
- **`.agents/ssot/parsers.md`:** a row among `std::json`'s departures, `key(level)` and `item(level)`. The finding that a reader "must say so" becomes: a reader of nested values takes the level in a loop's call.
- **`docs/releases.md`:** nothing. Its line on `std::json` is still under Unreleased and names none of these functions.

---

## Potential Challenges

- **Other plans change `json.cove` too.** `std-csv` changes `_closing_bracket`, and `std-xml` changes the scanning of strings. None of them touches these four functions, so the plans can land in any order. Line numbers here are those of today's `main`.
- **`key()` is also the name of a method of `std::ops::Key`.** Matches of `key()` in the map modules, `docs/std/ops.md` and `docs/spec/` have nothing to do with this change.
- **Reading the rest of a large object costs its length.** The doc comments' `Cost:` sections say so. A program that wants no more of the document calls `finish()`, which reads it once, or `error()`.

---

## Critical Files

- [lib/std/json.cove:660](../lib/std/json.cove#L660), [:717](../lib/std/json.cove#L717), [:755](../lib/std/json.cove#L755) and [:800](../lib/std/json.cove#L800): the functions that change.
- [tests/std/source/json_test.cove:305](../tests/std/source/json_test.cove#L305): the tests of loops today.
- [plans/std-xml.md](std-xml.md): `child(level)`, the same idea for XML.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md).

---

## Non-Goals

- **The tree and the writer.** Neither has a loop that can be left inside the wrong object.
- **A loop object per level,** such as an iterator that `enter_object()` returns. The number does the same with less code.
- **Finding a level used after its object ended,** when a later object has the same depth.
- **A level for `skip()`.** It skips the next value, whatever is open.

---

## Notes

[^required]: The other choice is a default argument, `key(size_t level = 0)`, where 0 means the innermost object. Today's short loops would then compile unchanged. They would also keep today's fault: the program with two `port` keys still gets 2 and no error, unless its author knew to write the levels. 0 could then not mean "failed to enter" either.

[^width]: With `depth` as a `size_t` the four-fields loops were about 2% slower than with a `uint32_t`, near the noise of the measurement.

[^cost]: Release profile, the best of 9 interleaved rounds, Ryzen 9 7900, clang 20. Both sides had the shared string search of the plan `std-xml`. Against today's code, the prototype with both changes took 0.98 of the time for the four fields and 0.98 to 1.00 for all steps.
    Work that calls neither function, such as `Document::parse`, moved by up to 5% on twitter.json between the two builds, only from where the code lies in memory. So differences of a few percent mean little here.

---

## Implementation Notes

- **`docs/performance/results.md` is unchanged.** The full `make bench-compare` run and the full `make test` are the coordinator's, as this run's rules say. The same-answer tests of `bench/compare` for JSON pass with the new loops.
- **Size:** `lib/` grew by 13 lines of code, and by 54 lines with comments.
- **Speed.** The time of the new code as a share of the old, on a Ryzen 9 7900 with clang 20, old and new in turn:

    | Work | canada | citm_catalog | twitter | records |
    |---|---|---|---|---|
    | all steps of `Reader` | 1.00 | 1.00 to 1.01 | 1.01 | 0.99 to 1.00 |
    | four fields, `skip()`, in a program of its own | | | 1.00 to 1.01 | |
    | the same, `skip_unchecked()` | | | 1.01 | |

- **The four-fields rows of `bench/compare` were 2 to 3% slower,** by the medians of 11 and 13 runs. The fastest runs of `skip()` were 3% slower in one series and 4% in the other, which passes the plan's limit of 3%. With `-falign-functions=64` on both sides, the shares were 0.99 and 1.00. So the difference comes from where the code lies in memory. `key()` has one compare more, and is inlined no differently.
- **`gnu::cold` gained about 1% here,** less than the 2 to 5% of the prototype. The comment on `_return_to` says 1 to 5%.
- **`depth` has a doc comment of its own** above the field, since its rules do not fit on one line. `cove fmt` then aligned the comments of the fields before it anew.
- **Hover on `key` and `depth` in VS Code was not looked at.** The run had no editor. The doc-comment layout check and the API reference show their texts.
