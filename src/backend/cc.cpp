// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "backend/cc.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <map>
#include <set>
#include <spawn.h>
#include <sstream>
#include <string_view>
#include <sys/file.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <utility>

#include "modules/imports.h"
#include "program.h"
#include "support/diag.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

/** Exit status a shell reports for a process killed by signal N is 128 + N; run_process follows that convention. */
constexpr int SIGNAL_EXIT_BASE = 128;

/** Permissions of a file created for a child's output: rw-r--r--, before the umask, as a shell's `>` uses. */
constexpr mode_t OUTPUT_FILE_MODE = 0644;

/** The characters a backslash keeps inside `"…"` in a POSIX shell; before any other, it is kept itself. */
constexpr std::string_view DOUBLE_QUOTED_ESCAPES = "\"\\$`\n";

/**
 * Why a program that exists cannot start, when the kernel says ENOENT: a file it needs to start is missing, its dynamic
 * loader, its `#!` line's interpreter or the interpreter of a binfmt_misc entry.
 */
constexpr const char *MISSING_LOADER = "its dynamic loader or interpreter does not exist";

/** Why the last start_process that returned -1 could not start (start_failure). */
std::string g_start_failure;

/**
 * Open `path` for a child's output, created or emptied and not inherited past exec; -1 with g_start_failure saying why
 * when it cannot be written. An empty `path` is no file: -1 with nothing said.
 */
int open_output(const std::string &path) {
    int fd = path.empty() ? -1 : open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, OUTPUT_FILE_MODE);

    if (!path.empty() && fd < 0) {
        g_start_failure = "cannot write '" + path + "': " + std::strerror(errno);
    }

    return fd;
}

/**
 * Report how a compile or link that ended with the nonzero wait status `status` ended, or for -1 that it could not
 * start and why (start_failure); returns false.
 */
bool report_cc_failure(const CcCommand &cmd, int status) {
    std::string cc = "C compiler '" + join_path(cmd.cc, " ") + "'";
    error_general(cc + (status == -1 ? " could not be started: " + start_failure()
                                     : " failed (" + ending_text(status) + ")"));

    return false;
}

/** The file `execvp` runs for the command word `word`: the word itself with a `/`, else the first on PATH; or "". */
std::string find_on_path(const std::string &word) {
    if (word.find('/') != std::string::npos) {
        return word;
    }

    // Without PATH, glibc's execvp searches confstr(_CS_PATH)'s directories, "/bin:/usr/bin".
    const char *path = std::getenv("PATH");
    std::string dirs = path != nullptr ? path : "/bin:/usr/bin";

    // An empty entry, a trailing one included, is the current directory, as execvp takes it.
    for (size_t start = 0; start <= dirs.size();) {
        size_t end = std::min(dirs.find(':', start), dirs.size());
        std::string dir = dirs.substr(start, end - start);
        std::string file = (dir.empty() ? "." : dir) + "/" + word;

        if (access(file.c_str(), X_OK) == 0) {
            return file;
        }

        start = end + 1;
    }

    return "";
}

/** Run `argv` as start_process does and wait for it: its wait status, or -1 if it could not be started. */
int run_and_wait(const std::vector<std::string> &argv, const std::string &output, const std::string &errors) {
    pid_t pid = start_process(argv, output, errors);
    int status = 0;

    if (pid < 0 || waitpid(pid, &status, 0) < 0) {
        return -1;
    }

    return status;
}

/** A compile to run: its command and its object. */
struct CompileJob {
    /** The compiler command, ending with the C file, its object and its dependency file. */
    std::vector<std::string> argv;

    /** The C file it compiles. */
    std::string c_file;

    /**
     * The object's path without `.o`: compiling writes `<base>.o` and `<base>.d`, and `<base>.log` receives the
     * compiler's output until the compile finishes; `<base>.sum` records the object's inputs.
     */
    std::string base;
};

/**
 * The prerequisites of the first rule of the dependency file `depfile`, read as make reads gcc's and clang's `-MD`
 * output: after the first `:`, up to the newline that ends the rule, which leaves out the rules `-MP` adds. A run of
 * 2n+1 backslashes before a space or a tab is n backslashes and that character in the name, one of 2n is n backslashes
 * that end it; a backslash before a newline separates; `\#` is `#`, `$$` is `$`; any other backslash is kept.
 *
 * @returns false when the file cannot be read or holds no `:`.
 */
