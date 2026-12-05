// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "project/watch.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#include "backend/cc.h"
#include "project/project.h"
#include "support/diag.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

/** The running cove, which each run starts again; module_graph.cpp finds the system directory through it too. */
constexpr const char *SELF_EXE = "/proc/self/exe";

/**
 * How often the watched files are read: a run starts within half a second of a save, two looks later, and reading a
 * project with std (about 45 files, 300 kB) takes well under a millisecond.
 */
constexpr std::chrono::milliseconds POLL_INTERVAL{250};

/** How long a program gets to exit after SIGTERM before SIGKILL: time to clean up, short enough to wait for. */
constexpr std::chrono::milliseconds STOP_GRACE{1000};

/** How often stop_program checks whether the program has exited: often enough that a quick exit costs no wait. */
constexpr std::chrono::milliseconds STOP_POLL{10};

/** Cursor home, then erase the screen (ECMA-48 CUP and ED 2), which keeps the scrollback. */
constexpr const char *CLEAR_SCREEN = "\x1b[H\x1b[2J";

/** What the watcher watches: each file's path and its content's digest, or UNREADABLE. */
using WatchedState = std::map<std::string, std::string>;

/** The digest of a file that cannot be read, so that creating a file where a run looked for one changes the state. */
constexpr const char *UNREADABLE = "-";

/**
 * The state of cove.project, of the `.cove` and `.h` files under `source`, dot-names skipped, so that a new file there
 * starts a run, and of `listed`, the files the last run read or looked for.
 */
WatchedState watched_state(const std::vector<std::string> &listed) {
    std::vector<std::string> files = listed;
    files.emplace_back(PROJECT_FILE);
    std::error_code ec;
    fs::recursive_directory_iterator entry("source", fs::directory_options::skip_permission_denied, ec);

    for (; !ec && entry != fs::recursive_directory_iterator(); entry.increment(ec)) {
        std::string name = entry->path().filename().string();

        if (name.starts_with('.')) {
            entry.disable_recursion_pending();  // a dot-directory's files are skipped too
        } else if (name.ends_with(".cove") || name.ends_with(".h")) {
            files.push_back(entry->path().string());
        }
    }

    WatchedState state;

    for (const std::string &file : files) {
        std::string text;
        state[file] = read_file(file, text) ? text_digest(text) : UNREADABLE;
    }

    return state;
}

/** The lines of the watch list at `path` (WATCH_LIST), the files a run read or looked for; none if it cannot be read. */
std::vector<std::string> read_watch_list(const std::string &path) {
    std::string text;
    std::vector<std::string> lines;

    if (!read_file(path, text)) {
        return lines;
    }

    for (size_t start = 0; start < text.size();) {
        size_t end = std::min(text.find('\n', start), text.size());
        lines.push_back(text.substr(start, end - start));
        start = end + 1;
    }

    return lines;
}

/**
 * Start `argv` in `dir`, where cove was started, so that it takes relative paths, a relative `COVE_PATH` entry among
 * them, as the command alone would; cove stays in the project directory.
 *
 * @returns the child's pid, or -1 if it could not be started (start_failure says why).
 */
pid_t start_in(const std::string &dir, const std::vector<std::string> &argv) {
    std::error_code ec;
    fs::path project_dir = fs::current_path(ec);
    fs::current_path(dir, ec);
    pid_t pid = start_process(argv, "");
    fs::current_path(project_dir, ec);

    return pid;
}

/** Print the line that ends a run, with the exit status of the run or of `cove run`'s program. */
void report_waiting(int status) {
    std::cerr << "waiting for changes (exit status " << status << ")\n";
}

/**
 * Start the program of `cove run --watch`, named as cove.project now names the project, in the directory cove was
 * started from.
 *
 * @returns the program's pid, or -1 after reporting that cove.project could not be read or the program not started.
 */
pid_t start_program(const WatchCommand &command) {
    Project project;

    if (!load_project(project)) {
        return -1;
    }

    std::string exe = fs::absolute(command.program_dir + "/" + project.name).string();
    std::vector<std::string> argv = {exe};
    argv.insert(argv.end(), command.program_args.begin(), command.program_args.end());
    pid_t pid = start_in(command.start_dir, argv);

    if (pid < 0) {
        error_general("cannot run '" + exe + "': " + start_failure());
    }

    return pid;
}

