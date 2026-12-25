---
depends-on: [parameter-hover-docs]
---

# Type Parameter Documentation — Implementation Plan

## Overview

A doc comment gets a `Type parameters:` section, and hovering a type parameter in VS Code, wherever it is used, shows its item. Hovering `C` in `T _small[sizeof(C)];` of std's `SmallList` shows, below the declaration:

```text
`C`: a type whose size in bytes is the number of inline elements, such as `Cap4`
```

The compiler writes a new index line, `typeparam`, that links each type parameter to the doc comment that describes it. The extension reads the line in `docTextOf` ([editors/vscode/index.js:836](../editors/vscode/index.js#L836)). The section is required in std: `tools/docs/gen_api.py` checks it, and 136 doc comments of `lib/std` get one, with 160 items.

**Start branch:** `feature/parameter-hover-docs`, once [its plan](parameter-hover-docs.md) is implemented. Line numbers are of `feature/doc-and-import-rewrites` (b0154b18), the branch below it, and differ from `main`. Find each place by its symbol name.

**Size budget (hard), added lines**, a changed line counting as one, by the commands in Verification:

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **85** | **125** |
| `editors/vscode/` | **20** | **40** |
| `tools/`, docstrings and doctests included | | **125** |
| `lib/std`, doc comment lines, an estimate of 500 | | **650** |

A working prototype has 78 code lines in `src/`, about 16 in `editors/vscode/` and 90 lines in `tools/` without new doctests.[^prototype] If a count passes its limit, stop and report.

---

## Architecture Decisions

**The user decided (2026-12-24):** hovering a type parameter, wherever it is used, shows documentation about it; doc comments have a `Type parameters:` section, laid out like `Parameters:`; the section is required in std.

**Assumptions, told to the user and not confirmed:**

- "std" means every function, struct and trait of `lib/std` that declares type parameters itself, internal ones included, as for `Parameters:`. A method that only uses its type's `T` has no section for it.
- A missing section, wrong names or a wrong order fails `make test`.
- In other projects the section is optional. Hover shows it when it is there.

Everything below is a choice of this plan. `lib/` holds only `std`, so no other library is covered today. A future `ext` library follows the same check, which reads all of `lib/`.

### The section comes first after the description

The order follows the signature, where `<T>` stands before `(`.

| Doc comment of | Order |
|---|---|
| a function | description, `Type parameters:`, `Parameters:`, `Returns:`, `Cost:`, `Example:`, notes |
| a struct or a trait | description, `Type parameters:`, `Example:`, `See:` |
| an impl, where it needs one | description, `Type parameters:` |

The section is a label line with one item per type parameter directly below it, in the order of the declaration:

```cove
/**
 * A growable array of `T` that keeps up to `sizeof(C)` elements inside the struct …
 *
 * Type parameters:
 * - `T`: an element.
 * - `C`: a type whose size in bytes is the number of inline elements, such as `Cap4`.
 *
 * Example:
 * …
 */
struct SmallList<T, C> {
```

### What an item says

An item says what the type stands for in this declaration, and what the caller chooses with it. It is readable alone, since hover shows it alone.

| Say | Do not say |
|---|---|
| the role: "a slot: an `Entry` in a map, the key in a set" | "the type `T`" or "a type parameter" |
| what a type must be when no bound says it: "an integer or pointer type of 1, 2, 4 or 8 bytes" | the bounds, which hover shows in the signature |
| the default and what it means: "`uint32_t`, its default, for up to 4 billion slots" | the signature's spelling of the default alone |
| for a type that carries a number, what is read from it: "whose size in bytes is …" | |
| for a type that bounds decide, where it comes from: "the form that a key is looked up by, `K` itself without an `ops::Key` impl" | |

The values in the right-hand examples must be checked against the code, as _The std texts_ says.

### The compiler says which doc comment describes a type parameter

A `typeparam` line has ten fields: `typeparam`, the place of the type parameter's declaration, the place of the owner's name, and the place of the parameter that the owner's doc comment describes. A use's record already targets the declaration, also in std's modules, so uses need nothing new.[^verified]

Each type parameter has a line to its own declaration, its second and fourth parts equal. These also have a line to another declaration:

| Type parameter | The other declaration's |
|---|---|
| number `i` of an impl of a generic struct, `i` below the struct's count | the struct's number `i` |
| any other of an impl, when it is itself a type argument of the impl's trait, or else of a bound | that trait's parameter at that position; the first such trait, the impl's before the bounds |
| number `i` of a function of a trait impl | the trait function's number `i` |

The correspondence by position is exact, because the language requires it. Spec 8.6 allows only `impl<T, U> S<T, U>`, with the struct's parameters in order and after them only parameters that bounds decide. `impl<X, Y> Pair<Y, X>` and `impl<Q> Pair<Q, int>` are errors.

"Itself a type argument" compares the lowered type with the parameter's own type: in `Elem<E *>`, `E` is not one.

| Impl | Parameter | Described by |
|---|---|---|
| `impl<X, Y> Pair<X, Y>`, `struct Pair<A, B>` | `Y` | `B` of `Pair` |
| `impl<T, I: Index> ops::Eq for Handle<T, I>` | `I` | `I` of `Handle` |
| `impl<Q, R> Scale<Q> for Pair<Q, R>` | `Q` | `A` of `Pair`, as the struct comes before the trait |
| `impl<K: … + ops::Key<L>, V, L: …> Map<K, V>` | `L` | `L` of `ops::Key` |
| `impl<T: ops::Float> Vector<T> for T<3>` | `T` | `T` of `Vector` |
| `impl<K: Elem<E *>, E> Ptr<K>` | `E` | nothing else, only the impl's own doc comment |
| `impl<T: ops::Float> T<3>` | `T` | nothing else, only the impl's own doc comment |
| `impl Hash for Pair<int, int>`, `impl Vector<float> for Vec2f` | | declares none |

### A generic impl has a doc comment of its own

The comment directly above a generic impl becomes the impl's doc comment, with a `doc` line at the impl's head. Today the index gives that comment to the impl's first type parameter, so hovering `T` in the impl shows the whole comment. This change corrects that. An impl without type parameters gets no `doc` line, since nothing would show it.

In std, an impl needs a doc comment with the section only when one of its type parameters has no other declaration that describes it. The section lists those parameters. Four impls need one: `impl<T: ops::Float> T<3>`, `T<2,2>`, `T<3,3>` and `T<4,4>` of `std::math`. The API page shows the comment in the impl's entry.

### Hover and completion show one item

`docTextOf` adds, for each `typeparam` line whose owner's comment has the item, that item. The text of another declaration comes after a line that names it, as a trait function's does today:

```text
From `Pair`:

`B`: the second half
```

The own item comes first. Where no comment has an item, nothing is added. `docItem(text, 'Type parameters:', name)` of `parameter-hover-docs` finds the item.

`Self` in a trait is not covered. It is a keyword with a text of its own on hover, and it never stands in a list of type parameters.

### The other readers

| Reader | Change |
|---|---|
| "Add a doc comment" (`doc_comment_layout`, [src/sema/fixes.cpp:629](../src/sema/fixes.cpp#L629)) | writes the section for a function, a struct and a trait |
| `gen_api.py`, the check | below |
| `gen_api.py`, the pages | the label joins `SECTIONS`, so its list renders; an impl's entry shows its doc comment |
| `docOf`, `cove query show` | none: both show a doc comment whole |
| `tests/project/test_vscode.sh`, the coverage check | none: the layout is `gen_api.py`'s |

### The check reads the compiler's lines

`gen_api.py` takes the wanted names from the `typeparam` lines, so it has no rule of its own for impls. The comparison of a section's labels with the wanted names moves out of `layout_faults` into `label_faults`, which functions, structs, traits and impls share. A trait impl's function stays free to list some items or none, as for `Parameters:`.

### The check becomes strict module by module

A constant `TYPE_PARAMETERS_PENDING` names the modules whose sections are not written yet. For these a missing section is no fault, but a wrong one is. Each commit of texts removes its modules, and the last removes the constant. So `make test` passes at every commit.

### The std texts

The counts, by `gen_api.py`'s own check over the prototype's index:

| Group | Modules (declarations) | Declarations | Items |
|---|---|---|---|
| A | `sort` (35) | 35 | 36 |
| B | `ordered` (33) | 33 | 44 |
| C | `heap` (11), `map` (10), `list` (4), `deque` (2), `ops`, `set`, `slice` (1 each) | 30 | 35 |
| D | `thread` (12), `math` (8, four of them impls), `mem::arena` (7), `math::simd::portable` (4), `pool` (3), `test` (3), `random` (1) | 38 | 45 |
| | | **136** | **160** |

The groups touch different files, in `lib/` and in `docs/api/`, so up to four workers can write them in parallel. They conflict only in `TYPE_PARAMETERS_PENDING`, where every group's deletion stands.

For each declaration, the writer reads the body and the callers (`cove_callers`) before writing the item. A reviewer who did not write the group reads each item against the body. Three questions decide: is it true for every type the bounds allow, does it say what the caller chooses, and does it hold when read alone? A sentence of the description that only says what the type parameter is moves into the item. No other text changes.

---

## Public API

The index line (`docs/build/editor-index.md`), for `impl<X> Pair<X>` on line 9 and `struct Pair<A>` on line 3:

```text
typeparam|source/main.cove|3|13|source/main.cove|3|8|source/main.cove|3|13
typeparam|source/main.cove|9|6|source/main.cove|3|8|source/main.cove|3|13
typeparam|source/main.cove|9|6|source/main.cove|9|9|source/main.cove|9|6
```

`editors/vscode/index.js`, internal to the file:

```js
// parseIndex: a new property of its result, from a type parameter's placeKey; the own declaration first
typeParameters: Map<string, { owner, name }[]>

function typeParameterDoc(index, place, linesOf)    // the items of the type parameter at `place`, or ''
```

`tools/docs/gen_api.py`:

```python
SECTIONS = ("Type parameters:", "Parameters:", "Returns:")
def item_labels(lines) -> tuple[list[str], list[str]]        # a section's labels, and its faults
def label_faults(label, given, wanted, partial) -> list[str]
def layout_faults(text, parameters, results, partial, type_parameters=()) -> list[str]
def part_faults(text, kind, type_parameters=()) -> list[str]  # a new kind, `impl`
# Reference
def type_parameters(self, path, at, impl=False) -> list[str]  # impl: only those no other declaration describes
```

---

## Internal Structure

`src/sema/index.cpp`, in the class `Indexer`. `head_loc(impl)` is the place that `head_place` gives today, taken out of it:

```cpp
void impl_param_docs(const ImplDecl &impl) {
    const std::vector<TypeParam> *owned = impl.target.sym != nullptr ? impl.target.sym->type_params() : nullptr;
    std::vector<const NamePath *> traits{&impl.trait};

    for (const TypeParam &param : impl.type_params) {
        std::ranges::transform(param.bounds, std::back_inserter(traits), [](const NamePath &b) { return &b; });
    }

    for (size_t i = 0; i < impl.type_params.size(); i++) {
        const TypeParam &param = impl.type_params[i];

        if (owned != nullptr && i < owned->size()) {
            type_param_line(param, impl.target.sym->tag_def->name.segments.back().loc, (*owned)[i]);
            continue;
        }

        for (const NamePath *trait : traits) {
            auto at = std::ranges::find(trait->type_arg_types, _program.types.type_param(param));
            auto n = static_cast<size_t>(at - trait->type_arg_types.begin());
            const TraitDecl *decl = trait->sym != nullptr ? trait->sym->trait_def : nullptr;

            if (decl != nullptr && n < decl->type_params.size()) {
                type_param_line(param, decl->name.loc, decl->type_params[n]);
                break;
            }
        }
    }
}
```

`type_param_line(param, owner, described)` keeps one `typeparam` line in `_sorted`.

`editors/vscode/index.js`:

```js
function typeParameterDoc(index, place, linesOf) {
    return (index.typeParameters.get(placeKey(place)) ?? []).map(({ owner, name }) => {
        const item = docItem(docOf(linesOf(owner.file), index.docs.get(placeKey(owner))), 'Type parameters:',
            declaredName(index, name, linesOf));
        const path = [declaredAt(index, owner)?.container, declaredName(index, owner, linesOf)].filter(Boolean);

        return item && placeKey(name) !== placeKey(place) ? `From \`${path.join('::')}\`:\n\n${item}` : item;
    }).filter(Boolean).join('\n\n');
}
```

---

## Ordered Implementation Steps

1. **Check the interface this plan builds on.** In `editors/vscode/index.js`, `docItem(text, label, name)` returns the item without its `- `, or `''`; `declaredName(index, place, linesOf)` returns the name at a place; `docTextOf` joins its parts with `filter(Boolean)`. If a name or a result differs, use the implemented one. If `docItem` takes no label, stop and report.
2. **`src/sema/index.cpp`: the lines.**
    - Take `head_loc` out of `head_place` ([line 1159](../src/sema/index.cpp#L1159)).
    - Add `type_param_docs`, `impl_param_docs` and `type_param_line` before `type_params` ([line 1558](../src/sema/index.cpp#L1558)), and call `type_param_docs()` after `each_type_param_list` ([line 1124](../src/sema/index.cpp#L1124)). It writes the own line for every `Decl`, for every named `TagDecl`, for every `TraitDecl` and for every generic impl. For a generic impl it also calls `impl_param_docs` and sets `_docs[target_of(head_loc(impl))]` to the impl's first line and column and its signature's last line. `docs()` then gives the comment to the impl, which starts before its type parameters.
    - In `members`, beside the `implements` line ([line 191](../src/sema/index.cpp#L191)), write the line of each type parameter of the function to the trait function's at the same position.
    - Name `typeparam` in the comment of `members`. Run `make PROFILE=release`.
3. **`src/sema/fixes.cpp`: the action.** Give `doc_comment_layout` the type parameters of the declaration, taken in `write_doc_rewrite` from `decl`, `group.trait` or `tag`. Collect the sections in a list, `Type parameters:` first, and write them in one loop after the `if` for functions, so that a struct and a trait get theirs too.
4. **`tests/project/test_index.sh`: T1** of Expected Behaviour. The row `T *wanted<T>(T *each, int n = 1)` ([line 3858](../tests/project/test_index.sh#L3858)) changes its expected layout; give the test's `layout` helper the type parameters. Pass the generated layout with a type parameter to `gen_api.layout_faults` as well (line 3907). Run `make test ONLY='project/test_index project/test_query project/test_check'`.
5. **`editors/vscode/index.js`: hover and completion.** Add `typeparam: 10` to `FIELDS`, the map `typeParameters` to `parseIndex` with the own declaration's entry first, `typeParameterDoc`, and its call in `docTextOf` before `memberList`. Extend the comments of `parseIndex` and `docTextOf`. Add T2 and T3 to `tests/project/test_vscode.sh`, after the cases that `parameter-hover-docs` added. Run `make test ONLY=project/test_vscode`.
6. **`tools/docs/gen_api.py`: the check.**
    - Add `typeparam` to `FIELDS`, `FileData` and `parse_index`, and the label to `SECTIONS` ([line 75](../tools/docs/gen_api.py#L75)).
    - Take `item_labels` and `label_faults` out of `layout_faults` ([line 595](../tools/docs/gen_api.py#L595)), and give `layout_faults` and `part_faults` ([line 899](../tools/docs/gen_api.py#L899)) their last parameter. `part_faults` accepts the section for the kinds `trait`, `type` and `impl` and checks the order `Type parameters:`, `Example:`, `See:`.
    - In `c_doc_faults`, change `zip(SECTIONS, wanted)` ([line 1513](../tools/docs/gen_api.py#L1513)) to `zip(SECTIONS[1:], wanted)`. Its two lists are the parameters and the results; without the change it pairs them with the wrong labels and reports nothing.
    - Add `Reference.type_parameters`, pass its names in `function_faults` and `doc_faults`, and check each generic impl whose list is not empty.
    - In `impl_entry`, set `doc` from the impl's `doc` line. In `describe`, count `typeParameter` records among `entry.parameters`, so that `` `T` `` never links a declaration of that name.
    - Update the messages of `markdown_fault` that name the sections. Add `TYPE_PARAMETERS_PENDING` with all 16 modules of the table above. Add T4: doctests, and the cases in `tests/project/test_api_docs.sh`, whose `Crate<T>` ([line 228](../tests/project/test_api_docs.sh#L228)) needs the section.
    - Run `make api-docs`, which must change no page, and `make test ONLY='api/doctest api-docs project/test_api_docs project/test_index'`.
7. **`docs/conventions.md` and the other documents,** as Documentation Impact lists them. The page's example module declares `add_one<T: Classify>`, so its doc comment gets the section.
8. **The texts, group A to D,** a commit each. Write the sections, open a one-line `/** … */` over lines where needed, remove the group's modules from `TYPE_PARAMETERS_PENDING`, run `python3 tools/docs/gen_api.py --doc-format build/release/cove MODULE …`, then `make api-docs` in the same commit. Check: the diff of `lib/` holds only comment lines (`git diff -U0 -- lib | grep '^[+-]' | grep -vE '^(\+\+\+|---)|^[+-]\s*(\*|/\*\*)'` prints nothing).
9. **The end.** Remove `TYPE_PARAMETERS_PENDING` and the code that reads it. Run the std sweep of Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/index.cpp`, `src/sema/fixes.cpp` |
| Modify | `editors/vscode/index.js` |
| Modify | `tools/docs/gen_api.py` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh`, `tests/project/test_api_docs.sh` |
| Modify | `lib/std/sort.cove`, `ordered.cove`, `heap.cove`, `map.cove`, `list.cove`, `deque.cove`, `ops.cove`, `set.cove`, `slice.cove`, `thread.cove`, `math.cove`, `mem/arena.cove`, `math/simd/portable.cove`, `pool.cove`, `test.cove`, `random.cove` |
| Modify | the pages of these modules under `docs/api/std/`, by `make api-docs` |
| Modify | `docs/conventions.md`, `docs/std/README.md`, `docs/build/editor-index.md`, `docs/editors/checking-and-navigation.md`, `docs/editors/imports-and-completion.md`, `docs/editors/refactoring.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/README.md`, `code-conventions.md`, `std-doc-comments.md`, `api-reference.md`, `editor-index.md` |

---

## Expected Behaviour

All cases are automated.

**T1, `test_index.sh`.** The `typeparam` lines of one program that holds each impl of the table in _The compiler says which doc comment describes a type parameter_, and of a trait function `scaled<U>` with an impl's `scaled<V>`. A comment directly above a generic impl has a `doc` line at the impl's head and none at its type parameter. The action on `struct wanted<T, U>`, on `trait wanted<T>` and on `T *wanted<T>(T *each, int n = 1)` writes the section first.

**T2, `test_vscode.sh`: the hover.** One table over a real `cove check --index` of a project. "item" is the item of the declaration itself; "From" is the other declaration's, after its `From` line; "—" cannot be written, or another row covers it.

| The type parameter of | In its list | In a signature or field | In a body | In a bound |
|---|---|---|---|---|
| a function | item | item | item | item |
| a struct | item | item | — | item |
| a trait | item | item, in its function | — | — |
| an impl of a generic struct, other names than the struct's | From `Pair` | From `Pair` | From `Pair` | From `Pair` |
| the same, decided by a bound (`E` in `Elem<E>`) | From `Elem` | From `Elem` | From `Elem` | From `Elem` |
| a trait impl on a family, `Tr<T> for T<3>` | From `Tr` | From `Tr` | From `Tr` | — |
| an inherent impl on a family, with the section | item | item | item | — |
| a method with parameters of its own | item | item | item | item |
| a trait impl's function, `V` for the trait's `U` | From `Scale::scaled` | the same | the same | — |
| std's `List<T>`, from the project | item | item | From `List` | — |

The last row becomes possible with group C. Until then, take it from a library module of the test's own.

Further rows:

- An impl whose own comment has the section and whose struct has it too shows both, the impl's first.
- An item on two lines with `**bold**` shows both lines, Markdown kept.
- A declaration without a doc comment, without the section, or with a blank line below the label adds nothing. So does `E` in `impl<K: Elem<E *>, E> Ptr<K>`.
- A function whose type parameter and parameter items both exist: hovering the parameter shows only its own item.
- `Self` in a trait shows what it shows today.

**T3, `test_vscode.sh`: completion.** With `T` typed in the body of a generic function, and in a method of a generic impl, the details of `T` are the texts above.

**T4, `gen_api.py`'s doctests and `test_api_docs.sh`.**

| Doc comment | Faults |
|---|---|
| a function `<K, V>` with both items in order, before `Parameters:` | none |
| the same without the section | `no Type parameters: section, for K, V` |
| items `V`, `K` | `Type parameters: names V, K; the declaration has K, V` |
| the section after `Parameters:` | `Parameters: comes before Type parameters:` |
| the section on a function without type parameters | `Type parameters: section, but the declaration has none to document` |
| a struct `<T>` with the section after `Example:` | `Example: comes before Type parameters:` |
| a trait impl's function without the section | none |
| `impl<T> Crate<T>` without a comment | none |
| `impl<T: ops::Float> T<3>` without a comment | `no doc comment` |

An impl's doc comment stands in its entry of the API page, its items as a list.

---

## Verification

```sh
make PROFILE=release
make test ONLY='project/test_index project/test_vscode project/test_query project/test_check project/test_api_docs api/* api-docs'
make docs
# added lines: all, then code; the same for editors/vscode, and only the first for tools and lib
base=$(git merge-base HEAD feature/parameter-hover-docs)
added=$(mktemp)
git diff -U0 "$base" -- src | grep '^+' | grep -v '^+++' | tee "$added" | wc -l
grep -vcE '^\+\s*($|//|/\*|\*)' "$added"
```

`api-docs` and `api/examples` need simdutf: run `make simdutf` once.

**All of std,** in a throwaway script after step 9: read the index of `tests/std` (`cove check --tests --index`) with `parseIndex`, and call `docTextOf` for the target of each `typeParameter` record of a file under `lib/std`. Every one has a text.

**Cost.** The prototype writes 264 `typeparam` lines in that index of about 264,000 lines.

**Manual,** in VS Code after `make vscode`: hover `T` in a body of `lib/std/list.cove`, `L` in `lib/std/map.cove`, and a type parameter in a project of your own.

Before calling the branch done, run the full `make test` and `make test-checked` as `CLAUDE.md` says.

---

## Documentation Impact

| File | Change |
|---|---|
| `docs/conventions.md` | A function's doc comment: seven parts, the new one second, with the table _What an item says_; the row "A type parameter `T` \| no section; …" ([line 459](../docs/conventions.md#L459)) becomes "declared by the function itself \| an item; its type's or impl's, none". Modules, types and traits: the section for a struct and a trait, and when an impl has a doc comment. The example module: the section of `add_one`. |
| `docs/std/README.md` | Doc comments: every declaration of std that declares type parameters has the section |
| `docs/build/editor-index.md` | the `typeparam` line, with the table of the other declaration; the `doc` line of a generic impl |
| `docs/editors/checking-and-navigation.md` | the _Hover_ row and the paragraph on doc comments: a type parameter's item, and where an impl's comes from |
| `docs/editors/imports-and-completion.md` | an item's details: a type parameter's item |
| `docs/editors/refactoring.md` | Adding a doc comment: the section, also for a type and a trait, which no longer always get one empty line |
| `ARCHITECTURE.md` | item 7, the `typeparam` lines and the action's sections; item 9, `typeParameterDoc` and `typeParameters` |
| `.agents/ssot/code-conventions.md` | the user's decision of 2026-12-24 under Decisions; the rest as plan choices of `type-parameter-docs` |
| `.agents/ssot/std-doc-comments.md`, `api-reference.md`, `editor-index.md` | the section in std; an impl's doc comment on its page; the `typeparam` line, and the section in Doc comment skeletons |
| `.agents/ssot/README.md` | the index lines of these files |

The language does not change, so the spec, the tour and the rationale stay as they are.

---

## Potential Challenges

- **`plans/doc-example-links.md` changes `docTextOf`, `docOf` and `hoverAt` too.** Either plan can go first after `parameter-hover-docs`. This one adds one entry to the list that `docTextOf` returns. An item holds no example, and a type parameter has no `doc` line, so that plan's `docsAt` finds no comment for one.
- **Moved lines.** The texts shift the source links of `docs/api/` and every line number of `lib/std` that other unmerged branches cite. Land the texts when no other branch edits these modules, or restack and run `make api-docs` again.
- **`_sorted` sorts lines as text,** so the own line of a type parameter can come second. `parseIndex` puts it first by comparing the two places.
- **A public doc comment names no internal name.** An item of a public function must not name `_Table` or the like; the existing check reports it.
- **An object built from another commit** crashes at run time when `src/parse/ast.h` differs. Build the worktree from scratch rather than copying a `build/` directory.

---

## Critical Files

- [src/sema/index.cpp](../src/sema/index.cpp): `members`, `head_place`, `docs`, `type_params`
- [src/sema/fixes.cpp](../src/sema/fixes.cpp): `doc_comment_layout`, `write_doc_rewrite`
- [editors/vscode/index.js](../editors/vscode/index.js): `parseIndex`, `docTextOf`; [completion.js](../editors/vscode/completion.js): `itemsFrom`
- [tools/docs/gen_api.py](../tools/docs/gen_api.py): `layout_faults`, `part_faults`, `doc_faults`, the precedent for a section and its check
- [plans/implemented/doc-cost-section.md](implemented/doc-cost-section.md): the precedent for adding a required section to all of std
- [docs/spec/8-generics.md](../docs/spec/8-generics.md), 8.6: the forms of a generic impl
- `docs/conventions.md`, `WRITING.md`, `tests/CLAUDE.md`, `editors/CLAUDE.md`

---

## Non-Goals

- `Self`, which the keyword's own text explains.
- Bounds and defaults as generated text. The signature shows them.
- A type parameter's item in `cove query show` of the parameter. `show` of its function or type prints the whole comment.
- The action "Add a doc comment" on an impl. Only four impls of std need a comment, and other projects need none.
- Type arguments at a use: hovering `int` in `List<int>` says nothing about `T`.
- Hiding functions, as in `impl List<int>` beside `impl<T> List<T>`. Type parameters of their own are documented where they are declared.

---

## Notes

[^prototype]: Built on 2026-12-24 on the start branch's base, with the code of `parameter-hover-docs` written as its
    plan states. `test_vscode`, `test_query`, `test_check` and `gen_api.py`'s existing doctests passed unchanged.
    `test_index` failed at the row that step 4 changes, where its script stops, and `test_api_docs` at `Crate`, which
    step 6 changes. Step 4 must therefore look for further rows after the first.

[^verified]: Checked against the index: every use in a signature, field, body, bound, impl head, trait function and
    method, in a project and in std, has a `typeParameter` record whose target is the declaration. Of the 220 type
    parameters in the index of `tests/std`, those of std's impls all had a line to another declaration, except in the
    four inherent family impls. The extension could derive the owner from `block` and `span` lines instead, but it could
    not tell which trait's argument `L` is in `ops::Key<L>` without parsing the head, and `gen_api.py` would need the
    same rule again.

## Implementation Notes

- **`docItem` takes a comment's lines.** Its first parameter is the result of `commentLines`, as `parameter-hover-docs`
  left it, so `typeParameterDoc` passes that instead of `docOf`'s text. `docTextOf` and `docItem` keep their interfaces.
  A new function `fromLine` writes the `From` line for a trait's function and for a type parameter's other declaration.
- **`impl_param_docs` skips a trait without the type parameter among its type arguments by the arguments' count,** not
  the trait's, so that a bound whose arguments an error left out describes nothing.
- **`item_labels` and `label_faults` read a table, `WORDING`,** for the words of each section's faults.
- **`test_api_docs.sh` uses `impl<T: Leads<E *>, E> Crate<T>`** for the impl that nothing else describes, as its small
  `lib/` has no `std::ops`, which `impl<T: ops::Float> T<3>` needs. The four impls of `std::math` cover that form.
- **The items state a rule that the texts of std did not have:** an element of the lists, the deque, the heap, the
  stable sorts, `OrderedSet`, `Arena::make_n` and the arena's `Builder` must not have size 0, since each divides by the
  size. Pending review.
- **User decisions, 2026-12-25:** the four impls of `std::math` get doc comments, and only the struct's item shows where
  a struct and a trait could both describe an impl's type parameter. That the section is also required on internal
  declarations, and optional in other projects, was told to the user and stays a plan choice.
- **Where an element lives (audit round 1).** The items of `List`, `SmallList` and `Heap` named some calls that move an
  element and left out others, as `swap_remove`. Invariant: an item that says when an element moves names the kinds of
  call, all of them. `Handle`'s item says that the handle, not the pool, holds no `T`.
- **The sweep of all std** read 1,595 `typeParameter` records under `lib/std`; every one has a text.
- **Not run here:** the full `make test` and `make test-checked`, which run once on the chain's tip.