bool depfile_inputs(const std::string &depfile, std::vector<std::string> &inputs) {
    std::unique_ptr<SourceFile> deps = load_source(depfile);
    size_t colon = deps == nullptr ? std::string::npos : deps->text.find(':');

    if (colon == std::string::npos) {
        return false;
    }

    const std::string &text = deps->text;
    std::string name;

    auto end_name = [&]() {
        if (!name.empty()) {
            inputs.push_back(std::exchange(name, {}));
        }
    };

    for (size_t i = colon + 1; i < text.size() && text[i] != '\n'; i++) {
        size_t run = std::min(text.find_first_not_of('\\', i), text.size()) - i;  // the backslashes from `i`
        char next = i + run < text.size() ? text[i + run] : '\0';

        if (run > 0 && (next == ' ' || next == '\t')) {
            name.append(run / 2, '\\');
            i += run - 1 + run % 2;  // past an escaped blank, else at the blank that ends the name
            name += run % 2 == 1 ? std::string(1, next) : "";
        } else if (run == 1 && next == '#') {
            name += '#';
            i++;
        } else if (run == 1 && next == '\n') {
            end_name();
            i++;
        } else if (run > 0) {
            name.append(run, '\\');
            i += run - 1;
        } else if (text.compare(i, 2, "$$") == 0) {
            name += '$';
            i++;
        } else if (next == ' ' || next == '\t') {
            end_name();
        } else {
            name += next;
        }
    }

    end_name();

    return true;
}

/**
 * A digest of the path and content of each file `depfile` lists, or "" if it or one of those files cannot be read,
 * `unreadable` then naming it.
 */
std::string input_digest(const std::string &depfile, std::string &unreadable) {
    std::vector<std::string> inputs;

    if (!depfile_inputs(depfile, inputs)) {
        unreadable = depfile;

        return "";
    }

    std::string digest = files_digest(inputs);

    if (digest.empty()) {
        unreadable = *std::ranges::find_if(inputs, [](const std::string &file) { return file_digest(file).empty(); });
    }

    return digest;
}

/** True if `<base>.o`, `.sum` or `.d` is missing, or the files the `.d` lists no longer match the digest in `.sum`. */
bool object_is_stale(const std::string &base) {
    std::error_code ec;
    std::unique_ptr<SourceFile> recorded = load_source(base + ".sum");
    std::string unreadable;

    // An empty record, written when a listed file could not be read, matches nothing. The headers are read last.
    return recorded == nullptr || recorded->text.empty() || !fs::exists(base + ".o", ec) ||
           recorded->text != input_digest(base + ".d", unreadable);
}

/** True if `exe` is missing, or the record of the objects it was linked from is missing or differs from `linked`. */
bool executable_is_stale(const std::string &exe, const std::string &record, const std::string &linked) {
    std::error_code ec;
    std::unique_ptr<SourceFile> recorded = load_source(record);

    return recorded == nullptr || recorded->text != linked || !fs::exists(exe, ec);
}

/** Remove the files of each object `record` lists and `objects` does not, then write `linked` there; false on error. */
bool remove_stale_objects(const std::string &record, const std::vector<std::string> &objects, const std::string &linked) {
    std::error_code ec;

    for (const std::string &object : dropped_lines(record, objects)) {
        for (const char *suffix : {".o", ".d", ".sum", ".log"}) {
            fs::remove(fs::path(object).replace_extension(suffix), ec);
        }
    }

    return write_file(record, linked);
}

/**
 * Run `jobs` with at most `max_running` at once. After a failure no new job starts, but the running ones finish.
 *
 * @param started - called once as many jobs as may run at once have started, before the first wait.
 * @returns 0 if every job succeeded, else the wait status of the first that failed, or -1 if it could not be started
 * (start_failure says why).
 */
