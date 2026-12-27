# c-side: libclang, C headers, macros and constants

Paths are under `src/sema/` unless they say otherwise. "std" is `cove check --tests` on a copy of `tests/std`; "small" is
`cove check` of a hello world that imports `std::io`. Every run used its own cache, on the release build. Counts come
from an `LD_PRELOAD` shim over libclang's C API, and shares from `perf record -e instructions:u`. No proposal was
implemented: every saving below is a simulation over the recorded questions, or an estimate, as stated.

## What a command costs today

| | small cold | small warm | std cold | std warm |
|---|---|---|---|---|
| translation units parsed anew | 78 | 1 | 356 | 1 |
| units reparsed | 29 | 0 | 184 | 0 |
| CPU in those parses, ms | 667 | 0.1 | 8838 | 1.2 |
| CPU of the whole command, ms (with the shim) | 1187 | 54 | 15594 | 480 |
| peak RSS, MB | 120 | 95 | 310 | 233 |

- A warm run parses one unit, the empty one that asks the target.
- std cold, by kind: 99 header and target parses (2.7 s); 144 macro probe and alone-reading parses (2.6 s); 112 question
  units parsed anew (3.4 s, about 31 ms each); 184 question reparses (0.075 s, about 0.4 ms each).
- 97 module C files hold only 39 distinct header lines. `stdint.h` is read by 70 of them, `string.h` by 64. Each C
  file's headers are read about three times: for the declarations, for the macro probes, and for its questions.
- std asks 296 questions in 47 C files; small asks 51 in 8.
- Heap, std warm: reading the C side (`CReader::read`) takes live heap from 28 MB to 65 MB, so it adds 36 MB of the
  151 MB live at the end (peak 171 MB). 24,112 `CName` records of 336 bytes are 8.1 MB of it.

There are 22 writers of C text for libclang: 5 parse a unit of their own (headers, macro probes, headers read alone,
`assert`'s file, the target) and 17 go through `HeaderReader::ask`: roles, names, a file-scope declaration, one name,
whether a call returns, kept lines, copy uses, expansions, a value, a statement, a macro's type, an initializer, a macro
member, a constant, an enumerator, an enum's type, a name clash. The path (`ask`) is already one. The form is not
(finding 3).

## Findings, by value

### 1. Questions that no header can influence are asked again in every module's C file
`c_headers.cpp:5794` (`name_question`), `:5752` (`macro_roles`), `:4736` (`ask`), `:4271` (`question_unit`)

- **Cost (measured).** The name question is asked only of names no header declares, in these programs all `__builtin_…`.
  Those and the roles of `__builtin_…` calls are 85 of std's 296 questions, with 36 distinct texts, and 23 of small's
  51, with 13. Each can force a new unit of the module's headers, at 31 ms.
- **Proposal.** `ask` gets one more C file, holding only the command line's lines and the prelude, and uses it when the
  question depends on nothing of the module's: no Cove tags, no `#include`, and no identifier that the C file declares
  or defines as a macro (`c_meaning`). Its unit is kept beside the current one. `enum_question`'s "first module when
  there are no attributes" (`check_constant.cpp:1093`) is a special case of this rule and goes away.
- **Effect (simulated on the recorded questions).** New units fall from 112 to 80 on std and from 22 to 16 on small,
  plus one tiny one: about 1.0 s of 15.6 s, and 0.18 s of 1.2 s. The answers are also stored once for all programs,
  so a new program or an edited header line finds them on disk. Warm runs do not change. Memory: one near-empty unit.
- **Lines** about +30, −5. **Risk** small to medium, **effort** small. Two things to check when implementing: a header
  `#pragma` that changes a builtin's meaning (none known), and that the identifier test also covers names reached
  through command-line macros.
- **Decision touched:** "one question unit kept at a time" (ssot, Cold header reading, a plan choice). Its reason, 170 MB
  for a unit per C file, does not hold for one unit without headers.
- **Confidence:** counts verified, saving likely.
- **Tried and worse.** Keeping the last 2 or 4 units saves nothing (112 new units either way), 8 saves one.

### 2. Reading a parsed unit repeats the same lookups per macro, include and kind of answer
`c_headers.cpp:991` (`macro_shape`), `:1499` (`visit_include_directive`), `:2208–2226` (`macro_files`), `:4319–4734`
(`read_answer`)

- **Cost (measured, std cold).** Cove's own reading of parsed units is about 40 % of all instructions (32 % in `parse`,
  7.9 % in `ask`). In it: 433,639 calls of `clang_getFileContents`, 0.34 s, each a linear search in clang, for a few
  hundred files per unit; 286,904 calls of `clang_getLocation`, 0.26 s; and `read_answer` walks the unit's top level
  about 8 times per answer (`:4578, 4629, 4694, 4695, 4394, 4395, 4414, 4719`), 6.7 % of instructions. `macro_files`
  computes the shape of macros whose shape `read_macros` already has.
