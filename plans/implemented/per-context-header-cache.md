# Per-Context Header Cache — Implementation Plan

## Overview

`cove-c-headers.cache` holds what libclang read for every module C file of a run, and it is read all or nothing. One key covers the whole program (`HeaderReader::cache_key`, [src/sema/c_headers.cpp:2308](src/sema/c_headers.cpp#L2308)): libclang's version, the cove executable, libclang's flags and the header list of every module C file. On a hit, `load_cache` ([:2344](src/sema/c_headers.cpp#L2344)) digests every listed file, and `read_entries` ([:2391](src/sema/c_headers.cpp#L2391)) rebuilds every C type, tag and name through `std::istream`. On a miss, every module C file is parsed again. The one cache of libclang's answers that remains since clang-only, `cove-c-macros.cache` (`ANSWERS_FILE`, [:44](src/sema/c_headers.cpp#L44)), is keyed on the digest of the whole header cache file (`Program::c_headers_digest`), so every answer is asked again with any miss.

This plan makes the cache cheaper to load and finer to miss, in three parts, all in [src/sema/c_headers.cpp](src/sema/c_headers.cpp) plus two doc comments in [src/sema/c_headers.h](src/sema/c_headers.h) and [src/program.h](src/program.h):

1. **A faster reader.** The cache files are read by a small word reader (`Words`) with `std::from_chars`, in place of `std::istream`'s `>>`. The line format stays as it is.
2. **A section per module C file.** The file keeps one global part: the key without the header lists, and the predefined macros. After it comes one section per distinct module C file. A *context* is that C file: the in-memory C file libclang reads for a module, with the headers of every module it imports and then its own. Each section lists its own files with their digests, and its own tags, types, members and names. `read_exports` reads each context from its section when that section still holds, else parses it, in module order.
3. **Answers per C file.** Each context's record gets a digest of the global key, its key and its files (`ContextRecord::digest`). The answers cache keeps each answer under it, so a changed C file asks only its own questions again. This part is required once part 2 lands: the global key no longer changes when a header's text changes, so answers keyed on it alone would go stale.[^answers]

No language behaviour changes, so the spec is untouched. A run that reads some C files from the cache and parses the others gives exactly what a run that parses all of them gives.[^exact]

**Budget (hard): `src/` grows by at most 150 code lines and at most 235 lines in all** (insertions minus deletions, counted by the formula in `## Verification`; code lines are lines that are neither blank nor comments, lines holding only a brace included). The estimate is about 130 code lines and 205 in all, nearly all in `c_headers.cpp`: the reader and its word helpers about 53; `MetTag`, `ContextRecord`, `tag_key`, the members and declarations about 33; `register_tag` and the changes to `tag_of`, `collect_fields`, `parse`, `record`, `read_macros` and `assert_file` about 31; `load_context`, `current_digest`, `context_digest` and `read_exports` about 44; the answers about 5; minus about 36 that go (`cache_key`'s context loop, the `usr`, `place`, `cdef`, `context`, `pmacro`, `underlying` and `too_large` branches and lines, the three `TAG_*` constants). Tests and documents are extra.[^budget]

---

## Background: measured costs

Measured on 2026-12-04 on main at f9626f57 (clang-only merged; libclang 20, WSL2), with a release build of that commit made in the worktree with symbols for the profiles.[^binary] Medians of 3 to 10 runs after a warm-up run, timed with a monotonic clock. Each project is copied into a scratch directory with `XDG_CACHE_HOME` pointed there. `## Addendum: Measurements` has the projects, the commands and the profiles.

| Program | Contexts, cache, answers | Warm | Header cache deleted | Answers cache deleted | Cold | One change |
|---|---|---|---|---|---|---|
| a copy of `tests/std`, `cove check --tests --index` | 31, 4.70 MB, 16 | 192 ms | 868 ms | 308 ms | 990 ms | `import c "iso646.h";` in `arena_only.cove`: 983 ms; `import std::io;` in `types_test.cove`: 954 ms |
| `q`: one module importing `std::io`, `std::string`, `std::vec`, `std::libc` and a one-line `own.h`, `cove check --index` | 12, 1.35 MB, 8 | 66 ms | 297 ms | 116 ms | 334 ms | a comment in `own.h`: 351 ms (`cove build`: 72 ms warm, 441 ms, 429 ms cold) |
| GTK 3: `main` imports `gtk/gtk.h` and a module `other`, `cove check --index` | 1, 7.48 MB, 0 | 158 ms | 1,754 ms | — | 1,811 ms | `import c "stdint.h";` in `other`: 1,708 ms |

What the numbers say:

- **The load is a large part of a warm run.** Loading the cache is 27.5 % of a warm std check's samples (42 ms of CPU) and 61 % of the GTK one's (65 ms). Most of it is `std::istream` extraction: `operator>>`, `num_get`, `getline` and building `istringstream`s, 18 % of std's samples and 36 % of GTK's. Reading and digesting the listed files is 2.6 % (std) and 6 % (GTK). Tokenizing the std cache file alone takes 36.6 ms with `std::istream` and 5.3 ms with `std::string_view` and `std::from_chars`; GTK's, 51 ms and 8.1 ms.
- **A miss costs a cold run.** Every change in the table costs as much as deleting both caches: every C file is parsed again (std: 676 ms, 31 C files), and every answer is asked again (std: 116 ms, `q`: 50 ms). The whole-program key misses at any edit of any of the files the parses read (82 in std's tests, 772 in GTK's), including the unsaved text an editor's check-as-you-type gives a header; at any change of a module's header list, which an `import c` line and any Cove `import` of a module with headers make, and at a new module or test file with headers; and at a change of flags, cove or libclang. Edits below a file's import section never miss.
- **A miss per C file helps where the change reaches few C files.** A module's C file holds the headers of every module it imports, so `main`'s holds every header of the program, and any header edit or new `import c` reaches it. The gain is the other C files: std's tests are 31 separate test roots, and `q`'s `std` modules are 11 of its 12. In the GTK program, `main`'s C file is the GTK one, so that miss stays as costly as today.[^main-context]

Expected after this plan: warm std about 165 ms and warm GTK about 125 ms; one change about 0.35 s in std's tests and about 0.2 s in `q` (`## Verification` has the targets and their basis).

---

## Architecture Decisions

### One cache file with a section per module C file, read in module order

The file keeps its name and place (`<c_dir>/cove-c-headers.cache`) and its first line, a digest of the rest. The second line is the cache's key, now without the header lists. After it come the predefined macros (`pmacro` lines), then one section per context: `context <digest of its key> <size in bytes>` followed by its bytes. `load_cache` checks the first two lines and finds where each section is, without reading any. `read_exports` ([:2117](src/sema/c_headers.cpp#L2117)) then reads each new context from its section, when the section is there and every file it lists still has the digest it had (`load_context`), and otherwise parses it as today.[^order]

This follows two precedents. The existing cache ([plans/implemented/c-header-cache.md](plans/implemented/c-header-cache.md)) supplies the format, the first-line digest and the per-file digests taken from the text libclang read. The object records of incremental builds (`object_is_stale` with `input_digest`, [src/backend/cc.cpp:229](src/backend/cc.cpp#L229)) supply the idea of checking each unit on its own inputs. What is new is a section's own file list and its own tag table, which the next decision explains.

| Change between two runs | Global key | Sections read again |
|---|---|---|
| none, or only `.cove` code below the import sections | same | none, and nothing is written |
| a header edited that only some C files read | same | those C files, `main`'s among them |
| `import c` added to a module, or a Cove `import` that brings headers | same | that module's and its importers' C files, whose keys change |
| `--c-visibility transitive` | same | the source root's modules' C files, whose keys lose their leading empty line; the library modules' stay |
| `--cflag -DKEEP` | same | every C file, as each key ends with the command-line lines |
| another `-I`, `cove` rebuilt, libclang upgraded | differs | every C file |

A run that parsed any C file writes the whole file again, holding the sections of this run's C files only. A run that parsed none writes nothing.[^rewrite]

### A context's parse records each tag it meets, with the members and enum type it reads

C tags are shared between contexts: one `TagInfo` per definition, by USR and place, in `_tags`. Which TagInfo a context gets depends on the contexts read before it: the first definition of a kind and name is the shared tag, a later one a distinct tag, and a declared-only tag lists the definitions read so far. So does which tags its parse meets at all: a tag an earlier context already built is not read for its members again, so the tags its members name are not met. A section written that way would only be right after the same earlier contexts.

This plan restructures that, as the cornerstones ask when information is missing. Each context's parse keeps a `ContextRecord` with a `MetTag` per tag it meets, in the order it first meets it. A `MetTag` holds what the TagInfo is made by (kind, USR, place, name, whether defined), the members this parse reads, and for an enum its integer type and whether libclang warned that its values fit no integer type. A context's parse reads the members of every tag it defines, even one another context built. The program's TagInfo still keeps the first context's members and enum type, as today. `tag_of` ([:1783](src/sema/c_headers.cpp#L1783)) splits into building the `MetTag` from the cursor and `register_tag`, which makes or finds the TagInfo by key exactly as `tag_of`'s `is_new` block does today. A section holds its context's `MetTag`s. Reading it back calls `register_tag` for each, in the same order, as the parse would have.[^replay]

The section's tag index (1-based, 0 for none) is the `MetTag`'s place in `ContextRecord::tags`. Type lines, members, `ctag` lines and the answers cache name header tags by it.

### Answers keep their C file's digest

`ContextRecord::digest` is `text_digest` of the global key, the context's key (after its length) and each file of the context with its digest. `read_exports` sets it for a loaded and a parsed context alike; it is empty when the cache is off. `Program::c_headers_digest` becomes the global key: `none` when no module has a C file, empty when the cache is off, as today.

In `ask` ([:3160](src/sema/c_headers.cpp#L3160)), an answer's digest becomes `text_digest(key + "\n" + digest + "\n" + snippet)`. The key stays in it, so two C files never share an answer while the cache is off and every digest is empty. Header tags in an answer are written by their index in the asking module's `ContextRecord::tags` instead of `_tag_ids`. The answers file's second line keeps reading `c_headers_digest`, which now changes only with libclang, cove and its flags.[^answers]

### A word reader replaces `std::istream` for the cache files

`Words` reads a `std::string_view` the way `>>`, `get()` and `getline` read a stream. `read(a, b, …)` reads words, integers and bools by `std::from_chars`. `skip()` steps over one character, as `in.get()` does. `line()` returns the rest of the line, as `std::getline` does. Words end at the characters `std::istream` skips in the "C" locale (`WHITESPACE`). Every reader of the header cache and of the answers moves to it: `read_constant`, `read_entries`, `read_tag_fields`, `read_type`, `decoded` and the new `load_cache` and `load_context`. `read_role_word`, `read_uses_word` and `read_range_word` split their word with a new `word_parts` instead of an `istringstream`. Writing stays on `std::ostringstream`, as it runs only on a miss. The codebase has no word reader to reuse: its other `std::from_chars` calls read one number each.[^reader]

### Each file is still checked by the digest of its content

A section holds while each file it lists has the digest it had. That is today's rule, applied per section. `current_digest` computes a file's digest once per run, as many C files read the same headers. The digest is of the file's `--unsaved` text when it has one. A check by size and modification time was considered and rejected.[^stat]

---

## Internal Structure

Everything here is in `src/sema/c_headers.cpp`. `<charconv>` is included already; add `#include <concepts>`. Dispatch on enums with `==` or `?:`, never `switch` (`-Werror=switch-enum`). Every snippet is complete code: copy it, keeping its comments.

### The file

For this header, read by a module of the source root:

```c
struct cpair { int a; int b; };
typedef struct { unsigned w; } csize;
```

the file holds, schematically (digests shortened to `d…`, member and name lines left out):

```text
d0
d1
pmacro 0 __STDC__
…
context d2 1418
files 1
d3 ./pair.h
tag 0 1 1 0 0 1 8 - c:@S@cpair
cpair
./pair.h
tag 0 1 0 0 0 2 9 - c:@SA@csize
csize
./pair.h
type 1 0 7 0 0 0 0 0 0 - 0
…
fields 1 2
…
fields 2 1
…
cfile ./pair.h
typedef 0 3 0 …
…
```

| Line | Meaning |
|---|---|
| first | `text_digest` of the rest of the file, as today |
| second | `cache_key()`, the global key |
| `pmacro <function_like> <name>` | a predefined macro, as today; now before the sections |
| `context <digest> <size>` | `text_digest` of a context's key (`HeaderReader::context`), and the size in bytes of its section, which starts on the next line |
| `files <n>`, then `n` lines `<digest> <path>` | the files of the context's parse, `<assert.h>`'s included when it has a system `assert` |
| `tag <kind> <defined> <own_name> <underlying> <too_large> <line> <col> <doc> <usr>`, then a line `<name>` and a line `<file>` | a `MetTag`, in `ContextRecord::tags` order; `<underlying>` is a type index, 0 for none, whose `type` line comes before it; `<name>` may be empty |
| `type …` | as today; a tag field is a section tag index |
| `fields <tag> <count>` and its member lines | as today, for every tag the context defines that is not an enum, with this context's members |
| `cfile`, `crelies`, `typedef`, `value`, `macro`, `ctag` | as today, without the `context <count>` line before them |
| `cmacro <name>` | a macro its C file defines that no entry of the context holds, as one a later line undefines |
| `assert_file <path>` | the context has a system `assert`; `Program::c_assert_file` |

The `tag`, `usr`, `place`, `underlying`, `too_large` and `cdef` lines of today's file and the `TAG_SHARED`, `TAG_DISTINCT` and `TAG_DECLARED` constants ([:38](src/sema/c_headers.cpp#L38)) go. `register_tag` decides what they recorded again.

### `Words` and `word_parts`, after `FileLines` ([:262](src/sema/c_headers.cpp#L262))

The class `HeaderReader`'s declarations name `Words`, so it comes before the class, and before `MetTag`.

```cpp
/** The characters `std::istream` skips between words in the "C" locale. */
constexpr std::string_view WHITESPACE = " \n\t\r\f\v";

/**
 * Reads a cache file's text as `std::istream` reads a stream, words, integers and lines, with std::from_chars, which is
 * several times faster: loading the header cache through `std::istream` took most of a warm check's time in it.
 */
class Words {
public:
    explicit Words(std::string_view text) : _text(text) {}

    /**
     * Read the next word into each of `out`: an integer or a bool by its digits, a string as it is.
     *
     * @returns false when the text ends first or a number does not parse.
     */
    template <typename... T>
    bool read(T &...out) {
        return (read_one(out) && ...);
    }

    /** Step over one character, the space before a word that may hold spaces, as `std::istream::get` does. */
    void skip() {
        _at = std::min(_at + 1, _text.size());
    }

    /** The rest of the line, without its newline, which it steps over, as `std::getline` does. */
    std::string line() {
        size_t end = std::min(_text.find('\n', _at), _text.size());
        std::string text(_text.substr(_at, end - _at));
        _at = std::min(end + 1, _text.size());

        return text;
    }

    /** The next `size` characters, which are stepped over unread. */
    std::string_view take(size_t size) {
        std::string_view text = _text.substr(_at, size);
        _at += text.size();

        return text;
    }

private:
    /** The next word, after the whitespace before it; empty at the end. */
    std::string_view word() {
        _at = std::min(_text.find_first_not_of(WHITESPACE, _at), _text.size());
        size_t end = std::min(_text.find_first_of(WHITESPACE, _at), _text.size());
        std::string_view text = _text.substr(_at, end - _at);
        _at = end;

        return text;
    }

    bool read_one(std::string &out) {
        out = word();

        return !out.empty();
    }

    template <std::integral I>
    bool read_one(I &out) {
        std::string_view text = word();
        std::conditional_t<std::same_as<I, bool>, int, I> value{};  // from_chars reads no bool
        bool read = std::from_chars(text.data(), text.data() + text.size(), value).ec == std::errc{};
        out = static_cast<I>(value);

        return read;
    }

    std::string_view _text;
    size_t _at = 0;
};

/** The parts of a cache word between `separator`s; none for `-`, which stands for none. */
std::vector<std::string> word_parts(std::string_view word, char separator) {
    std::vector<std::string> parts;

    for (size_t at = 0; word != "-" && at < word.size();) {
        size_t end = std::min(word.find(separator, at), word.size());
        parts.emplace_back(word.substr(at, end - at));
        at = end + 1;
    }

    return parts;
}
```

- `read_constant(Words &in)` ([:625](src/sema/c_headers.cpp#L625)): `in >> word;` becomes `in.read(word);`.
- `read_role_word` ([:672](src/sema/c_headers.cpp#L672)): `for (const std::string &part : word_parts(word, ','))`, without its `istringstream`.
- `read_uses_word` ([:701](src/sema/c_headers.cpp#L701)): `std::vector<std::string> uses = word_parts(word, ',');`, then `std::ranges::replace(name, ':', ' ')` over each.
- `read_range_word` ([:721](src/sema/c_headers.cpp#L721)): `std::vector<std::string> parts = word_parts(word, ':');` returns `TextRange{}` unless `parts.size() == 4`, else the four values by `static_cast<unsigned>(std::stoul(…))` into `line`, `col`, `end_line` and `end_col`. A `-` gives no parts, so none.
- In `read_entries`, `read_tag_fields`, `read_type` and `decoded`: `std::istream &in` becomes `Words &in`; `in >> a >> b;` becomes `in.read(a, b);`; `in.get();` becomes `in.skip();`; `std::getline(in, x);` becomes `x = in.line();`; `while (in >> word)` and `for (std::string word; in >> word;)` become `while (in.read(word))`; `decoded`'s `std::istringstream in(text);` becomes `Words in(text);`. Every target keeps its variable. None of them is a `char`, `int8_t` or `uint8_t`, which `>>` reads as a character: check with `grep -n 'uint8_t\|int8_t\| char ' src/sema/c_headers.cpp` over those functions before the change.

### `MetTag`, `ContextRecord` and `tag_key`, after `word_parts`

```cpp
/**
 * A C tag as a context's parse meets it: what register_tag makes or finds its TagInfo by, and the members and enum type
 * that parse reads, so that the context's cache section holds what its parse alone gives, whatever contexts came first.
 */
struct MetTag {
    TagKind kind = TagKind::Struct;
    bool defined = false;                 // the parse reads its definition, at `place`
    bool own_name = false;                // `struct tm`, not a typedef's name, `div_t`, nor none
    std::string usr;
    std::string name;                     // its own name, else its typedef's, else empty
    CPlace place;                         // the definition's, else the declaration's, with its doc comment
    std::vector<Field> fields;            // as this parse reads them; none for an enum or a tag it does not define
    const SemType *underlying = nullptr;  // an enum's integer type, as libclang gives it; null for none
    bool too_large = false;               // an enum whose values fit no integer type (-Wenum-too-large)
    TagInfo *tag = nullptr;               // what register_tag gave
};

/** What a context's parse read besides its Context: its tags, macros and files, which its cache section holds. */
struct ContextRecord {
    std::vector<MetTag> tags;                  // in the order the parse first met each; a section's tag index is 1 more
    std::set<std::string> macros;              // every macro its C file defines, also one a later line undefines
    std::map<std::string, std::string> files;  // each file it read, `<assert.h>`'s too, by path: the digest of its text
    bool asserts = false;                      // it has a system header's `assert`, which sets Program::c_assert_file
    std::string digest;                        // context_digest's; the answers about this C file are kept under it
};

/** The key `_tags` holds a tag by: its USR, and a definition's place after it, as each definition has a TagInfo. */
std::string tag_key(const MetTag &met) {
    std::string at = met.place.file + ":" + std::to_string(met.place.line) + ":" + std::to_string(met.place.col);

    return met.defined ? met.usr + " " + at : met.usr;
}
```

`tag_key` gives exactly today's key (`defined ? usr + at : usr`, with `at` starting with a space, [:1797](src/sema/c_headers.cpp#L1797)).

### `HeaderReader` members and declarations

Remove `_contexts`, `_tag_ids`, `_type_ids` and `_tag_list` ([:376](src/sema/c_headers.cpp#L376), [:379](src/sema/c_headers.cpp#L379), [:380](src/sema/c_headers.cpp#L380), [:392](src/sema/c_headers.cpp#L392)). They become locals of `context_section` and `read_entries`, or go. Add, after `_files` ([:377](src/sema/c_headers.cpp#L377)):

```cpp
    std::string _cache_text;  // the cache file as load_cache read it, which _sections view
    std::unordered_map<std::string, std::string_view> _sections;  // each context's section, by its key's digest
    std::unordered_map<const Context *, ContextRecord> _records;  // each context's, parsed or read from its section
    ContextRecord *_record = nullptr;               // the context being parsed; null in a question
    std::unordered_map<std::string, size_t> _met;   // its parse's tags by tag_key: their index in _record->tags
    std::unordered_map<std::string, std::string> _current;  // current_digest's, by path
    std::vector<std::string> _assert_files;         // the files assert_file's parse read
    bool _parsed_any = false;                       // this run parsed a C file, so save_cache writes the cache
```

Declarations ([:312](src/sema/c_headers.cpp#L312) to [:338](src/sema/c_headers.cpp#L338)): `void load_cache();` (public, was `bool`). Private: `bool load_context(const std::string &key, Context &out);`, `const std::string &current_digest(const std::string &path);`, `std::string context_digest(const std::string &key, const ContextRecord &record) const;`, `std::string context_section(const Context &context, const ContextRecord &record) const;` in place of `write_entries`, `TagInfo &register_tag(const MetTag &met);`, and `std::string cache_key() const;`. Then `void read_entries(Words &in, Context &context, ContextRecord &record);`, `void read_tag_fields(Words &in, std::vector<Field> &out, const std::function<TagInfo *(const std::string &)> &tag_at, const std::vector<const SemType *> &types);` and `const SemType *read_type(Words &in, …)`. `encoded` and `decoded` gain a last parameter `const std::vector<MetTag> &tags`.

### `tag_of` and `register_tag`

`HeaderReader`'s class comment ([:264](src/sema/c_headers.cpp#L264)): after "and its members are read from the first file that defines it." add "Each context's parse also records every tag it meets with the members and enum type it reads itself (ContextRecord), which its cache section holds."

`register_tag` takes `tag_of`'s `is_new` block ([:1800](src/sema/c_headers.cpp#L1800) to [:1842](src/sema/c_headers.cpp#L1842)), with the `MetTag`'s fields for what the block computes from the cursor. Define it after `tag_of`:

```cpp
/**
 * The TagInfo of `met`, made the first time its key is met (tag_key): the first definition of a USR is the tag Cove
 * source shares, a later one distinct, and a tag only declared lists the definitions read before it and after it.
 */
TagInfo &HeaderReader::register_tag(const MetTag &met) {
    auto [entry, is_new] = _tags.try_emplace(tag_key(met), nullptr);

    if (is_new) {
        std::vector<CPlace> &definitions = _definitions[met.usr];
        entry->second = !met.own_name         ? &_types.anonymous_c_tag(met.kind, met.name)
                        : !met.defined        ? &_types.declared_c_tag(met.kind, met.name)
                        : definitions.empty() ? &_types.c_tag(met.kind, met.name)
                                              : &_types.distinct_c_tag(met.kind, met.name);
        entry->second->c_place = met.place;
        entry->second->c_definitions = met.own_name && !met.defined ? definitions : std::vector<CPlace>{};
        entry->second->underlying = met.too_large              ? _types.too_large_enum(entry->second->name)
                                    : met.underlying != nullptr ? met.underlying
                                                                : entry->second->underlying;

        // A definition goes to the tag of the parses that only declare its kind and name, whichever is read first.
        if (auto declared = _tags.find(met.usr); met.own_name && met.defined && declared != _tags.end()) {
            declared->second->c_definitions.push_back(met.place);
        }

        if (met.own_name && met.defined) {
            definitions.push_back(met.place);
        }
    }

    return *entry->second;
}
```

`tag_of` keeps its doc comment and its question-tag loop ([:1784](src/sema/c_headers.cpp#L1784) to [:1791](src/sema/c_headers.cpp#L1791)), then:

```cpp
    CXCursor definition = clang_getCursorDefinition(declaration);
    MetTag met;
    met.defined = clang_Cursor_isNull(definition) == 0;
    CXCursor shown = met.defined ? definition : declaration;
    CXCursorKind cursor_kind = clang_getCursorKind(declaration);
    met.kind = cursor_kind == CXCursor_UnionDecl  ? TagKind::Union
               : cursor_kind == CXCursor_EnumDecl ? TagKind::Enum
                                                  : TagKind::Struct;
    met.usr = take(clang_getCursorUSR(declaration));
    met.place = place_of(shown);
    std::string name = take(clang_getCursorSpelling(declaration));

    // libclang spells a tag with a name of its own as `struct tm`, a typedef-named one as the typedef, `div_t`,
    // and an unnamed one as `struct (unnamed at …)`.
    met.own_name = spelling == std::string(tag_keyword(met.kind)) + " " + name;
    met.name = met.own_name ? name : spelling.find(' ') == std::string::npos ? spelling : "";
    std::string key = tag_key(met);

    // A context's parse records each tag once, so a struct that points to itself stops here.
    if (auto known = _met.find(key); _record != nullptr && known != _met.end()) {
        return *_record->tags[known->second].tag;
    }

    met.place.doc = documented(shown, met.place.line);

    // An enum declared but not defined without a fixed type has none: it keeps the silent unknown, as C reports its
    // use (spec 7.4). One whose values exceed every integer type gets one from clang that truncates them, with a warning.
    CXType integer = clang_getEnumDeclIntegerType(shown);
    const SemType *underlying = integer.kind != CXType_Invalid ? convert(integer) : nullptr;
    auto warned = [&](auto at) { return clang_equalLocations(at, clang_getCursorLocation(definition)) != 0; };
    met.too_large = met.defined && std::ranges::any_of(_too_large, warned);
    met.underlying = underlying != nullptr && underlying->kind == SemKind::Builtin && is_integer(underlying)
                         ? underlying
                         : nullptr;
    TagInfo &tag = register_tag(met);
    bool build = tag.kind != TagKind::Enum && tag.fields_state != FieldsState::Built && met.defined;

    if (build) {
        tag.fields_state = FieldsState::Built;  // before the fields, so a struct that points to itself stops here
    }

    if (_record == nullptr) {
        if (build) {
            collect_fields(clang_getCursorType(definition), tag.fields);
        }

        return tag;
    }

    // Every tag a context defines gets the members its own parse reads, also one an earlier context built, so its
    // section holds what its parse alone gives (ContextRecord); the program's tag keeps the first context's.
    size_t index = _record->tags.size();
    _met.emplace(key, index);
    met.tag = &tag;
    _record->tags.push_back(std::move(met));

    if (tag.kind != TagKind::Enum && _record->tags[index].defined) {
        std::vector<Field> fields;  // collect_fields may meet more tags, which grow _record->tags
        collect_fields(clang_getCursorType(definition), fields);
        _record->tags[index].fields = std::move(fields);
    }

    if (build) {
        tag.fields = _record->tags[index].fields;
    }

    return tag;
```

In `collect_fields` ([:1858](src/sema/c_headers.cpp#L1858)), the anonymous member's loop ([:1866](src/sema/c_headers.cpp#L1866)) reads the members this context's parse read:

```cpp
            TagInfo &inner = tag_of(clang_getTypeDeclaration(type));
            const std::vector<Field> &members =
                _record == nullptr ? inner.fields : std::ranges::find(_record->tags, &inner, &MetTag::tag)->fields;

            for (Field member : members) {
```

An anonymous tag has one key, so `find` by its TagInfo finds its `MetTag`.

### What a context's parse records

- `parse` ([:2242](src/sema/c_headers.cpp#L2242)), first lines inside the second `if (ok) {` ([:2269](src/sema/c_headers.cpp#L2269)): `_record = &_records[&out];` and `_met.clear();`. After `read_reliance(unit, lines, includes);` ([:2289](src/sema/c_headers.cpp#L2289)), still inside the block:

    ```cpp
            // Its section lists the files its parse read, and `<assert.h>`'s when it has a system header's assert.
            for (const std::string &file : out.files) {
                _record->files.emplace(file, _files.at(file));
            }

            for (const std::string &file : _record->asserts ? _assert_files : std::vector<std::string>{}) {
                _record->files.emplace(file, _files.at(file));
            }

            _record = nullptr;
            _parsed_any = true;
    ```

    `_record` stays set through `read_macros`, whose probe parse meets the tags of the macros' types.
- `record` ([:1093](src/sema/c_headers.cpp#L1093) to [:1097](src/sema/c_headers.cpp#L1097)): the condition loses `&& !_assert_read`. Inside it, `if (!_assert_read) { … }` guards the two existing lines, and `_record->asserts = true;` follows. Its comment gains: "which a run asks once; each context that has one lists that parse's files." `record` runs only inside a context's parse (`read_declaration`, `place_macros`), where `_record` is set.
- `read_macros` ([:1634](src/sema/c_headers.cpp#L1634)): after `_program.c_macros.insert(name);`, `_record->macros.insert(name);`.
- `assert_file` ([:2813](src/sema/c_headers.cpp#L2813)): in its loop, after `note_contents(unit, included);`, `_assert_files.push_back(take(clang_getFileName(included)));`.

### `read_exports`

The `is_new` block ([:2129](src/sema/c_headers.cpp#L2129)) becomes:

```cpp
    if (is_new) {
        entry->second.names.resize(lines.size() + EXTRA_ENTRIES);
        entry->second.hidden.resize(lines.size());

        // A C file whose section of the cache still holds is read from it, so a change reads again only what it reaches.
        if (!load_context(key, entry->second) && !parse(lines, key.starts_with("\n"), entry->second)) {
            return false;
        }

        ContextRecord &record = _records.at(&entry->second);
        record.digest = context_digest(key, record);
    }
```

### `cache_key`, `load_cache`, `current_digest`, `load_context`, `context_digest`

`cache_key` ([:2308](src/sema/c_headers.cpp#L2308)) becomes `const`. It loses its loop over the modules and the line that inserts `_contexts`, and reads the identity unconditionally: `std::string identity = reader_identity();`. Its comment becomes: "The cache's key: reader_identity and libclang's flags without the generated C's directory, each part after its length, so that different lists never give the same text: what every section depends on besides its own C file. Empty, which turns the cache off, when the executable cannot be read."

```cpp
/**
 * Read the cache file's key and predefined macros, and find each context's section (load_context), when the file is
 * whole and was written with this run's key; set `program.c_headers_digest`.
 */
void HeaderReader::load_cache() {
    auto has_c_file = [this](const std::unique_ptr<Module> &module) {
        std::string key;
        context(*module, key);

        return !key.empty();
    };

    // A program with no C file never calls libclang, which cache_key asks for its version.
    bool any = std::ranges::any_of(_program.modules, has_c_file);
    _key = any ? cache_key() : "";
    _program.c_headers_digest = any ? _key : "none";

    if (_key.empty() || !read_file(_cache_path, _cache_text)) {
        return;
    }

    // The first line is the digest of the rest, so a file that was edited or cut short is not read.
    size_t end = std::min(_cache_text.find('\n'), _cache_text.size());
    std::string_view rest = std::string_view(_cache_text).substr(end);
    Words in(rest);
    std::string word;

    if (_cache_text.substr(0, end) != text_digest(rest) || !in.read(word) || word != _key) {
        return;
    }

    // The predefined macros, then per context `context <digest of its key> <size>` and its section of `size` bytes.
    while (in.read(word)) {
        std::string name;
        size_t size = 0;

        if (word == "pmacro" && in.read(size, name)) {
            CName &macro = _program.predefined_macros.macros[name] =
                CName{.type = _types.unknown(), .kind = CKind::Macro};
            macro.function_like = size != 0;  // the word is 0 or 1
            _program.c_macros.insert(name);
        } else if (word == "context" && in.read(name, size)) {
            in.skip();  // the newline before the section
            _sections.emplace(name, in.take(size));
        }
    }
}

/**
 * The digest a parse would read `path` with now: of its `--unsaved` text, else of the file; "" when it cannot be read.
 * Once a run per file, as many C files read the same headers.
 */
const std::string &HeaderReader::current_digest(const std::string &path) {
    auto [found, fresh] = _current.try_emplace(path);

    if (fresh) {
        const std::string *unsaved = unsaved_text(path);
        std::string text;
        found->second = unsaved != nullptr ? text_digest(*unsaved) : read_file(path, text) ? text_digest(text) : "";
    }

    return found->second;
}

/**
 * Fill `out`, the C file of `key`, from its section of the cache file, registering its tags as its parse would, when
 * the section is there and every file it lists still has the digest its parse read.
 *
 * @returns true if the section was read; false leaves `out` and the tags as they were.
 */
bool HeaderReader::load_context(const std::string &key, Context &out) {
    auto section = _sections.find(text_digest(key));

    if (section == _sections.end()) {
        return false;
    }

    Words in(section->second);
    std::string word;
    size_t count = 0;
    std::map<std::string, std::string> files;
    in.read(word, count);

    for (size_t i = 0; i < count; ++i) {
        std::string digest;
        in.read(digest);
        in.skip();  // the space before the path, which may contain spaces
        std::string path = in.line();

        if (current_digest(path) != digest) {
            return false;
        }

        files.emplace(std::move(path), std::move(digest));
    }

    ContextRecord &record = _records[&out];
    record.files = std::move(files);
    read_entries(in, out, record);

    return true;
}

/**
 * The digest of what the parse of the C file of `key` depends on, `record`'s files with their digests among them,
 * under which the answers cache keeps the answers about that C file; empty when the cache is off.
 */
std::string HeaderReader::context_digest(const std::string &key, const ContextRecord &record) const {
    std::string text = _key + "\n" + std::to_string(key.size()) + "\n" + key;

    for (const auto &[file, digest] : record.files) {
        text += "\n" + digest + " " + file;
    }

    return _key.empty() ? "" : text_digest(text);
}
```

`text_digest` never returns `""`, so an unreadable file never matches.

### `read_entries`

The signature becomes `void read_entries(Words &in, Context &context, ContextRecord &record)`. Its doc comment becomes: "Read a context's section after its files (context_section) into `context` and `record`: its tags, which it registers, its types, members, reliance, names, tags by entry and macros." Changes:

- Its first lines: `context.relies.resize(context.hidden.size());`, then `std::vector<const SemType *> types{nullptr};` and the tag lookup, whose two branches need its return type:

    ```cpp
        auto tag_at = [&](const std::string &field) -> TagInfo * {
            size_t index = std::stoul(field);

            return index == 0 ? nullptr : record.tags.at(index - 1).tag;
        };
    ```

- `tag`:

    ```cpp
            if (word == "tag") {
                MetTag &met = record.tags.emplace_back();
                int kind = 0;
                in.read(kind, met.defined, met.own_name, type, met.too_large, met.place.line, met.place.col, doc);
                in.skip();  // the space before the USR, which may contain spaces
                met.kind = static_cast<TagKind>(kind);
                met.underlying = types.at(type);
                met.place.doc = read_range_word(doc);
                met.usr = in.line();
                met.name = in.line();  // lines of their own, as they may contain spaces too
                met.place.file = in.line();
                met.tag = &register_tag(met);
            }
    ```

- `fields`:

    ```cpp
            } else if (word == "fields") {
                in.read(index);
                MetTag &met = record.tags.at(index - 1);
                read_tag_fields(in, met.fields, tag_at, types);

                // The program's tag keeps the members of the first C file that defines it, as when parsing.
                if (met.tag->fields_state != FieldsState::Built) {
                    met.tag->fields_state = FieldsState::Built;
                    met.tag->fields = met.fields;
                }
            }
    ```

- Delete the `usr`, `place`, `underlying`, `too_large`, `cdef`, `context` and `pmacro` branches, and the `Context *context = nullptr;` local.
- `crelies`, `cfile`, `ctag` and the names: `context->` becomes `context.`, and `ctag`'s `tags.at(tag)` becomes `record.tags.at(tag - 1).tag` (a `ctag` line never names tag 0).
- `cmacro`: also `record.macros.insert(name);`. `assert_file`: also `record.asserts = true;`.

`read_tag_fields` ([:2535](src/sema/c_headers.cpp#L2535)) reads into `std::vector<Field> &out` (`out.resize(count)`) and no longer sets `fields_state`. It takes `tag_at` and sets `field.anonymous = tag_at(anonymous);`, reading `anonymous` as a `std::string`, so 0 gives null.

### `context_section` and `save_cache`

`write_entries` ([:2677](src/sema/c_headers.cpp#L2677)) becomes `context_section`, which returns one context's section. The member, name, `crelies` and `ctag` lines are written as today, from locals in place of `_type_ids` and `_tag_ids`:

```cpp
/**
 * The section of the cache file that holds the C file `context`: its files with their digests, its tags in the order
 * its parse met them, the types the rest uses, each defined tag's members, its files, reliance, names and tags by entry
 * (Context::entry), the macros no entry holds, and whether it has a system header's assert. Every type line comes
 * before the lines that use it.
 */
std::string HeaderReader::context_section(const Context &context, const ContextRecord &record) const {
    std::ostringstream head;  // the files and the tags, then the types write_type adds
    std::ostringstream body;
    std::unordered_map<const SemType *, size_t> type_ids{{nullptr, 0}};
    std::unordered_map<const TagInfo *, size_t> tag_ids{{nullptr, 0}};  // each tag's first index
    auto tag_index = [&](const TagInfo *tag) { return std::to_string(tag_ids.at(tag)); };
    head << "files " << record.files.size() << '\n';

    for (const auto &[file, digest] : record.files) {
        head << digest << ' ' << file << '\n';
    }

    // An enum's integer type names no tag, so its type lines come before its tag line, which a reader registers at once.
    for (size_t i = 0; i < record.tags.size(); ++i) {
        const MetTag &met = record.tags[i];
        size_t underlying = write_type(met.underlying, head, type_ids, tag_index);
        tag_ids.emplace(met.tag, i + 1);
        head << "tag " << static_cast<int>(met.kind) << ' ' << static_cast<int>(met.defined) << ' '
             << static_cast<int>(met.own_name) << ' ' << underlying << ' ' << static_cast<int>(met.too_large) << ' '
             << met.place.line << ' ' << met.place.col << ' ' << range_word(met.place.doc) << ' ' << met.usr << '\n'
             << met.name << '\n' << met.place.file << '\n';
    }

    // … `fields <i + 1> <count>` and today's member lines, for each MetTag that is defined and not an enum, from
    // `met.fields`; then the `cfile`, `crelies`, name and `ctag` loops of write_entries for this one context …

    // CReader::read adds every entry's macros to c_macros, so a section keeps the others, as one a later line undefines.
    for (const std::string &macro : record.macros) {
        auto holds = [&](size_t index) { return context.entry(index).macros.contains(macro); };

        if (std::ranges::none_of(std::views::iota(size_t{0}, context.entries()), holds)) {
            body << "cmacro " << macro << '\n';
        }
    }

    if (record.asserts) {
        body << "assert_file " << _program.c_assert_file << '\n';
    }

    return head.str() + body.str();
}
```

`tag_ids` uses the position, not `tag_ids.size()`: two keys can share one TagInfo, as `c_tag` gives the same tag for one kind and name.

`save_cache` ([:2642](src/sema/c_headers.cpp#L2642)):

```cpp
/**
 * Write the cache file when this run parsed a C file: the digest of the rest, the key, the predefined macros, then each
 * C file's section after `context <digest of its key> <size>`. A run that stops halfway leaves a file whose digest is
 * wrong.
 */
bool HeaderReader::save_cache() {
    if (_key.empty() || !_parsed_any) {
        return true;
    }

    std::ostringstream out;
    out << '\n' << _key << '\n';

    for (const auto &[name, macro] : _program.predefined_macros.macros) {
        out << "pmacro " << static_cast<int>(macro.function_like) << ' ' << name << '\n';
    }

    for (const auto &[key, context] : _program.c_contexts) {
        std::string section = context_section(context, _records.at(&context));
        out << "context " << text_digest(key) << ' ' << section.size() << '\n' << section;
    }

    std::string text = out.str();
    // … the create_directories block and its comment, unchanged …

    return write_file(_cache_path, text_digest(text) + text);
}
```

`save_cache` no longer sets `c_headers_digest`; `load_cache` does. In `CReader::read` ([:3647](src/sema/c_headers.cpp#L3647)): `bool cached = reader.load_cache();` ([:3650](src/sema/c_headers.cpp#L3650)) becomes `reader.load_cache();`, and `bool saved = cached || reader.save_cache();` ([:3725](src/sema/c_headers.cpp#L3725)) becomes `bool saved = reader.save_cache();`.

### Answers

In `ask` ([:3160](src/sema/c_headers.cpp#L3160)), the digest line ([:3164](src/sema/c_headers.cpp#L3164)) becomes:

```cpp
    static const ContextRecord no_record;  // a module whose C file is empty
    const ContextRecord &record = module.c_context != nullptr ? _records.at(module.c_context) : no_record;

    // The answer holds while the C file reads the same files (ContextRecord::digest); the key tells C files apart also
    // when the cache is off and every digest is empty.
    std::string digest = text_digest(key + "\n" + record.digest + "\n" + snippet);
```

It passes `record.tags` to `decoded` and `encoded`. In `encoded` ([:3258](src/sema/c_headers.cpp#L3258)), the tag field:

```cpp
    auto tag_field = [&](const TagInfo *tag) {
        auto cove = std::ranges::find(cove_tags, tag);
        auto header = std::ranges::find(tags, tag, &MetTag::tag);
        kept = kept && (tag == nullptr || cove != cove_tags.end() || header != tags.end());

        return cove != cove_tags.end() ? "c" + std::to_string(cove - cove_tags.begin())
               : header != tags.end()  ? std::to_string(header - tags.begin() + 1)
                                       : "0";
    };
```

`decoded` ([:3300](src/sema/c_headers.cpp#L3300)) reads `0` as null and `n` as `tags.at(n - 1).tag`, with `-> TagInfo *` on its lambda. The doc comments of `encoded`, `load_answers` ([:3357](src/sema/c_headers.cpp#L3357)) and `save_answers` ([:3383](src/sema/c_headers.cpp#L3383)) say "by their index in the asking module's C file's section (ContextRecord::tags)" in place of "by the header cache's index", and "the header cache's key, which changes with libclang, cove and its flags; each answer is kept under its C file's digest (ContextRecord::digest) and its question" in place of "the header cache's digest, which its tags' indexes and its questions' C files depend on".

---

## Ordered Implementation Steps

1. **Tests first.** Add the cases of `## Expected Behaviour` to the end of `tests/project/test_c_header_cache.sh`. Check: run `tests/project/test_c_header_cache.sh` the way `tests/run.sh` runs project tests (a fresh copy of `tests/project/fixture/`, `$COVE` set, `bash -e`). On main it must fail at the first line marked "fails before the change".

2. **The reader.** In `src/sema/c_headers.cpp`, add `WHITESPACE`, `Words` and `word_parts` after `FileLines`, and move `read_constant`, the three word helpers, `read_entries`, `read_tag_fields`, `read_type`, `decoded` and `load_cache`'s reading to them (`## Internal Structure`). The format and behaviour do not change. Checks: `grep -n 'istringstream\|std::istream' src/sema/c_headers.cpp` prints only `load_answers`' line; `make`; `make test` through the guard. Time the warm std and GTK checks of `## Verification`: they must not be slower than `## Background`'s, and are expected 20 to 35 ms faster.

3. **The tag records.** Add `MetTag`, `ContextRecord` and `tag_key`, the members `_records`, `_record`, `_met` and `_assert_files`, split `tag_of` into it and `register_tag`, and change `collect_fields`, `parse`, `record`, `read_macros` and `assert_file`. The old writer still writes the old format from `_tags`, and the old reader still makes its tags itself. Checks: `make`; `make test` passes; nothing else changes.

4. **The sections and the answers.** Add `_cache_text`, `_sections`, `_current` and `_parsed_any`. Remove `_contexts`, `_tag_ids`, `_type_ids`, `_tag_list` and the three `TAG_*` constants. Make the changes to `cache_key`, `load_cache` (now `void`), `load_context`, `current_digest`, `context_digest`, `read_entries`, `read_tag_fields`, `context_section`, `save_cache`, `read_exports`, `CReader::read`, `ask`, `encoded`, `decoded` and the three answers doc comments. The sections and the answers' digest ship in one step, as answers keyed without `ContextRecord::digest` would go stale once the key stops covering the header texts.[^answers] Update the two doc comments (`src/sema/c_headers.h:360`, `src/program.h:324`; `## Documentation Impact`). Checks: `grep -n '_tag_list\|_tag_ids\|_type_ids\|\b_contexts\b\|TAG_SHARED\|"usr "\|"cdef "\|"place "\|"too_large "\|"underlying "' src/sema/c_headers.cpp` prints nothing; `make`; `make test` passes, with the new cases and `tests/project/test_c_probe.sh` (a header's edit still asks its questions again).

5. **Documents** (`## Documentation Impact`). Check: `grep -n "cache file's first line\|_tag_ids\|context <names>" ARCHITECTURE.md` prints nothing, and neither does `grep -n 'reads every context again' .agents/ssot/c-headers.md NOTES.md`. `make docs` passes.

6. **Measure and count.** Run the timings of `## Verification` and record them in the plan's Implementation Notes beside `## Background`'s. Count the size against the budget.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/program.h` |
| Modify | `tests/project/test_c_header_cache.sh` |
| Modify | `docs/build.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/c-headers.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

The existing cases of `tests/project/test_c_header_cache.sh` keep passing unchanged. A warm run leaves the file alone. A header error leaves it as it was. Edits, `-DKEEP` and `--c-visibility transitive` are seen. A file that was edited or cut short is rewritten the same, and five cold runs write the same bytes. Its `sed 's/^context [0-9]*/context 0/'` now hits the section lines, and the first-line digest still turns the whole file away. `tests/project/test_c_probe.sh` keeps passing: after `local.h` is edited, `main`'s C file is parsed again and its questions are asked again, so both answer caches are written.

The new cases share one fixture of three modules and two include directories, and the `tests/run/c_tag_definitions` copy. In `split`, `a` imports `a.h`, `b` imports `b.h`, which includes `_dup.h` from `inc2` (`-I inc1 -I inc2`), and `main` imports both, so `main`'s C file holds `a.h` and `b.h`. `b.cove` calls `dup_get()` and `dup_new()`. The answer about `dup_new` takes the place of the old test's logging C compiler, which clang-only removed with `--cc`.[^superseded]

| Case | Expected |
|---|---|
| `split`, first run | no warning on `b`'s `dup_get();`, and the error that `dup_new` is not declared (libclang's answer) |
| then `inc1/_dup.h` with `[[nodiscard]] int dup_get(void);` and `int dup_new(void);` is added, and a line is appended to `a.h` | still no warning: `b`'s C file comes from its section (a parse would find `inc1/_dup.h` first); and still the error: the answer about `b`'s C file is kept under its digest, which did not change |
| then a line is appended to `b.h` | the warning, and no error: `b`'s C file is parsed again and declares `dup_new` |
| `mixed`: `c_tag_definitions` emitted, a line appended to `b.h` (`main` and `b` parsed, `a` and `c` from sections), emitted again; then the caches deleted and emitted cold | the same generated C and the same diagnostics |
| the same after a line is inserted at the top of `a.h`, which moves its `struct node` | the same C and diagnostics as the cold run |

The script, appended to the file:

```bash
# (The user's decision, 2026-12-03: this case relies on the search-path gap of c-headers.md, the only outside sign of a
# C file read from its section; closing that gap rewrites it.)
# Each module's C file has a section of its own, read while the files its parse read have the same text: an edit of
# a.h reads a's and main's C files again and b's from its section. A parse of b's would find inc1/_dup.h, first on the
# search path, which the cache does not notice (docs/build.md, The C header cache), so b's call of dup_get warns only
# once b.h itself changes, and libclang's answer that dup_new is not declared, kept under b's C file, holds as long.
mkdir -p split/inc1 split/inc2
printf 'int a_get(void);\n' >split/a.h
printf '#include "_dup.h"\n' >split/b.h
printf 'int dup_get(void);\n' >split/inc2/_dup.h
printf 'import c "a.h";\n' >split/a.cove
printf 'import c "b.h";\nint b_use(void) { dup_get(); return dup_new(); }\n' >split/b.cove
printf 'import a;\nimport b;\nint main() { return b::b_use(); }\n' >split/main.cove
emit_split() {
    "$COVE" emit split/main.cove -d split/c --cflag "-I$PWD/split/inc1" --cflag "-I$PWD/split/inc2" 2>&1 >/dev/null ||
        true
}
out=$(emit_split)
[[ $out == *"'dup_new' is not declared"* ]]
[[ $out != *"result of 'dup_get()' is unused"* ]]
printf '[[nodiscard]] int dup_get(void);\nint dup_new(void);\n' >split/inc1/_dup.h
printf '// edited\n' >>split/a.h
out=$(emit_split)
[[ $out != *"result of 'dup_get()' is unused"* ]]  # fails before the change: b's C file is parsed again
[[ $out == *"'dup_new' is not declared"* ]]        # fails before the change: the question is asked again
printf '// edited\n' >>split/b.h
out=$(emit_split)
[[ $out == *"result of 'dup_get()' is unused"* ]]
[[ $out != *"'dup_new' is not declared"* ]]

# A run that reads some C files from their sections and parses the others registers the tags as a run that parses
# them all: a and b each read a struct node of their own, c only declares it, and main reads a's (spec 2.4).
cp -r "$(dirname "$0")/../run/c_tag_definitions" mixed
"$COVE" emit mixed/main.cove -d mixed/c
same_as_cold() {
    "$COVE" emit mixed/main.cove -d mixed/c 2>warm.err
    rm -rf warm_c
    cp -r mixed/c warm_c
    rm mixed/c/*.cache
    "$COVE" emit mixed/main.cove -d mixed/c 2>cold.err
    diff -r -x '*.cache' warm_c mixed/c
    cmp warm.err cold.err
}
printf '// edited\n' >>mixed/b.h
same_as_cold
sed -i '1i // edited' mixed/a.h
same_as_cold
```

`! grep` is not used, since `bash -e` does not stop at a failing `!` command; a failing `[[ … ]]` does stop it. The function is not named `split`, which would hide the `split` command.

Checked by hand, not by the suite:

- Rebuilding `cove` makes the next run parse every C file and rewrite the cache.
- For every `tests/run`, `tests/diagnostics` and `tests/errors` case, `cove emit` with a `-d` directory of its own, run cold and then warm, gives byte-identical C, stderr and exit status. Then append a comment to one header the case imports and run once more, against a cold run of the edited case. Run these one at a time.

---

## Verification

- `make` (clang-tidy gate, ASan and UBSan) and `make test` through the guard pass, including `tests/project/test_c_header_cache.sh`, `tests/project/test_c_probe.sh` and `tests/project/test_enum_types.sh` (a header enum whose values fit no integer type, read back from the cache). `make PROFILE=release` passes, and `make docs` passes.
- The greps of steps 2, 4 and 5.
- Timings with a release build, as `## Addendum: Measurements` describes, before and after, recorded in the Implementation Notes:
    - warm: std's tests (`cove check --tests --index`), `q` and GTK (`cove check --index`): about 25 ms less for std (192 ms today), about 35 ms less for GTK (158 ms), never more;
    - one change: std's tests with `import c "iso646.h";` toggled in `source/arena_only.cove` (983 ms today; expected under 450 ms, as it reaches 2 of the 31 C files), std's tests with `import std::io;` toggled in `source/types_test.cove` (954 ms; expected under 450 ms, one C file), and `q` with a comment toggled in `own.h` (351 ms; expected under 250 ms, `main`'s C file, about 105 ms of libclang by `q1`, and its questions);
    - GTK with `import c "stdint.h";` toggled in `other` (1,708 ms today): expected about the same, as `main`'s C file holds both headers. Record it as the plan's known limit.
- **Size formula**, against the budget, on the branch's commits:

    ```sh
    git diff --numstat main...feature/per-context-header-cache -- src | awk '{a+=$1; d+=$2} END {print "net", a-d}'
    added=$(git diff -U0 main...feature/per-context-header-cache -- src | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)')
    removed=$(git diff -U0 main...feature/per-context-header-cache -- src | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)')
    echo "net code $((added - removed))"
    ```

---

## Documentation Impact

No spec, syntax or public API changes. The texts that describe the cache's key, its format and its misses change. Find each place by the quoted words.

### `src/sema/c_headers.h` and `src/program.h`

- `CReader::read`'s doc comment ([src/sema/c_headers.h:360](src/sema/c_headers.h#L360)): "What was read is kept in `cove-c-headers.cache`, which the next run reads instead of the headers when nothing it depends on changed." becomes "What was read is kept in `cove-c-headers.cache`, a section per C file, which the next run reads instead of the C files whose files did not change."
- The comment of `c_headers_digest` ([src/program.h:324](src/program.h#L324)) becomes:

    ```cpp
        /**
         * The header cache's key: libclang's version, the cove executable and libclang's flags, which the answers cache
         * depends on besides each C file's own digest; `none` when no module has a C file to read, empty when the header
         * cache is off.
         */
    ```

### `docs/build.md`, "The C header cache" ([:796](docs/build.md#L796))

- First paragraph: "and the next command that generates C there reads that file instead, when all of these are unchanged:" becomes "a section per distinct module C file, and the next command that generates C there reads each module's C file from its section instead of from the headers, when all of these are unchanged:". The list becomes:
    - the `cove` executable and libclang's version;
    - the flags given to libclang (the bullet as it is);
    - the module's list of headers, its imports' and its own, in order, and whether it reads them with strict or transitive visibility;
    - the content of every file those headers include, directly or not, as libclang read it.

    The bullet "each module's own preprocessor lines, by their text, not their lines, so moving them keeps the cache;" goes.[^own-lines]
- "A change to any of these makes `cove` read every module's headers again and rewrite the cache;" becomes "A change of the first two makes `cove` read every module's C file again; a change of the others reads again only the C files it reaches, and the cache is written again whenever one was read. A module's C file holds the headers of every module it imports, so `source/main.cove`'s holds every header of the program and is read again at any edit of a header and at a new `import c`, while the C files of the modules that do not import the change, such as `std`'s, come from the cache;".
- The paragraph's last sentence "libclang's answers for other calls are kept in `cove-c-macros.cache`." becomes "libclang's answers for other calls are kept in `cove-c-macros.cache`, each under the digest of the C file it is about, so a changed C file asks only its own questions again."

### `docs/build.md`, "Checking" ([:241](docs/build.md#L241))

"and its answers are kept in `cove-c-macros.cache` while the C header cache is the same" becomes "and its answers are kept in `cove-c-macros.cache` while the module's C file and every file it reads are the same".

### `ARCHITECTURE.md`, item 6 (line 10)

- "`Program::c_headers_digest` is the cache file's first line as read or written, `none` when no module has a C file, empty when the cache is off." becomes "`Program::c_headers_digest` is the header cache's key (`cache_key`: libclang's version, the cove executable's digest and libclang's flags), `none` when no module has a C file, empty when the cache is off; `ContextRecord::digest` digests that key, the context's key and each file of its section with its digest (`context_digest`), and the answers cache keeps each answer about that C file under it."
- The sentence starting "the next run reads it instead of calling libclang when its key (libclang's version, …" and ending "and otherwise parses every file again and rewrites it." becomes: "the file holds the key and the predefined macros (`pmacro`), then a section per context, `context <digest of its key> <size>`, which `load_cache` finds without reading; `read_exports` reads each new context from its section (`load_context`) when every file the section lists, with the digest of the text libclang read (`clang_getFileContents`), still has that digest, or that of its `--unsaved` text (`current_digest`, once a run per file), and otherwise parses it; a run that parsed any C file writes the file again with this run's sections (`save_cache`, `context_section`), and the cache files are read by `Words` (`std::from_chars`), not `std::istream`."
- "the cache writes it as a `too_large` line" becomes "the cache writes it as its `tag` line's too-large flag".
- The part from "a `context <names>` line gives a context's entry count" to "and a `cdef` line gives each place of a declared-only tag's `c_definitions`." becomes: "a section starts with its files, then a `tag` line per `MetTag` of its `ContextRecord`: kind, whether defined, whether it has a name of its own, an enum's integer type and too-large flag, place, doc comment and USR, then lines with its name and file; types, members and `ctag` lines name a tag by its index there; each context's parse records every tag it meets, in the order it first meets it, with the members and enum type it reads, also of a tag an earlier context built (`tag_of`, `_met`), and `register_tag` makes or finds its TagInfo by key (`tag_key`), so a section read back in module order registers its tags as its parse would; `crelies <line> <relied line>` lines give `Context::relies`, `cmacro` lines the macros of its C file that no entry holds, and an `assert_file` line marks a context with a system `assert`, whose `<assert.h>` files its section lists; a `type` line ends with an unknown type's C spelling (`SemType::spelling`)."
- "whose files join the cache's list and which the cache keeps as an `assert_file` line" becomes "whose files join the file list of each section whose C file has a system `assert`, which keeps it as an `assert_file` line".
- "kept in the header cache as `cfile` lines after its `context` line" becomes "kept in its section of the header cache as `cfile` lines".
- "set in `tag_of` and kept in the header cache's `underlying` lines" becomes "set in `tag_of` and kept on its `tag` line in the header cache".
- In the answers sentence: "under the header cache's first line: per answer its types, written by `write_type` with header tags by their index (`_tag_ids`, `_tag_list`)" becomes "under the header cache's key: per answer, by the digest of the context's key, its `ContextRecord::digest` and the snippet, its types, written by `write_type` with header tags by their index in the asking module's section (`ContextRecord::tags`)".

### `ARCHITECTURE.md`, item 7 (line 11)

"the header cache keeps (`place` lines, and a line per member with its place, `read_tag_fields`)" becomes "the header cache keeps (each `tag` line, and a line per member with its place, `read_tag_fields`)".

### `.agents/ssot/c-headers.md`

- Plan choices, a new bullet: "Header cache sections (`plans/implemented/per-context-header-cache.md`, 2026-12-04; plan choices, open to change): one section per distinct module C file, with its own files and their digests, its tags as its parse meets them with the members and enum type it reads, its types, names and macros; sections read in module order, so their tags register as their parses would; a run that parsed a C file writes the file again with this run's sections only; the answers cache keeps each answer under its C file's digest (`ContextRecord::digest`); the cache files are read with `std::from_chars`, not `std::istream`."
- Known gaps (line 41): "and any change the cache depends on reads every context again." becomes "a change of libclang, the cove executable or libclang's flags reads every context again, and any other change the contexts that read the changed file or whose header list changed; `main`'s C file holds every header of the program, so it is read again at any header edit or new `import c`."
- Known gaps (line 42), the bullet "The cache does not notice a header that would now be found where none was before …" gains at its end: " `tests/project/test_c_header_cache.sh` relies on it to tell a C file read from its section, and an answer kept under its C file, from ones read and asked again (the user's decision, 2026-12-03), so closing this gap rewrites that case."

### `NOTES.md` (line 49)

"the header cache (`<c dir>/cove-c-headers.cache`) is all or nothing: editing any header, or changing a module's header list, reads every context again, and a header that appears earlier on the search path is not noticed;" becomes "the header cache (`<c dir>/cove-c-headers.cache`) misses per module C file, but `main`'s holds every header, so it is read again at any header edit, and a header that appears earlier on the search path is not noticed;".

---

## Potential Challenges

- **Contexts must be read in module order.** `load_context` runs inside `read_exports`, never before the module loop, so the tags register in the order a full parse registers them. Do not move it into `load_cache`.
- **`_record->tags` grows while a struct's members are read.** `collect_fields` calls `tag_of`, which appends to it. Keep the index, not a reference, across that call, as the snippet does.
- **`_record` is set through the whole context parse,** the probe parse of `read_macros` included, and null for questions. A tag a probe's type names belongs to the context's section.
- **An enum's integer type must be known when its tag registers.** `tag_of` computes it before `register_tag`, and `context_section` writes its `type` line before the `tag` line; it never names a tag, so that order always works. A too-large enum's type is the flag, not a type line, as `write_type` keeps no reason.
- **A lambda whose branches return `nullptr` and a `TagInfo *`** does not compile without `-> TagInfo *`.
- **`_cache_text` must outlive `_sections`,** which view it. Both are members of the reader, which lives for the run (`CReader::State`).
- **Words end at the same characters as for `std::istream`** (`WHITESPACE`). No word in the caches holds such a character, since paths, USRs, names and definitions are read with `line()`.
- **Two tag keys may share a TagInfo.** `tag_ids` in `context_section` and `find` in `encoded` take the first `MetTag` for it, and `tag_at` gives the same TagInfo back.
- **A question's parse may meet a header tag its C file's parse did not.** Its answer is then kept for the run only, as today for a tag no context met.
- **A cache from before this change** has another key, as the key's text changes. It is read as missing and written again on the first run; so is the answers file.
- **The always-collected members** cost a little on a cold run of a program with many contexts (std's tests: 36 tags in 31 contexts). The parse they sit beside is about 22 ms per context.

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `HeaderReader` ([:271](src/sema/c_headers.cpp#L271)), `read_declaration` ([:969](src/sema/c_headers.cpp#L969)), `record` ([:1039](src/sema/c_headers.cpp#L1039)), `note_contents` ([:1173](src/sema/c_headers.cpp#L1173)), `read_macros` ([:1627](src/sema/c_headers.cpp#L1627)), `tag_of` ([:1783](src/sema/c_headers.cpp#L1783)) and `collect_fields` ([:1858](src/sema/c_headers.cpp#L1858)), `read_exports` ([:2117](src/sema/c_headers.cpp#L2117)) and `context` ([:2172](src/sema/c_headers.cpp#L2172)), `parse` ([:2242](src/sema/c_headers.cpp#L2242)), the cache functions ([:2308](src/sema/c_headers.cpp#L2308) to [:2780](src/sema/c_headers.cpp#L2780)), `assert_file` ([:2794](src/sema/c_headers.cpp#L2794)), `ask`, `encoded`, `decoded`, `load_answers` and `save_answers` ([:3160](src/sema/c_headers.cpp#L3160) to [:3395](src/sema/c_headers.cpp#L3395)), `CReader::read` ([:3647](src/sema/c_headers.cpp#L3647)).
- [plans/implemented/c-header-cache.md](plans/implemented/c-header-cache.md): the cache's format and its Implementation Notes (first-line digest, per-file digests, the tag reached through two USRs).
- [src/backend/cc.cpp](src/backend/cc.cpp): `object_is_stale` and `input_digest`, the precedent of a unit checked on its own inputs.
- [tests/project/test_c_header_cache.sh](tests/project/test_c_header_cache.sh), [tests/project/test_c_probe.sh](tests/project/test_c_probe.sh), [tests/project/test_enum_types.sh](tests/project/test_enum_types.sh) and [tests/project/lib.sh](tests/project/lib.sh).
- [tests/run/c_tag_definitions](tests/run/c_tag_definitions): two definitions of one tag and a declared-only one, the new test's `mixed` case.
- [.agents/ssot/c-headers.md](.agents/ssot/c-headers.md): the C tags plan choice (one TagInfo per definition, the first of a kind and name shared) and the search-path gap.

---

## Non-Goals

- **Sharing name records between sections.** Std's 31 contexts hold 29,477 name records, of which 1,955 differ, but a section must stand alone to be checked alone.[^dedupe]
- **A check by size and modification time.**[^stat]
- **A smaller C file for `main`.** That `main`'s C file holds every header the program imports is the language's rule (spec 2.4, c-headers.md), and it is why the GTK case keeps its cost.[^main-context]
- **Freeing the program at exit, index writing, and the MCP server's build.** These are `plans/check-speed-ups.md`'s, which does not touch `src/sema/c_headers.cpp`.
- **One staging of the module's C file**, which [research/c-oracle.md](research/c-oracle.md) recommends. `ContextRecord::digest` is one value per C file that such a staging can key on, so the two do not conflict.
- **Keeping the sections of C files this run does not have,** as for a variant read before. A run that parsed a C file writes only this run's sections, so the file never grows past the program.
- **Fixing the predefined macros' fidelity.** A cache hit gives them only `function_like`, as today.
- **Closing the search-path gap** (c-headers.md). The new test relies on it, by the user's decision.

---

## Addendum: Measurements

`build/release/cove` (built after f9626f57) has no symbol table, so perf cannot name its functions. The table and the profiles use a release build of the same commit made in the worktree with `make PROFILE=release -j4 CXXTIDY=true`, run one at a time:

```sh
S=<scratch directory>
export XDG_CACHE_HOME=$S/xdg COVE_HOME=$HOME/cpp/covelang/lib
C=<worktree>/build/release/cove

# bench.py N PRE CMD...: the median of N runs of CMD after a warm-up run, running the shell command PRE before each,
# timed with time.perf_counter, as WSL2's wall clock steps back.
python3 $S/bench.py 10 "" $C check --tests --index                                                  # std copy, warm
python3 $S/bench.py 3 "rm -rf build" $C check --tests --index                                       # cold
python3 $S/bench.py 5 "rm -f build/debug-test/c/cove-c-headers.cache" $C check --tests --index      # libclang only
python3 $S/bench.py 5 "rm -f build/debug-test/c/cove-c-macros.cache" $C check --tests --index       # answers only
python3 $S/bench.py 4 "bash $S/toggle_iso.sh source/arena_only.cove" $C check --tests --index       # one change
python3 $S/bench.py 4 "bash $S/toggle_cove_import.sh source/types_test.cove" $C check --tests --index
```

`toggle_iso.sh` adds `import c "iso646.h";` as the file's first line, or removes it when there. Each run then misses, as the cache holds the other variant. `iso646.h` is used because `std::libc` already imports `stdint.h`, and a header already in a C file adds nothing to it. `toggle_cove_import.sh` adds or removes `import std::io;` after the license header. `toggle_comment.sh` appends or removes `// toggled` in `own.h`, and `toggle_import.sh` toggles `import c "stdint.h";` in `other.cove`. `q`'s `own.h` declares `static inline int own_value(void) { return 0; }`, so that `cove build` links.

Deleting only the header cache keeps the answers: the rewritten file is byte-identical, so its digest, the answers file's key today, is the same. That column is libclang's parse alone; the answers column is the questions alone.

| Program | Warm | Header cache deleted | Answers cache deleted | Cold | One change |
|---|---|---|---|---|---|
| std's tests, 31 contexts, 82 files | 192 ms | 868 ms | 308 ms | 990 ms | 983 ms, 954 ms |
| `q`, 12 contexts, 81 files | 66 ms | 297 ms | 116 ms | 334 ms | 351 ms |
| `q1`: `std::libc` and `own.h` only, 2 contexts | 48 ms | 151 ms | | | |
| GTK, 1 context, 772 files | 158 ms | 1,754 ms | | 1,811 ms | 1,708 ms |

`q1` puts a libc-sized C file at about 103 ms of libclang. That is what a per-context miss pays for `main`'s C file in `q`, against about 230 ms for all 12 today. Since clang-only, a GTK miss no longer runs the enum probe (2.8 s of the 4.4 s measured on 2026-12-03); what remains is libclang's parse of the GTK headers.

Profiles: `perf record -e task-clock:u -c 100000 --call-graph dwarf --user-callchains` (the perf of `linux-tools-6.8.0-151`, as the WSL kernel has none), with samples grouped by the outermost matching frame.

| | std's tests, warm | GTK, warm |
|---|---|---|
| samples (0.1 ms each) | 1,534 | 1,075 |
| `CReader::read` | 42.1 % | 70.0 % |
| `load_cache` | 27.5 % | 60.8 % |
| in it: `operator>>`, `num_get`, `getline`, `istringstream`, the three word helpers | 17.7 % | 35.7 % |
| in it: `read_file`, `text_digest`, `files_digest` | 2.6 % | 6.0 % |
| `merge` of `CDeclarations` in `CReader::read` | 8.7 % | 0.7 % |
| `Program::~Program` | 8.0 % | 9.9 % |

A standalone tokenizer over the cache files, all words, numbers by value (`clang++ -O2`): std's 4.70 MB, 0.99 million words, 36.6 ms with `std::istringstream` and 5.3 ms with `std::string_view` and `std::from_chars`; GTK's 7.48 MB, 1.34 million words, 51 ms and 8.1 ms; `q`'s 1.35 MB, 11.5 ms and 1.6 ms.

The std cache's 31 contexts hold 20,668 `macro`, 6,268 `value` and 2,541 `typedef` lines: 29,477 name records. Without their entry index, 1,955 differ.

---

## Notes

[^answers]: The answers cache was keyed on the digest of the whole header cache file, because that digest was the only value that changed when a header's text changed. Once the global key covers only libclang, cove and its flags, it no longer changes with a header, so an answer about a macro call whose header changed would be served stale; `tests/project/test_c_probe.sh` (a header's edit asks again) fails in that state. `ContextRecord::digest` is one digest per C file, which is the real dependency of an answer about it: its key, its files' texts, and the global key. A question asked for a module whose C file is empty depends only on the prelude, the snippet and the global key, and gets an empty digest. Before clang-only, two more caches (`cove-c-probe.cache`, `cove-c-enums.cache`) were keyed the same way; clang-only removed both, as libclang now answers the names question through `ask` and reads a header enum's type with its declaration.

[^exact]: A section holds what its context's parse gives, which depends only on libclang, the executable, the flags (the global key), the context's key and the contents of the files its parse read. A section is read only when all of these are as they were. The one thing a section's reading shares with other contexts is the program's tag table. Contexts are read in module order, each registering its tags as its parse would (`register_tag`), so the table ends as a full parse leaves it. The `mixed` test case checks this against a cold run on the test with two definitions of a tag and a declared-only one.

[^budget]: The 2026-12-03 version of this plan had 160 code lines and 250 in all, which the user accepted. Since then clang-only removed the C compiler's two answer caches and `enum_context`, which took about 17 of its lines (the probes' digests and the smallest-C-file choice), and moved a header enum's type into `tag_of`, which adds about 8 here (the integer type and the too-large flag on each `MetTag` and `tag` line). `Context::digest` became the private `ContextRecord::digest`, as only `c_headers.cpp` reads it now. The budget is lowered by 10 accordingly.

[^binary]: The release binary in the main tree has no symbol table (`file` reports no section header), so perf cannot attribute its samples. A release build of the same commit with symbols, made in the worktree without the clang-tidy pass, gave the table and the profiles. The main tree's binary was timed only while that build ran, 15 to 30 % slower, so its numbers are not used.

[^main-context]: `Program::c_headers` ([src/modules/module_graph.cpp:649](src/modules/module_graph.cpp#L649)) gives a module the headers of every module it imports, then its own; export-lines changed what a module sees and passes on, not its C file. `main` imports everything, so its C file changes with every header edit and every `import c`, and it is the largest. In `q`, a comment in `own.h` makes today's run parse 12 C files and ask every question again (351 ms). After this plan it parses `main`'s, about 103 ms of libclang by `q1`, and asks `main`'s questions again, at most the 50 ms all of `q`'s questions take: about 0.2 s. In std's tests, every test file is a root of its own, so an edit reaches only the C files of the module that changed and of the test files that import it: `arena_only.cove` is imported by `mem/arena_test.cove` alone, 2 C files of 31. In the GTK program, `main` reads `gtk/gtk.h` itself, so adding `stdint.h` to `other` changes the GTK C file, which must be parsed again (1.6 s); a C file that changed must be read again.

[^order]: Reading each context where `read_exports` would parse it keeps one order for both, the module order of `CReader::read`'s loop. Loading every valid section first, as today's `load_cache` loads everything before the loop, would register the loaded contexts' tags before the parsed ones'. That changes which definition of a USR is the shared tag, and which definitions a declared-only tag lists, whenever a parsed context comes earlier in module order than a loaded one. `Program::modules` is in discovery order, `main` first, so a prefix of loaded contexts followed by parsed ones is not the common case either.

[^rewrite]: Writing the whole file again on any parse keeps one writer and one format, and the file never holds a section the program no longer has. The alternative, keeping old sections and appending new ones, needs pruning and makes the first-line digest cover text this run never checked. Writing costs only on a miss: about 7.5 MB for GTK, a few tens of milliseconds, against a parse of more than a second.

[^replay]: The missing information was where a context's results come from. Its names and types come from its own parse, but its tags partly come from whichever earlier context built them first. Recording each context's tags with its own members and enum type makes a context's results a function of its own C file. One function, `register_tag`, then makes the program's table from those records, whether they come from a parse or a section. The other options were these. Recording only the tags a context built, and making a section depend on the sections that built the rest, needs a dependency graph between sections. Storing the program's TagInfo members in every section is wrong where one definition reads differently in two C files, as a member whose typedef a macro decides: the section would hold another C file's reading once that C file is gone. Reading the members again costs little next to the parse. The enum type keeps today's rule that the first registration sets it, and a too-large enum is a flag because `write_type` writes no reason.

[^reader]: Measured: `std::istream` extraction is about 18 % of a warm std check and 36 % of a warm GTK check (`## Addendum: Measurements`). A tokenizer with `std::from_chars` reads the same files 6 to 7 times faster. Keeping the line format means the change can be checked on its own (step 2) before the sections change the layout, and the answers cache, which shares `read_type`, needs no format change. A binary format would save more, but it needs explicit lengths and versions, and the reasons of `plans/implemented/c-header-cache.md` for text stand.

[^stat]: Reading and digesting the listed files is 2.6 to 6 % of a warm check (`## Addendum: Measurements`). The project compares contents, not times (`plans/implemented/incremental-staleness.md`), because WSL2's clock steps back and an edit within the clock's resolution keeps the time. A check by size and time would save at most about 6 ms here, and it would add a case where the cache serves an edited header without saying so. The cornerstones rule that out. The gaps c-headers.md lists, a header newly found earlier on the search path and `CPATH`, are neither better nor worse: each section is checked on the same files as before.

[^dedupe]: Std's sections repeat each libc name about 15 times. A shared record table would cut std's file to about a tenth, but a section would then depend on records written for other sections, and it would need its own indexes, about 30 to 40 more lines. With `Words`, reading std's name records takes a few milliseconds plus the map insertions, which a shared table would not save, as every context still needs its own maps.

[^own-lines]: Since `plans/implemented/supported-c.md`, a module's own preprocessor lines are no part of the C file libclang reads (`HeaderReader::context`'s comment, [src/sema/c_headers.cpp:2167](src/sema/c_headers.cpp#L2167)), so they are no input of the cache. `docs/build.md` still lists them. The rewrite of that list drops the bullet.

[^superseded]: The 2026-12-03 version of this plan asked a header enum's type after the smallest C file that reads its file, the user's decision of that day, so that an edit of a header elsewhere kept the answer. clang-only (2026-12-04) superseded it: libclang reads a header enum's type with its declaration (`clang_getEnumDeclIntegerType` in `tag_of`), so no question is asked and no C file is chosen. The enum type now travels with the tag in each section (the `tag` line). The same merge removed the `--cc` option, so the old test's logging C compiler and its `grep -c b_mode probe-log` check have no counterpart; the `split` case shows a kept answer through the same search-path gap instead (`dup_new`).

## Implementation Notes

1. The plan's `save_cache` wrote the `pmacro` lines in the order of `Program::predefined_macros`, an unordered map. A run that loads the `pmacro` lines first and then parses a C file inserts them in another order than a run that only parses, so the existing case "a cache that was edited or cut short ... writes the same cache" failed: the rewritten file listed them in another order. `save_cache` writes them by name, through a `std::set` of their names (6 lines). Invariant: the `pmacro` lines' order depends only on the macros, so a run that parses every C file writes the bytes a cold run writes. It does not hold for a whole file written by a run that read some sections: a loaded section's names go back into `CDeclarations`' unordered maps in file order, so that section may be written again with its `typedef`, `value`, `macro` and `ctag` lines, and the `type` lines and ids they give, in another order. The file is as valid and gives the same results; only its bytes differ from a cold run's, which no test or reader depends on (audit round 1).
2. The plan moved setting `Program::c_headers_digest` from `save_cache` to `load_cache`. The old `save_cache` left it empty when the cache's directory cannot be made (`ec`), which kept the answers cache off; with the plan's code `save_answers` would have tried to write in that directory and failed the run. `save_cache`'s `ec` branch sets it to "" again (1 line), as before.
3. `parse`'s two loops over the files name their variable `read`, as `file` shadows the parse's own `file` (clang-tidy's `-Wshadow`). `_parsed_any` sits with the other `bool` members, as clang-tidy's padding check rejects it after `_assert_files`.
4. Step 2's three `in.read(…)` calls of more than 120 columns are wrapped, as the conventions' width asks.
5. Step 5's check `grep -n 'reads every context again' .agents/ssot/c-headers.md` prints the known-gaps line: the plan's own new text for it says "a change of libclang, the cove executable or libclang's flags reads every context again". That line also takes a `;` before it, as the sentence it ends ran on from "(about 37 ms for `std::libc`)".
6. The size formula is run against the branch's start point, `07ff31e1` (`feature/check-speed-ups`), not `main`, which lacks the speed-ups this branch is based on.
7. Size: `src/` adds 597 lines and removes 364, net 233 against the budget's 235, and net 138 code lines against 150. The run first ended at net 244; the orchestrator then shortened six comments (`Words`, `Words::read`, three in `tag_of` and `context_section`, one in `read_exports`) to come within the budget.
8. Timings (step 6), release builds of the start point (`07ff31e1`, built from `git archive`) and of this branch, each on its own copy of each project with its own `XDG_CACHE_HOME`, medians after a warm-up run, `## Addendum: Measurements`' commands: std's tests warm 182 ms before, 150 ms after; `import c "iso646.h";` toggled in `arena_only.cove` 968 ms, 281 ms; `import std::io;` toggled in `types_test.cove` 962 ms, 247 ms; cold 968 ms, 1,009 ms (the always-collected members and the rewritten sections, Potential Challenges); `q` warm 70 ms, 60 ms; a comment toggled in `own.h` 345 ms, 136 ms; GTK warm 150 ms, 114 ms; `import c "stdint.h";` toggled in `other` 1,758 ms, 1,762 ms, the plan's known limit, as `main`'s C file is the GTK one. Every target of `## Verification` is met.
9. The checks by hand: a copy of the release `cove` with one byte appended, run after the original on a warm `q`, rewrote the cache and took 0.34 s, a cold run's time, and the next run took 0.06 s. Over the 400 cases of `tests/run`, `tests/diagnostics` and `tests/errors` (with each `flags` file), `cove emit` cold and then warm gave the same C, stderr and exit status in every case, and for the 82 cases with a header of their own, a run after a comment appended to it, reading the other sections, gave what a cold run of the edited case gives.
10. Audit round 1, advisory fixes taken with the notes: the `encoded` doc comment and the lines over 120 columns of `decoded`, `context_section`'s two comments and the test's double blank line, and a doc comment on each `Words::read_one`, which the conventions ask for. Not taken: the `mixed` case does not tell a load-order bug apart, as `main`, first in module order, is parsed again at every edit (the structure keeps the order, `read_exports`), and `word_parts` resembles `split` of `src/sema/query.cpp`, a file-local helper of another file.
11. Audit round 2, advisory fixes taken: notes 1 and 7 say exactly which lines a rewritten section may reorder and what the lines over the budget are, the integer `Words::read_one`'s doc comment says what `std::from_chars` accepts, `load_answers`' doc comment is wrapped, and `save_cache` pipes the macros into `std::views::keys`, as the rest of the file does.
