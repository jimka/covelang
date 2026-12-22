// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "project/test_runner.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#include "backend/cc.h"
#include "sema/tests.h"
#include "support/diag.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

/** The name every test file ends with (spec 7.8). */
constexpr std::string_view TEST_FILE_SUFFIX = "_test.cove";

/**
 * Put before the user's own UBSAN_OPTIONS for every test: UBSan's first report then ends the test, which fails,
 * rather than only printing. A later option wins in the sanitizers' parser, so the user's own halt_on_error=0 still does.
 */
constexpr std::string_view UBSAN_HALT = "halt_on_error=1";

/**
 * What an `expect` record starts with: `expect <device> <inode> <offset> <length> <text>`, the file and offset of the
 * test's descriptor 2, and the text, exactly `<length>` bytes.
 */
constexpr std::string_view EXPECT_RECORD = "expect ";

/** What a `misused` record starts with: `misused <why>`, when std::test found the test cannot be judged as written. */
constexpr std::string_view MISUSED_RECORD = "misused ";

/** The words a test's line starts with. */
constexpr std::string_view PASS_WORD = "ok   ";
constexpr std::string_view SKIP_WORD = "skip ";
constexpr std::string_view FAIL_WORD = "FAIL ";

/** How often the runner checks its tests: often enough that 1,000 short tests take well under a second of waiting. */
constexpr std::chrono::milliseconds POLL_INTERVAL{2};

/**
 * Seconds a child's own alarm, which std::test::run sets from `--alarm`, comes after the runner's limit: it ends the
 * child if cove itself is gone, and is late enough that a runner busy printing still kills first and reports the
 * timeout.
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

    /** The results file its processes append their records to. */
    std::string results;
};

/** What a test's processes wrote to its results file; lib/std/test.cove writes the same records. */
struct Results {
    bool failed = false;
    bool skipped = false;
    bool returned = false;
    bool expects_abort = false;

    /** Why std::test found the test cannot be judged as written, or empty. */
    std::string misused;

    /** The device of the file that descriptor 2 was at expect_abort, which must be the log. */
    std::uint64_t device = 0;

    /** The inode of that file. */
    std::uint64_t inode = 0;

    /** Where the output after expect_abort starts. */
    size_t offset = 0;

    /** What the abort must print. */
    std::string text;
};

/** Whether all of `text` is a number, read into `value`. */
template <typename T> bool whole_number(std::string_view text, T &value) {
    auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);

    return error == std::errc{} && end == text.data() + text.size();
}

/**
 * Read the `<device> <inode> <offset> <length> <text>` of an `expect` record that starts at `pos` of `text`, after its
 * word, into `results`.
 *
 * @returns the position of the newline that ends the record, or of the line's end if the record is malformed.
 */
size_t read_expect(std::string_view text, size_t pos, Results &results) {
    size_t line_end = std::min(text.find('\n', pos), text.size());
    std::uint64_t device = 0;
    std::uint64_t inode = 0;
    std::uint64_t offset = 0;
    std::uint64_t length = 0;

    for (std::uint64_t *number : {&device, &inode, &offset, &length}) {
        size_t space = text.find(' ', pos);

        if (space >= line_end || !whole_number(text.substr(pos, space - pos), *number)) {
            return line_end;
        }

        pos = space + 1;
    }

    if (text.size() - pos <= length || text[pos + length] != '\n') {
        return line_end;
    }

    results.expects_abort = true;
    results.device = device;
    results.inode = inode;
    results.offset = offset;
    results.text = std::string(text.substr(pos, length));

    return pos + length;
}

/** Parse the records of `text`, the results file; a line it does not know, such as a cut-off one, is skipped. */
Results read_results(std::string_view text) {
    Results results;

    for (size_t pos = 0; pos < text.size();) {
        size_t end = std::min(text.find('\n', pos), text.size());
        std::string_view line = text.substr(pos, end - pos);
        results.failed = results.failed || line == "failed";
        results.skipped = results.skipped || line == "skipped";
        results.returned = results.returned || line == "returned";

        if (line.starts_with(EXPECT_RECORD)) {
            end = read_expect(text, pos + EXPECT_RECORD.size(), results);
        }

        if (line.starts_with(MISUSED_RECORD)) {
            results.misused = line.substr(MISUSED_RECORD.size());
        }

        pos = end + 1;
    }

    return results;
}