int run_parallel(const std::vector<CompileJob> &jobs, size_t max_running, std::function<void()> started) {
    std::map<pid_t, const CompileJob *> running;
    std::string last_output;
    size_t next = 0;
    int result = 0;

    while (!running.empty() || (result == 0 && next < jobs.size())) {
        if (result == 0 && next < jobs.size() && running.size() < max_running) {
            const CompileJob &job = jobs[next++];
            std::string log = job.base + ".log";
            pid_t pid = start_process(job.argv, log);
            result = pid < 0 ? -1 : 0;

            if (pid >= 0) {
                running[pid] = &job;
            } else {
                std::error_code ignored;
                fs::remove(log, ignored);  // a file the start may have created
            }

            continue;
        }

        if (started) {
            std::exchange(started, nullptr)();
        }

        // Waiting for any child is safe: the compiles are the only children cove has running here.
        int status = 0;
        pid_t pid = waitpid(-1, &status, 0);

        if (pid < 0 && errno == EINTR) {
            continue;
        }

        if (pid < 0) {
            return -1;
        }

        result = result == 0 ? status : result;
        const CompileJob &job = *running.extract(pid).mapped();
        std::string output = take_log(job.base + ".log");

        if (status != 0 && output.empty()) {
            output = "cove: note: the C compiler printed nothing about '" + job.c_file + "'; its command was: " +
                     join_path(job.argv, " ") + "\n";
        }

        // Compiles that fail the same way, as they all do when the compiler is missing, print their output once.
        if (output != last_output) {
            std::fputs(output.c_str(), stderr);
            last_output = output;
        }
    }

    return result;
}

/**
 * The compiles that bring the objects for `c_files` in `obj_dir` up to date.
 *
 * @param all - compile every file, as the commands changed.
 * @param objects - receives every object's path, compiled or not, for the link.
 */
std::vector<CompileJob> stale_compiles(const CcCommand &cmd, const std::vector<std::string> &c_files,
                                       const std::string &obj_dir, bool all, std::vector<std::string> &objects) {
    std::vector<CompileJob> compiles;

    for (const std::string &c_file : c_files) {
        std::string base = obj_dir + "/" + fs::path(c_file).stem().string();
        objects.push_back(base + ".o");

        if (all || object_is_stale(base)) {
            CompileJob &job = compiles.emplace_back(CompileJob{.argv = cmd.cc, .c_file = c_file, .base = base});
            job.argv.insert(job.argv.end(), cmd.cflags.begin(), cmd.cflags.end());
            job.argv.insert(job.argv.end(), {"-c", c_file, "-o", base + ".o", "-MD", "-MF", base + ".d"});
        }
    }

    return compiles;
}

/**
 * The compile and link commands, one per line, then the compiler's identity, as stored in the stamp file that detects
 * a change of either or of the compiler, so that objects of two compilers are never linked together.
 */
std::string command_stamp(const CcCommand &cmd) {
    std::string cc = join_path(cmd.cc, " ");

    return cc + " " + join_path(cmd.cflags, " ") + "\n" + cc + " " + join_path(cmd.ldflags, " ") + "\n" +
           compiler_identity(cmd.cc);
}

/** The pointers posix_spawn and fexecve take: each argument's text, then a null pointer. */
std::vector<char *> c_argv(const std::vector<std::string> &argv) {
    std::vector<char *> args;

    for (const std::string &arg : argv) {
        args.push_back(const_cast<char *>(arg.c_str()));
    }

    args.push_back(nullptr);

    return args;
}

/**
 * Start `file`, the program find_on_path gave for `argv[0]`, through posix_spawn: stdout at `files[0]`, stderr at
 * `files[1]`, else at `files[0]` (-1: inherited), and stdin at the file `input` unless it is empty. Writes the child's
 * pid into `pid`; returns 0, or the error posix_spawn or a file action gave.
 */
int spawn_child(const std::string &file, const std::vector<std::string> &argv, std::array<int, 2> files,
                const std::string &input, pid_t &pid) {
    std::vector<char *> args = c_argv(argv);
    posix_spawn_file_actions_t actions;
    int failed = posix_spawn_file_actions_init(&actions);

    if (failed != 0) {
        return failed;
    }

    int errors = files[1] >= 0 ? files[1] : files[0];

    if (files[0] >= 0) {
        failed = posix_spawn_file_actions_adddup2(&actions, files[0], STDOUT_FILENO);
    }

    if (failed == 0 && errors >= 0) {
        failed = posix_spawn_file_actions_adddup2(&actions, errors, STDERR_FILENO);
    }

    if (failed == 0 && !input.empty()) {
        failed = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, input.c_str(), O_RDONLY, 0);
    }

    if (failed == 0) {
        std::fflush(nullptr);  // cove's buffered output comes before the child's on a shared stream
        failed = posix_spawn(&pid, file.c_str(), &actions, nullptr, args.data(), environ);
    }

    posix_spawn_file_actions_destroy(&actions);

    return failed;
}

