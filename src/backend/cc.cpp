#include "backend/cc.h"

#include <cstdio>
#include <fcntl.h>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>

#include "support/diag.h"

namespace cove {

namespace {

/** Exit status a shell reports for a process killed by signal N is 128 + N; run_process follows that convention. */
constexpr int SIGNAL_EXIT_BASE = 128;

/** Permissions of a file created for a child's output: rw-r--r--, before the umask, as a shell's `>` uses. */
constexpr mode_t OUTPUT_FILE_MODE = 0644;

/** In a forked child, send stdout and stderr to `path`; exit the child if the file cannot be opened. */
void redirect_output(const std::string &path) {
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, OUTPUT_FILE_MODE);

    if (fd < 0) {
        std::perror(path.c_str());
        _exit(EXEC_FAILED_STATUS);
    }

    dup2(fd, STDOUT_FILENO);
    dup2(fd, STDERR_FILENO);
    close(fd);
}

} // namespace

int run_process(const std::vector<std::string> &argv, const std::string &output) {
    std::vector<char *> args;

    for (const std::string &arg : argv) {
        args.push_back(const_cast<char *>(arg.c_str()));
    }

    args.push_back(nullptr);
    std::fflush(nullptr);
    pid_t pid = fork();

    if (pid < 0) {
        return -1;
    }

    if (pid == 0) {
        if (!output.empty()) {
            redirect_output(output);
        }

        execvp(args[0], args.data());
        std::perror(args[0]);
        _exit(EXEC_FAILED_STATUS);
    }

    int status = 0;

    if (waitpid(pid, &status, 0) < 0) {
        return -1;
    }

    if (WIFSIGNALED(status)) {
        return SIGNAL_EXIT_BASE + WTERMSIG(status);
    }

    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

std::vector<std::string> split_command(const std::string &command) {
    std::istringstream in(command);
    std::vector<std::string> words;
    std::string word;

    while (in >> word) {
        words.push_back(word);
    }

    return words;
}

bool compile_and_link(const CcCommand &cmd, const std::vector<std::string> &c_files, const std::string &exe) {
    std::vector<std::string> argv = cmd.cc;
    argv.insert(argv.end(), cmd.cflags.begin(), cmd.cflags.end());
    argv.insert(argv.end(), c_files.begin(), c_files.end());
    argv.insert(argv.end(), {"-o", exe});
    argv.insert(argv.end(), cmd.ldflags.begin(), cmd.ldflags.end());

    int status = run_process(argv);

    if (status != 0) {
        std::string cc;

        for (const std::string &word : cmd.cc) {
            cc += (cc.empty() ? "" : " ") + word;
        }

        error_general("C compiler '" + cc + "' failed" + (status < 0 ? " to start" : ""));

        return false;
    }

    return true;
}

} // namespace cove