/** Stop the program `pid` with SIGTERM, then SIGKILL after STOP_GRACE, and reap it; nothing for a pid below 1. */
void stop_program(pid_t pid) {
    if (pid < 1) {
        return;
    }

    kill(pid, SIGTERM);
    auto deadline = std::chrono::steady_clock::now() + STOP_GRACE;
    int status = 0;

    while (waitpid(pid, &status, WNOHANG) == 0) {
        if (std::chrono::steady_clock::now() >= deadline) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);

            return;
        }

        std::this_thread::sleep_for(STOP_POLL);
    }
}

/**
 * The files whose state differs between `built` and `now`, created and removed ones included, sorted and joined by
 * ", ", as the line before a run names them.
 */
std::string changed_files(const WatchedState &built, const WatchedState &now) {
    std::set<std::string> files;

    for (const auto &[file, digest] : now) {
        auto old = built.find(file);

        if (old == built.end() || old->second != digest) {
            files.insert(file);
        }
    }

    for (const auto &entry : built) {
        if (!now.contains(entry.first)) {
            files.insert(entry.first);
        }
    }

    std::string text;

    for (const std::string &file : files) {
        text += (text.empty() ? "" : ", ") + file;
    }

    return text;
}

/**
 * Wait until the watched files (watched_state of `listed`) differ from `built` and two looks in a row agree,
 * reporting the exit of `cove run`'s program if it ends meanwhile.
 *
 * @param built - the state the last run read: the state before it of each file both it and the run before read.
 * @param program - the running program, or -1; set to -1 once it has exited.
 * @returns the files whose change ends the wait (changed_files).
 */
std::string wait_for_change(const std::vector<std::string> &listed, const WatchedState &built, pid_t &program) {
    for (WatchedState seen = built;;) {
        std::this_thread::sleep_for(POLL_INTERVAL);
        int wait_status = 0;

        if (program > 0 && waitpid(program, &wait_status, WNOHANG) == program) {
            report_waiting(exit_status(wait_status));
            program = -1;
        }

        WatchedState now = watched_state(listed);

        if (now != built && now == seen) {
            return changed_files(built, now);
        }

        seen = now;
    }
}

} // namespace

bool watch_project(const WatchCommand &command) {
    std::vector<std::string> argv = {SELF_EXE};
    argv.insert(argv.end(), command.args.begin(), command.args.end());
    std::string list = fs::absolute(WATCH_LIST).string();
    std::vector<std::string> listed = read_watch_list(list);

    for (std::string changed;;) {
        WatchedState before = watched_state(listed);

        if (!changed.empty()) {
            if (isatty(STDOUT_FILENO) != 0) {
                std::cout << CLEAR_SCREEN << std::flush;
            }

            std::cerr << "changed: " << changed << "\n";
        }

        // Only the run gets the variable, not cove run's program, which start_program starts.
        setenv(WATCH_LIST_VARIABLE, list.c_str(), 1);
        pid_t run = start_in(command.start_dir, argv);
        unsetenv(WATCH_LIST_VARIABLE);
        int wait_status = 0;

        if (run < 0 || waitpid(run, &wait_status, 0) < 0) {
            error_general("cannot start cove for the next run");

            return false;
        }

        int status = exit_status(wait_status);

        // Read before anything below prints, so a change made once a line shows starts the next run. A run that wrote
        // no list, as after a crash, leaves the last one in force. An edit made during the run to a file the earlier
        // list held still differs from its state before the run, so it starts the next one.
        listed = read_watch_list(list);
        WatchedState built = watched_state(listed);

        for (const auto &[file, digest] : before) {
            if (built.contains(file)) {
                built[file] = digest;
            }
        }

        pid_t program = status == 0 && !command.program_dir.empty() ? start_program(command) : -1;

        if (program < 0) {
            report_waiting(status);
        }

        changed = wait_for_change(listed, built, program);
        stop_program(program);
    }
}

} // namespace cove
