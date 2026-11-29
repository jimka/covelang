// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "project/watch.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <iostream>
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

/** The paths and content digests of cove.project and of the `.cove` and `.h` files under `roots`, dot-names skipped. */
std::string watched_state(const std::vector<std::string> &roots) {
    std::vector<std::string> files = {PROJECT_FILE};

    for (const std::string &root : roots) {
        std::error_code ec;
        fs::recursive_directory_iterator entry(root, fs::directory_options::skip_permission_denied, ec);

        for (; !ec && entry != fs::recursive_directory_iterator(); entry.increment(ec)) {
            std::string name = entry->path().filename().string();

            if (name.starts_with('.')) {
                entry.disable_recursion_pending();  // a dot-directory's files are skipped too
            } else if (name.ends_with(".cove") || name.ends_with(".h")) {
                files.push_back(entry->path().string());
            }
        }
    }

    std::ranges::sort(files);
    std::string state;

    // A file that cannot be read counts as empty, so one unreadable header does not hide the changes of the others.
    for (const std::string &file : files) {
        std::string text;
        read_file(file, text);
        state += file + "\n" + text_digest(text) + "\n";
    }

    return state;
}

/**
 * Start `argv` in `dir`, where cove was started, so that it takes relative paths, a relative `COVE_PATH` entry among
 * them, as the command alone would; cove stays in the project directory.
 *
 * @returns the child's pid, or -1 if it could not be started.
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
        error_general("cannot run '" + exe + "'");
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
 * Wait until the watched files differ from `built` and two looks in a row agree, reporting the exit of `cove run`'s
 * program if it ends meanwhile.
 *
 * @param built - the state the last run started with; receives the new one.
 * @param program - the running program, or -1; set to -1 once it has exited.
 */
void wait_for_change(const std::vector<std::string> &roots, std::string &built, pid_t &program) {
    for (std::string seen = built;;) {
        std::this_thread::sleep_for(POLL_INTERVAL);
        int wait_status = 0;

        if (program > 0 && waitpid(program, &wait_status, WNOHANG) == program) {
            report_waiting(exit_status(wait_status));
            program = -1;
        }

        std::string now = watched_state(roots);

        if (now != built && now == seen) {
            built = now;

            return;
        }

        seen = now;
    }
}

} // namespace

bool watch_project(const WatchCommand &command) {
    std::vector<std::string> argv = {SELF_EXE};
    argv.insert(argv.end(), command.args.begin(), command.args.end());
    std::string built = watched_state(command.roots);

    for (bool first = true;; first = false) {
        if (!first && isatty(STDOUT_FILENO) != 0) {
            std::cout << CLEAR_SCREEN << std::flush;
        }

        pid_t run = start_in(command.start_dir, argv);
        int wait_status = 0;

        if (run < 0 || waitpid(run, &wait_status, 0) < 0) {
            error_general("cannot start cove for the next run");

            return false;
        }

        int status = exit_status(wait_status);
        pid_t program = status == 0 && !command.program_dir.empty() ? start_program(command) : -1;

        if (program < 0) {
            report_waiting(status);
        }

        wait_for_change(command.roots, built, program);
        stop_program(program);
    }
}

} // namespace cove
