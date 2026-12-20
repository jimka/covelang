---
depends-on: [builtin-hover]
---

# Hover for Vector Typedefs — Implementation Plan

## Overview

Hovering `Vec4f` today shows its line and its trailing comment, `4 `float` lanes, 16 bytes`. The facts of the group comments above each block of `lib/std/types/vector.cove` never reach hover, and nothing says what a value of the type can do. After this plan, hover on a typedef of a Cove file's top level shows two lists generated from the index after its doc comment, as `memberList` generates "Fields:" for a struct ([editors/vscode/index.js:781](editors/vscode/index.js#L781)). The first list says, for a vector, how its lanes are named and what its operators do (spec 7.11), and for a matrix, its columns and operators (spec 7.17). The second list is the impls in scope, each with its module and its functions, such as std::math's `FloatVector` methods on `Vec4f`. The same text shows in completion's item details. Separately, every typedef of `std::types::vector` gets a fuller doc comment that says what the name is for, as the user decided.

The compiler change is one condition. A typedef's `top` record now carries the type it names as its detail, as a block-scope typedef's `decl` record already does ([src/sema/index.cpp:1351](src/sema/index.cpp#L1351)). The extension reads the existing `alias` lines, which link each impl function to each typedef that names its type, and the existing `scope` lines, which say whose impls a file can call (spec 3.5). `editors/vscode/index.js` gains `typedefLists`, `docTextOf` and `itemsFrom` take the asking file, and `lib/std/types/vector.cove` gets the new doc comments.

**Budget (hard): at most 55 added code lines in `src/` and `editors/` together, and at most 85 with comments and blank lines.** About 46 code lines are planned.[^budget] The doc comments of `vector.cove` are documentation and not counted. If the implementation passes a limit, stop and report instead of trimming by special cases.

This plan must land after `plans/builtin-hover.md`. Neither needs the other's code, but both edit the same lines of `docs/editors/checking-and-navigation.md` (the Hover row), `ARCHITECTURE.md` item 9 and `.agents/ssot/editor-index.md` and its index line.[^order]

---

## Architecture Decisions

### Generated lists after the doc comment, as `memberList` does

`docTextOf` ([editors/vscode/index.js:761](editors/vscode/index.js#L761)) appends a new function's result, `typedefLists`, after `memberList`'s. The precedent is `memberList` itself: a list generated from index records, so it cannot drift from the code, and shown by hover and completion alike. `docs/conventions.md` already states the rule this follows: a type's doc comment does not list its members, because the editor generates the list.

### One rule for every top-level typedef, by the kind of type it names

`typedefLists` applies to a `top` record of kind `type`, any module's, std's or the user's. It does not apply to a block-scope typedef, a C typedef from a header, or a vector type written out as `float<4>`.[^scope-of-rule] By the typedef's type:

- A vector gets the lanes list: its lane count and lane type, `.x` to `.w` or `[0]` to `[n-1]`, the swizzle rule, and the operator rule.
- A matrix gets the columns list: its column count and column type, `[0]` to `[c-1]`, and the operator rule.
- Every typedef, a vector's, a matrix's, a struct's or any other, gets the impls list when an impl in scope names its type.

The lists say nothing of storage or size. The doc comments carry those facts, which depend on the lane type's size.[^no-sizes]

### The type comes from the `top` record's detail, which the compiler now fills

`Indexer::declare` writes the detail of a module-level symbol's `top` record only for a function. It now writes it for a typedef too, `described(type)`, the type that a block-scope typedef's `decl` record already carries ([src/sema/index.cpp:1344](src/sema/index.cpp#L1344)). The extension reads a vector or a matrix from that spelling with one pattern, `/^([a-z ]+)<(\d+)(?:,(\d+))?>$/`. The pattern reads a format the spec fixes: messages write a vector as its lane type's built-in name and its count (spec 7.11, Types) and a matrix as `float<3,4>` (spec 7.17, Types).[^spelling]

| `top` record's detail | What the pattern gives |
|---|---|
| `float<3>` | a vector: lane `float`, count 3 |
| `unsigned char<16>` (for `uint8_t<16>`) | a vector: lane `unsigned char`, count 16 |
| `double<4,3>` | a matrix: element `double`, 4 columns of `double<3>` |
| `struct Point`, `int *`, `float<4> *`, `int (int)` | no match: no lanes or columns list |

### Impls from the `alias` lines, filtered by the `scope` lines

The impls list reads the `alias` lines whose typedef place is the hovered typedef's. The compiler writes one `alias` line at each impl's head and at each of its functions for each typedef that names the impl's type, less what the type's own impls hide. `cove query` already reads these lines, so that `Vec3f::sum` names the function ([src/sema/query.cpp:197](src/sema/query.cpp#L197)). `parseIndex` has not read them until now. An impl function is listed only when its file is among the asking file's `scope` lines, as completion's `membersAt` offers a method ([editors/vscode/completion.js:475](editors/vscode/completion.js#L475)) and `staticNames` a static function ([editors/vscode/completion.js:517](editors/vscode/completion.js#L517)).[^why-alias]

Each item of the list is one impl: `impl <Trait> for <Name>` or `impl <Name>`, then its module from the `module` lines, then its functions. A method is written `.name` and a static function `Name::name`, as each is called. A function whose name starts with `_` is left out, as `memberList` leaves out a `_` field. The impls come in the order of their files' paths, and each impl's functions in the order of their lines, since the index sorts its `alias` lines as text, not by place.

| `alias` line's function | Its `top` record | In the asking file's scope | Result |
|---|---|---|---|
| `std/math.cove` 744:18, `Vec4f::FloatVector` | method `dot` | yes | `.dot` under `` `impl FloatVector for Vec4f`, `std::math` `` |
| a function of `impl Mat4f`, `Mat4f` | function `identity` | yes | `Mat4f::identity` under `` `impl Mat4f`, `std::math` `` |
| the impl's head, `std/math.cove` 743:22 | none: a `use` record is there | | not listed |
| `_half` in `impl Point` | method `_half` | yes | not listed |
| `doubled` in a module the file does not import | method `doubled` | no | not listed |

### `docTextOf` and `itemsFrom` take the asking file

`docTextOf(index, place, linesOf, named, file)` gets a fifth parameter, the file whose hover or completion asks, for the scope test. `hoverAt` passes `document.uri.fsPath`. `itemsFrom(index, names, space, file)` in `completion.js` gets the same, and each of its five callers passes its document's file, so that completion's item details show what hover shows.

### `std::types::vector`'s doc comments: a `/** … */` block above each typedef

Each of the 32 typedefs of `vector.cove` gets a `/** … */` doc comment above it, replacing its trailing `//` comment. A blank line separates each typedef from the next doc comment. The texts are in [Addendum: Vector Doc Comments](#addendum-vector-doc-comments). Each says what the name is for, its size in bytes, that a 3-lane vector is stored as 4 lanes, which comparisons give it as their lane mask, which register holds it, and which other name is the same type. The group comments above each block stay as they are, notes for maintainers.[^layout] `docs/conventions.md` keeps the trailing comment for a one-line declaration in a group, now "when one line says enough".

`lib/std/types/matrix.cove` keeps its doc comments: they already say each shape's columns, rows and bytes.

---

## Public API

The extension's functions, `editors/vscode/index.js` (`docTextOf` stays exported):

```js
/** The lists a typedef of a Cove file's top level shows after its doc comment; '' for anything else. */
function typedefLists(index, place, linesOf, file) /* -> string */

function docTextOf(index, place, linesOf, named, file) /* -> string; `file` is new */
```

`parseIndex`'s result gains `aliases`: a Map from the placeKey of a typedef's place to the functions and heads of the impls it names, each `{ file, line, character, impl }`, `impl` the impl as the typedef spells it (`Vec4f` or `Vec4f::FloatVector`).

`editors/vscode/completion.js`:

```js
function itemsFrom(index, names, space, file) /* `file` is new: the document's file */
```

The index's `top` line for a typedef: its tenth field, the detail, is the type the typedef names, as cove's messages spell it. Before: `top|source/main.cove|3|15|6|type|source/main.cove|3|15|||`. After: `top|source/main.cove|3|15|6|type|source/main.cove|3|15|struct Point||`.

---

## Internal Structure

The output format, for the test project of Expected Behaviour. Each list is a heading line and `- ` items, joined by `\n`; the two lists are joined by `\n\n`, and `docTextOf` joins the result after the doc comment and `memberList`'s with `\n\n`:

| Typedef | Lines |
|---|---|
| `float<3>` (Point) | ``Vector of 3 `float` lanes:`` / ``- `.x`, `.y`, `.z`, or `[0]` to `[2]`; a swizzle such as `.zyx` names 1 to 4 of them (spec 7.11)`` / ``- C's operators act lane by lane, `<`, `<=`, `>` and `>=` giving a lane mask; `==` and `!=` give one `bool` `` |
| `float<8>` (Wide) | ``Vector of 8 `float` lanes:`` / ``- `[0]` to `[7]`; no swizzles past 4 lanes (spec 7.11)`` / the same operator line |
| `double<4,3>` (Frame) | ``Matrix of 4 `double<3>` columns:`` / ``- `[0]` to `[3]`, each a vector, `[c][r]` an element (spec 7.17)`` / ``- `*` with a matrix or a vector is the product; `+` and `-` between matrices, and `+`, `-`, `*` and `/` with a scalar, act element by element`` |
| impls in scope | ``Impls in scope:`` / ``- `impl Point`, `shapes`: `.sum`, `Point::origin` `` |

The swizzle example is the lane letters reversed: `.yx` for 2 lanes, `.zyx` for 3, `.wzyx` for 4, `.x` for 1. A count of 4 or fewer gets the swizzle line, a larger count the `no swizzles` line.

`typedefLists`, in outline (keep this shape; wrap lines at 120 columns as the file does):

```js
function typedefLists(index, place, linesOf, file) {
    const typedef = declaredAt(index, place);

    if (typedef?.role !== 'top' || typedef.kind !== 'type') {
        return '';
    }

    const [, lane, count, rows] = /^([a-z ]+)<(\d+)(?:,(\d+))?>$/.exec(typedef.detail) ?? [];
    const indexes = `\`[0]\` to \`[${count - 1}]\``;
    const letters = [...'xyzw'].slice(0, Number(count));
    const lanes = Number(count) <= 4 ? `- ${letters.map(l => `\`.${l}\``).join(', ')}, or ${indexes}; a swizzle ` +
        `such as \`.${[...letters].reverse().join('')}\` names 1 to 4 of them (spec 7.11)`
        : `- ${indexes}; no swizzles past 4 lanes (spec 7.11)`;
    const shape = rows ? [`Matrix of ${count} \`${lane}<${rows}>\` columns:`, /* columns line */, /* operator line */]
        : lane ? [`Vector of ${count} \`${lane}\` lanes:`, lanes, /* operator line */] : [];
    const name = linesOf(place.file)[typedef.line].slice(typedef.start, typedef.end);
    const scope = index.scopes.get(file) ?? [];
    const groups = new Map(); // each impl's item text -> its functions as called
    const byPlace = (a, b) => a.file.localeCompare(b.file) || a.line - b.line || a.character - b.character;

    for (const at of [...(index.aliases.get(placeKey(place)) ?? [])].sort(byPlace)) {
        const record = scope.includes(at.file) ? declaredAt(index, at) : undefined;
        const called = record && linesOf(at.file)[record.line].slice(record.start, record.end);

        if (['method', 'function'].includes(record?.kind) && !called.startsWith('_')) {
            const trait = at.impl.split('::')[1];
            const key = `\`impl ${trait ? `${trait} for ` : ''}${name}\`, \`${index.modules.get(at.file)}\``;
            (groups.get(key) ?? groups.set(key, []).get(key))
                .push(record.kind === 'method' ? `\`.${called}\`` : `\`${name}::${called}\``);
        }
    }

    const impls = [...groups].map(([key, names]) => `- ${key}: ${names.join(', ')}`);

    return [shape.join('\n'), impls.length ? ['Impls in scope:', ...impls].join('\n') : '']
        .filter(Boolean).join('\n\n');
}
```

`declaredAt` ([editors/vscode/index.js:734](editors/vscode/index.js#L734)) skips `use` records, so an impl head's `alias` line, whose place holds a `use` of the type, finds no record and is skipped.

---

## Ordered Implementation Steps

1. **`src/sema/index.cpp`**: in `Indexer::declare`, change line 1351 to give a typedef its type too: `std::string detail = sym->kind == SymbolKind::Function || sym->kind == SymbolKind::Typedef ? described(type) : "";`, and pass `detail` to `record` in the next line. Wrap at 120 columns. In its doc comment ([src/sema/index.cpp:1332](src/sema/index.cpp#L1332)), "with a function's type, `type`, as its detail" becomes "with a function's or a typedef's type, `type`, as its detail". Check: `make`, then `build/debug_checked/cove check --index` in a directory holding `typedef float<4,4> M;` and a `main` prints a `top` line ending `|type|<file>|1|20|float<4,4>||` (tabs for `|`).
2. **`editors/vscode/index.js`**, `parseIndex` ([editors/vscode/index.js:506](editors/vscode/index.js#L506)): add `alias: 8` to `FIELDS` (line 27); add `aliases` as one more `new Map()` in the `[values, named, cdocs, wordDocs, designates, macroCalls]` list (line 531); add the handler `alias: f => add(aliases, placeKey(placeAt(f, 4)), { ...placeAt(f, 1), impl: f[7] }),` beside `implements` (line 566); add `aliases` to the `Object.assign(files, …)` (line 649). In `parseIndex`'s doc comment, after `` `wordDocs`, from a word's key to its text`` add: "; `aliases`, from the placeKey of a typedef to the heads and functions of the impls that name its type through it, each a place with `impl`, the impl as the typedef spells it".
3. **`editors/vscode/index.js`**: add `typedefLists` after `memberList`, as in Internal Structure, with the column and operator lines of its table. Its doc comment: "The lists a typedef of a Cove file's top level shows after its doc comment, generated from the index: for a vector, how its lanes are named and what its operators do (spec 7.11), and for a matrix, its columns and operators (spec 7.17), told from the type its `top` record's detail spells as cove's messages do, `float<4>` or `float<3,4>`; then `Impls in scope:`, each impl that names its type through it (its `alias` lines) whose functions `file` can call (its `scope` lines, spec 3.5), with its module, a method as `.name` and a static function as `Name::name`, a `_` name left out, in the order of their files and lines. '' for anything else, or a typedef with neither list. @param file - the file whose hover or completion asks."
4. **`editors/vscode/index.js`**: `docTextOf` takes `file` as a fifth parameter and returns `[own, from, memberList(index, place, linesOf), typedefLists(index, place, linesOf, file)].filter(Boolean).join('\n\n')`. Its doc comment adds "; for a typedef of a Cove file's top level, then its lists (typedefLists)" and `@param file - the file whose hover or completion asks.` In `hoverAt` (line 384) pass `document.uri.fsPath` as the fifth argument. In `hover`'s doc comment ([editors/vscode/index.js:350](editors/vscode/index.js#L350)) nothing changes: it already says "the declaration's doc comment", which `docTextOf` composes.
5. **`editors/vscode/completion.js`**: `itemsFrom(index, names, space, file)` passes `file` to `docTextOf` (line 174); its doc comment adds "@param file - the document's file, whose scope decides the impls hover's text lists." Each caller passes its document's file: `complete` (line 145) `file`; `importItems` (line 220) and `exportItems` (line 250) `file`, which each declares; `exportNames` (line 265) `file`; `listItems` (line 433) `document.uri.fsPath`. Check: `grep -n 'itemsFrom(' editors/vscode/completion.js` — every call has four arguments.
6. **`lib/std/types/vector.cove`**: replace each typedef's trailing comment with the doc comment of [Addendum: Vector Doc Comments](#addendum-vector-doc-comments), a `/** … */` block directly above it, on one line when it fits in 120 columns, else as ` * ` lines between `/**` and ` */`. Put a blank line between one typedef and the next doc comment. Keep the license header, the module doc comment, the import and the three group comments, each followed by its blank line. Check: `build/debug_checked/cove check lib/std/types/vector.cove` passes, and `python3 tools/docs/gen_api.py --doc-format build/debug_checked/cove std::types::vector` prints nothing.
7. **`tests/project/test_index.sh`**: in the `eb` section, add `'top|source/main.cove|3|15|6|type|source/main.cove|3|15|struct Point||' \` as the first line of the `for line in` list (line 1178), and extend the section's comment (line 1126) with "; a typedef's `top` line has the type it names as its detail".
8. **`tests/project/test_vscode.sh`**: (a) change the assertion at line 1357 to `assert.strictEqual(recordOf('top', 33, 'Twice').detail, 'int (int)');`, and in the comment at line 1349, "but none for a typedef of a function type" becomes "and a typedef's the type it names, a function type too". (b) After line 1485 (`assert.strictEqual(documentation('    tally::', 'Tally'), tallyFields);`), add the `lanes` project and its assertions of Expected Behaviour, built as the `tally` project above it is: its own `registerIndex` store, `update` with the index of `cove check --index`, and a document object per file.
9. **`make PROFILE=release`, then `make PROFILE=release api-docs`**: rewrites `docs/api/std/types/vector.md` from the new doc comments. Check: `git status docs/api` lists only pages whose text or line links changed, and `docs/api/std/types/vector.md` shows the new texts.
10. **Documents**, per Documentation Impact.
11. Run `make lint` and `make test` through the guarded wrapper, and check the size per Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/index.cpp` |
| Modify | `editors/vscode/index.js` |
| Modify | `editors/vscode/completion.js` |
| Modify | `lib/std/types/vector.cove` |
| Modify | `docs/api/std/types/vector.md` (written by `make api-docs`, with any other page it rewrites) |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md` |
| Modify | `docs/editors/checking-and-navigation.md` |
| Modify | `docs/editors/imports-and-completion.md` |
| Modify | `docs/conventions.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md` |
| Modify | `.agents/ssot/type-names.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The `lanes` project of `test_vscode.sh` (unit-testable). It was checked with today's compiler, which prints its index with status 0 and these `alias` and `scope` lines. `source/shapes.cove`:

```cove
/** A point in space. */
typedef float<3> Point;
typedef float<8> Wide;        // eight lanes
typedef double<4,3> Frame;    // a frame

impl Point {
    /** The sum of the lanes. */
    float sum() const {
        return self.x + self.y + self.z;
    }

    /** The origin. */
    static Point origin() {
        return (Point){};
    }

    /** Half the first lane. */
    float _half() const {
        return self.x / 2;
    }
}
```

`source/extra.cove`, whose impl `main.cove` cannot call, since only `helper` imports `extra` and does not re-export it:

```cove
import shapes { Point };

impl Point {
    /** Twice the sum. */
    float doubled() const {
        return 2 * self.sum();
    }
}
```

`source/helper.cove` is `import extra;`, a blank line and `/** One. */` above `int one() {\n    return 1;\n}`. `source/main.cove`, lines numbered from 0 as the test's positions are:

```cove
import shapes { Point, Wide, Frame };
import helper;

int main() {
    Point p = Point::origin();
    Wide w = {};
    Frame f = {};

    return (int)(p.sum() + w[0] + f[0][0]) + helper::one() - 1;
}
```

With `ops` for the operator line, ``- C's operators act lane by lane, `<`, `<=`, `>` and `>=` giving a lane mask; `==` and `!=` give one `bool` ``:

| Case | Hover's text ends with |
|---|---|
| `Point` on main's line 4: a 3-lane vector, `.sum` and `origin` in scope, `doubled` not in scope, `_half` left out | ``A point in space.\n\nVector of 3 `float` lanes:\n- `.x`, `.y`, `.z`, or `[0]` to `[2]`; a swizzle such as `.zyx` names 1 to 4 of them (spec 7.11)\n`` + `ops` + ``\n\nImpls in scope:\n- `impl Point`, `shapes`: `.sum`, `Point::origin` `` |
| `Wide` on main's line 5: 8 lanes, no impl | ``eight lanes\n\nVector of 8 `float` lanes:\n- `[0]` to `[7]`; no swizzles past 4 lanes (spec 7.11)\n`` + `ops` |
| `Frame` on main's line 6: a matrix with 3-row columns, no impl | ``a frame\n\nMatrix of 4 `double<3>` columns:\n- `[0]` to `[3]`, each a vector, `[c][r]` an element (spec 7.17)\n- `*` with a matrix or a vector is the product; `+` and `-` between matrices, and `+`, `-`, `*` and `/` with a scalar, act element by element`` |
| `Point` in `extra.cove`'s line 0: both impls in scope, by file path | ``Impls in scope:\n- `impl Point`, `extra`: `.doubled`\n- `impl Point`, `shapes`: `.sum`, `Point::origin` `` |
| Completion of `    Poi` typed as a new line 7 of main, item `Point`, its documentation | the whole text of the first row after its code block: the doc comment, the lanes list and the impls list, exactly |
| `p` on main's line 4, a variable of the vector type | unchanged: its declaration's line and ``Type: `float<3>` `` |

Index cases (`test_index.sh`, unit-testable): the `eb` project's `typedef Point PointT;` has `top|source/main.cove|3|15|6|type|source/main.cove|3|15|struct Point||`; the `docs` project's `typedef int Twice(int);` has the detail `int (int)`.

Manual cases, with `make vscode` and `build/cove.vsix` installed, in a file with `import std::math { Vec4f, Mat4f };`:

- `Vec4f`: its new doc comment, the 4-lane list with `.wzyx`, and `` `impl FloatVector for Vec4f`, `std::math` `` with its 21 methods, `.dot` first.
- `Mat4f`: the matrix list, `` `impl Mat4f`, `std::math` `` with `Mat4f::identity` to `Mat4f::ortho_gl` and `.inverse_affine` to `.unproject_gl`, then `` `impl FloatMatrix for Mat4f` `` with `.transpose`, `.determinant`, `.inverse`.
- `Vec4f` hovered in `lib/std/types/vector.cove` itself: the lanes list and no impls list, as that file imports no module with impls on it.

---

## Verification

- `make` and `make lint` pass.
- `make test`, through the guarded wrapper, passes: `test_index.sh`, `test_vscode.sh` with its doc-comment coverage check over `lib/std`, and the API reference's check, which runs `gen_api.py`'s layout check and compares `docs/api/`.
- `grep -c '^typedef' lib/std/types/vector.cove` prints 32, and `grep -cE '^typedef .*//' lib/std/types/vector.cove` prints 0.
- Size: `git diff main -- src/ editors/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 55; the same without the `grep -v` at most 85.
- Manual: the cases of Expected Behaviour in VS Code.

---

## Documentation Impact

No language rule changes, so the spec, the tour, the rationale, `docs/from-c.md` and the README stay as they are. `docs/std/types.md` describes the vector names, not hover, and stays as it is.

- `docs/build/editor-index.md:26` (the `detail` field): "for the `top` line of a function, its function type, spelled the same way, with a method's `self` as its first parameter" gains "; for the `top` line of a typedef, the type it names, as for a `decl`".
- `docs/editors/checking-and-navigation.md:27` (the Hover row): after "for a struct, union or enum, after its doc comment, the list of its members;" add "for a typedef of a file's top level, after its doc comment, a vector's lanes, swizzles and operators or a matrix's columns and operators, then the impls in scope through it, each with its module and its functions, as `.name` for a method and `Name::name` for a static function;". Edit the row as `builtin-hover` left it.
- `docs/editors/imports-and-completion.md:30`: "they hold its declaration's doc comment, found as hover finds it," becomes "they hold its declaration's doc comment, found as hover finds it, with the lists hover adds after it,".
- `docs/conventions.md:358`: "A field, an enumerator or a one-line declaration in a group, such as a typedef, takes a `//` comment at the end of its line instead." becomes "… takes a `//` comment at the end of its line instead, when one line says enough." After "For an enum, the list is "Values:", with each enumerator's name and value, then its comment. Neither list shows a member whose name starts with `_`." (line 475) add: "For a typedef, the editor adds a vector's lanes and operators or a matrix's columns and operators, and the impls in scope through it with their functions, so a typedef's doc comment lists none of them either."
- `ARCHITECTURE.md` item 7: "as is a function's `top` record's" becomes "as is a function's or a typedef's `top` record's". Item 9: after "and for a Cove struct, union or enum its member list, `memberList`, from its fields' `decl` records and `span` starts or its enumerators' `value` lines)" add "and for a typedef's `top` record its lists, `typedefLists`: a vector's or a matrix's, by the type the record's detail spells, and the impls in the asking file's `scopes`, from the `alias` lines `parseIndex` reads into `aliases`, a function only, `_` names left out, sorted by place; `docTextOf` and `itemsFrom` take the asking file for it".
- `.agents/ssot/editor-index.md`: add a decision paragraph after "Calls through object-like macros": "Typedef hover (user decisions, 2026-12-20): hover on `Vec4f` showed only its line and a short trailing comment. `std::types::vector`'s typedefs get fuller doc comments that say what each name is for and carry the group comments' facts: 3-lane vectors stored as 4, which names are the comparison masks of which, the SIMD naming and the register. Hover adds a section generated from the index for a vector typedef, its lanes and swizzles and the methods available on it, so that those facts are exact and cannot drift." Add a section "Plan choices of vector-typedef-hover" (not the user's; open to change; `plans/vector-typedef-hover.md`): one rule for every typedef of a file's top level, by the type it names; matrices get a columns list; the impls list for any typedef, from `alias` lines filtered by `scope` lines, functions only, `_` names left out, impls by file path, functions by line, methods as `.name` and static functions as `Name::name`; the type read from the `top` record's detail, which the compiler now fills for a typedef, by the spelling spec 7.11 and 7.17 fix for messages; no storage or size in the generated lists; the same text in completion's item details. In Known gaps add: "A block-scope typedef, a C typedef from a header and a vector or matrix type written out, as `float<4>`, get no generated lists on hover, since `alias` lines exist only for typedefs of a module's top level and a header's, and a header's hover text is plain text. The impls list names only the impls of modules the program loads and the file can call; a module the file does not import, which would add methods, is not named."
- `.agents/ssot/type-names.md`: after the plan choices of `matrix-type-names` (line 15), add "Plan choice of `plans/vector-typedef-hover.md`, not the user's: each vector name's doc comment is a `/** … */` block above it, saying what the name is for, its bytes, its storage, its role as a lane mask, its register and the other name of the same type; the group comments stay as maintainers' notes."
- `.agents/ssot/README.md:88` (the Editor index line): add "a top-level typedef's hover lists a vector's lanes or a matrix's columns and the impls in scope through it (2026-12-20)".

---

## Potential Challenges

- `alias` lines sort as text, so `math.cove\t1000` comes before `math.cove\t744`: `typedefLists` sorts by place before grouping.
- An impl head's `alias` line has no function: `declaredAt` finds no `top` or `decl` record at a head, whose place holds a `use`, so the head is skipped without a test of its own.
- `builtin-hover` edits the same Hover row and ssot paragraphs: rebase on it first and edit the text as it stands, as the frontmatter orders.
- The new doc comments make `vector.cove` about three times longer and move every line, so `make api-docs` rewrites the vector page's line links; run it after the last edit to `lib/`.

---

## Critical Files

- `editors/vscode/index.js`: `memberList` (line 781), the precedent; `docTextOf` (line 761); `hoverAt` (line 361); `parseIndex` (line 506) and `FIELDS` (line 27); `declaredAt` (line 734).
- `editors/vscode/completion.js`: `itemsFrom` (line 155) and `membersAt`'s scope test (line 475).
- `src/sema/index.cpp`: `Indexer::declare` (line 1337) and the `alias` lines of `Indexer::members` (line 151).
- `docs/build/editor-index.md`: the record fields (line 26) and the `alias` line (line 182).
- `docs/spec/7-11-vector-types.md` (Swizzles, Operators, Types) and `docs/spec/7-17-matrix-types.md` (Columns and elements, Operators, Types): the facts the lists state.
- `tests/project/test_vscode.sh`: the `tally` project (line 1429), which the `lanes` project copies.
- `docs/conventions.md` (Doc comments, line 352) and `WRITING.md`, for the doc comments.

---

## Non-Goals

- A struct's or union's own hover lists no impls: the `impl` lines link each impl's head to the struct, but no index line links an impl's functions to its head, so listing them would need a new line kind or a span search. A typedef of a struct gets the impls list, as every typedef does.
- Block-scope typedefs, C typedefs such as `__m128`, and a vector type written out get no generated lists (see the Known gaps line above). Hovering a variable of a vector type keeps its `Type:` line.
- Impls of modules the program does not load, or that the file cannot call, are not listed, nor is the import that would bring them.
- The API reference does not show the generated lists; its typedef entries keep their doc comments.
- `lib/std/types/matrix.cove`'s doc comments stay as they are.

---

## Addendum: Vector Doc Comments

The doc comment of each typedef, in the file's order. "The ordering comparisons" is written out as `` `<`, `<=`, `>` and `>=` `` in each text where the table writes "the mask sentence"; the mask sentence for a name is "It is also the lane mask that `<`, `<=`, `>` and `>=` give on X.", with X from the last column.

| Typedef | Doc comment | X of the mask sentence |
|---|---|---|
| `Vec2f` | A 2D point, direction or size, such as a texture coordinate. It takes 8 bytes. | |
| `Vec3f` | A 3D point, direction or normal. It is stored as 4 lanes, so it takes 16 bytes. | |
| `Vec4f` | A point in homogeneous coordinates, an RGBA color, or 4 `float` values computed at once. It takes 16 bytes. | |
| `Vec2d` | A 2D point, direction or size in double precision. It takes 16 bytes. | |
| `Vec3d` | A 3D point, direction or normal in double precision. It is stored as 4 lanes, so it takes 32 bytes. | |
| `Vec4d` | A point in homogeneous coordinates in double precision, or 4 `double` values computed at once. It takes 32 bytes. | |
| `Vec2i` | A 2D grid position or offset. It takes 8 bytes. The mask sentence. | `Vec2f`, `Vec2i` and `Vec2u` |
| `Vec3i` | A 3D grid position or offset. It is stored as 4 lanes, so it takes 16 bytes. The mask sentence. | `Vec3f`, `Vec3i` and `Vec3u` |
| `Vec4i` | 4 signed 32-bit values computed at once. It takes 16 bytes. The mask sentence. | `Vec4f`, `Vec4i` and `Vec4u` |
| `Vec2u` | A 2D size or a pair of counts, which cannot be negative. It takes 8 bytes. | |
| `Vec3u` | A 3D size or 3 counts, which cannot be negative. It is stored as 4 lanes, so it takes 16 bytes. | |
| `Vec4u` | 4 unsigned 32-bit values computed at once, such as packed colors or hashes. It takes 16 bytes. | |
| `Vec16u8` | 16 unsigned 8-bit lanes in one SSE2 or Neon register, for work on 16 bytes at a time. | |
| `Vec16i8` | 16 signed 8-bit lanes in one SSE2 or Neon register. The mask sentence. | 16 lanes of 1 byte, such as `Vec16u8` |
| `Vec8u16` | 8 unsigned 16-bit lanes in one SSE2 or Neon register. | |
| `Vec8i16` | 8 signed 16-bit lanes in one SSE2 or Neon register. The mask sentence. | 8 lanes of 2 bytes, such as `Vec8u16` |
| `Vec4u32` | 4 unsigned 32-bit lanes in one SSE2 or Neon register, the same type as `Vec4u`. | |
| `Vec4i32` | 4 signed 32-bit lanes in one SSE2 or Neon register, the same type as `Vec4i`. The mask sentence. | 4 lanes of 4 bytes, such as `Vec4f32` |
| `Vec2u64` | 2 unsigned 64-bit lanes in one SSE2 or Neon register. | |
| `Vec2i64` | 2 signed 64-bit lanes in one SSE2 or Neon register. The mask sentence. | 2 lanes of 8 bytes, such as `Vec2f64` |
| `Vec4f32` | 4 `float` lanes in one SSE2 or Neon register, the same type as `Vec4f`. | |
| `Vec2f64` | 2 `double` lanes in one SSE2 or Neon register, the same type as `Vec2d`. | |
| `Vec32u8` | 32 unsigned 8-bit lanes in one AVX2 register, or in two 16-byte registers without AVX. | |
| `Vec32i8` | 32 signed 8-bit lanes in one AVX2 register, or in two 16-byte registers without AVX. The mask sentence. | 32 lanes of 1 byte, such as `Vec32u8` |
| `Vec16u16` | 16 unsigned 16-bit lanes in one AVX2 register, or in two 16-byte registers without AVX. | |
| `Vec16i16` | 16 signed 16-bit lanes in one AVX2 register, or in two 16-byte registers without AVX. The mask sentence. | 16 lanes of 2 bytes, such as `Vec16u16` |
| `Vec8u32` | 8 unsigned 32-bit lanes in one AVX2 register, or in two 16-byte registers without AVX. | |
| `Vec8i32` | 8 signed 32-bit lanes in one AVX2 register, or in two 16-byte registers without AVX. The mask sentence. | 8 lanes of 4 bytes, such as `Vec8f32` |
| `Vec4u64` | 4 unsigned 64-bit lanes in one AVX2 register, or in two 16-byte registers without AVX. | |
| `Vec4i64` | 4 signed 64-bit lanes in one AVX2 register, or in two 16-byte registers without AVX. The mask sentence. | 4 lanes of 8 bytes, such as `Vec4f64` |
| `Vec8f32` | 8 `float` lanes in one AVX2 register, or in two 16-byte registers without AVX. | |
| `Vec4f64` | 4 `double` lanes in one AVX2 register, or in two 16-byte registers without AVX, the same type as `Vec4d`. | |

A mask sentence whose X names lanes rather than a list ends with the example's possessive: "…give on 16 lanes of 1 byte, such as `Vec16u8`'s." Two rows written out in full:

```cove
/**
 * A 3D grid position or offset. It is stored as 4 lanes, so it takes 16 bytes. It is also the lane mask that `<`, `<=`,
 * `>` and `>=` give on `Vec3f`, `Vec3i` and `Vec3u`.
 */
typedef int32_t<3> Vec3i;

/**
 * 4 signed 32-bit lanes in one SSE2 or Neon register, the same type as `Vec4i`. It is also the lane mask that `<`, `<=`,
 * `>` and `>=` give on 4 lanes of 4 bytes, such as `Vec4f32`'s.
 */
typedef int32_t<4> Vec4i32;
```

---

## Notes

[^budget]: Code lines planned: `src/sema/index.cpp` 2 (the condition, wrapped, and the `record` call). `editors/vscode/index.js`: `typedefLists` about 28, `parseIndex` about 5 changed or added (`FIELDS`, the map list, the handler, `Object.assign`), `docTextOf` 2, `hoverAt` 1. `editors/vscode/completion.js` 7 (the signature, the `docTextOf` call, five callers). About 46 in all; with the doc comments of `typedefLists`, `parseIndex`, `docTextOf`, `itemsFrom` and `declare` and the blank lines, about 65.

[^order]: `plans/builtin-hover.md` changes no file under `editors/` and none of `lib/`. In `src/sema/index.cpp` it edits `words` and `word_docs`, not `declare`; in `test_vscode.sh` it appends to the `docs` program's last item and asserts after line 1326, while this plan edits line 1357 and adds after line 1485. The text conflicts are only in the documents and the ssot files named in the Overview, which a rebase settles by hand.

[^scope-of-rule]: `alias` lines exist only for the typedefs `Indexer::typedef_names` collects: those of each module's scope and the C typedefs each module sees (src/sema/index.cpp:1124). A block-scope typedef has none, so an impls list for it would be missing without saying so; leaving the whole generated section out keeps its hover as it is today, true and without the new lists. A C typedef's hover shows its header comment as plain text (`hoverAt`'s `appendText`), where a Markdown list would show its markers. A vector written out as `float<4>` is a keyword and a count, with no record to hover.

[^no-sizes]: A vector's size is its lane size times its count, 3 counted as 4, and its lane size depends on the lane type; the extension would need a table of C's type sizes, a second copy of the compiler's knowledge. The doc comments of std's names give the bytes, and the user's own typedefs are documented by their authors. Hover on the typedef also shows its declaration line, which gives the lane type and count as written.

[^spelling]: Reading a spelled type is not new in the extension: completion's `return` rule tests a function's `top` record detail for `void (` (editors/vscode/completion.js:621). The pattern takes letters and spaces before `<` and digits inside, so a pointer (`float<4> *`), an array, a function type and an instance (`struct Pair<int>`) do not match. A typedef of a qualified vector, `typedef const float<4> CV;`, reads as lanes of `const float`, which is true of its lanes. A separate index line for a typedef's lane type and count was considered and not taken: it would add a line kind for what the detail already states, in a format the spec fixes.

[^why-alias]: The `member` lines also list a type's methods with a scope flag, but only for a type that some `.` in the program reaches (`type_number`), and without static functions such as `Mat4f::perspective`. Numbering every typedef's type would write the member lines of every struct and vector type std declares into each index. The `alias` lines are already written, include static functions, and leave out what a type's own impls hide, the same set `T::f` and a method call search.

[^layout]: One `//` line at the end of a typedef holds about 85 characters after the code, too little for a name's purpose, size, mask role and register in sentences that follow WRITING.md. `docs/conventions.md` makes a `/** … */` block above the declaration the general form, and `std::time`'s `Duration` and `std::io`'s `File` are typedefs documented that way. The group comments keep their facts for a reader of the source, who sees the block's scheme at once.

---

## Implementation Notes

### The variable's case hovers its use, not its declaration

Expected Behaviour's last row hovers `p` on main's line 4, where `p` is declared. A declaration's hover has no `Type:` line: `hoverAt` writes one only for a `use` record, before and after this plan. The test hovers the use of `p` on line 8, in `p.sum()`, whose hover ends with ``Type: `float<3>` ``, as the row means: a variable of a vector type gets no generated lists.

### The `word` comments of `index.js`

The audit of `builtin-hover` left an advisory for this branch, since that plan changed no file under `editors/`: `wordAt`'s doc comment and `parseIndex`'s `words` said a `word` line is a keyword, an attribute name or an import line word, and since `builtin-hover` the index also writes one at each use of a clang builtin. Both comments now name the builtins. They are 3 comment lines of the size below.

### Size

Measured against the start point, `b5dd38e0`, since `main` lacks `builtin-hover`'s lines in `src/`: 54 added code lines in `src/` and `editors/`, 81 with comments and blank lines, within the 55 and 85 of the budget. Of the planned 46, `typedefLists` takes 34 where about 28 were planned, its column and operator lines wrapped at 120 columns; `docTextOf`'s return line wraps to two; `completion.js` takes 8 where 7 were planned, as `exportNames`'s call wraps to two; `Indexer::declare` takes 3, its condition wrapped.

### `Indexer::declare`'s local

Step 1's line names the local `detail`; the code named it `signature`, which a typedef's type is not, so it is now `detail` as the step writes it, wrapped over two lines.

### Manual cases, checked through `parseIndex` and `docTextOf`

The manual cases were run with node against the index of a project importing `std::math { Vec4f, Mat4f }`, `vscode` stubbed, rather than in VS Code. `Vec4f` shows its new doc comment, the 4-lane list with `.wzyx` and `` `impl FloatVector for Vec4f`, `std::math` `` with its 21 methods, `.dot` first; asked from `vector.cove` itself, the lanes list and no impls list. `Mat4f` shows the matrix list, then `` `impl FloatMatrix for Mat4f` `` with `.transpose`, `.determinant`, `.inverse`, then `` `impl Mat4f` `` with `Mat4f::identity` to `.unproject_gl`. The manual case listed `impl Mat4f` first, but the rule of Architecture Decisions orders impls by file and line, and `impl FloatMatrix for Mat4f` stands at `math.cove` line 966, before `impl Mat4f` at 1145; the code follows the rule.

### Audit round 1: the trait impl's item is tested

The audit found the trait impl's item, `` `impl <Trait> for <Name>` ``, untested, the branch std's `FloatVector` and `FloatMatrix` take, and with it the order of a trait impl after an inherent one in one file. The `lanes` project's `shapes.cove` now adds a trait `Measure` and `impl Measure for Point` after `impl Point`, and the expected texts end with `` - `impl Measure for Point`, `shapes`: `.measure` `` after the inherent item. The fix changes no code: it pins the item's text from the `alias` line's trait part, which hover and completion read alike, and an order that agrees with the rule `typedefLists` follows, by file and line; since the trait impl stands after the inherent one, the test would not tell that rule from one that puts inherent impls first.

### Follow-ups the user asked for after the run (2026-12-21)

- An impl's item shows its head as written, read from the head's own `alias` line, which sorts first by place before its functions', through its `span` and `declarationOf`: hovering `Vec4f32` shows `` `impl FloatVector for Vec4f` ``, as std writes it, not the hovered name. The `alias` record no longer keeps the impl's spelling, which nothing else read. The item is `` `impl <Trait> for <Name>` `` or `` `impl <Name>` `` only where the head is written so. Groups are keyed by the head's place, so two impls of one file whose heads read alike are two items, no longer merged into one.
- The operator lines follow spec 7.11 and 7.17: a vector's arithmetic, bitwise and shift operators act lane by lane and `&&`, `||` and `!` keep C's rules; a matrix's list names unary `-` and `+`.
- The 32-byte names' doc comments: integer lanes need AVX2 and float lanes AVX; without it the C compiler works on each as two 16-byte halves.
- `test_vscode.sh`'s `lanes` project adds `Spot`, a second typedef of `Point`'s type, whose impls list shows `impl Point` as written and `Spot::origin`; `Ref`, a pointer to `Point`, with no lanes list; and `Pair`, a struct's typedef with an impl, with only the impls list: the final audit round's BLOCKING finding.
- `docs/build/editor-index.md` says the extension's hover reads the `alias` lines too.
- Size after these follow-ups: 55 added code lines in `src/` and `editors/`, the budget's 55, measured against `feature/builtin-hover`; the operator lines were reworded to fit, and the head is written only when the list is built.
