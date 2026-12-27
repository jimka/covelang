# Lost writes — Implementation Plan

## Overview

Two bugs of the third analysis ([research/compiler-review-3.md](../../research/compiler-review-3.md), B1 and B2) lose or garble what cove writes. A text with a line break shifts the fields of a header cache file ([src/sema/c_cache.cpp](../../src/sema/c_cache.cpp)), and a failed write counts as success ([src/support/source.cpp](../../src/support/source.cpp)), after which `cove fmt` has emptied the source.

Budget: 60 added lines in `src/`, comments and blank lines included.

## Architecture Decisions

### Every text of the cache is escaped where a line is written and read

`escaped_field` (`src/support/diag.cpp`), by which the index already writes a text that may hold a line break, writes a backslash, line break and tab as `\\`, `\n` and `\t`. Every free text of a cache file goes through it: `FieldWriter::line`, a type's spelling, and the lines of lookups, files, tag keys, C files, unreadable lines and the assert file. `Words::line`, the one function that reads a line, undoes it with a new `unescaped_field`.

A macro's pasted operands (`CName::pastes`) are free text too, as in `L ## "a b"`, but are written as a word, which a space ends. They become a list of lines, and their own `to_word` and `from_word` go away.

The names file of `cove check --names` holds stamps, a line each with tab-separated parts. Its subjects and the parts of `HeaderReader::lookups` are escaped the same way.

### Old cache files need no mark

A cache file's name holds the digest of the cache key, and the key holds the build ID of cove (`reader_identity`). A cove with the new format never opens a file of the former one.

### Two ways to write a file

| Function | For | How | On failure |
|---|---|---|---|
| `write_file` | what every build can write again | in place, as today | error; the file may be cut short |
| `write_source` | the user's files: `cove fmt`, `cove init` | a file beside it, then a rename | error; the file is as it was |

Both close the file before they judge the write, and the error gives the system's reason. `write_source` follows a symbolic link, keeps the mode and, where the system allows it, the owner, and refuses a file that may not be written. The temporary file and rename are those `write_cache_file` uses today; they move to `replace_file`, which both call.

A directory that takes no new file is an error, and the source is untouched.[^directory] A hard link to the source keeps the old text.

`main` checks stdout once, as it ends, for every command that prints.

## Ordered Implementation Steps

1. Test in `tests/project/test_c_header_cache.sh`, seen to fail; then `unescaped_field`, `Words::line`, the writers, `pastes`, the stamps.
2. Test in `tests/project/test_lost_writes.sh`, seen to fail; then `write_file`, `replace_file`, `write_source`, their callers, the `script` file of a run directory, and `main`.
3. `architecture/`, `.agents/ssot/`, `docs/build/`.
4. The user's decision on reading cold headers in several processes, in `.agents/ssot/c-headers.md`.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/support/diag.cpp`, `src/support/diag.h`, `src/support/source.cpp`, `src/support/source.h` |
| Modify | `src/sema/c_cache.cpp`, `src/sema/c_lookups.cpp`, `src/sema/c_reader.h`, `src/sema/module_names.cpp` |
| Modify | `src/format/format.cpp`, `src/project/init.cpp`, `src/main.cpp` |
| Modify | `tests/project/test_c_header_cache.sh`, `architecture/`, `.agents/ssot/`, `docs/build/` |
| Create | `tests/project/test_lost_writes.sh` |

## Expected Behaviour

| Input | Today | Expected |
|---|---|---|
| A macro whose `_Static_assert` text has a line break, second run | aborts | as the first run |
| `#define WIDE L ## "a b"`, second run | `'WIDE' is not declared` | as the first run |
| `cove check --names` with a header directory whose name has a tab or line breaks | a child process aborts | the names |
| `cove fmt` on a full disk | status 0, source emptied | error, source unchanged |
| `cove emit`, `cove build` on a full disk | status 0 for `emit` | error |
| `cove init` on a full disk | an empty `cove.project` | error, no file |
| `cove check --index >/dev/full` | status 0 | error |

## Verification

The two project tests, the checks of the header cache, index, format, init and query, generated C and index compared with the start point's compiler, and the CPU time of a cold and a warm `cove check --tests` and of `cove emit` in a copy of `tests/std`.

## Non-Goals

- Flushing to the disk (`fsync`): a power cut is not a failed write.
- Paths with line breaks in the build's own records, such as `obj/objects`: a depfile cannot name such a path either.

## Implementation Notes

- **Size (plan choice, pending review).** The branch adds 155 lines in `src/` and removes 89, against a budget of 60 added. The removed ones are mostly code that moved or was replaced: `pastes`, the rename of `write_cache_file` and the head of `main`. The net growth is 66 lines.
- **A run directory's `script` file.** `cove run` on a file builds in a temporary directory when that file cannot be written, as it does when the directory cannot be made.
- **`cove fmt` lists only the files it wrote.** It listed a file before it knew whether the write succeeded.
- **From the audit.** One round found nothing blocking. Of its advisories, four were fixed: a symbolic link that leads nowhere is an error instead of being replaced by a file, the mode and owner are set only where they differ, `cove init` writes `cove.project` last so that a failed one can run again, and `docs/build/compiling.md` no longer says that a cache file cut short stays. Left: for a moment the new file has the mode that any new file gets, before it takes the source's.

## Notes

[^directory]: Writing in place there would risk the text for a case that is rare. gofmt refuses such a file too, as it cannot make its backup.
