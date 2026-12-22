---
depends-on: [shared-header-cache]
---

# Cold Header Reading — Implementation Plan

## Overview

Reading C headers cold is most of a cold front end. A cold `cove check --tests` of `tests/std` with the x86-64-v3 run's flags takes 26 to 29 s, and 23.4 s of it is inside 408 libclang parse calls. Warm, it takes 1.1 s. This plan makes four changes in [src/sema/c_headers.cpp](src/sema/c_headers.cpp), all in the reading of a module's C file and the questions about it:

1. **Roles on demand.** The probe batch of the header reading no longer holds a role probe per function-like macro. The roles of a call of every shape come from the question that already answers every shape but the canonical one ([src/sema/collect.cpp:919](src/sema/collect.cpp#L919)).
2. **A working preamble for questions.** `question_unit` asks libclang for a precompiled preamble of the C file's headers, but libclang has never built one, as the in-memory C file does not exist on disk. An empty file stands at that path while each question is parsed and read, and the preamble is built on the first parse and kept in memory.
3. **A question reads its own declarations.** The question's index excludes the declarations of the preamble, so `read_answer` no longer walks every header declaration at each question.
4. **The probe parse skips function bodies.** No probe needs a header's function bodies.

A prototype of the four measured a cold check of 12.7 s against 26.1 to 29.0 s, with identical answers (Addendum). The target is a cold `tests/std` check at least twice as fast, with the warm check and the memory peak unchanged. The budget is in the Verification section's formula. **Budget (hard): `src/` does not grow, in code lines (net ≤ 0) and in all lines (net ≤ +10), with at most 30 code lines added.** Estimate: about 22 code lines added and 32 removed. That is about 12 added for the file on disk and the index options, and about 30 removed with the role probes of the batch, `CName::roles` and its cache word. Tests and documents are extra.

This plan builds on `feature/shared-header-cache` (start point `c86b5da8`), and on that branch's follow-up that replaces `has_include_names`' text scan with libclang's tokens. That branch lands first. This plan does not touch `has_include_names`, `note_contents` or `note_unit`.

---

## Architecture Decisions

### Every call's roles come from a question

`ModuleTypeOracle::macro_roles` asks `CReader::macro_roles` for every shape with at least one piece. A call with no pieces asks nothing and has no roles. The probe batch (`probe_text`, [:2118](src/sema/c_headers.cpp#L2118)) keeps the value, address, type, gone and expansion probes and the probes of clang's own typedefs, and drops the role probes, the marker structs and the `cove-roles` and `cove-batch` `#line` directives.[^roles-cost] The answers cache keeps each role answer, as it does today for the other shapes.

This follows the existing question path for the other shapes ([src/sema/collect.cpp:928](src/sema/collect.cpp#L928), `CReader::macro_roles` at [:4752](src/sema/c_headers.cpp#L4752)), which already writes its answer as a `roles` line of the answers file.[^roles-same]

The rule it changes is "the canonical shape's roles are read with the headers, into `CName::roles`". It has 6 readers and writers, in five files:

| Place | Today | After |
|---|---|---|
| `probe_text` ([:2118](src/sema/c_headers.cpp#L2118)), `role_probed` ([:2102](src/sema/c_headers.cpp#L2102)), `ProbeText::calls` ([:267](src/sema/c_headers.cpp#L267)) | a role probe per balanced function-like macro | gone |
| `read_probes` ([:2234](src/sema/c_headers.cpp#L2234)) | reads the roles into `MacroProbes::roles` ([:242](src/sema/c_headers.cpp#L242)) | gone |
| `record` ([:1469](src/sema/c_headers.cpp#L1469)) | copies them into `CName::roles` ([src/sema/c_headers.h:62](src/sema/c_headers.h#L62)) | gone, with the field |
| `context_section` ([:3842](src/sema/c_headers.cpp#L3842)) and `read_entries` ([:3457](src/sema/c_headers.cpp#L3457), [:3534](src/sema/c_headers.cpp#L3534)) | a roles word on each `typedef`, `value` and `macro` line | gone from those lines |
| `ModuleTypeOracle::macro_roles` ([src/sema/collect.cpp:919](src/sema/collect.cpp#L919)) | returns `CName::roles` for the canonical shape | always asks |
| `TypeOracle::macro_roles` ([src/parse/parser.h:48](src/parse/parser.h#L48)), its call ([src/parse/parse_expr.cpp:513](src/parse/parse_expr.cpp#L513)) | takes the `CName` | takes the name and the shape only |

Removing the `CName` parameter leaves no way to ask for the old answer. The cache's key holds the cove executable's digest, so no section written before is read after.

### The in-memory C file exists on disk while a question parses

`ask` ([:4257](src/sema/c_headers.cpp#L4257)) puts an empty file at `_path` while it parses a question (`question_unit`, [:3917](src/sema/c_headers.cpp#L3917)) and reads the answer (`read_answer`), and removes it after when it made it. A small class in the anonymous namespace does both, `EmptyFileWhile`, in its constructor and destructor. It creates no directory. When it cannot create the file, the call runs without a preamble, slower and with the same answer.[^placeholder]

libclang keeps a precompiled preamble only of a main file it can find on disk. It looks up the unsaved buffer by the file's identity on disk, and gives up the preamble when the file does not exist.[^no-preamble] With the file there, a question's reparse in an `immintrin.h` C file takes 2 ms in place of 130 ms.

The file exists only while a question is asked, so `cove check` still leaves no file but the caches (`tests/project/test_check.sh` line 22 checks it). The header parse, the probe parse, the alone reads and `kept_lines` never see the file, so nothing they read changes.

### The preamble is built on the first parse and kept in memory

The question unit's options add `CXTranslationUnit_CreatePreambleOnFirstParse`. Its index is made by `clang_createIndexWithOptions` with `StorePreamblesInMemory` set.[^preamble-options]

### A question reads only what follows the preamble

The same index sets `ExcludeDeclarationsFromPCH`. Visiting the unit's cursor then visits the declarations and preprocessing entities parsed after the preamble: the prelude, `cove-question`'s text and what a header it includes declares. Those are all `read_answer` ([:4152](src/sema/c_headers.cpp#L4152)) and `question_references` look for. Today each question walks every declaration and macro of the C file's headers several times, 3.4 s over a cold std check.[^local-decls]

A cursor such as a referenced declaration still reaches the preamble's declarations. Without a preamble, libclang visits everything as today, so the answer never depends on whether the preamble was built.

### The probe parse skips function bodies

`read_macros` ([:2320](src/sema/c_headers.cpp#L2320)) adds `CXTranslationUnit_SkipFunctionBodies` to the probe parse's options. Every probe is a declaration at file scope, and the expansion probe `void __cove_call_F(void) { F(,); }` is recorded by the preprocessor even in a skipped body.[^skip-bodies] The header parse keeps its bodies, which `read_reliance` reads and which give a function definition its extent (`CName::last_line`).

### What stays

The header parse, the alone reads, `kept_lines` and `assert_file` are unchanged, and so is the single question unit that `question_unit` keeps, the last C file's. No thread is added. The prototype measured two further steps, a question unit kept per C file and parsing on threads, and each cost about 170 MB for 1.5 s or less (Non-Goals).

---

## Public API

```cpp
// src/parse/parser.h, class TypeOracle: the CName parameter goes.
virtual std::vector<MacroRole> macro_roles(std::string_view name, const std::string &shape) const = 0;

// src/sema/collect.h, class ModuleTypeOracle
std::vector<MacroRole> macro_roles(std::string_view name, const std::string &shape) const override;
```

`CName::roles` ([src/sema/c_headers.h:62](src/sema/c_headers.h#L62)) is removed. `CReader::macro_roles` and `MacroAnswer::roles` stay as they are.

---

## Internal Structure

`ModuleTypeOracle::macro_roles` after the change:

```cpp
std::vector<MacroRole> ModuleTypeOracle::macro_roles(std::string_view name, const std::string &shape) const {
    if (shape.empty()) {  // a call of a macro without parameters has no piece
        return {};
    }

    // A question libclang could not parse gives no roles: Cove cannot tell how the call uses its arguments.
    const std::vector<MacroRole> &roles = _reader.macro_roles(_module, {std::string(name), shape});

    return roles.size() == shape.size() ? roles : std::vector<MacroRole>(shape.size(), MacroRole{MacroRole::Unknown});
}
```

The empty file, in the anonymous namespace near `question_unit`:

```cpp
/**
 * An empty file at `path`, the in-memory C file's, for the life of one libclang call: libclang keeps a precompiled
 * preamble only of a main file it finds on disk (question_unit). Removed after, unless it was there before.
 */
class EmptyFileWhile {
  public:
    explicit EmptyFileWhile(const std::string &path);  // creates it when missing; a failure only costs the preamble
    ~EmptyFileWhile();                                 // removes it when this object made it
    ...
};
```

`ask` holds one `EmptyFileWhile on_disk(_path);` from just before its `question_unit` call to its return, so the file exists during the reparse or the new parse and while `read_answer` reads the unit.

The question index, made once:

```cpp
CXIndexOptions options{};
options.Size = sizeof options;
options.ExcludeDeclarationsFromPCH = 1;  // a question reads only what follows the preamble (read_answer)
options.StorePreamblesInMemory = 1;      // no temporary file per preamble
_question_index = clang_createIndexWithOptions(&options);
```

---

## Ordered Implementation Steps

0. **Keep the old compiler for the comparison.** Before any change, under the heavy lock, run `make PROFILE=release` in the worktree and copy `build/release/cove` to `build/cove-before`. The comparisons of Verification run both binaries with `COVE_HOME=<worktree>/lib`, so both read the same std.

1. **Roles on demand, in the oracle.** In [src/parse/parser.h:43](src/parse/parser.h#L43), drop the `CName` parameter of `TypeOracle::macro_roles` and rewrite its doc comment: the role of each piece, libclang's answer for the call's shape. Do the same in [src/sema/collect.h:64](src/sema/collect.h#L64). Rewrite [src/sema/collect.cpp:919](src/sema/collect.cpp#L919) as Internal Structure shows. In [src/parse/parse_expr.cpp:513](src/parse/parse_expr.cpp#L513), call `_oracle.macro_roles(path.back().name, shape)`. Check: `grep -rn "macro_roles(macro" src` gives nothing.

2. **Roles on demand, in the reader.** In `src/sema/c_headers.cpp`:
    - remove `BATCH_FILE` ([:91](src/sema/c_headers.cpp#L91)) and `ROLES_FILE` ([:100](src/sema/c_headers.cpp#L100)) with their doc comments;
    - rewrite `ROLE_FLAGS`' doc comment ([:118](src/sema/c_headers.cpp#L118)): what a probe parse and a question pass libclang besides the flags, every error reported, each once (read_roles), and no spelling correction, which would make an invalid probe valid;
    - remove `MacroProbes::roles` ([:242](src/sema/c_headers.cpp#L242)), `ProbeText::calls` ([:267](src/sema/c_headers.cpp#L267)) and `role_probed` ([:2101](src/sema/c_headers.cpp#L2101));
    - in `probe_text` ([:2118](src/sema/c_headers.cpp#L2118)), remove `pieces`, its loop, `reset` and the `else if (role_probed(...))` branch, and append `source` alone first; rewrite the doc comment without the role probes, and the struct's comment ("The probe parse's text and its expansion probes");
    - in `read_probes` ([:2189](src/sema/c_headers.cpp#L2189)), remove the `read_roles` call and its loop ([:2234](src/sema/c_headers.cpp#L2234) to [:2238](src/sema/c_headers.cpp#L2238)), and the roles from the doc comment;
    - in `record`, remove `c->roles = found.roles;` ([:1469](src/sema/c_headers.cpp#L1469));
    - in `context_section`, remove `<< role_word(c.roles) << ' '` ([:3842](src/sema/c_headers.cpp#L3842)); in `read_entries`, remove `std::string roles;` ([:3457](src/sema/c_headers.cpp#L3457)), `roles` from the `in.read(...)` list ([:3518](src/sema/c_headers.cpp#L3518)) and `read.roles = read_role_word(roles);` ([:3534](src/sema/c_headers.cpp#L3534));
    - in `read_macros`, rewrite the comment above the parse ([:2312](src/sema/c_headers.cpp#L2312)): many probes are errors, none is reported and none stops the parse; no probe reads a header's function bodies; only an expansion probe needs the preprocessing record.

    In [src/sema/c_headers.h:61](src/sema/c_headers.h#L61), remove `CName::roles` and its comment. Check: `grep -n "ROLES_FILE\|BATCH_FILE\|role_probed\|\.calls\b\|CName::roles\|c\.roles\|found\.roles" src/sema/*.cpp src/sema/*.h` gives nothing; `role_word`, `read_role_word`, `read_roles`, `role_probes` and `marker_structs` remain, used by the questions.

3. **The probe parse skips bodies.** In `read_macros` ([:2320](src/sema/c_headers.cpp#L2320)), `options` becomes `CXTranslationUnit_SkipFunctionBodies`, with `CXTranslationUnit_DetailedPreprocessingRecord` added when `text.expansions` is not empty. Check: `make PROFILE=release` builds, and `make test ONLY='diagnostics/macro_* run/macro_* run/c_macros run/c_header_macros*'` passes.

4. **The file on disk and the question index.** In `src/sema/c_headers.cpp`:
    - add `EmptyFileWhile` before `question_unit`, as Internal Structure shows. The constructor sets `_made` when `std::filesystem::exists(path, ec)` is false and `std::ofstream(path)` opens; the destructor removes the file with an `error_code` when `_made`;
    - in `ask` ([:4284](src/sema/c_headers.cpp#L4284)), put `EmptyFileWhile on_disk(_path);` on the line before `CXTranslationUnit unit = question_unit(key, source, warnings);`. It then covers the reparse or the new parse and `read_answer`, and ends when `ask` returns. An answer read from the answers cache returns earlier and makes no file;
    - add `CXTranslationUnit_CreatePreambleOnFirstParse` to the options at [:3944](src/sema/c_headers.cpp#L3944);
    - replace `clang_createIndex(0, 0)` at [:3941](src/sema/c_headers.cpp#L3941) with the options block of Internal Structure, made when `_question_index` is null;
    - rewrite `question_unit`'s doc comment ([:3912](src/sema/c_headers.cpp#L3912)): the last parse again when it was of that C file and `warnings`, from the precompiled preamble of its headers that the first parse built and memory keeps, libclang keeping one only while the in-memory file exists on disk (EmptyFileWhile); the comment of `_question_index` ([:756](src/sema/c_headers.cpp#L756)) adds that it excludes the preamble's declarations from a visit of the unit.

    Check: in a copy of `tests/std` with an empty `XDG_CACHE_HOME`, `LIBCLANG_TIMING=1 <worktree>/build/release/cove check --tests 2>&1 | grep -c 'Precompiling preamble'` prints a count near the number of question units (about 90 for std), and `ls build/*/c/cove-c-headers.c` finds nothing after the check.

5. **Documents**, as Documentation Impact lists, then the comparisons and timings of Verification. Record the numbers in the plan's Implementation Notes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp`: steps 2, 3 and 4 |
| Modify | `src/sema/c_headers.h`: `CName::roles` removed (step 2) |
| Modify | `src/parse/parser.h`, `src/parse/parse_expr.cpp`: `TypeOracle::macro_roles` without the `CName` (step 1) |
| Modify | `src/sema/collect.h`, `src/sema/collect.cpp`: `ModuleTypeOracle::macro_roles` asks for every shape (step 1) |
| Modify | `ARCHITECTURE.md` item 2 (line 6) and item 6 (line 10) |
| Modify | `docs/build/compiling.md` line 156 |
| Modify | `docs/rationale/checked-macro-calls.md` line 51, and its list of what was not chosen (line 53) |
| Modify | `.agents/ssot/macro-calls.md` lines 25 and 34 |
| Modify | `.agents/ssot/c-headers.md` line 54 and the plan choices |

---

## Expected Behaviour

The answers do not change; only their cost does. Each case below is checked by an existing test or by a step's check.

| Case | Expected | Covered by |
|---|---|---|
| `va_arg(ap, int)`, a canonical call | roles Value, Type, as today, from a question kept in the answers file | `tests/diagnostics/macro_arguments`, `tests/run/macro_calls` |
| `F()` of a macro without parameters | no question asked, no roles | `tests/run/macro_calls` |
| a second `cove check` after the first | asks no question again, writes no cache file | `tests/project/test_c_probe.sh` line 50 |
| a question right after another of the same C file | a reparse of 1 to 3 ms from the preamble | step 4's check (`LIBCLANG_TIMING`) |
| `cove check` with no error | leaves no file under `build/` but the caches | `tests/project/test_check.sh` line 22 |
| the C directory does not exist, or `cove-c-headers.c` cannot be written | the same answers, each question parsed in full | manual: run step 4's check with the C directory made read-only |
| a cove killed during a question | an empty `cove-c-headers.c` stays; the next run's answers are the same and it removes nothing it did not make | manual |
| a macro with several definitions, the one in effect told by its expansion probe | the same definition as today, the probe being in a skipped body | `tests/diagnostics/macro_definitions`, `tests/run/macro_places` |

---

## Verification

- `make`, `make lint` and `make PROFILE=release` pass, and `make test` passes through the guard.
- **Same answers, `tests/std`.** In two fresh copies of `tests/std`, each with its own empty `XDG_CACHE_HOME`, run `build/cove-before` in one and `build/release/cove` in the other, both with `COVE_HOME=$PWD/lib` and the x86-64-v3 run's flags (`--release --cflag -UNDEBUG --cflag -march=x86-64-v3 --cflag -mpclmul -Werror` and `STRICT_C` of `tests/run.sh`):
    - `cove check --tests --index`: stdout byte-identical and stderr identical;
    - then, with the cache emptied again, `cove test --filter __no_such_test__`, which writes every module's C and then stops: `diff -r -x cove-c-kept.cache` of the two `build/release-test/c` directories prints nothing. The kept caches differ only in their first two lines, which hold the cove executable's identity.
- **Same answers, `tests/run`.** For each `tests/run/<name>/main.cove`, `cove emit main.cove -d <out>/<name>` with each binary, each with its own `XDG_CACHE_HOME`: `diff -r -x cove-c-kept.cache` of the two output trees prints nothing, and the stderr of each emit is identical.
- **Timings**, with the release cove, in a copy of `tests/std` without `build/`, the x86-64-v3 flags above, under the heavy lock, each the median of three, recorded in the Implementation Notes:
    - cold `cove check --tests` (empty `XDG_CACHE_HOME`): at most 13.5 s wall and 13 s of user CPU (`build/cove-before`: 26 to 29 s wall, 24 to 26.5 s user);
    - the same again, warm: within 0.1 s of `build/cove-before`'s (1.06 s);
    - peak memory (`/usr/bin/time -f %M`) of the cold check: at most `build/cove-before`'s (613 to 615 MB);
    - cold `cove emit` of a program importing `std::libc`, for the figure of `docs/build/compiling.md`.
- **Size formula**, against the budget, on the branch's commits:

    ```sh
    git diff --numstat c86b5da8...feature/cold-header-reading -- src | awk '{a+=$1; d+=$2} END {print "net", a-d}'
    added=$(git diff -U0 c86b5da8...feature/cold-header-reading -- src | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)')
    removed=$(git diff -U0 c86b5da8...feature/cold-header-reading -- src | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)')
    echo "added code $added, net code $((added - removed))"
    ```

    Use the branch's actual base if `feature/shared-header-cache` moved before this plan started.

---

## Documentation Impact

No user-visible behaviour changes. The spec and the tour are not touched.

- **`ARCHITECTURE.md`, item 6** (line 10):
    - the sentence on `CName::roles` and the batch ("and `CName::roles`, how a call of the canonical shape … Unknown for every piece") becomes: `read_roles` reads a role question's diagnostics (`role_probes`, `marker_structs`, `ROLE_FLAGS`), with the texts it matches kept as they are, and every call's roles are a question, `CReader::macro_roles`;
    - "and the header cache keeps `params`, `variadic` and the roles on each `macro` line" loses "and the roles", and the list of words of `typedef`, `value` and `macro` lines loses "the roles (`role_word`)";
    - in the probe text sentence, "or a role probe for a function-like one" goes, and the probe parse skips function bodies;
    - the question sentence ("the last context's unit kept with a precompiled preamble and reparsed …") says that libclang builds the preamble on the first parse and keeps it in memory, only of a main file it finds on disk, so `ask` puts an empty file at `_path` (`EmptyFileWhile`) while it parses a question and reads the answer; and that the question index excludes the preamble's declarations, so `read_answer` visits what follows it.
- **`ARCHITECTURE.md`, item 2** (line 6): `TypeOracle::macro_roles` gives libclang's answer for the call's shape.
- **`docs/build/compiling.md`** line 156: libclang still parses each C file twice. Replace the `std::libc` figure and its date with the cold emit Verification measures. Leave `<gtk/gtk.h>`'s figure unless it is measured too.
- **`docs/rationale/checked-macro-calls.md`** line 51, **Cost**: one question per macro and shape a module's C file calls, kept in the answers cache; nothing for a macro no code calls. Add to the list of what was not chosen: a role probe per function-like macro in the header parse, 8.3 s of a cold std check of 29 s, for 2,700 macros of which std calls 28 (2026-12-22).
- **`.agents/ssot/macro-calls.md`**, line 34: "The canonical shape, a piece per parameter, is probed with the headers for each balanced macro whose name does not start with `__`; any other shape …" becomes: every shape is one cached question, asked when a call needs it (`plans/implemented/cold-header-reading.md`). Line 25: "the last context's unit kept with a precompiled preamble" adds that the preamble is built on the first parse, kept in memory, of a main file put on disk while each question is asked, and that a question reads only what follows it.
- **`.agents/ssot/c-headers.md`**: line 54 ("twice with the macro probes (about 37 ms for `std::libc`)") takes the new figure. A plan-choices line: cold header reading (`plans/implemented/cold-header-reading.md`, 2026-12-22): roles on demand, the probe parse without function bodies, the question preamble on the first parse in memory with the in-memory file on disk while each question is asked, a question's visit limited to what follows the preamble; one question unit kept at a time, no threads, as keeping a unit per C file and parsing C files on three threads each cost about 170 MB for 1.5 s or less of a 12.7 s cold std check.

---

## Potential Challenges

- **libclang's preamble may not be reused** when the text before the prelude differs. The prelude starts with `#ifdef`, which ends the preamble at the headers, as today; step 4's check counts the preambles built.
- **Two cove processes with one C directory** can remove the file while the other is in a call. That call then parses without a preamble and gives the same answer; nothing breaks.
- **A single-file `cove check` whose C directory does not exist yet** gets no preamble, as `EmptyFileWhile` creates no directory. It is slower there and exact.
- **`ExcludeDeclarationsFromPCH` hides the headers' declarations from a visit of the unit.** Only `read_answer` and the functions it calls visit question units, and they look for `cove-question`'s declarations by name. The comparisons of Verification would show a miss.
- **A role answer that `read_roles` cannot read** gives Unknown roles, as for any other shape today: the warning that Cove cannot tell how the call uses its arguments.

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `probe_text` (:2118), `read_probes` (:2189), `read_macros` (:2297), `record` (:1430), `read_entries` (:3433), `context_section` (:3771), `question_unit` (:3917), `read_answer` (:4152), `ask` (:4257), `CReader::macro_roles` (:4752).
- [src/sema/collect.cpp:919](src/sema/collect.cpp#L919): `ModuleTypeOracle::macro_roles`, the precedent for answering roles by a question.
- [src/parse/parse_expr.cpp:498](src/parse/parse_expr.cpp#L498): how a call's pieces and roles are parsed.
- `ARCHITECTURE.md` item 6, `.agents/ssot/c-headers.md`, `.agents/ssot/macro-calls.md`.
- `/usr/lib/llvm-20/include/clang-c/Index.h`: `CXIndexOptions`, `CXTranslationUnit_CreatePreambleOnFirstParse`.

---

## Non-Goals

- **Keeping a question unit per C file.** Questions come in three sweeps over the modules, so the one unit kept is rebuilt 92 times for 45 C files and flag sets. Keeping each measured 11.2 s against 12.7 s, for 769 MB against 597 MB, and grows with the number of C files.
- **Parsing C files on threads.** Three threads parsing the next C files measured 11.0 s against 12.7 s, for 764 MB. The reading of each parse into records, one at a time, bounds it.
- **One unit per C file for the header parse, the probes and the questions,** through a preamble. On the `immintrin.h` C file it saved 13 % of the two parses; the questions would gain only by keeping the unit, as above.
- **Sharing probe results between C files.** A later header can change what a macro's expansion means. Telling exactly when needs a dependency record of each probe, and the probes take 2.5 s of a cold std check after this plan.
- **Skipping the header parse's function bodies.** A skipped body changes a function definition's extent, which the editor index gives (`CName::last_line`), and `read_reliance` reads the bodies.
- **The cove executable's digest in the cache key.** Any `src/` change still makes every run cold; this plan makes that run cheaper.

---

## Addendum: Prototype measurements

Release cove of `c86b5da8` with the four changes behind environment variables, 2026-12-22. A copy of `tests/std` without `build/`, an empty `XDG_CACHE_HOME`, `cove check --tests --release --cflag -UNDEBUG --cflag -march=x86-64-v3 --cflag -mpclmul -Werror` and `STRICT_C`, under the heavy lock, other sessions' light work running. Wall times of single runs vary by up to 3 s with the load; user CPU varies by about 1 s.

| Build | Wall | User CPU | Peak memory |
|---|---|---|---|
| `c86b5da8` | 29.0, 28.5, 26.2, 26.1 s | 24.6, 26.3, 24.6, 24.3 s | 613 to 615 MB |
| roles on demand | 21.7 s | 20.1 s | 587 MB |
| and a working preamble, in temporary files | 17.1 s | 15.8 s | 612 MB |
| and a question's visit limited | 13.3 s | 12.6 s | 600 MB |
| and the probe parse without bodies, preambles in memory (this plan) | 12.7, 12.7, 12.7, 15.5 s | 12.1 to 12.4 s | 594 to 597 MB |
| this plan, warm | 1.08 s | 0.76 s | 524 MB |
| `c86b5da8`, warm | 1.06 s | 0.73 s | 525 MB |

libclang's parse calls, timed by a preloaded shim:

| Call | `c86b5da8` | This plan |
|---|---|---|
| header parses | 86, 3.2 s | 86, 3.2 s |
| probe parses | 86, 10.8 s | 86, 2.5 s |
| question parses | 77, 3.3 s | 92, 3.4 s |
| question reparses | 107, 5.3 s | 141, 0.2 s |
| alone reads, `kept_lines` | 50, 0.9 s | 50, 0.8 s |
| total | 408, 23.4 s | 457, 10.1 s |

The same answers: on `tests/std` with the flags above, the `--index` output (29 MB), the diagnostics and every generated C file were byte-identical; the kept caches differed only in the cove executable's identity. A run with the role probes kept that also asked each canonical call's question compared 154 calls of 28 macros: all equal.

---

## Notes

[^roles-cost]: The role probes were 7,971 functions for 2,657 macros in an `immintrin.h` C file, 2,540 of them `_mm*` intrinsics, and gave 27,000 errors. They took 0.63 s of that C file's 0.83 s probe parse, and 8.3 s of the 13.1 s of all probe parses of a cold std check. std's sources call 28 function-like macros in 154 calls.

[^roles-same]: A question places the probe after the C file and the prelude, `c_prelude()`, where the batch placed it after the C file alone. The prelude declares `int128_t`, `uint128_t` and the matrix structs. Every call of the canonical shape gave the same roles in both on std (Addendum), and the other shapes have always been read after the prelude.

[^placeholder]: The file exists only while a question is asked, so a run leaves it only when killed during one. Recreating it between calls does not invalidate the preamble: a prototype that removed it after the first parse and recreated it a second later before each reparse still reparsed in 2 ms. Writing it once per run and removing it in the destructor was rejected: `cove check` must write no file but the caches, and a process that exits without running destructors would leave it.

[^no-preamble]: `ASTUnit` finds the main file's unsaved buffer by comparing the unique identity of the file on disk with each remapped file's, and without a file on disk it finds no buffer and builds no preamble. With `LIBCLANG_TIMING=1`, a question unit of std's `immintrin.h` C file printed no "Precompiling preamble" line, and each reparse took 130 ms, as long as the first parse. With an empty file at the path, the preamble was built once and each reparse took 2 ms.

[^preamble-options]: libclang builds a preamble by default only at the second parse of a unit, and most C files get one question per sweep. With `CreatePreambleOnFirstParse`, the first parse of the `immintrin.h` C file took 0.136 s against 0.15 s without a preamble, so building it costs nothing measurable. Preambles in temporary files made the cold check's wall time exceed its CPU time by about 3 s (15.3 s wall for 12.1 s user); in memory, 12.7 s for 12.2 s, with the same peak memory. A temporary file also stays on disk when cove is killed.

[^local-decls]: `read_answer` and `question_references` call `children_of` on the unit's cursor for typedefs and functions, each a walk of every top-level cursor of the C file: thousands of declarations and the detailed preprocessing record's macro definitions and expansions. A profile of the cold std check gave `read_answer` 3.4 s outside libclang's parse calls. With `ExcludeDeclarationsFromPCH`, libclang visits the declarations the unit parsed after its preamble and the preprocessing entities of that part (`ASTUnit::getOnlyLocalDecls`); the profile gave 0.6 s.

[^skip-bodies]: A test of `#define F(a, b) 1`, `#undef F`, `#define F(a, b) 2`, `void g(void) { F(,); }` found the expansion, referencing the definition on line 3, with and without `CXTranslationUnit_SkipFunctionBodies`. On the `immintrin.h` C file the probe parse took 0.11 s without bodies against 0.20 s, and all probe parses of a cold std check 3.3 s against 5.0 s, with the same diagnostics. The header parse would take 0.08 s against 0.20 s, but a skipped body ends a function's extent at its declarator: lines 1 to 1 in place of 1 to 4 in a test.

---

## Implementation Notes

- **The preamble's file names (audit round 1).** With a working preamble, libclang names every file the preamble read by its absolute path without `.` components, as clang's ASTWriter writes it (`PreparePathForOutput`), where the C file's parse names it as its `-I` directory spells it (`./pairs.h`, `source/pairs.h`). The plan did not foresee it: `tests/std` names its headers by absolute paths, so the prototype's comparison was equal. On `tests/run/c_lvalue_receivers`, the question's `struct cpair` got another tag key (`tag_key` holds the file), a tag Cove source does not share, and `PAIR_AT(1).swap()` failed with "'struct cpair' has no member named 'swap'". The first fix mapped the preamble's names back to the parse's by text in the question's places (`preamble_name`, `_spelled`); round 1 of the audit showed it wrong in two ways: libclang's own texts, as `(unnamed struct at /abs/source/h.h:3:1)` in a reason, kept the absolute path, and a working directory reached through a symbolic link made the text map miss, as LLVM's current path follows `$PWD`. The fix in place (invariant: every name a question reads, in a place or in libclang's text, is the one the C file's parse gives the file): `ask` asks for a preamble, and makes the empty file, only when every file of the context (`ContextRecord::files`) is named by an absolute path that `lexically_normal` leaves unchanged, which clang's cleaning (absolute, `.` parts and repeated `/` dropped) leaves unchanged too; `question_unit` passes `CXTranslationUnit_PrecompiledPreamble` and `CXTranslationUnit_CreatePreambleOnFirstParse` only then, so a stale `cove-c-headers.c` cannot make one either. Readers of the names: `tag_of`'s key and place, `collect_fields`' places, libclang's reasons and notes (`read_answer`), `convert`'s unknown spellings; each reads what the parse would. The map, `preamble_name`, `_spelled` and `place_of`'s parameter are gone. A C file whose headers a relative directory names, as a project's own, parses each question in full, as before this plan: recorded as a known gap in `.agents/ssot/c-headers.md`. Pending user review: giving libclang absolute `-I` directories would let every C file keep a preamble, but changes every header path the index and diagnostics show — chose the exact, smaller form, which keeps the gain for std and system headers.
- **`EmptyFileWhile` inlined.** In place of the class, `ask` makes the empty file (`made`) before `question_unit` and removes it before its one return after that, which covers the same span (the parse or reparse and `read_answer`) in 4 code lines instead of 17, keeping `src/` within its net budget.
- **The question index options** are set as Internal Structure shows; a designated initializer of `CXIndexOptions` fails `make lint` (`-Wmissing-designated-field-initializers`).
- **Budget.** Against `32df67dc` (the plan commit on `72c5b45f`, the start point; `c86b5da8` is no longer the base): `src/` net −14 lines (budget ≤ +10), net code −12 (budget ≤ 0), 36 code lines added and 48 removed. Pending user review: the 36 added code lines pass the cap of 30 by 6, as the plan's index options and empty file came to 13 code lines and the preamble condition adds 7; chose to keep them over a smaller change because without the condition a project's answers change.
- **Same answers** (with the map of the first fix; after round 1's fix, `tests/std` and every `tests/run`, `tests/diagnostics` and `tests/errors` program were compared again, the same). `build/cove-before` is the release cove of `72c5b45f` plus the plan commit. With `COVE_HOME` the worktree's `lib/` and an empty `XDG_CACHE_HOME` for each run: `tests/std` with the x86-64-v3 run's flags and `STRICT_C`, `cove check --tests --index` byte-identical (27,387,016 bytes) with the same, empty, stderr; `cove test --filter __no_such_test__`'s `build/release-test/c` (293 files) identical but the kept cache. Every program of `tests/run` (106), `tests/diagnostics` and `tests/errors`, each emitted and checked with `--index` cold: identical outputs and stderr, but the cache directory's path in the index of `diagnostics/checked_names`. A project holding `c_lvalue_receivers` with its header in `source/` (before round 1's fix): identical `--index` output, 24 preambles built; with the C directory read-only, no preamble and the same output; with an empty `cove-c-headers.c` left from a killed run, the same output and the file left in place.
- **Step 4's check.** A cold `tests/std` check built 92 preambles (`LIBCLANG_TIMING=1`) and left no `cove-c-headers.c`.
- **Timings** (release cove, a copy of `tests/std` without `build/`, the x86-64-v3 flags, an empty cache, under the heavy lock, other sessions' light work running; load average about 1.2):

    | Build | Cold wall | Cold user CPU | Peak memory | Warm wall |
    |---|---|---|---|---|
    | `build/cove-before` | 27.7, 26.6, 27.6, 25.7 s (median 27.1) | 25.5, 25.0, 25.5, 24.1 s | 614 to 616 MB | 1.10 to 1.26 s |
    | this plan | 15.2, 13.9, 15.4, 14.8, 12.4 s (median 14.8) | 12.0, 12.9, 12.4, 11.8, 11.8 s (median 12.0) | 583 MB | 1.08 to 1.29 s |

    After round 1's fix, three more cold runs: 13.4, 16.6, 13.6 s wall, 12.9, 13.2, 12.9 s user, 583 MB; warm 1.12 to 1.31 s; still 92 preambles. User CPU meets the target (at most 13 s); wall time, at most 13.5 s, did in one run of five: wall exceeds user and system time by 1 to 3 s in both builds alike, with the other sessions' load. No preamble went to `TMPDIR`. Cold `cove emit` medians of five, less the 47 ms of a program without imports: `std::libc` 357 ms (before 380), all twelve topics 262 ms (290), `std::libc::io` 33 ms (32), so the documents' figures hold; `docs/build/compiling.md` takes the new date.
- **Tests.** `tests/project/test_c_probe.sh` gains a project whose header `source/pair.h` has a struct with a Cove method and an unnamed struct in a macro's failing expansion: `cove check --index` with the C directory writable, read-only and through a symbolic link must print the same, with the method found and the reason naming `source/pair.h` (audit round 1; written first, it failed on the round 1 tree, and passes with `build/cove-before`). `tests/run/c_lvalue_receivers` also fails if a preamble's names reach a tag, and the checks the Expected Behaviour table names passed (`make test ONLY='diagnostics/macro_* run/macro_* run/c_* project/test_c_probe project/test_check project/test_c_header_cache project/test_index project/test_unseen_c project/test_c_headers'`, 31 checks).
- **Audit.** Round 1 found three BLOCKING items: the name map (above), the missing test of a question with relative headers (the `test_c_probe.sh` case above) and the code cap, now 36 of 30. Round 2 closed all three and found none. Left as advisories: `preamble` is computed again for each new question though it is fixed per C file (no measurable cost); the new test exercises only the no-preamble branch in a project, as relative headers now take it, and does not guard its `chmod a-w` by uid, as `test_incremental.sh` does; a stale comment and a double blank line in `ask` were fixed.

### User review (2026-12-22)

The user accepted the 36 added code lines against the cap of 30 (net −12), the empty `cove-c-headers.c` that stands at the in-memory C file's path while a question is parsed, and relative `-I` directories as they are: libclang is not given absolute ones, so the index and diagnostics keep their paths, and a project's own headers keep parsing each question in full. Neither further step measured in the plan (a question unit kept per C file, or three threads parsing ahead) is wanted.