- **Proposal.** A per-parse map from `CXFile` to its text; keep each `MacroShape` until the unit is read; ask for the
  location only for a file entered more than once; one pass over the top level that sorts the cursors by kind, which
  `read_answer` then reads.
- **Effect (estimate).** 0.5 to 1 s of 15.6 s on std cold; nothing warm; no lasting memory.
- **Lines** about +40, −30. **Risk** small, **effort** small. **Confidence:** counts verified, saving likely.

### 3. A question has no type of its own: its kind is spread over strings, flags and one 17-field answer
Writers at `check_macros.cpp:21, 275, 303, 399, 505`; `check_constant.cpp:48, 598, 953`; `check_type.cpp:890`;
`check_c_names.cpp:135`; `collect.cpp:912–977`; `c_headers.cpp:5184, 5752–5861`. Reader at `c_headers.cpp:4319–4734`.

- **Cost.** Each writer spells probe names (`__cove_result__`, `__cove_constant__`, `__cove_null__`, …) as string
  literals in about 6 files, and `read_answer` finds them again by name. `MacroAnswer` (352 bytes) holds the fields of
  every kind, and each kind sets a few. The mode travels in the parameters `probe`, `warnings` and `keep` and in the
  members `_question_tags`, `_question_asked` and `_untold_lengths`. `warnings` and `probe` change the answer but are
  not in the digest that keys it (`:4745`). The snippets happen to differ today, so this is no bug yet; the next kind
  of question asked both with and without warnings would silently get the wrong answer.
- **Proposal.** `struct CQuestion { std::string text; std::vector<TagInfo *> tags; ProbeSet probes; bool warnings, keep; }`,
  with one function per probe that writes its C and records it in `probes`; `read_answer` reads only the probes asked.
  The digest is taken over the whole value. `value_snippet` and `__cove_expansion`'s two writers use the same builders.
  One struct with optional groups is enough; a class per kind would be more code.
- **Lines** about −80 net (estimate). **Risk** medium: the texts are cache keys and carry many special cases.
  **Effort** medium. Speed and memory neutral. **Confidence:** the problem is verified, the size a guess.
- The change to how struct tags are written into questions touches the same writers; do this after it.

### 4. Each cache record's fields are listed twice by hand, once to write and once to read
`c_headers.cpp`: `part_text` and `context_section` against `read_entries` (`:3589–4231`), `encoded` against `decoded`
(`:4846–4982`)

- **Cost.** About 25 positional fields of `CName` and about 17 of `MacroAnswer` are written in one order and read back in
  the same order elsewhere. A new field needs three edits, and one forgotten in the writer shows only on a warm run, as
  an answer that differs from the cold one.
- **Proposal.** One `template <class V> void fields(V &v, CName &c)` per record, used by a writer and a reader.
- **Lines** about −60 net (estimate). **Risk** small, **effort** small to medium. Speed neutral.
  **Confidence:** duplication verified, size a guess.

