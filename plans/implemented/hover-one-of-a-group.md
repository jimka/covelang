# Hover Shows One Name of a Group — Implementation Plan

## Overview

A doc statement such as `[[doc(EACCES, …, EXDEV)]];` gives many C names one comment, and hover shows all of it for each name. After this change, hover, completion and `cove query show` show the text that holds for the whole group and the hovered name's own paragraph. The API reference keeps the whole comment.

| Name | Lines shown today | After |
|---|---|---|
| `ENOENT` | 55 | 7 |
| `ECONNREFUSED` | 58 | 6 |
| `O_CREAT` | 19 | 5 |
| `AF_INET` | 12 | 5 |
| `_SC_PAGESIZE` | 112 | about 7, after its statement is split (step 6) |

The compiler decides which paragraphs belong to which names, in [src/sema/index.cpp](../src/sema/index.cpp), and writes the answer into the editor index. The extension ([editors/vscode/index.js](../editors/vscode/index.js)), [src/sema/query.cpp](../src/sema/query.cpp) and [tools/docs/gen_api.py](../tools/docs/gen_api.py) read it. Some texts in `lib/std/libc` and `lib/std/posix` are edited, because they lean on a neighbour that is no longer shown.

**Size budget (hard)**, net growth by the commands in Verification:

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **90** | **130** |
| `editors/` | **12** | **20** |
| `tools/` | **10** | **16** |
| `lib/` | **0** | **60** |

A prototype of the compiler's rule has 51 code lines.[^prototype] If a count passes its limit, stop and report.

---

## Architecture Decisions

The user decided on 2026-12-27 that hover shows, for a constant of a group, the group's opening text, that name's own paragraph and the `See:` line, and that the whole group stays in the API reference. The rest are choices of this plan.

### One rule says which paragraph belongs to which name

A paragraph **belongs to names** when it starts with one or more code spans, separated by `,`, `and` or line ends, then a `:`, and at least one span names an entry of the statement. A span names an entry by the entry's full key (`struct iovec.iov_len`) or by its last name alone (`iov_len`; `pthread_attr_t` for `union pthread_attr_t`).

Every other paragraph is **common**: it holds for the whole group.

- A name with a paragraph of its own is shown the comment without the paragraphs that belong only to other names.
- A name without one is shown the whole comment, never a part.

| Paragraph, under `[[doc(EPERM, ENOENT, struct s.len)]];` | Belongs to |
|---|---|
| `` `ENOENT`: no file has that path. `` | `ENOENT` |
| `` `EPERM` and⏎`ENOENT`: two codes. `` | `EPERM`, `ENOENT` |
| `` `len`: the length. `` | `struct s.len` |
| `` `_SIZE`: the cache's size. `` | common: `_SIZE` is no entry |
| `` `ENOENT` is Linux's. `` | common: no `:` after the spans |
| `` - `ENOENT`: a list item `` | common: starts with `-` |
| `See: POSIX.1-2024, errno.h.` | common |

The rule reads only the statement and its comment, so it is the same for constants, types, members and a user's own project, and in every build. It has no exception for functions.[^functions] The comments of `printf`'s family and of every other real function stay whole, since none has such paragraphs. Seven groups of function-like macros have them, such as `WIFEXITED`'s, and also show one name's paragraph; their `Parameters:`, `Returns:`, `Cost:` and `Example:` are common.

### An `Example:` goes with the paragraph above it

An `Example:` or `Example (not run):` section belongs to whatever the paragraph directly above it belongs to. Its blank lines inside the fence end nothing. So the later plan puts a single name's example under that name's paragraph:

```text
 * `ENOENT`: no file or directory has that path, or the path is empty.
 *
 * Example:            <- ENOENT's alone
 * ```cove
 …
 * ```
 *
 * `ENOSPC`: the device has no room left.
```

An example for the whole group stands above the first name's paragraph, or below a common one. This plan adds no examples. `--doc-format` already accepts several `Example:` sections in a constant's comment.

