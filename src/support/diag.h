// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>

#include "support/source.h"

namespace cove {

/** Thrown after a fatal diagnostic to abandon work on the current file. The diagnostic is already reported. */
struct FatalError {};

/** Report an error at a source location. */
void error(const Loc &loc, const std::string &message);

/** Report a warning at a source location. */
void warning(const Loc &loc, const std::string &message);

/**
 * Report later warnings as errors (`-Werror`, spec 6): they print as errors with " [-Werror]" appended and count in
 * error_count().
 */
void set_warnings_as_errors(bool enabled);

/** Hold every diagnostic back while `quiet` is true, to be taken by take_held_diagnostics; errors are still counted. */
void set_diagnostics_quiet(bool quiet);

/** The text of the diagnostics held back while quiet since the last call, which it forgets (cove query). */
std::string take_held_diagnostics();

/** Forget which errors were reported, so that a later check in this process counts its own (cove query). */
void forget_reported_errors();

/** Report a note that adds context to the previous diagnostic. */
void note(const Loc &loc, const std::string &message);

/** Report an error at a position in a file Cove does not read itself, such as a C header; no excerpt is printed. */
void error(const std::string &path, uint32_t line, uint32_t col, const std::string &message);

/** Report a warning at a position in a file Cove does not read itself, as that error does; the same warning once. */
void warning(const std::string &path, uint32_t line, uint32_t col, const std::string &message);

/** Report an error that has no source location, such as a bad command-line argument. */
void error_general(const std::string &message);

/** Report an error and throw FatalError. */
[[noreturn]] void fatal(const Loc &loc, const std::string &message);

/** Number of errors reported so far. */
int error_count();

} // namespace cove
