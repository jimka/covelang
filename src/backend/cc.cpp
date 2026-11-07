#include "backend/cc.h"

#include <cstdio>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>

namespace cove {

namespace {

/** Exit status a shell reports for a process killed by signal N is 128 + N; run_process follows that convention. */
constexpr int SIGNAL_EXIT_BASE = 128;

/** Exit status of the child when execvp fails, matching the shell's "command not found". */
constexpr int EXEC_FAILED_STATUS = 127;

} // namespace

int run_process(const std::vector<std::string> &argv) {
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

} // namespace cove