### The compiler writes the lines to leave out

Precedent: the `cdoc` line's prototype field ([src/sema/index.cpp:3111](../src/sema/index.cpp#L3111), `c_doc_lines`), which the compiler writes and the extension only shows.

- **`cdoc`** gets a twelfth field, the lines that belong only to other names, as ranges in the comment's file: `55-80,83-104` for `ENOENT`. It is empty when nothing is left out. A name's blank line below its paragraph goes with the paragraph.
- **`cdocentry`** gets an eighth field: `1` when the entry has a paragraph of its own, else empty.

Fields that are empty at a line's end are not written, so only names with a paragraph cost bytes: about 23 KB for `cdoc` and 3 KB for `cdocentry`, on the 11.1 MB index of `tests/std`, 0.2 %.[^measured]

No tool parses the comment again. What goes away is the assumption, in the extension and in `cove query`, that a `cdoc` range is what the reader sees.

### Hover says that text was left out

When lines were left out, hover ends the text with one line: *[The whole comment](…) documents other names too.* The link opens the statement's comment in its file, as the example links already do ([editors/vscode/examples.js:219](../editors/vscode/examples.js#L219)). Completion shows no such line. `cove query show`, and so the MCP server's `cove_show`, says it in its heading.

### A group has a paragraph for every name, or for none

This is a rule of the code conventions, and `gen_api.py --doc-format` checks it. Of the 271 statements that document several names other than functions and function-like macros, 177 have a paragraph for every name, 91 for none and 3 for some.[^counts] The 3 are completed. The 91 stay as they are and are shown whole: 90 have at most 9 lines, and the caches' `_SC_LEVEL1_…` group has 19, nearly all common.

### Common text says only what holds for every name

Hiding the neighbours must not leave a sentence that points at them. So a fact about one name goes into that name's paragraph, and a name's paragraph can be read alone. `` `ENOTBLK` is Linux's; POSIX defines the others `` becomes a common sentence, `POSIX defines each, unless its text says that it is Linux's.`, and `Linux's, not POSIX's.` in `ENOTBLK`'s paragraph. No tool can check this rule; step 6 lists every place found.[^reading]

---

## Internal Structure

`lines_of_others(file, statement, entry)` in `src/sema/index.cpp` returns `std::optional<std::string>`: nothing when the entry has no paragraph, else the ranges. It walks the comment's lines once, with this state:

- `starts`: the line before was blank, so this line starts a paragraph. A line is blank when it holds only blanks, `*` and `/`, as `/**`, ` *` and ` */` do. True at the comment's first line.
- `fence`: inside a fence; a line starting with three backticks turns it.
- `others`: the current paragraph belongs only to other names. It changes only where a paragraph starts outside a fence and is not an `Example:` or `Example (not run):` label.

`leading_names(text)` gives the spans that a paragraph starts with, `text` being the file's text from the paragraph's first byte. It skips blanks, line ends, `*`, `/`, `,` and the word `and`, takes one code span at a time, and returns the spans only if a `:` follows the last one. Skipping `*` and `/` lets it read a list that wraps over lines without removing comment markers first.

The comment is read in the documenting module's file: `DocumentedC::module->file` for `cdoc` lines, `_module->file` for `cdocentry` lines. The first line is read from the comment's start column, as the comment may follow code.

---

## Ordered Implementation Steps

Write each test before the code it covers. Build with `make PROFILE=release`.

1. **[tests/project/test_index.sh](../tests/project/test_index.sh), near line 3075.** Add a small project with a group that covers the table of cases in Expected Behaviour, and check its `cdoc` and `cdocentry` lines. The existing `cdocs` lines do not change.

2. **[tools/docs/cove_index.py:31](../tools/docs/cove_index.py#L31).** `"cdoc"` becomes `nntfnnnntt` and `"cdocentry"` becomes `nnnttt`. In `rows`' output, existing lines then end with one more empty field, so add the separator to the expected lines of `test_index.sh`, `tests/gaps/c-name-docs.txt` and `docs/build/editor-index.md`. Search with `grep -rn '^cdoc' tests docs/build`.

3. **[src/sema/index.cpp](../src/sema/index.cpp).** Add `leading_names`, a helper that tells whether a list of spans names an entry, and `lines_of_others`, above the `Indexer` class. Write the new fields in `Indexer::c_doc_statements` (line 1265) and `c_doc_lines` (line 3111). In `c_doc_lines`, compute the ranges once per documented entry, in the first loop, and carry them in the tuple. Check: step 1's test passes.

4. **[src/sema/query.cpp](../src/sema/query.cpp).** `Index::cdocs` holds a small struct in place of the pair: the file, the range and the field of ranges. `c_docs` (line 915) skips the lines the ranges hold. When there are any, the heading ends with `, without its other names' paragraphs:`. Extend [tests/project/test_query.sh](../tests/project/test_query.sh) near line 306.

