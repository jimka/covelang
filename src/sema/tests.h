// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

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
 * Check every `[[test]]` in the program, and in a test build what it cannot hold: in a test file a `main`, an
 * `[[export]]` or a function that hides one of a module under test (spec 7.8). In a test build, rename a `main` outside
 * the test files `<prefix>__main` (spec 7.9), fill `program.tests` and warn about a test file without a test. Runs
 * after declaration collection.
 *
 * @returns false if any error was reported.
 */
bool collect_tests(Program &program);

/** The function of std::test that `expr` calls when that is mock or unmock (spec 7.9), else null. */
const Symbol *mock_function(const Expr &expr);

/**
 * Check `call`, in `caller`'s body (null at file scope), if it calls mock or unmock, and record what it mocks where
 * mocks have hooks (spec 7.9).
 */
void check_mock(Program &program, const Expr &call, const Decl *caller);

} // namespace cove
