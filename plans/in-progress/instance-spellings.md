---
depends-on: [index-member-lookup]
---

# Instance Spellings — Implementation Plan

## Overview

The editor index spells an instance of a generic struct by the short names of its generic and its type arguments, as diagnostics do: `struct Box<struct P>`. When two modules each define a `struct P`, `Box<a::P>` and `Box<b::P>` get the same spelling. Their `alias` lines then merge two types, the typedef hover shows one spelling for both, and `cove query` can add the "does not apply" note when only the other type fails the bounds. Bounded-impl-completion recorded this as a known gap ([.agents/ssot/editor-index.md:73](.agents/ssot/editor-index.md#L73)). Two generics of one name have the same problem: `struct Wrap<int>` stands for both `a::Wrap<int>` and `b::Wrap<int>`.

The user decided (2026-12-23) to give a struct name its module in instance spellings only where two structs, unions or enums of the program share the name, and to keep today's short spelling everywhere else. This plan builds that:

- `describe_type` ([src/sema/types.cpp:937](src/sema/types.cpp#L937)) takes an optional predicate. With it, an instance's spelling gives its generic and the structs, unions and enums among its arguments their module path wherever the predicate says so: `struct Box<struct a::P>`, `struct a::Wrap<int>`.
- The index spells every type through `Indexer::described` ([src/sema/index.cpp:2137](src/sema/index.cpp#L2137)). It passes a predicate that asks whether another tag of the program has the same keyword and name. Record details, `member`, `static` and `alias` lines, and the container of an instance impl's functions all follow.
- A new `spelling` line gives each instance's spelling beside its spelling with every module path. `cove query` reads these lines. A subject's instance may write each module path in full or leave it out. A form that fits more than one instance is an error that names them.

Diagnostics, the extension, the hover and `gen_api.py` need no code change.

The base is index-member-lookup's tip, on `feature/bounded-impl-completion` (`a0441dfd`) plus that plan. Line numbers below are the base's before index-member-lookup; find the symbols by name where that plan moved them. **Budget**, by the formulas in Verification: `src/` at most **110 net code lines**, at most **140 added code lines** and at most **190 net lines in all**. The estimate is about +23 code lines in `src/sema/types.{h,cpp}`, +28 in `src/sema/index.cpp` and +50 in `src/sema/query.cpp`, about +101 in all. Tests and documents are outside the budget.

---

## Architecture Decisions

### One describer, with a parameter for the reader's spelling

`describe_type` keeps its job and gains a parameter: `WithModule`, a predicate over a struct, union or enum's symbol. Without it, every caller gets today's spelling, so diagnostics do not change. The index passes one, so every line the index writes uses the same spelling. This follows the `Spelling` parameter of `builtin_text` and `qualifiers_text` ([src/sema/types.cpp:116](src/sema/types.cpp#L116)): one describer, and a parameter that says how a reader spells the type (`Spelling::C` for the generated C, `Spelling::Cove` for messages).[^not-core]

### "The program" is what one index run loads

Two tags share a name when they have the same key: `struct P`, `union P` or `enum P`, keyword and name. A name is shared when two or more of the program's tags have its key. The program's tags are:

- every module-level struct, union and enum of every module the check loads, std's included;
- every C tag the type table holds, which the headers the program reads declare (`TypeTable::tags`, those with no Cove definition).

A project's check, its test build (`cove check --tests --index`, which adds the test files) and the check of a single file each spell by their own program. So one type can be spelled differently in the two builds of a project. Spelling and matching handle that; see the query decision below.[^program]

### The qualified spelling keeps the keyword and gives the full module path

A Cove struct, union or enum that the predicate takes is spelled `struct a::P`: the keyword, the module's name as its `module` line gives it (`geo`, `std::map`), `::`, and the name. A C tag has no module and keeps its spelling. Qualification applies inside an instance's spelling only: to the generic and to each tag in its arguments, through pointers, arrays, function types and nested instances. A struct that is not inside an instance keeps its short spelling, `struct P`, as the decision says.[^keyword]

| Program | Type | Index spelling |
|---|---|---|
| `struct P` in `a` and `b` | `Box<a::P>` | `struct Box<struct a::P>` |
| `struct Q` only in `b` | `Box<b::Q>` | `struct Box<struct Q>` |
| `struct Wrap<T>` in `a` and `b` | `a::Wrap<int>` | `struct a::Wrap<int>` |
| as above | `Box<Box<a::P>>` | `struct Box<struct Box<struct a::P>>` |
| as above | `a::P`, not in an instance | `struct P` |
| `struct Iter<E>` in `std::deque` and `std::map` | `map::Iter<int>` | `struct std::map::Iter<int>` |

### An instance impl's container comes from the same spelling

The `container` of a function's `top` line is today cut from `impl_function_spelling`, whose type name was fixed when the impl was collected ([src/sema/collect_impls.cpp:58](src/sema/collect_impls.cpp#L58)). A new `Indexer::impl_spelling` uses `described` for a type that has no declaration of its own (an instance, a built-in or a pointer type, `Symbol::type` set) and the symbol's name otherwise. So `impl box::Box<P>` in module `a` gives `struct Box<struct a::P>`, and `impl Area for Point` keeps `Point::Area`.

### `cove query` takes each module path in full or left out, and reports a form that fits several instances

The index writes one `spelling` line per instance of the program, not one over a type parameter: the instance's spelling and its spelling with every Cove tag's module path, the generic's included (`describe_type` with a predicate that takes every symbol). The second spelling is the instance's identity across both builds' indexes.[^builds]

`find_subjects` first passes the subject to a new `Querier::respelled`. Where the subject starts with an instance's spelling and `::`, `spelled_length` compares it with each line's full spelling. Each module path in the subject must either be written in full or be left out.[^matcher]

| Subject (instance part) | Full spellings in the index | Result |
|---|---|---|
| `struct Box<struct a::P>` | `struct box::Box<struct a::P>`, `struct box::Box<struct b::P>` | the first |
| `struct Box<struct P>` | the same two | error: names more than one type, `'struct Box<struct a::P>', 'struct Box<struct b::P>'` |
| `struct box::Box<struct P>` | the same two | the same error |
| `struct Box<struct b::Q>` | `struct box::Box<struct b::Q>` | it, though the index spells it `struct Box<struct Q>` |
| `struct Box<struct a::Q>` | the same | none: `no declaration named …` as today |
| `struct Box<struct Box<struct P>>` | `struct box::Box<struct box::Box<struct a::P>>` only | it |

On one match, the subject is replaced by the index's own spelling of the instance, from each build's line, and matched as today (`named`). Its notes therefore name the instance as the index spells it. On several matches, it is an error naming each instance as an index spells it, and the query fails, as for a subject that names nothing.

### Readers that change no code

- **The hover's and the API reference's impl lists** key on the typedef's place, not on its spelling ([editors/vscode/index.js:575](editors/vscode/index.js#L575), [tools/docs/gen_api.py:271](tools/docs/gen_api.py#L271)). Their lists were already right. What was wrong in the typedef hover is the type it shows, the `top` record's detail, which now comes from `described`.[^places]
- **The extension** shows details and containers as the index writes them, and skips the unknown `spelling` lines (`FIELDS`, [editors/vscode/index.js:636](editors/vscode/index.js#L636)). The partial-body match by container ([editors/vscode/index.js:117](editors/vscode/index.js#L117)) now tells two instance impls apart.
- **`gen_api.py`** reads places, signatures from the source, and a field's detail only where its source line has no `;`. It skips unknown line kinds ([tools/docs/gen_api.py:242](tools/docs/gen_api.py#L242)).

### The rules this changes, and every place that reads them

1. "The index spells a type as messages do." Every spelling the index writes goes through `describe_type`, at three places in `index.cpp`: `described` (13 callers: records, `member`, `static`, `macrocall`, `list` and `item` lines) and the two calls in `typedef_names` ([:1159](src/sema/index.cpp#L1159), [:1166](src/sema/index.cpp#L1166)). There is also one `impl_function_spelling` call in `declare` ([:1394](src/sema/index.cpp#L1394)). After this plan, `described` is the only spelling of a type in the index. `describe_type` appears there only inside `described` and in the full spelling of a `spelling` line, and `impl_function_spelling` does not appear at all. `grep -n "describe_type\|impl_function_spelling" src/sema/index.cpp` checks it.
2. "A query subject's instance matches an `alias` line's spelling literally." Its only reader is `find_subjects` through `named` ([src/sema/query.cpp:493](src/sema/query.cpp#L493), [:604](src/sema/query.cpp#L604)). The new `respelled` step comes first, and every subject goes through it.
3. "Two types can share an instance spelling." `named`'s doc comment ([src/sema/query.cpp:490](src/sema/query.cpp#L490)) explains its note by this rule. The code stays, since a typedef name can still be shared (`ABox` in two modules). The doc comment's clause about instance spellings goes.

The search: `grep -rn "describe_type\|impl_function_spelling" src/sema/index.cpp`, `grep -n "spelled\|alias" src/sema/query.cpp`, and `grep -n "alias\|detail\|container" editors/vscode/*.js tools/docs/gen_api.py`.

---

## Public API

`src/sema/types.h`:

```cpp
/** Which structs, unions and enums an instance's spelling gives with their module path, by their symbol (describe_type). */
using WithModule = std::function<bool(const Symbol &)>;

/**
 * How a type is shown in diagnostics: …as today…; with `with_module`, as the editor index shows it: an instance's
 * generic and each struct, union or enum in its arguments that a module declares and `with_module` takes get that
 * module's path, `struct Box<struct geo::P>`, `struct geo::Wrap<int>`.
 */
std::string describe_type(const SemType *type, const WithModule &with_module = {});
```

A new index line, tabs shown as `|`:

```text
spelling|<the instance's spelling>|<its spelling with every module path>
spelling|struct Box<struct a::P>|struct box::Box<struct a::P>
spelling|struct Box<struct Q>|struct box::Box<struct b::Q>
```

`cove query`'s new error, exit status as for `no declaration named`:

```text
cove: error: 'struct Box<struct P>' names more than one type: 'struct Box<struct a::P>', 'struct Box<struct b::P>'
```

---

## Internal Structure

**`src/sema/types.cpp`.** In the first anonymous namespace, before `describe_results` ([:124](src/sema/types.cpp#L124)), declare:

```cpp
std::string describe(const SemType *type, const WithModule &with_module, bool inside);
```

`describe_results` and `describe_function` take `(const SemType *type, const WithModule &with_module, bool inside)` and call `describe(…, with_module, inside)` where they called `describe_type`. Today's `describe_type` body becomes `describe` in a reopened `namespace { … }`. Each of its recursive calls passes `with_module, inside` on, and `case SemKind::Tag` returns `quals + tag_spelling(*type->tag, with_module, inside)`. `tag_spelling` goes just before `describe`:

```cpp
/**
 * A struct, union or enum as describe_type names it: as messages do, but with `with_module` an instance by its
 * generic's name and its arguments, and inside an instance's spelling one a module declares with that module's path
 * where `with_module` takes its symbol, `struct geo::P`.
 */
std::string tag_spelling(const TagInfo &tag, const WithModule &with_module, bool inside) {
    const Symbol *sym = tag.sym;
    bool instance = !tag.type_args.empty();

    if (!with_module || (!instance && !inside) || sym == nullptr || sym->module == nullptr) {
        return tag.name;
    }

    std::string path = with_module(*sym) ? sym->module->name + "::" : "";
    std::string name = std::string(tag_keyword(tag.kind)) + " " + path + sym->name;
    std::string args;

    for (const SemType *arg : tag.type_args) {
        args += (args.empty() ? "" : ", ") + describe(arg, with_module, true);
    }

    return instance ? name + "<" + args + ">" : name;
}
```

After the namespace:

```cpp
std::string describe_type(const SemType *type, const WithModule &with_module) {
    return describe(type, with_module, false);
}
```

An instance's `sym` is its generic's symbol ([src/sema/types.cpp:693](src/sema/types.cpp#L693)), which has a module. A C tag's `sym` is null or a C struct's symbol with no module (`Symbol::is_c_struct`), so it keeps `tag.name`. With no predicate given, every tag keeps `tag.name`, today's text.

**`src/sema/index.cpp`**, free functions in the anonymous namespace before `class Indexer`:

```cpp
/** A struct, union or enum's key among the program's tags: its keyword and its name, `struct P` (tag_keys). */
std::string tag_key(const Symbol &tag) {
    return std::string(tag_keyword(tag.tag_kind)) + " " + tag.name;
}

/**
 * The key of each of the program's structs, unions and enums, once per tag: every module's own, std's included
 * (tag_key), and each C tag of the headers it reads, whose name is its key (TypeTable::tags).
 */
std::multiset<std::string> tag_keys(Program &program) {
    std::multiset<std::string> keys;

    for (const auto &module : program.modules) {
        for (const auto &sym : module->scope.symbols | std::views::values) {
            if (sym->kind == SymbolKind::Tag && sym->module == module.get()) {
                keys.insert(tag_key(*sym));
            }
        }
    }

    for (const TagInfo &tag : program.types.tags()) {
        if (tag.def == nullptr && tag.type_args.empty()) {
            keys.insert(tag.name);
        }
    }

    return keys;
}
```

`Indexer`:

- The constructor ([:132](src/sema/index.cpp#L132)) adds `_tag_keys(tag_keys(program))`.
- A member `std::multiset<std::string> _tag_keys;` is declared right after `_out` ([:2177](src/sema/index.cpp#L2177)), so the initializer order matches. Its comment: "The key of each of the program's tags (tag_keys); one held twice is shared, and instance spellings give its tags their module (described)."
- `described` loses `static`, becomes `const`, and gets the doc comment below. `static_line`, its one static caller, loses `static` too.

```cpp
/**
 * How the index spells a type: as cove's messages do, but an instance's spelling gives its generic and each struct,
 * union or enum in its arguments the module path where another of the program's tags has its key (_tag_keys), as
 * `struct Box<struct geo::P>`; empty when the frontend does not know the type.
 */
std::string described(const SemType *type) const {
    auto shared = [this](const Symbol &tag) { return _tag_keys.count(tag_key(tag)) > 1; };

    return type == nullptr || type->kind == SemKind::Unknown ? "" : describe_type(type, shared);
}

/**
 * An impl as its functions' `top` lines name it: its type, `Point`, or for a type with no declaration of its own the
 * type as the index spells it (described), `float<3>` or `struct Box<struct geo::P>`, then `::` and its trait.
 */
std::string impl_spelling(const ImplInfo &impl) const {
    const Symbol &type = *impl.type;

    return (type.type != nullptr ? described(type.type) : type.name) + trait_part(impl);
}
```

In `declare` ([:1394–1395](src/sema/index.cpp#L1394)), the two lines that cut `impl` from `impl_function_spelling` become `std::string impl = sym->impl != nullptr ? impl_spelling(*sym->impl) : "";`.

In `typedef_names` ([:1157–1160](src/sema/index.cpp#L1157)):

```cpp
if (!tag.type_args.empty() && std::ranges::none_of(tag.type_args, holds_param)) {
    const SemType *type = types.tag_type(tag);
    names.emplace(type, impl_type_place(*tag.sym), described(type));
    _sorted.push_back("spelling\t" + described(type) + '\t' +
                      describe_type(type, [](const Symbol &) { return true; }) + '\n');
}
```

The family line ([:1166](src/sema/index.cpp#L1166)) uses `described(member)`.

**`src/sema/query.cpp`.** A free function in the anonymous namespace, before `class Querier`:

```cpp
/**
 * How much of `subject`, from its start, spells the type that `full` spells with every struct, union and enum's module
 * path (a `spelling` line), each path written in full or left out: `struct Box<struct P>` and
 * `struct box::Box<struct geo::P>` spell `struct box::Box<struct geo::P>`, `struct Box<struct ui::P>` does not;
 * npos where it spells another.
 */
size_t spelled_length(std::string_view subject, std::string_view full) {
    constexpr std::string_view WORD = "0123456789:ABCDEFGHIJKLMNOPQRSTUVWXYZ_abcdefghijklmnopqrstuvwxyz";
    size_t length = subject.size();

    while (!full.empty()) {
        std::string_view word = full.substr(0, std::max<size_t>(full.find_first_not_of(WORD), 1));
        size_t colons = word.rfind("::");
        size_t path = colons == std::string_view::npos ? 0 : colons + 2;

        if (path > 0 && subject.starts_with(word.substr(0, path))) {
            subject.remove_prefix(path);
        }

        if (!subject.starts_with(word.substr(path))) {
            return std::string_view::npos;
        }

        subject.remove_prefix(word.size() - path);
        full.remove_prefix(word.size());
    }

    return length - subject.size();
}
```

A word of `full` is a run of letters, digits, `_` and `:`, so `box::Box` is one word with the path `box::`. A whole path is taken or left out, never part of one. Every other character is compared alone.

`Index` ([:99](src/sema/query.cpp#L99)) gains `std::set<std::pair<std::string, std::string>> spellings;  // each instance's spelling and its spelling with every module path (spelling lines)`. `parse_index` adds `} else if (head == "spelling") { index.spellings.emplace(f[1], f[2]);`. `FIELDS` gains `{"spelling", 3}`, and its doc comment gains "a `spelling`'s three".

`Querier`, after `named`:

```cpp
/**
 * The subjects `subject` stands for: where it starts with an instance's spelling, each module path written in full or
 * left out (spelled_length), and `::`, it with that start as each index spells the instance (`spelling` lines), else
 * itself alone; false after reporting a start that spells more than one instance, each as an index spells it.
 */
bool respelled(const std::string &subject, std::set<std::string> &subjects) {
    std::map<std::string, std::string> instances;  // spelled with every module path -> as an index spells it
    size_t length = 0;

    for (const auto &[spelling, full] : _index.spellings) {
        size_t spelled = spelled_length(subject, full);

        if (spelled != std::string_view::npos && subject.compare(spelled, 2, "::") == 0) {
            instances.emplace(full, spelling);
            subjects.insert(spelling + subject.substr(spelled));
            length = spelled;
        }
    }

    if (instances.size() > 1) {
        std::string list;

        for (const std::string &spelling : instances | std::views::values) {
            list += (list.empty() ? "'" : ", '") + spelling + "'";
        }

        error_general("'" + subject.substr(0, length) + "' names more than one type: " + list);

        return false;
    }

    if (subjects.empty()) {
        subjects.insert(subject);
    }

    return true;
}
```

In `find_subjects` ([:586](src/sema/query.cpp#L586)), after the place branch and before the records loop:

```cpp
std::set<std::string> forms;  // the subject with its instance as each index spells it (respelled)

if (!respelled(subject, forms)) {
    return false;
}
```

The loop's test becomes `declaration && std::ranges::any_of(forms, [&](const std::string &each) { return each.ends_with(name(r)) && named(r, each); })`. Keep `declaration &&` first, because `named` adds notes. The C-declaration part and the final `no declaration named '<subject>'` error keep the subject as typed.

---

## Ordered Implementation Steps

1. **`src/sema/types.h`, `src/sema/types.cpp`:** add `WithModule` and the new `describe_type` signature and doc comment (Public API). Add `describe`, `tag_spelling` and the two changed helpers (Internal Structure). Check: `make PROFILE=release` builds, and `make test ONLY='errors/* diagnostics/*'` passes unchanged, since no message changes.
2. **`src/sema/index.cpp`:**
    - Add `tag_key` and `tag_keys`, `_tag_keys` and the constructor change.
    - Make `described` const with its new doc comment and body, and drop `static` from `static_line`.
    - Add `impl_spelling` after `trait_part` and change `declare`.
    - Change `typedef_names` as Internal Structure shows. Its doc comment adds: "and keeps a `spelling` line for each such instance: its spelling and its spelling with every module path, which `cove query` reads".
    - In the doc comment of `members()` ([:134](src/sema/index.cpp#L134)), add `spelling` to the list of sorted line kinds.
    - Check: `grep -n "describe_type\|impl_function_spelling" src/sema/index.cpp` lists exactly two `describe_type` lines, in `described` and in `typedef_names`.
3. **`src/sema/query.cpp`:**
    - Add `spelled_length`, `Index::spellings`, the parse branch, the `FIELDS` entry and its doc comment, `respelled`, and the `find_subjects` change.
    - In `named`'s doc comment ([:486–492](src/sema/query.cpp#L486)), delete ", also where another type spelled alike, an instance's own spelling over two modules' structs of one name, has an impl that applies".
    - In `find_subjects`'s doc comment, add: "a subject's instance with each module path written in full or left out (respelled)".
    - Check: `make PROFILE=release` and `make lint`.
4. **Tests:**
    - `tests/project/test_index.sh`: a `spellings` block after the `samename` block that index-member-lookup adds (before "A typed discard"). It writes the project of Expected Behaviour, runs `"$COVE" check --index` in it, and checks present lines with `grep -qxF` and absent text with `[[ $out != *"…"* ]]`, as the `bounded` block does.
    - `tests/project/test_query.sh`: replace the `twop` block and its comment ([:838–856](tests/project/test_query.sh#L838)) with a `spell` block. It writes the same project and checks each query of Expected Behaviour with `prints` and `fails`. Its comment says that an instance's spelling gives a struct its module where two of the program share its name, and that a subject may write each module path in full or leave it out.
    - Run the targeted tests of Verification. Where an existing expectation changes only because a name it spells is shared in its program (such as a std test program that imports two modules with an `Iter`), update the expected text. List each such change in the plan's Implementation Notes. Any other change is a bug.
5. **Documents:** as Documentation Impact lists. Then `make PROFILE=release api-docs`, and check `git status docs/api` (Verification step 5).
6. **Checks:** Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/sema/query.cpp` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_query.sh` |
| Modify | `docs/build/editor-index.md` |
| Modify | `docs/build/queries.md` |
| Modify | `docs/editors/checking-and-navigation.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md` |
| Modify | `.agents/ssot/agent-queries.md` |
| Modify | `.agents/ssot/README.md` |
| Modify, only if `make api-docs` changes them | `docs/api/**` |

---

## Expected Behaviour

The project `spell`, `[project]\nname = "spell"\n`, has four files. These are the files the current build was checked against: `cove check` reports nothing. Line numbers matter.

`source/box.cove`:

```cove
import std::ops;

struct Box<T> {
    T value;
}

impl<T: ops::Ord> Box<T> {
    int least() const {
        return 3;
    }
}
```

`source/a.cove`:

```cove
import box;
import std::ops;

struct P {
    int x;
}

impl ops::Ord for P {
    int compare(const P *other) const {
        return self.x - other.x;
    }
}

struct Wrap<T> {
    T w;
}

impl<T> Wrap<T> {
    static int make() {
        return 1;
    }
}

typedef box::Box<P> ABox;

impl box::Box<P> {
    int first() const {
        return self.value.x;
    }
}
```

`source/b.cove`:

```cove
import box;

struct P {
    int x;
}

struct Q {
    int y;
}

struct Wrap<T> {
    T w;
}

impl<T> Wrap<T> {
    static int make() {
        return 2;
    }
}

typedef box::Box<P> BBox;
typedef box::Box<Q> QBox;
```

`source/main.cove`:

```cove
import a;
import b;
import box;

int main() {
    a::Wrap<int> x = {};
    b::Wrap<int> y = {};
    box::Box<box::Box<a::P>> n = {};

    return x.w + y.w + n.value.value.x;
}
```

The grid has one column per kind of spelling: K1 an argument whose name is shared (`Box<a::P>`), K2 an argument whose name is not (`Box<b::Q>`), K3 a generic whose name is shared (`a::Wrap<int>`), K4 a nested instance (`Box<Box<a::P>>`), K5 a struct outside any instance (`a::P`). Each row is one way of reaching a spelling; every cell can be tested automatically except the last row's.

| Way of reaching | K1 | K2 | K3 | K4 | K5 |
|---|---|---|---|---|---|
| record detail (`top`, `decl`, `use`) | `ABox` at a.cove 24:21: `struct Box<struct a::P>` | `QBox` at b.cove 22:21: `struct Box<struct Q>` | `x` at main 6:18: `struct a::Wrap<int>`; `y` at 7:18: `struct b::Wrap<int>` | `n` at main 8:30: `struct Box<struct Box<struct a::P>>`; `value` at 10:26: `struct Box<struct a::P>` | `value` at main 10:32: `struct P`; `compare` at a.cove 9:9: `int (const struct P *, const struct P *)` (unchanged) |
| `top` container | `first` at a.cove 27:9: `struct Box<struct a::P>` | none | `make` at a.cove 19:16: `Wrap` (unchanged) | none | `compare`: `P::Ord` (unchanged) |
| `member` type | `first` (a.cove 27:9): `int (const struct Box<struct a::P> *)` | none | none | none | none |
| `alias` spelling | `struct Box<struct a::P>` ending `1`, `struct Box<struct b::P>` ending `0` | `struct Box<struct Q>` ending `0` | `struct a::Wrap<int>`, `struct b::Wrap<int>` | `struct Box<struct Box<struct a::P>>` ending `0` | none |
| `spelling` line | `struct Box<struct a::P>\|struct box::Box<struct a::P>` | `struct Box<struct Q>\|struct box::Box<struct b::Q>` | `struct a::Wrap<int>\|struct a::Wrap<int>` | `struct Box<struct Box<struct a::P>>\|struct box::Box<struct box::Box<struct a::P>>` | none |
| query, as the index spells it | `def 'struct Box<struct a::P>::least'`: the answer, no note | `def 'struct Box<struct Q>::least'`: the answer and the note | `def 'struct a::Wrap<int>::make'`: a.cove's `make` only | `def 'struct Box<struct Box<struct a::P>>::least'`: the answer and the note | none |
| query, every path left out | `def 'struct Box<struct P>::least'`: the error naming `a::P`'s and `b::P`'s instances | as the row above | `def 'struct Wrap<int>::make'`: the error naming `struct a::Wrap<int>` and `struct b::Wrap<int>` | `def 'struct Box<struct Box<struct P>>::least'`: as the row above | none |
| query, every path written | `def 'struct box::Box<struct a::P>::least'`: as the index's spelling | `def 'struct box::Box<struct b::Q>::least'`: as the index's spelling | as the index's spelling (same text) | `def 'struct box::Box<struct box::Box<struct a::P>>::least'`: as the index's spelling | none |
| query, some paths, or a wrong one | `def 'struct box::Box<struct P>::least'`: the error | `def 'struct Box<struct b::Q>::least'`: as the index's spelling; `def 'struct Box<struct a::Q>::least'`: `no declaration named` | `def 'struct c::Wrap<int>::make'`: `no declaration named` | none | none |
| typedef hover in VS Code (manual) | `ABox` shows `struct Box<struct a::P>`; "Impls in scope:" unchanged | `QBox` shows `struct Box<struct Q>` | none | none | none |

In the index's form, tabs as `|`:

- Present:
    - `top|source/a.cove|24|21|4|type|source/a.cove|24|21|struct Box<struct a::P>||`
    - `top|source/b.cove|21|21|4|type|source/b.cove|21|21|struct Box<struct b::P>||`
    - `top|source/b.cove|22|21|4|type|source/b.cove|22|21|struct Box<struct Q>||`
    - `top|source/a.cove|27|9|5|method|source/a.cove|27|9|int (const struct Box<struct a::P> *)||struct Box<struct a::P>`
    - `top|source/a.cove|9|9|7|method|source/a.cove|9|9|int (const struct P *, const struct P *)||P::Ord`
    - `decl|source/main.cove|6|18|1|variable|source/main.cove|6|18|struct a::Wrap<int>||`
    - `decl|source/main.cove|7|18|1|variable|source/main.cove|7|18|struct b::Wrap<int>||`
    - `decl|source/main.cove|8|30|1|variable|source/main.cove|8|30|struct Box<struct Box<struct a::P>>||`
    - `use|source/main.cove|10|26|5|property|source/box.cove|4|7|struct Box<struct a::P>|read|`
    - `use|source/main.cove|10|32|5|property|source/box.cove|4|7|struct P|read|`
    - `alias|source/box.cove|8|9|source/box.cove|3|8|struct Box<struct a::P>|1`
    - `alias|source/box.cove|8|9|source/box.cove|3|8|struct Box<struct b::P>|0`
    - `alias|source/box.cove|8|9|source/box.cove|3|8|struct Box<struct Q>|0`
    - `alias|source/box.cove|8|9|source/box.cove|3|8|struct Box<struct Box<struct a::P>>|0`
    - `alias|source/a.cove|27|9|source/box.cove|3|8|struct Box<struct a::P>|1`
    - `alias|source/a.cove|19|16|source/a.cove|14|8|struct a::Wrap<int>|1`
    - `alias|source/b.cove|16|16|source/b.cove|11|8|struct b::Wrap<int>|1`
    - `spelling|struct Box<struct a::P>|struct box::Box<struct a::P>`
    - `spelling|struct Box<struct b::P>|struct box::Box<struct b::P>`
    - `spelling|struct Box<struct Q>|struct box::Box<struct b::Q>`
    - `spelling|struct a::Wrap<int>|struct a::Wrap<int>`
    - `spelling|struct b::Wrap<int>|struct b::Wrap<int>`
    - `spelling|struct Box<struct Box<struct a::P>>|struct box::Box<struct box::Box<struct a::P>>`
    - a `member` line for `first` whose fields 3 to 8 are `first|method|source/a.cove|27|9|int (const struct Box<struct a::P> *)` (its number and later fields aside; match with `grep -qP`)
- Absent (anywhere in the output): `struct Box<struct P>`, `struct Wrap<int>`, `struct Box<struct Box<struct P>>`, `spelling|struct Box<T>`.

`cove query`, run in the project (each answer as `prints` compares it, each error as `fails` finds it):

- `def 'struct Box<struct a::P>::least'` and `def 'struct box::Box<struct a::P>::least'`: `source/box.cove:8:9: method Box::least: int least() const`, with no note.
- `def 'struct Box<struct b::P>::least'` and `def 'struct box::Box<struct b::P>::least'`: that line, then `note: source/box.cove:8:9: 'struct Box<struct b::P>::least' names it through a type its impl does not apply to, whose arguments do not satisfy the impl's bounds; a call through that type reports them (spec 8.7)`.
- `def 'struct Box<struct P>::least'` and `def 'struct box::Box<struct P>::least'`: fail with `cove: error: 'struct Box<struct P>' names more than one type: 'struct Box<struct a::P>', 'struct Box<struct b::P>'` (the second with `'struct box::Box<struct P>'` before `names`).
- `def 'struct Box<struct Q>::least'`, `def 'struct Box<struct b::Q>::least'` and `def 'struct box::Box<struct b::Q>::least'`: the `least` line, then the note naming `'struct Box<struct Q>::least'`.
- `def 'struct Box<struct a::Q>::least'`: fails with `no declaration named 'struct Box<struct a::Q>::least'`.
- `def 'struct Box<struct Box<struct P>>::least'`: the `least` line, then the note naming `'struct Box<struct Box<struct a::P>>::least'`.
- `def 'struct a::Wrap<int>::make'`: only `source/a.cove:19:16: function Wrap::make: static int make()`.
- `def 'struct Wrap<int>::make'`: fails with `'struct Wrap<int>' names more than one type: 'struct a::Wrap<int>', 'struct b::Wrap<int>'`.
- `def 'struct c::Wrap<int>::make'`: fails with `no declaration named`.
- `def 'struct Box<struct a::P>::first'` and `def first`: `source/a.cove:27:9: method struct Box<struct a::P>::first: int first() const`.
- `def 'struct Box<struct P>::first'`: fails with the `names more than one type` error. The rule holds even though only one of the two instances has `first`.
- `def ABox::least`: `source/box.cove:8:9: method Box::least: int least() const`, as today.

Diagnostics do not change. `make test ONLY='errors/* diagnostics/*'` passes with the expected files as they are.

---

## Verification

1. **Size**, with `B` the commit this plan starts from (index-member-lookup's tip):
    - net code lines in `src`: `git diff -U0 $B -- src | grep '^[+-][^+-]' | grep -v '^[+-]\s*$' | grep -v '^[+-]\s*//' | grep -v '^[+-]\s*/\?\*' | awk '/^\+/{a++} /^-/{r++} END{print a-r}'` gives at most 110;
    - added code lines in `src`: the same pipeline with `grep '^+[^+]'` as the first grep and `wc -l` in place of `awk` gives at most 140;
    - net lines in all: `git diff --numstat $B -- src | awk '{n+=$1-$2} END{print n}'` gives at most 190.
2. **One spelling, one place:** `grep -n "describe_type" src/sema/index.cpp` gives two lines, in `described` and in `typedef_names`. `grep -n "impl_function_spelling" src/sema/index.cpp` gives none.
3. **Build:** `make PROFILE=release` and `make lint`.
4. **Targeted tests:** `make test ONLY='project/test_index project/test_query project/test_vscode project/test_impl_grid project/test_typedef_statics api-docs site errors/* diagnostics/*'`. tests/CLAUDE.md requires `test_vscode.sh` for any change to what `--index` writes.
5. **API reference:** `make PROFILE=release api-docs`, then `git status --short docs/api`. Expect no change. A changed line must be a type spelled with a module path where two std modules share the name. Keep such changes and list them in Implementation Notes; anything else is a bug.
6. **Cost:** time `build/release/cove check --index >/dev/null` in `tests/std`, three runs on the base build and three on the new one. The new median is within 5% of the base's.[^cost]
7. **Manual:** with `make vscode`'s `build/cove.vsix` installed, open the `spell` project and hover `ABox` in `a.cove`. Its type reads `struct Box<struct a::P>`.
8. **Full run:** the coordinator runs the full suite.

---

## Documentation Impact

- **`docs/build/editor-index.md`:**
    - After the access table that follows the field table (lines 30–38), add a paragraph: "The index spells a type as cove's messages do, `struct Point`, `int (int)`, `struct Pair<int>`, with one difference. In an instance's spelling, the generic and each struct, union or enum among its arguments that a module declares get that module's path, as its `module` line names it, where another struct, union or enum of the program has the same keyword and name: a module's, std's included, or a C tag of the headers the program reads. With `struct P` in modules `a` and `b`, `Box<a::P>` is `struct Box<struct a::P>`; a `struct Q` no other module has keeps `struct Box<struct Q>`; with `struct Wrap<T>` in both, `a::Wrap<int>` is `struct a::Wrap<int>`. A struct outside an instance keeps its short spelling, `struct P`, and diagnostics keep the short spelling everywhere. The program is the one the check loads, so the test build's index (`--tests`) and a single file's can spell a type otherwise than the project's check."
    - Line 26 (`detail`), line 28 (`container`) and line 121 (`member type`): "as cove's messages spell it" becomes "as the index spells types (after the access table)".
    - Line 86: add `spelling` to the sorted kinds, between `span` and `static`.
    - Line 188 (`alias`): delete "a spelling that instances over two modules' structs of one name share gets each one's lines, and". In the same paragraph, "Each instance of a generic struct adds its own spelling, `struct Pair<int>`," becomes "Each instance of a generic struct adds its own spelling, as the index spells it, `struct Pair<int>`,".
    - After the `alias` example and the `unreached` paragraph, add: "A `spelling` line, three fields, gives each instance of a generic struct that has an `alias` spelling: `spelling`, the instance as the index spells it, and the instance with every module path, the generic's included, which `cove query` reads to take a subject's instance with each module path written in full or left out ([Queries](queries.md)): `spelling|struct Box<struct a::P>|struct box::Box<struct a::P>`."
- **`docs/build/queries.md`:**
    - Line 18, after "`struct Pair<int>`,": "each struct, union or enum in it with its module path written in full, `struct box::Box<struct geo::P>`, or left out, `struct Box<struct P>`, where only one instance of the program is spelled so; one that more than one instance fits is an error naming each as the index spells it: `cove: error: 'struct Box<struct P>' names more than one type: 'struct Box<struct geo::P>', 'struct Box<struct ui::P>'`,".
    - Line 26 (`def`): "an impl's container being the type it is on as cove's messages spell it" becomes "…as the index spells it ([Editor index](editor-index.md#the-editor-index))".
- **`docs/editors/checking-and-navigation.md`** line 27 (Hover): "its type, as cove's messages spell it" becomes "its type, as the index spells it, an instance's structs with their module where two of the program share a name ([Editor index](../build/editor-index.md#the-editor-index))".
- **`ARCHITECTURE.md`:**
    - The stage 4 sentence on `describe_type` and `Spelling::Cove`: add "`describe_type` takes a `WithModule` too, which only the index passes, so an instance's spelling gives its generic and its arguments' structs, unions and enums the module path the predicate asks for (`tag_spelling`)".
    - The index paragraph: "`Indexer::described`, the index's one spelling of a type, asks for a module path where two of the program's tags share a key (`tag_keys`, `Indexer::_tag_keys`); a function's `top` line takes its container from `impl_spelling`; `typedef_names` keeps a `spelling` line per instance, its spelling with every module path beside it".
    - The query paragraph: add `spelling` lines to the lines it reads, and "`find_subjects` takes a subject's instance with each module path in full or left out (`respelled`, `spelled_length`), an error where it fits more than one instance".
- **`.agents/ssot/editor-index.md`:**
    - Under `## Decisions`, add: "Instance spellings (user decision, 2026-12-23): the index qualifies a struct name with its module in an instance's spelling only where two structs of the program share the name, and keeps the short spelling everywhere else; not always (noise in every answer), and not the gap kept (against the accuracy rule)."
    - A new section `## Plan choices of instance-spellings`, before `## Known gaps`: "Not the user's; open to change (`plans/implemented/instance-spellings.md`, 2026-12-23): the program is what one index run loads, its modules' structs, unions and enums and the C tags its headers declare, keyed by keyword and name; the qualified form `struct a::P`, keyword kept and the module's full path, for the generic and every tag inside an instance's spelling, through pointers and nested instances, never outside one; one predicate on `describe_type`, which only the index passes, so diagnostics keep the short spelling; an instance impl's `container` from the same spelling (`impl_spelling`); a `spelling` line per instance with its spelling with every module path, which `cove query` reads."
    - In `## Known gaps`, replace the line on instance spellings (line 73) with: "Two C tags of one kind and name that the program reads as distinct tags (spec 2.4) have no module to tell them apart, so instances over them share a spelling and a `spelling` line (plan `instance-spellings`, 2026-12-23); such instances also share their C name (spec 8.5), so the generated C defines one struct for both."
- **`.agents/ssot/agent-queries.md`**, under `## Plan choices`: "Plan choices of instance-spellings (`plans/implemented/instance-spellings.md`, 2026-12-23): a subject's instance may write each module path in full or leave it out, a whole path or none; the instances it fits are told apart by their spelling with every module path, the `spelling` lines', so both builds' indexes agree; one fitting is taken in each index's spelling, several are an error naming each as an index spells it, also when only one has the named function."
- **`.agents/ssot/README.md`**, the Editor index line: add "; an instance's spelling gives a struct its module where two of the program share its name (2026-12-23)".
- No spec, tour, rationale, README, `docs/from-c.md` or `lib/` change: the spec does not say how tools spell types, and spec 2.1's `geo::P` already names a module's type.

---

## Potential Challenges

- **Initializer order.** `_tag_keys` must be declared after `_out`, or clang's `-Wreorder` fires under `-Werror`.
- **`std::function` on hot paths.** Every existing `describe_type` call now builds an empty `WithModule` for its default argument. That needs no allocation, and `tag_spelling` returns at once when it is empty. Verification step 6 times the index, which takes the new path.
- **The `[name, sym]` binding.** Iterate `module->scope.symbols | std::views::values` as Internal Structure does, so no binding is left unused.
- **Expected texts in other tests.** A test program that imports two std modules defining one name, such as `std::deque` and `std::map` (each with `Iter`), now spells their instances with module paths. Update only those texts (step 4).
- **A subject with `::` inside an instance.** `spelled_length` matches the instance part against each full spelling and then requires `::`, so `struct Box<struct a::P>::Ord::compare` still reaches the trait part. Do not split the subject at its first `::`.

---

## Critical Files

- [src/sema/types.cpp:116–149](src/sema/types.cpp#L116) (`builtin_text`, `describe_results`, `describe_function`) and [:937–982](src/sema/types.cpp#L937) (`describe_type`): the describer and its `Spelling` precedent.
- [src/sema/types.cpp:680–697](src/sema/types.cpp#L680) (`instance_tag`): how an instance's message spelling is built, which `tag_spelling` rebuilds.
- [src/sema/index.cpp:1057–1172](src/sema/index.cpp#L1057) (`alias_lines`, `static_line`, `typedef_names`), [:1382–1399](src/sema/index.cpp#L1382) (`declare`) and [:2137](src/sema/index.cpp#L2137) (`described`).
- [src/sema/collect_impls.cpp:45–70](src/sema/collect_impls.cpp#L45) (`type_symbol`): `Symbol::type` set for an instance, built-in or pointer impl type.
- [src/sema/query.cpp:37–48](src/sema/query.cpp#L37) (`FIELDS`), [:99–125](src/sema/query.cpp#L99) (`Index`), [:180–240](src/sema/query.cpp#L180) (`parse_index`), [:486–520](src/sema/query.cpp#L486) (`named`, `aliased`) and [:586–630](src/sema/query.cpp#L586) (`find_subjects`).
- [src/main.cpp:1500–1545](src/main.cpp#L1500): the query concatenates both builds' indexes.
- [tests/project/test_query.sh:838–856](tests/project/test_query.sh#L838) (`twop`, replaced) and test_index.sh's `bounded` block, the shape of the new `spellings` block.

---

## Non-Goals

- **Diagnostics.** Messages keep the short spelling, so `cannot convert 'struct P' to 'struct P'` stays as it is, for plain structs and instances alike. Telling the two apart in a message is a separate decision; see the report's questions.
- **Structs outside an instance in the index.** Hovering `a::P p` still shows `struct P`, as the user's decision limits qualification to instance spellings.
- **An instance as a whole subject.** `impls 'struct Box<struct a::P>'` still names no declaration, as for any type (agent-queries known gap).
- **Part of a module path in a subject.** `struct Box<struct map::Iter<int>>` does not match `std::map`'s `Iter`. The path is written in full or left out.
- **Two C tags of one name.** They keep one spelling. The ssot records this as the remaining known gap.

---

## Notes

[^not-core]: Changing the instance tag's stored name (`TypeTable::instance_tag`) at creation was rejected for three reasons. First, the stored name is what every diagnostic prints, and the user's decision covers instance spellings in the index's answers. Second, whether a name is shared needs every tag of the program, while instances are made during collection and checking, and C tags are registered while headers are read. Third, the index alone needs both the qualified spelling and the spelling with every path. A second describer in `index.cpp` was rejected because it would copy `describe_type`'s switch over every kind of type, a second copy of one rule.

[^program]: The index already prints the whole program at once (docs/build/editor-index.md: "Every module the check loads is in it, std's included"), and a type number or a typedef's place means something only within one index. So "shared" is decided per index run. C tags count, so that `Box<struct P>` over a header's `P` and `Box<a::P>` over a Cove `P` get different spellings. A C tag that no header the program reads declares cannot be an argument of any of its instances. C tags are counted by `tag.def == nullptr`, since a Cove tag's `TagInfo` keeps its definition.

[^keyword]: Cove's messages spell a struct with its keyword (`struct P`). A diagnostic already spells a module's struct `'struct zz::Nope'` ([tests/diagnostics/type_parameter_defaults_lowering/expected.txt:25](tests/diagnostics/type_parameter_defaults_lowering/expected.txt#L25)). So `struct Box<struct a::P>` keeps the keyword the short form has and adds the path the way Cove code writes it (spec 2.1). The brief's example `struct Box<geo::P>` would mix `struct Box<geo::P, struct Q>` in one spelling. The full module path (`std::map`), not the last segment, is the only one that is unique in the program. The generic counts as a struct name too: `std::deque`, `std::map` and `std::ordered` each define `struct Iter<E>`, whose instances all spell `struct Iter<…>` today.

[^builds]: `cove query` runs the program's check and the test build's, and concatenates their indexes before parsing them (`src/main.cpp:1542`). A test file can declare a struct with a program module's name, so the two indexes can spell one instance differently, as `struct Box<struct P>` and `struct Box<struct a::P>`. Counting candidates by the index's own spelling would then report one type as ambiguous. The spelling with every module path does not depend on the build, so `respelled` counts distinct values of it. It then matches the subject in each build's spelling, since records keep the first build's container and `alias` lines come from both.

[^matcher]: Listing fixed forms per instance (the index's spelling, the short one and the one with every path) was considered. It is about as much code, and it rejects natural mixed forms such as `struct Box<struct b::Q>`, where the generic is short and the argument is qualified. A user or agent writes that form from `import b` and `b::Q` in code. Matching the subject against the spelling with every path, with each path optional, accepts every form that names the instance and nothing else. A wrong module (`a::Q`) or a partial path fails the comparison.

[^places]: Checked on the current build with the two-module project of test_query.sh. `ABox` and `BBox` have their own `alias` lines, at their own places, ending `1` and `0`. The hover reads `aliases.get(placeKey(<typedef's place>))`, and `gen_api.py` reads `aliases[<impl place>]` as a list of typedef places. The lines at the generic's place, which hold every instance's spelling, are read only by `cove query`, through the spelling.

[^cost]: The index already describes every type it writes. The change adds, for each instance it describes, rebuilding the spelling from the generic and the arguments instead of reading the stored name, plus one `multiset::count` per tag inside an instance. It also adds one `spelling` line per instance tag, a few hundred in a program that imports much of std. A query adds one `spelled_length` per `spelling` line, which usually stops at the first word, since most subjects do not start with `struct`.

**User decisions (2026-12-23), after drafting:** the user accepted all six questions as recommended ("we'll deal with each case when it becomes a problem"): diagnostics keep the short spelling; structs outside an instance stay short in the index; the qualified form is `struct Box<struct a::P>`, with the full module path and the generic qualified when its name is shared; a short form that fits several instances is an error even when only one has the function; two C tags of one name stay a known gap; partial module paths are not accepted.
