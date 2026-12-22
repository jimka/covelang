# Calls in the Typedef Impls List — Implementation Plan

## Overview

When you hover a typedef, its "Impls in scope:" list ([editors/vscode/index.js:833](editors/vscode/index.js#L833), `typedefLists`) writes each function as `.name` or `Name::name`. `Name` is the typedef's declared name. The final audit of `vector-typedef-hover` found two ways this goes wrong, and both happen in real Cove code:

1. A file that reaches the typedef under another name gets a call it cannot write. With `import shapes as geo;` the list shows `Point::unit`, but the file has to write `geo::Point::unit`. With `import shapes { Point as P };` it has to write `P::unit`.
2. Some listed entries do not call the function they name. In spec 3.4 a call `x.m()` or `T::f()` reaches a swizzle before a method of the same name (step 2), an inherent function before a trait's (step 3), and when two traits in scope define the function, it reaches none of them (step 4). The list still shows `.measure` for a trait's `measure` that an inherent `measure` hides. It shows `.side` for two traits' `side`, which is an error to call that way. It shows `.zy` for a method that `p.zy` never calls, because `p.zy` is the swizzle.

After this plan, each entry is a call the hovering file can write, and that call reaches the function. The rule has two parts:

- The typedef, and a trait when one is needed, are written as the file writes them before `::`. That is the file's own name for the declaration, the name an import gives it, or `m::Name`.
- A function that the plain call does not reach is written by its trait: `Tr::name(p)` for a method, `T::Tr::name` for a static function. A function the file can write no call of is left out.

The compiler adds one index line kind, `unreached`. It names each function that the plain call through a typedef does not reach from a module. The compiler works this out by asking the same lookup the checker asks, once per module. The extension gains `nameBefore`, which writes a declaration as a file writes it before `::`, using the existing `export`, `import`, `binding` and `passes` lines. To do that, `exportsOf` moves from `completion.js` to `index.js`.

**Budget (hard): at most 70 added code lines in `src/` and `editors/` together, and at most 110 with comments and blank lines, measured by the formula in Verification.** About 62 code lines are planned. About 18 of them are moved lines that the formula counts again: `exportsOf` and `swizzle_shaped`.[^budget] If the implementation goes past a limit, stop and report. Do not trim by special cases.

---

## Architecture Decisions

### The compiler says where the plain call misses; it asks the checker's own lookup

`Indexer::alias_lines` ([src/sema/index.cpp:1061](src/sema/index.cpp#L1061)) writes one `alias` line per typedef and impl function. For each such pair, it now also calls `unreached_lines`. That function loops over the program's modules. For each module whose scope holds the function's impl (`impl_in_scope`), it asks `lookup_impl_function(functions, name, module, kind)` ([src/sema/impls.cpp:237](src/sema/impls.cpp#L237)). It writes an `unreached` line when the answer is not this function. The answer may be another function, or none when two traits make the call ambiguous. The checker answers `x.m()` and `T::f` with this same function (`Checker::lookup_type_impls`, [src/sema/check_type.cpp:964](src/sema/check_type.cpp#L964)), so the extension reads the compiler's answer and does not work out spec 3.4 again.[^why-per-module]

Step 2 of spec 3.4 comes before that lookup. For a vector, a swizzle comes before a method of the same name. So for a method of a vector type whose name `swizzle_shaped` accepts, `unreached_lines` writes the line for every module that can call the function, whatever the lookup says. `swizzle_shaped` and `MAX_SWIZZLE_LETTERS` move from `check_expr.cpp`'s unnamed namespace to `src/parse/ast.h`, next to `SWIZZLE_LETTERS`. The checker ([src/sema/check_expr.cpp:2240](src/sema/check_expr.cpp#L2240)) and the indexer then share one definition.[^fields]

The precedent is the `scope` lines ([src/sema/index.cpp:2184](src/sema/index.cpp#L2184)). They also loop over pairs of modules with `impl_in_scope`, and the extension reads them per asking file.

### The extension writes names as the asking file writes them before `::`

`nameBefore(index, file, place)` answers how `file` writes the Cove declaration at `place` in front of `::`, at its top level (spec 2.5). It tries, in order:

1. a name that `file` binds without a qualifier: one of its own declarations (its `export` lines whose place is in `file`), or a name its imports bind (its `import` lines);
2. `m::name`, for the first module name `m` of `file` (its `binding` lines, which sort by name) whose `m::` reaches the declaration (`exportsOf`). A `static` declaration counts here only from a test file.

A bare name that is also one of the file's module names is skipped, because before `::` a module name wins over a type or trait (spec 2.5). If neither step finds a name, the answer is undefined.

| File, and how it reaches `Point` of `shapes` | `nameBefore` for `Point` | for trait `Measure` of `shapes` |
|---|---|---|
| `shapes` itself | `Point` (its own `export` line) | `Measure` |
| `import shapes as geo;` | `geo::Point` | `geo::Measure` |
| `import shapes { Point as P, Measure };` | `P` (`import` line) | `Measure` (`import` line) |
| `import mid;`, where `mid` has `import shapes; export shapes;` | `mid::Point` (`passes` line to `shapes`) | `mid::Measure` |
| `import shapes as geo;` and its own `typedef float<3> geo;`, asked for that `geo` | undefined: `geo` before `::` names the module | |

Both the typedef in `T::name` and the trait in `Tr::name(p)` and `T::Tr::name` are written by `nameBefore`. Hover and completion's item details pass the same `file`, so they show the same text whatever the hovered word says.[^not-hovered-word]

`exportsOf` ([editors/vscode/completion.js:636](editors/vscode/completion.js#L636)) moves unchanged to `index.js`, is exported from there, and `completion.js` imports it. It reads only index lines, and `index.js` cannot require `completion.js`, which requires `index.js`.

### Each entry is the call the file writes, or nothing

An entry of a function listed through typedef `T` (its `alias` line at place `at`), asked from `file`, is chosen like this:

| The function | No `unreached` line for (`file`, `at`, `T`) | An `unreached` line |
|---|---|---|
| a method | `.name` | `Tr::name(p)`, `Tr` = `nameBefore` of its impl's trait |
| a static function | `T::name`, `T` = `nameBefore` of the typedef | `T::Tr::name` |
| either, of an inherent impl | as above | left out: there is no trait to write |
| any, where a name needed above is undefined | left out | left out |

`p` stands for a pointer to the value, as cove's own message for an ambiguous method writes it (`call it as 'Left::side(p)' or 'Right::side(p)'`, [src/sema/check_expr.cpp:2612](src/sema/check_expr.cpp#L2612)). As before, an impl item appears only when at least one of its functions has an entry. So `impl Order for Point` drops out of the list of a file that cannot name `Order`.[^left-out]

---

## Public API

The index gains one line kind (`docs/build/editor-index.md`). Eight fields: `unreached`, the module's file, the function's place (file, line, column) and the typedef's place, both as the function's `alias` line gives them. Example: `unreached|source/main.cove|source/shapes.cove|50|11|source/shapes.cove|4|18`.

`src/parse/ast.h`, moved from `check_expr.cpp`:

```cpp
constexpr size_t MAX_SWIZZLE_LETTERS = 4;
inline bool swizzle_shaped(std::string_view name);
```

`src/sema/index.cpp`, a private member of `Indexer`:

```cpp
void unreached_lines(const SemType *type, const TypeFunctions &functions, const Symbol &function,
                     const std::string &to);
```

`editors/vscode/index.js`:

```js
/** How `file` writes the Cove declaration at `place` before `::`; undefined when it cannot. */
function nameBefore(index, file, place) /* -> string | undefined */

function exportsOf(index, module, done) /* moved from completion.js, unchanged; now exported */
```

`parseIndex`'s result gains `unreached`: a Set of the keys `` `${moduleFile}\n${placeKey(function)}\n${placeKey(typedef)}` ``.

---

## Internal Structure

`unreached_lines`, in outline. Wrap at 120 columns as the file does. `to` is the typedef's place as a target, `NO_TARGET` for a family member's own spelling, which gets no line:

```cpp
void unreached_lines(const SemType *type, const TypeFunctions &functions, const Symbol &function,
                     const std::string &to) {
    bool method = function.decl->has_self;
    bool swizzle = method && type->kind == SemKind::Vector && swizzle_shaped(function.name);
    ImplFunctionKind kind = method ? ImplFunctionKind::Method : ImplFunctionKind::Static;

    for (const auto &module : _program.modules) {
        bool callable = to != NO_TARGET && impl_in_scope(*module, *function.impl->module);

        if (callable && (swizzle || lookup_impl_function(functions, function.name, *module, kind).function != &function)) {
            _sorted.push_back("unreached\t" + module->file->path + '\t' + target_of(function.loc) + '\t' + to + '\n');
        }
    }
}
```

`nameBefore`, in outline:

```js
function nameBefore(index, file, place) {
    const key = placeKey(place);
    const modules = index.bindings.get(file) ?? [];
    const own = (index.exports.get(file) ?? []).filter(e => e.file === file);
    const bare = [...own, ...index.imports.get(file) ?? []]
        .find(e => placeKey(e) === key && !modules.some(m => m.name === e.name));
    const done = new Map();
    const reached = m => [...exportsOf(index, m.file, done).values()]
        .find(e => placeKey(e) === key && (!e.isStatic || index.tests.has(file)));
    const through = modules.find(reached);

    return bare?.name ?? (through && `${through.name}::${reached(through).name}`);
}
```

`typedefLists`'s loop, in outline. `name` replaces the line that read the typedef's declared name (line 851):

```js
    const name = nameBefore(index, file, place); // the typedef as `file` writes it before `::`
    ...
    let head; // the head of the impl of the functions that follow, its `alias` line first by place
    let trait; // that impl's trait as `file` writes it before `::`; null or undefined for none

    for (const at of [...(index.aliases.get(placeKey(place)) ?? [])].sort(byPlace)) {
        const record = scope.includes(at.file) ? declaredAt(index, at) : undefined;
        const called = record && linesOf(at.file)[record.line].slice(record.start, record.end);
        const impl = index.impls.find(i => placeKey(i) === placeKey(at));
        head = impl ? at : head;
        trait = impl ? impl.trait && nameBefore(index, file, impl.trait) : trait;
        const reached = !index.unreached.has(`${file}\n${placeKey(at)}\n${placeKey(place)}`);
        const call = record?.kind === 'method' ? (reached ? `.${called}` : trait && `${trait}::${called}(p)`)
            : name && (reached ? `${name}::${called}` : trait && `${name}::${trait}::${called}`);

        if (['method', 'function'].includes(record?.kind) && !called.startsWith('_') && call) {
            (groups.get(head) ?? groups.set(head, []).get(head)).push(`\`${call}\``);
        }
    }
```

An impl head's own `alias` line sorts before its functions' lines, so `trait` is set before the impl's functions are read. `index.impls` gives an inherent impl a `trait` of null.

---

## Ordered Implementation Steps

1. **`src/parse/ast.h`**: after `SWIZZLE_LETTERS` (line 744), add `MAX_SWIZZLE_LETTERS` and `swizzle_shaped` with their doc comments, moved from [src/sema/check_expr.cpp:41-49](src/sema/check_expr.cpp#L41). Make `swizzle_shaped` `inline`, taking `std::string_view` and comparing with `std::string_view::npos`, as `designator_head` (line 955) is an inline function of this header. Delete both from `check_expr.cpp`. Check: `make`; `grep -n 'swizzle_shaped\|MAX_SWIZZLE_LETTERS' src/sema/check_expr.cpp` shows only uses.
2. **`src/sema/index.cpp`**: add `unreached_lines` after `alias_lines`, as in Internal Structure. Its doc comment: "Keep an `unreached` line for each module that can call `function`, a function of `type`'s impls (spec 3.5), where the call through `to`, a typedef of `type`, does not reach it (spec 3.4): for a vector's method named like a swizzle, which comes first, every such module; else each whose `lookup_impl_function`, which the checker's `x.m()` and `T::f` ask, gives another function of the name and kind, or none for an ambiguous one. None for a typedef without a place." In `alias_lines`' function loop (line 1069), call `unreached_lines(type, functions, *function, to);` after the `alias` line. Include `parse/ast.h` only if `make` says `swizzle_shaped` is undeclared. In `members()`' doc comment (line 136), after "for each typedef that names its type (typedef_names);" add " an `unreached` line where a module's call through such a typedef does not reach a function (unreached_lines);". Check: `make`, then in a directory holding the `calls` project of Expected Behaviour, `build/debug_checked/cove check --index | grep -c '^unreached'` prints a number above 0, and `grep 'unreached.*shapes.cove	29	11'` prints nothing.
3. **`editors/vscode/index.js`** and **`editors/vscode/completion.js`**: move `exportsOf` and its doc comment from `completion.js` (lines 635-649) to `index.js`, after `declaredAt` (line 742). Add it to `index.js`'s `module.exports` (line 875) and to `completion.js`'s `require('./index')` list (line 19). Check: `grep -n 'function exportsOf' editors/vscode/*.js` shows only `index.js`, and `node --check` passes on both files.
4. **`editors/vscode/index.js`**, `parseIndex`: add `unreached: 8` to `FIELDS` (line 27, after `alias: 8`). Declare `const unreached = new Set();` beside `importable` (line 534). Add this handler after `alias` (line 571), wrapped at 120 columns:

    ```js
    unreached: f => unreached.add(`${fileOf(f[1])}\n${placeKey(placeAt(f, 2))}\n${placeKey(placeAt(f, 5))}`),
    ```

    Add `unreached` to the `Object.assign(files, …)` (line 657). In the doc comment, after the `aliases` sentence (line 508), add: "; `unreached`, the Set of the keys `<module file>\n<function's placeKey>\n<typedef's placeKey>` of the impl functions that the module can call but that its call through the typedef does not reach".
5. **`editors/vscode/index.js`**: add `nameBefore` after `exportsOf`, as in Internal Structure. Its doc comment: "How `file` writes the Cove declaration at `place` before `::`, at its top level (spec 2.5): by a name it binds without a qualifier, its own declaration's (its export lines declared in `file`) or one its imports bind (its `import` lines), unless one of its module names is that name, which wins before `::`; else as `m::name` for the first of its module names `m` (its `binding` lines) whose `m::` reaches it (exportsOf), a static one only from a test file; undefined when it can write it neither way."
6. **`editors/vscode/index.js`**, `typedefLists`: change the loop as in Internal Structure. Replace its doc comment's "its head as written with its module, a method as `.name` and a static function as `Name::name`, a `_` name left out" with: "its head as written with its module, and each function as `file` calls it: a method as `.name` and a static function as `T::name`, `T` the typedef as `file` writes it before `::` (nameBefore); one that an `unreached` line names for `file` by its trait, written so too, as `Tr::name(p)` or `T::Tr::name`; one `file` can write no call of, or whose name starts with `_`, left out, and an impl with none left not listed". Check: `node --check editors/vscode/index.js`.
7. **`tests/project/test_vscode.sh`**: after line 1562 (the lanes project's last assertion), add the `calls` project and its assertions from Expected Behaviour. Build it the way the `lanes` project above it is built: its own `registerIndex` store, `update` with the output of `cove check --index`, and the `lanesDocument` and `lanesHover` helpers. Write the hover cases as one array of `[file, lines, line, word, expected]` rows checked in a loop. Above the block, add a comment in the style of the lanes comment: "Each function of a typedef's impls list is written as the hovering file calls it: the typedef and a trait as the file writes them before `::`, a function the plain call does not reach (an `unreached` line) by its trait, and one the file can write no call of left out; completion's item details show the hover's text."
8. **Documents**, per Documentation Impact.
9. Run `make PROFILE=release`, `make lint` and `make test` through the guarded wrapper, then check the size per Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `editors/vscode/index.js` |
| Modify | `editors/vscode/completion.js` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md` |
| Modify | `docs/editors/checking-and-navigation.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The `calls` project of `test_vscode.sh` (unit-testable). Its `cove.project` is `[project]\nname = "calls"\n`. Every file below was compiled with today's release compiler, which builds it with status 0. One call of each form the tables show was compiled in a file of its column, `Left::side(p)` and `shapes::Right::side(p)` among them. Line numbers in the text count from 1; the test's positions count from 0.

`source/traits.cove`:

```cove
/** Lane order. */
trait Order {
    /** The first two lanes, swapped. */
    float<2> yx() const;
}
```

`source/shapes.cove`. Its `measure` of `impl Measure for Point` is at line 50, column 11. Its typedef `Point` is at line 4, column 18. Its inherent `measure` is at line 29, column 11, and its `zy` at line 44, column 14:

```cove
import traits { Order };

/** A point in space. */
typedef float<3> Point;

/** A value with a size. */
trait Measure {
    /** The size. */
    float measure() const;

    /** A unit value. */
    static Self unit();
}

/** One side. */
trait Left {
    /** Which side. */
    int side() const;
}

/** The other side. */
trait Right {
    /** Which side. */
    int side() const;
}

impl Point {
    /** The size, by the first lane. */
    float measure() const {
        return self.x;
    }

    /** The unit point. */
    static Point unit() {
        return (Point){ 1, 1, 1 };
    }

    /** The sum. */
    float sum() const {
        return self.x + self.y + self.z;
    }

    /** The last two lanes, reversed. */
    float<2> zy() const {
        return self.zy;
    }
}

impl Measure for Point {
    float measure() const {
        return self.y;
    }

    static Point unit() {
        return (Point){ 2, 2, 2 };
    }
}

impl Left for Point {
    int side() const {
        return 0;
    }
}

impl Right for Point {
    int side() const {
        return 1;
    }
}

impl Order for Point {
    float<2> yx() const {
        return self.yx;
    }
}
```

`source/mid.cove` is `import shapes;`, a blank line and `export shapes;`. `source/through.cove`:

```cove
import mid;

/** A unit sum. */
float unit_sum() {
    mid::Point p = mid::Point::unit();

    return p.sum() + mid::Measure::measure(&p);
}
```

`source/renamed.cove`:

```cove
import shapes { Point as P, Measure };

/** A sum. */
float total(P p) {
    return P::Measure::unit().x + Measure::measure(&p) + P::unit().x;
}
```

`source/main.cove`:

```cove
import shapes as geo;
import renamed;
import through;

/** The same type, named like the module. */
typedef float<3> geo;

int main() {
    geo::Point p = geo::Point::unit();
    geo::Point q = geo::Point::geo::Measure::unit();
    geo g = p;
    float m = geo::Measure::measure(&p) + p.measure() + g.sum() + through::unit_sum();
    int s = geo::Left::side(&p) + geo::Right::side(&q);
    float<2> o = p.yx;
    float<2> z = p.zy;

    return (int)(m + o.x + z.x) + s;
}
```

The grid: one column per way of reaching the typedef, one row per kind of function. Each cell is the entry in the hover's impls list, and "out" means left out:

| Function | `shapes`, `Point` at test line 3 | `main`, `Point` at line 8 | `renamed`, `P` at line 3 | `through`, `Point` at line 4 | `main`, its own `geo` at line 10 |
|---|---|---|---|---|---|
| inherent method `sum` | `.sum` | `.sum` | `.sum` | `.sum` | `.sum` |
| inherent method `measure` | `.measure` | `.measure` | `.measure` | `.measure` | `.measure` |
| inherent static `unit` | `Point::unit` | `geo::Point::unit` | `P::unit` | `mid::Point::unit` | out: `geo::` names the module |
| `Measure`'s `measure`, hidden by the inherent one | `Measure::measure(p)` | `geo::Measure::measure(p)` | `Measure::measure(p)` | `mid::Measure::measure(p)` | `geo::Measure::measure(p)` |
| `Measure`'s static `unit`, hidden by the inherent one | `Point::Measure::unit` | `geo::Point::geo::Measure::unit` | `P::Measure::unit` | `mid::Point::mid::Measure::unit` | out |
| `Left`'s and `Right`'s `side`, ambiguous | `Left::side(p)`, `Right::side(p)` | `geo::Left::side(p)`, `geo::Right::side(p)` | `shapes::Left::side(p)`, `shapes::Right::side(p)` | `mid::Left::side(p)`, `mid::Right::side(p)` | `geo::Left::side(p)`, `geo::Right::side(p)` |
| `Order`'s `yx`, after the swizzle `.yx` | `Order::yx(p)` | out: `Order` cannot be named | out | out | out |
| inherent `zy`, after the swizzle `.zy` | out | out | out | out | out |

So the hover on `Point` in `shapes.cove` ends with:

```text
Impls in scope:
- `impl Point`, `shapes`: `.measure`, `Point::unit`, `.sum`
- `impl Measure for Point`, `shapes`: `Measure::measure(p)`, `Point::Measure::unit`
- `impl Left for Point`, `shapes`: `Left::side(p)`
- `impl Right for Point`, `shapes`: `Right::side(p)`
- `impl Order for Point`, `shapes`: `Order::yx(p)`
```

and the hover on `geo` in `main.cove`'s line 10 ends with:

```text
Impls in scope:
- `impl Point`, `shapes`: `.measure`, `.sum`
- `impl Measure for Point`, `shapes`: `geo::Measure::measure(p)`
- `impl Left for Point`, `shapes`: `geo::Left::side(p)`
- `impl Right for Point`, `shapes`: `geo::Right::side(p)`
```

The other three columns follow the same layout: four items, without `impl Order for Point`. In each test row, the hover's text ends with `` `Impls in scope:\n${items}` ``, the items joined by `\n`.

More cases (unit-testable, in the same block):

- Completion at `main.cove`'s line 8, character 11, just after `    geo::Po`, offers the item `Point`. Its resolved documentation equals the text after the code block of the hover on `Point` at line 8: `hover.split('```').at(-1).trim()`.
- The index text holds the line `unreached\tsource/main.cove\tsource/shapes.cove\t50\t11\tsource/shapes.cove\t4\t18` and the line `unreached\tsource/shapes.cove\tsource/shapes.cove\t44\t14\tsource/shapes.cove\t4\t18`. It holds no `unreached` line at `source/shapes.cove\t29\t11` (the inherent `measure`) or `source/shapes.cove\t39\t11` (`sum`).
- The `lanes` project's assertions pass unchanged. Its files write each name as they declare it or as an import list binds it, and no function there has a rival.

Manual case, with `make vscode` and `build/cove.vsix` installed: in a file with `import std::math as m;`, hovering `Mat4f` in `m::Mat4f` lists `m::Mat4f::identity` and the others written with `m::`.

---

## Verification

- `make`, `make PROFILE=release` and `make lint` pass.
- `make test`, through the guarded wrapper, passes: `test_vscode.sh` with the `calls` and `lanes` projects, and `test_index.sh` unchanged.
- `grep -rn 'swizzle_shaped' src/` shows its definition only in `src/parse/ast.h`. `grep -n 'function exportsOf' editors/vscode/*.js` shows only `index.js`.
- Size: `git diff main -- src/ editors/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 70; the same command without the `grep -v` step prints at most 110.
- Manual: the case of Expected Behaviour in VS Code.

---

## Documentation Impact

No language rule changes, so the spec, the tour, the rationale, `docs/from-c.md`, the README and `docs/conventions.md` stay as they are.

- `docs/build/editor-index.md`: line 86's list of sorted lines gets `` `unreached`, `` before `` `untyped` ``. After the `alias` example (line 192), add a paragraph: "An `unreached` line, eight fields, gives each impl function of an `alias` line that a module can call ([spec 3.5](../spec/3-impl-blocks-and-traits.md#35-impls-across-modules)) but that the call written through the typedef does not reach there ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)): `unreached`, the module's file, then the function's place and the typedef's, as the `alias` line gives them. The call is `x.name()` on a value of the typedef's type for a method and `T::name()` for a static function. It reaches something else when a swizzle comes first, for a vector's method named like one, when an inherent function of the name and kind in the module's scope comes first, for a trait's function, or when two traits' functions of the name in its scope make the call ambiguous. A typedef without a place has none. The VS Code extension's hover then writes the function by its trait, as `Measure::measure(p)`. For `impl Measure for Point`'s `measure` at line 50 of `source/shapes.cove`, which an inherent `measure` hides, with `typedef float<3> Point;` on its line 4, and `source/main.cove` importing `shapes`:", followed by a `text` block holding `unreached|source/main.cove|source/shapes.cove|50|11|source/shapes.cove|4|18`.
- `docs/editors/checking-and-navigation.md:27` (the Hover row): replace "with its module and its functions, as `.name` for a method and `Name::name` for a static function;" with "with its module and the calls the file can write of its functions: `.name` for a method and `T::name` for a static function, `T` the typedef as the file writes it before `::`, by its own name, the name an import gives it or `m::Name`; a trait's function that such a call does not reach there, because a swizzle, an inherent function or another trait's function of the name comes first, as `Tr::name(p)` or `T::Tr::name`, the trait written as the file writes it; a function the file can write no call of is left out;".
- `ARCHITECTURE.md` item 7 (line 11): in the list of sorted lines, change "`type`, `untyped` and `value` lines" to "`type`, `unreached` (`Indexer::unreached_lines`, beside each function's `alias` line: each module whose scope holds the function (`impl_in_scope`) where `lookup_impl_function`, which the checker's `x.m()` and `T::f` ask, answers otherwise, and for a vector's method that `swizzle_shaped` takes for a swizzle every such module; none for a typedef without a place), `untyped` and `value` lines". Item 9 (line 14): after "from the `alias` lines `parseIndex` reads into `aliases`, a function only, `_` names left out, sorted by place;" add " each written as the asking file calls it, the typedef and an impl's trait as `nameBefore` writes them before `::` (the file's own declaration's or an `import` line's name, unless a `binding` line's module name takes it, else `m::name` through the first module name whose `m::` reaches it, by `exportsOf`, which `completion.js` imports from `index.js`), a function an `unreached` line names for the file by its trait, as `Tr::name(p)` or `T::Tr::name`, one with no call it can write left out;".
- `.agents/ssot/editor-index.md`: after "## Plan choices of vector-typedef-hover" (line 59) and its paragraph, add "## Plan choices of hover-list-calls" with: "Not the user's; open to change (`plans/hover-list-calls.md`, 2026-12-22): each entry of a typedef's impls list is a call the asking file can write that reaches the function; the typedef and a trait written as the file writes them before `::` (`nameBefore`: its own or an import's name unless a module name of the file takes it, else `m::name` through the first module name that reaches it), not as the hovered word is spelled, so hover and completion agree; the compiler writes an `unreached` line where the plain call through a typedef misses a function, from `lookup_impl_function` per module and the swizzle rule, and the extension writes such a function as `Tr::name(p)` or `T::Tr::name`, `p` as cove's messages write it; a function the file can write no call of left out, an impl with none left not listed." In "## Known gaps", extend the "Typedef hover" item with: "Its calls are written as the file's top level writes names, so a local that hides the typedef or a trait in a block is not taken into account. A C struct whose impls are written on a declaration of its tag that another C file defines (spec 2.4), where that definition has a field named like one of their methods, still lists the method as `.name`, which reaches the field (left by the 2026-12-03 stopping rule). An inherent method of a vector type named like a swizzle, which no call reaches, is left out, as the compiler accepts it without a word."
- `.agents/ssot/README.md:90` (the Editor index line): after "a top-level typedef's hover lists a vector's lanes or a matrix's columns and the impls in scope through it (2026-12-20)" add ", each function as the asking file can call it (2026-12-22)".

---

## Potential Challenges

- `index.unreached` keys start with the absolute file that `fileOf` gives, and `typedefLists` gets `document.uri.fsPath`. The `scopes` lookup in the same function already relies on the two agreeing.
- `swizzle_shaped` now takes `std::string_view`. Its callers in `check_expr.cpp` pass `std::string`, which converts on its own. `MAX_SWIZZLE_LETTERS` keeps its uses at lines 2361 and 2368.
- `unreached_lines` runs once per module for each `alias` function. On `tests/std` that is about 3,500 functions times 106 modules, and each step is a hash lookup and a scan of the module's imports.[^cost]
- The test's `geo` typedef in `main.cove` has the same type as `Point`, so it gets the same impls and its own `unreached` lines. Its column of the grid is the case where the typedef cannot be named before `::`.

---

## Critical Files

- `editors/vscode/index.js`: `typedefLists` (line 833), `docTextOf` (line 768), `declaredAt` (line 739), `parseIndex` (line 510) and `FIELDS` (line 27).
- `editors/vscode/completion.js`: `exportsOf` (line 636) and `reachedNames` (line 548), which reads `m::` the way `nameBefore` does.
- `src/sema/index.cpp`: `alias_lines` (line 1061), `typedef_names` (line 1112), and the `scope` lines of `write_index` (line 2184), the precedent.
- `src/sema/impls.cpp`: `lookup_impl_function` (line 237); `src/sema/check_type.cpp`: `lookup_type_impls` and `lookup_impl_member` (lines 964-982); `src/sema/check_expr.cpp`: the swizzle step (line 2240).
- `docs/spec/3-impl-blocks-and-traits.md` 3.4 (Calls) and 3.5 (Scope), `docs/spec/2-modules.md` 2.5 (Qualified names).
- `docs/build/editor-index.md`: the `alias` line (line 188), the `export` and `passes` lines (line 269), and the `binding` and `import` lines (line 293).
- `tests/project/test_vscode.sh`: the `lanes` project (line 1492).

---

## Non-Goals

- Making an inherent method of a vector type named like a swizzle an error, as spec 3.4 makes a method named like a field. That changes the language. The list leaves such a method out, and the report asks the user.
- `cove check` accepts `p.zy()`, a call of the vector that the swizzle gives, which the C compiler then rejects. This is a checker gap of its own, named in the report.
- Methods that a pointer typedef reaches through auto-deref, and promoted methods (spec 5), stay unlisted, as before.
- Completion after `.` (`membersAt`) still offers one item per name, the first by rank, also for a name two traits define. Its keys are type numbers, not typedefs, so `unreached` lines do not apply there.
- `cove query`, which reads `alias` lines, does not change.

---

## Notes

[^budget]: Code lines planned. `src/parse/ast.h` 5, moved from `check_expr.cpp`, which loses them. `src/sema/index.cpp`: `unreached_lines` 14 and its call 1. `editors/vscode/index.js`: `exportsOf` 13, moved from `completion.js`; `nameBefore` 11; `typedefLists` about 10 changed or added; `parseIndex` 5 (`FIELDS`, the Set, the handler over two lines, `Object.assign`); `module.exports` 1. `editors/vscode/completion.js`: the `require` line, 1 or 2. That is about 62 in all, and about 95 with the doc comments of `unreached_lines` and `nameBefore`, the longer ones of `typedefLists` and `parseIndex`, and blank lines.

[^why-per-module]: Whether `x.m()` reaches a trait's `m` depends on which impls the calling module can see: an inherent `m` in another module hides it only where that module's impls are in scope. A compiler answer independent of the module would need the extension to combine it with the `scope` lines under the rule of spec 3.4 steps 3 and 4, a second copy of `lookup_impl_function` in JavaScript. Asking the lookup once per module keeps the rule in one place. The lines are few: a function gets one only where a rival exists, and std defines no such pair today.

[^fields]: Step 2 also lets a field come before a method of its name. Spec 3.4 makes that an error for a struct's own fields (`Checker::check_field_clashes`, src/sema/check_impl.cpp:238), so in Cove code it occurs only for impls written on a C tag's declaration whose definition in another C file has such a field. That is rare C, recorded as a known gap under the 2026-12-03 stopping rule rather than handled.

[^not-hovered-word]: Writing the typedef from the hovered word was considered. Hover would read the `m::` before the word, completion would pass the qualifier typed before the cursor, and a word in an import list renamed with `as` would need the alias instead. The trait in `Tr::name(p)` is not the hovered word, so it needs `nameBefore` anyway, and one function for both names gives hover and completion one answer.

[^left-out]: A trait's function that the plain call does not reach, in a file that cannot name the trait, has no call there without a new import. An inherent vector method named like a swizzle has no call anywhere. Writing a note in place of a call ("hidden by…") was not chosen: the list's items are calls, and the impl heads still show which impls are in scope.

[^cost]: The `scope` lines already call `impl_in_scope` for every pair of modules. `cove check --tests --index` of `tests/std` with the release build writes 3,469 `alias` lines over 106 modules, about 370,000 steps, a few milliseconds against the check's 17 seconds. A project that imports a few std modules has far fewer. An earlier draft looked up only functions that share a name with another of their type, which needs a count per function; it was dropped as not worth its lines.
