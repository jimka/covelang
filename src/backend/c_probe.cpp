// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "backend/c_probe.h"

#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>

#include "backend/emit_c.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

/** The file in the generated C's directory that keeps the C compiler's answers; see write_answers. */
constexpr const char *CACHE_FILE = "cove-c-probe.cache";

/**
 * The name `#line` gives the probe of query `i` of probe file `k`: `cove-probe-<k>-<i>`. The files and the log take the
 * process's id too, `cove-probe-<pid>-<k>.c`, as a check takes no lock and another may run in the same directory.
 */
constexpr std::string_view PROBE_NAME = "cove-probe-";

/**
 * The most names one probe file asks about: clang stops after 20 errors whatever `-fmax-errors` says, and each name
 * gives at most two, an unknown one with clang's follow-up to a correction it suggests, so a file's errors stay below
 * that limit with gcc and clang alike. A run that reaches it reports its fatal error, so it cannot tell.
 */
constexpr size_t MAX_PROBED_NAMES = 9;

/** The lines of a name's probe function (probe_function) that use the name and declare it, counted from its `#line`. */
constexpr unsigned USE_LINE = 4;
constexpr unsigned DECLARATION_LINE = 5;

/** A probe file: the module whose C it holds and the queries (c_query) it asks. */
struct ProbeFile {
    size_t module = 0;
    std::vector<std::string> queries;
};

/** The file `execvp` runs for the command word `word`: the word itself with a `/`, else the first on PATH; or "". */
std::string find_on_path(const std::string &word) {
    if (word.find('/') != std::string::npos) {
        return word;
    }

    const char *path = std::getenv("PATH");
    std::istringstream dirs(path != nullptr ? path : "");
    std::string dir;

    while (std::getline(dirs, dir, ':')) {
        std::string file = (dir.empty() ? "." : dir) + "/" + word;

        if (access(file.c_str(), X_OK) == 0) {
            return file;
        }
    }

    return "";
}

/**
 * The cache's key: the header cache's digest, which changes with any header or context, the compiler's command words
 * and the digest of each word's file, which change with an upgrade that may add builtins, and the flags, which may
 * define macros. Empty, which turns the cache off, when the header cache is off.
 */
std::string cache_key(const Program &program, const CcCommand &cmd) {
    if (program.c_headers_digest.empty()) {
        return "";
    }

    std::string key = program.c_headers_digest + "\n";

    for (const std::string &word : cmd.cc) {
        key += word + "\n" + files_digest({find_on_path(word)}) + "\n";
    }

    for (const std::string &flag : cmd.cflags) {
        key += flag + "\n";
    }

    return text_digest(key);
}

/** The digest of a module's probe C without its `#line` lines, so that moving a preprocessor line keeps it. */
std::string c_digest(const std::string &prefix) {
    std::istringstream lines(prefix);
    std::string kept;

    for (std::string line; std::getline(lines, line);) {
        if (!line.starts_with("#line ")) {
            kept += line + "\n";
        }
    }

    return text_digest(kept);
}

/**
 * The answers the cache file at `path` keeps under `key`, each by its module's c_digest and its query, `<digest> <slot>
 * <name>`: true for a known name. None when the file is missing, edited or cut short, or has another key.
 */
std::map<std::string, bool> read_answers(const std::string &path, const std::string &key) {
    std::string text;
    std::map<std::string, bool> answers;

    if (key.empty() || !read_file(path, text)) {
        return answers;
    }

    // The first line is the digest of the rest, the second the key.
    size_t end = std::min(text.find('\n'), text.size());
    std::istringstream in(text.substr(end));
    std::string word;

    if (text.substr(0, end) != text_digest(in.str()) || !(in >> word) || word != key) {
        return answers;
    }

    for (std::string digest, slot, name; in >> word >> digest >> slot >> name;) {
        answers[digest + " " + slot + " " + name] = word == "known";
    }

    return answers;
}

/** Write the cache file: the digest of the rest, `key`, then a line `<known|unknown> <digest> <slot> <name>` each. */
void write_answers(const std::string &path, const std::string &key, const std::map<std::string, bool> &answers) {
    std::string text = "\n" + key + "\n";

    for (const auto &[asked, known] : answers) {
        text += std::string(known ? "known " : "unknown ") + asked + "\n";
    }

    // A file that cannot be written is reported, as the header cache's is; a directory that cannot be made turns it
    // off.
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    write_file(path, text_digest(text) + text);
}

