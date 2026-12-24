# Index Lines for Calls No Name Spells — Implementation Plan

## Overview

The checker makes calls that no name in the source spells: `f(s)` with a `String s` for a `Str` parameter becomes `f(s.as_str())`, `m.get(name)` on a `Map<String, V>` becomes `m.get(name.key())`, a `String` operand of `==` becomes its view, `s[i]` on a slice becomes `s.at(i)[0]`, `x[a:b]` becomes `x.slice(a, b)`, and `a == b`, `a < b`, `a + b` on a struct with an impl of a `std::ops` trait call that impl's `equals`, `compare` or `add`. The index records a call only where a name is written ([src/sema/index.cpp:2306](src/sema/index.cpp#L2306), `record` skips a name `spells` does not find), so `cove query callers` and `callees` and the editor's call hierarchy miss all of these. This is the known gap of [.agents/ssot/agent-queries.md:42](.agents/ssot/agent-queries.md#L42); the user decided on 2026-12-23 (plan `str-argument-conversion`) that a later plan gives such calls index lines. This is that plan.

`cove check --index` gets one new line kind, `made`: a call the checker makes where no name is written, at the token that stands for it (the operator, the subscript's `[` or the call's `(`), to the function it calls, with that function's name. `cove query callers` and `callees` (`src/sema/query.cpp`) and the call hierarchy (`editors/vscode/index.js`, `navigation.js`) read it. Nothing else does, so rename, Find All References, `cove query refs`, highlights, hover, go to definition, semantic colours and Change Signature never act on a place where the name is not written. `s[i]`'s `at` and `x[a:b]`'s `slice`, which today are `use` records at the `[`, become `made` lines too.

**Budget (hard), in `src/`: at most 70 added code lines and a net of at most +50; at most 110 added lines and a net of at most +85 with comments and blank lines. In `editors/vscode/`: at most 25 added code lines and a net of at most +18. In `tools/cove_mcp.py`: a net of at most +2 lines. A changed line counts as one added and one removed, as the `## Verification` formulas measure.** About 58 added and 16 removed code lines are planned in `src/`.[^budget] If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

### Rules this plan changes

1. **"The index records a call only where its name is written."** `Indexer::record` ([src/sema/index.cpp:2306](src/sema/index.cpp#L2306)) drops a record whose name `spells` ([:2294](src/sema/index.cpp#L2294)) does not find at its place. Four readers take calls from the index: `Querier::callers` ([src/sema/query.cpp:945](src/sema/query.cpp#L945)), `Querier::callees` ([:1021](src/sema/query.cpp#L1021)), and the call hierarchy's `incoming` ([editors/vscode/navigation.js:244](editors/vscode/navigation.js#L244)) and `outgoing` ([:308](editors/vscode/navigation.js#L308)). Each reads the new line kind through one parse ([src/sema/query.cpp:175](src/sema/query.cpp#L175), [editors/vscode/index.js:517](editors/vscode/index.js#L517)); none derives which calls are made.
2. **"`s[i]`'s `at` is a `use` record at its `[`."** `Indexer::callee` records a method whose member name is not spelled under the name `[` ([src/sema/index.cpp:2077](src/sema/index.cpp#L2077) to 2081). That record is removed: every made call, `s[i]` and `x[a:b]` included, gets a `made` line instead.[^bracket]

The other readers of records (refs, rename, highlights, hover, definition, semantic colours, Change Signature, completion, `tools/docs/gen_api.py`) keep reading names as written and need no change.

### A line kind of its own, beside the records

A made call is a `made` line, nine fields, in the index's sorted section, not a 12-field record.[^not-record] The precedent is the `designates` line ([src/sema/index.cpp:1710](src/sema/index.cpp#L1710), read at [src/sema/query.cpp:216](src/sema/query.cpp#L216) and [editors/vscode/navigation.js:229](editors/vscode/navigation.js#L229)): a fact about calls that `callers`, `callees` and the call hierarchy follow, while Find All References and `cove query refs` list the uses of each name as written.

```text
made|source/main.cove|63|15|2|source/main.cove|12|10|equals
```

The fields: `made`, the place of the token that stands for the call, the token's length in bytes, the place of the called function's declaration, and the function's name. Several calls can share a place: `*name == "x"` makes `String`'s `as_str` and `Str`'s `equals` at one `==`, each a line. Two calls of one function at one place are one line, as the sorted section keeps each line once.

### One rule in the indexer: a callee the checker made, or an operator it bound

A call has a `made` line where the checker wrote the callee: a `Call` whose callee is a `Member` marked `Expr::made` (every view, `s[i]` and `x[a:b]`, all from `made_expr`, [src/sema/check_expr.cpp:2199](src/sema/check_expr.cpp#L2199)), or a `Binary` with `Expr::bound_trait` set, which `Checker::record_operator` ([src/sema/check_impl.cpp:897](src/sema/check_impl.cpp#L897)) sets on every operator of `std::ops` with a struct operand or on two `T`. A `Call` whose callee is not made keeps its `use` record.

The function called comes from what the checker recorded, by one helper, `Indexer::called_target(function, trait, name)`: the function when there is one, else the declaration of the trait's function `name`, as a bound's method call is recorded today. For a `Call` it is `Expr::method` or `Expr::bound_trait`. For an operator it is `trait_function(_program.impls, receiver_type, *bound_trait, method)`, `method` from `find_operator(op)`, as unused imports ([src/sema/unused_imports.cpp:597](src/sema/unused_imports.cpp#L597) to 603) and `warn_unused_operator` ([src/sema/check.cpp:569](src/sema/check.cpp#L569)) already ask; on a `T` it is null, so the line goes to the trait's function.[^operator-method]

| Source | Node the checker leaves | `made` line at | Calls |
|---|---|---|---|
| `count(*name)`, `count(Str)` | `Call` with made `Member` `as_str` | the call's `(` | `String::AsStr::as_str` |
| `*name == "x"` | `Binary` `==`, its left operand a made `as_str` call | the `==`, twice | `String::AsStr::as_str`, `Str::Eq::equals` |
| `m.get(*name)` on `Map<String, int>` | made `Member` `key` | the call's `(` | `String::Key::key` |
| `m.get(*k)` with `K: ops::Key<Str>` | made `Member` `key`, `bound_trait` `Key` | the call's `(` | `ops::Key::key`, the trait's |
| `s[0]`, `s[1:2]`, `s[1:]` | made `Member` `at`, `slice`, `slice_from` | the `[` | `Slice::at`, `Slice::slice`, `Slice::slice_from` |
| `x + x`, `x < y` on `Money` | `Binary` with `bound_trait` | the operator | `Money::Add::add`, `Money::Ord::compare` |
| `*a == *b` with `T: ops::Eq` | `Binary` with `bound_trait`, receiver `T` | the `==` | `ops::Eq::equals`, the trait's |

### The answers say that no name is written

`cove query` reads a `made` line as a use with the access `made`. `callers` and `callees` treat it as a call and word it `calls on line 63 where no name is written (an operator, a subscript or a conversion)`, on a line of its own beside the spelled calls of the same caller or callee, so a reader who opens line 63 knows not to look for the name. A made call of a trait's function from a generic function keeps the existing wording, `calls through trait 'Eq' on line 38, which may call another impl`. The call hierarchy gives such a call the detail `calls where no name is written: an operator, a subscript or a conversion`, as it gives `UNFOLLOWED`'s texts. The answers list the spelled uses first, then the made calls, by place.[^order]

---

## Internal Structure

`Indexer` (`src/sema/index.cpp`), new members:

```cpp
/**
 * The target of a call of `function`, else of `trait`'s function `name`, as a bound's call or an operator on a `T`
 * calls it (spec 8.7, 8.8); NO_TARGET for neither.
 */
std::string called_target(const Symbol *function, const Symbol *trait, const std::string &name) const;

/**
 * Keep a `made` line for a call the checker makes where no name is written (spec 7.7, 7.14, 8.8): at `at`, the token
 * that stands for it, the operator, the subscript's `[` or the call's `(`, with that token's length, to `to`, the
 * function's declaration, named `name`. None for NO_TARGET or a place outside the module's file.
 */
void made_line(const Loc &at, const std::string &to, const std::string &name);

/** The `made` line of an operator of std::ops that calls its impl's function, or on a `T` its trait's (spec 8.8). */
void operator_call(const Expr &op);
```

`made_line` finds the token by its offset in `_module->tokens` with `std::ranges::lower_bound`, as `declared_uses` does ([src/sema/resolve.cpp:1676](src/sema/resolve.cpp#L1676)), and pushes `"made\t" + target_of(at) + '\t' + <token length> + '\t' + to + '\t' + name + '\n'` onto `_sorted`.

`Indexer::callee`'s first two branches become one:

```cpp
if (function.kind == ExprKind::Member && (call.method != nullptr || bound != nullptr)) {
    std::string to = called_target(call.method, call.bound_trait, function.member.name);

    if (function.made) {
        made_line(function.member.loc, to, function.member.name);  // a view, `s[i]` or `x[a:b]` (spec 7.7, 7.14)
    } else {
        record("use", function.member, "method", to, described(function.sem));
    }
} else if (function.kind == ExprKind::Name && call.method != nullptr) {
```

`Querier` (`src/sema/query.cpp`): `Index::made`, a `std::vector<Record>` of the `made` lines, each `Record{"use", place, length, "method", target, "", "made"}`, sorted by place, then target, once parsing ends; and

```cpp
/** The records, then the calls made where no name is written (`made` lines), which callers and callees read. */
std::vector<const Record *> with_made() const;
```

---

## Ordered Implementation Steps

1. **Tests first** (they fail until step 5). Each test writes the fixture of `## Expected Behaviour`.
    - `tests/project/test_index.sh`: a new block at the end, before any cleanup, with the fixture as `made/made.cove`. It checks that `cove check --index made.cove`, run in `made/`, prints exactly the twelve `made` lines of the grid's first column, compared after `tr '\t' '|'` and `sort`, with each target in a `std/` file rewritten by `sed -E 's#\|[^|]*/std/([a-z_/]+)\.cove\|[0-9]+\|[0-9]+\|#|std/\1|#'`; and that no `use` line starts `use|made.cove|56|13|` (the `[` of `s[0]`).
    - `tests/project/test_query.sh`: a new block before the cove-mcp part, writing `made.cove` beside the others. It runs the grid's `callers` and `callees` rows as one table: a bash array of `subject|kind|expected` rows, each run as `q <kind> <subject> made.cove`, kept to its lines that start with `made.cove:` or two blanks, std's places rewritten by `sed -E 's#[^ ]*/std/([a-z_/]+)\.cove:[0-9]+:[0-9]+#std/\1#'`, and compared with `prints`. It also checks that `q refs Money::Eq::equals made.cove` holds `made.cove:63:35` and neither `:63:15` nor `:38:15`.
    - `tests/project/test_vscode.sh`: a new block after the call hierarchy checks (after line 2125), with the fixture as `${madeDir}/source/main.cove` and a `cove.project`, its `cove check --index` fed to `navStore.update`, as the `nav` project is ([tests/project/test_vscode.sh:1960](tests/project/test_vscode.sh#L1960) to 1981). It checks the grid's editor columns: incoming calls of `equals`, `add` and `compare` at their declarations; outgoing calls of `strings`, `slices`, `money`, `has` and `same`, mapped to `name [line:col, …]`; hover and definition at 63:15, 61:17, 56:13, 42:21 and 43:20 give `null`; Find All References at 12:10 gives 63:35 and not 63:15 or 38:15; and `renameEdits` (rename.js) for the record `recordAt` finds at 12:10 gives 12:10 and 63:35 only.
    - Check: `make PROFILE=release && make test ONLY='project/test_index project/test_query project/test_vscode'` fails on the new blocks only.

2. **`src/sema/index.cpp`: `called_target`, `made_line`, `operator_call`.** Add the three members of `## Internal Structure` beside `macrocall_line` ([src/sema/index.cpp:2105](src/sema/index.cpp#L2105)). `operator_call` reads `std::string method(find_operator(op.op)->method)`, then `trait_function(_program.impls, op.receiver_type, *op.bound_trait, method)`, and calls `made_line(op.loc, called_target(function, op.bound_trait, method), method)`. `called_target` calls `find_trait_function(*trait->trait_def, name)` only when `function` is null and `trait` is not.
    - Check: `make PROFILE=release` builds.

3. **`src/sema/index.cpp`: `callee` and `uses`.** Replace `callee`'s first two branches ([src/sema/index.cpp:2077](src/sema/index.cpp#L2077) to 2085) by the block of `## Internal Structure`, deleting `Ident bracket` and its comment, and update `callee`'s doc comment: a made callee has a `made` line, any other a `use` record. In `uses()`'s loop over expressions ([:1756](src/sema/index.cpp#L1756)), add `else if (expr.kind == ExprKind::Binary && expr.bound_trait != nullptr) { operator_call(expr); }` after the `Member` branch.
    - Check: `grep -n 'bracket' src/sema/index.cpp` finds nothing; the step 1 check of `test_index.sh` passes.

4. **`src/sema/query.cpp`.**
    - `FIELDS` ([:45](src/sema/query.cpp#L45)): add `{"made", 9}`, and add the `made` line to the doc comment above it ("a `made`'s nine, a call no name spells").
    - `Index` ([:95](src/sema/query.cpp#L95)): add `std::vector<Record> made;` after `designates`, commented "a call the checker makes where no name is written, a use with the access `made`, by place (`made` lines)".
    - `parse_index`: an `else if (head == "made")` branch after `designates` that pushes `Record{"use", place_of(f, 1), 0, "method", place_of(f, 5), "", "made"}` with its length from `f[4]`; it does not enter `index.at`, so `record`, `record_at` and every other reader never see it. Before `return index;` ([:246](src/sema/query.cpp#L246)), sort `index.made` by `std::tie(r.at, r.target)`.
    - `use_text` ([:295](src/sema/query.cpp#L295)): `access == "made"` returns `"calls on " + line_list(lines) + " where no name is written (an operator, a subscript or a conversion)"`; update its doc comment.
    - `with_made()` as in `## Internal Structure`, beside `called`.
    - `callers`: loop `for (const Record *each : with_made())` with `*each` where `each` was; `as_function` and `through` treat `r.access == "made"` as `"call"`. Update its doc comment: a call no name spells counts as a call, on a line of its own.
    - `callees`: loop the same way; the filter keeps `r.access == "made"` as it keeps `"call"`; the printing needs no change, as an access other than `call` already prints `head + use_text(…)`. Update its doc comment.
    - Check: the step 1 checks of `test_query.sh` pass.

5. **`editors/vscode/index.js` and `navigation.js`.**
    - index.js `FIELDS` ([:27](editors/vscode/index.js#L27)): add `made: 9`. `entryFor` ([:530](editors/vscode/index.js#L530)): each file's entry gets `made: []`. `lines`: a `made` handler that pushes `{ role: 'use', line, start, end, kind: 'method', target: placeAt(f, 5), name: f[8], access: 'call', made: true }` onto its file's `made`, its columns converted as the records' are ([:647](editors/vscode/index.js#L647)). Add to `parseIndex`'s doc comment: each file's `made`, the calls the checker makes where no name is written, which only the call hierarchy reads.
    - index.js `recordsOf` ([:276](editors/vscode/index.js#L276)): a third option, `made = false`, which reads `entry.made` in place of `entry.records`; update its doc comment.
    - navigation.js: a constant `MADE = 'calls where no name is written: an operator, a subscript or a conversion'` after `UNFOLLOWED`. `incoming`: add `...recordsOf(item.index, item.target, now, { narrow: true, made: true })` to the list it walks, and `how` becomes `MADE` for a `record.made` that is not `viaTrait`. `outgoing`: `records` adds the body file's `made` entries after its records; for an `r.made`, `shown` is `[undefined, MADE]` and `grouped`'s `how` is `'made'`. Update the doc comments of `incoming` and `outgoing`.
    - Check: the step 1 block of `test_vscode.sh` passes.

6. **`tools/cove_mcp.py`**: in `KINDS`' `callers` text, after "from both the program and its tests,", add "the calls an operator, a subscript or a conversion makes where no name is written included,"; in `callees`', after "with their signatures,", add "those an operator, a subscript or a conversion makes where no name is written included,".

7. **Documentation**, as `## Documentation Impact` lists.
    - Check: `make docs` passes; `python3 tools/docs/prose_check.py docs/build/editor-index.md` shows no new longest paragraph.

8. **Targeted checks, then one full run.** `make PROFILE=release`, `make`, `make lint`, then `make test ONLY='project/test_index project/test_query project/test_vscode project/test_impl_grid project/test_slice_scope project/test_extract api-docs api/examples tools site'`, then one `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/index.cpp` |
| Modify | `src/sema/query.cpp` |
| Modify | `editors/vscode/index.js` |
| Modify | `editors/vscode/navigation.js` |
| Modify | `tools/cove_mcp.py` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_query.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md` |
| Modify | `docs/build/queries.md` |
| Modify | `docs/editors/checking-and-navigation.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/agent-queries.md` |
| Modify | `.agents/ssot/editor-index.md` |
| Modify | `.agents/ssot/strings.md` |

---

## Expected Behaviour

The fixture, the same in the three tests (`made.cove` in `test_index.sh` and `test_query.sh`, `source/main.cove` in `test_vscode.sh`, whose places below read `main` for `made.cove`). Line numbers in the grid are this file's:

```cove
import std::string { Str, String };
import std::map { Map };
import std::slice { Slice };
import std::ops;
import std::hash;

struct Money {
    int cents;
}

impl ops::Eq for Money {
    bool equals(const Money *other) const {
        return self.cents == other.cents;
    }
}

impl ops::Ord for Money {
    int compare(const Money *other) const {
        return self.cents - other.cents;
    }
}

impl ops::Add for Money {
    Money add(const Money *other) const {
        return (Money){ self.cents + other.cents };
    }
}

size_t count(Str s) {
    return s.len;
}

bool has<K: hash::Hash + ops::Eq + ops::Key<Str>>(const Map<K, int> *m, const K *k) {
    return m.get(*k) != nullptr;
}

int same<T: ops::Eq>(const T *a, const T *b) {
    return *a == *b;
}

int strings(const String *name) {
    size_t n = count(*name);
    int eq = *name == "x";
    Map<String, int> m = {};
    const int *got = m.get(*name);

    return (int)n + eq + (got != nullptr) + has(&m, name);
}

int slices() {
    int a[3] = { 1, 2, 3 };
    Slice<int> s = a;
    Slice<int> part = s[1:2];
    Slice<int> rest = s[1:];

    return s[0] + (int)part.len + (int)rest.len;
}

int money() {
    Money x = { 1 };
    Money y = x + x;

    return (x == y) + (x < y) + x.equals(&y) + same(&x, &y);
}

int main() {
    String name = {};

    return strings(&name) + slices() + money();
}
```

`made.cove` checks without errors or warnings today (checked on the base commit).

**The grid.** One row per kind of made call, one column per reader. `W` stands for `where no name is written (an operator, a subscript or a conversion)` in the query answers, `M` for the call hierarchy's detail `calls where no name is written: an operator, a subscript or a conversion`. All cells are unit-testable (shell or node), none needs manual checking.

| Kind | `made` line (`test_index.sh`) | `callers` (`test_query.sh`) | `callees` of the caller (`test_query.sh`) | Call hierarchy (`test_vscode.sh`) |
|---|---|---|---|---|
| K1 argument view | `made\|made.cove\|42\|21\|1\|std/string\|as_str` | `String::AsStr::as_str`: `made.cove:41:5: function strings: calls on lines 42, 43 W` | `strings`: `  std/string: method String::AsStr::as_str: calls on lines 42, 43 W` | outgoing of `strings` holds `as_str [42:21, 43:20]` |
| K2 comparison view | `made\|made.cove\|43\|20\|2\|std/string\|as_str` and `…\|43\|20\|2\|std/string\|equals` | `Str::Eq::equals`: `made.cove:37:5: function same: calls through trait 'Eq' on line 38, which may call another impl`, then `made.cove:41:5: function strings: calls on line 43 W` | `strings`: `  std/string: method Str::Eq::equals: calls on line 43 W` | outgoing of `strings` holds `equals [43:20]` |
| K3 key view | `made\|made.cove\|45\|27\|1\|std/string\|key` | `String::Key::key`: `made.cove:33:6: function has: calls through trait 'Key' on line 34, which may call another impl`, then `made.cove:41:5: function strings: calls on line 45 W` | `strings`: `  std/string: method String::Key::key: calls on line 45 W` | outgoing of `strings` holds `key [45:27]` |
| K4 key view on a `K` | `made\|made.cove\|34\|17\|1\|std/ops\|key` | (K3's first line) | `has`: `  std/ops: method Key::key: calls on line 34 W` | outgoing of `has` is `get [34:14]`, `key [34:17]` |
| K5 `s[i]` | `made\|made.cove\|56\|13\|1\|std/slice\|at` | `Slice::at`: `made.cove:50:5: function slices: calls on line 56 W` | `slices`: `  std/slice: method Slice::at: calls on line 56 W` | outgoing of `slices` holds `at [56:13]` |
| K6 `x[a:b]`, `x[a:]` | `…\|53\|24\|1\|std/slice\|slice`, `…\|54\|24\|1\|std/slice\|slice_from` | `Slice::slice`: `… slices: calls on line 53 W`; `Slice::slice_from`: `… slices: calls on line 54 W` | `slices`: `slice` on line 53, `slice_from` on line 54, each `W` | outgoing of `slices` holds `slice [53:24]`, `slice_from [54:24]` |
| K7 struct operator | `…\|61\|17\|1\|made.cove\|24\|11\|add`, `…\|63\|15\|2\|made.cove\|12\|10\|equals`, `…\|63\|26\|1\|made.cove\|18\|9\|compare` | `Money::Add::add`: `made.cove:59:5: function money: calls on line 61 W`; `Money::Ord::compare`: `… money: calls on line 63 W`; `Money::Eq::equals`: `made.cove:59:5: function money: calls on line 63`, then `made.cove:37:5: function same: calls through trait 'Eq' on line 38, which may call another impl`, then `made.cove:59:5: function money: calls on line 63 W` | `money`: after its spelled `equals` and `same` lines, `  made.cove:24:11: method Money::Add::add: calls on line 61 W`, `  made.cove:12:10: method Money::Eq::equals: calls on line 63 W`, `  made.cove:18:9: method Money::Ord::compare: calls on line 63 W` | incoming of `add` (main 24:11): `money main 59:5 [main 61:17]`, detail `M`; of `compare` (18:9): `money main 59:5 [main 63:26]`; of `equals` (12:10): `money main 59:5 [main 63:15]` detail `M`, `money main 59:5 [main 63:35]`, `same main 37:5 [main 38:15]` detail `calls through trait 'Eq', which may call another impl` |
| K8 operator on a `T` | `made\|made.cove\|38\|15\|2\|std/ops\|equals` | (K7's `same` line) | `same`: `  std/ops: method Eq::equals: calls on line 38 W` | outgoing of `same` is `equals [38:15]` |

In the `made` column, `std/<file>` stands for a target in std, whose line and column the test does not fix; the full line is `made|made.cove|<line>|<col>|<length>|<file>|<line>|<col>|<name>`. `callers` rows show only their `made.cove:` lines, since std's own functions call `as_str`, `equals` and `key` too.

**No reader of names acts on a made call's place** (`test_vscode.sh`, `test_query.sh`, `test_index.sh`):

| Place | Index | Hover, definition | References, rename | `cove query refs` |
|---|---|---|---|---|
| 56:13, the `[` of `s[0]` | no `use` line (today: `use` to `Slice::at`) | `null` | — | — |
| 63:15, the `==` of `x == y` | `made` line only | `null` | not among `equals`' (12:10) places: references give 63:35, `renameEdits` gives 12:10 and 63:35 | `refs Money::Eq::equals` lists 63:35 only |
| 42:21, the `(` of `count(*name)` | `made` line only | `null` | — | — |

`prepareCallHierarchy` at 63:15 gives `null`, as at any place without a record.

---

## Verification

- Test first: step 1's new blocks fail before step 3 and pass after step 5.
- `make`, `make PROFILE=release` and `make lint` pass.
- `grep -n 'bracket' src/sema/index.cpp` finds nothing; `grep -c '"made"' src/sema/query.cpp` is at least 3; `grep -n "made: 9" editors/vscode/index.js` finds one line.
- The targeted checks of step 8 and one full `make test` pass. `make test-checked` is left to the stack's tip, once, after the restack (this plan changes `src/`).
- Index size: on `tests/std`, `build/release/cove check --index | grep -c '^made'` is printed in the implementation notes; `cove check --index` there takes no measurably longer than on the base (three runs each, medians).
- Size, with `<base>` the commit the branch starts from:
    - added code: `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 70;
    - removed code: `git diff <base> -- src/ | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)'`, subtracted from the added code, gives at most 50;
    - all lines: `git diff <base> -- src/ | grep -c '^+[^+]'` prints at most 110, and `git diff --shortstat <base> -- src/` shows at most 85 more insertions than deletions;
    - `editors/vscode/`: the added-code formula with `-- editors/vscode/` and `//` comments excluded prints at most 25, and the net at most 18;
    - `tools/cove_mcp.py`: `git diff --shortstat <base> -- tools/cove_mcp.py` shows at most 2 more insertions than deletions.

---

## Documentation Impact

No language rule changes: the spec, tour, rationale, `docs/from-c.md`, the README and `docs/std/` stay. No `lib/` change, so no `make api-docs`. Write every change by `WRITING.md`.

- **`docs/build/editor-index.md`**: in the list of sorted lines (line 90), add `made` after `macrocall`. After the `macrocall` paragraph, add a `made` paragraph: "A `made` line, nine fields, gives a call that Cove makes where no name is written: `made`, the place of the token that stands for it and its length in bytes, the place of the called function's declaration, and the function's name. Cove makes such a call for an operator of `std::ops` on a struct or on a type parameter ([spec 8.8](../spec/8-generics.md#88-operator-traits)), which calls its impl's function, or on a type parameter its trait's; for `s[i]` and `x[a:b]` on a slice ([spec 7.14](../spec/7-14-arrays-as-slices.md)), which call `at`, `slice` or `slice_from`, at the `[`; and for a string type's view ([spec 7.7](../spec/7-7-string-literals-as-str.md)) and a lookup's key form ([spec 8.8](../spec/8-generics.md#88-operator-traits)), which call `as_str` or `key`, at the operator of a comparison or the `(` of the call whose argument converts. Several calls can share a place, each a line. `cove query callers` and `callees` and the call hierarchy count it as a call; Find All References, rename, hover and `cove query refs` do not, as no name is written there." Follow it with a `text` block holding the fixture's `x == y` line, `made|source/main.cove|63|15|2|source/main.cove|12|10|equals`, and one sentence naming the source line. `make docs` checks the links.
- **`docs/build/queries.md`**: in the `callers` row (line 39), after "of its calls through a trait,", add "of the calls Cove makes where no name is written, an operator of `std::ops`, a slice's `s[i]` or `x[a:b]`, a string type's view or a lookup's key form, worded `calls on line 63 where no name is written (an operator, a subscript or a conversion)`,"; in the `callees` row (line 40), after "the functions and methods its body calls,", add "those Cove calls where no name is written included, as `callers` words them,". Neither lists them under `refs`, which lists names as written; say so in one sentence after the table.
- **`docs/editors/checking-and-navigation.md`**: in the call hierarchy row (line 34), after the object-like macro clause, add "and the calls Cove makes where no name is written, an operator of `std::ops`, a slice's `s[i]` or `x[a:b]` and a string type's view or a lookup's key form, each with the detail `calls where no name is written: an operator, a subscript or a conversion`".
- **`ARCHITECTURE.md`**, item 7: in the list of index lines, after `macrocall (…)`, add `made` (`Indexer::made_line`, from `callee` for a call whose callee `Member` the checker made, `Expr::made`, and from `operator_call` for a `Binary` with `Expr::bound_trait`, its function from `trait_function`, each to `called_target`, at the token that stands for the call, found in `Module::tokens`, with the function's name); delete the clause "at the `[` of a rewritten `s[i]`, whose member name `at` is not spelled," from the sentence on a method call's `use` record; in the query's paragraph, add `made` to the lines `parse_index` reads, into `Index::made`, sorted by place, which `callers` and `callees` read after the records through `with_made`, with the access `made` and `use_text`'s wording. Item 9: the call hierarchy's `incoming` and `outgoing` also read each file's `made` entries (`recordsOf`'s `made`), with the detail `MADE`.
- **`.agents/ssot/agent-queries.md`**: delete the known gap at line 42. Add a paragraph "Plan choices of made-call-index-lines (`plans/implemented/made-call-index-lines.md`, 2026-12-24), not the user's and open to change:" with: a call Cove makes where no name is written is a `made` line, which `callers` and `callees` count as a call, worded `calls on line N where no name is written (an operator, a subscript or a conversion)` on a line of its own, after the spelled uses, by place; `refs` lists names as written and leaves them out. Keep the user's decision of 2026-12-23 that such calls get index lines, now done, as a sentence in `## Decisions`.
- **`.agents/ssot/editor-index.md`**: a section "Plan choices of made-call-index-lines" (not the user's; open to change): the `made` line's nine fields and place (the operator, the `[`, the call's `(`), one line per function and place; the indexer's rule (a made callee or an operator with `bound_trait`) and `called_target`; `s[i]`'s and `x[a:b]`'s `use` records at the `[` replaced, so hover, definition, highlights and colours no longer act on the `[`; the call hierarchy reads them with the detail `calls where no name is written: …`; no record, so no other feature acts on the place.
- **`.agents/ssot/strings.md`**: in the `str-argument-conversion` plan choices, after "the view's member stands at the call's `(`, where no name is written,", add "where its call has a `made` line (plan `made-call-index-lines`),".

---

## Potential Challenges

- **`trait_function` on a type parameter**: on a `T` receiver it finds no impl and returns null, which `called_target` turns into the trait's function; `warn_unused_operator` already calls it there unguarded ([src/sema/check.cpp:570](src/sema/check.cpp#L570)).
- **The sorted section sorts as text**: `made|f|100|…` sorts before `made|f|38|…`, so `parse_index` sorts `Index::made` by place, or `line_list` would print `lines 100, 38`.
- **Both builds index a file twice**: `Index::made` then holds each line twice; `callers` and `callees` already keep each line number once per use, and `recordsOf` keeps each place once.
- **A made call's place outside the module's file**: `made_line` writes nothing for it, as `record` does for a name it does not spell; every made node's place is a token of its module's file today.
- **`std::tie` in a projection**: return `std::tie(r.at, r.target)` from a lambda taking `const Record &`; `Place`'s defaulted `<=>` orders the tuple.
- **`api/examples` and `api-docs`**: `tools/docs/gen_api.py` reads `use` records by place; the removed `[` records may change a page if an example writes `s[i]`. Step 8 runs both checks; a changed page is regenerated with `make PROFILE=release api-docs`.

---

## Critical Files

- [src/sema/index.cpp](src/sema/index.cpp): `callee` (2071), `uses` (1727), `function_line` (1710, the precedent), `record` and `spells` (2294, 2306), `_sorted` (2361).
- [src/sema/query.cpp](src/sema/query.cpp): `FIELDS` (45), `Index` (95), `parse_index` (175), `use_text` (295), `called` (398, the precedent's reader), `callers` (945), `callees` (1021).
- [editors/vscode/index.js](editors/vscode/index.js): `FIELDS` (27), `recordsOf` (276), `parseIndex` (517).
- [editors/vscode/navigation.js](editors/vscode/navigation.js): `UNFOLLOWED` (32), `called` (229), `incoming` (244), `outgoing` (308).
- [src/sema/check_expr.cpp](src/sema/check_expr.cpp): `make_view` (2122), `made_expr` (2199), `sub_slice_type` and `index_type`, which make the callees this plan reads.
- [src/sema/check_impl.cpp](src/sema/check_impl.cpp): `record_operator` (897).
- [src/sema/unused_imports.cpp](src/sema/unused_imports.cpp): lines 597 to 603, the precedent for an operator's function.
- [docs/build/editor-index.md](docs/build/editor-index.md): the `designates` paragraph (line 110), the model for the `made` one.

---

## Non-Goals

- **Hover or go to definition on an operator**, showing the impl function `==` calls: a later feature can read `made` lines for it; this plan keeps every name feature on names as written.
- ~~**`cove query refs` and Find All References listing made calls**: they list the uses of each name as written, as for `designates`.~~ Reversed by the user's review (2026-12-24): they list made calls too (`## Implementation Notes`).
- **Calls the C printer adds that are no Cove function**: the slice checks' failure path, the prelude's matrix products and the file and line `_at` takes have no declaration to point to.
- **The argument as a view's place**: the view of `count(*name)` stays at the call's `(`, where `view_as_str` puts its member; a call spanning lines lists the `(`'s line.[^paren]
- **A call hierarchy item at a made place**: `prepareCallHierarchy` at `==` gives none, as hover gives none.

---

## Notes

- **The plan's other choices, accepted by the user (2026-12-24):** the `[` records of `s[i]` and `x[a:b]` go; answers list spelled uses first, then made calls by place; an argument's view stands at the call's `(`.

[^budget]: Planned code lines in `src/`. `index.cpp`: `called_target` 7, `made_line` 10, `operator_call` 5, the `uses` branch 2, and `callee`'s merged branch 8 added for 8 removed. `query.cpp`: `FIELDS` 1 changed, `Index::made` 1, the parse branch 5, the sort 1, `use_text` 4, `with_made` 7, `callers` 4 changed, `callees` 3 changed. About 58 added and 16 removed, a net of about 42; the budget leaves room for clang-format's wrapping. `with_made` returns pointers so the loops of `callers` and `callees` keep their bodies, which a second loop around them would re-indent line by line.

[^bracket]: The `[` record made the `[` of `s[i]` a use of `at` for every feature that reads records: semantic colours coloured the `[` as a method, highlights and Find All References listed it, and hover showed `at`'s signature there. Rename skipped it only because its text is not `at`. One rule for every made call removes that special case (`Ident bracket` in `callee`) and the feature-by-feature exposure; hover and go to definition on the `[` are what is lost, as on every other made place (`## Non-Goals`).

[^not-record]: A 12-field record with a new role was considered and rejected. Records are one per place: `Indexer::record` keeps the first for an offset (`_lines.try_emplace`), `cove query` keys them by place (`Index::at`), and `recordsOf` keeps one per place, while `*name == "x"` makes two calls at one `==`. And every reader of records, hover, definition, references, highlights, rename, colours, Change Signature, completion and `gen_api.py`, would have to skip the new role, a rule kept only by each reader's care. A list kept by the checker in `note_impl_call` was also rejected: it runs for spelled and made calls alike and cannot tell them apart.

[^operator-method]: Setting `Expr::method` on an operator's `Binary` in `record_operator`, so that the index reads it as for a call, was rejected: the backend's `collect_expr_deps` reads `Expr::method` as a call's and takes `expr->lhs` for its callee ([src/backend/emit_c.cpp:512](src/backend/emit_c.cpp#L512)), and `report_bound_call` reports the operator already, so every reader would need a kind check. `trait_function` is the shared answer two readers already use.

[^order]: `callers` and `callees` list in the order of first use. Iterating the records first and the made calls second, each list in its own order, keeps the existing answers unchanged and needs no merge; a caller with both kinds of use gets two lines, the spelled one first. Merging both lists by place would reorder today's answers, whose records come in index order, the program's build before the test build's.

[^paren]: `view_as_str` and `view_as_key` place the member at the call's `(` ([src/sema/check_expr.cpp:683](src/sema/check_expr.cpp#L683), [:690](src/sema/check_expr.cpp#L690)) so that `Indexer::accesses`, which marks a callee's offset as a call, does not mark the argument's name. The `made` line takes the checker's place as it is, so the index and the checker agree on one place, and the line number is the call's.

## Implementation Notes

- **Hover and definition at the `(` of `count(*name)` and the `[` of `s[0]`.** The plan expected `null` at 42:21 and 56:13. `recordAt` takes a record whose range holds the position, its end included, so a position just after a name is on that name: at 42:21 hover and definition give `count`'s, at 56:13 `s`'s, as they did before this plan at any token right after a name. `test_vscode.sh` checks that definition gives `main 29:8` and `main 52:16` there, not the made call's function, and `null` at the three operators (63:15, 61:17, 43:20), where no name ends.
- **Filters in the tests.** std's modules are indexed with the program and have made lines of their own (std/map's `==` on a `K`), and std's generic functions call `equals` through `Eq`: `test_index.sh` compares the lines of `made.cove` only, and `test_vscode.sh` keeps the incoming calls from the fixture's file. The expected lines are the grid's.
- **One line per call through a trait.** In `callers`, a call through the trait's function, spelled or made, is keyed with the access `call`, so a function's spelled and made calls through one trait share the one line whose wording says so, as the plan's "treat `made` as `call`" asks.
- **`is_call`.** "A call, spelled or made" is one free function beside `is_function` in `query.cpp`, which `callers` and `callees` both ask, rather than the comparison written in each.
- **Measurements.** On `tests/std`, `cove check --tests --index` writes 468 `made` lines (the base wrote 0); the index grows from 33,211,169 to 33,259,447 bytes (0.15%). Three runs each, medians: base 3.69 s, this branch 3.65 s, peak memory 615 MB both, so no measurable change.
- **Checks run.** By the run's testing direction: `make PROFILE=release`, `make lint`, and `make test ONLY=` with `project/test_index`, `project/test_query`, `project/test_vscode`, `project/test_impl_grid`, `project/test_slice_scope`, `project/test_extract`, `project/test_c_header_cache`, `api-docs`, `api/examples`, `tools`, `site` and `docs/build/*`; no debug `make`, no full `make test`, no `make test-checked`.
- **Audit round 1, `refs`' descriptions.** Rule restored: what a tool says `refs` gives matches what it gives. With the `[` records gone, `refs Slice::at` no longer lists `s[i]`, as it never listed an operator's impl call, while `tools/cove_mcp.py` and the `refs` row of `docs/build/queries.md` promised every use and "what a change of it can break". Both now say `refs` gives the places a name is written and that `callers` adds the calls Cove makes where no name is written; the sentence after the table, which the row now says, is gone. Readers: agents through `cove_refs` and the queries page; `refs` itself is unchanged, as the plan's Non-Goals keep it to names as written. Round 2 found the same promise in the Find All References row of `docs/editors/checking-and-navigation.md`, now worded alike, pointing to the call hierarchy. Whether `refs` and Find All References should list made calls too, as `callers` does, was left to the user, who decided they should (next note).
- **refs and Find All References list made calls (user decision, 2026-12-24).** The user's review outcome for this point only; the plan's other choices stay plan choices. `Querier::refs` reads `with_made()`, so after the uses where the name is written come the calls Cove makes where none is, each line prefixed `called where no name is written (an operator, a subscript or a conversion): `, the wording `use_text` gives `callers` (`MADE`, shared): `refs Money::Eq::equals` lists `x.equals(&y)` and then `x == y`, and `refs Slice::at` lists `s[0]` again, at the `[`. In the extension, `recordsOf`'s `made` now reads a file's `made` entries after its records rather than in their place, so `references` and the call hierarchy's `incoming` each call it once with `made: true`; VS Code's references view shows each place with its line and has no label to mark it with. Rename (`renameEdits`), highlights (`recordsOf` without `made`), hover, definition, colours and Change Signature read records only, so none acts on a made place; `test_vscode.sh` checks references, rename and highlights at `Money::Eq::equals`, and `test_query.sh` the `refs` answers.
