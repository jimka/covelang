---
depends-on: [editor-accuracy]
---

# Editor Accuracy, Part 2: The Index Says What the Compiler Knows — Implementation Plan

## Overview

The second plan of the series that [editor-accuracy](editor-accuracy.md) opens; its addendum classifies every gap and names this plan for most of the (a) ones. Part 1 makes every answer come from a check of the text as it is now. This plan makes that check's index carry what the compiler knows, so that the VS Code extension and `cove query` stop re-deriving it from spellings and text:

- **Types by identity.** Member lines are keyed by a type number, not by how messages spell the type ([src/sema/index.cpp:113](../src/sema/index.cpp#L113)). Today two `struct Point` of two modules share one key, and one of them loses its members. Each `.`, `->` and `?.` gets a `dot` line with its receiver's type, so completion reads the type at the cursor instead of guessing it from the nearest record of a name ([editors/vscode/completion.js:123](../editors/vscode/completion.js#L123) `typeOfName`). A generic impl's methods get their instance's types, and a type parameter its bounds' methods.
- **How each name is used.** Every `use` record gets an access: `read`, `write`, `call` or `address`. Highlights, the call hierarchy and `cove query callers` read it instead of counting every use of a function as a call ([src/sema/query.cpp:190](../src/sema/query.cpp#L190) `is_call`, [editors/vscode/navigation.js:185](../editors/vscode/navigation.js#L185)).
- **Where declarations are.** `span` lines give each declaration's lines, so hover, doc comments and `cove query show` stop counting brackets ([editors/vscode/index.js:460](../editors/vscode/index.js#L460), [src/sema/query.cpp:469](../src/sema/query.cpp#L469)). `type` lines give each declaration's type's declaration, for Go to Type Definition ([navigation.js:107](../editors/vscode/navigation.js#L107)). The `impl` line names the type the impl is on.
- **What the earlier plans made known**: the type of a function-like macro call and why Cove cannot tell one (unseen-c-types), a `.cove` file's own macros' places (checked-names-and-calls), the C tags a file sees and the import that makes a hidden name visible (module-c-visibility), the lines a build skips (unseen-c-types).

With the information in the index, the extension deletes its receiver chain walk, its member merge by spelling and its type-spelling parsers, and the grammar stops colouring names by guess.

**Size budget (hard).** `src/`: at most **240 code lines** of net growth, about **370** with the doc comments and blank lines the conventions add. `editors/vscode/`: at most **60 code lines** of net growth, about **200 added and 150 removed**, about 100 net in all. `tools/vscode/gen_grammar.py`: about 35 lines removed. Code lines are counted as `## Verification`'s size formula counts them. Tests and documents are not counted.[^budget]

---

## Decisions Made by the User

The series' decisions, as [editor-accuracy](editor-accuracy.md) lists them: the accuracy series and its approach (2026-11-30), no questions in this series, and the earlier decisions kept. In particular: editor features come from `cove check --index` through VS Code's provider APIs, with no language server, and semantic colours come from the index over a TextMate grammar (2026-11-26); no swizzles in completion for now (2026-11-26).

---

## Architecture Decisions

### The index's lines are dispatched by their first field

Every line of the index starts with its kind, and the readers dispatch on it: `parseIndex` ([editors/vscode/index.js:354](../editors/vscode/index.js#L354)) and `parse_index` ([src/sema/query.cpp:129](../src/sema/query.cpp#L129)). Today both tell lines apart by their number of fields first, so a line kind cannot grow a field without colliding with another. The field counts stay documented per kind and checked by each reader.

### Records have twelve fields: access and container added

A record line (`top`, `decl`, `use`) always has twelve fields: the ten of today, then **access**, then **container**.

- **access**, on a `use` of a value (kinds `variable`, `parameter`, `property`, `enumMember`, `function`, `method`, `macro`), else empty. The first row that applies wins:

    | The name is | Access | Example |
    |---|---|---|
    | what `written_operand` (added by editor-accuracy) gives, after parentheses: a name, or a member's name | `write` | `x` in `x = 1`, `(x)++`; `n` in `p.n += 2` (and `p` is `read`) |
    | the callee of a call, after parentheses: a name's last segment, or a member's name | `call` | `twice` in `twice(3)`; `sum` in `p.sum()`; `fp` in `fp(1)`; `CALL` in `CALL(f)` |
    | the operand of unary `&`, after parentheses | `address` | `x` in `&x`; `f` in `&f` |
    | a function or method, otherwise | `address` | `f` in `int (*g)(int) = f;`, in `mock(f, fake)` |
    | otherwise | `read` | `x` in `return x;` |

    The table is computed once per module by offset (`_access`) before the records are written.

- **container**: an impl function's impl on its `top` line, as today's eleventh field; a field's struct or union on its `decl` line (`Point`); a trait function's trait on its `decl` line (`Area`); else empty. `cove query` qualifies names from it alone, so its `member_types` map ([query.cpp:81](../src/sema/query.cpp#L81)) goes.

### Types are numbered; member lines are complete per receiver

The indexer numbers each distinct type it describes for completion, by the interned `SemType` without qualifiers (`TypeTable::without_quals`; types are interned, so the pointer is the type's identity). Two lines carry the numbers:

- `dot`, five fields: `dot`, the file, the line and column of the operator token (`Expr::op_loc`, added by editor-accuracy), and the type number of the receiver. The receiver is the operand's type for `.` and `?.`, and what it points to for `->`. One is written for every member expression whose operand's type is known, the incomplete one being typed included.
- `member`, ten fields: `member`, the type number, the member's name, its kind (`property`, `composed`, `method`), its file, line and column, its type as messages spell it, its **rank**, and **scoped**: `1` when the impl-scope rule (spec 3.5) decides whether the file can call it, `0` otherwise.

The member lines of a type are every member completion may offer after `.` on a value of it, written in rank order, computed as completion.js's `membersOf` computes them today ([completion.js:146](../editors/vscode/completion.js#L146)):

1. At each pointer level, outermost first, the methods of the level's impls (`impl_type_symbol`) and, for an instance, of its generic's impls.
2. Then, for a struct, union or instance, its fields, then one depth at a time the members of the structs its composed fields hold, each struct once (spec 5.2).
3. For a type parameter, the methods of each trait of its bounds, with `scoped` `0`.

Each level and depth adds one to the rank. A method of a generic impl gets the instance's types (`bind_function_type_args` with the instance's type arguments, `TypeTable::substitute`); a bound's method gets the type parameter for `Self` (`trait_def->self_param`). The extension keeps, per file, the methods whose `scoped` is `0` or whose file is in the file's `scope` lines, and the first member of each name; a member starting with `_` only in its own file.

| Code | `dot` line's type | Members offered after the cursor |
|---|---|---|
| `a::Point p; p.` and `b::Point q; q.` | two numbers | `x`, and `y` |
| `Vec<int> v; v.at(0).` (no impl on `int`) | `int` | none |
| `Vec<Point> v; v.at(0).` | `struct Point` | `x`, `sum` |
| `T x; x.` with `T: Area` | `T` | `area`, of type `double (const T *)` |
| `((Point *)raw)->` | `struct Point` | `x`, `sum` |
| `FIRST(nodes).`, `FIRST` typed by unseen-c-types | `struct Node *` | `value`, `next` |
| `int n; n.` | `int` | none |

### Completion after `.` reads the `dot` line at the cursor

`membersAt` finds the operator before the word at the cursor (`.`, `?.` or `->`) and the `dot` line at its place in the current index. Part 1's `settle` makes that index read the document as it is, and its recovery gives the incomplete member expression a `dot` line. With no `dot` line there (the line does not parse, or the operand has no known type) completion offers nothing, and the syntax error or the unknown type is the diagnostic that says why. `typeOfName`, the chain walk with its `CALL` and `INDEX` markers, `membersOf`, `unqualified`, `pointee`, `elementType` and `returnType` are deleted.[^dot]

### Use access decides highlights and the call hierarchy

- Document highlights: `write` is a write, `address` text, `read` and `call` reads; declarations stay writes.
- Incoming calls of a function group its uses by the function holding them and by how:

    | Use | Item's detail |
    |---|---|
    | a `call` | the caller's type, as today |
    | a `call` whose record names the trait's function, from an impl function's hierarchy | `calls through trait 'Area', which may call another impl` |
    | an `address` | `takes its address: calls through that pointer are not followed` |

    A use outside every function body gets an item for its file (kind File, named by the file's base name), with the same details prefixed by `file scope: `.
- Outgoing calls list each `call` inside the body by callee: a function or method as today; a variable, parameter or field (a call through a pointer) as an item for its declaration with `calls through this pointer: the functions it points to are not followed`; a macro as an item for its `#define` with `a macro: the calls in its expansion are not followed`.
- `cove query callers` and `callees` give the same distinctions in their lines:

    ```text
    source/main.cove:4:5: function main: calls on lines 6, 9
    source/main.cove:4:5: function main: takes its address on line 7 (calls through that pointer are not followed)
    source/shapes.cove:20:6: function total: calls through trait 'Area' on line 22, which may call another impl
    source/main.cove: file scope: takes its address on line 2
    ```

    ```text
    source/main.cove:4:5: function main: int main(void)
      source/geo.cove:2:5: function twice: int twice(int x)
      source/main.cove:7:11: variable fp: calls through it on line 8: the functions it points to are not followed
      source/main.cove:1:9: macro CALL: calls on line 9: the calls in its expansion are not followed
    ```

### `span` lines give each declaration's lines

`span`, seven fields: `span`, the place of a declaration's name, its first line, the last line of its signature, and its last line.

| Declaration | First | Signature's last | Last |
|---|---|---|---|
| `static int` / `twice(int x)` / `{` … `}` | the `static` line | the `)` line | the `}` line |
| `int table[] = {` / `1, 2 };` | its line | its line | the `;` line |
| `struct Point {` … `}` | its line | its line | the `}` line |
| `[[nodiscard]]` / `int parse(char *s);` | the attribute's line | the `;` line | the `;` line |
| a parameter `const char *` / `name` over two lines | the type's line | the name's line | the name's line |
| glibc's `extern int` / `printf (const char *__restrict __format, ...);` | the `extern` line | the `;` line | the `;` line |

For Cove the parser records `Decl::signature_end`, the declarator's last token, and `Decl::end_loc`, the `;` or the body's `}`; the first line is the group's (`DeclGroup::loc`), or a parameter's `Param::loc`. A tag uses its `TagDecl::loc` and `body_end`. For C the header reader records each declaration's extent (`clang_getCursorExtent`) as `CName::first_line` and `last_line`, kept in the header cache, and the index writes a `span` line for each C declaration a record names.

- Hover shows the first line to the signature's last, up to `MAX_DECLARATION_LINES`, each without its comment, and looks for the doc comment at the end of the signature's last line, else above the first line. So a type on the line above a name, a bracket in a string and an attribute line no longer change what is shown.
- `cove query def` and `outline` write the first line to the signature's last on one line, each cut at a comment outside string and character literals (`code_of`); `show` prints from the doc comment above the first line to the last line, at most `MAX_SHOW_LINES`. `source_end`'s bracket count is deleted.
- A declaration without a `span` line (a label, a type parameter) shows its name's line alone.

A C header's doc comment is shown as plain text (`MarkdownString.appendText`), since headers are not written in Markdown; a Cove file's stays Markdown, as std's doc comments are written for it.

### `type` lines give each declaration's type's declaration

`type`, seven fields: `type`, the place of a declaration's name, and the place of the declaration of the type it is declared with, through pointers, arrays and function results:

| Declaration | `type` line to |
|---|---|
| `size_t n;` | `size_t`'s typedef in its header |
| `Point *p;`, `Point make(void)` | `struct Point` (or `Point`'s typedef when it is one) |
| `Vec<int> v;` | the generic struct `Vec` |
| `T x;` in a generic | `T`'s type parameter |
| `Handler h;` with `typedef int (*Handler)(int);` | `Handler`'s typedef |
| `int (*fp)(Point);` | none: its result is `int` |
| `auto p = make();` | `struct Point`, from the checked type, as written types name none |
| a C function `FILE *fopen(…)` | `FILE`'s typedef, from libclang |

For Cove, the indexer walks the written `Type` (`Decl::type`, `Param` types, a field's): `Pointer`, `Array` and `Function` go to `base`; `Named` takes the target its `NamePath` has, as `path` records it; `Tag` takes its tag's; `Inferred` and `Typeof` take the checked type's struct, union or enum (`Decl::sem`). For C, the header reader records `CName::type_place` and `Field::c_type_place`: the cursor's type (a function's result, a typedef's underlying type), pointers and arrays taken off (`clang_getPointeeType`, `clang_getArrayElementType`), then `clang_getTypeDeclaration`'s place, kept in the header cache. Go to Type Definition from any record goes to the `type` line of its target, else gives none. The `tag` lines of today, keyed by spelling, are deleted.

### The `impl` line names the type it is on

The `impl` line gains three fields, ten in all: the place of the declaration of the struct, union or enum the impl is on, through pointers and typedefs, or an empty file and `0` and `0` for a built-in type (`impl_type_place`):

| Impl | Type's declaration |
|---|---|
| `impl Point`, `impl<T> Pair<T>` | `struct Point`, the generic `Pair` |
| `impl struct tm` | `struct tm` in `time.h` |
| `impl box_t *`, `typedef struct box box_t;` | `struct box` |
| `impl int` | none |

Go to Implementation lists the heads of the impls whose trait or whose type's declaration is the target; for a function that is neither a trait's nor an impl's, its definition when that is not the target (a prototype's body, the `top` record targeting it at which a function block starts, as `definitionOf` finds it, [navigation.js:229](../editors/vscode/navigation.js#L229)). `cove query show` and `callees` of a prototype use that definition's block too.

### The earlier plans' information reaches the hover and completion

- **Macro call types** (unseen-c-types): the `use` record of a function-like macro's name at a call has the call's type as its detail. A call whose type Cove cannot tell gets an `untyped` line, five fields: `untyped`, the place of the macro's name, and the reason, as unseen-c-types' warning gives it. The checker keeps the reasons in `Program::untyped_calls`, moved from `Checker::_untyped_calls` (added by unseen-c-types). Hover: `Type of this call: \`Node *\``, or `Cove cannot tell this call's type: with stand-ins for its arguments, C reports "use of undeclared identifier 'ab'"`.
- **A file's own macros** (checked-names-and-calls): a `#define` of a `.cove` file gets its place there, the line of the directive and the column of the macro's name, so its uses have a target, Go to Definition and hover work, and `cove query def LIMIT` finds it.
- **A bound method call on `T`**: the `use` record has the method's type as the checker gives it (`bound_method_call_type` sets it, [src/sema/check_impl.cpp:500](../src/sema/check_impl.cpp#L500)); `callee` ([index.cpp:609](../src/sema/index.cpp#L609)) writes it.
- **C tags after `struct`** (module-c-visibility): `tag` lines, seven fields: `tag`, a file, `struct`, `union` or `enum`, the tag's name, and its place; one per tag the file can name after that keyword: its module's Cove tags, the tags its imports bind, and its module's `c_visible.tags`. After `struct `, `union ` or `enum `, completion offers exactly the tags of that keyword.
- **The import a hidden name needs** (module-c-visibility): `hidden` lines, five fields: `hidden`, the place of a name that has a `NotVisible` finding, and the module that exposes it, as the warning names it. The warning's quick fix `Import 'low'` inserts `import low;` after the file's last import statement, or before its first line when it has none.
- **C names shadowed for `m::`**: `cname` lines, seven fields: `cname`, a module's file, a C name, its kind and place, for each C name the module exposes whose `export` line names a Cove declaration instead. Scope completion's C names of a module are those of its export lines and its `cname` lines.
- **Static functions after `T::`**: `static` lines, nine fields: `static`, the place of the type's declaration (as the `impl` line gives it), the function's name, its place and its type. After `X::` where `X` binds no module, completion offers the static functions of the type the record at `X` targets, those of impls in the file's scope.
- **Lines the build skips** (unseen-c-types' `skip` lines): a hint diagnostic tagged unnecessary over each run, in a collection of its own (`cove-skipped`, `skipped.js`), with the message `Not compiled in this build: the preprocessor skips these lines`, which fades them and is their hover. Completion offers nothing inside them.

### Scope completion's blocks hold what the language scopes there

`block` lines gain two kinds:

- `generic`, from the name of a generic struct to its `}` and from a generic impl's `impl` to its `}` (`ImplDecl::end_loc`, new), holding their type parameters;
- `prototype`, from the `(` to the `)` (`Type::end_loc`, new) of each function type that is not a function declaration's own, holding its parameters, which have prototype scope (C23 6.2.1).

`scopeNames` offers a type parameter whose innermost block is a `generic` one holding the cursor, and no parameter whose innermost block is a `prototype` one. It also offers `export` at file scope, where `export import` starts.

### The grammar colours only what it can tell without resolution

`name_patterns` ([tools/vscode/gen_grammar.py:103](../tools/vscode/gen_grammar.py#L103)) keeps the tag after `struct`, `union` or `enum`, and the import path's segments. It loses the rules that colour by case or by what follows (a CamelCase name, a name before `(` or `::`, a name ending in `_t`, an all-capitals name, a name starting a declaration, a member before `(`), and the import list's case rules. A name is coloured by its semantic token from the index, or not at all.[^grammar]

---

## Public API

### The index (docs/build.md, The editor index)

```text
use|source/main.cove|8|5|1|variable|source/main.cove|5|14|struct Point|write|      # twelve fields
decl|source/geo.cove|3|9|1|property|source/geo.cove|3|9|int||Point
dot|source/main.cove|9|6|3
member|3|x|property|source/a.cove|1|20|int|0|0
member|3|sum|method|source/a.cove|4|9|int (const struct Point *)|0|1
span|source/geo.cove|12|9|11|12|15
type|source/main.cove|5|14|source/a.cove|1|8
impl|source/geo.cove|11|6||0|0|source/geo.cove|2|8
untyped|source/main.cove|9|5|with stand-ins for its arguments, C reports "use of undeclared identifier 'ab'"
tag|source/main.cove|struct|tm|/usr/include/time.h|7|8
hidden|source/far.cove|5|5|low
cname|source/lib.cove|count|function|source/lib.h|3|5
static|source/geo.cove|2|8|make|source/geo.cove|14|12|struct Point (int, int)
block|source/shapes.cove|16|8|19|1|generic
```

The old `tag` lines (`tag|struct Point|source/geo.cove|2|8`) are gone, and `member` lines are keyed by type number.

### `src/parse/ast.h`

```cpp
// struct Decl
/** The declarator's last token, before a body, `=`, `;` or `,`, for cove check --index's span lines. */
Loc signature_end;
/** The declaration's `;`, or its body's `}`. */
Loc end_loc;

// struct Type
/** Function: its `)`. */
Loc end_loc;

// struct ImplDecl
/** Its `}`. */
Loc end_loc;
```

### `src/sema/c_headers.h`

```cpp
// struct CName, after the fields checked-names-and-calls appends
unsigned first_line = 0;  // the declaration's extent, for span lines; 0 when not known
unsigned last_line = 0;
CPlace type_place;        // the declaration of its type, through pointers, arrays and a function's result
```

```cpp
// struct Field (src/sema/types.h)
CPlace c_type_place;      // a C member's type's declaration, as CName::type_place
```

### `src/program.h`

```cpp
/** Why Cove cannot tell the type of a function-like macro call's value (spec 2.4), by call; moved from the Checker. */
std::unordered_map<const Expr *, std::string> untyped_calls;
```

### `src/sema/query.cpp`

```cpp
struct Record { /* … */ std::string access; };
struct Span { uint32_t first = 0; uint32_t signature = 0; uint32_t last = 0; };
// struct Index: + std::map<Place, Span> spans; − member_types
/** A line's code before a comment that starts outside string and character literals. */
std::string_view code_of(std::string_view line);
```

### `editors/vscode/index.js`

`parseIndex` returns the Map of files and, as properties: `members` (Map type number → members in rank order, `{ name, kind, file, line, type, rank, scoped }`), `dots` (Map file → `{ line, character, type }`), `spans` and `types` (Maps by `placeKey` of a declaration), `untyped` and `hidden` (Maps by `placeKey` of a use), `tags`, `cnames` (Maps by file), `statics` (Map by `placeKey` of a type's declaration), `impls` (each with `trait` and `type`, places or null), and today's others; records gain `access`.

```js
/** A declaration's lines as hover shows them, from its first line to `last`. */
function declarationOf(lines, first, last)
/** The doc comment ending line `last`, else the one directly above line `first`. */
function commentOf(lines, first, last = first)
```

### `editors/vscode/skipped.js` (new)

```js
/** Fade each run of lines a build skips, with its reason on hover, from the index of each open document's own build. */
function registerSkipped(context, index)
```

---

## Internal Structure

The access table, in `Indexer::uses` before any record (one per module, cleared in `module`):

```cpp
// The offset of each name a use record goes on, to how it is used; any other value's use is a read.
auto mark = [this](const Expr *e, const char *access) {
    e = e != nullptr ? strip_parens(e) : nullptr;
    const Ident *name = e == nullptr ? nullptr
                      : e->kind == ExprKind::Name && !e->name.segments.empty() ? &e->name.segments.back()
                      : e->kind == ExprKind::Member ? &e->member : nullptr;
    if (name != nullptr) {
        _access.try_emplace(name->loc.offset, access);
    }
};
for (const Expr &e : _module->ast.all<Expr>()) {
    mark(written_operand(e), "write");
}
// then calls' callees as "call", then `&` operands as "address"; try_emplace keeps the first, so the order is the table's
```

`record` writes `access` for a `use` of a value kind: the table's entry, else `address` for a function or method, else `read`.

Completion after `.`:

```js
function membersAt(found, file, position, before) {
    const op = before.match(/(\?\.|\.|->)\w*$/);
    const at = op && { line: found.mapping.toSaved(position.line), character: position.character - op[0].length };
    const dot = op && (found.index.dots.get(file) ?? []).find(d => d.line === at.line && d.character === at.character);
    const scope = found.index.scopes.get(file) ?? [];
    const result = new Map();
    const offered = m => (m.scoped === '0' || scope.includes(m.file)) && !(m.name.startsWith('_') && m.file !== file);

    (dot ? found.index.members.get(dot.type) ?? [] : []).filter(offered)
        .forEach(m => result.has(m.name) || result.set(m.name, m));

    return result.size ? result : null;
}
```

---

## Ordered Implementation Steps

1. **AST and parser ends.** Add `Decl::signature_end` and `end_loc`, `Type::end_loc`, `ImplDecl::end_loc` ([src/parse/ast.h](../src/parse/ast.h)). Set them in [src/parse/parse_decl.cpp](../src/parse/parse_decl.cpp): `signature_end = previous_loc()` (added by editor-accuracy) in `parse_init_declarator` right after the `const` of line 368; `end_loc` after `expect_semicolon` in `parse_one_declarator` (line 329) and, for a body, `body->end_loc` once the body is parsed (or the skipped range's last token in pass 1, `record_function_body`); `Type::end_loc = expect(")", …).loc` in `parse_function_suffix` (line 1233); `impl->end_loc = advance().loc` in `parse_impl` (line 546). Check: `make`.
2. **Header reader: extents and type places** ([src/sema/c_headers.cpp](../src/sema/c_headers.cpp)). Where a declaration is recorded (checked-names-and-calls' `record`): `first_line` and `last_line` from `clang_getCursorExtent`'s expansion locations; `type_place` from the cursor's type (`clang_getResultType` for a function, `clang_getTypedefDeclUnderlyingType` for a typedef, else `clang_getCursorType`), with pointers and arrays taken off, then `clang_getTypeDeclaration`, unless that is a null cursor. A struct's field gets `c_type_place` the same way where `c_place` is set. A `#define` of the module's own lines (`OWN_DEFINES`) gets the `.cove` file, its directive's first line (`Module::directive_lines`) and the column of the name after `define` in that line. Write and read the new fields in the cache after the existing ones (`write_entries`, `read_entries`). Check: `test_c_header_cache.sh` passes with a second run reading the cache.
3. **`Program::untyped_calls`.** Move unseen-c-types' `Checker::_untyped_calls` into [src/program.h](../src/program.h) as `## Public API` gives it; the checker writes and reads it through `_program`. Check: `grep -n _untyped_calls src/sema/` finds nothing.
4. **Records.** In [src/sema/index.cpp](../src/sema/index.cpp):
    - `record` (line 699) always writes twelve fields: `detail`, `access`, `container`. Add `_access` and fill it in `uses` (line 514) as `## Internal Structure` shows, before the calls loop.
    - `declarations` (line 351): a field's `declare` passes its tag's last name segment as container; a trait's functions (today declared through the `Decl` loop) pass the trait's name: loop `TraitDecl::items` or use `decl.sym->impl == nullptr` and the group's trait, whichever the AST gives; record it in the trait loop at line 370.
    - `callee` (line 604): the bound branch passes `described(function.sem)`.
    - In the calls loop of `uses`, a callee `Name` whose `c_decl` is a function-like macro gets `record("use", last, "macro", <its target>, described(expr.sem))` before `path` records it; and, when `_program.untyped_calls` holds the call, an `untyped` line in `_sorted`.
    - Check: `test_index.sh`'s record cases.
5. **Types, dots and members.** Replace `members`' loop over `_typed` (lines 116-129), `type_members` (line 466) and `tag_line` (line 498):
    - `type_number(const SemType *)`: the number of `without_quals(type)`, assigned on first use, kept in `_numbers`, with the types in `_numbered` to describe.
    - In `uses`, for each `Member` expression whose operand's `sem` is known, a `dot` line of the receiver (the operand's type, or for `->` its pointee), kept per file and written after the block lines.
    - In `members`, for each numbered type (including those numbered while writing, as composed fields number theirs), its member lines by `## Architecture Decisions`' order and ranks (`receiver_members`). Remove `_typed` and its push in `described` (line 689).
    - Check: the scratch project of two `Point`s gives two numbers and both fields.
6. **Spans and types** (`declarations` and `path`):
    - `span` lines for each `Decl` (group's line, `signature_end`, `end_loc`), each `TagDecl` with a body (its line, its name's line, `body_end`) and each named `Param` (`Param::loc`'s line, the name's line twice), in `_sorted`; and for each C target a record names, from its `CName` when `first_line` is set.
    - `type` lines: `type_target(const Type *, const SemType *)` walks as `## Architecture Decisions` says and returns a target or none; `path`'s resolution of a `NamePath` to a target moves into `name_target(const NamePath &, bool as_type)` so that both use it. For a C target with `type_place`, a `type` line too.
    - Check: `test_index.sh`'s span and type cases.
7. **Impl, tag, hidden, cname and static lines.**
    - `impl_type_place(const ImplDecl &)`: the head's target (`declared_at`, or a C tag's `c_place` for `impl struct X`), resolved through a typedef to its struct, union or enum (`Symbol::decl->sem`), or for `impl.type` its named type after `Pointer` levels the same way; none for a built-in. The `impl` line (line 390) appends it.
    - `tag` lines in `module` from `_module->scope.symbols` and `scope.imported` of kind `Tag` and `_module->c_visible.tags` (module-c-visibility), split into keyword and name; places from `declared_at` and `TypeTable::find_c_tag`.
    - `hidden` lines from `_module->name_findings` with problem `NotVisible` and an exposing module (`exposing_module`, added by module-c-visibility).
    - `cname` lines in `exports` (line 189): for each name of `c_exported` for which `exported_declarations(module, name)` is not empty, its kind and place from `c_declared`.
    - `static` lines in `members`: for each impl function without `self`, its type's declaration (`impl_type_place`), name, place and `described(decl->sem)`.
    - `blocks` (line 269): `generic` blocks for a `TagDecl` with `type_params` and a body (its name to `body_end`) and an `ImplDecl` with `type_params` (`loc` to `end_loc`); `prototype` blocks for each `Type` of kind `Function` that is no `Decl::type`, from `loc` to `end_loc`.
    - Check: `test_index.sh`'s cases.
8. **Queries** ([src/sema/query.cpp](../src/sema/query.cpp)).
    - `parse_index` dispatches on the first field; records take twelve fields (`access` into `Record`); `span` lines fill `spans`; `member_types` and its lines go; `container` reads `r.container`.
    - `is_call` becomes `r.access == "call"` for a function or method; `callers` and `callees` write the lines of `## Architecture Decisions`; a use with no `function_at` gives the file-scope line.
    - `declaration`, `doc_start` and `source_end` read `spans` (a function definition's end stays its block's); `code_of` cuts comments outside literals; delete the bracket count.
    - `function_block` finds, for a declaration's place, the `top` record targeting it at which a block starts.
    - `find_subjects`: a bare subject (no `::`) also matches the targets of `use` records into C files whose spelled name is the subject, each target once.
    - Check: `test_query.sh` cases.
9. **parseIndex and hover** ([editors/vscode/index.js](../editors/vscode/index.js)): dispatch on `f[0]` with a table of the field count each kind has, ignoring a line with another count; read every new line; `impls` get `type`. `hover`: the target's span (`spans.get(placeKey(target))`, else its line alone) through the new `declarationOf` and `commentOf`; a C file's comment through `appendText`; a macro `use` with access `call` shows `Type of this call` or the `untyped` reason. Delete `MAX_DECLARATION_LINES`' bracket counting from `declarationOf`, keeping the cap.
10. **Completion** ([editors/vscode/completion.js](../editors/vscode/completion.js)): `membersAt` as `## Internal Structure` shows; delete `typeOfName`, `membersOf`, `unqualified`, `pointee`, `elementType`, `returnType`, `CALL`, `INDEX`, `TRAILING_QUALIFIERS` and `VALUE_KINDS`. `complete`: inside a `skip` run of the file, nothing; after `struct `, `union ` or `enum `, the file's `tag` lines of that keyword; after `X::` with no binding `X`, the `statics` of the record at `X`'s target, scoped like methods. `scopeNames`: `cname` lines join the C names; a `generic` block's type parameters and a `prototype` block's parameters as `## Architecture Decisions` says; `export` at file scope; a local's item keeps its type as detail and gets its declaration's doc comment (`doc`, its file and line). Update `module.exports`.
11. **Navigation** ([editors/vscode/navigation.js](../editors/vscode/navigation.js)): `highlights` by access; `implementation` by the `impl` lines' `type` and the definition of a prototype; `typeDefinition` by the `type` lines; `incoming` and `outgoing` as `## Architecture Decisions` says, `itemOf` taking a kind and a detail; `workspaceSymbols` also lists `decl` records of kind `property`, with their container. Drop the `completion.js` import.
12. **skipped.js and the hidden quick fix.** Add [editors/vscode/skipped.js](../editors/vscode/skipped.js) (license header) with `registerSkipped`, refreshed on `index.onDidChange` and as documents open and change, mapping each run's lines through `entryOf`'s mapping and leaving out a run with an edited line; register it in `extension.js`. In [imports.js](../editors/vscode/imports.js) `actionsFor`, a `cove` diagnostic whose start is a `hidden` place gets the quick fix `Import '<module>'`.
13. **Grammar.** In [tools/vscode/gen_grammar.py](../tools/vscode/gen_grammar.py), cut `name_patterns` to the import path segments' pattern, and the import list's braces to `as` and the comment and string patterns; keep `keyword_patterns`' tag rule. Regenerate `editors/vscode/syntaxes/cove.tmLanguage.json` with `make vscode`.
14. **Tests and documents**, as `## Expected Behaviour` and `## Documentation Impact` give them. Run `make` once and `make test` through the guarded wrapper once.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h`, `src/parse/parse_decl.cpp` |
| Modify | `src/sema/index.cpp`, `src/sema/query.cpp`, `src/sema/c_headers.h`, `src/sema/c_headers.cpp`, `src/sema/types.h`, `src/sema/check_macros.cpp` (unseen-c-types'), `src/sema/check_internal.h`, `src/program.h` |
| Modify | `editors/vscode/index.js`, `completion.js`, `navigation.js`, `imports.js`, `extension.js` |
| Create | `editors/vscode/skipped.js` |
| Modify | `tools/vscode/gen_grammar.py`, `editors/vscode/syntaxes/cove.tmLanguage.json` (generated) |
| Modify | `tests/project/test_index.sh`, `test_query.sh`, `test_vscode.sh`, `test_c_header_cache.sh` |
| Modify | `docs/build.md`, `docs/editors.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md`, `editor-completion.md`, `editor-scope-completion.md`, `editor-support.md`, `agent-queries.md`, `README.md` |

---

## Expected Behaviour

Index (`test_index.sh`, each a scratch project):

| Code | Lines |
|---|---|
| `x = 1;`, `x++;`, `p.n += 2;`, `&x`, `return x;` | `x` `write`, `write`, `n` `write` and `p` `read`, `address`, `read` |
| `twice(3)`, `int (*g)(int) = twice;`, `&twice`, `fp(1)` | `call`, `address`, `address`, `fp` `call` |
| a type name, a module name, a label | empty access |
| two modules' `struct Point` with fields `x` and `y`, a value of each and `.` on each | two type numbers; `member` lines for `x` under one and `y` under the other |
| `impl<T> Vec<T> { T at(const Self *self, size_t i) {…} }`, `Vec<int> v; v.at(0).` | the `dot` line's type is `int`'s number; `at`'s member line has type `int (const struct Vec<int> *, size_t)` |
| `T x; x.` with `T: Area` | members `area` with `scoped` `0` |
| `struct Circle { compose Shape base; }` | `Circle`'s members: its fields (rank 0), `Shape`'s fields and methods (rank 1) |
| `static int` / `twice(int x)` / `{ … }` | `span` first the `static` line, signature `)`'s line, last `}`'s line |
| `Point *p;` | `type` from `p` to `struct Point` |
| `impl box_t *` with `typedef struct box box_t;` | the `impl` line ends with `struct box`'s place |
| `#define LIMIT 3` then `LIMIT` | `LIMIT`'s `use` targets the `#define` line in the `.cove` file |
| `CAT(a, b).x` with `CAT` untypable | an `untyped` line with the reason |
| `struct tm *t;` in a file importing `std::libc::time` | a `tag` line `struct tm` for the file |
| a `NotVisible` warning for `low_value` | a `hidden` line naming `low` |
| `impl Point { static Point make(int x, int y) {…} }` | a `static` line under `struct Point`'s place |
| `struct Pair<K, V> { K k; }` and a function type parameter `int (*cb)(int n)` | a `generic` block over `Pair`; a `prototype` block over `(int n)` |

Query (`test_query.sh`):

| Query | Answer |
|---|---|
| `callers twice` with a call, a `&twice` and a file-scope `int (*g)(int) = twice;` | the call line, the address line, the file-scope line |
| `callees main` calling `fp(1)` and `CALL(f)` | the pointer and macro lines |
| `def twice` declared `static int` / `twice(int x)` | `…: function twice: static int twice(int x)` |
| `def url` with `const char *url = "http://x"; // home` | the declaration through `"http://x"`, cut at `// home` |
| `show area` declared by prototype, defined later | the definition's lines |
| `def printf` | the header's declaration |
| `refs Point::x` | the field's uses, qualified by its container |

Extension (`test_vscode.sh` with hand-written indexes; the rest manual):

| Action | Result |
|---|---|
| completion after `p.` with a `dot` line of type 3 | type 3's members, methods filtered by `scope` |
| completion after `p.` with no `dot` line | nothing |
| completion after `struct ` | the file's `struct` tags only |
| completion after `Point::` | `make` |
| completion inside a skipped run | nothing |
| highlight of `x` in `x = 1; f(x);` | Write, then Read |
| incoming calls of `twice` with a call and an address | two items, the second's detail `takes its address: calls through that pointer are not followed` |
| Go to Type Definition on `n` with a `type` line | the line's target |
| Go to Implementation on `struct box` with `impl box_t *` | the impl's head |
| hover on `twice` with a span of three lines | the first two lines, joined, without `{` |
| hover on a C function | its comment as plain text: `<stdio.h>` shows as written |
| a `skip` line | a faded run with the message (manual) |
| the quick fix on a `NotVisible` warning | `import low;` after the last import (stub) |
| a CamelCase local in a fresh file before its first check | no colour; after the check, its semantic colour (manual) |

---

## Verification

- `make` builds, with clang-tidy as the gate; `make test` through the guarded wrapper passes once, the committed grammar current.
- `grep -n 'typeOfName\|membersOf\|returnType\|elementType\|TRAILING_QUALIFIERS' editors/vscode/*.js` finds nothing. `grep -n 'member_types\|_typed\|tag_line' src/sema/` finds nothing.
- In VS Code (manual): `p.` on a new line completes `p`'s own `Point`'s fields when two modules have a `Point`; `v.at(0).` completes for `Vec<Point>`; the call hierarchy of a function whose address is taken shows the labelled item.
- Size: with `BASE` the branch `feature/editor-accuracy-index` started from, `git diff -U0 "$BASE"...HEAD -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'`: `+` lines minus `-` lines at most 240, all lines near 370. The same over `editors/vscode/*.js`: at most 60 net.

---

## Documentation Impact

- `docs/build.md`, "The editor index" (line 261): records of twelve fields with the access table and the container; the `dot`, numbered `member`, `span`, `type`, ten-field `impl`, `untyped`, `tag`, `hidden`, `cname`, `static` lines and the two block kinds, each with an example; drop the old `tag` lines and the sentence that types spelled alike share member lines; "What the index leaves out" loses the own macros. "Queries" (line 408): the new `callers` and `callees` lines, C declarations by name, containers.
- `docs/editors.md`: the feature table (line 50): highlights with writes; implementation from a struct through pointers and of a prototype; type definitions of typedefs, type parameters and C types; the call hierarchy's labelled items. "Completion" (line 266): the receiver from the check, tags after `struct`, statics after `T::`, nothing in skipped lines; drop the paragraph of what completion misses (line 278). Hover from the declaration's lines; C comments as text. "Limits" (lines 370-372): drop the grammar and navigation sentences these close.
- `ARCHITECTURE.md` item 9: completion from `dot` and `member` lines, access, spans, `type` lines, `skipped.js`; item 2: the new end places; item 6: extents and type places; item 7: the query's lines.
- `.agents/ssot/`: `editor-index.md` (drop the navigation gaps this closes, the hover and doc-comment gaps, the bound call detail; record the plan choices: twelve-field records, type numbers, `dot`, `span`, `type` lines), `editor-completion.md` (drop the receiver, generic and merge gaps; keep the size and swizzle ones), `editor-scope-completion.md` (drop the shadowed C name, type parameter and keyword `export` gaps), `editor-support.md` (drop the grammar gap; the semantic colours decision is now met), `agent-queries.md` (drop the C name, container, `//` and `callers` gaps), `README.md` (the editor-completion line).

---

## Potential Challenges

- **Member lines' size**: they are written for each receiver type a `dot` line names, not for every type a detail names, so they shrink for most programs; std's own `.` expressions number std's types once each.
- **Every reader of records**: rename.js, signature.js, module.js, extract.js and imports.js read parsed records by property, so the field change is confined to the two parsers; `grep -n 'f\[10\]\|FIELDS + 1' editors/vscode/` must find nothing after step 9.
- **libclang's type declarations**: `clang_getTypeDeclaration` of a built-in type is a null cursor (`clang_Cursor_isNull`), which leaves `type_place` empty.
- **A prototype block's place**: `Type::loc` of a function type is its `(` ([parse_decl.cpp:1223](../src/parse/parse_decl.cpp#L1223)); the block must not start at a function declaration's own type, whose parameters the function block holds.

---

## Critical Files

- [src/sema/index.cpp](../src/sema/index.cpp): the whole indexer; `path`, `qualifiers`, `callee`, `record`, `members`.
- [src/sema/query.cpp](../src/sema/query.cpp): `parse_index`, `Querier`.
- [editors/vscode/completion.js](../editors/vscode/completion.js): `membersOf`, the precedent for the member order now computed in C++.
- [editors/vscode/index.js:354-426](../editors/vscode/index.js#L354), [:456-516](../editors/vscode/index.js#L456): `parseIndex`, `declarationOf`, `commentOf`.
- [editors/vscode/navigation.js](../editors/vscode/navigation.js): every provider.
- [src/sema/check_impl.cpp:471-510](../src/sema/check_impl.cpp#L471): `bound_method_call_type`, which gives `Self`'s substitution.
- [src/sema/types.h:76-82](../src/sema/types.h#L76): `Substitution`, `bind_function_type_args`.
- [tools/vscode/gen_grammar.py:91-135](../tools/vscode/gen_grammar.py#L91): the patterns.
- The earlier plans' sections this builds on: unseen-c-types' macro call types and `skip` lines, module-c-visibility's `NotVisible` and `c_visible.tags`, checked-names-and-calls' `OWN_DEFINES`.

---

## Non-Goals

- **Which impl a bound call reaches.** The instances are made in the backend, after the index is written; the call is labelled instead.
- **Swizzles in completion** (user decision, 2026-11-26).
- **Locals and C declarations in workspace symbols**: see editor-accuracy's addendum.
- **Debugger names**: [editor-accuracy-debugger](editor-accuracy-debugger.md).

---

## Notes

[^budget]: Estimate for `src/`, in code lines added: index.cpp 175 (access 22, records and containers 10, macro calls and `untyped` 9, numbering and `dot` 14, `receiver_members` 40 against 30 removed, spans 16, `type_target` and `name_target` 24, `impl_type_place` 10, `tag` 10, `hidden` 6, `cname` 5, `static` 7, blocks 10); the parser 8; ast.h 4; the header reader 30 (extents 5, type places 13, own macro places 6, the cache 6); `untyped_calls` 3; query.cpp 60 (dispatch 10, access lines 22, spans and `code_of` 16, `function_block` 5, C names 7) against 45 removed (`member_types` 8, bracket count 22, `is_call` and old parsing 15). About 280 added and 45 removed. The extension: index.js 45 added, 35 removed; completion.js 40 added, 95 removed; navigation.js 55 added, 20 removed; skipped.js 25; imports.js 15; extension.js 2.

[^dot]: The receiver's type exists only in the checked text: casts, parenthesized operands, `->`, calls of macros and pointers, type parameters and shadowed names all need the checker's answer at that `.`. Recording the operand's type at each operator is the smallest record that gives it, and the incomplete `p.` that part 1's recovery parses gives one for the text being typed. Completing from members written per spelling was rejected: two types spelled alike would still share a key.

[^grammar]: The grammar cannot resolve names, so any rule that colours a name as a type or a function is a guess, which is wrong for a lower-case typedef, a function-like macro or a function pointer. The index's semantic tokens colour every name the check resolves, a moment after the file opens or a pause in typing; until then, names are uncoloured rather than wrongly coloured. Markdown `cove` blocks, which have no index, keep the keywords, literals, comments and tag names.
