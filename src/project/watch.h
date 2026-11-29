// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>
#include <vector>

namespace cove {

/** What `--watch` runs on each change (docs/build.md, Watching). */
struct WatchCommand {
    /**
     * The arguments of the cove each run starts: the command line without `--watch`; for `run`, `build` and nothing
     * from `--` on.
     */
    std::vector<std::string> args;

    /**
     * The directories whose `.cove` and `.h` files are watched, with `cove.project`: `source`, then each library
     * directory.
     */
    std::vector<std::string> roots;

    /**
     * `cove run --watch` only: the profile's output directory, `build/debug` or `build/release`; empty for other
     * commands.
     */
    std::string program_dir;

    /** `cove run --watch` only: the program's arguments. */
    std::vector<std::string> program_args;

    /** Where cove was started, where each run and the program start, as the command alone would. */
    std::string start_dir;
};

/**
 * Run `command` now and again after each change of the watched files, one run at a time. The project directory must
 * be the current one. Ends only when cove is killed, as by Ctrl+C.
 *
 * @returns false after reporting that a run could not be started.
 */
bool watch_project(const WatchCommand &command);

} // namespace cove
