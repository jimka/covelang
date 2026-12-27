# Tests and benchmarks

## Testing

A test is a `[[test]]` function in a `*_test.cove` file under `source/`, at any depth, beside the code it tests
([spec 7.8](../spec/7-8-tests.md), [std::test](../std/test.md)). `cove test` builds every such file, what they import and
`std::test` into one program, `build/debug-test/<name>`, with a generated `main` that holds the table of tests, then
runs each test in a process of its own, up to `-j N` at once, and prints each as it ends. `source/main.cove` is not part
of it, so a library without one can be tested, and no other command reads a test file that `source/main.cove` does not
import.

```text
score/
  cove.project
  source/score.cove        the module under test
  source/score_test.cove   its tests, module score_test
  build/debug-test/        c/ and obj/ as for a profile, the executable score, and the lock file beside it
```

A run with `clamp` of the [std::test](../std/test.md) example broken:

```console
$ cove test -j 1
FAIL score_test::clamps_high_scores (1 ms): a check failed
source/score_test.cove:6: check failed: test::equal<int>(score::clamp(250), 100);
       got: 250
  expected: 100
ok   score_test::tens_checks_its_argument (1 ms)
1 passed, 1 failed, 0 skipped
```

A passing test's output is hidden; any other's follows its line. Each test runs as
`<exe> <module::name> --results <file> --alarm <seconds>`, and `std::test` appends a line to that file for each fact the runner needs: a
check failed, the test skipped, an abort is expected with a text from a point of the output on, the test's function
returned. Every process of the test writes to it, a forked child's too. The runner judges the test from that file, how
its process ended and what it printed, by the first row that applies, where `<ending>` is the signal's description as
`strsignal` gives it, such as `Segmentation fault`, or `exit status <n>`:

| What happened | Printed | Counts as |
|---|---|---|
| still running after `--timeout` seconds (default 10), or more than 1 MiB of output | killed; `FAIL …: timed out after <s> s` or `FAIL …: printed more than 1 MiB` | failed |
| `std::test` or the runner found the test written so that it cannot be judged, as an `expect_abort` text over 256 bytes or, at `expect_abort`, a descriptor 2 that is not the log | `FAIL …: <why>` | failed |
| a check failed, in any process of the test | `FAIL …: a check failed` | failed |
| `test::skip` ran, in any process of the test | `skip <name> (<ms> ms)`, then its output | skipped |
| `expect_abort(text)` ran, and the test returned and exited 0 | `FAIL …: expected an abort, but the test returned` | failed |
| `expect_abort(text)` ran, and the process ended otherwise than by `SIGABRT` | `FAIL …: expected an abort, got <ending>` | failed |
| `expect_abort(text)` ran, and the process ended by `SIGABRT` | `ok   <name> (<ms> ms)` if it printed `text` after the call, else `FAIL …: aborted, but printed no "<text>" after expect_abort` | passed or failed |
| the test returned, and the process exited 0 | `ok   <name> (<ms> ms)` | passed |
| the test returned, and the process ended otherwise, as LeakSanitizer's exit 23 or an `atexit` handler's | `FAIL …: <ending> after the test returned` | failed |
| a signal before the test returned, such as a crash or an abort it did not expect | `FAIL …: <ending>`, such as `FAIL …: Segmentation fault` | failed |
| an exit before the test returned, `exit(0)` and `_Exit(96)` included | `FAIL …: exit status <n> before the test returned` | failed |

An exit status alone passes no test, so neither `exit(0)` nor a status of its choosing can fake a pass, and no forked child
can hide a failed check. The results file is removed when the test has been judged.

The last line gives the totals, and the status is 0 only if a test ran and none failed. `--filter TEXT` runs the tests
whose `module::name` contains `TEXT`, or, when one is named exactly `TEXT`, that test alone: with `v_test::push` and
`v_test::push_many`, `--filter push` runs both and `--filter v_test::push` the first. No test files, none with a
`[[test]]`, or a filter that matches nothing is an error, status 1. A test reads end of file on its standard input.

`--release` builds `build/release-test/` with the release profile, whose `asserts` is off by default, so `NDEBUG` is
defined and a test of an `assert` skips. `--cflag -UNDEBUG` keeps them for one run, optimized, as the `asserts`
paragraph above says. `cove test` adds no flag of its own to the profile's.

The executable runs one test without the runner, for a debugger: it exits 0 for a pass, 1 for a failure, also one that
`std::test` finds it cannot judge, and 97 for a skip, and run without a name or with an unknown one, it lists the tests
and exits 2. A test that expects an abort ends by `SIGABRT` when it aborts, whatever it printed and a failed check
before included, as only the runner checks those, and fails with "expected an abort, but the test returned" when it
returns. The process may write a core file there, as the user's limit allows; a test that `cove test` runs writes none:
under the runner, `std::test` sets its soft `RLIMIT_CORE` to 0, and `expect_abort` marks the process not dumpable, so
no `core_pattern`, a pipe to a crash reporter included, dumps an expected abort; a process the test forks to abort on
purpose calls `expect_abort` before it too. A test that has not called `expect_abort` stays dumpable, so it reads its
own `/proc/self` files and a debugger can attach to it.

