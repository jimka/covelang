// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "project/init.h"

#include <filesystem>
#include <iostream>

#include "backend/cc.h"
#include "project/project.h"
#include "support/diag.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

constexpr const char *MAIN_TEMPLATE = R"(import std::io;

int main() {
    io::write_line("Hello, Cove");

    return 0;
}
)";

/** The project name a directory gives: its last path component, so `demo/` is `demo` and `.` is the cwd's name. */
std::string name_from_dir(const fs::path &dir) {
    fs::path path = fs::absolute(dir).lexically_normal();

    return (path.has_filename() ? path : path.parent_path()).filename().string();
}

/** Add the line `/build/` to `<dir>/.gitignore` unless it is there, creating the file if needed. */
bool ignore_build_dir(const fs::path &dir) {
    std::string path = (dir / ".gitignore").string();
    std::unique_ptr<SourceFile> file = load_source(path);
    std::string text = file != nullptr ? file->text : "";

    if (("\n" + text + "\n").find("\n/build/\n") != std::string::npos) {
        return true;
    }

    if (!text.empty() && text.back() != '\n') {
        text += '\n';
    }

    return write_source(path, text + "/build/\n");
}

/** Run `git init` in `dir`, unless git is missing or `dir` is already inside a git work tree. */
void set_up_git(const std::string &dir) {
    int status = run_process({"git", "-C", dir, "rev-parse", "--is-inside-work-tree"}, "/dev/null");

    // A failed `git init` is not an error of cove's: git prints its own message.
    if (status != 0 && status != -1) {
        run_process({"git", "-C", dir, "init", "--quiet"});
    }
}

} // namespace

bool init_project(const std::string &dir) {
    fs::path root = dir.empty() ? "." : dir;
    std::string name = name_from_dir(root);
    std::error_code ec;

    std::string message = fs::exists(root / PROJECT_FILE, ec)
                               ? std::string(PROJECT_FILE) + " already exists in '" + root.string() + "'"
                               : project_name_error(name);

    if (!message.empty()) {
        error_general(message);

        return false;
    }

    fs::create_directories(root / "source", ec);

    if (ec) {
        error_general("cannot create '" + (root / "source").string() + "': " + ec.message());

        return false;
    }

    fs::path main = root / "source" / "main.cove";

    // The project file is last, as one that is there stops a second init from writing what a failed one did not.
    bool ok = (fs::exists(main, ec) || write_source(main.string(), MAIN_TEMPLATE)) && ignore_build_dir(root) &&
              write_source((root / PROJECT_FILE).string(), "[project]\nname = \"" + name + "\"\n");

    if (ok) {
        set_up_git(root.string());
        std::cout << "created project '" << name << "'\n";
    }

    return ok;
}

} // namespace cove
