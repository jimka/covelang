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
#include "parse/parser.h"
#include "support/diag.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

/** The file in the generated C's directory that keeps the C compiler's answers; see write_answers. */
constexpr const char *CACHE_FILE = "cove-c-probe.cache";

/** The warning at an unsaved header that the C compiler reads, whose answers about the program Cove takes. */
constexpr const char *UNSAVED_HEADER = "Cove reads this header's unsaved text, but the C compiler, which Cove asks about "
                                       "'#if' lines and names it cannot find, reads it as saved; save it to have those "
                                       "answers follow (spec 2.4)";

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
 * Warn at line 1 of each file of `files`, a run's or the files a module's C file reads, that has a text `--unsaved`
 * gave: the C compiler, whose answers this run takes, reads the file as saved (spec 2.4).
 */
void warn_unsaved_headers(const std::set<std::string> &files) {
    for (const std::string &file : files) {
        if (!file.ends_with(".cove") && unsaved_text(file) != nullptr) {
            warning(file, 1, 1, UNSAVED_HEADER);
        }
    }
}

/**
 * What any answer of the compiler depends on besides its input: its command words and the digest of each word's file,
 * which change with an upgrade that may add builtins, and the flags, which may define macros.
 */
std::string command_key(const CcCommand &cmd) {
    std::string key;

    for (const std::string &word : cmd.cc) {
        key += word + "\n" + files_digest({find_on_path(word)}) + "\n";
    }

    for (const std::string &flag : cmd.cflags) {
        key += flag + "\n";
    }

    return text_digest(key);
}

/**
 * The names probe cache's key: the header cache's digest, which changes with any header or context, and command_key.
 * Empty, which turns the cache off, when the header cache is off.
 */
std::string cache_key(const Program &program, const CcCommand &cmd) {
    return program.c_headers_digest.empty() ? "" : text_digest(program.c_headers_digest + "\n" + command_key(cmd));
}

/**
 * The lines of the cache file at `path` after its key: none when the file is missing, edited or cut short, or has
 * another key. Its first line is the digest of the rest, its second the key.
 */
std::vector<std::string> read_cache(const std::string &path, const std::string &key) {
    std::string text;
    std::vector<std::string> lines;

    if (key.empty() || !read_file(path, text)) {
        return lines;
    }

    size_t end = std::min(text.find('\n'), text.size());
    std::istringstream in(text.substr(std::min(end + 1, text.size())));
    std::string line;

    if (text.substr(0, end) != text_digest(text.substr(end)) || !std::getline(in, line) || line != key) {
        return lines;
    }

    while (std::getline(in, line)) {
        lines.push_back(line);
    }

    return lines;
}