```console
$ gdb --args build/debug-test/score score_test::clamps_high_scores
```

- Tests run in the project directory, at once and in no fixed order, so give the files a test writes names of its
  own, or run with `-j 1`.
- A second `cove test` in the same profile waits until the first ends, and says so
  ([Builds at once](compiling.md#builds-at-once)).
- A sanitizer needs one option, `cove test --cflag -fsanitize=undefined`, or an entry in both `cflags` and `ldflags` of
  `cove.project`. `cove test` runs each test with `UBSAN_OPTIONS` set to `halt_on_error=1`, followed by `:` and the
  user's own `UBSAN_OPTIONS` when set, so UBSan's first report ends the test with exit status 1, which fails it, and no
  `-fno-sanitize-recover` is needed. A later option wins, so the user's own `halt_on_error=0` lets the test go on.
  UBSan's minimal runtime (`-fsanitize-minimal-runtime`) reads no options and only prints. ThreadSanitizer reads no such
  option from `cove test`: a race's report lets the test go on, and its exit status 66 at the end fails the test.
- Under `--release` there are no mocks: a test that calls `test::mock` or `test::unmock` is reported as `skip`, and the
  rest test the code that ships ([std::test](../std/test.md#mocks)).
- A file whose name, or the name of a directory it is in under `source/`, starts with `.` is not a test file, so an
  editor's lock file such as `.#score_test.cove` is left alone.
- Only a project has test files. A single file named on the command line, and every module its build loads, is no
  test file whatever its name, so `cove check x_test.cove` reports a `[[test]]` in it with `'x_test.cove' is not a
  test file, as the build is of a single file named on the command line, and only a project's build has test files`,
  also for a file under a project's `source/`, and `cove test` and `cove check --tests` take no file.
- A link under `source/` to a directory outside it is followed, so `source/ext -> ../ext` makes `ext/net_test.cove`
  the test file `ext::net_test`. A link to a directory inside `source/` is not followed, as its files are found under
  their own path, and a directory reached a second time through a link, the source root included, is an error, since its
  modules would get two names.
- `cove test` reads every other `.cove` file under `source/` too, the ones no test file imports, for a misplaced
  `[[test]]` or `[[bench]]`, which is an error; such a file that does not lex fails the run with the lexer's error. A
  file whose text holds a mark is loaded with what it imports, and the C compiler decides its `#if` lines as its own
  build would, so a mark under `#if 0` is no error; when its imports cannot be loaded, the run fails, as Cove cannot
  tell whether the mark is compiled. Every mark's error ends with the condition it fails, as
  `'source/scratch.cove' is not a test file` or `'f' is static`.
- Code that several test files share goes into a helper for tests, a `*_test.cove` file without tests, which gets
  the warning that a test file has no test only when no test file imports it.
- Limits: a process that a test starts and does not wait for keeps running after it, and what it records after the
  test's process ended does not count. A `core_pattern` that pipes dumps to a program still dumps a test that crashes
  without expecting an abort, and a program that a test runs with `exec`, which is dumpable again, when it crashes;
  either keeps the soft `RLIMIT_CORE` of 0, so a file `core_pattern` writes nothing. Once a test under `cove test` has
  called `expect_abort`, it can no longer read its own `/proc/self` files, and a debugger cannot attach to it, which a
  direct run still allows.

## Benchmarks

A benchmark is a `[[bench]]` function in a test file, under the rules of a test, that measures its code with
[std::bench](../std/bench.md). `cove test` compiles the benchmarks but does not run them; `cove test --bench` runs the
benchmarks instead of the tests:

- It builds `build/release-test/`, the same build as `cove test --release`, so `asserts` is off by default and a
  benchmark that calls `test::mock` is skipped. `--release --bench` means the same.
- The benchmarks run one at a time, in source order, each in a process of its own. Each prints as a test does,
  `ok   <name> (<ms> ms)`, followed by the lines it printed, a passing benchmark's too.
- There is no time limit unless `--timeout N` gives one.
- `-j N` sets only how many C files compile at once.
- `--filter TEXT` selects among the benchmarks as among tests. No `[[bench]]` function at all, or a filter that
  matches none, is an error, status 1.

```console
$ cove test --bench --filter memchr
ok   find_test::find_against_memchr (634 ms)
find_byte 4 KiB               1651.95 ns/op  ±1.7%
memchr 4 KiB                    20.10 ns/op  ±4.5%  0.0122x find_byte 4 KiB
1 passed, 0 failed, 0 skipped
```

The debug or release executable runs one benchmark by name, as it runs a test: `build/release-test/find
find_test::find_against_memchr`. Run benchmarks on a quiet machine, and to compare instruction sets, set `-march` flags
in the release profile's `cflags` ([Instruction sets](compiling.md#instruction-sets)).

`make bench-compare` measures std against C, C++, Rust and Zig ([How std compares](../performance.md)).