/** The word a test's line starts with, and for a failure why it failed. */
struct Verdict {
    std::string_view word;
    std::string reason;
};

/** Judge a test that called expect_abort, whose process ended with `status`, from its records and its `output`. */
Verdict judge_abort(int status, const Results &results, const std::string &output) {
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0 && results.returned) {
        return {FAIL_WORD, "expected an abort, but the test returned"};
    }

    if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGABRT) {
        return {FAIL_WORD, "expected an abort, got " + ending_text(status)};
    }

    // The offset is the log's (report_test checks), so it passes the end only if the test cut its own log.
    if (std::string_view(output).substr(std::min(results.offset, output.size())).find(results.text) ==
        std::string_view::npos) {
        return {FAIL_WORD, "aborted, but printed no \"" + results.text + "\" after expect_abort"};
    }

    return {PASS_WORD, ""};
}

/**
 * Judge a test whose process ended with `status`, from its records and its `output`, by the first rule that applies
 * (docs/build/testing.md, Testing): a kill by the runner, a misuse, a failed check, a skip, an expected abort, the
 * return.
 */
Verdict judge(const RunningTest &test, int status, const Results &results, const std::string &output) {
    bool exited_0 = WIFEXITED(status) && WEXITSTATUS(status) == 0;

    if (!test.killed.empty() && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL) {
        return {FAIL_WORD, test.killed};
    }

    if (!results.misused.empty()) {
        return {FAIL_WORD, results.misused};
    }

    if (results.failed) {
        return {FAIL_WORD, "a check failed"};
    }

    if (results.skipped) {
        return {SKIP_WORD, ""};
    }

    if (results.expects_abort) {
        return judge_abort(status, results, output);
    }

    if (results.returned) {
        return exited_0 ? Verdict{PASS_WORD, ""} : Verdict{FAIL_WORD, ending_text(status) + " after the test returned"};
    }

    return {FAIL_WORD, ending_text(status) + (WIFSIGNALED(status) ? "" : " before the test returned")};
}

/**
 * Why the offset of the `expect` record in `results` says nothing of the output: the runner cannot read `test.log`, the
 * file it made the test's stdout and stderr, or the record's file is not that log; empty when it is.
 */
std::string log_mismatch(const RunningTest &test, const Results &results) {
    struct stat log {};

    if (stat(test.log.c_str(), &log) != 0) {
        return "cannot read the test's log '" + test.log + "': " + std::strerror(errno);
    }

    if (log.st_dev != results.device || log.st_ino != results.inode) {
        return "expect_abort cannot tell where the test's output stands: "
               "descriptor 2 is not the log cove's runner opened";
    }

    return "";
}

/** Count and print a test that ended with `status`, and what it wrote if it did not pass or `show_output` is set. */
void report_test(const RunningTest &test, int status, Totals &totals, bool show_output) {
    auto elapsed = std::chrono::steady_clock::now() - test.start;
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    Results results = read_results(take_log(test.results));

    // Before take_log removes the log; a misuse that std::test recorded comes first.
    if (results.expects_abort && results.misused.empty()) {
        results.misused = log_mismatch(test, results);
    }

    std::string output = take_log(test.log);
    Verdict verdict = judge(test, status, results, output);
    bool passed = verdict.word == PASS_WORD;

    totals.passed += static_cast<int>(passed);
    totals.skipped += static_cast<int>(verdict.word == SKIP_WORD);
    totals.failed += static_cast<int>(verdict.word == FAIL_WORD);
    std::cout << verdict.word << test.name << " (" << ms << " ms)" << (verdict.reason.empty() ? "" : ": ");
    std::cout << verdict.reason << "\n";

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

/**
 * Add each file `--unsaved` gave a text for below the directory whose canonical path is `held`, which the walk reached
 * as `spelled`, spelled from there as the walk spells its files: a `.cove` file to `all`, a test file to `tests` too,
 * none under a dot-name, each once.
 */
void add_unsaved_files(const fs::path &spelled, const fs::path &held, std::vector<std::string> &tests,
                       std::vector<std::string> &all) {
    for (const std::string &unsaved : unsaved_paths()) {
        fs::path relative = fs::path(unsaved).lexically_relative(held);
        auto dotted = [](const fs::path &part) { return part.string().starts_with('.'); };
        std::string path = (spelled / relative).string();

        if (relative.empty() || std::ranges::any_of(relative, dotted) || !path.ends_with(".cove") ||
            std::ranges::find(all, path) != all.end()) {
            continue;
        }

        all.push_back(path);

        if (path.ends_with(TEST_FILE_SUFFIX)) {
            tests.push_back(path);
        }
    }
}

} // namespace

