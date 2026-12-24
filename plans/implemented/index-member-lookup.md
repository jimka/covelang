# Index Member Lookup — Implementation Plan

## Overview

When two impls give a type functions of one name and kind, the editor index and the checker disagree about which one a call reaches. The index's `member` lines list every method that applies, in sorted order, and the VS Code extension keeps the first of a name ([editors/vscode/completion.js:479](editors/vscode/completion.js#L479)). The checker instead takes an inherent function in the module's scope, else exactly one trait's, else reports the call ambiguous (spec 3.4, `lookup_impl_function`, [src/sema/impls.cpp:234](src/sema/impls.cpp#L234)). `static` lines have the same flaw, and the extension keeps the last of a name there. The current build shows four wrong answers in the project of Expected Behaviour:

- `i.` on a `Box<int>` offers `impl<T> Area for Box<T>`'s `measure`, while `i.measure()` reaches the inherent `measure`.
- `b.` on a `Box<P>` offers `Area`'s `measure`, while `b.measure()` reaches the inherent one and reports its `ops::Ord` bound. Bounded-impl-completion made this case worse.
- `p.` on a `Point` offers `Area`'s `measure` alone, while `p.measure()` is ambiguous between `Area` and `Size`.
- `o.` on an `Outer<P>` offers the composed `Inner`'s `size`, while `o.size()` reaches `Outer`'s own `size` and reports its bound.

This plan gives the index the facts the checker's lookup decides, and the extension reads them:

- `member` lines list every method lookup can reach, with a new last field saying whether its impl applies.
- A new `shadowed` line names, per module, each listed method that the module's call does not reach. The index finds these by `lookup_impl_function`, the checker's own lookup.
- `static` lines, which sit at a place in one module, hold exactly what `T::name` reaches there, or each candidate where it is ambiguous, with the same new field.
- The extension takes, per name, the lines at the first rank that has the name. One line is the member, left out when its impl does not apply. Several lines become one item that says the call is ambiguous and names their impls.

`applicable_functions` loses its last readers and is deleted. Nothing changes in the checker, `cove query` or the API reference, since neither of the last two reads `member` or `static` lines.