/** The register classes an operand's kind names; any other register is a general one, `%r` (instruction_keys). */
constexpr std::array<std::string_view, 6> REGISTER_CLASSES = {"%xmm", "%ymm", "%zmm", "%k", "%mm", "%st"};

/**
 * The keys of the instructions of each function in `text`, llvm-objdump's disassembly, by function name, the same for
 * functions the linker folded to one address: an instruction's mnemonic with its prefixes, a leading `v` dropped, then
 * the set of its operands' kinds, `$` for an immediate, `{` for a decoration word, `(` for memory or an address, else
 * the register's class, and `evex` where an operand is one only EVEX encodes, a 512-bit or mask register, one numbered
 * 16 or more or a `{…}` decoration; padding has none (spec 7.18).
 */
std::map<std::string, std::set<std::string>> instruction_keys(const std::string &text) {
    std::map<std::string, std::set<std::string>> keys;
    // Those the lines `<name>:` after an empty line start, several where the linker folded functions to one address.
    std::vector<std::set<std::string> *> functions;
    std::istringstream lines(text);

    for (std::string line; std::getline(lines, line);) {
        if (line.empty()) {
            functions.clear();
        }

        if (line.starts_with('<') && line.ends_with(">:")) {
            functions.push_back(&keys[line.substr(1, line.size() - 3)]);
            continue;
        }

        std::istringstream words(line.substr(0, line.find('#')));  // `#` starts llvm-objdump's comments
        std::vector<std::string> mnemonic;
        std::set<std::string> kinds;  // a set, so that VEX's added operand of the same kind changes nothing

        // The operands start at the first word that starts as one does: a register, an immediate, memory or an address.
        for (std::string word; words >> word;) {
            if (kinds.empty() && std::string_view("%$(*-0123456789").find(word[0]) == std::string::npos) {
                mnemonic.push_back(word);
                continue;
            }

            std::string name = word.substr(0, word.find_first_of("0123456789(,"));
            bool reg = word[0] == '%' && word.find(':') == std::string::npos;
            bool named = std::ranges::find(REGISTER_CLASSES, name) != REGISTER_CLASSES.end();
            kinds.insert(word[0] == '$' || word[0] == '{' ? word.substr(0, 1) : !reg ? "(" : named ? name : "%r");

            if (word.find('{') != std::string::npos || name == "%zmm" || name == "%k" ||
                (name.ends_with("mm") && std::atoi(word.c_str() + name.size()) >= 16)) {
                kinds.insert("evex");
            }
        }

        if (functions.empty() || mnemonic.empty() || mnemonic.back().starts_with("nop") ||
            mnemonic.back() == "int3") {
            continue;
        }

        mnemonic.back().erase(0, mnemonic.back().starts_with('v') ? 1 : 0);
        mnemonic.insert(mnemonic.end(), kinds.begin(), kinds.end());

        for (std::set<std::string> *function : functions) {
            function->insert(join_path(mnemonic, " "));
        }
    }

    return keys;
}

/**
 * Link `objects` into `exe` with `cmd`'s compiler and link flags. Where the linker finds no definition for a name of
 * CcCommand::unlinked, a note at its import, one for each header, says that a library must be named (spec 2.4).
 *
 * @returns false after reporting how the C compiler failed (report_cc_failure).
 */
bool link_objects(const CcCommand &cmd, const std::vector<std::string> &objects, const std::string &exe) {
    std::vector<std::string> argv = cmd.cc;
    argv.insert(argv.end(), objects.begin(), objects.end());
    argv.insert(argv.end(), {"-o", exe});
    argv.insert(argv.end(), cmd.ldflags.begin(), cmd.ldflags.end());

    std::string log = make_temp_file("link");
    int status = run_and_wait(argv, "", log);
    std::string text = log.empty() ? "" : take_log(log);
    std::fputs(text.c_str(), stderr);
    bool linked = status == 0 || report_cc_failure(cmd, status);
    std::set<std::string> told;

    for (const auto &[name, from] : cmd.unlinked) {
        if (text.find("undefined reference to `" + name + "'") != text.npos && told.insert(from.second).second) {
            note(from.first, "'" + from.second + "' declares '" + name + "', which nothing the program links defines; "
                             "name its library on the import line, with 'link \"x\"' for '-lx' or 'pkg \"x\"' for a "
                             "pkg-config package (spec 2.4)");
        }
    }

    return linked;
}

} // namespace

