# 8. Tests

**Tests** (spec 7.8, `src/sema/tests.cpp`, `src/project/test_runner.cpp`):

- `cove test` finds every `.cove` file under `source/` whose path has no component starting with `.` (`find_test_files`, which follows a link to a directory outside the source root, skips one inside it and reports a directory reached twice, then adds, below the source root and below each directory the walk entered, each file `--unsaved` gave a text for, spelled by the path the walk reached that directory by, so one under a followed link is found as a saved one is (`add_unsaved_files`)), keeps them in `Program::source_files`, and loads each `*_test.cove` as an entry, with `std::test` through an `Import` of no location, into `Program::test_modules` (`load_tests` in `src/modules/module_graph.cpp`, `ModuleLoader::load_entries`, `add_entry` and `load_imports`, beside `search_dirs` and `finish_graph`, which `load_program` shares, and `load_files`, which loads entries without the test marking and `std::test`);
- a walk that finds no test file is no error of `find_test_files`, and `load` reports it;
- `source/main.cove` is not loaded, and no other command reads a test file.

`Program::is_test_build()` is a non-empty `test_modules`, and `Module::is_test_module`, which `add_module` sets by `test_module`, marks a module of a project's source root whose name ends in `_test`: `generate_program` sets `Program::project_build` for a project, and `check_unloaded_files` copies it into its scan with the other `BuildSettings`, so a single file has no test files.

## `[[test]]` and `[[bench]]` marks

`collect_tests`, after declaration collection and before function bodies are parsed, finds every `[[test]]` and `[[bench]]` mark in each loaded module's tokens (`test_marks`, a name after `[[` or a top-level `,` of an attribute list); `check_symbol` adds the marks without arguments of an exported, non-generic `void name()` with a body at file scope of a test module to a set of accepted places, and `report_marks` reports every other mark, in every build.

