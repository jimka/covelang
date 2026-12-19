---
depends-on: [std-math]
---

# Static Calls Through Typedefs of Generic Instances — Implementation Plan

## Overview

A typedef of an instance of a generic struct names the static functions of the generic's impls: with `typedef Box<int> IntBox;`, `IntBox::make(1)` calls `Box<int>::make(1)` of `impl<T> Box<T>`. The typedef passes its type arguments as `Self` passes its impl's. Today the call is the error `'make' is generic; write the type arguments of its struct, as in 'Box<int>::make' (spec 8.6)`, recorded as a known gap. `cove query` and completion after `T::` follow the call. `cove query def IntCell::make` names the generic's `make`. The instance spelled as answers spell it names what its typedefs name, whether or not it has impls of its own: `'struct Pair<int>::get'` and `'struct Pair<long>::get'` both name `Pair::get`. Completion after `Box<long>::`, after a typedef of an instance and after `Self::` in `impl Box<char>` offers exactly what the call there reaches: the instance's own static functions and the generic's, less those the instance's own impls hide. The instance's impls hide a generic function with an inherent function of the same name and kind, or with an impl of the same trait ([spec 8.6](docs/spec/8-generics.md#86-generic-impls)).

The resolver's typedef branch ([src/sema/resolve.cpp:1095](src/sema/resolve.cpp#L1095)) records the typedef's semantic type arguments in `NamePath::head_type_arg_types`, which the checker already uses as given ([src/sema/check_type.cpp:317](src/sema/check_type.cpp#L317)). `resolve_type_args` ([resolve.cpp:590](src/sema/resolve.cpp#L590)) counts them. A new field, `Qualifier::impls`, records for the index which impls `T::` searches when `T` names an instance. The resolver sets it through a new helper, `instance_impls`, which `resolve_type_path` and `record_unfinished_head` share. The parser lets `Box<long>::` with no name typed after it yet end as `T::` does (`continue_name_path`). In the editor index ([src/sema/index.cpp](src/sema/index.cpp)), each `static` line is written at the place where `T` is written, not at the declaration `T`'s record targets, since every instance of a generic shares one declaration. `statics_at` adds the generic's static functions that an instance's own impls do not hide. `members` stops leaving out a generic's static functions from its `alias` lines. `typedef_names` adds each instance's own spelling as an alias. `completion.js` reads the `static` lines at the record's own place and accepts `<…>` before `::`. Docs: spec 3.4 and 8.6, the tour, `docs/build/queries.md`, `docs/build/editor-index.md`, `docs/editors/imports-and-completion.md`, ARCHITECTURE.md and four decision files. Tests: a new run test; one diagnostics test, `tests/project/test_query.sh`, `test_typedef_statics.sh`, `test_index.sh` and `test_vscode.sh` change.

**Budget: `src/` grows by at most 35 lines of code and 70 lines in total** (insertions minus deletions from `git diff --numstat feature/std-math -- src`; code lines are lines that are neither blank nor comments, lines holding only a brace included). The estimate is 29 code lines and about 60 in total, measured on a prototype of the whole plan: `resolve.cpp` +14 code (+25 in total), `index.cpp` +12 (+20), the parser +2 (+5), `ast.h` +1 (+6), and about 4 more lines of doc comments. `editors/vscode/completion.js` is outside the budget; it changes five lines.[^budget]

---

## Architecture Decisions

### Decisions made by the user (2026-12-19)

1. A static call through a typedef of a generic instance works, the typedef passing its type arguments as `Self` passes its impl's. Spec 3.4 and 8.6 and the known-gap lines that record the limit are updated; the gap goes away.
2. `cove query`, and completion and the index, which share the data, reach the generic's static functions through the typedef too. The expectations of `tests/project/test_query.sh` for `IntCell::make`, `LongCell::make`, `IntCell::Make::build` and `LongCell::Make::build` flip from "no declaration named" to naming the generic's functions, still less what the instance's own impls hide.
3. The instance's own spelling follows the same rule as its typedef: `'struct Pair<int>::get'` answers what `IntPair::get` answers.
4. The plan lands as a branch at the end of the chain that ends at `feature/std-math`.
5. An instance spelled as a query subject answers by the same rule whether or not it has impls of its own: `cove query def 'struct Pair<long>::get'` finds the generic's `get`, as `LongPair::get` does, less nothing, since `Pair<long>` has no impls of its own.
6. Completion is fixed in this plan: after `Box<long>::`, and after `Self::` inside `impl Box<char>`, it offers exactly what the call reaches, the generic's static functions and the instance's own, less those its own impls hide, reusing the plan's index logic.

### The typedef gives its semantic type arguments, as `Self` gives its impl's

The precedent is the `Self` branch of `resolve_impl_path` ([src/sema/resolve.cpp:1080](src/sema/resolve.cpp#L1080)). It puts the impl head's type arguments in `path.head_type_args`, so `resolve_type_path` and the checker treat `Self::make` as `Box<T>::make`. The typedef branch does the same with `path.head_type_arg_types`, the lowered form, taken from the typedef's type: `typedef_head_type(*head, _types)` gives the instance's tag, whose `type_args` hold its arguments with defaults filled in.[^semantic]

The checker's `generic_function_type` ([src/sema/check_expr.cpp:907](src/sema/check_expr.cpp#L907)) calls `lower_type_args(path.head_type_args, path.head_type_arg_types)`, which lowers only when the output is empty. So arguments the resolver put there are used as they are, and the checker does not change.

| Written, in `main` | Typedef | Calls |
| --- | --- | --- |
| `names::IntBox::make(1)` | `typedef Box<int> IntBox;` in `names` | `box__Box__make__int__int(1)` (`N` defaults to `int`) |
| `names::PointBox::make(p)` | `typedef Box<Point> PointBox;`, `Point` declared in `names` only | `box__Box__make__names__Point__int(p)` |
| `names::IntBox::with<long>(2, 5)` and `names::IntBox::with(3, 2.5)` | `IntBox` | `box__Box__with__int__int__long`, `box__Box__with__int__int__double` |
| `names::CLongBox::make(4)` | `typedef const Box<long> CLongBox;` | `box__Box__make__long__int(4)` |
| `names::IntBoxAgain::make(5)` | `typedef IntBox IntBoxAgain;` | `box__Box__make__int__int(5)` |
| `names::IntBox::Make::build()` | `IntBox` | `box__Box__box__Make__build__int__int()` |
| `names::CharBox::make('a')` | `typedef Box<char> CharBox;`, with `impl Box<char> { static Box<char> make(char v) … }` | `box__box__Box__char__int__make('a')`, the instance's own, which hides the generic's |
| `Self::build()` inside `impl Box<char>` | none | the generic trait impl's `build` for `Box<char, int>`, as today |

### `resolve_type_args` counts the typedef's arguments

`resolve_type_args` reports a generic impl's function whose struct arguments are missing, and checks their count against the struct's parameters. It counts `path.head_type_args.size() + path.head_type_arg_types.size()`: at most one of the two is not empty, as a typedef head with written arguments is the 8.3 error and resolves no further ([resolve.cpp:1093](src/sema/resolve.cpp#L1093)). The typedef's list is complete, so its count always passes.

`resolve_type_path` clears `head_type_args` when the function found belongs to the instance's own impls, which take no struct arguments. It clears `head_type_arg_types` there too; without that, `CharBox::make` would get "'struct Box<char>' is not generic".

### The resolver records the impls an instance before `::` names

`resolve_type_path` already finds, for a generic struct written with arguments, the symbol of the instance's own impls, and searches them before the generic's ([resolve.cpp:1150](src/sema/resolve.cpp#L1150)). That computation moves into a helper, `instance_impls(path, generic)`, which reads the arguments from `head_type_args` (written, `Box<long>::`, or `Self`'s impl head) and from `head_type_arg_types` (a typedef's). `resolve_type_path` stores what it searched in the new `Qualifier::impls` of the segment before the name: the instance's own symbol, or the generic when the instance has no impls of its own. `record_unfinished_head`, which records `T::` with no name typed after it yet, calls the same helper for a generic struct, so `Box<long>::` that is still being typed gets the same `impls` as `Box<long>::make`.

The index reads `Qualifier::impls` and does not repeat the resolver's rule. For a head that is not an instance, `impls` stays null and the index computes the owner as today: a typedef's by `typedef_impls`, a struct's own symbol, `Self`'s by `impl_owner`, a C typedef's by `impl_type_symbol`.

### The parser ends `Box<long>::` as it ends `T::`

`parse_name_path` ends a path whose last `::` has no name after it, in a body, with an empty segment, which `record_unfinished_head` resolves for completion ([src/parse/parser.cpp:889](src/parse/parser.cpp#L889)). The generic head path of `parse_expr.cpp` ([src/parse/parse_expr.cpp:613](src/parse/parse_expr.cpp#L613)) calls `expect("::")` and then `parse_name_path`, which requires a name, so `Box<long>::` with nothing typed after it is a parse error with no records. The tail of `parse_name_path`, the `::` segments and the empty one, moves into `continue_name_path(path)`, which both call; the generic head path no longer copies segments from a second path. A finished file with `Box<long>::;` now reports `expected a name after '::', found ';'`, as `T::;` does, in place of `expected a name, found ';'`.

### Each `static` line is at the place where `T` is written

Today `members` writes a `static` line for every static function of an impl under the declaration of the impl's type ([index.cpp:192](src/sema/index.cpp#L192)), and `qualifiers` writes more under the declaration a typedef's or `Self`'s record targets. `completion.js` offers the lines under the declaration the record at `T` targets. Every instance of a generic struct shares the struct's declaration, so `Box<long>::` and `Box<char>::` read the same lines, which hold every impl's static functions, `impl Box<char>`'s included, and cannot hold what one of them reaches.[^use-site]

So `qualifiers` writes, at each segment before `::` that names a type, `static` lines keyed at that segment's own place, and the struct-place lines of `members` go. `completion.js`'s `staticNames` reads the lines at the place of the record at `T`, the `use` record's own line and start. The keys differ for each use, and each use gets exactly the static functions `T::f` reaches there.

`statics_at` writes them ([index.cpp:1071](src/sema/index.cpp#L1071)). Where its owner is an instance's own symbol, it also writes the static functions of the generic's impls, computed as `resolve_type_path` computes `generic`, less those the instance's own impls hide. Hiding is one new member, `Indexer::hidden(own, function)`, which `members` already does inline ([index.cpp:174](src/sema/index.cpp#L174)) and now calls.

With the run test of [Addendum: test files](#addendum-test-files):

| After `T::` | `static` lines today | After, at the place of `T` |
| --- | --- | --- |
| `names::IntBox::`, no impl on `Box<int>` | under `IntBox`: the generic's `make`, `with`, `build` | the generic's `make`, `with`, `build` |
| `names::CharBox::`, `impl Box<char>` with its own `make` | under `CharBox`: its own `make` | its own `make` and the generic's `with` and `build`, not the generic's `make` |
| `Self::` in `impl Box<char>` | under the struct `Box`: both `make`s, `with`, `build` | its own `make`, the generic's `with` and `build` |
| `Self::` in `impl<T, N> Box<T, N>` | under the struct `Box`: both `make`s, `with`, `build` | the generic's `make`, `with` and `build`, not `Box<char>`'s `make` |
| `box::Box<long>::` with nothing typed after it yet | none, a parse error | the generic's `make`, `with`, `build` |
| `box::Box<char>::` with nothing typed after it yet | none, a parse error | its own `make`, the generic's `with` and `build` |

`members` writes `alias` lines for a generic's static functions too: `unreached` keeps out only the static functions of a C tag's declaration, which `T::f` does not reach.[^c-declaration]

### Every instance's own spelling is an alias of its generic's impls

`typedef_names` ([index.cpp:1094](src/sema/index.cpp#L1094)) adds, for each instance tag of the program (`TypeTable::tags()`, a tag with type arguments), an entry under the generic's symbol: the place of the generic struct (`impl_type_place`), the instance's spelling (`describe_type`, `struct Pair<long>`), `shared` true, and the instance's own impls' symbol as `own`, null for one without impls. `members` then writes, at the generic's impl heads and functions that the instance's impls do not hide, `alias` lines spelled `struct Pair<long>`, which `named` in [src/sema/query.cpp](src/sema/query.cpp) already matches. The query does not change.[^own-spelling]

| Subject (fixture `aliases.cove`) | Answer today | After |
| --- | --- | --- |
| `IntPair::get`, `LongPair::get` | `Pair::get` | unchanged |
| `'struct Pair<int>::get'`, `'struct Pair<long>::get'` | no declaration named | `Pair::get`, line 27 |
| `'struct Pair<int>::first'` | `struct Pair<int>::first`, the method of `impl Pair<int>` | unchanged |
| `IntCell::make`, `LongCell::make`, `'struct Cell<int>::make'`, `'struct Cell<long>::make'` | no declaration named | `Cell::make`, line 88 |
| `IntCell::Make::build`, `LongCell::Make::build` | no declaration named | `Cell::Make::build`, line 98 |
| `CharCell::make`, `'struct Cell<char>::make'` (new, own `static int make()`) | — | only `struct Cell<char>::make`, line 113 |
| `'struct Box<int>::get'` | `struct Box<int>::get` | unchanged: the own `get` hides the generic's |

An instance that the program never writes, such as `'struct Pair<double>::get'` in that fixture, has no tag and no generic copy, and the query answers "no declaration named", as for any name the program does not have.

---

## Public API

No interface changes. The language rule is in Overview; `IntBox::make()` lowers to the copy `Box<int>::make()` lowers to ([spec 8.5](docs/spec/8-generics.md#85-lowering)). The index format keeps its fields; only the place a `static` line is keyed at changes, which `docs/build/editor-index.md` states. In [src/parse/ast.h](src/parse/ast.h), `Qualifier` gains a field and `NamePath::head_type_arg_types` ([ast.h:155](src/parse/ast.h#L155)) changes owner in its doc comment:

```cpp
/** Resolution: what a segment before a name's last names, in `T::f`, `T::Tr::f` and `Tr::m` (spec 3.4). */
struct Qualifier {
    …  // sym and c_typedef, unchanged

    /** For a generic struct, `Self` or a typedef of an instance: the instance's own impls, else the generic (spec 8.6). */
    const Symbol *impls = nullptr;
};

/**
 * Type checking: head_type_args lowered, as type_arg_types are; or, for a typedef of an instance before `::`, its
 * type arguments, which resolution sets (spec 8.6).
 */
std::vector<const SemType *> head_type_arg_types;
```

In [src/parse/parser_internal.h](src/parse/parser_internal.h), after `parse_name_path`:

```cpp
/** The segments after `::` that follow `path`, or in a body an empty one for a name not yet typed after it. */
void continue_name_path(NamePath &path);
```

---

## Internal Structure

`resolve_impl_path`'s typedef branch ([resolve.cpp:1095](src/sema/resolve.cpp#L1095)):

```cpp
} else if (head->kind == SymbolKind::Typedef) {
    // A typedef names the impls of its type (spec 3.4), mock's `T::m` too (spec 7.9); one of an instance passes
    // its type arguments, defaults filled in, as `Self` passes its impl's (spec 8.6).
    const SemType *named = typedef_head_type(*head, _types);
    path.head_type_arg_types = named != nullptr && named->kind == SemKind::Tag ? named->tag->type_args
                                                                               : std::vector<const SemType *>{};
    resolve_type_path(path, typedef_impls(*head, _impls, _types), rest);
}
```

`resolve_type_args`, the end ([resolve.cpp:590](src/sema/resolve.cpp#L590)):

```cpp
// A typedef of an instance gave them all (resolve_impl_path).
size_t given = path.head_type_args.size() + path.head_type_arg_types.size();

if (struct_params != nullptr && given == 0) {
    …  // the 8.6 error, unchanged
} else if (function != nullptr && function->impl != nullptr) {
    check_type_arg_count(path, function->impl->type->name, struct_params, given);
}
```

`record_unfinished_head` ([resolve.cpp:1108](src/sema/resolve.cpp#L1108)), no longer `const`, the end:

```cpp
Qualifier &qualifier = path.qualifiers[head_length - 1];
qualifier = {lookup_module_level(_module, head), c_typedef_name(_module, head)};

// A generic struct names the impls of the instance its arguments give, as in resolve_type_path (spec 8.6).
if (qualifier.sym != nullptr && qualifier.sym->kind == SymbolKind::Tag && qualifier.sym->is_generic()) {
    const Symbol *own = instance_impls(path, *qualifier.sym);
    qualifier.impls = own != nullptr ? own : qualifier.sym;
}
```

`resolve_type_path` ([resolve.cpp:1143](src/sema/resolve.cpp#L1143)), its instance branch and its end, and the new helper after it:

```cpp
if (generic != nullptr && generic == type) {
    type = instance_impls(path, *generic);
    path.qualifiers[path.segments.size() - rest.size() - 1].impls = type != nullptr ? type : generic;
}
…
if (generic != nullptr && path.sym != nullptr && path.sym->impl_type_params() == nullptr) {
    path.head_type_args.clear();
    path.head_type_arg_types.clear();
}

/**
 * The symbol of the own impls of the instance of `generic` that `path`'s arguments before `::`, or a typedef's,
 * give with their defaults (spec 8.2, 8.6); null if it has none.
 */
const Symbol *instance_impls(const NamePath &path, const Symbol &generic) {
    std::vector<const SemType *> args = path.head_type_arg_types;

    for (const Type *arg : path.head_type_args) {
        args.push_back(impl_head_type(_module, *arg, _types));
    }

    bool named = fill_type_defaults(generic, args, _types);

    return named ? impl_type_symbol(_impls, _types.tag_type(_types.instance_tag(generic, args))) : nullptr;
}
```

The parser, [src/parse/parser.cpp](src/parse/parser.cpp) and [src/parse/parse_expr.cpp:613](src/parse/parse_expr.cpp#L613):

```cpp
// parse_name_path, after the first segment
    continue_name_path(path);

    return path;
}

void Parser::continue_name_path(NamePath &path) {
    while (at("::") && at_identifier(1)) {
        …  // the loop and the empty segment of a name not yet typed, moved unchanged from parse_name_path
    }
    …
}

// parse_expr.cpp, the generic head
if (generic_head) {
    name->name.head_type_args = parse_type_args();
    continue_name_path(name->name);  // at_generic_head saw `::` after the arguments
}
```

The index ([src/sema/index.cpp](src/sema/index.cpp)):

```cpp
// members, in the loop over an impl's functions for each typedef entry (line 173)
for (const auto &function : impl.functions | std::views::values) {
    bool unreached = !function->decl->has_self && shared && !impl.type->is_generic();

    if (!hidden(own, *function) && !unreached) {
        _sorted.push_back("alias\t" + target_of(function->loc) + alias);
    }
}

// members, in the loop over every impl function (line 192): the `static` line under the type's declaration goes
// if (!function->decl->has_self && type != NO_TARGET) { _sorted.push_back(static_line(type, name, *function)); }

// statics_at (line 1071)
void statics_at(const std::string &to, const Symbol *owner) {
    // An instance's generic's too, less what its own hide, as resolve_type_path searches them (spec 8.6).
    const Symbol *generic = owner != nullptr && owner->type != nullptr
                                ? shared_impl_symbol(_program.impls, owner->type)
                                : nullptr;

    for (const ImplInfo &impl : _program.impls.all) {
        for (const auto &[name, function] : impl.functions) {
            bool reached = owner != nullptr &&
                           (impl.type == owner || (impl.type == generic && !hidden(owner, *function)));

            if (reached && !function->decl->has_self) {
                _sorted.push_back(static_line(to, name, *function));
            }
        }
    }
}

/** Whether the impls of `own`, if not null, hide `function`: one of its name and kind (spec 8.6). */
bool hidden(const Symbol *own, const Symbol &function) const {
    const Symbol *hider = own != nullptr ? hiding_function(_program.impls, *own, function) : nullptr;

    return hider != nullptr && hider->decl->has_self == function.decl->has_self;
}

// typedef_names, after the `add` lambda and before the loop over modules (line 1106)
// An instance's spelling, `struct Pair<int>`, names its generic's impls as its typedefs do (spec 8.6).
for (TagInfo &tag : _program.types.tags()) {
    if (!tag.type_args.empty()) {
        const SemType *type = _program.types.tag_type(tag);
        names[tag.sym].emplace(impl_type_place(*tag.sym), describe_type(type), true,
                               impl_type_symbol(_program.impls, type));
    }
}

// qualifiers (line 2028), each segment before `::`: the record keeps its target, the static lines its own place
std::string at = target_of(ident.loc);

if (i == 0 && name.self_impl != nullptr) {
    auto [kind, to] = head_target(*name.self_impl);
    record("use", ident, kind, to);
    statics_at(at, impl_owner(*name.self_impl));
} else if (qualifier.sym != nullptr && qualifier.sym->module != nullptr) {
    // typedef_impls only reads the typedef, which resolution's lookups take as mutable.
    Symbol &sym = const_cast<Symbol &>(*qualifier.sym);
    record("use", ident, symbol_kind(sym), target_of(declared_at(sym)));
    statics_at(at, qualifier.impls != nullptr             ? qualifier.impls
                   : sym.kind == SymbolKind::Typedef ? typedef_impls(sym, _program.impls, _program.types)
                   : sym.kind == SymbolKind::Tag     ? &sym
                                                     : nullptr);
} else if (qualifier.c_typedef != nullptr) {
    const SemType *type = qualifier.c_typedef->type;
    record("use", ident, "type", c_target(*qualifier.c_typedef));
    statics_at(at, type != nullptr ? impl_type_symbol(_program.impls, type) : nullptr);
}
```

`hiding_function` covers both kinds of hiding for a function: for an inherent function, the instance's inherent function of its name; for a trait impl's function, the function of the instance's own impl of that trait ([src/sema/impls.cpp:177](src/sema/impls.cpp#L177)). `Symbol::type` is set only for the symbols of `ImplTable::type_symbols` ([src/sema/symbols.h:101](src/sema/symbols.h#L101)), so in `statics_at` a struct, a generic or a C tag gives `generic` null, and an instance's own symbol gives its generic. A trait's symbol never reaches `statics_at` with impls on it, so `Tr::` gets no lines, as before. `to != NO_TARGET` goes from `statics_at`, as `to` is now a use's place, never `NO_TARGET`.

`editors/vscode/completion.js`:

```js
// complete (line 109): a name, then optional type arguments, before `::`
const module = before.match(/\b([A-Za-z_]\w*)(<[^;{}()]*>)?::\w*$/);
// line 136: `Box<long>::` binds no module
const bound = module && !module[2] && (found.index.bindings.get(file) ?? []).some(b => b.name === module[1]);

// staticNames (line 498): the lines at the record's own place
const at = record && placeKey({ file, line: record.line, character: record.start });
const statics = (at ? found.index.statics.get(at) ?? [] : []).filter(m => scope.includes(m.file));
```

---

## Ordered Implementation Steps

1. **Resolver.** In [src/sema/resolve.cpp](src/sema/resolve.cpp), change the typedef branch of `resolve_impl_path`, the end of `resolve_type_args`, `record_unfinished_head` and `resolve_type_path`, and add `instance_impls` after `resolve_type_path`, as Internal Structure shows. Update `resolve_impl_path`'s doc comment: a typedef of an instance passes its type arguments as `Self` does (spec 8.6). Update `record_unfinished_head`'s: for a generic struct with arguments, also the impls of its instance. Check: `cove run` on the run test of step 6 prints its `expected.txt`.
2. **AST.** In [src/parse/ast.h](src/parse/ast.h), add `Qualifier::impls` and replace `head_type_arg_types`' doc comment, as Public API shows.
3. **Parser.** In [src/parse/parser.cpp](src/parse/parser.cpp), move the tail of `parse_name_path` into `Parser::continue_name_path`, declared in [src/parse/parser_internal.h](src/parse/parser_internal.h) after `parse_name_path`; in [src/parse/parse_expr.cpp:613](src/parse/parse_expr.cpp#L613), replace the `expect("::", …)`, the second `parse_name_path` and the `insert` with the call. Update `parse_name_path`'s doc comment if it names the empty segment. Check: a body holding `Box<long>::;` reports `expected a name after '::', found ';'`.
4. **Index.** In [src/sema/index.cpp](src/sema/index.cpp), change `members`' function loop and delete its `static` line, change `statics_at` and `qualifiers`, add `Indexer::hidden` after `statics_at`, and add the loop to `typedef_names`, as Internal Structure shows. Update the doc comments: `static_line`'s says the line is at `to`, the place of a name written before `::`; `statics_at`'s says it keeps the lines at `to`, the place of the segment, and for an instance also the generic's static functions its own impls do not hide; `typedef_names`' says each instance adds its own spelling under the generic, at the generic struct's place; the comment above `members`' trait check (lines 161–164) drops "or of a generic (spec 3.4)". Check: `grep -n 'static_line(type' src/sema/index.cpp` finds nothing.
5. **Completion.** In [editors/vscode/completion.js](editors/vscode/completion.js), change the `module` pattern, `bound` and `staticNames` as Internal Structure shows, and `staticNames`' doc comment: the static functions at the place where `T` is written, which the index gives for that place. In [editors/vscode/index.js:476](editors/vscode/index.js#L476), `statics` becomes "from the placeKey of a name written before `::` to the static functions `T::f` reaches there".
6. **Run test.** Add `tests/run/typedef_instance_statics/` with `box.cove`, `names.cove`, `main.cove` and `expected.txt` from [Addendum: test files](#addendum-test-files). Check: it fails on the start point with seven errors and passes after step 1.
7. **Diagnostics test.** In [tests/diagnostics/typedef_statics/expected.txt](tests/diagnostics/typedef_statics/expected.txt), delete the three lines for `main.cove:48:16`, `main.cove:49:16` and `main.cove:78:14`. In `main.cove`, change line 1 to `// Static functions through a typedef (spec 3.4, 3.8, 8.6): the calls that are errors, and three that are not.`, one line still, so no line number moves. Check: `cove emit main.cove` in the test's directory prints exactly `expected.txt`'s lines.
8. **Query test.** In [tests/project/test_query.sh](tests/project/test_query.sh), change the `aliases.cove` block as the addendum shows: add `impl Cell<char>` and `CharCell` before `main`, add the two instance spellings to the `IntPair::get` loop, replace the comment and loop at lines 763–767 with the new expectations, and add the `struct Box<int>::get` line. Check: the block fails on the start point and passes after step 4.
9. **Index tests.** In [tests/project/test_typedef_statics.sh](tests/project/test_typedef_statics.sh), rekey the `static` greps at the uses and append the block for the run test, as the addendum shows. In [tests/project/test_index.sh](tests/project/test_index.sh), add `made` to `acc/source/main.cove` and change the `static` line of `Shape::make`, as the addendum shows. Check: both fail on the start point and pass after step 4.
10. **Completion test.** In [tests/project/test_vscode.sh](tests/project/test_vscode.sh), rekey the hand-written `static` lines, replace the `PP::` case with the `Box<long>::` and `Box<char>::` case, and take `Box<int>::` out of the list that offers nothing, as the addendum shows. Check: it fails before step 5 and passes after.
11. **Spec.** In [docs/spec/3-impl-blocks-and-traits.md:82](docs/spec/3-impl-blocks-and-traits.md#L82), replace the sentence "A typedef of an instance of a generic struct names the static functions of the instance's own impls, … `IntBox::make()` is an error that asks for `Box<int>::make()` (8.6)." with: "A typedef of an instance of a generic struct passes the instance's type arguments, defaults filled in, as `Self` passes its impl's (8.6): with `typedef Box<int> IntBox;`, `IntBox::make(1)` calls `Box<int>::make(1)` of `impl<T> Box<T>`, and `IntBox::zero()` the `zero` of `impl Box<int>`, which hides a generic `zero` (8.6)." In [docs/spec/8-generics.md](docs/spec/8-generics.md) 8.6, bullet **Its functions**, change "a static function's are written before `::` (`Stack<int>::new()`, `Self::new()` inside the impl)" to "a static function's are written before `::` (`Stack<int>::new()`, `Self::new()` inside the impl) or given by a typedef of the instance (`IntStack::new()` with `typedef Stack<int> IntStack;`, 3.4)". Check: `grep -n 'asks for' docs/spec/3-impl-blocks-and-traits.md` finds nothing.
12. **Tour.** In [docs/tour.md](docs/tour.md), after the code block that ends with `int top, bool ok = s.try_pop();` (line 845), add before "A generic function may return several values…" the paragraph: "A typedef of an instance names the same static functions without the arguments: with `typedef Stack<int> IntStack;`, `IntStack::new()` is `Stack<int>::new()`."
13. **Query, index and editor reference.** In [docs/build/queries.md:18](docs/build/queries.md#L18), add after "or `struct Pair<int>`": ", whose functions it names, and those of its generic's impls that its own do not hide, as its typedefs do, with or without impls of its own". In [docs/build/editor-index.md:169](docs/build/editor-index.md#L169), replace the `static` paragraph with: "A `static` line, nine fields, gives each static function that `T::f` reaches where a name `T` before `::` is written: `static`, the place of that name, the function's name, its place and its type. `T` is a struct, union or enum, a Cove typedef, a header's typedef, `Self`, whose impl's head it names, or a generic struct with its type arguments; for an instance, written with its arguments, through a typedef or as `Self` in an impl on it, the static functions of its own impls and of its generic's, less those its own hide ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls), [8.6](../spec/8-generics.md#86-generic-impls)). Completion after `T::` offers the lines at the place of `T`, so `Box<long>::` and `Box<char>::` each get their own." Replace its two examples with lines at a use: `Point::make(1, 2)` at line 7, column 12, of `main.cove` gives `static|source/main.cove|7|12|make|source/geo.cove|14|12|struct Point (int, int)`, and `Mat4f::identity()` at line 5, column 5, of a file gives the two lines of `impl Mat4f` at that place. In the `alias` paragraph ([editor-index.md:182](docs/build/editor-index.md#L182)), replace "and a declaration's static functions, which `T::f` does not reach" with "and a C tag declaration's static functions, which `T::f` does not reach", and add after its first sentence: "Each instance of a generic struct adds its own spelling, `struct Pair<int>`, at the generic struct's place, as a typedef of the instance does." In [docs/editors/imports-and-completion.md:22](docs/editors/imports-and-completion.md#L22), replace "after `T::`, where `T` names a type, not a module, the static functions of its impls" with "after `T::`, where `T` names a type, not a module, the static functions `T::f` reaches there: for an instance, as `Box<long>::`, a typedef of one or `Self::` in an impl on one, its own and those of its generic's impls that its own do not hide".
14. **ARCHITECTURE.md.** Stage 2 (line 6): `continue_name_path` holds the tail of `parse_name_path`, so the generic head path `Stack<int>::` ends with an empty segment as `T::` does. Stage 3 (line 7, where `NamePath::qualifiers` and `record_unfinished_head` are described): the typedef branch sets `NamePath::head_type_arg_types` to a typedef of an instance's arguments, as `Self` sets `head_type_args`, which `resolve_type_args` counts and `resolve_type_path` clears for the instance's own function; `Qualifier::impls` holds the impls an instance before `::` names, by `instance_impls`, which `resolve_type_path` and `record_unfinished_head` share. The editor index (line 11): `members` writes no `static` line; `qualifiers` writes them at each segment's own place, by `statics_at`, from `Qualifier::impls` when set, with an instance's generic's static functions not hidden (`Indexer::hidden`); `Indexer::typedef_names` adds each instance tag's spelling under its generic. The extension (line 14): `staticNames` reads the `static` lines at the place of the record at `T` of `T::`, and `T` may carry type arguments.
15. **Decision files.** In [.agents/ssot/impls-on-built-in-and-pointer-types.md](.agents/ssot/impls-on-built-in-and-pointer-types.md), delete the known-gap bullet "Static functions through typedefs: a typedef of a generic struct's instance …" and add to Details: "**Static functions through typedefs of instances (2026-12-19):** a typedef of an instance passes its type arguments as `Self` passes its impl's, so `IntBox::make()` calls `Box<int>::make()`; `cove query` and completion reach the generic's static functions through the typedef and the instance's own spelling, with or without impls of its own, less what its own impls hide (user decisions; plan `typedef-instance-static-calls`)." In [.agents/ssot/generic-impls.md](.agents/ssot/generic-impls.md), delete "a generic impl's static functions are not reached through a typedef of an instance, nor is a typedef of an instance an impl head;" from the known gaps, keeping the rest of the line, and add the decision with its date to Decisions. In [.agents/ssot/agent-queries.md](.agents/ssot/agent-queries.md), add a decision line for 2026-12-19 (decisions 2, 3 and 5) and a plan-choice paragraph: every instance tag's spelling as `alias` lines at the generic struct's place, and `Indexer::hidden` shared by `members` and `statics_at`. In [.agents/ssot/editor-completion.md:15](.agents/ssot/editor-completion.md#L15), replace "static functions after `T::` from `static` lines under the type's declaration, through a typedef's type line" with "static functions after `T::` from `static` lines at the place where `T` is written, `T` possibly with type arguments, since the typedef-instance-static-calls plan (2026-12-19), the user deciding that completion offers exactly what the call reaches (decision 6), keyed by use as every instance shares its generic's declaration". Check: `grep -rn 'IntBox::make()' .agents/ssot` shows only the new lines.
16. **Size.** Run the Verification size check; fix any overrun by simplifying, not by raising the budget.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `editors/vscode/completion.js` |
| Modify | `editors/vscode/index.js` |
| Create | `tests/run/typedef_instance_statics/box.cove` |
| Create | `tests/run/typedef_instance_statics/names.cove` |
| Create | `tests/run/typedef_instance_statics/main.cove` |
| Create | `tests/run/typedef_instance_statics/expected.txt` |
| Modify | `tests/diagnostics/typedef_statics/main.cove` |
| Modify | `tests/diagnostics/typedef_statics/expected.txt` |
| Modify | `tests/project/test_query.sh` |
| Modify | `tests/project/test_typedef_statics.sh` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/spec/3-impl-blocks-and-traits.md` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/build/queries.md` |
| Modify | `docs/build/editor-index.md` |
| Modify | `docs/editors/imports-and-completion.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/impls-on-built-in-and-pointer-types.md` |
| Modify | `.agents/ssot/generic-impls.md` |
| Modify | `.agents/ssot/agent-queries.md` |
| Modify | `.agents/ssot/editor-completion.md` |

---

## Expected Behaviour

Testable by the files of the addendum and the existing `tests/diagnostics/typedef_statics`, except the two marked as checked by hand, which were checked so on the prototype.

- **Calls (run test).** The decision table's rows, through a typedef of another module, whose type arguments name a struct `main.cove` does not import, print `7 1 2 3 4 5 0 b`; the generated C calls the names in the table's last column. `CharBox::make('a')` prints `b`: its own `make`, which starts from `Self::build()`.
- **Errors that stay.** `IntBox<float>::make(1)` and `FBox<float>::make(1)` in `tests/diagnostics/typedef_statics`: `'IntBox' is not generic, so it takes no type arguments (spec 8.3)` and the same for `'FBox'`, once each. `BoxPtr::make(2)` with `typedef Box<int> *BoxPtr;`: `'BoxPtr' has no static function named 'make'` (checked by hand). `IntBox::nope()`: `'IntBox' has no static function named 'nope'`, as `Vec2f::missing()` in the same test. A generic's static function whose impl is out of scope keeps the 3.5 error, as `main.cove` without `import box { Make };` gives `'IntBox' has no static function named 'make'; 'make' is defined in an impl in module 'box', which this file does not import (spec 3.5)` (checked by hand).
- **Errors that go.** `IntBox::make(1)`, `CIntBox::make(1)` and `FBox::make(1)` in `tests/diagnostics/typedef_statics` report nothing.
- **Query.** The rows of the query table, among them `'struct Pair<long>::get'` and `'struct Cell<long>::make'`, instances without impls of their own.
- **Index lines.** The rows of the index table, read as `static` lines of `cove check --index` at the places the addendum's `test_typedef_statics.sh` block names: `IntBox::` at `main.cove` 9:30, `CharBox::` at 15:31, `Self::` in `impl Box<char>` at `box.cove` 39:23, `Self::` in the generic impl at 21:16, and `box::Box<long>::` and `box::Box<char>::` typed at line 18, three lines each at 18:10. The existing heads keep their functions, now at their uses: `Mat4f::`, `Vec4f::`, `size_t::` and `uint64_t::` in `test_typedef_statics.sh`, `Pt::`, `FILE::` and `Self::` in its `points.cove`, and `Shape::make` in `test_index.sh`.
- **Completion.** In `test_vscode.sh`'s hand-written index, `Box<long>::` offers `make` and `Box<char>::` offers `make` and `with`, each from the lines at its own place, though both records target the same declaration; `Box::` at `hand.cove` 2:5 offers `make` as before.

---

## Verification

- `make PROFILE=release` in the worktree; then `tests/run/typedef_instance_statics` through `cove run --cflag -pedantic-errors --cflag -Werror main.cove` prints `expected.txt`.
- `cove emit main.cove` in `tests/diagnostics/typedef_statics` prints exactly `expected.txt`.
- `COVE=$PWD/build/release/cove bash -e tests/project/test_query.sh`, and the same for `test_typedef_statics.sh`, `test_index.sh` and `test_vscode.sh`, each in a fresh copy of `tests/project/fixture/`, as `tests/run.sh` runs them, pass.
- Every other `tests/diagnostics`, `tests/errors` and `tests/run` test is unchanged; on the prototype, all 165 diagnostics tests, 233 error tests and 103 run tests gave what the start point gives, `typedef_statics` apart.
- `make lint` passes for the changed sources.
- Size: `git diff --numstat feature/std-math -- src` gives at most 70 added minus deleted lines, and the code lines of the diff (neither blank nor comment) at most 35.
- `make docs` builds with `--strict`.
- `make test` runs through the guard, as the project's memory requires.

---

## Potential Challenges

- **A typedef's arguments resolved in another module.** The arguments are semantic types, so a struct only the typedef's module sees (`names::Point`) needs no lookup in the caller; the run test covers it.
- **Stale `head_type_arg_types`.** `resolve_type_path` must clear both lists for the instance's own function, or `resolve_type_args` reports "not generic"; `CharBox::make` in the run test covers it.
- **An index read by an older extension.** The `static` lines keep their fields but change their keys, so an extension built before this change offers nothing after `T::` with a new compiler. The extension and the compiler ship together (`make vscode`), as for every index change.
- **Index size.** A `static` line per use and function, and an `alias` spelling per instance tag, add about 2,500 lines to the index of `tests/std` (214,353 to 216,861); the check took no longer.[^index-size]
- **Line numbers.** The line numbers above are those of `feature/std-math` at `fcd0f614`; find each function by its name if the chain moves again.

---

## Critical Files

- [src/sema/resolve.cpp](src/sema/resolve.cpp): `resolve_impl_path` (the `Self` branch is the precedent), `resolve_type_path`, `resolve_type_args`, `record_unfinished_head`.
- [src/sema/check_expr.cpp:907](src/sema/check_expr.cpp#L907) and [src/sema/check_type.cpp:317](src/sema/check_type.cpp#L317): `generic_function_type` and `lower_type_args`, which take preset arguments as given.
- [src/sema/lookup.cpp:674](src/sema/lookup.cpp#L674) and [lookup.cpp:726](src/sema/lookup.cpp#L726): `typedef_head_type` and `typedef_impls`.
- [src/sema/impls.cpp](src/sema/impls.cpp): `shared_impl_symbol`, `hiding_function`, `lookup_impl_function`.
- [src/sema/index.cpp](src/sema/index.cpp): `members`, `statics_at`, `typedef_names`, `qualifiers`.
- [src/parse/parser.cpp](src/parse/parser.cpp) and [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp): `parse_name_path` and the generic head path.
- [editors/vscode/completion.js](editors/vscode/completion.js): `complete` and `staticNames`.
- [plans/implemented/static-calls-on-vector-types.md](plans/implemented/static-calls-on-vector-types.md) and [plans/implemented/query-impls-on-built-in-types.md](plans/implemented/query-impls-on-built-in-types.md), their Implementation Notes on typedefs of a generic instance.

---

## Non-Goals

- **A typedef of an instance as an impl head** (`impl IntBox`), the other half of the `generic-impls.md` gap line: not asked for, and the line keeps it.

---

## Addendum: test files

`tests/run/typedef_instance_statics/box.cove`:

```cove
// A generic struct with a defaulted type parameter, a generic impl, a generic trait impl and an impl on one instance.
struct Box<T, N = int> {
    T v;
    N n;
}

trait Make {
    static Self build();
}

impl<T, N> Box<T, N> {
    static Box<T, N> make(T v) {
        Box<T, N> b = { .v = v };

        return b;
    }

    static Box<T, N> with<U>(T v, U extra) {
        (void)extra;

        return Self::make(v);
    }

    T get() const {
        return self.v;
    }
}

impl<T, N> Make for Box<T, N> {
    static Self build() {
        Self b = {};

        return b;
    }
}

impl Box<char> {
    static Box<char> make(char v) {
        Box<char> b = Self::build();
        b.v = (char)(v + 1);

        return b;
    }
}
```

`tests/run/typedef_instance_statics/names.cove`:

```cove
// Typedefs of instances of `Box`, in a module of their own with a struct that main.cove does not import.
import box { Box };

struct Point {
    int x;
}

typedef Box<Point> PointBox;
typedef Box<int> IntBox;
typedef const Box<long> CLongBox;
typedef IntBox IntBoxAgain;
typedef Box<char> CharBox;
```

`tests/run/typedef_instance_statics/main.cove`:

```cove
// Static functions of a generic impl through a typedef of an instance (spec 3.4, 8.6): the typedef passes its type
// arguments, defaults filled in, as `Self` passes its impl's; an impl on the instance hides the generic's.
import box { Make };
import names;
import std::io;

int main(void) {
    names::PointBox p = names::PointBox::make((names::Point){ 7 });
    names::IntBox i = names::IntBox::make(1);
    names::IntBox w = names::IntBox::with<long>(2, 5);
    names::IntBox inferred = names::IntBox::with(3, 2.5);
    box::Box<long> l = names::CLongBox::make(4);
    names::IntBox again = names::IntBoxAgain::make(5);
    names::IntBox built = names::IntBox::Make::build();
    names::CharBox c = names::CharBox::make('a');
    io::printf("%d %d %d %d %ld %d %d %c\n", p.get().x, i.get(), w.get(), inferred.get(), l.get(), again.get(),
               built.get(), c.get());

    return 0;
}
```

`tests/run/typedef_instance_statics/expected.txt`:

```text
7 1 2 3 4 5 0 b
```

`tests/project/test_query.sh`, in `aliases.cove` between `typedef Cell<long> LongCell;` and `int main() {` (new lines 112–118, so `make` of `impl Cell<char>` is on line 113, column 16):

```cove
impl Cell<char> {
    static int make() {
        return 2;
    }
}

typedef Cell<char> CharCell;

```

The loop over `IntPair::get LongPair::get` (line 747) also takes the two instance spellings, one with impls of its own and one without:

```sh
for subject in IntPair::get LongPair::get 'struct Pair<int>::get' 'struct Pair<long>::get'; do
    prints 'aliases.cove:27:7: method Pair::get: T get() const' q def "$subject" aliases.cove
done
```

The comment and loop at lines 763–767 become:

```sh
# A typedef of an instance, and the instance spelled as answers spell it, name the generic's static functions too,
# which `T::f` reaches through the typedef (spec 3.4, 8.6), less those the instance's own impls hide.
for subject in IntCell::make LongCell::make 'struct Cell<int>::make' 'struct Cell<long>::make'; do
    prints 'aliases.cove:88:16: function Cell::make: static int make()' q def "$subject" aliases.cove
done

for subject in IntCell::Make::build LongCell::Make::build; do
    prints 'aliases.cove:98:16: function Cell::Make::build: static int build()' q def "$subject" aliases.cove
done

for subject in CharCell::make 'struct Cell<char>::make'; do
    prints 'aliases.cove:113:16: function struct Cell<char>::make: static int make()' q def "$subject" aliases.cove
done

prints 'aliases.cove:66:9: method struct Box<int>::get: int get() const' q def 'struct Box<int>::get' aliases.cove
```

`tests/project/test_typedef_statics.sh`, the first index check and the comment before `points.cove` (lines 24–38) become:

```sh
# The index keeps a `static` line at each name written before `::`, for each static function `T::f` reaches there,
# which completion offers after it: `Mat4f` only `float<4,4>`'s, and `size_t` and `uint64_t`, one type, the same
# function at each.
out=$("$COVE" check --index | tr '\t' '|')
grep -qF 'static|source/main.cove|12|15|identity|source/geometry.cove|12|18|' <<<"$out"
grep -qF 'static|source/main.cove|13|25|scale|source/geometry.cove|16|18|' <<<"$out"
grep -qF 'static|source/main.cove|14|31|splat|source/geometry.cove|22|18|' <<<"$out"
grep -qF 'static|source/main.cove|15|31|origin|source/geometry.cove|28|17|' <<<"$out"
grep -qF 'static|source/main.cove|20|32|first|source/geometry.cove|40|18|' <<<"$out"
grep -qF 'static|source/main.cove|20|48|lanes|source/geometry.cove|46|19|' <<<"$out"
grep -qF 'static|source/main.cove|20|73|lanes|source/geometry.cove|46|19|' <<<"$out"
grep -qF 'static|source/main.cove|17|16|splat|source/geometry.cove|34|21|' <<<"$out"
! grep -qF 'static|source/main.cove|12|15|splat|' <<<"$out"

# A struct's typedefs, `Self` and a header's typedef of a struct get the lines too: `Pt::` and `FILE::` where they are
# written, `Self::` in the impl on `Spot`.
```

and the three greps after `points.cove` (lines 72–74):

```sh
grep -qF 'static|source/points.cove|28|12|origin|source/points.cove|12|18|' <<<"$out"
grep -qF 'static|source/points.cove|13|16|at|source/points.cove|16|18|' <<<"$out"
grep -qF 'static|source/points.cove|28|30|none|source/points.cove|22|18|' <<<"$out"
```

Appended:

```sh
# A typedef of an instance, `Self` in an impl on one and an instance written with its arguments, finished or not yet,
# get the generic's static functions as `static` lines too, less those the instance's own impls hide (spec 3.4, 8.6).
rm -f source/*.cove source/*.h
run=$(dirname "$0")/../run/typedef_instance_statics
cp "$run/main.cove" "$run/box.cove" "$run/names.cove" source/
prints "$(cat "$run/expected.txt")" "$COVE" run
out=$("$COVE" check --index | tr '\t' '|')
grep -qF 'static|source/main.cove|9|30|make|source/box.cove|12|22|' <<<"$out"
grep -qF 'static|source/main.cove|15|31|make|source/box.cove|38|22|' <<<"$out"
grep -qF 'static|source/main.cove|15|31|with|source/box.cove|18|22|' <<<"$out"
grep -qF 'static|source/main.cove|15|31|build|source/box.cove|30|17|' <<<"$out"
! grep -qF 'static|source/main.cove|15|31|make|source/box.cove|12|22|' <<<"$out"
grep -qF 'static|source/box.cove|39|23|make|source/box.cove|38|22|' <<<"$out"
! grep -qF 'static|source/box.cove|39|23|make|source/box.cove|12|22|' <<<"$out"
grep -qF 'static|source/box.cove|21|16|make|source/box.cove|12|22|' <<<"$out"
! grep -qF 'static|source/box.cove|21|16|make|source/box.cove|38|22|' <<<"$out"

for type in long char; do
    text=$(sed "18s/.*/    box::Box<$type>::/" source/main.cove)
    out=$(printf '%s source/main.cove\n%s\n' "$(($(printf '%s\n' "$text" | wc -c)))" "$text" |
        "$COVE" check --index --unsaved 2>/dev/null | tr '\t' '|') || true
    [ "$(grep -c '^static|source/main.cove|18|10|' <<<"$out")" -eq 3 ]
    grep -qF "static|source/main.cove|18|10|make|source/box.cove|$([ $type = long ] && echo 12 || echo 38)|22|" <<<"$out"
done
```

The places are those of the uses in `main.cove` and `box.cove` and of the functions in `box.cove`; line 18 of `main.cove` is the blank line before `return 0;`, so the unfinished `box::Box<long>::` is followed by `return`, not by a name. Checked against the prototype: the file passes with it and fails on the start point at line 28.

`tests/project/test_index.sh`: `acc/source/main.cove` ends, after `impl struct tm { … }` and a blank line, with

```cove
int made() {
    return Shape::make(1).id;
}
```

and the expected `static` line of `Shape::make` (line 1090) becomes `'static|source/main.cove|45|12|make|source/shapes.cove|26|18|struct Shape (int)'`, at the use. Checked against the prototype: the file passes with it.

`tests/project/test_vscode.sh`: in the comment before the list that offers nothing (line 1024), "`::` after anything but a module name" becomes "`::` after anything but a name", and `'        Box<int>::'` leaves the list (line 1037). The two hand-written `static` lines (lines 1115–1116) become `'static\thand.cove\t2\t5\tmake\tbox.cove\t9\t16\tstruct Box (void)'` and `'static\thand.cove\t2\t5\tfar\tfar.cove\t3\t16\tstruct Box (void)'`. The `PP::` case (lines 1123–1138) becomes:

```js
// After `T::`, the static functions under the place where `T` is written, which differ between uses whose records
// target one declaration: `Box<long>::` the generic's `make`, `Box<char>::` its own `make` and the generic's `with`.
const ppFile = `${hand}/pp.cove`;
const ppLines = ['void h() {', '    Box<long>::', '    Box<char>::', '}', ''];
fs.writeFileSync(ppFile, ppLines.join('\n'));
require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] }).update(checkTarget(ppFile), [
    'top\tpp.cove\t1\t6\t1\tfunction\tpp.cove\t1\t6\tvoid (void)\t\t',
    'use\tpp.cove\t2\t5\t3\tstruct\tbox.cove\t1\t8\t\t\t',
    'use\tpp.cove\t3\t5\t3\tstruct\tbox.cove\t1\t8\t\t\t',
    'static\tpp.cove\t2\t5\tmake\tbox.cove\t9\t16\tstruct Box<T> (T)',
    'static\tpp.cove\t3\t5\tmake\tbox.cove\t20\t16\tstruct Box<char> (char)',
    'static\tpp.cove\t3\t5\twith\tbox.cove\t12\t16\tstruct Box<T> (T)',
    'scope\tpp.cove\tpp.cove', 'scope\tpp.cove\tbox.cove'].join('\n'));
const ppDocument = { uri: { fsPath: ppFile }, getText: () => ppLines.join('\n'), lineAt: n => ({ text: ppLines[n] }) };
const ppLabels = line => completer.provideCompletionItems(ppDocument, { line, character: ppLines[line].length })
    ?.map(i => i.label).sort();
assert.deepStrictEqual([ppLabels(1), ppLabels(2)], [['make'], ['make', 'with']]);
```

Checked against the prototype: the file passes with it. The case `PP::` tested that completion followed the record's target and not a `type` line; with lines keyed at the use there is no target to follow. The compiler writes the lines of a typedef by `typedef_impls`, by which `T::f` resolves, and `Vec2fPtr::make` in `tests/diagnostics/typedef_statics` checks its answer for a typedef of a pointer.

---

## Notes

[^budget]: Measured on a prototype of the whole plan in a scratch copy of the start point, built in release and run against the files of the addendum, the four changed project tests, and every `tests/diagnostics`, `tests/errors` and `tests/run` test, compared with the start point's compiler. Insertions minus deletions, code lines first: `resolve.cpp` +14, +25 in total (`instance_impls` +9 code, of which 5 moved from `resolve_type_path`; the typedef branch +3; `given` +1; `record_unfinished_head` +5; `Qualifier::impls` stored +1; the second `clear` +1); `index.cpp` +12, +20 (`members` −5, of which −3 the `static` line; `statics_at` +5; `hidden` +4; `typedef_names` +6; `qualifiers` +2); `ast.h` +1, +6; `parser.cpp` +3, +4; `parse_expr.cpp` −2, −2; `parser_internal.h` +1, +3. Together 29 code lines and 56 in total; the doc-comment updates of steps 1, 3 and 4 that the prototype left out add about 4. The first version of the plan, decisions 1–4 alone, measured 17 and about 30; decisions 5 and 6 add `Qualifier::impls`, `instance_impls`' second caller, `continue_name_path`, the use-site keys and the loop over every instance tag.

[^semantic]: The typedef's type node could give the arguments as written (`Type *`), as `Self` gives the head's nodes. Those nodes were resolved in the typedef's module, so `resolve_type_args` would resolve them again in the caller's and `resolve_type_path`'s `impl_head_type(_module, …)` would read them there, where a struct such as `names::Point` is not visible; and the node is not the plain base for `typedef const Box<long> CLongBox;` or a chain `typedef IntBox IntBoxAgain;`. The semantic type is exact in every case, has its defaults filled in, and is what `typedef_impls` already reads.

[^c-declaration]: Today `unreached` is `!has_self && (shared || impl.type->is_generic())`: a static function of a C tag's declaration, reached through `shared_impl_symbol`, and any static function of a generic. The second half was the rule that `T::f` does not reach a generic's static functions through a typedef (Implementation Notes of `query-impls-on-built-in-types`), which this plan ends. `resolve_type_path` takes no `shared_impl_symbol` for a C struct's typedef, so the first half stays: `shared && !impl.type->is_generic()`.

[^use-site]: Keeping the lines under declarations would need a declaration per instance, which an instance without impls of its own does not have, or a second key beside the place, the instance's spelling, which the record of `Box` in `Box<long>::` does not carry. The place of `T` is unique to the use and already the key of its record, so the editor needs no new data. `Self::` in the generic impl and in `impl Box<char>` both target the struct's declaration today and get different lists this way. The cost is a line per use and function in place of one per function.

[^own-spelling]: An alias line needs a place for `impls`, which matches a subject's place against it. The generic struct's place is the one declaration the instance has; `impls` of the generic struct already lists the generic's impl heads, so the new lines change no `impls` answer. Every instance tag gets the spelling, with or without impls of its own (decision 5), so `'struct Pair<long>::get'` answers as `LongPair::get`. An entry under the instance's own impls' symbol is not added, as its functions' container already is that spelling. An instance the program never writes has no tag, and nothing to answer for.

[^index-size]: Measured with `cove check --tests --index` in `tests/std` on the prototype before the parser change, which changes no finished file's index: 214,353 lines before and 216,861 after, `static` lines 55 to 891 and `alias` lines 978 to 2,650; 28.65 s before and 27.19 s after, the difference within noise.

---

## Implementation Notes

- **`continue_name_path`'s doc comment** is on its definition in `src/parse/parser.cpp`, not on its declaration in `parser_internal.h` as Public API shows: no declaration in that header carries one, and every neighbour's is on its definition.
- **`index.js`'s `statics` description** reads "from the placeKey of `T` in `T::` to static functions `T::f` reaches", worded to keep the long `@returns` paragraph's other lines as they are within 120 columns, not step 5's wording.
- **A file-scope `Box<long>::;`** now reports `expected ';' after declaration, found '::'`, as `Box::;` there does: outside a body `continue_name_path` leaves the `::`, as `parse_name_path` always did. In a body it reports `expected a name after '::', found ';'`, as step 3 checks.
- **Test-first:** the run test failed on the start point with the seven errors step 6 predicts, and `typedef_statics` gave its three removed lines. `test_vscode.sh`'s completion cases, run through a harness of the script's own VS Code stub and its hand-written index part, fail with the start point's `completion.js` (`Box::` offers nothing, its `static` lines now keyed at the use) and pass with the branch's.
- **Audit round 1, completion after `Box<int> b = Box<int>::` (BLOCKING, fixed).** The plan's pattern `/\b([A-Za-z_]\w*)(<[^;{}()]*>)?::\w*$/` takes the leftmost match, so its argument group ran from the declared type's `<` to the last `>`, and `staticNames` looked at the declaration's record, which has no `static` lines. Invariant restored: the `T` of `T::` is the name directly before the `<…>` that the `>` before `::` closes, balanced, or directly before `::`. `qualifierBefore` in `completion.js` scans back from the `::` to the `<` that opens the list, past nested ones, and returns the match the pattern gave (whole text from `T`, `T`, its arguments or undefined); its readers, `complete`'s `bound` (no module after arguments), `staticNames`' start column (`position.character - module[0].length`) and `exportNames`' `module?.[1]`, read the same three fields, so none changes. The `pp.cove` case gains the line `    Box<char> b = Box<char>::`, which failed before the fix and passes after.
- **Audit round 1 advisories taken as fixes of the branch's own text:** `Qualifier::impls` is now set wherever `resolve_type_path` has a `generic`, an instance's own symbol included, so its doc comment holds for a typedef of an instance with impls of its own; the index reads the same symbol it computed by `typedef_impls` there before, so no answer changes. Two lines over 120 columns (`members`' doc comment, `Qualifier::impls`' doc comment) are rewrapped, and `test_vscode.sh`'s comment before the hand-written index says the lines are at the place of `T`.
- **Audit round 3 (final), two stale decision clauses (BLOCKING, fixed without a further round, being text only):** the plan-choice paragraph of query-impls-on-built-in-types in `agent-queries.md` said `alias` lines leave out a generic's static functions, and the 2026-12-18 typedef line of `impls-on-built-in-and-pointer-types.md` said `static` lines sit under the declaration a segment's record targets; step 15 named neither. Both now say what changed and since which plan, as `editor-completion.md` does. Invariant: the decision files describe the current behaviour; no code reads them.
- **Size:** `git diff --numstat feature/std-math -- src` gives 120 insertions and 58 deletions, 62 in total against 70, and 29 code lines against 35, after the round-1 fixes.