5. **[editors/vscode/index.js](../editors/vscode/index.js).**
    - The `cdoc` reader (line 740) adds `hidden`, a list of `[from, to]` line numbers from 0.
    - `commentLines` (line 866) leaves out the lines of `doc.hidden` at its end, after the fence state of every line is known. Everything that shows a doc statement's text goes through it: `docOf`, `docTextOf` and `documentedSignature`.
    - `hoverAt`'s hover (line 425) appends the link line when `cdoc.hidden` is not empty, before `linker` is called. Build the address with `vscode.Uri.file(…).with({ fragment })`, as `examples.js` does.
    - `examples.js` needs no change: `linkExamples` keeps only the examples whose text is in the hover.
    - Extend [tests/project/test_vscode.sh](../tests/project/test_vscode.sh) near line 1883.

6. **Texts of `lib/std/libc` and `lib/std/posix`.** Change only comments and the one statement that is split. Find each by its names; line numbers move.

    Common text that is about some names only:

    | Group | Change |
    |---|---|
    | `errno.cove`, five groups | Common: `POSIX defines each, unless its text says that it is Linux's.` Add `Linux's, not POSIX's.` to the paragraphs of `ENOTBLK`; `ERESTART`; `EDEADLOCK`; `ENODATA`, `ENOSR`, `ENOSTR`, `ESTRPIPE`, `ETIME`; `EHOSTDOWN`, `EPFNOSUPPORT`, `ESHUTDOWN`, `ETOOMANYREFS` |
    | `netdb.cove`, `HOST_NOT_FOUND` … | Common: `POSIX.1-2008 removed the codes it had with those functions.` Add `glibc's, not POSIX's.` to `NO_ADDRESS`, `NETDB_INTERNAL`, `NETDB_SUCCESS` |

    Groups with paragraphs for some names only:

    | Group | Change |
    |---|---|
    | `stdlib.cove`, `BYTE_ORDER` … | Paragraphs `` `BYTE_ORDER`: the target's order, equal to `LITTLE_ENDIAN` or `BIG_ENDIAN`. `` and `` `PDP_ENDIAN`: an order of old machines; glibc's, not POSIX's. ``; both facts leave the common text |
    | `stat.cove`, `S_IFMT` … | Paragraph `` `S_IFMT`: the mask of the type bits. ``; the common text keeps `` `(mode & S_IFMT)` gives the type, one of the other values. `` |
    | `unistd.cove`, `_SC_AIO_LISTIO_MAX` …, 106 names | Split into two statements, below |

    The split: the first statement keeps the 43 limits, `_SC_AIO_LISTIO_MAX` to `_SC_TZNAME_MAX`, with the common text about limits. The second gets the other 63 names, with the common text about options and the paragraph that maps a name to its option macro. In the second:
    - write out the eleven `_SC_THREAD_…` names that `the _SC_THREAD_ names other than the four limits above` stands for;
    - give `_SC_2_FORT_RUN`, `_SC_2_UPE` and `_SC_XOPEN_CRYPT` paragraphs of their own, from the sentences that name them now;
    - give `_SC_VERSION`, `_SC_2_VERSION` and `_SC_XOPEN_VERSION` one paragraph that says they give an edition, not an option.

    Both end with the `See:` line that the statement has today.

    Paragraphs that lean on a neighbour:

    | Name | New text, or what it must say |
    |---|---|
    | `F_DUPFD_CLOEXEC`, `F_SETLKW` (`fcntl.cove`) | ``as `F_DUPFD`, with …``; ``as `F_SETLK`, but waits …`` |
    | `F_SETOWN` | name what the process is for: it gets `SIGURG`, and on Linux `SIGIO` |
    | `O_RDWR` | `the descriptor allows reads and writes.` |
    | `IN_CLASSA_NSHIFT` …, `IN_CLASSA_HOST` … (`in.cove`) | `of an address of class A, B or C` |
    | `IPPROTO_MAX` | ``one more than `IPPROTO_MPTCP`, the largest of these values; it names no protocol.`` |
    | `si_upper` (`signal.cove`) | `the highest address of the bounds that the access broke.` |
    | `SHUT_RDWR` (`socket.cove`) | `end receiving and sending.` |
    | `S_IRWXU`, `S_IRWXG`, `S_IRWXO` (`stat.cove`) | the three flags by name, as `` `S_IRUSR \| S_IWUSR \| S_IXUSR` ``, for `the three that follow it joined` |
    | `ALLPERMS` | `` `S_IRWXU \| S_IRWXG \| S_IRWXO` with the set-ID and sticky bits. `` |
    | `ushort`, `uint`, `ulong` (`stdlib.cove`) | System V's names of `unsigned short`, `unsigned int` and `unsigned long` |
    | `_CS_POSIX_V7_ILP32_OFFBIG_…`, `…_LP64_OFF64_…`, `…_LPBIG_OFFBIG_…`, `_CS_LFS64_CFLAGS` … (`unistd.cove`) | say the compiler's options, the linker's options and the libraries, for `the same` |
    | `_CS_V6_WIDTH_RESTRICTED_ENVS` …, `_CS_V5_WIDTH_RESTRICTED_ENVS` … | ``as `_CS_POSIX_V7_WIDTH_RESTRICTED_ENVS`, for …`` |
    | `_LFS_ASYNCHRONOUS_IO` | say what `_LFS_LARGEFILE` says, for asynchronous input and output |
    | `_POSIX2_C_BIND` | `the C language bindings of POSIX's utilities.` |
    | `_POSIX2_VERSION` | ``as a `long` constant of its year and month``, for `in the same form` |
    | `_SC_TRACE_EVENT_NAME_MAX` … | `the limits of the trace functions`, for `those` |
    | `_SC_REGEX_VERSION` | `regular expressions.`, for `of that group` |

    Last, in `in.cove`, move the `Example:` of `[[doc(IN6ADDR_ANY_INIT, IN6ADDR_LOOPBACK_INIT)]]` above the first name's paragraph, since it is for both names.