std::string make_temp_file(const std::string &what, bool unnamed) {
    std::error_code ec;
    std::string path = (fs::temp_directory_path(ec) / ("cove-" + what + "-XXXXXX")).string();
    if (ec) {
        errno = ec.value();
    }

    int fd = ec ? -1 : mkostemp(path.data(), O_CLOEXEC);

    if (fd < 0) {
        return "";
    }

    if (unnamed) {
        unlink(path.c_str());

        return "/dev/fd/" + std::to_string(fd);
    }

    close(fd);

    return path;
}

int exit_status(int wait_status) {
    if (WIFSIGNALED(wait_status)) {
        return SIGNAL_EXIT_BASE + WTERMSIG(wait_status);
    }

    return WIFEXITED(wait_status) ? WEXITSTATUS(wait_status) : -1;
}

std::string ending_text(int status) {
    return WIFSIGNALED(status) ? strsignal(WTERMSIG(status)) : "exit status " + std::to_string(WEXITSTATUS(status));
}

std::string compiler_identity(const std::vector<std::string> &words) {
    std::string identity;

    for (const std::string &word : words) {
        identity += word + "\n" + files_digest({find_on_path(word)}) + "\n";
    }

    return identity;
}

pid_t start_process(const std::vector<std::string> &argv, const std::string &output, const std::string &errors,
                    const std::string &input) {
    std::array<int, 2> files = {open_output(output), open_output(errors)};
    bool opened = (output.empty() || files[0] >= 0) && (errors.empty() || files[1] >= 0);
    int failure = errno;  // read first: it says why an output file could not be opened
    std::string file = argv.empty() ? "" : find_on_path(argv[0]);
    pid_t pid = -1;

    if (opened) {
        failure = file.empty() ? ENOENT : spawn_child(file, argv, files, input, pid);
    }

    for (int fd : files) {
        if (fd >= 0) {
            close(fd);
        }
    }

    // A file that cannot be written said why already (open_output).
    if (opened && failure != 0) {
        bool exists = failure == ENOENT && !file.empty() && access(file.c_str(), F_OK) == 0;
        g_start_failure = exists ? MISSING_LOADER : std::strerror(failure);
    }

    errno = failure;

    return failure == 0 ? pid : -1;
}

std::string start_failure() {
    return g_start_failure;
}

std::string take_log(const std::string &log) {
    std::unique_ptr<SourceFile> file = load_source(log);
    std::error_code ec;
    fs::remove(log, ec);

    return file != nullptr ? std::move(file->text) : "";
}

int run_process(const std::vector<std::string> &argv, const std::string &output, const std::string &errors) {
    int status = run_and_wait(argv, output, errors);

    return status == -1 ? -1 : exit_status(status);
}

int run_captured(const std::vector<std::string> &argv, std::string &out, std::string &err) {
    std::string out_file = make_temp_file("out");
    std::string err_file = make_temp_file("err");
    int status = out_file.empty() || err_file.empty() ? -1 : run_and_wait(argv, out_file, err_file);
    out = out_file.empty() ? "" : take_log(out_file);
    err = err_file.empty() ? "" : take_log(err_file);

    if (out_file.empty() || err_file.empty()) {
        err = "cannot create a temporary file for its output";
    } else if (status == -1) {
        err = start_failure();
    }

    return status;
}

