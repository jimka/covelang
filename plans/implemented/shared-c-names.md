---
depends-on: [c-name-lookup]
---

# Shared C Names — Implementation Plan

## Overview

A module's C file is the text of its own `import c` headers and those of the modules it imports. Cove keeps, for each C file and each header line in it, a full copy of every C name that the line's files declare. Modules read mostly the same headers, so std's tests hold 365,549 records, in memory and in the cache, of which 14,943 differ.

This plan stores what one header file declares once, as a **part**. A C file becomes a list of parts, each with the header lines that reach the file. Parts are immutable and are found by the digest of their text, in memory and as files in the cache directory. libclang's parse, a read of the cache, and the cache itself all use this one structure.

The work is in [src/sema/c_headers.cpp](../src/sema/c_headers.cpp) and [src/sema/c_headers.h](../src/sema/c_headers.h), with one reader each in [src/sema/names.cpp](../src/sema/names.cpp) and [src/sema/index.cpp](../src/sema/index.cpp), and a field in [src/program.h](../src/program.h). Line numbers are those of `feature/c-name-lookup` at c17db205, the base.

**Size budget (hard), `src/`:** at most **480** added lines, and at most **130** more lines added than removed. All lines count: code, comments, blank lines and lines with only a brace. If a limit is passed, stop and report.[^size]

**Targets**, on `cove check --tests` in a copy of `tests/std`, release build:

| | Base | Target | Estimate |
|---|---|---|---|
| Resident memory, warm cache | 510 MB | below 350 MB | 300 MB[^memory] |
| Live heap for C names | 223 MB | below 25 MB | 13 MB |
| Time, warm cache | 0.99 s | not higher | 0.5 to 0.6 s[^time] |
| Time, cold cache | 13.4 s | not higher | the same or a little lower |
| Cache directory | 79 MB | below 15 MB | 9 MB |

---

## Measurements

Base, release build, a new cache, 98 distinct C files:

| Live heap at the peak, by function | MB |
|---|---|
| `read_entries` | 155 |
| `place_file` | 27 |
| `Words::line` | 23 |
| `word_parts` | 18 |
| everything else, mostly the AST | 199 |
| **Total** | **422** |

The sections were then read with each type and tag number replaced by what it stands for, and grouped by the file that declares each name:

| | Copies | Distinct |
|---|---|---|
| Name records | 365,549 | 14,943 |
| Files per C file, summed | 9,608 | 485 parts, holding 19,777 records in 4.5 MB of text |
| Members of tags | 15,884 | 632 |

A part differs between two C files only where the header does mean something else there. `unistd.h` has 4 forms and `bits/typesizes.h` 69 small ones; almost every other header has one.

---

## Architecture Decisions

### The unit that is shared is one file's declarations

A part holds what one file of a C file declares: its typedefs, values, macros, replaced macros and tags, as one `CDeclarations`. The lines that reach the file are not in the part. They belong to the C file (`CPart::reach`).

This is the model the parse already has: `entries_of` looks up the lines of a file and copies the name into each. The copy goes; the lines stay.[^unit]

Example. `a` imports `<stdio.h>` and `<fcntl.h>`, `b` imports only `<fcntl.h>`:

| C file of | Part | Reached by lines |
|---|---|---|
| `a` | `stdio.h` (digest 11) | 0 |
| `a` | `fcntl.h` (digest 22) | 1 |
| `b` | `fcntl.h` (digest 22, the same object) | 0 |

### Two parts are the same when their text is

