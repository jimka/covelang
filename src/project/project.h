// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <map>
#include <string>
#include <vector>

namespace cove {

/** The project file's name, looked for in the current directory and its parents. */
inline constexpr const char *PROJECT_FILE = "cove.project";

/** One build profile's settings, from `[profile.debug]` or `[profile.release]`. */
struct Profile {
    std::vector<std::string> cflags;
    std::vector<std::string> ldflags;

    /**
     * Compile and link with link-time optimization, `-flto=auto`, added before the package and user flags of both
     * commands.
     */
    bool lto = false;

    /** Keep C's `assert`s; when false, `-DNDEBUG` removes them, added before the package and user compile flags. */
    bool asserts = true;

    /** Include debug information; `--no-debug-info` on the command line turns it off whatever this says. */
    bool debug_info = true;
};

/** A `[pkg.<name>]` table: a pkg-config package's flags, used instead of asking pkg-config. */
struct Package {
    std::vector<std::string> cflags;
    std::vector<std::string> ldflags;
};

/**
 * The settings in cove.project, with their defaults. `c_visibility` is empty when not set; `libs` are linked as
 * -l<name>.
 */
struct Project {
    std::string name;
    std::string c_visibility;
    bool warn_c_names = false;
    bool warn_unused_imports = false;
    bool warn_missing_docs = true;
    std::vector<std::string> cflags;
    std::vector<std::string> ldflags;
    std::vector<std::string> libs;
    Profile debug{.cflags = {"-O0"}, .ldflags = {}, .lto = false, .asserts = true, .debug_info = true};
    Profile release{.cflags = {"-O2"}, .ldflags = {}, .lto = true, .asserts = false, .debug_info = true};

    /** The `[pkg.<name>]` tables, by package name. */
    std::map<std::string, Package> packages;
};

/**
 * Find the project the current directory belongs to.
 *
 * @returns the nearest directory at or above the current one that holds cove.project, or "" if there is none.
 */
std::string find_project_dir();

/**
 * Read cove.project in the current directory, a line-based subset of TOML.
 *
 * @param project - receives the settings; a key the file leaves out keeps its default.
 * @returns false after reporting the first problem in the file.
 */
bool load_project(Project &project);

/** The error message for an invalid project name, or "" if `name` is valid. */
std::string project_name_error(const std::string &name);

} // namespace cove
