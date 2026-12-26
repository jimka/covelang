# backend-driver: backend, driver, project, tests.cpp

Measured on a copy of `tests/std` as a project (118 modules, 322 generated files, 6.1 MB of C), warm header cache, release cove, `instructions:u`. Stage figures come from a copy of the compiler with early exits.

| stage of `cove test`, nothing changed | instructions | share |
|---|---|---|
| up to the backend | 2,659 M | 65% |
| printing C (`emit_program`) | 997 M | 24% |
| writing (unchanged) files | 11 M | 0.3% |
| deciding that nothing needs compiling, then one test | about 400 M | 10% |

Printing is 27% of `cove check --tests` too, since `check` prints everything for the errors printing finds, and 11% of a hello-world check. Backend memory is small: 157 MB live before printing, 169 MB after; all C text is held until the end (`PendingFile`), about 11 MB. There is no memory finding here.

## 1. Finding the next line mark is quadratic (verified, fixed and measured in a copy)
- `src/backend/c_statements.cpp`, `next_mark`: `min(text.find(MARK_START), text.find(FORWARD_MARK_START))`. A text without forward marks, nearly all, is searched to its end once per mark by the second `find`. `CWriter::write` and `without_marks` call it for each mark, and each expression leaf has a mark.
- Cost: 233 M of the 997 M instructions of printing std's tests, 6% of the whole check. It explodes on tables: a one-line `int t[]` of 64,000 numbers takes 7.20 s of CPU to check, 0.07 s with the fix. Printing 4,000 multi-line elements costs 261 M instructions, 16,000 cost 4,121 M (15 M with the fix).
- Proposal: search for `\n` and look at the next byte. +6/-1 lines. Generated C of std's tests is identical (paths normalized).
- Risk none, effort trivial, memory unchanged. No gap or decision touched.