bool find_test_files(const std::string &root, std::vector<std::string> &tests, std::vector<std::string> &all) {
    std::error_code ec;
    std::error_code ignored;  // a broken link is neither a directory nor a file
    fs::path inside = fs::canonical(root, ec);
    std::set<fs::path> entered = {inside};  // the canonical path of every directory the walk entered
    // Each directory the walk entered, as it walked there and by its canonical path.
    std::vector<std::pair<fs::path, fs::path>> walked = {{root, inside}};
    auto options = fs::directory_options::follow_directory_symlink;

    for (fs::recursive_directory_iterator entry(root, options, ec), end; !ec && entry != end; entry.increment(ec)) {
        std::string path = entry->path().string();

        // A dot-name, such as an editor's lock link `.#a_test.cove`, and what a dot-directory holds are no source.
        if (entry->path().filename().string().starts_with('.')) {
            entry.disable_recursion_pending();

            continue;
        }

        if (entry->is_directory(ignored)) {
            fs::path target = fs::canonical(entry->path(), ignored);
            fs::path relative = target.lexically_relative(inside);

            // A link inside the root is not followed, as its files are found under their own path.
            if (entry->is_symlink(ignored) && !relative.empty() && *relative.begin() != "..") {
                entry.disable_recursion_pending();
            } else if (!entered.insert(target).second) {
                error_general("'" + path + "' leads to '" + target.string() + "' a second time; link a directory once");

                return false;
            } else {
                walked.emplace_back(entry->path(), target);
            }
        }

        if (entry->is_regular_file(ignored) && path.ends_with(".cove")) {
            all.push_back(path);
        }

        if (entry->is_regular_file(ignored) && path.ends_with(TEST_FILE_SUFFIX)) {
            tests.push_back(path);
        }
    }

    for (const auto &[spelled, held] : walked) {
        add_unsaved_files(spelled, held, tests, all);
    }

    if (ec) {
        error_general("cannot read '" + root + "': " + ec.message());

        return false;
    }

    std::ranges::sort(tests);
    std::ranges::sort(all);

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
    const char *ubsan = std::getenv("UBSAN_OPTIONS");
    std::string options = std::string(UBSAN_HALT) + (ubsan != nullptr && *ubsan != '\0' ? ":" + std::string(ubsan) : "");
    setenv("UBSAN_OPTIONS", options.c_str(), 1);

    while (next < tests.size() || !running.empty()) {
        if (next < tests.size() && running.size() < limit) {
            std::string stem = exe + "." + std::to_string(next);
            RunningTest test{.name = test_name(*tests[next]), .log = stem + ".log",
                             .start = std::chrono::steady_clock::now(), .killed = {}, .results = stem + ".results"};
            std::error_code ignored;
            fs::remove(test.results, ignored);  // one a killed run left behind would add its records

            // The larger of the two, so that a timeout near UINT_MAX does not wrap the child's alarm to a few seconds.
            std::string seconds = std::to_string(std::max(timeout, timeout + ALARM_GRACE));
            pid_t pid = start_process({exe, test.name, "--results", test.results, "--alarm", seconds}, test.log, "",
                                      "/dev/null");
            next++;

            if (pid < 0) {
                error_general("cannot start test '" + test.name + "': " + start_failure());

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