/** The slot and the name of a query (c_query). */
std::pair<size_t, std::string> split_query(const std::string &query) {
    size_t space = query.find(' ');

    return {std::stoul(query.substr(0, space)), query.substr(space + 1)};
}

/**
 * The probe of query `i` of probe file `k`: a function that uses the name, unless it is a macro or a builtin there,
 * `__typeof__` taking a type and an expression alike, then declares it. The use is an error for a name the compiler
 * does not know and for a keyword, such as gcc's `__builtin_va_arg`, while the declaration is an error only for a
 * keyword.
 */
std::string probe_function(size_t k, size_t i, const std::string &name) {
    std::string line = "#line 1 \"" + std::string(PROBE_NAME) + std::to_string(k) + "-" + std::to_string(i) + "\"\n";

    return line + "#ifndef " + name + "\n#if !__has_builtin(" + name + ")\nvoid cove_probe_" + std::to_string(i) +
           "__(void) {\n__typeof__(" + name + ") *cove_use__;\nint " + name + ";\n}\n#endif\n#endif\n";
}

/**
 * Probe file `k`: `prefix`, the C every generated file sees first, then the module's own preprocessor lines, `chunks`,
 * each query's probe among them in its slot, so that the compiler's own preprocessor decides what each use sees.
 */
std::string probe_text(const std::string &prefix, const std::vector<std::string> &chunks, size_t k,
                       const std::vector<std::string> &queries) {
    std::string text = prefix;

    for (size_t slot = 0; slot <= chunks.size(); slot++) {
        for (size_t i = 0; i < queries.size(); i++) {
            auto [at, name] = split_query(queries[i]);
            text += at == slot ? probe_function(k, i, name) : "";
        }

        text += slot < chunks.size() ? chunks[slot] : "";
    }

    return text;
}

/**
 * True if the error `line` of the compiler's output is at the use or the declaration in a probe function
 * (probe_function); `file` and `index` get the file's number and the query's, `declaration` which line it is.
 */
bool probed_name_at(const std::string &line, size_t &file, size_t &index, bool &declaration) {
    unsigned number = 0;
    std::istringstream in(line.substr(std::min(PROBE_NAME.size(), line.size())));
    char dash = 0;
    char colon = 0;

    if (!line.starts_with(PROBE_NAME) || !(in >> file >> dash >> index >> colon >> number) || dash != '-' ||
        colon != ':' || (number != USE_LINE && number != DECLARATION_LINE)) {
        return false;
    }

    declaration = number == DECLARATION_LINE;

    return true;
}

/**
 * Run the compiler once over `files`, written into `c_dir`, and set the answer of each query they ask in `answers`:
 * Unknown for one whose use is an error and whose declaration is not, Known for the others, or CannotTell for all, with
 * `problem`, when it cannot be started, fails without an error, or reports another error.
 */
