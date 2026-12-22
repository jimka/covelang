// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>
#include <vector>

#include "program.h"

// The runner of `cove test` (spec 7.8, docs/build.md): finds the test files, keeps concurrent runs apart and runs each
// selected test in a process of its own.

namespace cove {

/** Seconds a test may run when `--timeout` is not given: far above a unit test's time, short enough to wait for. */
inline constexpr unsigned DEFAULT_TEST_TIMEOUT = 10;

/**
 * Find every `.cove` file under `root`, at any depth, sorted, following links to directories outside `root` and
 * skipping dot-names and what dot-directories hold.
 *
 * @param tests - receives the test files, those ending in `_test.cove`, each path starting with `root`.
 * @param all - receives every `.cove` file found, the test files included.
 * @returns false after reporting that `root` cannot be read or reaches a directory twice; true with no `tests` when it
 * holds no test file.
 */
bool find_test_files(const std::string &root, std::vector<std::string> &tests, std::vector<std::string> &all);

/**
 * Take an exclusive lock on `<out>.lock`, waiting for another run that holds it, and keep it until cove exits or
 * replaces itself with a program, as the lock file is not inherited.
 *
 * @param out - the build's directory: `build/<profile>-test`, or the directory where `cove run` builds a file.
 * @param report - whether to report a failure; `cove run` builds elsewhere instead.
 * @returns false, after reporting it if asked, when the lock file cannot be opened or locked.
 */
bool lock_build(const std::string &out, bool report = true);

/**
 * The tests `filter` selects, or the benchmarks when `benches` is set: the one whose `module::name` is `filter`, else
 * every one whose name contains it, in `program.tests` order. An empty filter selects every one of that kind.
 */
std::vector<const Symbol *> select_tests(const Program &program, const std::string &filter, bool benches);

/**
 * Run each test as `<exe> <module::name> --results <file> --alarm <seconds>`, at most `jobs` at once (0: one per core),
 * print each as it ends with what it printed if it did not pass, or always with `show_output`, then the totals. The
 * test's process sets that alarm, the timeout plus 5 s, and a soft core limit of 0, and an expected abort dumps no
 * core (`std::test::run`, `expect_abort`). Each is judged from the records its processes appended to its results file,
 * its end and its output (docs/build/testing.md, Testing). A test that runs longer than `timeout` seconds or prints
 * more than 1 MiB is killed and fails. UBSan's first report ends a test.
 *
 * @returns true if none failed; false also after reporting that a test could not be started or waited for.
 */
bool run_tests(const std::string &exe, const std::vector<const Symbol *> &tests, int jobs, unsigned timeout,
               bool show_output);

} // namespace cove
