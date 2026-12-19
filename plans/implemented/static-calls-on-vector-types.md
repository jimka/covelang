# Static Calls Through Typedefs — Implementation Plan

## Overview

A typedef names its type's static functions: `T::f()` and `T::Tr::f()` call the static function `f` of the impls on the type that `T` names, whatever kind of type an impl can be on. `T` may be a Cove typedef (`typedef float<4,4> Mat4f;` then `Mat4f::identity()`; `typedef int Index;` then `Index::zero()`), one of another module (`types::Mat4f::identity()`, `math::Mat4f::perspective(…)` through an export line), or a C header's typedef (`size_t::max()`, `__m128::splat(1)`). Spec 3.7 already gives this to typedefs of C structs. This plan replaces the 2026-11-21 rule that static functions of an impl on a built-in or pointer type are called only as `Self::f()` ([spec 3.4](docs/spec/3-impl-blocks-and-traits.md#34-calls), [3.8](docs/spec/3-impl-blocks-and-traits.md#38-impls-on-built-in-and-pointer-types)). A type written without a typedef stays no name before `::`: `int::zero()` and `float<4,4>::identity()` are syntax errors, as today. `std::math` (plans/std-math.md) needs the rule for glam-style constructors.

The change is a simplification of the resolver's qualified-name path ([src/sema/resolve.cpp:1040](src/sema/resolve.cpp#L1040)): one branch for a Cove typedef and one for a C typedef replace four branches, and the `Self::f()` advice goes. A new lookup helper serves the resolver and the editor index. The checker's hint for a static function called with `.` changes by one condition ([src/sema/check_impl.cpp:437](src/sema/check_impl.cpp#L437)). The index writes `static` lines where `T::` is written ([src/sema/index.cpp:1926](src/sema/index.cpp#L1926)), so completion no longer follows `type` lines ([editors/vscode/completion.js:499](editors/vscode/completion.js#L499)). Docs: spec 3.4, 3.7, 3.8, 7.11 and 7.17, the tour, the README, two rationale pages, the porting guide, the conventions, the editor-index reference, ARCHITECTURE.md and the decision files. Tests: a new run test, a new project test and a new diagnostics test; three existing tests change.

**Budget: `src/` grows by at most 25 lines of code and 50 lines in total** (insertions minus deletions from `git diff --numstat main -- src`; code lines are lines that are neither blank nor comments, lines holding only a brace included). The estimate is 17 code lines: `lookup.h`/`lookup.cpp` +8, `resolve.cpp` −14, `check_impl.cpp` −1, `index.cpp` +24. `editors/vscode/completion.js` changes one line, outside the budget.[^budget]

---

## Architecture Decisions

### Decisions made by the user

- **2026-12-18:** change spec 3.8 before `std::math`, so constructors read `Mat4f::perspective(…)`.
- **2026-12-18:** a typedef names its type's static functions, for every typedef of a type an impl can be on (`typedef int Index;` then `Index::zero()`, `size_t::max()`), as spec 3.7 allows for C structs. This replaces the 2026-11-21 restriction to `Self::f()` for typedef names. A bare `int::zero()` still does not parse and stays so. Typedefs are transparent: `uint64_t::make()` calls `impl size_t`'s `make` on LP64, as methods already do.
- **2026-12-18:** the `cove query` gap for impl functions of built-in types (`cove query def Vec3f::sum` finds nothing, and the container prints as `float::sum`) gets its own plan, `plans/query-impls-on-built-in-types.md`, written after this one.

### The type's impls answer, whichever typedef names it

The precedent is the mock-target branch of `resolve_impl_path` ([src/sema/resolve.cpp:1080](src/sema/resolve.cpp#L1080)). For `std::test::mock`'s `T::m` it already reads a Cove typedef's type with `typedef_head_type`, finds the impls on that type with `impl_type_symbol` ([src/sema/impls.cpp:82](src/sema/impls.cpp#L82)) and calls `resolve_type_path`. That branch becomes the rule for every typedef. `impl_type_symbol` keys a type's impls by the type and ignores its qualifiers, so the typedef only says which type is meant:

| Written | Typedef from | Impl | Calls |
| --- | --- | --- | --- |
| `Mat4f::identity()` after `import linear { Mat4f };` and `import geometry;` | `linear` | `impl Mat4f` in `geometry` | `geometry__float_x4x4__identity()` |
| `geometry::Mat4f::scale(2)` | `linear`, passed on by `export { linear::Mat4f };` in `geometry` | `impl Mat4f` in `geometry` | `geometry__float_x4x4__scale(2)` |
| `linear::Vec3f::splat(3)` | `linear` | `impl float<3>` in `geometry` | `geometry__float_x3__splat(3)` |
| `Index::first()` | `linear`'s `typedef int Index;` | `impl Index` in `geometry` | `geometry__int__first()` |
| `size_t::lanes()` and `uint64_t::lanes()` | two headers, both `unsigned long` on LP64 | `impl size_t` in `geometry` | `geometry__unsigned_long__lanes()` |
| `lanes4::splat(4)`, a header's vector of 4 `float` | a test header | `impl float<4>` in `geometry` | `geometry__float_x4__splat(4)` |

The impl must be in scope in the calling file, as for any `T::f` (spec 3.5): its module is the file's own, imported directly, or passed on by an export line of a module the file imports. `lookup_impl_function` checks this, and reports an impl that exists out of scope with "'identity' is defined in an impl in module 'kit', which this file does not import (spec 3.5)".

### One helper for what a Cove typedef names

`typedef_impls(sym, impls, types)` in `src/sema/lookup.cpp` returns the symbol whose impls `T::f` searches when `T` is the Cove typedef `sym`: the struct its chain of plain typedefs ends at (`struct_behind`), else the C struct it ends at (`c_struct_behind`), else the impls' symbol of the type it names (`typedef_head_type`, then `impl_type_symbol`), else null. The first two are the resolver's struct branches today, in today's order, so a typedef of a struct resolves exactly as before. The resolver and the index both call `typedef_impls`, so completion offers what resolution finds.

A C typedef takes `impl_type_symbol` of its type, which for a struct gives the struct's tag symbol that `c_typedef_struct` gives today.[^c-typedef]

### No typedef-specific errors remain

A typedef whose type has no such static function gets `resolve_type_path`'s existing message: `'size_t' has no static function named 'make'`. A null symbol (a typedef of an array, a function, or a type no impl has) gives the same message through its `no_impls`. So the "not a struct or trait; … called as 'Self::f()' inside the impl" messages for typedefs, `self_call_advice` and the C-typedef branch of `report_unknown_head` are deleted. A head that is no type, such as a variable, keeps "is not a struct or trait (spec 3.4)".[^no-type-before-colons]

### The `.` hint names the typedef form

A static function called with `.` on a value of a built-in, pointer, vector or matrix type gets the hint a C struct named by its tag already gets: `call it as 'Self::zero()' in its impls or through a typedef (spec 3.1)`. A Cove struct, which has a name of its own, keeps `call it as 'Point::at()'`.

### `static` lines where `T::` is written; completion reads only those

The extension offers the static functions after `T::` from the index's `static` lines, keyed by the place of the declaration the record at `T` names. Today it first follows that declaration's `type` line, which goes through pointers: after `PointPtr::`, with `typedef Point *PointPtr;`, it would offer `impl Point`'s statics, which `PointPtr::f` does not call. A built-in, vector or matrix type has no declaration, so its impls get no `static` lines at all ([src/sema/index.cpp:1027](src/sema/index.cpp#L1027) gives `NO_TARGET`).

The index now writes, at each segment written before `::` that names a typedef, Cove's or a header's, or is `Self`, a `static` line for each static function of the impls that segment names (the symbol resolution uses), keyed by the record's own target. `members` still writes a struct's lines under the struct. Completion then reads only the lines under the record's target and no longer follows `type` lines.[^use-site]

The index lines this plan writes, for `plans/query-impls-on-built-in-types.md` to build on:

- `static|<declaration place>|<name>|<function place>|<type>`: under a struct's, union's or enum's declaration, from `members`, as today; and, new, under the declaration a segment before `::` names, written only where some `T::` or `Self::` is written: a Cove typedef's place, a C typedef's header place, or the impl head's place for `Self`.
- Unchanged: `impl|<head place>|<trait place>|<type place>`, with an empty type place for a built-in, vector, matrix or pointer type; and the `top` record of each impl function, whose container is `impl_function_spelling` without the name, the type as `describe_type` writes it (`float<3>`, `unsigned long`).

---

## Public API

```cpp
// src/sema/lookup.h, after c_struct_behind
/**
 * The symbol whose impls `T::f` searches when `T` is the Cove typedef `sym` (spec 3.4): the struct its chain of plain
 * typedefs ends at, Cove's or C's (spec 3.7), else the impls' symbol of the type it names (spec 3.8); null if none.
 */
const Symbol *typedef_impls(Symbol &sym, const ImplTable &impls, TypeTable &types);
```

The language rule is in Overview. Mangled names stay `<impl module>__<C-name form>__f` (spec 3.6). The typedef's name never appears in the generated C.

---

## Internal Structure

`typedef_impls` ([src/sema/lookup.cpp](src/sema/lookup.cpp), after `c_struct_behind`):

```cpp
const Symbol *typedef_impls(Symbol &sym, const ImplTable &impls, TypeTable &types) {
    if (Symbol *type = struct_behind(sym)) {
        return type;
    }

    const TagInfo *behind = c_struct_behind(sym, types);
    const SemType *named = behind == nullptr ? typedef_head_type(sym, types) : nullptr;

    return behind != nullptr ? behind->sym : named != nullptr ? impl_type_symbol(impls, named) : nullptr;
}
```

`resolve_impl_path` ([src/sema/resolve.cpp:1040](src/sema/resolve.cpp#L1040)) after the change, unchanged lines elided:

```cpp
const CName *c_typedef = is_self ? nullptr : c_typedef_name(_module, segments.first(head_length));
path.qualifiers.assign(segments.size() - 1, {});

// A C typedef names the impls of its type, a struct's or any other (spec 3.4, 3.7, 3.8).
if (c_typedef != nullptr) {
    path.qualifiers[head_length - 1].c_typedef = c_typedef;
    resolve_type_path(path, c_typedef->type != nullptr ? impl_type_symbol(_impls, c_typedef->type) : nullptr, rest);

    return true;
}

…  // head, Self, report_unknown_head: unchanged

} else if (head->kind == SymbolKind::Trait) {
    resolve_trait_method_path(path, *head, rest);
} else if (head->kind == SymbolKind::Typedef) {
    // A typedef names the impls of its type (spec 3.4), mock's `T::m` too (spec 7.9).
    resolve_type_path(path, typedef_impls(*head, _impls, _types), rest);
} else if (Symbol *type = struct_behind(*head)) {
    resolve_type_path(path, type, rest);
} else {
    error(path.loc(), "'" + head->name + "' in '" + path.spelling() + "' is not a struct or trait (spec 3.4)");
}
```

`method_call_type` ([src/sema/check_impl.cpp:434](src/sema/check_impl.cpp#L434)):

```cpp
// A Cove struct is named before `::`; any other type, a C struct named by its tag included, through a typedef
// (spec 3.4, 3.7, 3.8).
const std::string &type_name = function.impl->type->name;
bool named = function.impl->type->type == nullptr && !type_name.starts_with("struct ");
std::string as = named ? "'" + type_name + "::" + function.name + "()'"
                       : "'Self::" + function.name + "()' in its impls or through a typedef";
```

The index ([src/sema/index.cpp](src/sema/index.cpp)) gains three members, used in `qualifiers` and `members`:

```cpp
/** A `static` line under the declaration at `type` for impl function `function`, named `name`. */
std::string static_line(const std::string &type, const std::string &name, const Symbol &function) {
    return "static\t" + type + '\t' + name + '\t' + target_of(function.loc) + '\t' +
           described(function.decl->sem) + '\n';
}

/**
 * Keep a `static` line at `to`, the declaration a segment before `::` names, for each static function of the impls of
 * `owner`, the symbol that segment names for resolution (spec 3.4), which completion offers after it.
 */
void statics_at(const std::string &to, const Symbol *owner) {
    if (owner == nullptr || to == NO_TARGET) {
        return;
    }

    for (const ImplInfo &impl : _program.impls.all) {
        for (const auto &[name, function] : impl.functions) {
            if (impl.type == owner && !function->decl->has_self) {
                _sorted.push_back(static_line(to, name, *function));
            }
        }
    }
}

/** The symbol of the type impl block `decl` is on, which `Self` names in it; null for an impl collection rejected. */
const Symbol *impl_owner(const ImplDecl &decl) const {
    auto found = std::ranges::find(_program.impls.all, &decl, &ImplInfo::decl);

    return found != _program.impls.all.end() ? found->type : nullptr;
}
```

In `qualifiers` ([src/sema/index.cpp:1926](src/sema/index.cpp#L1926)) each of the three branches keeps its target in a local `to`, records as today, then calls `statics_at`:

| Branch | `owner` |
| --- | --- |
| `Self` (`name.self_impl`) | `impl_owner(*name.self_impl)` |
| `qualifier.sym` | `typedef_impls(*qualifier.sym, _program.impls, _program.types)` when `qualifier.sym->kind == SymbolKind::Typedef`, else null (a struct's lines come from `members`) |
| `qualifier.c_typedef` | `impl_type_symbol(_program.impls, qualifier.c_typedef->type)`, null when the type is null |

---

## Ordered Implementation Steps

1. **Helper.** Declare `typedef_impls` in [src/sema/lookup.h](src/sema/lookup.h) after `c_struct_behind` (Public API) and define it in [src/sema/lookup.cpp](src/sema/lookup.cpp) after `c_struct_behind` (Internal Structure). Check: `grep -n typedef_impls src/sema/lookup.*` shows two lines.

2. **Resolver.** In `resolve_impl_path` ([src/sema/resolve.cpp:1040](src/sema/resolve.cpp#L1040)):
    - replace the `c_struct` line (1050) and the C-struct branch (1053 to 1058) by the C-typedef branch of Internal Structure;
    - replace the branches from `struct_behind` (1076) to the typedef error (1086) by the typedef branch and the `struct_behind` branch of Internal Structure; the final `else` stays;
    - update its doc comment (1034): `T` may be `Self`, a struct, a Cove typedef or a C typedef of any type an impl can be on (spec 3.4, 3.7, 3.8).
   
   Delete `self_call_advice` (1094 to 1098). In `report_unknown_head` (1117) delete the `c_typedef` local and its branch (1120, 1124 to 1126), and drop "a C typedef, which is no struct," from its doc comment. Check: `grep -n "self_call_advice\|c_typedef_struct\|c_struct_behind" src/sema/resolve.cpp` finds nothing.

3. **Checker hint.** In `method_call_type` ([src/sema/check_impl.cpp:434](src/sema/check_impl.cpp#L434)) replace the lines from the comment at 434 to the `as` assignment (440) by those of Internal Structure. Check: step 10's `builtin_impl_calls` expectation.

4. **Index.** In [src/sema/index.cpp](src/sema/index.cpp) add `static_line`, `statics_at` and `impl_owner` (Internal Structure) beside `impl_type_place` (line 1027); make `members` ([line 157](src/sema/index.cpp#L157)) push `static_line(type, name, *function)`; in `qualifiers` ([line 1926](src/sema/index.cpp#L1926)) call `statics_at` in its three branches as the table in Internal Structure says. Update the doc comments of `members` (a `static` line also under each declaration a segment before `::` names, from `qualifiers`) and `qualifiers`. Check: step 8's project test.

5. **Completion.** In `staticNames` ([editors/vscode/completion.js:499](editors/vscode/completion.js#L499)) replace `const target = record?.target && (found.index.types.get(placeKey(record.target)) ?? record.target);` by `const target = record?.target;`. Its doc comment ends "on the type its record names, under the declaration the record targets". Check: step 10's `test_vscode.sh` case.

6. **Size check.** `git diff --numstat main -- src` totals at most 50 added minus deleted lines; at most 25 of them code.

7. **Run test** `tests/run/vector_statics/`: create the files of [Addendum: test files](#addendum-test-files) and `expected.txt`:

    ```text
    1 1 2
    3 0 4 2
    1 4 4
    ```

8. **Project test** `tests/project/test_typedef_statics.sh` (license header as in `test_vector_types.sh`): copy the run test's `main.cove`, `linear.cove`, `geometry.cove` and `lanes.h` into `source/`, `rm -rf source/net`, then:
    - `prints "$(cat "$run/expected.txt")" "$COVE" run --cflag -pedantic-errors --cflag -Werror`;
    - `grep -qF` in `build/debug/c/main.c` for `geometry__float_x4x4__identity()`, `geometry__float_x4x4__scale(2)`, `geometry__float_x3__splat(3)`, `geometry__float_x4__splat(4)` and `geometry__int__first()`; `grep -cF` is 2 for `geometry__float_x3__geometry__Origin__origin()` and for `geometry__unsigned_long__lanes()`;
    - `out=$("$COVE" check --index | tr '\t' '|')`, then `grep -qP` each of these, `<type>` being any text: `^static\|source/linear\.cove\|3\|20\|identity\|source/geometry\.cove\|12\|18\|`, `^static\|source/linear\.cove\|3\|20\|scale\|source/geometry\.cove\|16\|18\|`, `^static\|source/linear\.cove\|2\|18\|splat\|source/geometry\.cove\|22\|18\|`, `^static\|source/linear\.cove\|2\|18\|origin\|source/geometry\.cove\|28\|17\|`, `^static\|source/linear\.cove\|4\|13\|first\|source/geometry\.cove\|40\|18\|`;
    - `grep -cP '^static\|[^|]+\|\d+\|\d+\|lanes\|source/geometry\.cove\|46\|19\|'` is 2: one under `size_t`'s header place, one under `uint64_t`'s; and `grep -qP '^static\|[^|]+\|\d+\|\d+\|splat\|source/geometry\.cove\|34\|21\|'` for `lanes4`;
    - `! grep -qP '^static\|source/linear\.cove\|3\|20\|splat\|'`: `Mat4f` gets only `float<4,4>`'s statics.

9. **Diagnostics test** `tests/diagnostics/typedef_statics/`: create `main.cove`, `shapes.cove` and `kit.cove` of [Addendum: test files](#addendum-test-files), and `expected.txt`:

    ```text
    main.cove:20:15: error: 'Vec2f' has no static function named 'missing'
    main.cove:21:15: error: 'sum' is a method of 'Vec2f', not a static function; call it on a value, as in 'x.sum()' (spec 3.4)
    main.cove:22:18: error: 'Vec2fPtr' has no static function named 'make'
    main.cove:23:15: error: 'Mat3f' has no static function named 'identity'; 'identity' is defined in an impl in module 'kit', which this file does not import (spec 3.5)
    ```

10. **Existing tests.**
    - [tests/diagnostics/qualified_heads/](tests/diagnostics/qualified_heads/): `expected.txt` lines 2 and 3 become `main.cove:12:12: error: 'size_t' has no static function named 'make'` and `main.cove:16:12: error: 'ulong' has no static function named 'make'`. Line 1 of `main.cove` becomes `// What the first segment of a qualified name names: a typedef whose type has no such static function, or a C name (spec 3.4).`, one line still.
    - [tests/diagnostics/builtin_impl_calls/expected.txt](tests/diagnostics/builtin_impl_calls/expected.txt) line 4: `main.cove:32:13: error: 'zero' is a static function of 'int'; call it as 'Self::zero()' in its impls or through a typedef (spec 3.1)`.
    - [tests/project/test_vscode.sh](tests/project/test_vscode.sh): after the hand-written `T::` case (line 1122), add one modelled on it: a file whose line 2 is `    PP::`; an index with a `use` record of kind `type` at `PP` whose target is a place P, a `type` line from P to a place Q, a `static` line `make` under Q and a `static` line `own` under P. Completion at the end of `    PP::` offers `['own']`: only the lines under the record's target. If an existing real-index case expects statics after a typedef by its `type` line, it still passes, as the index now writes them under the typedef; adjust it only if it checked the index lines themselves.

11. **Spec 3.** In [docs/spec/3-impl-blocks-and-traits.md](docs/spec/3-impl-blocks-and-traits.md):
    - line 82: keep the first sentence. Replace the sentence from "A first segment that names a type that is no struct" up to "one that names another C name is an error that says so." by: "`T` may be a typedef, Cove's or a header's, of any type an impl can be on (3.7, 3.8), whatever its qualifiers, also through a module (`m::Index::zero`): `T::f` and `T::Tr::f` then name the static functions of the impls on the type it names, however their heads name that type. With `typedef float<4,4> Mat4;` and `impl float<4,4> { static Mat4 identity() … }` in module `geo`, `Mat4::identity()` is `geo__float_x4x4__identity()`. Typedefs are transparent, so every typedef of one type names the same functions: on LP64, `size_t` and `uint64_t` are both `unsigned long`, and `uint64_t::make()` calls `impl size_t`'s `make`, as `x.make()` would find it for a `uint64_t x`. A type written without a typedef is no name: `int::zero()` and `float<4,4>::identity()` are syntax errors. A typedef whose type has no such static function is an error: `'size_t' has no static function named 'make'`. A first segment that names another C name is an error that says so."
    - 3.7, the bullet "Static functions are called through a C or Cove typedef of the struct …": append "(3.4)" after its examples.
    - line 215, 3.8: "**Static functions** are called as `Self::f()` inside the type's impls, or through a typedef of the type, `Index::zero()` with `typedef int Index;` or `size_t::max()` (3.4); the type itself is no name before `::`, so `int::zero()` is a syntax error."

12. **Spec 7.11 and 7.17.** [docs/spec/7-11-vector-types.md:56](docs/spec/7-11-vector-types.md#L56): after "names the same type as `impl Vec3`", add ", and a static function `zero` of either is called through any typedef of the type, `Vec3::zero()` (3.4)". [docs/spec/7-17-matrix-types.md:66](docs/spec/7-17-matrix-types.md#L66): after "`main__float_x2x2__trace`", add "; a static function is called through a typedef, `Mat2::identity()` (3.4)".

13. **Tour.**
    - [docs/tour.md:312](docs/tour.md#L312), Methods on built-in and pointer types: after the paragraph that follows the first code block, add: "A static function of such an impl is called through a typedef of the type, `Index::zero()` with `typedef int Index;`, or as `Self::zero()` inside the impl; `int::zero()` is no name. Typedefs are transparent: on LP64 `size_t` and `uint64_t` are one type, so `uint64_t::make()` calls `impl size_t`'s `make`."
    - [docs/tour.md:665](docs/tour.md#L665), Vector types: "methods through `impl Vec3` as for `int`" becomes "methods and static functions through `impl Vec3` as for `int`, such as `Vec3::zero()`".
    - [docs/tour.md:680](docs/tour.md#L680), Matrix types: add "Static functions of `impl Mat4` are called as `Mat4::identity()`." before "the rules are in".

14. **README.** [README.md:67](README.md#L67), Methods: after "and `x.m()` calls them", add ", and `T::f()` a static function, also through a typedef such as `size_t` or `Vec3`".

15. **Rationale.**
    - [docs/rationale/methods-and-impl-blocks.md](docs/rationale/methods-and-impl-blocks.md), at the end of **Why.**: "A typedef names its type's static functions, so `Index::zero()` with `typedef int Index;`, `size_t::max()` and `Mat4::identity()` call them as `Meter::new()` does, and a type's constructors read alike whatever the type. The typedef only says which type is meant: every typedef of one type, `size_t` and `uint64_t` on LP64, names the same functions, as `.` finds the same methods for both." Under **Not chosen.**: "`int::zero()` or `float<4,4>::identity()`, the type itself before `::`: an expression starting with a type keyword needs a parser of its own, for a form any typedef already gives."
    - [docs/rationale/vector-types.md](docs/rationale/vector-types.md): in the whole-file example, add `static Vec3 splat(float x)`, returning `(Vec3){ x, x, x }`, as the first function of `impl Vec3`, and after `point` a function `Vec3 ones()` returning `Vec3::splat(1)`, each over several lines as the page's others; add their generated C to the C block, copied from `cove emit` and abridged as its other lines.

16. **Porting guide.** In the C-patterns table of [docs/from-c.md](docs/from-c.md), after the row at line 287 (`float m[4][4]` …), add: "| A constructor per vector or matrix type, `vec3_splat(x)` or `mat4_identity()` | `Vec3::splat(x)` and `Mat4::identity()`, static functions of `impl Vec3` and `impl Mat4` | [Methods and impl blocks](rationale/methods-and-impl-blocks.md) |".

17. **Conventions.** [docs/conventions.md:232](docs/conventions.md#L232): append "; on a built-in, vector or matrix type too, called through its typedef (`Mat4f::identity()`)".

18. **Editor-index reference.** [docs/build/editor-index.md:169](docs/build/editor-index.md#L169): the paragraph becomes "A `static` line, nine fields, gives each static function of an impl: `static`, the place of a declaration, the function's name, its place and its type. Each static function of an impl on a struct, union or enum is under that type's declaration, as the impl line gives it. Where a name before `::` is written, the static functions it names are also under the declaration its record targets: a Cove typedef's, a header's typedef's, or for `Self` the impl head's ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)); completion after `T::` offers those." Keep the example; add a second one from step 8's output.

19. **ARCHITECTURE.md.**
    - stage 3, the sentence "`T::f` and `T::Tr::f` resolve to impl functions, with what each segment …": after "resolve to impl functions", insert ", `T` a struct, a Cove typedef (`typedef_impls`: the struct its chain ends at, else the impls of the type it names) or a C typedef (`impl_type_symbol` of its type)";
    - the editor index's paragraph, "and a `static` line for each impl function without `self` under that declaration (both in `Indexer::members`)": add "and, at each segment before `::` naming a typedef or `Self`, one for each static function of the impls it names under the declaration its record targets (`statics_at`, `impl_owner`, from `qualifiers`)";
    - the `staticNames` sentence: "the `static` lines of the type the record at `T` of `T::` names, a typedef's through its `types` line" becomes "the `static` lines under the declaration the record at `T` of `T::` targets".

20. **Decisions.**
    - [.agents/ssot/impls-on-built-in-and-pointer-types.md](.agents/ssot/impls-on-built-in-and-pointer-types.md): summary line "static functions as `Self::f()` or through a typedef"; in the decision paragraph, "static functions only as `Self::f()`" becomes "static functions as `Self::f()` or through a typedef of the type, Cove's or C's (user decision, 2026-12-18, replacing 2026-11-21's `Self::f()` only), typedefs being transparent (`uint64_t::make()` calls `impl size_t`'s on LP64); the type itself is no name before `::`"; a Details bullet **Static functions through typedefs (2026-12-18)** with the two user decisions of this plan and its plan choices: one helper, `typedef_impls`, for resolution and the index; `static` lines where `T::` is written, completion no longer following `type` lines; `cove query` for these impls deferred to `plans/query-impls-on-built-in-types.md`.
    - [.agents/ssot/README.md:74](.agents/ssot/README.md#L74): "static functions only as `Self::f()`" becomes "static functions as `Self::f()` or through a typedef".
    - [.agents/ssot/impls-and-traits.md:30](.agents/ssot/impls-and-traits.md#L30): "their static functions are called only as `Self::f…`" becomes "their static functions are called as `Self::f()` or through a typedef".

21. **Finish.** `make`, `make lint`, `make test` (through the guard), `make docs`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/sema/lookup.h` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `editors/vscode/completion.js` |
| Create | `tests/run/vector_statics/main.cove` |
| Create | `tests/run/vector_statics/linear.cove` |
| Create | `tests/run/vector_statics/geometry.cove` |
| Create | `tests/run/vector_statics/lanes.h` |
| Create | `tests/run/vector_statics/expected.txt` |
| Create | `tests/project/test_typedef_statics.sh` |
| Create | `tests/diagnostics/typedef_statics/main.cove` |
| Create | `tests/diagnostics/typedef_statics/shapes.cove` |
| Create | `tests/diagnostics/typedef_statics/kit.cove` |
| Create | `tests/diagnostics/typedef_statics/expected.txt` |
| Modify | `tests/diagnostics/qualified_heads/main.cove` |
| Modify | `tests/diagnostics/qualified_heads/expected.txt` |
| Modify | `tests/diagnostics/builtin_impl_calls/expected.txt` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/spec/3-impl-blocks-and-traits.md` |
| Modify | `docs/spec/7-11-vector-types.md` |
| Modify | `docs/spec/7-17-matrix-types.md` |
| Modify | `docs/tour.md` |
| Modify | `README.md` |
| Modify | `docs/rationale/methods-and-impl-blocks.md` |
| Modify | `docs/rationale/vector-types.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/conventions.md` |
| Modify | `docs/build/editor-index.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/impls-on-built-in-and-pointer-types.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/impls-and-traits.md` |

---

## Expected Behaviour

With `typedef float<3> Vec3f;`, `typedef float<4,4> Mat4f;` and `typedef int Index;` in module `linear`, the impls in module `geometry` (which passes on `linear::Mat4f`), and the calling file importing `linear { Mat4f, Index }`, `geometry { Origin }`, `stddef.h` and `stdint.h`:

| Call | Result | Test |
| --- | --- | --- |
| `Mat4f::identity()` | `geometry__float_x4x4__identity()` | run, project |
| `geometry::Mat4f::scale(2)` | `geometry__float_x4x4__scale(2)` | run, project |
| `linear::Vec3f::splat(3)`, from `impl float<3>` | `geometry__float_x3__splat(3)` | run, project |
| `linear::Vec3f::origin()` and `linear::Vec3f::Origin::origin()`, a trait's static function | `geometry__float_x3__geometry__Origin__origin()` | run, project |
| `lanes4::splat(4)`, a header's vector typedef | `geometry__float_x4__splat(4)` | run, project |
| `Index::first()`, a Cove typedef of `int` | `geometry__int__first()` | run, project |
| `size_t::lanes()` and `uint64_t::lanes()`, two C typedefs of `unsigned long` | `geometry__unsigned_long__lanes()` for both | run, project |
| `Self::scale(1)` inside `impl Mat4f` | unchanged | run |
| `M::identity()` after `import linear { Mat4f as M }`; `ctm::f()` with a header's `typedef const struct tm ctm;` | the same lookup | none |
| `Point::make()`, `Pt::make()` with `typedef struct Point Pt;`, `FILE::f()` | unchanged | existing tests |
| `Vec2f::missing()`, no such function | "'Vec2f' has no static function named 'missing'" | diagnostics |
| `Vec2f::sum()`, a method | "'sum' is a method of 'Vec2f', not a static function; …" | diagnostics |
| `Vec2fPtr::make()`, `typedef float<2> *Vec2fPtr;` with no impl on `float<2> *` | "'Vec2fPtr' has no static function named 'make'" | diagnostics |
| `Mat3f::identity()`, the impl in a module the file does not import | "… has no static function named 'identity'; 'identity' is defined in an impl in module 'kit', which this file does not import (spec 3.5)" | diagnostics |
| `size_t::make()`, `ulong::make()`, no such function | "'size_t' has no static function named 'make'" | diagnostics |
| `n.zero()` on an `int` | "… call it as 'Self::zero()' in its impls or through a typedef (spec 3.1)" | diagnostics |
| `x::f()` for a local `x`, `printf::x()` | unchanged messages | existing tests |
| `int::zero()`, `float<4>::splat(1)` | "expected an expression, found 'int'" (or 'float'), unchanged | none |
| Completion after `Mat4f::` | `identity` and `scale`, from `static` lines under `Mat4f`'s declaration | project (index), manual |
| Completion after `PointPtr::` with `typedef Point *PointPtr;` | only the statics of impls on `Point *` | `test_vscode.sh` (the no-hop rule) |
| Completion after `Self::` in `impl Vec3f` | `Vec3f`'s statics, under the typedef the head names | manual |
| Go to definition on `Mat4f` in `Mat4f::identity`, and on `identity` | the typedef, and the impl's function | manual |

---

## Verification

- `make` and `make lint` build without warnings.
- `make test` through the guard: the new run, project and diagnostics tests and the changed ones pass; the documents' whole-file blocks compile, `docs/rationale/vector-types.md`'s included; the mock tests (`test_mocks.sh`) still pass through the merged typedef branch.
- `make docs` builds.
- Size: step 6.
- `grep -rn "inside the impl (spec 3.4, 3.8)" src tests docs` finds nothing.
- Manual, in VS Code after `make vscode`: in a project laid out as the run test, type `Mat4f::`, `Index::` and `size_t::` and see their statics; type `Self::` in `impl Mat4f`; hover `identity`; go to definition on `Mat4f` and on `identity`.

---

## Documentation Impact

Spec 3.4, 3.7, 3.8, 7.11 and 7.17 state the rule; the methods rationale explains it; the tour, the README, the vector rationale, the porting guide and the conventions show or link it (steps 11 to 17). `docs/build/editor-index.md` documents where `static` lines are written. No `lib/` change, so `make api-docs` does not run; `std::math` uses the form.

---

## Potential Challenges

- **The mock tests.** Mock's `T::m` took the typedef branch only for typedefs no struct is behind; it now takes `typedef_impls`, which tries the struct branches first, in the same order as before, so a mock target resolves as today. `test_mocks.sh` confirms it.
- **A C struct a C file defines and another only declares** (`shared_impl_symbol`): `T::f` resolution searched the tag's own symbol before this plan, and still does, and completion now offers exactly those; nothing changes for it.
- **Columns in step 8.** The index's columns count bytes from 1; the expected ones were counted on the test files, so a reformatting of those files must update them.

---

## Critical Files

- [src/sema/resolve.cpp:1040](src/sema/resolve.cpp#L1040) `resolve_impl_path` and its mock branch (the precedent), `report_unknown_head`, `resolve_type_path`, `report_no_static_function`.
- [src/sema/lookup.cpp:435](src/sema/lookup.cpp#L435) `c_typedef_name`, `typedef_head_type`, `struct_behind`, `c_struct_behind`.
- [src/sema/impls.cpp:82](src/sema/impls.cpp#L82) `impl_type_symbol`; `lookup_impl_function` for the scope rule.
- [src/sema/check_impl.cpp:425](src/sema/check_impl.cpp#L425) `method_call_type`.
- [src/sema/index.cpp:142](src/sema/index.cpp#L142) `members`, [index.cpp:1926](src/sema/index.cpp#L1926) `qualifiers`, `head_target`.
- [editors/vscode/completion.js:499](editors/vscode/completion.js#L499) `staticNames`.
- [tests/run/vector_types/](tests/run/vector_types/) and [tests/project/test_vector_types.sh](tests/project/test_vector_types.sh), the models for the new tests.

---

## Non-Goals

- **`int::zero()`, `float<4,4>::identity()`**, the type itself before `::`: stays a syntax error (user decision).
- **A bound's static functions** (`T::zero()` for a type parameter `T`): spec 8.7 says they cannot be called yet.
- **`cove query` subjects such as `Vec3f::sum` or `Mat4f::identity`:** the follow-up plan `plans/query-impls-on-built-in-types.md` (user decision). The index lines it can build on are listed at the end of Architecture Decisions.

---

## Addendum: test files

`tests/run/vector_statics/linear.cove`:

```cove
// The names other modules give impls to, as std::types gives them, with no impls of their own.
typedef float<3> Vec3f;
typedef float<4,4> Mat4f;
typedef int Index;
```

`tests/run/vector_statics/geometry.cove`:

```cove
// Static functions on built-in, vector and matrix types, in a module apart from the typedefs that name the types.
import linear { Vec3f, Mat4f, Index };
import c "stddef.h";

export { linear::Mat4f };

trait Origin {
    static Self origin();
}

impl Mat4f {
    static Mat4f identity() {
        return Self::scale(1);
    }

    static Mat4f scale(float k) {
        return (Mat4f){ { k, 0, 0, 0 }, { 0, k, 0, 0 }, { 0, 0, k, 0 }, { 0, 0, 0, 1 } };
    }
}

impl float<3> {
    static Vec3f splat(float x) {
        return (Vec3f){ x, x, x };
    }
}

impl Origin for Vec3f {
    static Self origin() {
        return Self::splat(0);
    }
}

impl float<4> {
    static float<4> splat(float x) {
        return (float<4>){ x, x, x, x };
    }
}

impl Index {
    static Index first() {
        return 1;
    }
}

impl size_t {
    static size_t lanes() {
        return 4;
    }
}
```

`tests/run/vector_statics/lanes.h`:

```c
// A C header for the vector_statics test: a vector typedef in gcc's attribute form.
#ifndef LANES_H
#define LANES_H

typedef float lanes4 __attribute__((vector_size(16)));

#endif
```

`tests/run/vector_statics/main.cove`:

```cove
// Static functions called through a typedef (spec 3.4, 3.8): a Cove typedef of another module, of a vector, a matrix
// and a scalar type, unqualified and through its module, one a module passes on, a C header's typedef of a vector and
// of a scalar, two C typedefs of one type, and a trait's function.
import std::io;
import linear { Mat4f, Index };
import geometry { Origin };
import c "lanes.h";
import c "stddef.h";
import c "stdint.h";

int main(void) {
    Mat4f m = Mat4f::identity();
    Mat4f s = geometry::Mat4f::scale(2);
    linear::Vec3f v = linear::Vec3f::splat(3);
    linear::Vec3f o = linear::Vec3f::origin();
    linear::Vec3f p = linear::Vec3f::Origin::origin();
    lanes4 l = lanes4::splat(4);
    io::printf("%g %g %g\n", m[0].x, m[3].w, s[1].y);
    io::printf("%g %g %g %g\n", v.z, o.x + p.y, l.w, (s * m)[2].z);
    io::printf("%d %zu %zu\n", Index::first(), size_t::lanes(), (size_t)uint64_t::lanes());

    return 0;
}
```

`tests/diagnostics/typedef_statics/main.cove`:

```cove
// Static functions through a typedef (spec 3.4, 3.8): the calls that are errors.
import shapes;

typedef float<2> Vec2f;
typedef float<2> *Vec2fPtr;
typedef float<3,3> Mat3f;

impl Vec2f {
    static Vec2f zero() {
        return (Vec2f){ 0, 0 };
    }

    float sum() const {
        return (*self).x + (*self).y;
    }
}

void calls(void) {
    Vec2f v = { 1, 2 };
    Vec2f a = Vec2f::missing();
    float s = Vec2f::sum();
    Vec2fPtr p = Vec2fPtr::make();
    Mat3f m = Mat3f::identity();
    int n = shapes::sides();
}
```

`tests/diagnostics/typedef_statics/shapes.cove`:

```cove
// A module that loads kit, whose impl main.cove does not import.
import kit;

int sides(void) {
    return 4;
}
```

`tests/diagnostics/typedef_statics/kit.cove`:

```cove
// An impl on a matrix type, in a module main.cove does not import.
impl float<3,3> {
    static float<3,3> identity() {
        return (float<3,3>){ { 1 }, { 0, 1 }, { 0, 0, 1 } };
    }
}
```

---

## Notes

[^budget]: Estimate by file, code lines. `lookup.h`/`lookup.cpp` +8: one declaration and a seven-line function. `resolve.cpp` −14: the C-typedef branch keeps its size with `c_typedef` replacing `c_struct`; the `c_struct_behind`, mock and typedef-error branches (8 lines) give way to a typedef branch (2); `self_call_advice` (4) and `report_unknown_head`'s C-typedef local and branch (4) go. `check_impl.cpp` −1: `typed` and the two-way `as` become one `named` and one choice. `index.cpp` +24: `static_line` 4, `statics_at` 11, `impl_owner` 4, `qualifiers` +6, `members` −1. Doc comments add about 15 and delete about 5. The first version of this plan, for vector and matrix types only, was estimated at 28 code lines under a budget of 35; the extension to every typedef deletes the special cases it needed. Before writing the plan, `build/release/cove` (current with main) was run on the run and diagnostics test files: every line but the new calls passes today, and each new call fails in a branch this plan replaces.

[^c-typedef]: `c_typedef_struct` returns `type->tag` for a C typedef of an unqualified struct, and the resolver used its `sym`; `impl_type_symbol` returns `type->tag->sym` for any struct type without type arguments, so a C struct's typedef resolves as before. A typedef of a qualified struct (`typedef const struct tm ctm;`), an error before, now names the struct's impls, as qualifiers do not matter to `impl_type_symbol`.

[^no-type-before-colons]: The parser reads an expression that starts with a type keyword as an error before the resolver sees a name, and a `NamePath` holds identifiers only, so `int::zero()` or `float<4,4>::identity()` would need new parsing in primary expressions and a type-valued head in `NamePath`. The user decided to keep them errors; any typedef gives the form.

[^use-site]: Writing the lines where a name before `::` is written, from the symbol resolution uses, covers Cove typedefs, C typedefs and `Self` with one rule. It is also exact where following `type` lines is not: a `type` line goes through pointers, for go-to-type-definition, so `PointPtr::` reached `impl Point`. The resolver records what each segment names also for an unfinished `T::` (`record_unfinished_head`), which is where completion asks. Keying lines by each typedef's declaration instead would need a walk over every C typedef the program sees. The lines are sorted and made unique, so many uses of one typedef add one line per function.

---

## Implementation Notes

- **Counting the calls in step 8.** The plan counted `geometry__unsigned_long__lanes()` with `grep -cF`, which counts lines; both calls are on one line of the generated `main.c`, so `test_typedef_statics.sh` counts occurrences (`grep -oF … | wc -l`) for it and for `origin`.
- **`typedef_impls` from the index.** `Qualifier::sym` is a `const Symbol *`, while `typedef_impls` takes `Symbol &`, as the plan's signature and `struct_behind` and `c_struct_behind`, which it calls, do. The index casts the constness away at its one call, with a comment that the lookup only reads; making the lookup chain const would change `chain_end` and its callers, beyond the plan.
- **`Qualifier::c_typedef`'s doc comment** (`src/parse/ast.h`), not in the plan's file table, said "A C typedef of a struct"; it now says a C typedef of a struct or any other type an impl can be on, as the resolver records it.
- **`tests/diagnostics/qualified_heads/main.cove` line 1.** The plan's wording was 125 columns, past the conventions' 120; it reads "a typedef with no such static function" for "a typedef whose type has no such static function", one line still.
- **Audit round 1, typedefs of a generic struct's instance.** `typedef const Box<int> CIntBox;` reached `impl_type_symbol` of the instance, so `CIntBox::make(1)` reported "'CIntBox' has no static function named 'make'", false for the generic's `make`, where the plain `typedef Box<int> IntBox;` (through `struct_behind`, the generic) asked for `Box<int>::make`. Invariant restored: `typedef_impls` gives, for a typedef that ends at a tag, that tag's symbol, an instance's being its generic's, as `struct_behind` gives for a plain typedef; for anything else `impl_type_symbol`. Readers: the resolver's typedef branch, whose `resolve_type_path` asks for the type arguments for a generic's function, and the index's `statics_at`, which then offers the generic's statics, as after `IntBox::` before. For a tag without type arguments `tag->sym` is what `impl_type_symbol` returned, so nothing else changes. Put to the user (answered below): carrying the typedef's type arguments into the call, so that `IntBox::make()` works through the typedef — chose to keep the plan's scope and state the rule in spec 3.4 and a known gap, because passing a typedef's type arguments as the head's, as `Self` passes its impl's, is a change to the resolver and checker beyond this plan's budget.
- **Audit round 2, typedefs of a generic struct's instance again.** Round 1's fix sent every instance's typedef to the generic, so `IntBox::zero()` of `impl Box<int>` reported "'IntBox' has no static function named 'zero'", false, and `IntBox<float>::make(2.5f)` compiled, against spec 8.3. Invariant now: a typedef of an instance names the instance's own symbol, whose impls `resolve_type_path` searches before its generic's, as method lookup searches `impl_type_symbol` then `shared_impl_symbol` (impls.cpp, `own_or_generic_impl`); with no impls of its own, the generic's symbol; and a typedef head takes no type arguments (`check_type_arg_count`, as the `Self` branch checks its own). Readers: `resolve_type_path`, which derives the generic from an instance symbol's type only when the symbol is not generic itself, a case only the typedef branch passes (the `Self` branch passes the generic, `struct_behind` and C typedefs never an instance); the index's `statics_at`, which offers the instance's own static functions, the ones a call through the typedef reaches without type arguments. The generic's functions still ask for `Box<int>::make()`; that is the gap and question above. To stay near the budget, `statics_at` folds its early return into its loop's condition.
- **Audit round 1, `Self::` with nothing after it.** `record_unfinished_head` returned for `Self` without recording its impl, so the index had no record at an unfinished `Self::` and completion offered nothing, against the Expected Behaviour row. Invariant restored: an unfinished `T::` records what `T` names as a finished one does, `Self` by `NamePath::self_impl`, which `qualifiers` reads before the other qualifiers; outside an impl `_self_impl` is null, as for a finished `Self::f`. `test_typedef_statics.sh` checks the record through `cove check --index --unsaved`.
- **Audit round 1, coverage.** `test_typedef_statics.sh` also checks the `static` lines a Cove typedef of a struct (`Pt::`), a typedef used only as an impl head and named by `Self::` (`Spot`), and a header's typedef of a struct (`FILE::`) get, which completion now reads alone; it adds `source/points.cove` and imports it in `main.cove`.
- **Audit round 3, type arguments after a typedef.** Round 2's check reported `Pt<int>::origin()` and `Word<int>::one()` twice, once under the typedef's name and again under the impl type's. Invariant now: a typedef head with type arguments gets the one 8.3 error and is resolved no further, as an error leaves `path.sym` unset elsewhere; without them it resolves as before. Readers: `resolve_type_args`, which checks counts only for what `path.sym` names, so nothing follows the one error. `tests/diagnostics/typedef_statics` covers a struct's typedef, a scalar's, and `typedef Box<float> FBox;`, a typedef of an instance with no impls of its own, before `::` with and without arguments. This fix came after the audit's third and last round, so no reviewer has seen it.
- **Fresh review of the round-3 fix (orchestrator, 2026-12-19).** The user accepted the one-line overrun and asked for a review of the unreviewed fix. Its one BLOCKING finding: the C-typedef branch of `resolve_impl_path` never looked at `path.head_type_args`, so a header's typedef with type arguments resolved further. `size_t<int>::one()` reported `'unsigned long' is not generic`, naming the type behind the typedef, and `size_t<int>::missing()` reported only that `size_t` has no such static function, with no 8.3 error. Invariant now: a typedef head, Cove's or a header's, with type arguments gets the one 8.3 error under the name written and is resolved no further. The C branch checks this as the Cove branch does. `tests/diagnostics/typedef_statics` adds `import c "stddef.h";` and both calls; it failed before the fix and passes after.
- **Budget.** With that fix, `src/` grows by 56 lines net against the budget's 50, and by 30 code lines against 25. The fixes of audit rounds 1 to 3 (an instance's own impls, the 8.3 check, `Self::` with nothing after it) added about 9 code lines, and trims (`typedef_impls` without an early return, `statics_at`'s guard in its loop) took back about 6. The review's fix adds 4 code lines and 6 in all. The user accepted the first overrun of one line on 2026-12-19; this further one is put to the user (answered below). Each line fixes a wrong, missing or doubled diagnostic. Merging the two typedef branches' checks into one would save a line and make the code harder to follow.
- **User answers, 2026-12-19.** The overruns are accepted: first 26 code lines, then, with the fresh review's fix, 30 code lines and 56 in all. A static call through a typedef of an instance, such as `IntBox::make()`, is to pass the typedef's type arguments on. Plan `typedef-instance-static-calls`, later in this chain, does that.