/** Write the cache file at `path` that read_cache reads: the digest of the rest, `key`, then `lines`. */
void write_cache(const std::string &path, const std::string &key, const std::vector<std::string> &lines) {
    std::string text = "\n" + key + "\n";

    for (const std::string &line : lines) {
        text += line + "\n";
    }

    // A file that cannot be written is reported, as the header cache's is; a directory that cannot be made turns it
    // off.
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    write_file(path, text_digest(text) + text);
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
 * <name>`, from a line `<known|unknown> <digest> <slot> <name>`: true for a known name.
 */
std::map<std::string, bool> read_answers(const std::string &path, const std::string &key) {
    std::map<std::string, bool> answers;

    for (const std::string &line : read_cache(path, key)) {
        size_t space = line.find(' ');
        answers[line.substr(space + 1)] = line.substr(0, space) == "known";
    }

    return answers;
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


/** The cache of decide_conditionals in the generated C's directory; see write_kept. */
constexpr const char *KEPT_CACHE_FILE = "cove-c-kept.cache";

/** The probe files of decide_conditionals and their log, `cove-kept-<pid>-<k>.c`, named like the names probe's. */
constexpr std::string_view KEPT_NAME = "cove-kept-";

/** The marker decide_conditionals writes after a module's preprocessor line `i`: `__cove_kept_<i>__`. */
constexpr std::string_view KEPT_MARKER = "__cove_kept_";

/** The first of `module`'s own preprocessor lines that is a conditional, which the C compiler decides; or null. */
const Token *first_conditional(const Module &module) {
    auto conditional = [](const Token &token) {
        return token.kind == TokenKind::Directive && is_conditional_directive(token.text);
    };
    auto found = std::ranges::find_if(module.tokens, conditional);

    return found != module.tokens.end() ? &*found : nullptr;
}

/**
 * The probe decide_conditionals preprocesses for `module`: the prelude, the `import c` headers of its C file, then each
 * of its own preprocessor lines at its place (directive_chunks) followed by its marker, so that the compiler reports an
 * error there. The marker of a line is in the output when the lines after it are kept.
 */
std::string kept_probe(const Program &program, const Module &module) {
    std::string text = std::string(C_PRELUDE) + headers_source(program.c_headers(module.component));
    size_t index = 0;

    for (const std::string &chunk : directive_chunks(module)) {
        text += chunk + std::string(KEPT_MARKER) + std::to_string(index++) + "__\n";
    }

    return text;
}

/**
 * Report the error of the compiler's output `line`, `<file>:<line>:<column>: error: <message>` or `fatal error:`, at
 * its place; false for any other line.
 */
bool report_located_error(const std::string &line) {
    size_t at = line.find(": error: ");
    size_t fatal = line.find(": fatal error: ");
    size_t end = std::min(at, fatal);
    size_t column_colon = end == std::string::npos ? end : line.rfind(':', end - 1);
    size_t line_colon = column_colon == std::string::npos || column_colon == 0 ? std::string::npos
                                                                                : line.rfind(':', column_colon - 1);

    if (line_colon == std::string::npos || line.starts_with(" ")) {
        return false;
    }

    try {
        auto number = static_cast<uint32_t>(std::stoul(line.substr(line_colon + 1)));
        auto column = static_cast<uint32_t>(std::stoul(line.substr(column_colon + 1)));
        error(line.substr(0, line_colon), number, column, line.substr(line.find(' ', line.find("error:")) + 1));
    } catch (const std::logic_error &) {
        return false;  // no number where the line and the column go
    }

    return true;
}

/**
 * Preprocess `texts`, one probe per module of `modules`, in one run of the compiler of `cmd` in `c_dir`: set in
 * `kept`, per module, whether the lines after each of its preprocessor lines are kept, and add to `files` each file the
 * run included, both read from the output's line markers. False after reporting the compiler's errors at their places,
 * else why it could not tell at `first`, the first conditional: also when the output does not name each probe by a
 * line marker, as without them no marker can be told apart from another probe's, nor an included file listed.
 */
bool run_kept_probe(const CcCommand &cmd, const std::string &c_dir, const std::vector<std::string> &texts,
                    const Loc &first, std::vector<std::vector<bool>> &kept, std::set<std::string> &files) {
    std::vector<std::string> argv = cmd.cc;

    // The `-M` flags only ask for a list of dependencies, which `-MP` without `-MD` refuses to make with `-E`; `-P`
    // only drops the line markers, which the answers are read from.
    for (size_t i = 0; i < cmd.cflags.size(); i++) {
        const std::string &flag = cmd.cflags[i];
        bool takes_file = flag == "-MF" || flag == "-MT" || flag == "-MQ";

        if (!flag.starts_with("-M") && flag != "-P") {
            argv.push_back(flag);
        }

        i += takes_file ? 1 : 0;
    }

    argv.insert(argv.end(), {"-E", "-w", "-fdiagnostics-color=never"});
    std::string base = c_dir + "/" + std::string(KEPT_NAME) + std::to_string(getpid());
    std::error_code ec;
    fs::create_directories(c_dir, ec);

    for (size_t k = 0; k < texts.size(); k++) {
        argv.push_back(base + "-" + std::to_string(k) + ".c");
        write_file(argv.back(), texts[k]);
    }

    int status = run_process(argv, base + ".log");
    std::istringstream log(take_log(base + ".log"));
    size_t current = texts.size();  // the probe whose output is being read, none before its line marker
    std::set<size_t> probes;         // each probe a line marker named
    bool reported = false;

    for (std::string line; std::getline(log, line);) {
        // A line marker, `# 1 "/usr/include/stdio.h" 1 3 4`, whose flag `1` enters an included file.
        bool marker = line.starts_with("# ") && line.find('"') != std::string::npos;
        std::string named = marker ? line.substr(line.find('"') + 1, line.rfind('"') - line.find('"') - 1) : "";
        bool entered = marker && (line.substr(line.rfind('"') + 1) + " ").starts_with(" 1 ") && !named.starts_with("<");

        if (named.starts_with(base + "-")) {
            current = std::stoul(named.substr(base.size() + 1));
            probes.insert(current);
        } else if (entered) {
            files.insert(named);
        } else if (marker) {
            continue;
        } else if (line.starts_with(KEPT_MARKER) && current < texts.size()) {
            kept[current].at(std::stoul(line.substr(KEPT_MARKER.size()))) = true;
        } else {
            reported = report_located_error(line) || reported;
        }
    }

    for (size_t k = 0; k < texts.size(); k++) {
        fs::remove(base + "-" + std::to_string(k) + ".c", ec);
    }

    std::string cc;

    for (const std::string &word : cmd.cc) {
        cc += (cc.empty() ? "" : " ") + word;
    }

    bool unnamed = status == 0 && probes.size() < texts.size();
    std::string why = status == -1 || status == EXEC_FAILED_STATUS ? "could not be started"
                      : status != 0 && !reported                   ? "failed with status " + std::to_string(status)
                      : unnamed                                    ? "writes no line marker that names its input file"
                                                                   : "";

    if (!why.empty()) {
        error(first, "Cove needs the C compiler to tell which lines '#if' keeps, and '" + cc + "' " + why +
                         " (spec 2.4)");
    }

    return status == 0 && !unnamed;
}