7. **[tools/docs/gen_api.py](../tools/docs/gen_api.py).** `c_docs` (lines 148 and 300) keeps the new `cdocentry` field. In `c_doc_faults` (line 1567), take `shapes` as the parameters and results only. When some entries have a paragraph and others have none, the fault is `no paragraph of its own, unlike the other names: S_IFMT`, naming each entry without one. Check it before the return for a statement the build declares nothing of. Add a case to [tests/project/test_api_docs.sh](../tests/project/test_api_docs.sh) near line 580. Then `--doc-format` of all of `lib/` prints nothing.

8. **`make PROFILE=release api-docs`**, then the documents of Documentation Impact.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/index.cpp`, `src/sema/query.cpp` |
| Modify | `editors/vscode/index.js` |
| Modify | `tools/docs/cove_index.py`, `tools/docs/gen_api.py` |
| Modify | `lib/std/libc/errno.cove`, `lib/std/libc/stdlib.cove`, `lib/std/posix/fcntl.cove`, `in.cove`, `netdb.cove`, `signal.cove`, `socket.cove`, `stat.cove`, `unistd.cove` (all `lib/std/posix/`) |
| Modify | `docs/api/` (by `make api-docs`) |
| Modify | `tests/project/test_index.sh`, `test_query.sh`, `test_vscode.sh`, `test_api_docs.sh`, `tests/gaps/c-name-docs.txt` |
| Modify | the documents of Documentation Impact |

---

## Expected Behaviour

All rows but the last are automated. The fixture's statement documents `A`, `B`, `C` and `struct s.len`, or a part of them.

| Comment | Name | Shown | `cdocentry` field |
|---|---|---|---|
| opening, `` `A`: ``, `` `B`: ``, a common note, `See:` | `A` | all but `B`'s paragraph | `1` |
| the same, and `C` with no paragraph | `C` | the whole comment | empty |
| `` `A` and⏎`B`: ``, `` `len`: `` | `B` | the shared paragraph, not `len`'s | `1` |
| the same | `struct s.len` | its own, not the shared one | `1` |
| `` `A`: `` then `Example:` with a blank line in its fence, `` `B`: `` | `B` | nothing of `A`'s example | `1` |
| opening, `Example:`, `` `A`: ``, `` `B`: `` | `B` | the example | `1` |
| `` `other`: `` in place of a name's paragraph | `A`, `B` | the whole comment | empty |
| a run of `//` lines in the same layout | `A` | all but `B`'s paragraph | `1` |
| a statement of one name | that name | the whole comment | by the rule |

