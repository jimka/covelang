// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <map>
#include <ostream>
#include <set>
#include <string>
#include <vector>

#include "program.h"

namespace cove {

/**
 * Discover every module reachable from the entry file and compute the build order.
 *
 * Runs only the import pre-pass on each file (spec 2.1). A module's name is its path relative to the source root,
 * so `root/net/http.cove` is `net::http`, and `import net::http;` looks for that file.
 *
 * @param entry_path - the program's entry file.
 * @param root - the source root; empty means the entry file's directory.
 * @param library_dirs - searched in order after `root`, from library_dirs().
 * @param program - receives the modules and build order.
 * @returns false if any module is missing or malformed; errors are already reported.
 */
bool load_program(const std::string &entry_path, const std::string &root, const std::vector<std::string> &library_dirs,
                  Program &program);

/**
 * Discover the modules of a test build (spec 7.8): each test file as an entry, std::test, and what they import, and
 * compute the build order. Sets `program.test_modules` and makes the first test file `program.entry`.
 *
 * @param files - the test files, each under `root`; not empty.
 * @param root - the source root.
 * @param library_dirs - searched in order after `root`, from library_dirs().
 * @param program - receives the modules and build order.
 * @returns false if any module is missing or malformed; errors are already reported.
 */
bool load_tests(const std::vector<std::string> &files, const std::string &root,
                const std::vector<std::string> &library_dirs, Program &program);

/**
 * Discover the modules of `files`, each an entry, and what they import, and compute the build order: load_tests
 * without the test files' marking and std::test, as `cove test` loads the files it does not test (spec 7.8).
 *
 * @param files - the entry files, each under `root`; not empty. The first is `program.entry`.
 * @returns false if any module is missing or malformed; errors are already reported.
 */
bool load_files(const std::vector<std::string> &files, const std::string &root,
                const std::vector<std::string> &library_dirs, Program &program);

/**
 * Discover every module of the source root `root`, each found by module search as an import finds it, and what they
 * import, and compute the build order, as `cove fmt` loads a project; a file of `root` no module is in is not read.
 *
 * @returns false if any module is missing or malformed, or `root` holds none; errors are already reported.
 */
bool load_source_root(const std::string &root, const std::vector<std::string> &library_dirs, Program &program);

/**
 * Discover the modules at `paths`, each found by module search as an import finds it, and what they import, and
 * compute the build order; the modules at `paths` come first in `program.modules`, in order.
 *
 * @returns false if any module is missing or malformed, or `paths` is empty; errors are already reported.
 */
bool load_modules(const std::set<std::vector<std::string>> &paths, const std::string &root,
                  const std::vector<std::string> &library_dirs, Program &program);

/**
 * The files `program` read or looked for: every module's file, each path the import pre-pass looked at, each file a C
 * header parse, the `#if` decision's `-E` run or a question kept for the run only read, and the files the test build
 * scanned for marks.
 */
std::set<std::string> files_read(const Program &program);

/**
 * Why no module of `program` is in `file`, a file of the run: that its module's file is another, as for another
 * target's target file, that it is outside the source root or no `.cove` file, why its path cannot name a module, or
 * only that no module is in it.
 */
std::string why_unread(const Program &program, const std::string &file);

/**
 * The directories searched for modules after the source root: each COVE_PATH entry, then the system directory
 * (spec 2.6). Each is absolute, so the list stays valid after a project command changes directory, except the
 * default system directory where /proc/self/exe cannot be read (outside Linux): set COVE_HOME there.
 */
std::vector<std::string> library_dirs();

/** A module an import could name (importable_modules). */
struct Importable {
    /** The module's file, as diagnostics name it. */
    std::string file;

    /** Whether it is a test file of a project's source root (spec 7.8), which an editor offers only in a test file. */
    bool test_file = false;

    /** Whether it is a module of the source root, else of a library directory. */
    bool in_source_root = false;
};

/**
 * Every module an import could name in `program`'s build, by module path: each loaded module, then each module path of
 * a `.cove` file under a search directory, unsaved ones included, that module search finds (spec 2.6, 2.7). A source
 * root inside the system directory's `std` gives only loaded ones: its files are `std::…` there.
 */
std::map<std::string, Importable> importable_modules(const Program &program);

/** Print each module's imports and the build order, for `cove deps`. */
void print_module_graph(const Program &program, std::ostream &out);

} // namespace cove