void exec_program(const std::string &exe, const std::vector<std::string> &argv, const std::string &remove_dir,
                  bool restarts) {
    // Opened first, so the program still runs once its directory is removed. Inherited only by a program that an
    // interpreter starts (below), or that `restarts` by the path the kernel gave it, `/dev/fd/<fd>`.
    int fd = open(exe.c_str(), O_RDONLY | (restarts ? 0 : O_CLOEXEC));

    if (fd < 0) {
        error_general("cannot run '" + exe + "': " + std::strerror(errno));

        return;
    }

    std::error_code ignored;

    if (!remove_dir.empty()) {
        fs::remove_all(remove_dir, ignored);
    }

    std::vector<char *> args = c_argv(argv);
    std::fflush(nullptr);
    fexecve(fd, args.data(), environ);

    // The kernel starts a program through an interpreter, as a `#!` line or binfmt_misc's QEMU asks, only from a path
    // the interpreter can open, which a descriptor the exec closes is not, and says ENOENT; then the descriptor stays
    // open.
    if (errno == ENOENT && fcntl(fd, F_SETFD, 0) == 0) {
        fexecve(fd, args.data(), environ);
    }

    // The program is open, so a file still missing is one it needs to start.
    error_general("cannot run '" + exe + "': " + (errno == ENOENT ? MISSING_LOADER : std::strerror(errno)));
}

std::vector<std::string> split_command(const std::string &command) {
    std::vector<std::string> words;
    std::string word;
    bool in_word = false;  // a word has begun, which `''` begins too
    char quote = 0;        // the quote that is open, if any

    for (size_t i = 0; i < command.size(); i++) {
        char c = command[i];
        bool escapes = c == '\\' && i + 1 < command.size() &&
                       (quote == 0 || (quote == '"' && DOUBLE_QUOTED_ESCAPES.find(command[i + 1]) != std::string_view::npos));

        if (escapes && command[i + 1] == '\n') {
            i++;  // a line continuation
        } else if (escapes) {
            word += command[++i];
            in_word = true;
        } else if (c == quote) {
            quote = 0;
        } else if (quote == 0 && (c == '\'' || c == '"')) {
            quote = c;
            in_word = true;
        } else if (quote == 0 && std::isspace(static_cast<unsigned char>(c)) != 0) {
            if (in_word) {
                words.push_back(std::exchange(word, {}));
            }

            in_word = false;
        } else {
            word += c;
            in_word = true;
        }
    }

    if (in_word) {
        words.push_back(word);
    }

    return words;
}

bool pkg_config(const std::string &option, const std::vector<std::string> &requirements,
                std::vector<std::string> &flags, std::string &said, std::string &why) {
    const char *tool = std::getenv("PKG_CONFIG");
    std::vector<std::string> argv = split_command(tool != nullptr && *tool != '\0' ? tool : "pkg-config");
    argv.insert(argv.end(), {option, "--"});
    argv.insert(argv.end(), requirements.begin(), requirements.end());
    std::string out;
    std::string err;
    int status = run_captured(argv, out, err);

    if (status == -1) {
        why = "cannot run '" + argv.at(0) + "': " + err + "\n";
    } else {
        said += err;
    }

    if (status != 0) {
        return false;
    }

    std::vector<std::string> words = split_command(out);
    flags.insert(flags.end(), words.begin(), words.end());

    return true;
}

int lock_build(const std::string &path, bool report) {
    std::error_code ec;
    std::string dir = fs::path(path).parent_path();
    fs::create_directories(dir, ec);

    if (ec) {
        if (report) {
            error_general("cannot create output directory '" + dir + "': " + ec.message());
        }

        return -1;
    }

    int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, OUTPUT_FILE_MODE);
    bool locked = fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0;

    if (fd >= 0 && !locked && errno == EWOULDBLOCK) {
        if (report) {
            std::fputs(("cove: note: waiting for another cove that builds here, which holds '" + path + "'\n").c_str(),
                       stderr);
        }

        locked = flock(fd, LOCK_EX) == 0;
    }

    if (!locked && report) {
        error_general("cannot lock '" + path + "': " + std::strerror(errno));
    }

    return locked ? fd : -1;
}

