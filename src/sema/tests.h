// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>
#include <vector>

#include "program.h"

// Tests (spec 7.8): the `[[test]]` functions of the test files, which `cove test` builds into one program.

namespace cove {

/** A test's name as `cove test` prints and selects it: `module::name`. */
std::string test_name(const Symbol &test);

/** Whether a function of `Program::tests` is a benchmark: it has `[[bench]]` (spec 7.8). */
bool is_bench(const Symbol &sym);

/**
 * Check every `[[test]]` and `[[bench]]` mark in the program, each an error unless it marks a valid test, with the
 * first condition its symbol fails, and in a test build what it cannot hold: in a test file a `main`, an `[[export]]`
 * or a function that hides one of a module under test (spec 7.8). In a test build, rename a `main` outside the test
 * files `<prefix>__main` (spec 7.9), fill `program.tests` with the tests and the benchmarks, and warn about a test file
 * without either that no other test file imports. Runs after declaration collection, before function bodies are
 * parsed: the marks are found in the tokens. The files the build does not load are judged by marked_unloaded_files and
 * report_unloaded_marks.
 *
 * @returns false if any error was reported.
 */
bool collect_tests(Program &program);

/**
 * In a test build, the files of `program.source_files` it does not load whose tokens hold a `[[test]]` or `[[bench]]`
 * mark as written, before the C compiler decides their `#if` lines; each file read is kept in `scanned_files`.
 *
 * @param ok - set to false after reporting a file that cannot be read or does not lex, as Cove cannot tell whether it
 * holds a mark.
 */
std::vector<std::string> marked_unloaded_files(Program &program, bool &ok);

/**
 * Report each mark in the modules of `scan` whose files are among `files`, on the lines the C compiler keeps there, as
 * a mark in a file the test build does not load, which no valid test can hold (spec 7.8).
 *
 * @param scan - the program load_files loaded from `files`, with its `#if` lines decided (CReader::decide_lines).
 * @returns false if it reported one.
 */
bool report_unloaded_marks(const Program &scan, const std::vector<std::string> &files);

/** The function of std::test that `expr` calls when that is mock or unmock (spec 7.9), else null. */
const Symbol *mock_function(const Expr &expr);

/**
 * Check `call`, in `caller`'s body (null at file scope) in `module`, if it calls mock or unmock, and record what it
 * mocks where mocks have hooks (spec 7.9).
 */
void check_mock(Program &program, const Module &module, const Expr &call, const Decl *caller);

/** Whether `path`, an expression's name, is of a C function or a binding a test mocks, in code that follows it (7.9). */
bool is_mocked_c_function(const Mocks &mocks, const NamePath &path);

} // namespace cove