One row per way of reaching the text:

| Way | `A` of the first row |
|---|---|
| hover on a use, and on the name in the `[[doc(…)]]` statement | the text, then the link line; the declaration, the type and the value as today |
| completion | the text, without the link line |
| `cove query show A`, `cove_show` | the shown lines with their numbers, under ``Documented for `A` (main.cove:3), without its other names' paragraphs:`` |
| API reference | the whole comment |
| parameter hints | unchanged |

For std, `test_vscode.sh` checks that the hover of `ENOENT` holds `no file or directory` and not `EACCES`, and that `printf`'s text is whole.

By hand: `make vscode`, then hover the five names of the Overview and click the link.

---

## Verification

- `make PROFILE=release` and `make PROFILE=release lint`.
- While working: `make test ONLY='project/test_index project/test_query project/test_vscode project/test_api_docs gaps/* api*'`. Before the branch is done: `make test`. `make test-checked` once on the stack's tip.
- No name keeps a long text by accident: after step 6, only the `_SC_LEVEL1_…` group shows more than 15 lines for a constant.
- The API pages lose no fact: compare `gen_api.py --doc-dump` before and after with `python3 tools/docs/prose_check.py --before`.
- Index size: `cd tests/std && ../../build/release/cove check --index --tests | wc -c`, 11,105,540 bytes on `60297989`; expect at most 40 KB more.
- Size, net, for `src`, `editors`, `tools` and `lib`:

  ```sh
  net() { git diff --unified=0 main -- "$1" | grep -E "^[+-]" | grep -vE '^(\+\+\+|---)' | grep -vE "$2" | cut -c1 | sort | uniq -c; }
  net src '^$'                               # all lines
  net src '^[+-]\s*($|//|/\*|\*|#)'          # code
  ```

---

## Documentation Impact

Another branch splits `docs/conventions.md` into pages, so find sections by heading.