bool compile_incrementally(const CcCommand &cmd, const std::vector<std::string> &c_files, const std::string &obj_dir,
                           const std::string &exe, int jobs, const std::function<void()> &started) {
    std::error_code ec;
    fs::create_directories(obj_dir, ec);

    if (ec) {
        error_general("cannot create '" + obj_dir + "': " + ec.message());

        return false;
    }

    std::string stamp = command_stamp(cmd);
    std::unique_ptr<SourceFile> old_stamp = load_source(obj_dir + "/command");
    bool commands_changed = old_stamp == nullptr || old_stamp->text != stamp;
    std::vector<std::string> objects;
    std::vector<CompileJob> compiles = stale_compiles(cmd, c_files, obj_dir, commands_changed, objects);
    std::string linked = join_path(objects, "\n") + "\n";
    bool relink = commands_changed || !compiles.empty() || executable_is_stale(exe, obj_dir + "/objects", linked);

    // Until every compile succeeds, no stamp: the next build, whatever its commands, then compiles every object again.
    if (commands_changed) {
        fs::remove(obj_dir + "/command", ec);
    }

    // Likewise an object being compiled has no record and the executable is gone until the build succeeds, so a failed
    // or interrupted build is compiled and linked again by the next one.
    for (const CompileJob &job : compiles) {
        fs::remove(job.base + ".sum", ec);
    }

    if (relink) {
        fs::remove(exe, ec);
    }

    // hardware_concurrency() is 0 when the core count is unknown; then compile one file at a time.
    size_t cores = std::max(std::thread::hardware_concurrency(), 1U);
    int status = run_parallel(compiles, jobs > 0 ? static_cast<size_t>(jobs) : cores, started);

    if (status != 0) {
        return report_cc_failure(cmd, status);
    }

    if (commands_changed && !write_file(obj_dir + "/command", stamp)) {
        return false;
    }

    int errors = error_count();  // the warnings below are errors under -Werror

    for (const CompileJob &job : compiles) {
        std::string unreadable;
        std::string digest = input_digest(job.base + ".d", unreadable);

        if (digest.empty()) {
            warning(Loc{}, "cannot read '" + unreadable + "', which '" + job.c_file + "' depends on, so it is compiled "
                           "again on every build");
        }

        if (!write_file(job.base + ".sum", digest)) {
            return false;
        }
    }

    if (error_count() > errors) {
        return false;
    }

    if (!relink) {
        return true;
    }

    return link_objects(cmd, objects, exe) && remove_stale_objects(obj_dir + "/objects", objects, linked);
}

bool check_cpu_gains(const CcCommand &cmd, const std::vector<CpuCopy> &copies, const std::string &exe) {
    if (copies.empty()) {
        return true;
    }

    std::string objdump = (fs::path(cmd.cc.at(0)).parent_path() / "llvm-objdump").string();
    std::vector<std::string> names;  // a function with several sets names its flags' copy more than once, harmlessly

    for (const CpuCopy &copy : copies) {
        names.insert(names.end(), {copy.copy, copy.flags_copy});
    }

    std::string out;
    std::string err;  // llvm-objdump warns here of each set's copy the program lacks, which needs no answer
    int status = run_captured({objdump, "-d", "--no-show-raw-insn", "--no-leading-addr",
                               "--disassemble-symbols=" + join_path(names, ","), exe},
                              out, err);
    std::map<std::string, std::set<std::string>> keys = instruction_keys(out);
    auto unread = std::ranges::find_if(copies, [&](const CpuCopy &copy) { return !keys.contains(copy.flags_copy); });
    int errors = error_count();  // the warnings below are errors under -Werror

    if (status > 0) {
        std::fputs(err.c_str(), stderr);
    }

    // The flags' copy is always compiled and kept, so a program that lacks it cannot be read.
    if (status != 0 || unread != copies.end()) {
        std::string why = status == -1 ? "'" + objdump + "' could not be started: " + err
                          : status != 0 ? "'" + objdump + "' failed (" + ending_text(status) + ")"
                                        : "'" + exe + "' lists no symbol '" + unread->flags_copy +
                                              "', which Cove had the C compiler keep";
        warning(Loc{}, "cannot tell whether the copies of '[[cpu]]' functions gain anything: " + why + " (spec 7.18)");

        return error_count() == errors;
    }

    for (const CpuCopy &copy : copies) {
        auto found = keys.find(copy.copy);  // missing: the set's copy was not compiled, so there is nothing to check

        if (found != keys.end() && std::ranges::includes(keys[copy.flags_copy], found->second)) {
            warning(copy.loc, "'" + copy.function + "': the \"" + copy.set + "\" copy uses no instruction or register "
                              "that the copy for the build's flags lacks (VEX re-encoding apart); the marking gains "
                              "nothing for \"" + copy.set + "\" (spec 7.18)");
        }
    }

    return error_count() == errors;
}

} // namespace cove