The plan also covers the `noindex` and `nonames` rows of [tests/project/test_impl_grid.sh:818](tests/project/test_impl_grid.sh#L818). Both rows can already fail, so they need no change; Verification step 6 shows the failure.[^grid-rows]

The base is `feature/bounded-impl-completion` (tip `a0441dfd`). **Budget**, by the formulas in Verification:

- `src/`: at most **30 net code lines** and **50 added code lines**, and at most **60 net lines in all**. The estimate is about +31 net code lines in `src/sema/index.cpp` (`reach` 13, `shadowed_lines` 9, `receiver_members` +7, `statics_at` +4, `static_line` +1, the `Reach` line 1, `unreached_lines` −4) and −6 in `src/sema/impls.{h,cpp}`. That makes about +25 net and +40 added.
- `editors/vscode/*.js`: at most **20 net code lines** and **30 added code lines**, and at most **40 net lines in all**. The estimate is `byName` +14, `membersAt` +1, `staticNames` −1 and `index.js` +4, about +18 net.

Tests and documents are outside the budget.

---

## Architecture Decisions

### The index writes lookup's facts per module, as `unreached` lines already do

Which function `x.name()` reaches depends on the calling module, because spec 3.5 limits a call to impls in the module's scope. `member` lines are per type number, not per module, so they cannot carry that answer. A new `shadowed` line carries it: one per module that can call a listed method, where that module's `lookup_impl_function` reaches another function, or where a field or swizzle of the name comes first.[^per-module]

The precedent is `Indexer::unreached_lines` ([src/sema/index.cpp:1092](src/sema/index.cpp#L1092)). It writes a line for each module where the call through a typedef does not reach an impl function, by asking `lookup_impl_function` per module and applying `reads_field`. Both writers share one new helper, `Indexer::reach`, so the rule has one place:

| `Reach` | When, for a function `f` of `type` and a module `m` |
|---|---|
| `OutOfScope` | `m` cannot call `f`'s impl (`impl_in_scope`) |
| `Shadowed` | `f` is a method and `reads_field(type, f.name)`, or `lookup_impl_function` finds a function other than `f` |
| `Ambiguous` | lookup is ambiguous, `f` among the candidates |
| `Reached` | lookup finds `f` |

`unreached` lines take `Shadowed` and `Ambiguous`, as today. `shadowed` lines take `Shadowed` only. `static` lines take `Reached` and `Ambiguous`.

### `member` and `static` lines keep a function whose impl does not apply, marked by a new field

Lookup searches every function and checks the bound afterwards. So a function whose impl does not apply still decides which function a call reaches. Both line kinds therefore list it, with a last field `applies`, `1` or `0`, from `impl_applies`. This is the `alias` line's ninth field from bounded-impl-completion. Fields and a bound's methods have `1`. With the field, the `Outer<P>` case works: `Outer`'s own `size`, at rank 0 with `0`, hides `Inner`'s `size` at rank 1.[^applies-field]

### The extension groups each name's lines at its first rank

`membersAt` and `staticNames` both call one helper, `byName`. First, `membersAt` leaves out a method the file's scope cannot call (spec 3.5) and one that a `shadowed` line names for the file. Then `byName` keeps, per name, the lines at the first rank that has the name:

| Lines left at the first rank | Item | Checker at `x.name()` |
|---|---|---|
| one, `applies` `1` | that member | reaches it |
| one, `applies` `0` | none | reaches it and reports its bounds (spec 8.7) |
| two or more | one item, detail `ambiguous: Point::Area, Point::Size` | reports two traits (spec 3.4), two structs at one depth (spec 5.2) or two bounds (spec 8.7) |

This completes the extension's existing "first of a name wins" rule. It does not add a second lookup.[^first-rank] The impl or struct named in an ambiguous item is the `container` of the declaration's record: `Point::Area` for a trait impl's method, a struct's name for a field, a C member's struct from its member line. The extension's partial-body code already reads a function's impl this way ([editors/vscode/index.js:654](editors/vscode/index.js#L654)).

### `static` lines are exact at their place, so the extension's scope filter goes

`statics_at` runs inside `Indexer::module`, so `_module` is the module of the place where `T` is written. For each static function there, it writes a line when `reach` is `Reached` or `Ambiguous`. So for a static function name, a `static` line set holds the function `T::name` reaches, or every candidate of an ambiguous call, and nothing out of scope. `staticNames` stops filtering by the file's `scope` lines, because the index has already applied that rule.[^statics-exact]

### The rules this changes, and every place that reads them

Three rules change:

1. "`member` and `static` lines list only functions whose impl applies." The old reader was `applicable_functions`, which `own_members` ([src/sema/index.cpp:645](src/sema/index.cpp#L645)) and `statics_at` ([:1137](src/sema/index.cpp#L1137)) call. It is deleted, so nothing can ask the old question.
2. "Every `member` line of a name that a file's scope can call is a candidate, and the first one wins." Its only reader is `membersAt` ([editors/vscode/completion.js:465](editors/vscode/completion.js#L465)).
3. "`static` lines list every static function of the type, and the editor filters them by scope." Its only reader is `staticNames` ([editors/vscode/completion.js:519](editors/vscode/completion.js#L519)).

The search: `grep -rn "applicable_functions" src tools editors`, and `grep -rn "\.members\b\|\.statics\b" editors/vscode`, which finds only `completion.js`. `cove query` (`src/sema/query.cpp:45`) and `gen_api.py` (`tools/docs/gen_api.py:52`) do not read `member` or `static` lines; their `FIELDS` tables leave them out. Signature help reads `list` and `item` lines. Hover at a call reads the call's `use` record.[^hover]

---

## Public API

Index lines, as in [docs/build/editor-index.md](docs/build/editor-index.md) (tabs shown as `|`):

```text
member|<type number>|<name>|<kind>|<file>|<line>|<col>|<type>|<rank>|<scoped>|<container>|<applies>
static|<file>|<line>|<col>|<name>|<file>|<line>|<col>|<type>|<applies>
shadowed|<module file>|<type number>|<method file>|<line>|<col>
```

`src/sema/impls.h`: `applicable_functions` and its doc comment ([:293–298](src/sema/impls.h#L293)) are removed.

`src/sema/index.cpp`, private to `Indexer`:

```cpp
/** What the call `x.name()` or `T::name()` that a module writes does with one of a type's impl functions (spec 3.4, 3.5). */
enum class Reach : uint8_t { OutOfScope, Reached, Ambiguous, Shadowed };

static Reach reach(const SemType *type, const TypeFunctions &functions, const Symbol &function, const Module &module);
void shadowed_lines(size_t number, const SemType *type, const Symbol &function, std::set<std::string> &lines);
static std::string static_line(const std::string &to, const Symbol &function, const SemType *type, bool applies);

// was: ..., const SemType *, bool scoped, const std::string &owner
using MemberSink = std::function<void(const std::string &, const char *, const std::string &, const SemType *,
                                      const Symbol *, const std::string &)>;
```

`editors/vscode/index.js` exports `declaredAt` too.

---

## Internal Structure

`reach`, placed just before `unreached_lines`:

```cpp
static Reach reach(const SemType *type, const TypeFunctions &functions, const Symbol &function, const Module &module) {
    if (!impl_in_scope(module, *function.impl->module)) {
        return Reach::OutOfScope;
    }

    bool method = function.decl->has_self;
    ImplLookup found = lookup_impl_function(functions, function.name, module,
                                            method ? ImplFunctionKind::Method : ImplFunctionKind::Static);

    if ((method && reads_field(type, function.name)) ||
        (found.outcome == ImplLookup::Outcome::Found && found.function != &function)) {
        return Reach::Shadowed;
    }

    return found.outcome == ImplLookup::Outcome::Ambiguous ? Reach::Ambiguous : Reach::Reached;
}
```

`unreached_lines` keeps its `_own_typedefs` test and its loop over `_program.modules`. Its body becomes `Reach reached = reach(type, functions, function, *module);` and the test `reached == Reach::Ambiguous || reached == Reach::Shadowed`. Its `method`, `field`, `kind` and `callable` locals go.

`shadowed_lines`, after `bound_methods`:

```cpp
void shadowed_lines(size_t number, const SemType *type, const Symbol &function, std::set<std::string> &lines) {
    const TypeFunctions &functions = functions_of(_program.impls, type);

    for (const auto &module : _program.modules) {
        if (reach(type, functions, function, *module) == Reach::Shadowed) {
            lines.insert("shadowed\t" + module->file->path + '\t' + std::to_string(number) + '\t' +
                         target_of(function.loc) + '\n');
        }
    }
}
```

`receiver_members` ([src/sema/index.cpp:584](src/sema/index.cpp#L584)):

- It declares `std::set<std::string> shadowed;` before the level loop.
- In the sink, it computes `bool applies = function == nullptr || impl_applies(_program.impls, _program.types, *function->impl, each);`.
- It writes `scoped` as `function != nullptr ? "1" : "0"` and ends the line with `'\t' + owner + (applies ? "\t1\n" : "\t0\n")`.
- When `function != nullptr`, it calls `shadowed_lines(number, each, *function, shadowed)`.
- After the level loop, it writes `shadowed` to `_out`, as it writes `lines`.

`statics_at` ([src/sema/index.cpp:1136](src/sema/index.cpp#L1136)):

```cpp
void statics_at(const std::string &to, const SemType *type) {
    const TypeFunctions &functions = functions_of(_program.impls, type);

    for (const Symbol *function : functions.every_function()) {
        Reach reached = function->decl->has_self ? Reach::OutOfScope : reach(type, functions, *function, *_module);

        if (reached == Reach::Reached || reached == Reach::Ambiguous) {
            bool applies = impl_applies(_program.impls, _program.types, *function->impl, type);
            _sorted.push_back(static_line(to, *function, function_type(type, *function), applies));
        }
    }
}
```

`byName` in `completion.js`, before `membersAt`:

```js
function byName(index, members) {
    const groups = new Map();

    for (const m of members) {
        const group = groups.get(m.name) ?? groups.set(m.name, []).get(m.name);

        if (!group.length || group[0].rank === m.rank) {
            group.push(m);
        }
    }

    const owner = m => m.container || declaredAt(index, m)?.container;
    const one = ([m, ...more]) => (more.length ? { name: m.name, kind: m.kind, rank: m.rank, file: '',
        type: `ambiguous: ${[m, ...more].map(owner).join(', ')}` } : m.applies && m);

    return new Map([...groups].map(([name, group]) => [name, one(group)]).filter(([, m]) => m));
}
```

An ambiguous item has `file: ''`. So `item()` shows `type` as its detail, gives it no documentation and inserts `name()`. The detail must not end with `)`, or `item()` would read it as a parameter list.

---

## Ordered Implementation Steps

1. **`src/sema/impls.h`, `src/sema/impls.cpp`:** delete `applicable_functions`, its declaration and doc comment (impls.h:293–298) and its definition (impls.cpp:492–497). `TypeFunctions::every_function` stays. Check: `grep -rn applicable_functions src` lists only the two calls in `index.cpp` that steps 3 and 4 replace.
2. **`src/sema/index.cpp`, `reach`:** add the `Reach` enum and `reach` (Internal Structure) just before `unreached_lines`. Give the enum a doc comment that says each value's meaning, as the table in Architecture Decisions does. Rewrite `unreached_lines`'s loop on `reach` without changing what it writes, and update its doc comment to name `reach`.
3. **`src/sema/index.cpp`, `member` and `shadowed` lines:**
    - `MemberSink` ([:624](src/sema/index.cpp#L624)) takes `const Symbol *function` in place of `bool scoped`. Its comment says: "its impl function for a method of an impl, whose scope rule decides whether a file can call it (spec 3.5), else null".
    - `own_members` ([:633](src/sema/index.cpp#L633)) loops over `functions_of(_program.impls, type).every_function()` and passes `function` for a method and `nullptr` for a field. Its doc comment changes "the methods of its impls that apply to it (applicable_functions)" to "the methods of its impls (functions_of)".
    - `bound_methods` passes `nullptr`.
    - Add `shadowed_lines` after `bound_methods`, and change `receiver_members` as Internal Structure says. Its doc comment adds: "each `member` line ending in whether its impl applies (`impl_applies`), then the type's `shadowed` lines (shadowed_lines)".
    - In `members()`'s doc comment ([:134](src/sema/index.cpp#L134)), "Then the `member` lines of each type a `dot` line numbered" gains ", each type's followed by its `shadowed` lines".
4. **`src/sema/index.cpp`, `static` lines:** `static_line` takes `bool applies` and ends with `(applies ? "\t1\n" : "\t0\n")`. Rewrite `statics_at` as Internal Structure shows. Its doc comment says: for each static function name, the function `T::f` reaches from the place's module, or each candidate where the call is ambiguous there (reach), each line ending in whether its impl applies. Check: `grep -rn applicable_functions src` matches nothing, and `make PROFILE=release` builds.
5. **`editors/vscode/index.js`:**
    - In `FIELDS` ([:27](editors/vscode/index.js#L27)), set `member: 12` and `static: 10`, and add `shadowed: 6`.
    - In the `member` handler ([:545](editors/vscode/index.js#L545)), add `applies: f[11] === '1'`. In the `static` handler, add `applies: f[9] === '1'`.
    - Change `const unreached = new Set();` ([:538](editors/vscode/index.js#L538)) to `const [unreached, shadowed] = [new Set(), new Set()];`. Add the handler `shadowed: f => shadowed.add(`${fileOf(f[1])}\n${f[2]}\n${placeKey(placeAt(f, 3))}`)` beside `unreached`, and add `shadowed` to the `Object.assign(files, …)` list ([:659](editors/vscode/index.js#L659)).
    - In `parseIndex`'s doc comment: `members` entries gain `applies`, `statics` entries gain `applies` and are those the place's module can call, and a new entry describes `shadowed`, the Set of the keys `<module file>\n<type number>\n<method's placeKey>` of the methods that module's call does not reach.
    - Add `declaredAt` to `module.exports` ([:931](editors/vscode/index.js#L931)).
6. **`editors/vscode/completion.js`:**
    - Import `declaredAt` (line 19).
    - Add `byName` (Internal Structure) before `membersAt`, with a doc comment that states the table in Architecture Decisions.
    - In `membersAt`, add `&& !found.index.shadowed.has(`${file}\n${dot.type}\n${placeKey(m)}`)` to `offered`. Replace the `forEach` into `result` with `const result = byName(found.index, …filter(offered));`, keeping `return result.size ? result : null`. Its doc comment changes "in rank order, the first of a name winning; a method only when its impl is in the file's scope (spec 3.5)" to "in rank order; a method only when its impl is in the file's scope (spec 3.5) and its call reaches it there (the `shadowed` lines); each name as byName gives it".
    - In `staticNames`, drop `scope` and its filter, and return `byName(found.index, statics.map(m => ({ ...m, rank: 0 })))`. Its doc comment drops "of the impls in the file's scope" and says the index gives only the static functions the place's module can call, each name as byName gives it.
7. **Existing tests, to the new formats:**
    - `tests/project/test_impl_grid.sh`: append `|1` to every `index member|` and `index static|` row: `sed -i -E '/^R[0-9]+b? C[0-9]+ index (member|static)\|/ s/$/|1/' tests/project/test_impl_grid.sh`. The `noindex` rows stay; they are prefixes.
    - `tests/project/test_index.sh`: append `|1` to each full expected `member` line (lines 155–162, the `members 6 14` block from line 355, line 970) and `static` line (1136, 1729, 1730); `grep -n "member|\|static|" tests/project/test_index.sh` lists them.
    - In the `bounded` block, line 1733 becomes the positive check `grep -qxF 'static|source/main.cove|56|53|ordered|source/main.cove|22|16|int (void)|0' <<<"$out"`. The two `members` loops after it compare `cut -d'|' -f1,10 | tr '\n' ' '`: `least|0 name|0 size|1 value|1 ` for `56 24` and `49 13`, and `least|1 name|1 size|1 value|1 ` for `56 13`, `70 13` and `45 13`.
    - `tests/project/test_vscode.sh`: append `\t1` to the hand-written `member` lines (819–827) and `static` lines (1118–1119, 1138–1142). In the `hand` fixture, delete the `far` line, since the index writes no static line a place's module cannot call. Its comment "of impls in the file's scope" becomes "which the index gives only for impls the file can call". The expected labels stay `['make']`.
8. **New tests:**
    - `tests/project/test_index.sh`: a `samename` block after the `bounded` block (before "A typed discard"). It holds the project of Expected Behaviour and checks its index rows, present lines with `grep -qxF` and absent ones with `[[ $out != *"…"* ]]`, as the `bounded` block does.
    - `tests/project/test_vscode.sh`: after the `chain` assertions (line 924), a block that writes the same project, indexes it once (`spawnSync(process.env.COVE, ['check', '--index'], { cwd })`, as `chain` does) and checks the completion rows. `membersAt` runs at the existing dots: the cursor after `p.`, `i.`, `b.`, `o.` in main.cove line 12 and `p.` in one.cove line 4, with `before` the line's text up to the cursor. For `T::`, register the index text as the `hand` test does (`registerIndex({ subscriptions: [] }).update(checkTarget(file), text)`) and call `completer.provideCompletionItems` just after `Point::`, `Box<int>::` and `Box<P>::` in main.cove and `Point::` in one.cove.
9. **Documents:** as Documentation Impact lists.
10. **Checks:** Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `editors/vscode/index.js` |
| Modify | `editors/vscode/completion.js` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_impl_grid.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md` |
| Modify | `docs/editors/imports-and-completion.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md` |
| Modify | `.agents/ssot/editor-completion.md` |

---

## Expected Behaviour

The project `samename`, `[project]\nname = "samename"\n`, has five files. These are the files the current build was checked against.

`source/shapes.cove` (line numbers matter):

```cove
import std::ops;

trait Area {
    int measure() const;
    int label() const;
    static int make();
}

struct Point {
    int x;
}

struct Box<T> {
    T value;
}

struct P {
    int q;
}

impl Area for Point {
    int measure() const {
        return 1;
    }

    int label() const {
        return 2;
    }

    static int make() {
        return 3;
    }
}

impl<T> Area for Box<T> {
    int measure() const {
        return 4;
    }

    int label() const {
        return 5;
    }

    static int make() {
        return 6;
    }
}

impl<T: ops::Ord> Box<T> {
    int measure() const {
        return 7;
    }

    static int make() {
        return 8;
    }
}
```

`source/size.cove`:

```cove
import shapes { Point };

trait Size {
    int measure() const;
    static int make();
}

impl Size for Point {
    int measure() const {
        return 9;
    }

    static int make() {
        return 10;
    }
}

impl Point {
    int label() const {
        return 11;
    }
}
```

`source/one.cove`:

```cove
import shapes { Point };

int one(Point p) {
    return p.x + Point::make();
}
```

`source/outer.cove`:

```cove
import std::ops;

struct Inner {
    int n;
}

impl Inner {
    int size() const {
        return 1;
    }
}

struct Outer<T> {
    compose Inner in;
    T extra;
}

impl<T: ops::Ord> Outer<T> {
    int size() const {
        return 2;
    }
}
```

`source/main.cove`:

```cove
import shapes { Point, Box, P, Area };
import size;
import one;
import outer { Outer };

int main() {
    Point p = {};
    Box<int> i = {};
    Box<P> b = {};
    Outer<P> o = {};

    return p.x + i.value + b.value.q + o.n + Point::Area::make() + Box<int>::make() + Box<P>::Area::make() +
           one::one(p);
}
```

`cove check` reports nothing. The dots on main.cove's line 12 at columns 13, 19, 29 and 41 have type numbers 0 (`Point`), 1 (`Box<int>`), 2 (`Box<P>`) and 4 (`Outer<P>`). one.cove's dot at 4:13 has number 0. The functions' places are in shapes.cove unless the table names another file.

The grid has one column per kind of same-name pair:

- K1: inherent and trait, both apply (`Box<int>`'s `measure`, 36:9 `Area` and 50:9 inherent).
- K2: inherent that does not apply and trait that does (`Box<P>`'s `measure`).
- K3: two traits in scope (`Point`'s `measure` from main.cove: 22:9 `Area`, size.cove 9:9 `Size`).
- K4: two traits, one in scope (the same from one.cove).
- K5: inherent in scope only from some modules (`Point`'s `label`: 26:9 `Area`, size.cove 19:9 inherent).
- K6: own method that does not apply at rank 0 over a composed one (`Outer<P>`'s `size`: outer.cove 19:9 over `Inner`'s 8:9).

| Way of reaching | K1 | K2 | K3 | K4 | K5 | K6 |
|---|---|---|---|---|---|---|
| `member` lines (index) | number 1: `measure` 36:9 and 50:9, `label` 40:9, all ending `\|1` | number 2: `measure` 36:9 `\|1` and 50:9 `\|0` (a new line), `label` 40:9 `\|1` | number 0: `measure` 22:9 and size.cove 9:9, `\|1` | as K3 (one number for both files) | number 0: `label` 26:9 and size.cove 19:9, `\|1` | number 4: `size` outer.cove 19:9, rank 0, `\|0` (a new line); `Inner`'s 8:9, rank 1, `\|1` |
| `shadowed` lines (index) | `shadowed\|<m>\|1\|source/shapes.cove\|36\|9` for `<m>` each of shapes, size, one and main.cove | the same with number 2 | none (ambiguous) | none (`Size`'s is out of one's scope) | `shadowed\|source/main.cove\|0\|source/shapes.cove\|26\|9` and the same for `source/size.cove`; none for one or shapes.cove | none |
| `static` lines (index) | at main 12:68 only `make` 54:16 `\|1` | at main 12:87 only `make` 54:16 `\|0` | at main 12:46 `make` 30:16 and size.cove 13:16, both `\|1` | at one.cove 4:18 only `make` 30:16 `\|1` | none: no static `label` | none |
| completion after `.` | `i.`: `label`, `measure` (50:9's), `value` | `b.`: `label`, `value` | `p.` in main: `label` (size.cove's), `measure` with detail `ambiguous: Point::Area, Point::Size`, `x` | `p.` in one: `label` (26:9's), `measure` (22:9's), `x` | as K3 and K4 | `o.`: `extra`, `in`, `n` |
| completion after `T::` | `Box<int>::`: `make` (54:16's) | `Box<P>::`: nothing | `Point::` in main: `make`, detail `ambiguous: Point::Area, Point::Size` | `Point::` in one: `make` (30:16's) | none | none |
| `unreached` lines, typedef hover | unchanged: the existing `test_index.sh` and `test_vscode.sh` checks of hover-list-calls pass | unchanged | unchanged | unchanged | unchanged | unchanged |

In the index's form, tabs as `|`:

- Present:
    - `member|2|measure|method|source/shapes.cove|50|9|int (const struct Box<struct P> *)|0|1||0`
    - `member|1|measure|method|source/shapes.cove|36|9|int (const struct Box<int> *)|0|1||1`
    - `member|4|size|method|source/outer.cove|19|9|int (const struct Outer<struct P> *)|0|1||0`
    - `member|4|size|method|source/outer.cove|8|9|int (const struct Inner *)|1|1||1`
    - `shadowed|source/main.cove|1|source/shapes.cove|36|9`
    - `shadowed|source/one.cove|2|source/shapes.cove|36|9`
    - `shadowed|source/size.cove|0|source/shapes.cove|26|9`
    - `static|source/main.cove|12|46|make|source/shapes.cove|30|16|int (void)|1`
    - `static|source/main.cove|12|46|make|source/size.cove|13|16|int (void)|1`
    - `static|source/main.cove|12|68|make|source/shapes.cove|54|16|int (void)|1`
    - `static|source/main.cove|12|87|make|source/shapes.cove|54|16|int (void)|0`
    - `static|source/one.cove|4|18|make|source/shapes.cove|30|16|int (void)|1`
- Absent (prefix):
    - `shadowed|source/one.cove|0|`
    - `shadowed|source/shapes.cove|0|`
    - `shadowed|source/main.cove|0|source/shapes.cove|22|`
    - `shadowed|source/main.cove|0|source/size.cove|`
    - `static|source/main.cove|12|68|make|source/shapes.cove|44|`
    - `static|source/main.cove|12|87|make|source/shapes.cove|44|`
    - `static|source/one.cove|4|18|make|source/size.cove|`

The checker does not change. `b.measure()` and `o.size()` in main still report `'struct P' does not satisfy the bound 'Ord' …`. `p.measure()` in main still reports `'measure' is defined by more than one trait implemented by 'struct Point' (Area, Size) …`. Every row above can be tested automatically. Manually, with `build/cove.vsix` installed, the K3 item shows its detail in VS Code's list.

---

## Verification

1. **Size**, with `B=feature/bounded-impl-completion`:
    - net code lines in `src`: `git diff -U0 $B -- src | grep '^[+-][^+-]' | grep -v '^[+-]\s*$' | grep -v '^[+-]\s*//' | grep -v '^[+-]\s*/\?\*' | awk '/^\+/{a++} /^-/{r++} END{print a-r}'` gives at most 30;
    - added code lines in `src`: the same pipeline with `grep '^+[^+]'` as the first grep and `wc -l` in place of `awk` gives at most 50;
    - net lines in all: `git diff --numstat $B -- src | awk '{n+=$1-$2} END{print n}'` gives at most 60;
    - the same three for `editors/vscode/*.js` give at most 20, 30 and 40.
2. **One rule, one place:** `grep -rn "applicable_functions" src` matches nothing. `grep -n "lookup_impl_function" src/sema/index.cpp` matches only inside `reach`.
3. **Build:** `make PROFILE=release`, and `make lint`.
4. **Targeted tests:** `make test ONLY='project/test_index project/test_impl_grid project/test_vscode project/test_typedef_statics project/test_query'`. tests/CLAUDE.md requires `test_vscode.sh` for any change to what `--index` writes.
5. **Cost:** time `build/release/cove check --index >/dev/null` in `tests/std`, three runs on the base build and three on the new one. The new median is within 5% of the base's.[^cost]
6. **The grid's absence rows can fail** (no code change).[^grid-rows] For each row, edit its text in a scratch copy of the script so that the text is present, run the copy, and see `cell … failed`. Then restore it:
    - Change the `R9 C4 noindex` row's text to `static|source/main.cove|23|73|s|GRID|232|`, a prefix of the present `R9 C4 index` line.
    - Change the `R12 C13 nonames` row's text to the start of one of the `names` rows.

    Record the two runs in the plan's Implementation Notes.
7. **Full run:** the coordinator runs the full suite.

---

## Documentation Impact

- **`docs/build/editor-index.md`:**
    - Line 86: "then the `member` lines" becomes "then the `member` lines, each type's followed by its `shadowed` lines".
    - `member` (line 112): "eleven fields" becomes "twelve fields". Add a table row `applies`: "`0` for a method of an impl that does not apply to the type, its type arguments not satisfying the impl's bounds ([spec 8.7](../spec/8-generics.md#87-bounds)), a type parameter's by its own bounds, else `1`".
    - In the paragraph after the table (line 126), "and those of an impl whose bounds its type arguments do not satisfy ([spec 8.7]…), a type parameter's arguments by its own bounds," becomes "those of an impl whose bounds its type arguments do not satisfy among them, with `applies` `0`,". After that paragraph, add: an editor takes, for each name, the lines at the first rank that has it, after leaving out the methods its file's scope cannot call and those a `shadowed` line names for its file. One line is what `x.name` reaches, whose bounds the call reports when `applies` is `0`. Several lines mean the call is ambiguous: two traits' methods ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)), two composed structs' members at one depth ([spec 5.2](../spec/5-composition.md)) or two bounds' methods. The two example lines get `|1`.
    - A new paragraph after the member example, for `shadowed`, six fields: `shadowed`, a module's file, a type number and the place of a method of that type's `member` lines. The module can call the method ([spec 3.5](../spec/3-impl-blocks-and-traits.md#35-impls-across-modules)), but `x.name()` on a value of the type there reaches an inherent method of the name in the module's scope, for a trait's method, or the field or swizzle of the name, which comes first. Two traits' methods that make the call ambiguous get no line. Example: `shadowed|source/main.cove|0|source/shapes.cove|26|9`, `Area`'s `label` beside `impl Point`'s in `size.cove`, which main.cove imports.
    - `static` (line 175): "nine fields" becomes "ten fields". The functions are, for each name, the one `T::name` reaches in the module of that place, an inherent one in its scope before a trait's, or each trait's function where the call is ambiguous there ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls), [3.5](../spec/3-impl-blocks-and-traits.md#35-impls-across-modules)). The line ends with `applies`, as for `member`. Remove "and those of an impl whose bounds its type arguments do not satisfy". The three example lines get `|1`.
    - Line 267: "An editor offers a method whose member line is scoped, or a static function, only in a file whose scope lines name its file." becomes "An editor offers a method whose member line is scoped only in a file whose scope lines name its file; `static` lines hold only functions the module of their place can call."
- **`docs/editors/imports-and-completion.md`** line 22: after the sentence on bounds, add: "Of the methods or static functions of one name, it offers the one the call reaches in the file, an inherent one in its scope before a trait's ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)), and none when that call would report the impl's bounds; where the call is ambiguous, between two traits' functions or two composed structs' members at one depth, one item says so and names their impls or structs." In line 26, "Methods and static functions are offered only when the file can call them" stays.
- **`ARCHITECTURE.md`:**
    - Stage 4 (line 8): "so the index asks the same rule (`applicable_functions`)" becomes "so the index asks the same rule (`impl_applies`, which its `member`, `static` and `alias` lines read)".
    - Index paragraph (line 11):
        - `member` lines take "the methods with `self` of its `functions_of`, each with whether its impl applies (`impl_applies`)", and are followed by `shadowed` lines (`shadowed_lines`).
        - `statics_at` writes the functions `reach` finds reached or ambiguous from the place's module, not "through `applicable_functions`".
        - `unreached_lines` asks `reach`, the shared rule (`lookup_impl_function` per module, `reads_field`).
    - Stage 9 (line 14): `membersAt` "offers its type's member lines in rank order, the first of a name winning" becomes "…in rank order, less a `shadowed` line's for the file, each name by `byName`: the lines at its first rank, one its member unless its impl does not apply, several one item saying the call is ambiguous". `staticNames` also goes through `byName`, with no scope filter.
- **`.agents/ssot/editor-index.md`:** a new section `## Plan choices of index-member-lookup`, before `## Known gaps`: "Not the user's; open to change (`plans/implemented/index-member-lookup.md`, 2026-12-23): `member` and `static` lines list every function lookup can reach, a last field saying whether its impl applies, so a function whose impl does not apply still hides the others as lookup does; a `shadowed` line per module whose `lookup_impl_function` reaches another method, or a field or swizzle, which `Indexer::reach` decides for `shadowed`, `static` and `unreached` lines alike; `static` lines hold only what `T::name` reaches from their place's module, or each candidate of an ambiguous call; supersedes the `member` and `static` part of bounded-impl-completion's choices." In bounded-impl-completion's section, append "(its `member` and `static` part superseded by plan index-member-lookup)".
- **`.agents/ssot/editor-completion.md`** line 15: after "only where the impl applies to it (`impl_applies`, plan `bounded-impl-completion`, 2026-12-23)", add "; of one name, the lines at its first rank once the `shadowed` lines for the file are left out, one its member unless its impl does not apply, several one item saying the call is ambiguous and naming the containers of their declarations, after `T::` too (plan `index-member-lookup`, 2026-12-23)".
- No spec, tour, rationale, README or `lib/` change: spec 3.4, 3.5, 5.2 and 8.7 already say what the call reaches, and this plan makes the editor follow them.

---

## Potential Challenges

- **The type in a new `member` line.** The plan writes the K6 line's type as `int (const struct Outer<struct P> *)`. If the build spells it otherwise, take the spelling `function_type` gives, as the other member lines do, and note it in Implementation Notes.
- **A missing `top` record for an ambiguous candidate.** A C member has none; the member line's `container` covers it. If some other candidate lacks a record, `owner` gives `undefined`. Write that case into Implementation Notes rather than adding a fallback.
- **Line order in the ambiguous detail.** It follows the index's sorted order, which compares line numbers as text. The test's two candidates are in different files, `shapes.cove` before `size.cove`, so the order is fixed.
- **`_module` in `statics_at`.** Every caller runs under `Indexer::module`, through `qualifiers` and the impl head's `qualifiers(head)`. If a call outside it is ever added, `*_module` is null; the build's tests would crash at once, not answer wrongly.

---

## Critical Files

- [src/sema/index.cpp:1063–1117](src/sema/index.cpp#L1063) (`alias_lines`, `unreached_lines`): the precedent of per-module lines from `lookup_impl_function`.
- [src/sema/index.cpp:584–677](src/sema/index.cpp#L584) (`receiver_members`, `own_members`, `bound_methods`) and [:1124–1141](src/sema/index.cpp#L1124) (`static_line`, `statics_at`).
- [src/sema/impls.cpp:234](src/sema/impls.cpp#L234) (`lookup_impl_function`) and `impl_applies`, `impl_in_scope` in [src/sema/impls.h](src/sema/impls.h).
- [src/sema/check_type.cpp:740–800](src/sema/check_type.cpp#L740) (`lookup_member`, `lookup_at_depth`) and [src/sema/check_expr.cpp:2264](src/sema/check_expr.cpp#L2264) (`find_member`): the search order the ranks mirror.
- [editors/vscode/completion.js:453–526](editors/vscode/completion.js#L453) (`membersAt`, `staticNames`) and [:646](editors/vscode/completion.js#L646) (`item`).
- [editors/vscode/index.js:27](editors/vscode/index.js#L27) (`FIELDS`), [:538–580](editors/vscode/index.js#L538) (line handlers) and [:744](editors/vscode/index.js#L744) (`declaredAt`).
- [tests/project/test_index.sh:1638–1741](tests/project/test_index.sh#L1638) (`bounded` block) and [tests/project/test_vscode.sh:807–924](tests/project/test_vscode.sh#L807) (`membersAt` tests, `chain`), [:1105–1150](tests/project/test_vscode.sh#L1105) (`hand`, `pp`).

---

## Non-Goals

- **Module names in instance spellings.** A separate plan follows.
- **Changing the checker.** Lookup still finds a function whose impl does not apply and then reports the bound. Completion leaves such a name out, as bounded-impl-completion does for a lone function.
- **Offering each candidate of an ambiguous call as `Tr::name(p)`.** One item says the call is ambiguous and names the impls. The error at a call gives the calls to write.
- **Hover at a call.** It reads the call's `use` record, and an ambiguous call's record has no target, so hover shows the checker's error and picks no function (checked on the current build).
- **`T::Tr::` completion.** No `static` line sits at a trait segment today, and this plan adds none.

---

## Notes

[^per-module]: The index is printed once for the whole program, and a type number stands for one type in it, so one `member` line serves every file. Three other designs were considered. Writing `member` lines per module would multiply every type's lines by the module count, about 46 in a small std program. Having the extension re-derive "inherent in scope first, then exactly one trait" from `scope` lines would be a second copy of `lookup_impl_function` in another language. Keeping the old lines and adding only a mark for ambiguity would still leave the inherent-over-trait choice wrong per module. Exception lines are what `unreached` already does for typedefs. They are rare: a type with no two functions of one name has none.

[^applies-field]: Bounded-impl-completion dropped a function whose impl does not apply from `member` and `static` lines (`applicable_functions`). With per-module `shadowed` lines alone, that design still gets one case wrong. When an inherent method that does not apply hides a trait's, the trait's line would be shadowed and the inherent's absent, so nothing is offered, which is right by luck. But when `Outer<P>`'s own `size` does not apply, the checker stops at rank 0 (`lookup_at_depth` returns its `Found`, `check_type.cpp:745`) and reports the bound, while the extension, with no rank-0 line, offered `Inner`'s `size` at rank 1. The current build does exactly that (checked). Marking instead of dropping matches lookup, which searches every function and checks the bound afterwards, and it follows the `alias` line's ninth field.

[^first-rank]: The ranks the index writes follow the checker's search order: pointer levels outermost first (`find_member`, `check_expr.cpp:2275`), then the struct's own members, then one composed depth at a time (`lookup_member`, `check_type.cpp:740`). The extension's "first of a name wins" already applies that order. Once the `shadowed` lines are left out, each struct at a rank keeps only the member its own lookup reaches, or every candidate of an ambiguous lookup. So several lines at the first rank are exactly the checker's ambiguous cases: `report_ambiguous_traits` (spec 3.4), `report_clash` (spec 5.2), or `bound_member`'s two bounds (spec 8.7), which `bound_methods` lists at one rank. A method named like a field is an error for a struct (`check_field_clashes`), and its line is shadowed (`reads_field`), so the field comes first, as in the checker.

[^statics-exact]: `qualifiers`, which calls `statics_at`, runs while `Indexer::module` processes the file that holds `T`. The type it passes is `Qualifier::type`, the type the resolver's `resolve_type_path` looked `T::f` up in (`resolve.cpp:1203`), so `functions_of` gives the same table that `resolve_type_function`'s `lookup_impl_function` reads. With the module known, no `shadowed` lines are needed for statics, and the extension's scope filter would only repeat what the index decided.

[^hover]: On the current build, `p.measure()` in a module where `Area` and `Size` both define `measure` gives the record `use|…|52|7|7|property||0|0||call|`, with no target, besides the checker's error. So no hover or go-to-definition picks one candidate. An ambiguous `T::f` is a resolution error, and the index is not printed at all; the last index stays, as for any resolution error.

[^grid-rows]: Checked by running the grid's own loop ([tests/project/test_impl_grid.sh:812–825](tests/project/test_impl_grid.sh#L812)), sourced with `lib.sh`, under `bash -e`, with an index holding the `noindex` text and a names list holding the `nonames` text. Each run printed `cell R9 C4 failed: noindex …` (and `cell R12 C13 failed: nonames …`), then `failed at line 18`, and exited 1. With the texts absent it ran to the end. A negated command does not stop a script under `-e` when it stands alone, as in the `for` loop bounded-impl-completion first wrote. Inside the `case`, though, the case's status is the negated `grep`'s, and `esac || { …; false; }` turns it into a failure. So the rows can fail as written, and changing them to `[[ … != … ]]` would change nothing.

[^cost]: The `shadowed` work is one `reach` per method line and module: an `impl_in_scope` scan of the module's imports, and a lookup when in scope. In a program importing 13 std modules (46 modules in all), the current index has 868 method `member` lines, so about 40,000 `reach` calls, against a 3.3 s check. `impl_applies` per method line was already paid by `applicable_functions`.

**User decisions (2026-12-23), after drafting:** the user accepted both questions as recommended: completion offers nothing for a name whose call reaches a function whose impl does not apply, and an ambiguous call is one completion item naming the candidates.

---

## Implementation Notes

- **Base.** The branch starts at `main` (`025860f3`), where `feature/bounded-impl-completion` is merged, so Verification's formulas ran with `B=main`. Nothing under `src/` or `editors/` changed between the plan's base `a0441dfd` and `main`.
- **Size.** `src/`: +34 net code lines, +72 added code lines, +71 net lines in all (budget 30, 50, 60). The overrun is the user's (2026-12-23): audit round 1's fix passed added code lines by 9, and the root fix below adds about 13 more. Before both the branch had +25, +50 and +49. `editors/vscode/*.js`: +14, +30, +37 (budget 20, 30, 40).
- **Test-first.** The `samename` block of `test_index.sh` and the format changes of the existing rows were written first and failed on the base build (`test_index.sh` at line 171, the grid at `cell R9 C1`). The `test_vscode.sh` block was written after the extension's code but before its first run.
- **Deviation: where the `test_vscode.sh` block sits.** Step 8 puts it after the `chain` assertions. `completer` is registered only later (`registerCompletion`, after the `scope` block), so the block sits after the `pp` assertions, where both `membersAt` and `completer.provideCompletionItems` are available. Its helpers are named `sameDotted` and `sameShown`, as `dotted` and `shown` exist in the script.
- **Deviation: more existing rows.** Besides the rows step 7 lists, `test_index.sh`'s `members main.cove 27 …` and `members shapes.cove 49 13` comparisons (lines 1154–1162) needed `|1`.
- **Additions to Documentation Impact.** `completion.js`'s header comment said static functions are filtered by scope lines; it now says the index's static lines give them. `.agents/ssot/editor-completion.md` said the same of `scope` lines; it now says static functions were filtered so until this plan.
- **Potential challenges.** The K6 line's type is `int (const struct Outer<struct P> *)`, as the plan wrote it. The ambiguous item names `Point::Area, Point::Size`, the `top` records' containers; no candidate lacked a record.
- **Verification 5 (cost).** `cove check --tests --index` in `tests/std`, six alternating runs each after a warm-up, measured again after the root fix against a build of the base `41c66fb3`: base median 4.16 s elapsed, 3.37 s user; new 4.17 s and 3.37 s, within 1% and within 5% (the machine was busier than at the first measurement, 3.30 s against 3.34 s). std's index gains 610 `shadowed` lines (`Str`'s `ops::Ord` `compare` and `ops::Eq` `equals`, hidden by its inherent ones, for each module) and 196 `member` lines whose `applies` is `0` (`sort`, `search`, `sort_stable` and the `_str` lookups of maps and sets over keys that are not strings, and three type parameters' `ops::Eq` `equals`, which `x.equals()` cannot call on a bound).
- **Verification 6 (grid absence rows).** In scratch copies of `test_impl_grid.sh`, the `R9 C4 noindex` row changed to `static|source/main.cove|23|73|s|GRID|232|` printed `cell R9 C4 failed: noindex …` and `failed at line 824`, exit 1; the `R12 C13 nonames` row changed to `function|grid__double_x3__f|`, a `names` row's start, printed `cell R12 C13 failed: nonames …` and `failed at line 824`, exit 1. The copies were removed.
- **Manual step not run.** VS Code itself was not started, so the K3 item's detail was not seen in VS Code's list; `test_vscode.sh` checks that `provideCompletionItems` after `Point::` returns one `make` item with the detail `ambiguous: Point::Area, Point::Size`, and that `membersAt` after `p.` gives one `measure` with that text, which `item` shows as the detail.
- **Audit round 1, fix: `shadowed` lines name the member, not only the method's place.** The plan keyed `shadowed` lines on the method's place. Two instances of one generic struct that a struct composes have their methods at the same places, so the line for one instance hid the other's: in a `Far` composing `Box<double>` at depth 1 and `Box<int>` at depth 2, where `impl Box<int>`'s `measure` hides `Area`'s for `Box<int>` only, `f.` offered the inherent `measure` at depth 2, while `f.measure()` reaches `Box<double>`'s `Area::measure` (a regression: the base offered the first of the name). The first fix keyed the line on the member line's position in the type's list; the root fix below keys it on the path and place. `test_index.sh` and `test_vscode.sh` gained a `twin` project for it.
- **Audit round 3, docs.** The case of a bound's method is one whose name another bound declares as a static function or as a function of an operator trait other than `Ord`, which `callable_on_bound` keeps; the first wording said any operator trait's. A struct composed twice at one depth, directly or through two structs, is the first case's whole shape. The paragraph on how an editor takes a name's lines now follows the `member` example its lead-in introduces.
- **Audit round 2, test.** `Far`'s `measure` and `value` are checked by their types, `Box<double>`'s, as both instances' have one place.
- **Audit round 1, coverage.** The `twin` block of `test_vscode.sh` also covers `byName`'s other rows: two composed instances' fields (`value`), two C structs' fields, whose item names `struct box, struct crate` from the member lines' container, and two bounds' methods, `ambiguous: A, B`, from the trait declarations' `decl` records. The inherent method's container is `struct Box<int>`, its impl's head, which the test expects.
- **User decisions (2026-12-23).** Asked after audits rounds 1 and 2, the user decided to make the root fix below, and accepted the budget overrun: the 9 added `src` code lines of round 1's fix and the root fix's.
- **Root fix: member lines carry their composition path, and one rule says which bounds declare a name.** Round 1 found the diamond (a struct composed through two paths at one depth, listed once by `receiver_members`' `seen`) and a bound's static function or operator-trait function of a name, which `bound_methods` wrote no line for while `bound_member` counted it; round 2 found two instances of one generic struct at one depth whose field of a type without the parameter had two identical lines, which the rank's lines, kept by their text, wrote once; and the ambiguous item named two instances' members `Box, Box`, where the checker names paths. The rule changed: each `member` line ends in its path (`bd`, `a.c`, empty at rank 0; thirteen fields), and `receiver_members` walks the depths as the checker's `next_depth` does (`Composed`: each entry's path and the structs on it, a struct skipped only when already on its own path); a `shadowed` line is `shadowed|module|type|path|file|line|col` (seven fields); `bound_function` in `src/sema/impls.cpp` is the one predicate for a bound declaring a name, read by `bound_member` and `bound_methods`, which now lists every function it finds, `applies` `0` for a static one or one `callable_on_bound` refuses (the field's meaning is now whether `x.name` can call it). Its readers are `parseIndex` (`FIELDS`, the member's `path`, the shadowed key), `membersAt`'s `offered` (key by path and place), `byName` (names the paths where a group's differ, else the containers) and `test_index.sh`, `test_impl_grid.sh` and `test_vscode.sh`, whose rows gained the field; `static` lines and `unreached` lines do not read paths. Each line's path comes from the walk that also decides its rank, so a rank and a path cannot disagree, and the shadowed key holds both fields the member line has, so it cannot match another struct's line. The `twin` project grew the cases: the diamond (`a.c.n, b.c.n`), the identical fields (`bd.count, bi.count`), and bounds with a static (`made`) or operator-trait name.
- **Audit round 1 (after the root fix), docs.** The docs and `byName`'s comments said the ambiguous item names the candidates as cove's error does. It names the same candidates, but spelled by the `top` records' containers (`Point::Area`, where the error says `'struct Point' (Area, Size)`) and in the index's sorted order, where the error follows field or bound order. The rule now stated is what the item shows: the paths where they differ, else the containers, in the index's order. Its readers are the completion page, the two comments, `.agents/ssot/` and ARCHITECTURE.md; no code changed, so the tests, which assert the index's order, still hold.
- **Audit round 1 (after the root fix), advisories not taken:** whether a bound's function is callable is decided by `bound_method_call_type` and, for `applies`, by `index.cpp`'s `has_self && callable_on_bound`, two places (base); `parseIndex`'s doc comment wraps unevenly; `->` still lists promoted members and pointer-level methods, which the checker does not reach through `->` (base); `shadowed`, like `scope` and `unreached`, is keyed by the module's file, so a target file matches none (base); `MemberSink` takes `applies` from `own_members` rather than computing it in the sink, as the root fix needed it for bounds.
- **Audit round 2 (after the root fix), records.** `.agents/ssot/editor-index.md` gave the index's order of the ambiguous item to the user's paragraph; it moved to the plan choices. `.agents/ssot/editor-completion.md`'s `member` lines had ten fields (stale since before this plan) and a parameter's lines were bound methods; they read thirteen fields and bounds' functions.
- **Final audit round (after the root fix), comments.** `bound_function`'s doc comment said a call rejects every operator trait's function, where `callable_on_bound` keeps `Ord`'s, and a `test_vscode.sh` comment still said the ambiguous item names the candidates as the checker does; both now say what the code does. Advisory, not taken: `receiver_members`' `Composed` walk mirrors `Checker::next_depth` rather than sharing it, which would move `next_depth` out of `Checker` (it cannot differ on a program the checker accepts); no test asserts a `shadowed` line for a field or swizzle, which the shared `reach` covers through `unreached` lines.
- **Choices accepted by the user (2026-12-23):** where the `test_vscode.sh` block sits (above); an ambiguous group whose paths are all equal, as two traits' methods of one struct, names the containers, as before.
- **Audit round 1, advisories not taken:** `statics_at` passes `Reach::OutOfScope` for a method to skip it; the completion test of `Box<int>::` cannot tell `make` 54:16 from 44:16 by its detail (`test_index.sh` pins the line); `FIELDS` in `index.js` was over 120 columns already; the `member` paragraph of `editor-index.md` on impls that do not apply reads heavily.
