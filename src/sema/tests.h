#pragma once

#include <string>

#include "program.h"

// Tests (spec 7.8): the `[[test]]` functions of the test files, which `cove test` builds into one program.

namespace cove {

/** Whether `module` is a test file: a module of the source root whose name ends in `_test` (spec 7.8). */
bool is_test_module(const Module &module);

/** A test's name as `cove test` prints and selects it: `module::name`. */
std::string test_name(const Symbol &test);

/**
 * Check every `[[test]]` in the program, and in a test build what it cannot hold: a `main`, and in a test file an
 * `[[export]]` or a function that hides one of a module under test (spec 7.8). In a test build, fill `program.tests`
 * and warn about a test file without a test. Runs after declaration collection.
 *
 * @returns false if any error was reported.
 */
bool collect_tests(Program &program);

} // namespace cove