Each mark on a module-level symbol gets the first condition its symbol fails (`mark_problem`: not a test file, saying why when the build is not a project's, not a function, in an impl, static, no body, generic, takes parameters, does not return void; or, for a valid test, a mark with arguments), recorded in `Marks` by place, and `report_marks` appends it to the error, a mark on no such symbol keeping the bare message. Its result folds into `generate_c`'s `ok` after type checking, so a mark's error stops no stage.

In a test build it fills `Program::tests` in source order and rejects three things: a `main` in a test module, an `[[export]]` in a test module (a C name without `__`), and a function of a test module's impl on one instance that hides one of a module under test (`hidden_function`, spec 8.6); a test file without a test gets a warning unless another test file imports it, a helper for tests (`imported_by_tests`).

## Marks in files that no module loaded

The files of `Program::source_files` that no module loaded are judged by the driver after `generate_c` (`check_unloaded_files` in `generate_program`, also for `cove check --tests`): `marked_unloaded_files` lexes each as written (`load_source`, `tokenize`, the files kept in `Program::scanned_files`; a lexer error fails the run) and returns those whose tokens hold a mark; only those are loaded with what they import into a program of their own (`load_files`), lexed, given a `CcCommand` of their own (`make_cc_command`) and decided by `CReader::decide_lines` with a `CReader` of their own in `<c dir>/unloaded/`, which first reads their headers when one has a preprocessor line, then `report_unloaded_marks` reports each mark among their kept tokens as `'<path>' is not a test file`; a load that fails is reported, then one error says Cove cannot tell whether their marks are compiled.

## The program of a test build

The backend wraps each call whose result is `std::test`'s `Outcome`, whatever the callee, in `std__test__report__inline__` with the call's path, line and that line's text (`check_site_text` in `src/backend/c_printer.cpp`, a language item recognized by module and name), except calls in `std::test`'s file and of `report`; `report` prints only a failure that `_count_failure` left unreported (`std::test`'s thread-local `unreported`); `emit_test_main` writes `cove-test-main.c`, the table of `std__test__Case`s and a `main` that calls `std__test__run`. In a test build `collect_tests` renames a `main` outside a test file and marks it `Symbol::was_main`, whose body `emit_function_definition` ends with `return 0;`.

## Running the tests

The driver builds into `build/<profile>-test/`, whose lock it holds until the tests have ended ([stage 7](7-driver.md)), and runs each selected test (`select_tests`: an exact `module::name` alone, else every name containing `--filter`'s text) as `<exe> <name> --results <exe>.<n>.results --alarm <s>` with `start_process` (`src/backend/cc.cpp`), stdin at `/dev/null`; under the runner `std::test::run` sets the alarm of `--alarm`, `--timeout` plus 5 s or `--timeout` alone where the sum would wrap, and a soft `RLIMIT_CORE` of 0 (`leave_no_core`), and `expect_abort` marks the process not dumpable, so no `core_pattern` dumps an expected abort, while a test that expects none keeps its `/proc/self` files and a debugger's attach; stdout and stderr in one log file, `UBSAN_OPTIONS` starting with `halt_on_error=1` (`UBSAN_HALT`), polling with `waitpid(WNOHANG)` every 2 ms and killing with `SIGKILL` at the timeout or past 1 MiB of output (`run_tests`).

## The results file and the verdict

`std::test::run` opens the results file for appending, unbuffered, and every process of the test writes whole records to it with one `fwrite`: `failed` at a process's first failed check, `skipped`, `misused <why>` when `misused` ends a test it cannot judge as written (an overlong `expect_abort` text, a `stderr` stream that does not write to descriptor 2, by `stdio.h`'s `fileno`, or a descriptor 2 that cannot be sought and so is not the log), and from the test's own process only (`main_process`) `expect <device> <inode> <offset> <length> <text>`, the file of descriptor 2 (`fstat`) and its offset (`lseek`, once every stream is flushed), and `returned`.

`report_test` reads it with `read_results`, gives a misuse when `log_mismatch` finds that the record's device and inode are not those of the log it made the test's stdout and stderr (`stat`, before `take_log` removes the log), and decides the verdict in `judge`, the expected-abort rows in `judge_abort`, by the rules of docs/build/testing.md's table in order; no exit status alone passes.

## Mocks

Mocks (spec 7.9):

- `check_mock` in `src/sema/tests.cpp` checks `std::test::mock` and `unmock`, recognized by `mock_function`, compares a fake's type with its target's by `compatible` (a one-result fake may be a pointer to a function; one of unknown type is left to the printed `_Generic`), and records a Cove function with a body in its definition, `Decl::is_mocked`, and every other target in `Program::mocks`, a C name that `[[export]]` gives a Cove function resolved to it (`exported_function`);
- the resolver's `_names_target` lets their first argument name a method;
- `src/backend/mocks.cpp` prints the hooks: `hook_prologue` at the start of each definition of a mocked Cove function, which is called itself and not by its twin (`placed_twin`, [Backend](5-backend.md)), `use_text` at each use of a mocked C name or binding, a block-scope declaration of a function counting as the C name, `attributes_text` reporting a mocked C function as a `cleanup` argument, `mock_text` for the calls, and an adapter for several results;
- the hooks are declared in `cove_types.h` and defined in `cove-test-main.c`.

`lookup_exported` reaches a static from a test file (`Module::is_test_file`) and marks it `Symbol::is_reached`, which `storage_text` and `emit_declarations` give external linkage. A mocked C function, `CKind::Function`, is refused when `CReader::returns` ([stage 6](6-c-headers.md)) finds that a call of it cannot return, or cannot tell (`c_mock_refusal`, spec 7.9).

## Benchmarks

Benchmarks (spec 7.8): `[[bench]]` follows `[[test]]`'s checks in `check_symbol` and shares `Program::tests`, told apart by `is_bench`; `cove test --bench` sets `Options::release` as well as `Options::bench`, selects the benchmarks (`select_tests`' `benches`), runs them one at a time with no timeout unless `--timeout` gives one, and shows a passing one's output too (`run_tests`' `show_output`); `std::bench` is `lib/std/bench.cove`.