### 5. `c_headers.cpp` does eight jobs in one class whose members are the state of "the unit being read"
`c_headers.cpp:727–943`: about 75 methods and 45 members; the file is 5,979 lines

- **Cost.** `_record, _met, _drafts, _names_of, _out, _headers, _lines_of, _tokens` and others belong to one parse but
  live as long as the reader. `read_alone_keys` (`:3411`) parses again and overwrites them, and is right only because, as
  its comment says, nothing reads them afterwards. That order is nowhere enforced.
- **Proposal.** First a `UnitReading` struct that holds the state of one parse, created by `parse` and passed on, so
  that an alone reading has its own. Then split along the seams that exist: `c_lookups` (include directories, tested
  names, digests), `c_macros` (shape, role probes, pasting), `c_cache` (sections, parts, answers, pruning), `c_unit`
  (declarations, tags, attribution), `c_questions` (`ask`, `read_answer`), `c_meaning`, and `c_target`. `c_headers.h`
  keeps `CReader` as the only interface for the rest of the compiler.
- **Lines** about +100 (headers of new files). **Risk** small, **effort** medium. Speed and memory neutral.
  The first step has value alone; do the split after 2 to 4, which shrink the file.
- **Confidence:** verified.

### 6. Every `CName` holds its file names as strings of its own
`c_headers.h:30–127` (`CName::file`, `CPlace::file`)

- **Cost (counted in std's part files).** 24,112 records name 311 distinct files. The names take 32 bytes in each record
  twice, and 1.8 MB of heap in 30,000 allocations. `CPlace` is also in `MetTag`. The dozen `bool`s stand between larger
  fields and cost padding.
- **Proposal.** Files interned in `Program`, a pointer in the record, and the `bool`s together.
- **Effect (estimate).** About 3 MB of 151 MB live and 30,000 fewer allocations of 2.8 million in std warm.
- **Lines** about ±0. **Risk** small, **effort** small. **Confidence:** counts verified, effect estimated. Worth doing only
  with a file table for the whole compiler, should another area propose one.

### 7. Two functions write a Cove expression as C for a question (needs a closer look before a plan)
`check_macros.cpp:145–231` (`question_argument`, `macro_use_text`), `check_constant.cpp:1116–1308` (`written_constant`)

- They share `kept_as_written`, but each has its own stand-ins (`__cove_arg_<n>`, `__cove_value_<n>`) and its own rule
  for names. The difference is partly real: the first wants an argument's type and numbers the stand-ins by argument for
  `MacroAnswer::accesses`; the second needs its value. One stand-in writer with a caller-given name could serve both;
  one expression writer probably could not without a mode. Gain about 20 lines. **Confidence:** guess.

## Bugs found
None that I could reproduce. The missing `warnings` and `probe` in the answers' key (finding 3) is a latent flaw.

## Leave alone
- **Separate units for headers, macro probes and questions.** One unit per C file looks simpler, but on the median std C
  file it took 111.5 ms against 77.6 ms: the probes then deserialize the whole preamble.
- **The disk cache.** A warm run parses nothing but the target. From reading, the keys (libclang, cove's build ID,
  flags, file digests, lookups found) are right; the exceptions are already in ssot as known gaps.
- **Parts shared by digest** (`Program::c_parts`), and `c_meaning` as the one lookup.
- **Cove's constant evaluator.** It does not duplicate libclang: it takes C names' values from it, asks it only for macro
  calls and for enumerators it cannot evaluate, and gives the reasons (undefined, implementation-defined) that libclang
  does not. Asking libclang instead would cost 0.4 to 31 ms per constant.
- `clang_getNumDiagnostics` in loop conditions (`:2989`, `:4586`): 11 ms in all on std cold.

## Not looked at
What the remaining 28 MB of the C side's heap is made of; the time of cold runs on targets other than x86-64; how the
backend's guards and `index.cpp` use the records in detail; programs with very large headers (GTK). Cache invalidation
was read, not tested by editing headers. Building every context's index eagerly is 2.9 % of std warm; whether a
lazy one pays was not tried.