## 2. The build reads and digests every input itself, though the header reader already did, and does it too late (verified; also a wrong-output bug, B1)
- `src/backend/cc.cpp` `input_digest`, `object_is_stale`, `compile_incrementally`; `src/support/source.cpp` `files_digest`. Per object, every file of its `.d` is read, concatenated into one string and hashed: 14,465 header reads for 568 different headers in std's tests.
- `HeaderReader` holds per-run digests of the same headers already (`_files`, `_current`, `current_digest` in `src/sema/c_headers.cpp`): two mechanisms for one fact.
- After a compile the digest is taken from the files as they are *then*, not as clang read them: B1.
- Proposal: one table for the run, path to digest, the first read wins, in `support/source`, used by the header reader and `cc.cpp`. An object's `.sum` is the digest of its files' digests. A header edited after the front end read it then leaves a `.sum` that does not match, so the next build compiles again: at worst one compile too many, never a stale object. A file only clang read (a header of `cove-assert.c`, clang's own) is first read after the compile, so it keeps today's small window unless its time is also compared with the compile's start.
- Measured with a per-run memo alone, in the copy: 400 M to 158 M instructions for that step. With finding 1, a no-change `cove test` goes from 0.69 to 0.48 s CPU (user and system), and `check --tests` from about 0.52 to 0.46 s.
- About +25/-25 lines (estimate), low risk, small effort. Memory: some 60 KB of digests (estimate), and the concatenated copies go.
- The `--unsaved` texts, which the header reader digests, must not reach a build's table; a build takes no `--unsaved`.

## 3. Four pipelines build an executable (verified by reading)
- `src/main.cpp`: `build`, `build_and_run`, `build_project`, `test_project` each write out `make_cc_command`, `generate_c`, `compile_incrementally`, `write_debug_names`, and two of them `check_cpu_gains` and `keep_cpu_copies`. What differs is data: directory, executable, profile, lock.
- They have drifted. `cove test` and `cove run FILE` lock their directory; project `build`, `run` and `emit`, and `cove build FILE`, do not (B2). "Is this a single file" is asked as `opts.entry.empty()` in `make_cc_command` and as `project != nullptr` elsewhere. `opts.command` is compared with a string 25 times, `generate_c` deriving its modes from it.
- Proposal: a `BuildTarget { const Project &project; const Profile &profile; std::string dir; std::string exe; bool lock; }`, made once per command, and one `build_target(opts, target, program)` which locks, prints, compiles, writes names and checks gains. The commands keep only what follows. A `Goal` enum (`Check`, `Emit`, `Build`, `Format`, `Names`) replaces the string tests in `generate_c`. `lock_build` moves from `test_runner.cpp` to the build code.
- About -60 net lines (estimate), low risk, small effort, no cost in speed. Moving it out of the 1,789-line `main.cpp`, which also holds the option parser, the run cache's pruning and the query's child processes, would make each readable alone.
- The lock is a new behaviour for two builds at once (the second waits), so the user should say yes to it. `check` must stay without a lock.

## 4. An option is described in five places (verified by reading)
- `src/main.cpp`: `USAGE`, the `takes_value` chain and the flag chain in `parse_options`, the chain in `take_option_value`, and `OPTION_USES`. The last `else` of `take_option_value` takes any value option not named above it as `--cflag`, so one forgotten there silently becomes a compiler flag.
- Proposal: one row per option: name, value or not, commands, mode, hint, and a function that stores it. Parsing, the misuse check and the usage's option lines read it.
- About -50 net lines (estimate), low risk, small effort.

## 5. The printer's context is a global with fields set and reset around calls (verified; the gain is an estimate)
- `src/backend/instances.h` `Instances` is the registry of copies *and* the printer's state: `in_static_initializer`, `in_macro_argument`, `printing_callee`, `expansion`, `cpu_function`, `cpu_set`, `declared_functions`, `adapters`, `guards`, `printed_assert`. It is reached through `active_instances()`, 52 lines of code in five files. The header says why: the printer "is a set of free functions with no context parameter". `declarator_entry_text` resets `in_static_initializer` to false rather than to its earlier value, the kind of slip this invites; I found no program it breaks.
- Expressions are built inside out as strings, with line marks as text (`"\n\x01" line "\x01"`) that `write`, `without_marks` and `forward_marks` parse again. std's tests: 165,341 calls of `expr_text` returning 6.9 MB, 219,746 marks made. The copying is only about 1.5 times the output; the cost is allocations and marks.
- Proposal: a `Printer` class that holds the state above and the registry by reference, and appends to one `CText { std::string text; std::vector<Mark> marks; }`, a mark being an offset, a line and whether it only pads. `forward_marks` becomes a flag on a range of marks, `without_marks` leaves them out, and nothing scans text for marks, so finding 1 cannot come back.
- Touches most of `c_printer.cpp` and `c_statements.cpp` (about 2,100 lines); net about -50 (estimate). After finding 1 it may save 30 to 45% of what printing still costs, about 6 to 9% of a check (estimate from a cycle count per function, not a prototype). Risk medium, though byte-identical output is an exact test. Effort medium. Do finding 1 first; this one only if the shape of the printer matters to you.

## 6. Generic copies are found twice, by the checker's walk and again by printing (verified that both exist; the proposal is likely, not proven)
- `src/sema/check_copies.cpp` (`CopyUse`, `CopyFacts`, `copied_by`, `endless_copy`) and `src/backend/instances.cpp` (`called_name`, `copy_name`, `fits`, `endless_generic`, `endless_named`) both resolve each use with `copied_function` and `bound_callee` and both enforce the depth limit of spec 8.5. The checker's walk starts with an empty `seen` for every root, so shared copies are walked again for each. Names are claimed only while printing.
- Proposal: a program-wide table of copies and instances that the checker's walk fills, with names claimed there; printing looks copies up. The backend's `fits` and part of the endless walk go.
- Closes the known gap in `generated-c.md` that a clash between two copies' names is reported only once the program has no other error.
- It does not by itself free `check` from printing: macro-call questions (`settled_text`, 286 in std's tests), the order of definitions (`TypeOrder`), the declaration cycles of `emit_declarations` and mocks in static initializers are also found there.
- Copies keyed by `inline` parameters' functions, always-inline copies and instances that only printing spells are the hard part. Large effort, medium to high risk, perhaps -100 lines (guess). Plan it only together with other work on generics.

## Bugs
- **B1. A header edited while its program compiles leaves a stale executable, for good.** Reproduced twice, with `cove build --release` and with `cove run --release --watch`. Program in `review2/backend-driver/race`: `main.cove` prints `NUMBER` from `source/n.h`, and `slow.cove` keeps the build going. Change `NUMBER` from 1 to 2 once `obj/main.o` exists and before the build ends. Every later `cove run --release` prints 1. Under `--watch` the change is noticed (`changed: source/n.h`) and the new run still prints 1. Cause: `.sum` is computed after the compiles (finding 2).
- **B2. Two builds of one project at once can fail.** 1 of 14 rounds of two overlapping `cove build`s, with an edit between them (six modules of 1,500 functions), ended with `C compiler '…/clang' failed (exit status 1)` and no diagnostic from clang; 37 rounds with small modules did not fail. Cause not traced: the two share the C files, objects and `.log` files, and nothing locks a project's build. The next build was right each time.
- Finding 1's 7 s for a 64,000-element table is a performance bug of its own.

## Leave alone
- Does the backend decide again? Mostly not. It prints what the checker recorded (receivers, conversions, temporaries, defers). What it resolves itself, a bound's callee in a copy, needs the copy's arguments and uses the checker's own functions.
- Printing a copy anew in each module: 1,880 printed, 1,520 different, so a cache would save at most 15% of the copies' text.
- `InstanceDefinitions`, a types header per import cycle, the guards of `guarded`: one mechanism each, and cheap.
- The caches' write by rename with a digest line, and scripts' lock and pruning. The two pruners (`prune_cache`, `prune_run_dirs`) look alike but remove files and locked directories by different rules.
- `cove query`'s child process per check, and `--watch` starting a new cove per run.
- `TypeOrder`'s own walk of type definitions: name resolution's `declaration_uses` covers functions and variables, not what a type needs complete.

## Not looked at
- `tests/run.sh` beyond its header and its uses of cove's environment; the Makefile was read and gave no finding.
- Header reading and its cache beyond the digests and pruning, the formatter, the query's answers, the index.
- Cost of the link and of `check_cpu_gains`; cross targets; behaviour on a full disk.