/**
 * Fill `kept` from the cache file at `path`, and `files` with the files it lists, when it was written under `key`,
 * those files are as they were, and it holds the answer of each probe of `texts`, by its c_digest; false, both
 * unchanged, otherwise. Its lines are `file <path>` per file the last run included, `files <files_digest>`, then
 * `kept <digest> <0 or 1 per line>`.
 */
bool read_kept(const std::string &path, const std::string &key, const std::vector<std::string> &texts,
               std::vector<std::vector<bool>> &kept, std::set<std::string> &files) {
    std::vector<std::string> paths;
    std::map<std::string, std::string> answers;
    bool unchanged = false;

    for (const std::string &line : read_cache(path, key)) {
        std::string word = line.substr(0, line.find(' '));
        std::string rest = line.substr(std::min(word.size() + 1, line.size()));

        if (word == "file") {
            paths.push_back(rest);
        } else if (word == "files") {
            unchanged = !rest.empty() && files_digest(paths) == rest;  // "" when a file cannot be read
        } else if (word == "kept") {
            answers[rest.substr(0, rest.find(' '))] = rest.substr(rest.find(' ') + 1);
        }
    }

    std::vector<std::vector<bool>> read = kept;

    for (size_t k = 0; k < texts.size(); k++) {
        auto found = answers.find(c_digest(texts[k]));

        if (!unchanged || found == answers.end() || found->second.size() != read[k].size()) {
            return false;
        }

        for (size_t i = 0; i < read[k].size(); i++) {
            read[k][i] = found->second[i] == '1';
        }
    }

    kept = std::move(read);
    files.insert(paths.begin(), paths.end());

    return true;
}

/** Write the cache file that read_kept reads: the `files` of this run and the answer of each probe of `texts`. */
void write_kept(const std::string &path, const std::string &key, const std::vector<std::string> &texts,
                const std::vector<std::vector<bool>> &kept, const std::set<std::string> &files) {
    std::vector<std::string> lines;
    std::vector<std::string> paths(files.begin(), files.end());

    for (const std::string &file : paths) {
        lines.push_back("file " + file);
    }

    lines.push_back("files " + files_digest(paths));

    for (size_t k = 0; k < texts.size(); k++) {
        std::string flags;

        for (bool flag : kept[k]) {
            flags += flag ? '1' : '0';
        }

        lines.push_back("kept " + c_digest(texts[k]) + " " + flags);
    }

    write_cache(path, key, lines);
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

        if (!names[m].empty() && program.modules[m]->c_context != nullptr) {
            warn_unsaved_headers(program.modules[m]->c_context->files);
        }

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

    std::vector<std::string> lines;

    for (const auto &[asked, known] : kept) {
        lines.push_back(std::string(known ? "known " : "unknown ") + asked);
    }

    if (!key.empty() && !files.empty()) {
        write_cache(cache, key, lines);
    }

    return answers;
}

bool decide_conditionals(Program &program, const CcCommand &cmd, const std::string &c_dir) {
    std::vector<Module *> modules;
    std::vector<std::string> texts;
    std::vector<std::vector<bool>> kept;

    for (const auto &module : program.modules) {
        if (first_conditional(*module) != nullptr) {
            modules.push_back(module.get());
            texts.push_back(kept_probe(program, *module));
            kept.emplace_back(module->directive_lines.size(), false);
        }
    }

    std::string cache = c_dir + "/" + KEPT_CACHE_FILE;
    std::string key = command_key(cmd);
    std::set<std::string> files;

    // Every probe is asked again when one has no answer, so the cache lists the files of each answer it holds.
    if (!modules.empty() && !read_kept(cache, key, texts, kept, files)) {
        if (!run_kept_probe(cmd, c_dir, texts, first_conditional(*modules[0])->loc, kept, files)) {
            return false;
        }

        write_kept(cache, key, texts, kept, files);
    }

    for (size_t k = 0; k < modules.size(); k++) {
        drop_skipped_lines(*modules[k], kept[k]);
    }

    warn_unsaved_headers(files);

    // From the lines the build keeps, before libclang reads such an `#include` at file scope (spec 2.4).
    bool ok = true;

    for (const auto &module : program.modules) {
        ok = report_misplaced_includes(*module) && ok;
    }

    return ok;
}

} // namespace cove
