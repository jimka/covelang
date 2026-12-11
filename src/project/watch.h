// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>
#include <vector>

namespace cove {

/** The file, in the project directory, where each run `--watch` starts writes the files it read or looked for. */
inline constexpr const char *WATCH_LIST = "build/watch-files";

/** The environment variable that gives a run `--watch` started the absolute path of WATCH_LIST. */
inline constexpr const char *WATCH_LIST_VARIABLE = "COVE_WATCH_LIST";

/** What `--watch` runs on each change (docs/build/commands.md, Watching). */
struct WatchCommand {
    /**
     * The arguments of the cove each run starts: the command line without `--watch`; for `run`, `build` and nothing
     * from `--` on.
     */
    std::vector<std::string> args;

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
 * Run `command` now and again after each change of the watched files, one run at a time: `cove.project`, the `.cove`
 * and `.h` files under `source/`, and the files the last run that wrote WATCH_LIST read or looked for. The project
 * directory must be the current one. Ends only when cove is killed, as by Ctrl+C.
 *
 * @returns false after reporting that a run could not be started.
 */
bool watch_project(const WatchCommand &command);

} // namespace cove
