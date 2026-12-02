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

/** Whether a function of `Program::tests` is a benchmark: it has `[[bench]]` (spec 7.8). */
bool is_bench(const Symbol &sym);

/**
 * Check every `[[test]]` and `[[bench]]` mark in the program, each an error unless it marks a valid test, and in a test
 * build what it cannot hold: in a test file a `main`, an `[[export]]` or a function that hides one of a module under
 * test (spec 7.8). In a test build, rename a `main` outside the test files `<prefix>__main` (spec 7.9), fill
 * `program.tests` with the tests and the benchmarks, warn about a test file without either that no other test file
 * imports, and scan the files of `program.source_files` that the build does not load for marks. Runs after
 * declaration collection, before function bodies are parsed: the marks are found in the tokens.
 *
 * @returns false if any error was reported.
 */
bool collect_tests(Program &program);

/** The function of std::test that `expr` calls when that is mock or unmock (spec 7.9), else null. */
const Symbol *mock_function(const Expr &expr);

/**
 * Check `call`, in `caller`'s body (null at file scope) in `module`, if it calls mock or unmock, and record what it
 * mocks where mocks have hooks (spec 7.9).
 */
void check_mock(Program &program, const Module &module, const Expr &call, const Decl *caller);

} // namespace cove