A part is written as text that depends on nothing outside it: types are numbered within the part, names are sorted, and a tag is named by its key (`tag_key`: libclang's USR, with the place for a definition). Its identity is the digest of that text.

So every difference in meaning is a difference in the text. That covers another type or macro value, `system`, a place, a name that a conditional skipped, and a macro that C no longer reads (`replaced`). It also covers a tag that one C file defines and the other only declares. No list of "what counts" is kept anywhere, and no records are compared.

| Two C files read `x.h` | Parts |
|---|---|
| with the same text and the same macros before it | one |
| one with `#define WIDE` before it, so that `typedef long W;` replaces `typedef int W;` | two |
| one where a later header redefines its macro `LIMIT` | two: `LIMIT` is in `macros` in one and in `replaced` in the other |
| one where `struct S`, which `x.h` only declares, is defined by another header | two: the tag's key has a place in one |

The digest is `text_digest`, 64 bits, which already names the cache's files.

### `Program` owns the parts

`Program::c_parts` maps a digest to its `CDeclarations`. The program outlives the reader, and `CName` pointers are kept in the AST until the end (`NamePath::c_decl`). The tags as the parse met them (`MetTag`) stay private to `HeaderReader`, in a map from the part.

### A line's name comes from the last file that has it

A line may reach two files that both declare a name. Today the later declaration overwrites the earlier one in the line's entry. With parts, both exist, so an order decides: `Context::parts` is in the order in which the reading of the files ends, and the last part that a line reaches wins. That order is a walk of the include graph, a file after those it includes; a file read several times counts from its last end.

| Program | Line reaches | Winner |
|---|---|---|
| `stdio.h` and then `fcntl.h` define `SEEK_SET` alike | both | `fcntl.h`'s |
| the same | `stdio.h` only | `stdio.h`'s |
| `mm_malloc.h` includes `stdlib.h`, and both declare `posix_memalign` | both | `mm_malloc.h`'s |

These, and clang's `smmintrin.h` and `avx512fintrin.h`, are the pairs that show in the measured sections, and one order fits them in every C file.[^order]

### One function answers "which line has this name"

`Context::holders(key)` gives, per line in order, what the line has under the key. It holds the three rules that the entries encode today by where a record was put:

1. A name that starts with `__`, or a tag of such a name, belongs only to the line that first brought its file (`CPart::first`).
2. The last part of a line wins, per kind.
3. A line whose files have a macro that C reads has no `replaced` record.

`Context::names`, `Context::hidden`, `Context::entry` and `Context::entries` are removed, so that no reader can ask by entry.[^index]

### Names a header has only when read alone are a part too

`give_alone_names` gives a line names that a conditional skipped there. It puts them in a new part that only this line reaches. The command line's macros and clang's own typedefs are parts whose only line is `COMMAND_LINE` or `CLANG_OWN`. There is no second mechanism for exceptions.

### The cache has one file per part, and a section names its parts

The cache directory gets files `<digest>.part`. A `.section` file keeps what is of one C file: lookups, files, reliance and the list of parts with their lines. An `.answers` file is unchanged.

- **A header changes:** the C files that read it are parsed again, as today. Their parts for all other headers have the digests they had, so they are the same files and the same objects in memory.
- **Parallel processes:** a part's name is the digest of its content, so two processes that write it write the same bytes. The write is through a temporary file and a rename, as today. No lock is needed.
- **Order of writing:** a run writes its parts first, then the sections that name them.
- **Pruning:** a run writes every part of each C file it parsed, also one that is already there. So a part is never older than a section that names it, and pruning by age removes sections before their parts.
- **A part that is missing or damaged:** the section is not used, the C file is parsed, and both are written again. This is decided before anything is registered.

A part's text starts with the cache's key, so builds with other flags or another cove do not share parts.[^key]

### An intended change of the index

`cove check --index` writes a `cdoc` line for each place where a header declares a documented name. A declaration that a later file repeats was dropped where every line reached both, and so was one that a macro of another file hides. Both now exist, so the index may gain `cdoc` lines for such places. They are correct, and no line changes or goes. Everything else stays byte-identical.[^cdoc]

---

## Internal Structure

In [src/sema/c_headers.h](../src/sema/c_headers.h), replacing `names`, `hidden`, `entry` and `entries` of `Context` (line 177):

```cpp
/** A header line that reaches a file of a C file, or an ExtraEntry after them; `hidden` where it does not make it visible. */
struct CReach {
    uint32_t line = 0;
    bool hidden = false;
};

/** One file of a C file: what it declares there, shared by every C file that reads it so, and who reaches it. */
struct CPart {
    const CDeclarations *names = nullptr;  // in Program::c_parts
    std::vector<CReach> reach;             // by line; none for a file that only `__` names or tags are kept of
    uint32_t first = 0;                    // the line that first brought it, which alone has its `__` names
};

/** What one line of a C file has under a key: at most one record per kind, null for none. */
struct CHolder {
    CReach at;
    const CName *type = nullptr;
    const CName *value = nullptr;
    const CName *macro = nullptr;
    const CName *replaced = nullptr;  // null where `macro` is set
    TagInfo *tag = nullptr;
};

struct Context {
    std::vector<CPart> parts;  // in the order the reading of their files ended; the last that has a name gives it
    // relies, files, unreadable, predefined: unchanged

    bool has(const std::string &key) const;                       // any part
    std::vector<CHolder> holders(const std::string &key) const;   // by line, a line's visible one before its hidden one
};
```

In [src/program.h](../src/program.h), beside `c_contexts` (line 395):

```cpp
/** What each header file declares, once per meaning, by the digest of its text (HeaderReader::seal). */
std::unordered_map<std::string, CDeclarations> c_parts;
```

In `HeaderReader`:

```cpp
std::unordered_map<const CDeclarations *, std::vector<MetTag>> _part_tags;  // each part's tags, sorted by tag_key
std::map<std::string, std::string> _unwritten;       // parts of the C files parsed in this run: digest and text
std::deque<CDeclarations> _drafts;                   // the parts of the C file being read, until seal
std::unordered_map<CXFile, size_t> _draft_of;        // each file's index in _drafts, which is that in _out->parts
std::vector<MetTag> _met_tags;                       // the tags of the C file being read, in the order it met them
```

`ContextRecord::tags` becomes `std::vector<const MetTag *>`, still in the order the parse met them: the answers files number tags by it, and tags must be registered in it (`register_tag` treats the first definition of a USR differently from later ones).

Text of a part, whose digest is that of everything from the empty first line on, as `write_cache_file` computes it:

```text
<digest>
<the cache's key>
tags 1
tag 0 1 1 -1 0 0 0 7 8 - c:@S@tm        kind … underlying builtin or -1 … place, doc, USR; then its name and file
tm
/usr/include/x86_64-linux-gnu/bits/types/struct_tm.h
key c:@S@tm /usr/include/…/struct_tm.h:7:8    each tag a type or member names, numbered from 1
type …                                        as today, its tag field a `key` number
fields 1 11                                   as today: the tag's number in this part, the member count
value <type> …                                as today, without the entry's number
ctag <key number> struct tm
```

Lines a section gains in place of `tag`, `type`, `fields`, `ctag` and the name lines:

```text
part <digest> <first> <number of reaches> <line * 2 + hidden> …
tag <part's number in the section> <tag's number in the part>       in the order the parse met them
```

---

## Ordered Implementation Steps

Steps 1 to 5 change one structure, and the build compiles again after step 6.

1. **Types.** In `src/sema/c_headers.h`, make the changes of `## Internal Structure`. Add `Program::c_parts`. Change the comments of `CDeclarations`, `Context` and `ExtraEntry` that speak of entries. Implement `Context::has` and `Context::holders` beside `c_meaning` in `c_headers.cpp`: go through `parts`; where `names->has(key)`, take `{first, false}` alone if `is_reserved_c_name(key)`, else each of `reach`; find or insert that line's holder, sorted by line and then `hidden`; overwrite each kind the part has. At the end, clear `replaced` where `macro` is set.
2. **Parse into drafts.**
   1. In `parse` ([line 3446](../src/sema/c_headers.cpp#L3446)), after the calls of `attribute_files`, call a new `make_parts(includes, visible)`, where `visible` is a local `FileLines` in place of the member `_visible_lines_of`. It walks `includes.includes` from entry 0, depth first, each entry once, and lists the files as their entries end, a file at its last end. Files of `_lines_of` that the walk does not meet come first. For each file it adds an empty draft and a `CPart`. `first` is `_lines_of`'s line. `reach` is the visible lines and then the other reaching ones as `hidden`, sorted by line. For the in-memory file, and for a file whose `first` is `COMMAND_LINE`, `reach` is that line only. A last draft without a file is `CLANG_OWN`'s.
   2. Replace `entries_of` by `CDeclarations *names_of(CXFile file)`, the file's draft or null. Its callers `read_declaration` and `place_macros` lose their loops over entries. The rule for `__` names moves to `holders`.
   3. `read_macros` puts clang's typedefs in the `CLANG_OWN` draft.
   4. `rely_where_needed` goes through the parts that have the line in `reach`, hidden or not, and skips `__` names as today.
   5. `give_alone_names` asks `holders(key)` once per key: the line *has* a key when it has a visible holder; the record to copy is that of the first visible holder that has the kind, else of the first hidden one. It collects into a new draft with `reach = {{line, false}}` and `first = line`, and adds it as the last part if it is not empty.
   6. `tag_of` and `collect_fields` use `_met_tags` in place of `_record->tags` while a C file is read.
3. **Seal.** Add `seal(Context &)`, called at the end of `parse`, after `rely_where_needed` and after `_record->cached` is set. It gives each of `_met_tags` to the draft of the file its place names, or to a new part without `reach` if no draft is of that file. It drops drafts with neither names nor tags. For each other draft it writes the text (`part_text`), takes its digest, and moves the draft and its tags into `Program::c_parts` and `_part_tags` unless the digest is there. It then points `CPart::names` at the shared one and fills `ContextRecord::tags` from the shared tags. If the C file is cached, the text goes to `_unwritten`.
   `part_text` is the part of `context_section` that writes tags, members and names, with names and tags sorted, and `key` numbers in place of section tag numbers. `tag_key` becomes a member that writes the file with `place_word`, so that no key holds the generated C's directory.
4. **Read.** In `load_context`, after the checks of lookups and files: read the `part` lines; for each digest not in `Program::c_parts`, read its `.part` file into a local list, and return false if one is missing, damaged or of another key. Only then, in this order: read each new part's `tag` lines; go through the section's `tag` lines and call `register_tag` for each tag of a new part; read the rest of each new part (`read_part`, from today's `read_entries` and `read_tag_fields`), which finds a `key`'s tag in `_tags`. The section's remaining lines are read as today.
5. **Write and prune.** `save_cache` first writes each of `_unwritten` as `<digest>.part` and clears it, then the sections, whose `context_section` writes `part` and `tag` lines. Nothing is written before `save_cache`, as a run that fails leaves the cache as it was. Add `PART_SUFFIX` beside `SECTION_SUFFIX` ([line 49](../src/sema/c_headers.cpp#L49)) and to `prune_cache`'s list. Correct the number in `CACHE_LIMIT`'s comment.
6. **Readers.** Change each reader of the table below. Check: `grep -rnE '\.entry\(|entries\(\)|\.hidden\.|c_context->names|context\.names|_visible_lines_of|entries_of|_record->tags' src` finds nothing.
7. **Tests.** Extend `tests/project/test_c_header_cache.sh` with the rows of `## Expected Behaviour`. Its check for a string literal in `macro` lines reads `*.part` in place of the sections, and its loops that damage the cache's files damage the parts too.
8. **Documents.** See `## Documentation Impact`.

### Every reader of the changed structures

| Reader | Today | Then |
|---|---|---|
| `c_meaning` ([4864](../src/sema/c_headers.cpp#L4864)) | `add` per entry, `has` and four `find`s each | one `holders(key)`; the predefined macros are added as today |
| `owns` ([4987](../src/sema/c_headers.cpp#L4987)) | `names[i].has(key)` per own line | a visible holder at an own line |
| `each_own_key`, `c_keys` | `each_key(names[i])` | `each_line_key(context, line, add)`: the keys of the parts the line reaches visibly, a `__` key only at `first` |
| `check_listed`, `place_macros`, `declared_in_some_c_file` ([src/sema/resolve.cpp:965](../src/sema/resolve.cpp#L965)) | `Context::has` | the same call |
| `close_names` ([5161](../src/sema/c_headers.cpp#L5161)) | `entry(i).macros` | `macros` of each part |
| `CReader::read` ([5595](../src/sema/c_headers.cpp#L5595)) | every entry of every C file, for `c_macros` and `c_identifiers` | each of `Program::c_parts` once |
| `first_c_tag` ([src/sema/names.cpp:70](../src/sema/names.cpp#L70)) | `entry(i).tags` | `tags` of each part, C files in the order as today |
| `write_c_docs` ([src/sema/index.cpp:2709](../src/sema/index.cpp#L2709)) | every entry of every C file | each of `Program::c_parts` once |
| `encoded`, `decoded`, `ask` | `ContextRecord::tags` as values | as pointers, with the same numbers |
| `read_exports` | sizes `names` and `hidden` | sizes `unreadable`, and `relies` with it |
| `rely_where_needed`, `give_alone_names`, `read_declaration`, `read_macros`, `place_macros`, `tag_of`, `collect_fields`, `load_context`, `read_entries`, `read_tag_fields`, `context_section`, `save_cache`, `prune_cache` | | steps 2 to 5 |

These read other fields and do not change: `Context::files` ([src/modules/module_graph.cpp:836](../src/modules/module_graph.cpp#L836), [src/sema/index.cpp:2813](../src/sema/index.cpp#L2813)), `relies` ([src/sema/unused_imports.cpp:391](../src/sema/unused_imports.cpp#L391)), `unreadable` ([src/sema/names.cpp:193](../src/sema/names.cpp#L193)), `Program::predefined_macros` ([src/backend/emit_c.cpp:681](../src/backend/emit_c.cpp#L681)), and `AloneRead::names`, a `CDeclarations` of its own.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/program.h` |
| Modify | `src/sema/names.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `tests/project/test_c_header_cache.sh` |
| Modify | `docs/build/compiling.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/c-headers.md` |

---

## Expected Behaviour

All rows are for `tests/project/test_c_header_cache.sh`, with one project of three modules that share `shared.h`.

| # | Case | Expected |
|---|---|---|
| 1 | Two modules with different header lists both read `shared.h` | exactly one `.part` file has the names of `shared.h`; the run after it writes nothing |
| 2 | One of them reads a header with `#define WIDE` before `shared.h`, which declares `W` as `long` or `int` by it | two parts of `shared.h`; each module gets its own type for `W`, in a cold and in a warm run |
| 3 | `shared.h` only declares `struct S`, and another header that one module reads defines it | the module without the definition gets the incomplete type error, the other compiles, cold and warm |
| 4 | An edit of a second header that both read | no part of `shared.h` is added |
| 5 | A part is deleted, or a byte is added to it | the run gives the same output and writes the same part again |
| 6 | Two headers define `SEEK_X` alike, a module imports the first only, `main` both | the index gives each use the place its module's header lines give it: the first header's, and the later header's |
| 7 | Two processes start at once on an empty cache | the existing `emit_all` check; no `.tmp` file is left |
| 8 | The cache is off, by a flag that spells `__has_include` | same output, no cache file |

Cold and warm runs give the same generated C and the same index. The script compares the generated C already; row 6 compares the index too.

---

## Verification

Build the base in its own worktree, or use `.worktrees/c-name-lookup/build/release/cove` if it is still there.

1. **Same output.** Over `tests/std`, `tests/project/fixture`, and each `tests/run`, `tests/errors` and `tests/diagnostics` program, compare base and new: `emit` directories with `diff -r`, stderr with `diff`, and `cove check --index` with `diff`. Run each cold and then warm. Only added `cdoc` lines may differ, and only in the index.
2. **Memory and time.** `cove check --tests` in a copy of `tests/std` with `XDG_CACHE_HOME` set to an empty directory: one cold and three warm runs under `/usr/bin/time -f '%e %M'`, base and new in turn on a quiet machine. Then `du -sh` of the cache. Compare with the targets.
3. **Lookup cost.** `holders` asks each part, about 100 per C file, where the base asked each entry. The base makes about 5,500 `c_meaning` answers in this run, so the cost should stay below 50 ms. If the warm time is not at least 0.2 s lower than the base, profile before going on.
4. **Targeted checks:** `make test ONLY='project/test_c_header* project/test_index* project/test_check project/test_target_files run/* errors/* diagnostics/*'`.
5. **Debug build:** `make`, then `cove check --tests` in the copy of `tests/std` with `build/debug_checked/cove`, cold and warm, for pointers into drafts that were moved.
6. **Size:** `git diff --shortstat feature/c-name-lookup -- src`.

---

## Documentation Impact

- `docs/build/compiling.md`, "The C header cache": three kinds of files; what a part is; a header's change writes new parts for that header only; pruning; a missing part.
- `ARCHITECTURE.md`, stage 6: the paragraphs on `Context`, `ExtraEntry`, `entries_of`, the section format and `save_cache`.
- `.agents/ssot/c-headers.md`: a new entry, "Shared C names (user decision, 2026-12-25)": each record once, in parts by digest, and the plan choices of this document. Correct the entries "Header cache sections" and "Shared header cache", which name two kinds of files. No known gap closes. The gap on reading headers again when the cache cannot be used stays, as the parse of each C file does.

---

## Potential Challenges

- **Pointers into drafts.** `CPart::names` points at a draft until `seal`. `_drafts` is a `std::deque`, and `seal` sets every pointer again; nothing outside `parse` sees a `Context` before that.
- **Tag order.** Tags of new parts must be registered in the section's order and not part by part, or `types.tags()`, and with it the index, changes order. Verification 1 shows it.
- **A tag two keys share.** `part_text` finds a tag's key by its `TagInfo`; where two of `_met_tags` have the same `TagInfo`, the first counts, as in today's `context_section`.
- **Text that names the C file's directory.** Every file name in a part goes through `place_word`, keys included, or two programs never share a part. `test_c_header_cache.sh` checks this with `p1` and `p2`.
- **Two C files whose parts of one file differ only by an alone reading.** A header is read alone once in a run, and the tags it meets go to the C file being read then. The part may then have a second form, which costs memory and nothing else.

---

## Critical Files

- `src/sema/c_headers.cpp`: `parse`, `entries_of`, `place_macros`, `give_alone_names`, `tag_of`, `register_tag`, `load_context`, `read_entries`, `context_section`, `c_meaning`.
- `plans/implemented/c-name-lookup.md`: what `replaced` and `c_meaning` promise.
- `plans/implemented/shared-header-cache.md`: the precedent, files named by digest, written through a rename, with no lock.
- `tests/project/test_c_header_cache.sh`.

---

## Non-Goals

- **Parsing a header once per program.** libclang still parses each C file, as a header's meaning depends on what precedes it. The cold time stays about what it is.
- **Smaller records.** `CName` stays 320 bytes with its own strings. With 20,000 records that is about 12 MB.
- **The predefined macros and the file list of a section.** They repeat in each section, about 3 MB in all.
- **Parts shared between flags or cove builds.**
- **The AST's memory**, the largest user once this is done.

---

## Notes

---

## Implementation Notes

Two decisions differ from the plan. Both are choices of the implementation, pending the user's review.

- **A part holds names, not tags with their members.** The plan put `MetTag` in the parts, with tags registered in two phases. That version worked, but it was 694 lines added and 321 more added than removed, far over the budget. The tags with their members stay in the C file's section, in the order its parse met them, as before. A part names a tag by its key, on a `key` line, which `_tags` answers once the section's tags are registered. The members are few, 15,884 lines in all sections, so this costs about 3 MB of cache and no measurable time. `_part_tags`, `seal`'s tag phase and the pointers in `ContextRecord::tags` do not exist.
- **The last declaration wins by a count per name, not by the order of the parts.** The plan let the part whose reading ends last win. glibc's `signum-generic.h` defines `SIGIO`, and then includes `signum-arch.h`, which defines it again alike. C reads the second one, but the first file ends last, so 18 uses in std's index got another place. The order is a fact of a name, not of a file. `CName::order` is the number of declarations of its name that the C file has before it. `HeaderReader::record` counts it where the declaration is read, and it is part of the part's text. `CHolder::take` keeps the highest. The order of `Context::parts` no longer matters, and the walk of the include graph that the plan needed is gone.

A third point the plan did not see: `Context::holders` cannot ask every part. std's C files have about 100 parts, but one that includes `gtk/gtk.h` has about 800, and a check of 20 such modules with 800 small functions took 2.2 s of CPU time where the base took 1.3 s. The audit found it. `Context::by_key` is now a sorted list of each key's hash with the index of a part that has it, 8 bytes per key and part. The rule it keeps: every key of a part is in the list before `holders` is asked. Only three places give a context parts or keys, and each calls `Context::index`: the parse after its macros, `give_alone_names` for its own part, and `load_context`. `seal` changes where a part's names lie, not its keys or its index. `Context::has` is gone, so nothing else asks by scanning.

What remains is a cost per C file that the cache does not keep, such as one with GTK, whose headers test for others in a way that Cove cannot record. Each such C file takes about 0.09 s more to parse, probably for the text and the digest of its parts, which sharing needs. 12 modules with 12 different GTK C files take 12.1 s where the base took 11.0 s, and 309 MB where it took 458 MB.

Smaller things:

- `tag_key` writes the in-memory C file as `place_word` does, since its path holds the output directory, which a part's text must not.
- A file that declares nothing has a part too. All of them are one empty part, so no code drops them.
- `ContextRecord::macros` holds only the macros that no part has. `seal` removes the others, so a section's writer need not look for them.
- Two texts with one digest are not looked for, as the plan says: 64 bits over some hundred parts.

### Checks

The generated C, the diagnostics and the index were compared with the base compiler's, each with an empty cache and with a full one.

| Compared | Result |
|---|---|
| Every program of `tests/run`, `tests/errors`, `tests/diagnostics` and `tests/project/fixture` | identical, but for 151 `cdoc` lines added over 131 programs |
| `cove check --tests --index` on std's tests, 304,564 lines | identical, but for 6 `cdoc` lines added: `LLONG_MAX`, `isinf`, `isnan` and three of `signal.h` |
| Generated C and headers of std's tests, 321 files | identical |
| 8 sets of `-include`, `-imacros`, `-D`, `-U` and `--c-visibility` flags | identical |

Also checked: two processes started at once on an empty cache, which write one whole cache and answer alike; a part removed, damaged or cut short, and a section removed (`test_c_header_cache.sh`); a header changed between two runs; and a cache over its limit whose parts look older than their sections, as a clock that steps back may leave it. There the pruning removes the parts first, and the next run reads the headers again, answers alike and writes the parts anew.

| `cove check --tests`, std's tests, release build | Base | Now |
|---|---|---|
| Resident memory, warm cache | 510 MB | 307 MB |
| Resident memory, empty cache | 595 MB | 385 MB |
| Cache directory | 79 MB | 12 MB |
| CPU time, warm cache | 0.85 s | 0.52 s |
| CPU time, empty cache | 13.7 s | 13.7 s |
| CPU time, 20 modules that import GTK 3, which the cache does not keep | 1.27 s | 1.33 s |

[^size]: Estimate: types and `holders` 75 lines, `make_parts` 45, `seal` and `part_text` 120, reading parts 90, writing and pruning 20, readers 60, comments in changed functions 40; about 450 added. Removed: `entry`, `entries`, `entries_of` and its loops, the name and tag halves of `context_section` and `read_entries`, and the per-entry loops of the readers, about 340. Much of the added text is moved code.

[^memory]: C names take 223 MB of live heap for 365,549 records, about 610 bytes each. 19,777 records at that size are 12 MB, and the 9,608 parts' line lists about 1 MB. So the live heap falls by about 210 MB, from 422 to 212 MB. The base's resident memory is 88 MB above its live heap (code, libclang, allocator), which gives 300 MB. The target of 350 MB leaves room for that part being wrong. The heap was sampled with a preloaded allocator hook, the resident memory taken from `/usr/bin/time`.

[^time]: In a traced warm run, 60% of the time lay between opening the first section and the first answers file, which is the reading of the sections. The base reads, digests and splits 82 MB of text there; the new format has about 9 MB, over about 500 more small files. The trace slows file calls, so the estimate is rough.

[^unit]: Rejected: sharing single records through a table of all records. Reading a section would still go through 365,549 lines, so the time and the cache would stay as they are, and each C file would still need a map node per name, about 25 MB. Rejected too: sharing a whole header line's entry. `__` names belong to the line that first brought their file, so the entry of the same header differs from C file to C file.

[^order]: Today's rule is "the later declaration in the C file". The order of parts differs from it only where a file declares a name, then includes a file that declares it again, or where a pragma restores an earlier macro of the same tokens. Both records are then true declarations of the same thing, and only the place shown differs. An exact rule would need an order per name. The sections of the measured run were searched for pairs of files where one line's record hides another's: three pairs, and no C file where two pairs ask for opposite orders.

[^index]: A map from each name to its parts, per C file, would make `holders` one lookup. It would hold about 300,000 nodes again, which is what this plan removes.

[^key]: A part's meaning does not depend on the flags once it is text. But the text's format belongs to one build of cove, which the key holds, and one word that covers both is simpler than a second key. Debug and release builds of a program then keep about 5 MB each, where they keep 79 MB each today.

[^cdoc]: `write_c_docs` pairs places with documentation. An editor looks a place up from the record a use is bound to, so an extra place is never shown for another. Keeping the old set would mean asking `holders` for each documented name in each C file, or removing repeated declarations at the parse, about 15 lines for no reader's benefit.