- **`docs/spec/2-modules.md`, 2.8:** the rule of the first decision with two rows of its table, the `Example:` rule, and that a name without a paragraph shows the whole comment.
- **The code conventions, "C names":** a paragraph for every name or for none; common text says only what holds for all; a name's paragraph reads alone; where an example stands.
- **`docs/rationale/documenting-c-names.md`:** What, Why and Cost, and under "Not chosen" a statement per name, which would repeat the common text.
- **`docs/build/editor-index.md`, `cdocentry` and `cdoc`:** eight and twelve fields.
- **`docs/build/queries.md`, `show`:** the heading and the lines left out.
- **`docs/editors/checking-and-navigation.md`:** the Hover row and the paragraph on doc comments; the link line.
- **`architecture/7-driver.md`, "Doc statements in the index"; `architecture/9-editor-support.md`,** the paragraphs on `cdocs` and on `c_doc_faults`.
- **`.agents/ssot/c-name-docs.md`:** the user's decision of 2026-12-27, this plan's choices, and that decision 7's "exactly hover's text" now means the name's part. Its line in `.agents/ssot/README.md`.

---

## Potential Challenges

- **A user's comment may already have such paragraphs.** Its hover then gets shorter. The link line says so and leads to the rest.
- **An example for a whole group written after the last name's paragraph** counts as that name's. The conventions say where to put it; std has one such case, moved in step 6.
- **`docs/conventions.md` may have moved** when this is implemented; `grep -rln 'C names' docs/conventions*` finds the page.

---

## Critical Files