void run_probe(const CcCommand &cmd, const std::string &c_dir, const std::vector<ProbeFile> &files,
               const std::vector<std::string> &texts, std::vector<std::unordered_map<std::string, CAnswer>> &answers,
               std::string &problem) {
    std::vector<std::string> argv = cmd.cc;
    argv.insert(argv.end(), cmd.cflags.begin(), cmd.cflags.end());

    // No warnings, which -Werror would make errors; every error, whatever the flags or the compiler's limit.
    argv.insert(argv.end(),
                {"-fsyntax-only", "-w", "-Wno-fatal-errors", "-fmax-errors=0", "-fdiagnostics-color=never"});
    std::string base = c_dir + "/" + std::string(PROBE_NAME) + std::to_string(getpid());
    std::error_code ec;
    fs::create_directories(c_dir, ec);

    for (size_t k = 0; k < files.size(); k++) {
        argv.push_back(base + "-" + std::to_string(k) + ".c");
        write_file(argv.back(), texts[k]);

        for (const std::string &query : files[k].queries) {
            answers[files[k].module][query] = CAnswer::Known;
        }
    }

    int status = run_process(argv, base + ".log");
    std::istringstream log(take_log(base + ".log"));
    std::string cc;

    for (const std::string &word : cmd.cc) {
        cc += (cc.empty() ? "" : " ") + word;
    }

    problem = status == -1 || status == EXEC_FAILED_STATUS ? "the C compiler '" + cc + "' could not be started" : "";
    std::set<std::pair<size_t, size_t>> keywords;  // the queries whose declaration is an error, by file and index
    size_t errors = 0;

    for (std::string line; problem.empty() && std::getline(log, line);) {
        size_t file = 0;
        size_t index = 0;
        bool declaration = false;

        // A line of a source excerpt starts with a space; a note or the name of a function has no `error:`.
        if (line.starts_with(" ") || line.find("error:") == std::string::npos) {
            continue;
        }

        errors++;

        if (!probed_name_at(line, file, index, declaration) || file >= files.size() ||
            index >= files[file].queries.size()) {
            problem = line;
        } else if (declaration) {
            keywords.emplace(file, index);
        } else {
            answers[files[file].module][files[file].queries[index]] = CAnswer::Unknown;
        }
    }

    // A compiler that fails without an error, as by a signal, has not answered.
    if (problem.empty() && status != 0 && errors == 0) {
        problem = "the C compiler '" + cc + "' failed with status " + std::to_string(status);
    }

    for (const auto &[file, index] : keywords) {
        answers[files[file].module][files[file].queries[index]] = CAnswer::Known;
    }

    for (size_t k = 0; k < files.size(); k++) {
        fs::remove(argv[argv.size() - files.size() + k], ec);

        for (const std::string &query : problem.empty() ? std::vector<std::string>{} : files[k].queries) {
            answers[files[k].module][query] = CAnswer::CannotTell;
        }
    }
}

} // namespace

std::vector<std::unordered_map<std::string, CAnswer>> probe_c_names(const Program &program, const CcCommand &cmd,
                                                                   const std::string &c_dir,
                                                                   const std::vector<std::vector<std::string>> &names,
                                                                   std::string &problem) {
    std::string cache = c_dir + "/" + CACHE_FILE;
    std::string key = cache_key(program, cmd);
    std::map<std::string, bool> cached = read_answers(cache, key);
    std::vector<std::unordered_map<std::string, CAnswer>> answers(names.size());
    std::vector<std::string> digests(names.size());
    std::vector<ProbeFile> files;
    std::vector<std::string> texts;

    // The queries no cached answer covers, in files of at most MAX_PROBED_NAMES queries of one module.
    for (size_t m = 0; m < names.size(); m++) {
        std::vector<std::string> chunks = names[m].empty() ? std::vector<std::string>{}
                                                           : directive_chunks(*program.modules[m]);
        std::string own;
        std::string prefix = c_file_prefix(*program.modules[m]);

        for (const std::string &chunk : chunks) {
            own += chunk;
        }

        digests[m] = c_digest(prefix + own);

        for (const std::string &query : names[m]) {
            auto found = cached.find(digests[m] + " " + query);

            if (found != cached.end()) {
                answers[m][query] = found->second ? CAnswer::Known : CAnswer::Unknown;
            } else if (files.empty() || files.back().module != m || files.back().queries.size() == MAX_PROBED_NAMES) {
                files.push_back({m, {query}});
            } else {
                files.back().queries.push_back(query);
            }
        }

        for (size_t k = texts.size(); k < files.size(); k++) {
            texts.push_back(probe_text(prefix, chunks, k, files[k].queries));
        }
    }

    if (!files.empty()) {
        run_probe(cmd, c_dir, files, texts, answers, problem);
    }

    // The answers of this run's modules, those cached and those asked; an answer that cannot tell is never kept.
    std::map<std::string, bool> kept;

    for (const auto &[asked, known] : cached) {
        if (std::ranges::find(digests, asked.substr(0, asked.find(' '))) != digests.end()) {
            kept.emplace(asked, known);
        }
    }

    for (size_t m = 0; m < names.size() && !key.empty(); m++) {
        for (const auto &[query, answer] : answers[m]) {
            if (answer != CAnswer::CannotTell) {
                kept[digests[m] + " " + query] = answer == CAnswer::Known;
            }
        }
    }

    if (!key.empty() && !files.empty()) {
        write_answers(cache, key, kept);
    }

    return answers;
}

} // namespace cove
