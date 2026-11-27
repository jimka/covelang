// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "project/test_runner.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <map>
#include <sys/file.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#include "backend/cc.h"
#include "sema/tests.h"
#include "support/diag.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

/** The name every test file ends with (spec 7.8). */
constexpr std::string_view TEST_FILE_SUFFIX = "_test.cove";

/** A test's exit status for a pass, so that a plain exit(0) is no pass; lib/std/test.cove's PASSED_STATUS is the same. */
constexpr int PASSED_STATUS = 96;

/** A test's exit status after skip(); lib/std/test.cove's SKIPPED_STATUS is the same. */
constexpr int SKIPPED_STATUS = 97;

/** How often the runner checks its tests: often enough that 1,000 short tests take well under a second of waiting. */
constexpr std::chrono::milliseconds POLL_INTERVAL{2};

/**
 * Seconds a child's own alarm comes after the runner's limit: it ends the child if cove itself is gone, and is late
 * enough that a runner busy printing still kills first and reports the timeout.
 */
constexpr unsigned ALARM_GRACE = 5;

/** The output a test may print, 1 MiB: far above what a test needs, and the runner reads all of it into memory. */
constexpr std::uintmax_t OUTPUT_LIMIT = 1ULL << 20;

/** Permissions of the lock file, rw-r--r-- before the umask, as for the other files cove creates. */
constexpr mode_t LOCK_FILE_MODE = 0644;

/** The counts of a run. */
struct Totals {
    int passed = 0;
    int failed = 0;
    int skipped = 0;
};

/** A test that is running. */
struct RunningTest {
    std::string name;
    std::string log;
    std::chrono::steady_clock::time_point start;

    /** Why the runner killed it, or empty. */
    std::string killed;
};

/** Why a test that ended with `status` failed. */
std::string failure_reason(const RunningTest &test, int status) {
    if (WIFSIGNALED(status)) {
        return test.killed.empty() ? strsignal(WTERMSIG(status)) : test.killed;
    }

    int code = WEXITSTATUS(status);

    return code == 0 ? "exited before the test finished" : "exit status " + std::to_string(code);
}

/** Count and print a test that ended with `status`, and what it wrote if it did not pass or `show_output` is set. */
void report_test(const RunningTest &test, int status, Totals &totals, bool show_output) {
    auto elapsed = std::chrono::steady_clock::now() - test.start;
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    std::string output = take_log(test.log);
    bool passed = WIFEXITED(status) && WEXITSTATUS(status) == PASSED_STATUS;
    bool skipped = WIFEXITED(status) && WEXITSTATUS(status) == SKIPPED_STATUS;

    totals.passed += static_cast<int>(passed);
    totals.skipped += static_cast<int>(skipped);
    totals.failed += static_cast<int>(!passed && !skipped);

    std::cout << (passed ? "ok   " : skipped ? "skip " : "FAIL ") << test.name << " (" << ms << " ms)";

    if (!passed && !skipped) {
        std::cout << ": " << failure_reason(test, status);
    }

    std::cout << "\n";

    if ((!passed || show_output) && !output.empty()) {
        std::cout << output << (output.ends_with('\n') ? "" : "\n");
    }

    std::cout << std::flush;
}

/** Kill each test that ran out of time or printed too much, with SIGKILL, which a test cannot block or ignore. */
void kill_overdue(std::map<pid_t, RunningTest> &running, unsigned timeout) {
    auto now = std::chrono::steady_clock::now();

    for (auto &[pid, test] : running) {
        std::error_code ec;

        if (now - test.start > std::chrono::seconds(timeout)) {
            test.killed = "timed out after " + std::to_string(timeout) + " s";
        } else if (fs::file_size(test.log, ec) > OUTPUT_LIMIT && !ec) {
            test.killed = "printed more than 1 MiB";
        } else {
            continue;
        }

        kill(pid, SIGKILL);
    }
}

} // namespace

bool find_test_files(const std::string &root, std::vector<std::string> &files) {
    std::error_code ec;

    for (fs::recursive_directory_iterator entry(root, ec), end; !ec && entry != end; entry.increment(ec)) {
        // A dot-file, such as an editor's lock link `.#a_test.cove`, or a file in a dot-directory is no test file.
        if (entry->path().string().ends_with(TEST_FILE_SUFFIX) && entry->path().string().find("/.") == std::string::npos) {
            files.push_back(entry->path().string());
        }
    }

    if (ec || files.empty()) {
        error_general(ec ? "cannot read '" + root + "': " + ec.message() : "no *_test.cove files in " + root + "/");

        return false;
    }

    std::ranges::sort(files);

    return true;
}

bool lock_build(const std::string &out, bool report) {
    std::string path = out + ".lock";
    std::error_code ignored;
    fs::create_directories(fs::path(path).parent_path(), ignored);

    // Never closed, so held until cove exits or replaces itself. Not inherited, so neither the program `cove run`
    // replaces itself with nor a process a test leaves behind holds it.
    int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, LOCK_FILE_MODE);

    if (fd < 0 || flock(fd, LOCK_EX) != 0) {
        if (report) {
            error_general("cannot lock '" + path + "': " + std::strerror(errno));
        }

        return false;
    }

    return true;
}

std::vector<const Symbol *> select_tests(const Program &program, const std::string &filter, bool benches) {
    std::vector<const Symbol *> selected;

    for (const Symbol *test : program.tests) {
        if (is_bench(*test) != benches) {
            continue;
        }

        std::string name = test_name(*test);

        if (name == filter) {
            return {test};
        }

        if (name.find(filter) != std::string::npos) {
            selected.push_back(test);
        }
    }

    return selected;
}

bool run_tests(const std::string &exe, const std::vector<const Symbol *> &tests, int jobs, unsigned timeout,
               bool show_output) {
    size_t limit = jobs > 0 ? static_cast<size_t>(jobs) : std::max(1U, std::thread::hardware_concurrency());
    std::map<pid_t, RunningTest> running;
    Totals totals;
    size_t next = 0;

    while (next < tests.size() || !running.empty()) {
        if (next < tests.size() && running.size() < limit) {
            RunningTest test{.name = test_name(*tests[next]), .log = exe + "." + std::to_string(next) + ".log",
                             .start = std::chrono::steady_clock::now(), .killed = {}};

            // The larger of the two, so that a timeout near UINT_MAX does not wrap the child's alarm to a few seconds.
            pid_t pid = start_process({exe, test.name, "--worker"}, test.log, std::max(timeout, timeout + ALARM_GRACE));
            next++;

            if (pid < 0) {
                error_general("cannot start test '" + test.name + "'");

                return false;
            }

            running[pid] = std::move(test);

            continue;
        }

        int status = 0;
        pid_t pid = waitpid(-1, &status, WNOHANG);

        if (pid == 0) {
            kill_overdue(running, timeout);
            std::this_thread::sleep_for(POLL_INTERVAL);

            continue;
        }

        if (pid < 0) {
            error_general("cannot wait for the tests");

            return false;
        }

        if (auto it = running.find(pid); it != running.end()) {
            report_test(it->second, status, totals, show_output);
            running.erase(it);
        }
    }

    std::cout << totals.passed << " passed, " << totals.failed << " failed, " << totals.skipped << " skipped\n";

    return totals.failed == 0;
}

} // namespace cove