- [src/sema/index.cpp](../src/sema/index.cpp): `c_doc_statements`, `c_doc_lines` (the precedent), `Section::append_line`.
- [src/parse/ast.h:1362](../src/parse/ast.h#L1362): `CDocEntry` and `CDoc`.
- [editors/vscode/index.js:866](../editors/vscode/index.js#L866): `commentLines` to `docTextOf`.
- [lib/std/libc/errno.cove](../lib/std/libc/errno.cove): the layout the rule reads.
- [.agents/ssot/c-name-docs.md](../.agents/ssot/c-name-docs.md).

---

## Non-Goals

- **Examples** for errno codes, structs, variables and typedefs: a later plan, which uses the `Example:` rule above.
- **Rewriting the 91 groups without paragraphs.** They are short, and one text says it for all.
- **A check that common text names no single entry.** Many such sentences are right, as `` Exactly one of `MAP_SHARED` and `MAP_PRIVATE` is required ``.
- **A link to the API page.** The index holds no page address, and a user's project has no such page.

---

## Notes

[^prototype]: A stand-alone copy of the three functions, run over every doc statement of `std::libc` and `std::posix`: it takes 20 ms for 3,384 names, leaves lines out for 1,363 of them, and reports the same three incomplete groups as a separate count in Python. For `ENOENT` it gives `55-80,83-104`; for `O_CREAT`, `1014-1016,1019-1029`; for `AF_INET`, `1516-1522`.

[^functions]: An exception for functions would need to know what each entry is, which the build decides: an `optional` name that this build lacks has no kind. The rule would then differ between builds, and between hover and `--doc-format`. The seven macro groups are complete already: `IFTODT`, `IN6_IS_ADDR_UNSPECIFIED`, `GROUP_FILTER_SIZE`, `IN_CLASSA`, `CMSG_SPACE`, `WIFEXITED` and `W_EXITCODE` with their siblings.

[^measured]: Measured on `60297989` with `cove check --index --tests` in `tests/std`: 284,182 lines, 11,105,540 bytes, of which 3,214 `cdoc` lines take 166 KB. The added bytes are counted by the prototype. The alternative, one rule in the extension and one in `cove query`, writes no bytes but keeps two copies of the rule in two languages, and a third in `gen_api.py`.

[^counts]: Counted on `60297989`: 1,328 doc statements in `lib/`, 535 of them without a function's sections, naming 2,242 names. Of those, 271 document several names, 1,978 in all; types and members are among them. A name of such a group shows 29.5 lines on average today and 7.6 after. Today 976 names show more than 15 lines.

[^reading]: Of the 1,198 name paragraphs below another paragraph, the 192 holding a word that can point elsewhere (`the same`, `those`, `both`, `such`, `others`, `that …`) were listed and read, as was the common text of every group. Common text that names entries and stays true alone is kept, as that of `stdin`, `MAP_SHARED`, `PROT_READ`, `LOCK_MAND` and `pid_t`.

---

## Implementation Notes

- **A fence goes with the paragraph above it, labelled or not.** The plan names only `Example:` sections. Comments also put a blank line between the label and its fence, which would have made the fence common and left it without its label. The rule now covers every fenced block, so no state for the label is needed. A fence is Markdown's: three or more backticks or `~`, closed by no fewer of the same marks (`fence_marks`).
- **`leading_names` reads lines without their markers and stops at a blank line.** The plan's version skipped `*` and `/` in the text, which took a list item `* `` `A`: … `` or a bold `` **`A`**: `` for a name's paragraph.
- **A line directly below a closing fence starts a paragraph,** as in Markdown.
- **The file is the statement's own (`Loc::file`),** so `lines_of_others` takes no file.
- **The heading of `cove query show` names only the names that the same lines are for.** At a place that declares several names of a group, the old heading would have named one whose paragraph is left out.
- **`tests/gaps/c-name-docs.txt` did not change:** its runner takes the blanks at a line's end off. `c-standard-library.txt` did, for `WNOHANG`'s new heading.
- **More texts than step 6 lists:** in `time.cove`, the clocks said "POSIX defines the first four; the others are Linux's" and "as their plain clocks"; in `stat.cove`, `S_ISGID` leaned on `S_ISUID`; in `unistd.cove`, `_XOPEN_REALTIME_THREADS` leaned on `_XOPEN_REALTIME`. The audit found more of both kinds, paragraphs that leaned on a hidden one and common text false for some name, in `time.cove`, `fcntl.cove`, `in.cove`, `mman.cove`, `signal.cove`, `netdb.cove`, `stat.cove`, `unistd.cove` and `wait.cove`. It also found wrong facts there, now right: `raise` gives `SI_TKILL`, not `SI_USER`, `IPV6_RECVPATHMTU` reports a send that `IPV6_DONTFRAG` made fail, not each received packet, and glibc 2.39 answers -1 for `_SC_POLL`, `_SC_SELECT` and the profile groups though it has the functions.
- **`ENODATA`, `ENOSR`, `ENOSTR` and `ETIME` say `Linux's; POSIX.1-2024 does not define it.`,** not `Linux's, not POSIX's.`: `errno(3)` gives them to the STREAMS option of POSIX.1-2001.
- **The comparison of `--doc-dump` shows nothing here,** as it leaves out doc statements. The pages of `docs/api/` were compared with `prose_check.py --before` instead, without their source links. All that is gone is second mentions of names, `` `_SC_THREAD_` ``, and the heading and block of the statement that was split.
- **`examples.js` did need a change,** against the plan: it took the examples of the file as it is now and paired them with the hover's by their text, so a hidden or an edited example gave its links, or its place, to another of equal text. It now takes the examples of the lines the check read, as the hover's text does, and links each one whose lines the file still has. The fence it looks for in the text starts with the comment's own opening line, and one left open has no links. Two examples swapped since the check have no links until the next one, where one had them before.
- **The link to the whole comment follows edits** made since the check, through `locationOf`, as the hover's other places do.
- **Index size:** 11,149,628 bytes before and 11,174,795 after, in this worktree's `tests/std`: 25 KB more, within the 40 KB expected. The plan's 11,105,540 was measured in another tree.
- **Tests:** targeted checks only, and lint; the caller runs `make test` and `make test-checked` on the stack's tip.
- **By hand, not done here:** opening the hovers and clicking the link in VS Code. `test_vscode.sh` checks the hover's text and the link's address.
