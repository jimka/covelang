# A `Cost:` Section in Function Doc Comments — Implementation Plan

## Overview

A function's cost gets its own labelled section in its doc comment, so that hover and the API reference show it where a reader looks for it. Today the cost is an unlabelled sentence at the end of the comment ([docs/conventions.md:369](../docs/conventions.md#L369), [docs/std/README.md:124](../docs/std/README.md#L124)), such as the bare `O(log n).` that ends `OrderedMap::insert`'s comment after its `Returns:` items ([lib/std/ordered.cove:892](../lib/std/ordered.cove#L892)).

The user decided the layout on 2026-12-15. `Cost:` is a label line with one paragraph directly below it. It comes after `Returns:` and before the notes and `See:`:

```text
/**
 * Finds a key's value, adding the key with a zero-initialized value when it is not there.
 *
 * Parameters:
 * - `key`: the key to find or add.
 *
 * Returns:
 * - `V *`: the address of `key`'s value; null on failure.
 *
 * Cost:
 * O(log n), and a node allocated for each node a split adds.
 *
 * See: [std::ordered](https://covelang.org/std/ordered/).
 */
```

Every function and method of `lib/std` has the section, trait functions included. `tools/docs/gen_api.py --doc-format` checks it, and so does `make test` through the `api-docs` check. The plan does four things:

- It states the rule in `docs/conventions.md`, `docs/std/README.md` and the decision files, and makes hover and the API pages show the `Cost:` label on a line of its own.
- It rewrites std's 637 function doc comments, in four groups of modules. It moves 345 existing cost statements into the section and writes 315 new ones: 297 for functions without one, 6 for trait impl functions with a doc comment of their own, and 12 in AArch64 target files.
- It adds the check to `layout_faults` in [tools/docs/gen_api.py:523](../tools/docs/gen_api.py#L523), with doctests and the fixture of `tests/project/test_api_docs.sh`.
- It regenerates `docs/api/`.

Hover and completion ([editors/vscode/index.js:667](../editors/vscode/index.js#L667), `docOf`) and the API pages ([tools/docs/gen_api.py:345](../tools/docs/gen_api.py#L345), `with_breaks`) end the `Cost:` label with a Markdown hard line break, so the label stands on its own line above its text, as `Parameters:` and `Returns:` stand above their lists (user decision, 2026-12-15).

**Budget.**

- Code: at most 24 added or changed lines, comments included, docstrings, doc comments and doctests apart: at most 20 lines of Python in `tools/docs/gen_api.py` (estimate: 16) and at most 4 lines of JavaScript in `editors/vscode/index.js` (estimate: 2).
- Tests: about 18 doctest lines in `gen_api.py`, about 40 lines in `tests/project/test_api_docs.sh`, and about 3 lines in `tests/project/test_vscode.sh`.
- Doc comments in `lib/std`: about 1,900 added or changed lines, ±300 (estimate: 850 for the moves, 1,050 for the new sections, 20 for the `Hash` trait's sentence and the trait functions).[^estimate]
- Documents: about 45 changed lines in `docs/conventions.md`, `docs/std/README.md`, `ARCHITECTURE.md` and `.agents/ssot/`; `docs/api/` regenerated.

No compiler code changes.

---

## Architecture Decisions

### `Cost:` is a fourth labelled section of the function layout

The precedent is the function layout of [docs/conventions.md:341](../docs/conventions.md#L341) and its check, `layout_faults` in [tools/docs/gen_api.py:523](../tools/docs/gen_api.py#L523). Both know two labelled sections, `Parameters:` and `Returns:`, each a label line directly followed by what it labels. `Cost:` joins them as a third section label, with a paragraph where they have a list. The function layout's parts become:

1. Description.
2. `Parameters:`.
3. `Returns:`.
4. `Cost:`, a label line, then one paragraph directly below it.
5. Notes, `Deprecated:` first, `See:` last.

The check treats `Cost:` like the list sections: it fails on a blank line between the label and its text, on a section that comes twice, and on a section out of order. Unlike them, `Cost:` is never left out: a library function always has a cost to state.

### Required for every function of a library; a trait function's `Cost:` stands for its impls

The check requires `Cost:` in the doc comment of every function of `lib/`: public and internal functions, methods, static functions and trait functions alike, as it requires the other sections today.

A function of a trait impl keeps its partial layout ([docs/conventions.md:421](../docs/conventions.md#L421)). Without a doc comment of its own, it shows its trait function's, `Cost:` included. With one, it repeats `Cost:` only where its cost differs from what the trait function's `Cost:` says; otherwise the trait function's `Cost:` stands for it (user decision, 2026-12-15). The check therefore leaves `Cost:` optional there, like the impl's other sections. A trait function's `Cost:` states the cost of each of the library's impls that has no `Cost:` of its own.[^impl-cost]

A program's function has `Cost:` where its cost matters to its caller, as a program documents only what its names do not say.[^program]

### What a `Cost:` paragraph says

The paragraph states the cost of a call, exactly, from what the function's body does. It follows the forms std's 345 existing cost statements use:

| Kind of cost | Form | Example from std |
| --- | --- | --- |
| Grows with the input | the order in a size that a parameter or `self` names, then what dominates | "O(log n), and a node allocated for each node a split adds." |
| Constant | the few operations, as the Cove source writes them | "A load, a shift and a store." |
| Another function's | that function's name | "What `List::reserve` costs." |
| Code Cove does not see: the C library, the kernel, a function pointer, a trait impl | names that code and says that it decides | "O(n) in `path`'s bytes, for `to_c_path`'s `memchr` and `memcpy`; then C's `remove`, whose cost the C library and the kernel decide." (`fs::remove`) |
| Chosen by the flags or the processor | each choice, with its condition | `crc32::update`'s paragraph, which names each fold and when it runs |
| Debug builds only | the added check, after the rest | "An add, a mask and an address computation; debug builds add a compare." |

A cost statement that Cove cannot make exact says what is not known, as the C library row does. It never guesses a number.

### Moving an existing cost statement

A move changes where the facts stand, never the facts. The paragraph under `Cost:` drops a leading "It costs" and starts with a capital; any later "It costs" stays. A cost clause in the description moves out of it, and the description keeps what the function does. All the cost statements of one function merge into its one paragraph, the order first.

| Before | After |
| --- | --- |
| `List::push`: a note "It costs a compare with `capacity()`, a store of `x` and an increment of the length; when full, `grow_for`." | `Cost:` then "A compare with `capacity()`, a store of `x` and an increment of the length; when full, `grow_for`." |
| `List::clear`: the description "Empties the list, keeping its capacity. It costs a store." | the description "Empties the list, keeping its capacity."; `Cost:` then "A store." |
| `Heap::push`: the description "Adds an element in O(log n), growing as `List::push` does." and a note "It costs what `List::push` costs, then a compare and a move per level that `x` rises, usually one or two." | the description "Adds an element, growing as `List::push` does."; `Cost:` then "O(log n): what `List::push` costs, then a compare and a move per level that `x` rises, usually one or two." |
| `OrderedMap::insert`: a note "O(log n), and a node allocated for each node a split adds. It costs `get`'s work, then …" | `Cost:` then the same two sentences |

### `Cost:` renders on a line of its own

The user decided on 2026-12-15 that `Cost:` shows on its own line, like `Parameters:` and `Returns:`. Hover, completion and the API pages show:

```text
Returns:
- `bool`: whether `key` was there …

Cost:
O(log n).

See: …
```

Markdown would otherwise join the label line and its text into one paragraph, "Cost: O(log n).", since only a list or a fence starts a new block. Both renderers end a `Cost:` label line outside a fence with two spaces, Markdown's hard line break, which Python-Markdown and VS Code's renderer both read:[^render]

- the API pages in `with_breaks` ([tools/docs/gen_api.py:345](../tools/docs/gen_api.py#L345)), which already adds the blank lines Python-Markdown needs before a list or a fence;
- hover and completion in `docOf` ([editors/vscode/index.js:667](../editors/vscode/index.js#L667)), which already tells fence lines from the rest. `docTextOf` uses it for an impl function's own text and its trait function's, so both get the break.

The doc comment's source keeps the label alone on its line. The check, the dump and the worklist read the source, not the rendered text.

### The rewrite goes in four groups, the check last

The rewrite follows the four groups of the std-doc-format plans, which last rewrote these comments: the containers, the tables, the text modules, then the system, test and header modules.[^groups] Each group's comments pass today's check, which reads a `Cost:` paragraph as a note, so each group regenerates `docs/api/` and passes `make test` on its own. The check that requires the section comes in the last step, once every function has one. A `--doc-dump` worklist finds each group's functions without a section until then.

### The `Hash` trait's cost sentence moves to `Hash::hash`

`Hash`'s doc comment ends a paragraph with "Such an impl costs what `word` costs." ([lib/std/hash.cove:47](../lib/std/hash.cove#L47)). That sentence states the cost of the 13 impls without a doc comment. It moves into `Hash::hash`'s `Cost:`, which hover shows for those impls. The trait's paragraph keeps how they hash.

---

## Implementation

### The check

`gen_api.py` gets one constant and an order tuple after `SECTIONS` ([tools/docs/gen_api.py:63](../tools/docs/gen_api.py#L63)):

```python
# The label of a function's cost, a paragraph directly below it (docs/conventions.md, A function's doc comment).
COST: str = "Cost:"
# The labels of the function layout's sections, in their order.
ORDER: tuple[str, ...] = (*SECTIONS, COST)
```

`labelled_paragraphs` ([tools/docs/gen_api.py:397](../tools/docs/gen_api.py#L397)) joins a lone `Cost:` line to the paragraph after it, as it joins `Example:` to its fence, and names the gap:

```python
joined = label in SECTIONS and lines[0].startswith("- ") or label == "Example:" and lines[0].startswith("```") \
    or label == COST

if joined:
    faults.append(f"a blank line between {label} and its {({'Example:': 'fence', COST: 'text'}).get(label, 'list')}")
```

`layout_faults`' loop ([tools/docs/gen_api.py:579](../tools/docs/gen_api.py#L579)) reads a paragraph that starts with `Cost:` as the section, so a label with its text on the same line gives one fault, not two:

```python
for n, lines in enumerate(found):
    label = COST if lines[0].startswith(COST) else lines[0]

    if label in ORDER:
        faults += ["the description is missing"] if n == 0 and not partial else []
        faults += [f"{label} comes twice"] if label in items else []

    if label in SECTIONS:
        ...  # the item checks as today
    elif label == COST:
        faults += [f"{COST} is a label line, with its text on the line below"] if lines[0] != COST else []
        faults += [f"{COST} has no text"] if lines == [COST] else []
        after_sections = any(section in items for section in SECTIONS)
        faults += [f"a note comes before {COST}"] if after_sections and found[n - 1][0] not in SECTIONS else []
        items[COST] = lines[1:]

order = list(items)
faults += [f"{a} comes before {b}" for a, b in zip(order, order[1:]) if ORDER.index(a) > ORDER.index(b)]
# … the Parameters: and Returns: checks as today, then:
faults += [f"no {COST} section"] if COST not in items and not partial else []
```

The order line replaces the line `faults += ["Returns: comes before Parameters:"] …` ([tools/docs/gen_api.py:588](../tools/docs/gen_api.py#L588)), and gives the same message for that case. `part_faults` ([tools/docs/gen_api.py:699](../tools/docs/gen_api.py#L699)) reports `Cost:` in a module's, trait's or type's doc comment as it reports `Parameters:`: its `elif lines[0] in SECTIONS:` becomes `elif lines[0] in ORDER:`.

### The rendering

`with_breaks` appends each line as today, but a `Cost:` line outside a fence gets two spaces:

```python
lines.append(line + "  " if line == COST and not fence else line)  # a hard break: the label stands on its own line
```

At that point `fence` already says whether the line is inside a fence, since the branch for a fence's lines runs first. `docOf` in `editors/vscode/index.js` does the same inside its `map`:

```js
const label = !fence && kept === 'Cost:';    // a hard line break follows, so the label stands on its own line
fence = fence ? trimmed !== '```' : trimmed.startsWith('```');

return label ? 'Cost:  ' : kept;
```

A `Cost:` with no text after it ends the comment, and the final `trim()` takes its spaces off.

### The worklist

Until the check exists, this command lists the functions of the modules named whose doc comment has text but no `Cost:` line. A trait impl's function without a doc comment has no text and is not listed.

```sh
python3 tools/docs/gen_api.py --doc-dump build/release/cove MODULE ... 2>/dev/null |
    awk '/^## / { if (head != "" && text && !cost) print head; head = $0; text = 0; cost = 0; next }
         NF { text = 1 }
         $0 == "Cost:" { cost = 1 }
         END { if (head != "" && text && !cost) print head }'
```

---

## Ordered Implementation Steps

Build `make PROFILE=release` in the worktree first: `make api-docs` then takes seconds, against a minute in the debug build. Every command below runs in the worktree, with `PKG_CONFIG_PATH` as `make test` sets it after `make simdutf`.

### Step 1. The rule text and the rendering

1. [docs/conventions.md:341](../docs/conventions.md#L341), A function's doc comment:
    - "has four parts" becomes "has five parts". "let a reader find a parameter or a result at a glance" becomes "let a reader find a parameter, a result or the cost at a glance".
    - In the example block, before the line ` * See: …`, add:

        ```text
         * Cost:
         * O(n) in the bytes of `text`, which `memcpy` copies; when the block must grow, also what `reserve` costs.
         *
        ```

    - Insert item 4, renumbering Notes to 5: "**`Cost:`** A label line, then directly below it one paragraph: what a call costs. A cost that grows with the input gives its order first, in a size that a parameter or `self` names, as in `O(log n)`, then what dominates it: allocations, copies, calls and system calls. A constant cost names its few operations: "A load, a shift and a store." Where the cost depends on code that Cove does not see, such as the C library, the kernel, a function pointer or a trait impl, the paragraph names that code and says that it decides. A library's functions all have the section; a program's function has it where its cost matters to its caller."
    - In item 5, Notes, delete the sentence "The function's cost, where it matters, ends the comment as a sentence of its own, as [std's rules](std/README.md#rules-for-every-module) say."
    - After the table, the sentence "A label line is followed directly by its list" becomes "A label line is followed directly by its list, or by its paragraph for `Cost:`".
    - Table rows: "Neither section" becomes "the description, then `Cost:`; in a program without a cost to state, the description alone, which may be a one-line `/** … */`". "A trait's function" becomes "the layout; its description states the contract that every impl keeps, and its `Cost:` the cost of each impl of the library that states none". "A typedef or field of function-pointer type" becomes "the layout, by the parameter names its type writes, without `Cost:`, which the function it points to decides". Add a row: "A call to code Cove does not see | `Cost:` names the code and says that it decides: "then C's `remove`, whose cost the C library and the kernel decide"".
2. [docs/conventions.md:421](../docs/conventions.md#L421), A function of a trait impl: "only for the parameters and results it has something to say about" becomes "only for the parameters, results and cost it has something to say about: a `Cost:` where its cost differs from what the trait function's `Cost:` says".
3. [docs/conventions.md:12](../docs/conventions.md#L12), the module `tally.cove`, which shows each kind of doc comment:
    - `Classify::classify` gets "Cost:" / "An impl's own. `char`'s costs up to three tests of `std::text::ascii`.", after its `Returns:` item.
    - `Str`'s `classify` impl, today a one-line comment, becomes a block: its sentence, a blank line, then "Cost:" / "A test of the length, then `char`'s `classify`.". It shows an impl's own `Cost:`.
    - `Tally::add`: "Cost:" / "O(n) in `text`'s bytes: a `classify` and an increment per byte."
    - `Tally::add_one`: "Cost:" / "`T`'s `classify`, then two increments."
    - `Tally::count`: "Cost:" / "A load."
    - `Tally::most`: "Cost:" / "A compare of the counts for each of the three classes after `LETTER`."
4. [docs/conventions.md:542](../docs/conventions.md#L542): "Every function's doc comment has the sectioned layout" becomes "Every function's doc comment has the sectioned layout, with its `Cost:` section".
5. [docs/std/README.md:120](../docs/std/README.md#L120): the sentence "A doc comment is Markdown, which the API reference and hover render: a code span that names a declaration links to it there, and the declaration's cost ends the comment, as its own sentence." becomes two: "A doc comment is Markdown, which the API reference and hover render: a code span that names a declaration links to it there. A function's cost is its `Cost:` section; any other declaration's cost ends its comment, as its own sentence."
6. [.agents/ssot/code-conventions.md](../.agents/ssot/code-conventions.md):
    - Add to Decisions: "Cost section (user decisions, 2026-12-15, on `plans/implemented/doc-cost-section.md`): a function's cost gets its own labelled section, `Cost:`, so that hover and the API reference show it clearly. It comes after `Returns:` and before the notes and `See:`: description, `Parameters:`, `Returns:`, `Cost:`, notes, `See:`. `Cost:` is a label line with a paragraph directly below it, no blank line between, like the list sections' labels. It is required for every function and method of `lib/std`, trait functions included, and `gen_api.py --doc-format` checks it; a function of a trait impl without its own doc comment shows its trait function's, as before, and one with its own doc comment repeats `Cost:` only where its cost differs, the trait function's `Cost:` standing for it otherwise. Hover, completion and the API reference show `Cost:` on its own line, like `Parameters:` and `Returns:`, by a hard line break after the label. Trivial cases state it too, such as `O(1).` or a single C call. std's doc comments are rewritten to it: each existing cost statement moves into the section, and one is written where a function had none, stating facts the code shows."
    - In Plan choices of `cove-code-conventions.md`, the bullet "Notes after the sections, … and the function's cost ending the comment as a sentence of its own, as `docs/std/README.md` says for every std declaration." ends instead "…; since 2026-12-15 the cost is the `Cost:` section (Decisions)".
    - Add a Plan choices group for `plans/implemented/doc-cost-section.md`: a program's function has `Cost:` where its cost matters, a library's always; a trait function's `Cost:` stating the cost of each impl of the library that states none; the paragraph's forms, and a moved paragraph dropping a leading "It costs"; the hard line break as two trailing spaces, added by `with_breaks` and `docOf` outside fences; no `Cost:` on function-pointer typedefs and fields; the check's faults (a blank line, a label with its text on its line, no text, twice, out of order, a note before it, missing); the rewrite in the four groups of the std-doc-format plans, the check last.
7. [.agents/ssot/std-doc-comments.md](../.agents/ssot/std-doc-comments.md): add to Decisions: "Cost section (user decision, 2026-12-15): a function's cost is its `Cost:` section, after `Returns:`, required for every function of `lib/std` ([Code conventions](code-conventions.md)); hover, completion and the API reference show the label on its own line." In Plan choices, after "and the declaration's cost ends it as its own sentence", add "(a function's, since 2026-12-15, in its `Cost:` section)".
8. [.agents/ssot/api-reference.md](../.agents/ssot/api-reference.md), Plan choices: "then its cost as its own sentence" becomes "then its cost as its own sentence, a function's, since 2026-12-15, in its `Cost:` section".
9. [.agents/ssot/README.md](../.agents/ssot/README.md): the Code conventions line's "(description, Parameters, Returns, notes)" becomes "(description, Parameters, Returns, Cost, notes)"; the Std doc comments line's "ending with its cost" becomes "a function's cost in its `Cost:` section".

10. [tools/docs/gen_api.py:345](../tools/docs/gen_api.py#L345): add `COST` (only the constant, with its comment; `ORDER` comes in step 6) and change `with_breaks` as "The rendering" shows. Its docstring gains: "A `Cost:` label line outside a fence ends with two spaces, a hard line break, so that the label stands on its own line." Add the two `with_breaks` doctests of the second table of "Expected Behaviour".
11. [editors/vscode/index.js:667](../editors/vscode/index.js#L667): change `docOf` as "The rendering" shows. Its doc comment gains: "A `Cost:` label line outside a fence ends with two spaces, Markdown's hard line break, so hover shows the label on its own line."
12. [tests/project/test_vscode.sh:671](../tests/project/test_vscode.sh#L671): add a case to the `docOf` table: `[['/**', ' * Pops.', ' *', ' * Cost:', ' * O(1).', ' * ```cove', ' * Cost:', ' * ```', ' */'], [0, 0, 8, 3], 'Pops.\n\nCost:  \nO(1).\n```cove\nCost:\n```']`. The label outside the fence gets the break; the line inside it does not.
13. [tests/project/test_api_docs.sh](../tests/project/test_api_docs.sh): give `one`'s doc comment in `top.cove` a `Cost:` section, ` * Cost:` and ` * A return of 1.`, after its `Returns:` item. After the check that a struct's doc comment is followed by its members, add `[ "$(grep -A1 -xF 'Cost:  ' "$root/docs/api/top.md")" = $'Cost:  \nA return of 1.' ]`: the page ends the label with a hard line break, directly above its text.
14. [ARCHITECTURE.md:14](../ARCHITECTURE.md#L14), item 9: after "`docOf` over the range of its `doc` line, a fence's lines keeping their indentation", add ", a `Cost:` label outside a fence ending in a hard line break"; and "adding the blank lines Python-Markdown needs before a list or a fence (`linked`, `with_breaks`)" becomes "adding the blank lines Python-Markdown needs before a list or a fence, and the hard line break after a `Cost:` label (`linked`, `with_breaks`)".

Check: `grep -n "ends the comment" docs/conventions.md docs/std/README.md` prints nothing; `make docs` builds; `python3 -B -m doctest tools/docs/gen_api.py` passes; `bash tests/project/test_vscode.sh`'s `docOf` cases pass, as `make test`'s `project/test_vscode.sh` line runs them.

### Steps 2 to 5. The std rewrite, one group each

Each group runs the same procedure:

1. Before editing, dump the group's doc texts: `python3 tools/docs/gen_api.py --doc-dump build/release/cove MODULES > $SCRATCH/before.md`.
2. Rewrite each function's doc comment, file by file:
    - Move each cost statement into a `Cost:` section, by "Moving an existing cost statement" above.
    - Write a `Cost:` for each function the worklist names, by "What a `Cost:` paragraph says", from the function's body. Read every function it calls whose cost the paragraph relies on.
    - Wrap each changed paragraph at 120 columns, its continuation lines starting ` * `.
3. Dump again to `after.md`. `python3 tools/docs/prose_check.py --before $SCRATCH/before.md $SCRATCH/after.md` prints nothing lost: no code span, number or link of the old text is missing.
4. The worklist prints only the functions the step names as left without their own section.
5. `python3 tools/docs/gen_api.py --doc-format build/release/cove MODULES` prints nothing.
6. `make PROFILE=release api-docs`, then `python3 tools/docs/gen_api.py --check build/release/cove` exits 0.

The counts below come from the x86-64 index.[^estimate] The worklist decides what is left.

**Step 2. Containers:** `std::list std::deque std::heap std::slice std::pool std::sort`.

- 173 functions: move 133 costs, 19 of them out of a description (10 in `std::heap`); write 40, 38 of them internal.
- `Handle`'s `ops::Eq::equals` ([lib/std/pool.cove:74](../lib/std/pool.cove#L74)): its cost sentence moves out of its description into `Cost:`.
- `Reverse`'s `ops::Ord::compare` ([lib/std/heap.cove:405](../lib/std/heap.cove#L405)): gets "Cost:" / "What `T`'s `compare` costs."
- Left: none.

**Step 3. Tables:** `std::map std::set std::ordered std::hash std::bitset`, and the AArch64 files `lib/std/map/group.aarch64.cove` and `lib/std/hash/crc32.aarch64.cove`.

- 160 functions: move 68 costs, 7 of them out of a description; write 92, 69 of them internal.
- `Hash::hash` ([lib/std/hash.cove:79](../lib/std/hash.cove#L79)) gets "Cost:" / "An impl's own. The impls for integers up to 64 bits, `bool` and pointers cost what `word` costs." The sentence "Such an impl costs what `word` costs." leaves the trait's doc comment ([lib/std/hash.cove:47](../lib/std/hash.cove#L47)).
- Impl functions with their own doc comment: `uint128_t`'s, `Str`'s and `String`'s `hash` and `BitSet`'s `equals` move their cost sentence into `Cost:`. `int128_t`'s `hash` ([lib/std/hash.cove:217](../lib/std/hash.cove#L217)) gets a `Cost:` from its body. `void *`'s keeps none: `Hash::hash`'s covers it.
- AArch64: write a `Cost:` for 7 functions of `group.aarch64.cove` and both `update`s of `crc32.aarch64.cove`, one per `#ifdef` branch. `grep -c '^ *\* Cost:$'` gives 7 and 2.
- Left: `## std::hash::void *::Hash::hash`.

**Step 4. Text:** `std::string std::text std::fmt`, and `lib/std/text/utf8/scan.aarch64.cove`.

- 190 functions: move 97 costs, 4 of them out of a description; write 93, 74 of them internal.
- `Str`'s and `String`'s `ops::Eq::equals` and `ops::Ord::compare` ([lib/std/string.cove:427](../lib/std/string.cove#L427), [:434](../lib/std/string.cove#L434), [:747](../lib/std/string.cove#L747), [:759](../lib/std/string.cove#L759)) each get a `Cost:` from their bodies, since `ops`' trait functions state none for them.
- `std::text::simdutf` is read only where pkg-config gives simdutf. Its 2 functions without a cost (`to_base64_length`, `from_base64_length`) are in the count.
- AArch64: write a `Cost:` for the 3 functions of `scan.aarch64.cove`; `grep -c '^ *\* Cost:$'` gives 3.
- Left: none.

**Step 5. System, tests and headers:** `std::io std::fs std::posix std::mem std::error std::ops std::test std::bench`.

- 114 functions: move 42 costs, 2 of them out of a description; write 72, 27 of them internal.
- `ops`' six trait functions ([lib/std/ops.cove:58](../lib/std/ops.cove#L58) to [:224](../lib/std/ops.cove#L224)) each get a `Cost:` that says what a call of the operator costs: the impl's body, called directly, its operands passed by address, as spec 8.8 lowers a struct's operator; for a built-in type, which has no impl, C's operator. Read spec 8.8 and one generated C file before writing it.
- `Show::show_value` ([lib/std/test.cove:328](../lib/std/test.cove#L328)) gets "Cost:" / "An impl's own. std's impls each cost one `snprintf`, whose cost the C library decides."
- `lib/std/posix/io.cove`'s three declarations of POSIX functions get a `Cost:` that names the C library's function and says that it decides.
- Left: `## std::test::bool::Show::show_value` and the same for `float`, `double`, `long double` and `void *`.

### Step 6. The check

1. In [tools/docs/gen_api.py](../tools/docs/gen_api.py), add `ORDER` after `COST`, and change `labelled_paragraphs`, `layout_faults` and `part_faults` as "The check" above shows.
2. Docstrings:
    - `labelled_paragraphs`: "a label line alone, `Parameters:`, `Returns:` or `Example:`" becomes "…, `Parameters:`, `Returns:`, `Cost:` or `Example:`, joined to the list, the paragraph or the fence after it".
    - `layout_faults`: after the `Returns:` sentence, add "then `Cost:`, a label line with a paragraph directly below it, required but for a trait impl's function, after the other sections and before any note".
3. Doctests of `layout_faults`:
    - Add `>>> cost = "\\n\\nCost:\\nO(1)."` after the `append` line, and end `append`'s text with `+ cost`.
    - Append `+ cost` to the text of every other doctest that is not partial, not empty and not one of the new ones below. Their expected results stay as they are.
    - Add the cases of the first table of "Expected Behaviour".
4. Doctests of `part_faults`: add its case of the second table of "Expected Behaviour".
5. [tests/project/test_api_docs.sh](../tests/project/test_api_docs.sh):
    - Give each function doc comment of the fixture a `Cost:` section after its last section, or after its description when it has none: `sum`, `scaled`, `diff`, `twice`, `step` (before `Example:`), `hidden`, `_internal`, `Area::area`, `origin` and `one`. `one` has its section since step 1; give the others `O(1).`. The two `Area` impls stay as they are.
    - After the missing `Returns:` case ([tests/project/test_api_docs.sh:316](../tests/project/test_api_docs.sh#L316)), add the same case for `Cost:`: delete the lines from ` * Cost:` to ` * A return of 1.` of `top.cove`, and expect `fails "lib/top.cove:$line: one: no Cost: section"`.
6. [ARCHITECTURE.md:14](../ARCHITECTURE.md#L14), item 9: after "its results as the text of its name's line before the name writes them (`signature_of`, `layout_faults`)", add ", and its `Cost:` section, a label line with its paragraph directly below, after `Returns:` and before any note, required except of an impl function".

Check: `python3 -B -m doctest tools/docs/gen_api.py` passes; `python3 tools/docs/gen_api.py --doc-format build/release/cove` prints nothing; `make PROFILE=release api-docs` leaves `docs/api/` unchanged.

### Step 7. Whole checks

1. `make api-docs` with the debug build leaves `docs/api/` unchanged.
2. `make test`, through the guarded wrapper, passes, `api-docs`, `api/doctest`, `api/examples`, `project/test_api_docs.sh` and `project/test_vscode.sh` included.
3. Hover, by hand, as "Verification" says.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `docs/conventions.md` |
| Modify | `docs/std/README.md` |
| Modify | `.agents/ssot/code-conventions.md` |
| Modify | `.agents/ssot/std-doc-comments.md` |
| Modify | `.agents/ssot/api-reference.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `lib/std/list.cove`, `deque.cove`, `heap.cove`, `slice.cove`, `pool.cove`, `sort.cove` |
| Modify | `lib/std/map.cove`, `lib/std/map/*.cove`, `set.cove`, `ordered.cove`, `hash.cove`, `lib/std/hash/**/*.cove`, `bitset.cove`, `lib/std/bitset/*.cove` |
| Modify | `lib/std/string.cove`, `lib/std/string/*.cove`, `lib/std/text/**/*.cove`, `fmt.cove`, `lib/std/fmt/*.cove` |
| Modify | `lib/std/io.cove`, `fs.cove`, `lib/std/posix/io.cove`, `mem.cove`, `lib/std/mem/*.cove`, `error.cove`, `ops.cove`, `test.cove`, `bench.cove` |
| Modify | `tools/docs/gen_api.py` |
| Modify | `editors/vscode/index.js` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `tests/project/test_api_docs.sh` |
| Modify | `ARCHITECTURE.md` |
| Modify (generated) | `docs/api/**` |

`lib/std/fmt/pow10.cove` is generated by `tools/fmt/gen_pow10.py` and holds tables, no function; it does not change.

---

## Expected Behaviour

`layout_faults(text, parameters, results, partial)`, doctests:

| Text | Parameters, results, partial | Faults |
| --- | --- | --- |
| `Removes every element.` | `[]`, `[]`, False | `['no Cost: section']` |
| `Removes every element.\n\nCost:\nA store.` | `[]`, `[]`, False | `[]` |
| `append` (with `cost`) `+ "\n\nSee: [std::string](https://covelang.org/std/string/)."` | `["text"]`, `["Error"]`, False | `[]` |
| `F.\n\nCost:\n\nA store.` | `[]`, `[]`, False | `['a blank line between Cost: and its text']` |
| `F.\n\nCost: A store.` | `[]`, `[]`, False | `['Cost: is a label line, with its text on the line below']` |
| `F.\n\nCost:` | `[]`, `[]`, False | `['Cost: has no text']` |
| `F.\n\nCost:\nA.\n\nCost:\nB.` | `[]`, `[]`, False | `['Cost: comes twice']` |
| ``F.\n\nCost:\nO(1).\n\nReturns:\n- `int`: a`` | `[]`, `["int"]`, False | `['Cost: comes before Returns:']` |
| ``F.\n\nReturns:\n- `int`: a\n\nA note.\n\nCost:\nO(1).`` | `[]`, `["int"]`, False | `['a note comes before Cost:']` |
| ``F.\n\nReturns:\n- `int`: a\n\nParameters:\n- `n`: b`` `+ cost` | `["n"]`, `["int"]`, False | `['Returns: comes before Parameters:']`, as today |
| `Orders by bytes; a prefix orders first.` | `["other"]`, `["int"]`, True | `[]`: a trait impl's `Cost:` is optional |
| ``Cost:\nA `memcmp`.`` | `["other"]`, `["int"]`, True | `[]` |
| `` (empty) | `["n"]`, `[]`, False | `['no doc comment']`, as today |

`part_faults` and `with_breaks`, doctests:

| Call | Result |
| --- | --- |
| `part_faults("A string.\n\nCost:\nO(1).", "type")` | `["Cost: is not a section of a type's doc comment"]` |
| ``with_breaks("Returns:\n- `int`: a\n\nCost:\nO(1).")`` | ``'Returns:\n\n- `int`: a\n\nCost:  \nO(1).'``: a hard line break after the label |
| ``with_breaks("Example:\n```cove\nCost:\n```")`` | ``'Example:\n\n```cove\nCost:\n```'``: a line inside a fence is code, and keeps its text |

`docOf`, in `tests/project/test_vscode.sh`: a comment holding `Cost:` / `O(1).` and a fence with a `Cost:` line gives `'…Cost:  \nO(1).\n```cove\nCost:\n```'`.

The generator, in `tests/project/test_api_docs.sh`:

- The page of `top.cove` shows `Cost:  `, ending in two spaces, directly above `A return of 1.`.
- `one` without its `Cost:` section stops the generator with `lib/top.cove:<line>: one: no Cost: section`.

By hand, in VS Code:

- Hover on a call of `List::push` shows, after the `Returns:` list, the label `Cost:` on its own line, and "A compare with `capacity()`, …" on the line below it.
- Hover on `x.hash(0)` for an `int x` shows `Hash::hash`'s doc comment, after "From `Hash::hash`:", with its `Cost:` that names `word`.

---

## Verification

- `python3 -B -m doctest tools/docs/gen_api.py` passes: the cases of "Expected Behaviour".
- `bash -e tests/project/test_api_docs.sh`, run as `tests/run.sh` runs it, or the `project/test_api_docs.sh` line of `make test`, passes.
- `python3 tools/docs/gen_api.py --doc-format build/release/cove` prints nothing, on x86-64. CI's run on Arm checks the AArch64 files; locally, the `grep -c` counts of steps 3 and 4 do.
- The worklist over every module prints exactly the six entries steps 3 and 5 leave.
- For each group, `prose_check.py --before` over the two dumps prints nothing lost.
- `grep -rnE '^ *\* It costs' lib/std --include=*.cove` prints only lines that continue a `Cost:` paragraph with a later sentence. Read each one.
- `make api-docs` leaves `docs/api/` unchanged after step 6; `make docs` builds the site with `--strict`.
- `make test` passes, run only through the guarded wrapper, one heavy run at a time.
- Size: in `git diff -U0 main -- tools/docs/gen_api.py`, the added and changed lines outside docstrings and doctests number at most 20.
- Manual: hover in VS Code, as "Expected Behaviour" says. Open the API page of `std::list` in `make docs-serve` and check that `List::push`'s entry shows `Cost:` on its own line, its text directly below, between the `Returns:` list and the next entry.

---

## Documentation Impact

- `docs/conventions.md`: A function's doc comment (parts, example, table), the trait impl bullet, the example module `tally.cove`, and Libraries shipped with Cove, as step 1 says.
- `docs/std/README.md`: the doc-comment bullet of Rules for every module.
- `docs/api/`: regenerated by each of steps 2 to 5. Every function entry of std shows its `Cost:` paragraph.
- `ARCHITECTURE.md`: the `--doc-format` sentence of item 9.
- `.agents/ssot/`: the decision and plan choices, as step 1 says.
- `WRITING.md` mentions cost only for benchmark figures and the rationale's sections, and does not change. The root `CLAUDE.md`'s "a declaration's own facts and cost go in its doc comment" stays true. On branch `feature/claude-md-split`, not merged when this plan was written, the details of `make api-docs` and `make docs` move to `tools/CLAUDE.md`, and those of `make test` to `tests/CLAUDE.md`. Their text stays true under this plan, so neither file changes.
- The doc comments in user documents' examples, such as `docs/tour.md` and `docs/std/*.md`, are programs' functions, and get no `Cost:`.

---

## Potential Challenges

- **A wrong cost is worse than none.** Each new paragraph states only what the body and the functions it calls show. Where a cost depends on the C library, the kernel or a caller's function, the paragraph names that code and says that it decides.
- **Rewrapping loses words.** `prose_check.py --before` over the dumps catches a lost code span or number; read each group's word diff (`git diff --word-diff`) for lost words.
- **`c-name-doc-statement` changes the same function.** That plan may change `layout_faults`' item checks for C names. Whichever merges second keeps both changes; this plan's lines are the `COST` branch, the order line and the presence line.
- **Trailing spaces in `docs/api/`.** Each `Cost:` line of a generated page ends in two spaces, which `git diff --check` reports. Nothing in `make test` checks trailing spaces; leave them, and never strip them by hand, since `gen_api.py --check` would then find the pages stale.
- **`--doc-dump` headings of impl functions** spell the container as the index writes it, such as `void *::Hash`. Match the worklist's expected leftovers by those headings.
- **The `#ifdef` branches of `crc32.aarch64.cove`** are read one at a time even on Arm. The `grep -c` count checks both.

---

## Critical Files

- [docs/conventions.md:329](../docs/conventions.md#L329): Doc comments, the layout this plan extends.
- [docs/std/README.md:120](../docs/std/README.md#L120): Rules for every module, the doc-comment bullet.
- [tools/docs/gen_api.py:397](../tools/docs/gen_api.py#L397) and [:523](../tools/docs/gen_api.py#L523): `labelled_paragraphs` and `layout_faults`, the precedent for a labelled section and its check.
- [tests/project/test_api_docs.sh](../tests/project/test_api_docs.sh): the generator's fixture and its fault cases.
- [editors/vscode/index.js:667](../editors/vscode/index.js#L667) and [:700](../editors/vscode/index.js#L700): `docOf`, which gets the hard line break, and `docTextOf`, which joins an impl's text and its trait function's.
- [tools/docs/gen_api.py:345](../tools/docs/gen_api.py#L345): `with_breaks`, the API pages' Markdown fixes, which gets the same break.
- `tools/CLAUDE.md` and `tests/CLAUDE.md`, once `feature/claude-md-split` is merged: how `make api-docs`, `make docs` and `make test` run. Until then, the root `CLAUDE.md` holds the same text.
- `plans/implemented/std-doc-format-text.md`: the rewrite procedure, with `--doc-dump` and `prose_check.py --before`.
- [WRITING.md](../WRITING.md): the six rules for the new paragraphs.

---

## Non-Goals

- **`Cost:` on non-functions.** Types, fields, enumerators, constants and modules keep any cost as a sentence of their own, as `docs/std/README.md` says. Function-pointer typedefs and fields have no `Cost:`.
- **Programs' functions,** including the examples in `docs/` and the test programs in `tests/`: the check reads only `lib/`.
- **C names that std passes on.** Plans `libc-hover-docs` and `posix-hover-docs` write their text, `Cost:` included, after this plan.
- **Benchmarks.** A `Cost:` paragraph states operations and orders, not measured times. Measured figures stay in [How std compares](../docs/performance.md).

---

## Addendum: Inventory

Counted from `--doc-dump` of the x86-64 index on 2026-12-15, with simdutf available. A function counts as having a cost statement when a paragraph outside its sections holds "cost", "costs" or "O(".[^estimate]

| Group | Module | Functions | Costs to move | of them in a description | Costs to write | of them internal |
| --- | --- | --- | --- | --- | --- | --- |
| Containers | `std::list` | 67 | 61 | 3 | 6 | 5 |
| | `std::deque` | 21 | 19 | 2 | 2 | 2 |
| | `std::heap` | 22 | 19 | 10 | 3 | 3 |
| | `std::slice` | 11 | 6 | 0 | 5 | 5 |
| | `std::pool` | 9 | 9 | 0 | 0 | 0 |
| | `std::sort` | 43 | 19 | 4 | 24 | 23 |
| Tables | `std::map` | 37 | 14 | 2 | 23 | 11 |
| | `std::set` | 11 | 11 | 2 | 0 | 0 |
| | `std::ordered` | 52 | 19 | 1 | 33 | 26 |
| | `std::hash` | 31 | 6 | 0 | 25 | 23 |
| | `std::bitset` | 29 | 18 | 2 | 11 | 9 |
| Text | `std::string` | 79 | 48 | 4 | 31 | 20 |
| | `std::text` | 46 | 28 | 0 | 18 | 10 |
| | `std::fmt` | 65 | 21 | 0 | 44 | 44 |
| System | `std::io` | 34 | 8 | 0 | 26 | 5 |
| | `std::fs` | 2 | 0 | 0 | 2 | 0 |
| | `std::posix` | 3 | 0 | 0 | 3 | 0 |
| | `std::mem` | 32 | 21 | 2 | 11 | 10 |
| | `std::error` | 4 | 4 | 0 | 0 | 0 |
| | `std::ops` | 6 | 0 | 0 | 6 | 0 |
| | `std::test` | 24 | 8 | 0 | 16 | 8 |
| | `std::bench` | 9 | 1 | 0 | 8 | 4 |
| **Total** | | **637** | **340** | **32** | **297** | **208** |

Each module counts its submodules and its x86-64 target files. Not in the table:

- Trait impl functions: 25 without a doc comment, left as they are; 17 with one, of which 5 move a cost (`uint128_t`'s, `Str`'s and `String`'s `hash`, `BitSet`'s and `Handle`'s `equals`) and 6 get a new one (`int128_t`'s `hash`, `Reverse`'s `compare`, and `Str`'s and `String`'s `equals` and `compare`). The other 6 keep none.
- AArch64 target files: 12 functions, each a cost to write: 7 in `lib/std/map/group.aarch64.cove`, 2 in `lib/std/hash/crc32.aarch64.cove`, 3 in `lib/std/text/utf8/scan.aarch64.cove`.

So 345 costs move and 315 are written: 297 in the table, 6 for trait impl functions and 12 in AArch64 files.

The 32 costs in a description, by declaration line:

- `std::list`: `List::clear` [:543](../lib/std/list.cove#L543), `SmallList::clear` [:1009](../lib/std/list.cove#L1009), `SegmentedList::clear` [:1330](../lib/std/list.cove#L1330).
- `std::deque`: `make_contiguous` [:479](../lib/std/deque.cove#L479), `clear` [:508](../lib/std/deque.cove#L508).
- `std::heap`: `heapify_with` [:135](../lib/std/heap.cove#L135), `heapify` [:151](../lib/std/heap.cove#L151), `push_last_with` [:163](../lib/std/heap.cove#L163), `push_last` [:174](../lib/std/heap.cove#L174), `pop_to_last_with` [:186](../lib/std/heap.cove#L186), `pop_to_last` [:199](../lib/std/heap.cove#L199), `Heap::from_list` [:239](../lib/std/heap.cove#L239), `Heap::push` [:332](../lib/std/heap.cove#L332), `Heap::pop` [:351](../lib/std/heap.cove#L351), `Heap::clear` [:381](../lib/std/heap.cove#L381).
- `std::sort`: `heapsort` [:126](../lib/std/sort.cove#L126), `_insertion_sort` [:242](../lib/std/sort.cove#L242), `Slice::sort` [:1180](../lib/std/sort.cove#L1180), `Slice::heapsort` [:1286](../lib/std/sort.cove#L1286).
- `std::map`: `Map::clear` [:589](../lib/std/map.cove#L589), `Map::free` [:598](../lib/std/map.cove#L598).
- `std::set`: `Set::clear` [:184](../lib/std/set.cove#L184), `Set::free` [:193](../lib/std/set.cove#L193).
- `std::ordered`: `OrderedMap::free` [:1026](../lib/std/ordered.cove#L1026).
- `std::bitset`: `BitSet::clear` [:403](../lib/std/bitset.cove#L403), `BitSet::free` [:413](../lib/std/bitset.cove#L413).
- `std::string`: `String::clear` [:726](../lib/std/string.cove#L726), `String::free` [:734](../lib/std/string.cove#L734), `Builder::clear` [:1198](../lib/std/string.cove#L1198), `Builder::free` [:1207](../lib/std/string.cove#L1207).
- `std::mem`: `Arena::release` [lib/std/mem/arena.cove:118](../lib/std/mem/arena.cove#L118), `ArenaList::finish` [lib/std/mem/arena.cove:519](../lib/std/mem/arena.cove#L519).

---

## Notes

[^estimate]: The counts come from a script over `gen_api.py --doc-dump` of every module, with the declaration's line
    and whether it is `static` or named with `_` read from the index. It counts a cost statement by the words "cost",
    "costs" and "O(", so a function whose cost is stated in other words, such as "in constant time", counts as one to
    write; the worklist then shows it as already done once its sentence moves. The line estimate: a moved statement
    averages 1.25 lines, so a move changes about 2.5 lines with its label, more for a cost in a description; a new
    section adds about 3.3 lines with its blank line and label.

[^impl-cost]: Hover shows the trait function's doc comment, `Cost:` included, right after the impl's own, so the
    reader sees the trait's statement wherever the impl states none. Requiring `Cost:` in every impl doc comment would
    repeat the trait's text in the five `Show` impls with a doc comment, which each cost one `snprintf` as
    `Show::show_value`'s `Cost:` says, and in `void *`'s `hash`.

[^program]: The conventions page asks a program to document every function, but a field only when its name and type
    do not say what it holds. A program's cost section follows the same measure. The user's decision covers `lib/std`;
    the program rule is this plan's choice.

[^render]: Markdown has three hard line breaks. Two trailing spaces work in both renderers. A backslash at the line's
    end is CommonMark's, which VS Code's renderer reads and Python-Markdown does not. An HTML `<br>` is shown as text
    in hover, whose `MarkdownString` does not allow HTML. An empty line after the label would also put it on its own
    line, but as a paragraph apart from its text, with a paragraph's space between them; the user chose the label
    directly above its text. The break goes in the renderers, not the source, so doc comments keep no trailing spaces
    and the layout check reads `Cost:` alone on its line.

[^groups]: The four std-doc-format plans (`plans/implemented/std-doc-format-text.md`, `-containers.md`, `-tables.md`,
    `-system.md`) rewrote every function doc comment of std into the layout on 2026-12-12, in these groups. Their
    procedure, a `--doc-dump` before and after and `prose_check.py --before` between them, keeps every fact of a
    rewritten comment.

---

## Implementation Notes

- **How the rewrite was done.** A one-off script (not committed) moved each function's lone paragraph starting "It costs" into a `Cost:` section, 285 of them, dropping "It costs" and capitalizing, placed after the last section, or in place when the comment has no section. Eight workers then wrote the other sections and moved the remaining statements, one per group of files. Over all of std, `prose_check.py --before` of the dumps from before and after keeps every heading, code span, link and number; the worklist prints exactly the six entries steps 3 and 5 leave; the AArch64 files have 7, 2 and 3 `Cost:` lines, and `layout_faults` run on their comments by hand finds nothing.
- **Statements beyond the inventory.** The inventory counted cost statements by the words "cost", "costs" and "O(". The workers also moved statements of cost in other words into `Cost:`, as the plan's footnote expects: "in constant time", "one pass", step widths and the kernels chosen by the flags or the processor (`utf8::validate`, `utf8::count`, `Str::find`, `Str::rfind`, `Str::find_any`, the x86-64 search and scan kernels), `copy_str`'s copy, `reset`'s store, and the seven "A pass costs …" notes of `std::test`. Notes that say how a function works, or why, stay notes.
- **Facts corrected while moving (pending user review).** The plan says a move never changes the facts. Four moved statements were inexact against the code, and were made exact, since a wrong cost is worse than none: a candidate of `Str::find` costs "a byte compare, then a `memcmp` when that byte matches", not "a word compare"; `Str::find_any`'s `pcmpestri` path runs for 4 to 31 bytes of text, not for every text below 32 bytes, and from 16 bytes only with 4 or more bytes of set; the x86-64 `find_any` states its 16-byte limit on the set; `Map::reserve` and `Set::reserve` cost "an add and a compare", not "a compare", since `capacity()` adds. Question: keep these corrections, or restore the old wording and fix the facts in a plan of their own? Chose to keep them, because the section's purpose is an exact cost. Two new statements of `std::sort` say "one comparison with `ancestor` when it is not null", as the code tests.
- **Code budget.** `gen_api.py` adds or changes 26 lines outside docstrings and doctests, against at most 20: the plan's own code moves the three item lines under a separate `if label in SECTIONS:`, which counts them as changed, and the plan's `faults.append(f"… {({'Example:': 'fence', COST: 'text'}).get(label, 'list')}")` line is 128 columns, so its lookup became a line of its own, `what = …`, within the 120 the style asks. `index.js` adds 2 code lines and 2 doc-comment lines.
- **The `Cost:` check of `test_api_docs.sh`** sits right after the struct, union and enum member checks, and the comment above the layout-fault cases names both missing sections.
- **simdutf.** The worktree's `build/simdutf` links the main tree's build, with its install stamp, so `make test` runs `api-docs`, `api/examples` and `simdutf` instead of skipping them.
- **Pinned line numbers.** `tests/project/test_asserts.sh` and `tests/project/test_std_list.sh` name the line of `List::at`'s and `SmallList::at`'s `assert` in `lib/std/list.cove`, which the longer doc comments move (247 to 262, 702 to 744). The plan's file table did not list them; they change in the containers commit, as the std-doc-format-containers plan changed them with its rewrite.
- **Audit round 1: internal names in public `Cost:` paragraphs.** The fix restores the rule that a public declaration's doc comment names no internal name, one that is `static` or starts with `_` (`docs/conventions.md`, Examples and Markdown; `.agents/ssot/std-internal-names.md`). Its readers are hover and the API pages, where such a name can be neither linked nor looked up. About 25 new paragraphs had named an internal step (`_sift_down`, `record`, `kernel_kind`, `fold_512`, `lane_bits`, `_high_bits`, `_blocks`, `VARIANTS_MAX * SAMPLES` and others); each now states that step's cost in words, from the internal function's own `Cost:`, such as "the choice of a kernel, nothing where the flags decide, else a few loads and tests". A scan of every public function's `Cost:` code spans against std's `static` and `_` names (a one-off script, not committed) finds none left. Nothing checks the rule automatically; a `--doc-format` fault for a code span in a public comment that resolves to an internal declaration would, in about 5 lines (pending user review: add that check, in this plan or another? Chose not to here, since it is outside the plan and the budget). The paragraph of `docs/conventions.md` that the plan's step 1 rewords is wrapped at 120 columns again.
- **Audit round 2: a dropped condition, and facts the round-1 rewrite left out.** The fix restores the rule that a `Cost:` paragraph rewritten in words keeps every fact of the internal function it described. `valid_prefix` of `scan.x86_64.cove` again says that no blocks are validated there when neither the flags enable SSSE3 nor, without `COVE_STD_NO_RUNTIME_SIMD`, the processor runs it, as `count` beside it states the condition; `count` keeps its 32-byte steps, masked last register and lane sums; `heapify_with` and `pop_to_last_with` keep the sift-down's final store; `run` says its results-file write happens under cove's runner, as `skip` and `expect_abort` do; `bench::start` and `compare` say the zeroes hold room for two variants; portable `find_any` reads "O(`len`)" beside its parameter `n`. Readers: hover and the API pages; only doc comments change.
- **After audit round 3.** The third round found no BLOCKING item, so the audit ended there, at its cap, without a final full round. Two of its advisories said that a cost was still inexact, and were fixed since a wrong cost is worse than none: `count` of `scan.x86_64.cove` chooses its kernel only from 32 bytes, and the sift-down's extra compare happens only where the element stops below where it started. Both are doc-comment wordings with the same line count; `gen_api.py --check`, `--doc-format`, the doctests and `style_check.py` pass after them, and the guarded `make test` of the tip before them passed in full (618 passed, none skipped).
- **Manual checks of Verification.** Hover in VS Code and `make docs-serve` were not run here: this run has no editor or browser. The tests cover what they would show: `docOf` gives `Cost:  ` above its text (test_vscode.sh), and the API page of `top.cove` holds `Cost:  ` directly above `A return of 1.` (test_api_docs.sh); `docs/api/std/list.md` shows `List::push`'s `Cost:  ` line between its `Returns:` list and the next entry. The hover check stays for the user.
