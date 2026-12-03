// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "backend/c_probe.h"

#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <map>
#include <set>
#include <sstream>

#include "backend/c_printer.h"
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
                                       "'#if' lines, enum types and names it cannot find, reads it as saved; save it to "
                                       "have those answers follow (spec 2.4)";

/**
 * The name `#line` gives the probe of query `i` of probe file `k`: `cove-probe-<k>-<i>`. The files take the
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
 * What any answer of the compiler depends on besides its input: its command words and the digest of each word's file
 * (compiler_identity), which change with an upgrade that may add builtins, and the flags, which may define macros.
 */
std::string command_key(const CcCommand &cmd) {
    std::string key = compiler_identity(cmd.cc);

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
 * True if the error `line` of the compiler's output is in a probe that `#line` names `<prefix><k>-<i>`; `file` and
 * `index` get `k` and `i`, `number` the line.
 */
bool probe_line_at(const std::string &line, std::string_view prefix, size_t &file, size_t &index, unsigned &number) {
    std::istringstream in(line.substr(std::min(prefix.size(), line.size())));
    char dash = 0;
    char colon = 0;

    return line.starts_with(prefix) && (in >> file >> dash >> index >> colon >> number) && dash == '-' && colon == ':';
}

/**
 * Run the compiler of `cmd` once with the build's flags over `texts`, written into `c_dir` as `<name><pid>-<k>.c`, and
 * return the error lines of its output, without their source excerpts; set `problem` when it cannot be started or
 * fails without an error.
 */
std::vector<std::string> syntax_errors(const CcCommand &cmd, const std::string &c_dir, std::string_view name,
                                       const std::vector<std::string> &texts, std::string &problem) {
    std::vector<std::string> argv = cmd.cc;
    argv.insert(argv.end(), cmd.cflags.begin(), cmd.cflags.end());

    // No warnings, which -Werror would make errors; every error, whatever the flags or the compiler's limit.
    argv.insert(argv.end(),
                {"-fsyntax-only", "-w", "-Wno-fatal-errors", "-fmax-errors=0", "-fdiagnostics-color=never"});
    std::string base = c_dir + "/" + std::string(name) + std::to_string(getpid());
    std::error_code ec;
    fs::create_directories(c_dir, ec);

    for (size_t k = 0; k < texts.size(); k++) {
        argv.push_back(base + "-" + std::to_string(k) + ".c");
        write_file(argv.back(), texts[k]);
    }

    std::string out;
    std::string err;
    int status = run_captured(argv, out, err);
    std::istringstream log(err);
    std::vector<std::string> errors;

    // A line of a source excerpt starts with a space; a note or the name of a function has no `error:`.
    for (std::string line; std::getline(log, line);) {
        if (!line.starts_with(" ") && line.find("error:") != std::string::npos) {
            errors.push_back(line);
        }
    }

    for (size_t k = 0; k < texts.size(); k++) {
        fs::remove(argv[argv.size() - texts.size() + k], ec);
    }

    std::string cc = join_path(cmd.cc, " ");

    // A compiler that fails without an error, as by a signal, has not answered.
    problem = status == -1                     ? "the C compiler '" + cc + "' could not be started: " + err
              : status != 0 && errors.empty() ? "the C compiler '" + cc + "' failed (" + ending_text(status) + ")"
                                               : "";

    return errors;
}

/**
 * Run the compiler once over `files`, written into `c_dir`, and set the answer of each query they ask in `answers`:
 * Unknown for one whose use is an error and whose declaration is not, Known for the others, or CannotTell for all, with
 * `problem`, when it cannot be started, fails without an error, or reports another error.
 */
void run_probe(const CcCommand &cmd, const std::string &c_dir, const std::vector<ProbeFile> &files,
               const std::vector<std::string> &texts, std::vector<std::unordered_map<std::string, CAnswer>> &answers,
               std::string &problem) {
    std::vector<std::string> errors = syntax_errors(cmd, c_dir, PROBE_NAME, texts, problem);
    std::set<std::pair<size_t, size_t>> keywords;  // the queries whose declaration is an error, by file and index

    for (const ProbeFile &file : files) {
        for (const std::string &query : file.queries) {
            answers[file.module][query] = CAnswer::Known;
        }
    }

    for (size_t e = 0; problem.empty() && e < errors.size(); e++) {
        size_t file = 0;
        size_t index = 0;
        unsigned number = 0;

        if (!probe_line_at(errors[e], PROBE_NAME, file, index, number) || file >= files.size() ||
            index >= files[file].queries.size() || (number != USE_LINE && number != DECLARATION_LINE)) {
            problem = errors[e];
        } else if (number == DECLARATION_LINE) {
            keywords.emplace(file, index);
        } else {
            answers[files[file].module][files[file].queries[index]] = CAnswer::Unknown;
        }
    }

    for (const auto &[file, index] : keywords) {
        answers[files[file].module][files[file].queries[index]] = CAnswer::Known;
    }

    for (size_t k = 0; !problem.empty() && k < files.size(); k++) {
        for (const std::string &query : files[k].queries) {
            answers[files[k].module][query] = CAnswer::CannotTell;
        }
    }
}


/** The flag that makes gcc and clang print the triple of the target they compile for, with the other flags given. */
constexpr const char *DUMP_MACHINE_FLAG = "-dumpmachine";

/** The cache of decide_conditionals in the generated C's directory; see write_kept. */
constexpr const char *KEPT_CACHE_FILE = "cove-c-kept.cache";

/** The probe files of decide_conditionals, `cove-kept-<pid>-<k>.c`, named like the names probe's. */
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

    std::string out;
    std::string err;
    int status = run_captured(argv, out, err);
    std::istringstream output(out);
    std::istringstream errors(err);
    size_t current = texts.size();  // the probe whose output is being read, none before its line marker
    std::set<size_t> probes;         // each probe a line marker named
    bool reported = false;

    for (std::string line; std::getline(output, line);) {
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
        }
    }

    for (std::string line; std::getline(errors, line);) {
        reported = report_located_error(line) || reported;
    }

    for (size_t k = 0; k < texts.size(); k++) {
        fs::remove(base + "-" + std::to_string(k) + ".c", ec);
    }

    bool unnamed = status == 0 && probes.size() < texts.size();
    std::string why = status == -1                ? "could not be started: " + err
                      : status != 0 && !reported ? "failed (" + ending_text(status) + ")"
                      : unnamed                  ? "writes no line marker that names its input file"
                                                 : "";

    if (!why.empty()) {
        error(first, "Cove needs the C compiler to tell which lines '#if' keeps, and '" + join_path(cmd.cc, " ") +
                         "' " + why + " (spec 2.4)");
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

/** The cache of probe_enum_types in the generated C's directory: `<digest> <verdict>` (verdict_answer). */
constexpr const char *ENUM_CACHE_FILE = "cove-c-enums.cache";

/** The name `#line` gives piece `i` of enum probe file `k`, `cove-enum-<k>-<i>`; the files are `cove-enum-<pid>-<k>.c`. */
constexpr std::string_view ENUM_PROBE_NAME = "cove-enum-";

/**
 * The most slots one enum probe file holds: clang stops after 20 errors per file whatever `-fmax-errors` says, and each
 * slot's line gives at most one, a question's type on its candidate lines and each asked constant on its own line. A
 * run that reaches the limit reports its fatal error, so it cannot tell.
 */
constexpr size_t MAX_ENUM_SLOTS = 19;

/**
 * The integer types a piece's candidate lines name, one per line from line 2 (enum_piece_text), so that line `n` names
 * BuiltinKind `n - 1`: every kind from `bool` to `unsigned __int128`, the integer types C23 6.7.2.2 lets an enum be
 * compatible with that are not bit-precise.
 */
constexpr BuiltinKind FIRST_CANDIDATE = BuiltinKind::Bool;
constexpr BuiltinKind LAST_CANDIDATE = BuiltinKind::UnsignedInt128;

/** The line of a piece's constant 0, after the last candidate line, where `#line` puts its first constant's. */
constexpr unsigned FIRST_CONSTANT_LINE = static_cast<unsigned>(LAST_CANDIDATE) + 2;

/** A piece of an enum question in a probe file: its question, and its constants `first` to `first + count - 1`. */
struct EnumPiece {
    size_t question = 0;
    size_t first = 0;
    size_t count = 0;
};

/** An enum probe file: the C its pieces are asked after (enum_context), its pieces, and the slots they take. */
struct EnumFile {
    std::string context;
    std::vector<EnumPiece> pieces;
    size_t slots = 0;
};

/**
 * `v` as a C expression of the same value: a decimal literal, with `u` above the greatest `long`, and below the least
 * `long` but one, as no literal spells the least, or beyond 64 bits, `high * 2^64 + low` in `int128_t`.
 */
std::string c_integer_text(WideInt v) {
    constexpr WideInt LONG_GREATEST = std::numeric_limits<int64_t>::max();
    constexpr WideInt ULONG_GREATEST = std::numeric_limits<uint64_t>::max();
    constexpr int LONG_BITS = 64;

    if (v >= -LONG_GREATEST && v <= ULONG_GREATEST) {
        return decimal_text(v) + (v > LONG_GREATEST ? "u" : "");
    }

    // 2 to the 64 as two factors of 2 to the 32, each of which a `long` holds.
    return "((int128_t)" + c_integer_text(v >> LONG_BITS) + " * 4294967296 * 4294967296 + " +
           decimal_text(v & ULONG_GREATEST) + "u)";
}

/**
 * Piece `i` of enum probe file `k`, which asks `question`'s constants `first` to `first + count - 1` (spec 7.4): a
 * typedef of the enum, a header's by its name, a Cove one's by a definition with its attributes and its values; in the
 * question's first piece, one line per candidate type, which fails only on the type the enum is compatible with, as a
 * pointer to an enum is compatible only with a pointer to that type; then one line per constant, which fails only
 * where the constant's type is `int`, which an enum with a value outside `int` never is.
 */
std::string enum_piece_text(size_t k, size_t i, const EnumQuestion &question, size_t first, size_t count) {
    std::string probe = "\"" + std::string(ENUM_PROBE_NAME) + std::to_string(k) + "-" + std::to_string(i) + "\"\n";
    std::string type = "cove_enum_" + std::to_string(i) + "__";
    const TagDecl *def = question.tag->def;
    std::string spelled = question.spelling;

    // A Cove constant is spelled by its stand-in in the definition, which no other piece's names clash with.
    auto constant = [&](const std::string &name) {
        return def != nullptr ? "cove_enum_" + std::to_string(i) + "_" + name + "__" : name;
    };

    if (def != nullptr) {
        std::string attrs = c_attributes_text(def->attrs);
        spelled = "enum " + attrs + (attrs.empty() ? "{" : " {");

        for (size_t j = 0; j < question.values.size(); j++) {
            spelled += (j == 0 ? " " : ", ") + constant(def->enumerators[j].name.name) + " = " +
                       c_integer_text(question.values[j]);
        }

        spelled += " }";
    }

    std::string text = "#line 1 " + probe + "typedef " + spelled + " " + type + ";\n";

    for (int kind = static_cast<int>(FIRST_CANDIDATE); first == 0 && kind <= static_cast<int>(LAST_CANDIDATE); kind++) {
        text += "_Static_assert(!_Generic((" + type + " *)0, " +
                std::string(builtin_spelling(static_cast<BuiltinKind>(kind))) + " *: 1, default: 0), \"\");\n";
    }

    text += "#line " + std::to_string(FIRST_CONSTANT_LINE + first) + " " + probe;

    for (size_t j = first; j < first + count; j++) {
        text += "_Static_assert(!_Generic((" + constant(question.constants[j]) + "), int: 1, default: 0), \"\");\n";
    }

    return text;
}

/**
 * The C an enum's question is asked after (spec 7.4): a Cove enum's, by its values, after the prelude alone; a header
 * enum's, by its spelling, after the C file of the first module whose parse read the file that declares it. Nullopt
 * for a header enum no C names (EnumQuestion::spelling), and for one no module's parse read.
 */
std::optional<std::string> enum_context(const Program &program, const EnumQuestion &question) {
    const TagInfo &tag = *question.tag;

    if (tag.def != nullptr || question.spelling.empty()) {
        return tag.def != nullptr ? std::optional(std::string(C_PRELUDE)) : std::nullopt;
    }

    for (const auto &module : program.modules) {
        if (module->c_context != nullptr && module->c_context->files.contains(tag.c_place.file)) {
            std::string text = c_file_prefix(*module);

            for (const std::string &chunk : directive_chunks(*module)) {
                text += chunk;
            }

            return text;
        }
    }

    return std::nullopt;
}

/**
 * Add the pieces of question `q`, its type and `constants` constants one slot each, to `files`: to the file `filling`
 * names for `context` while it has room, then to new ones.
 */
void place_enum_question(std::vector<EnumFile> &files, std::map<std::string, size_t> &filling,
                         const std::string &context, size_t q, size_t constants) {
    size_t first = 0;

    do {
        auto [at, fresh] = filling.try_emplace(context, files.size());

        // A question's first piece holds its type and at least one of its constants, so the type is asked once.
        size_t needed = first == 0 && constants > 0 ? 2 : 1;

        if (fresh || files[at->second].slots + needed > MAX_ENUM_SLOTS) {
            at->second = files.size();
            files.push_back({context, {}, 0});
        }

        EnumFile &file = files[at->second];
        size_t type_slot = first == 0 ? 1 : 0;
        size_t count = std::min(constants - first, MAX_ENUM_SLOTS - file.slots - type_slot);
        file.pieces.push_back({q, first, count});
        file.slots += type_slot + count;
        first += count;
    } while (first < constants);
}

/** The answer to `question` that gives neither its type nor its constants', for `reason` (spec 7.4). */
EnumAnswer untold_answer(TypeTable &types, const EnumQuestion &question, const std::string &reason) {
    const SemType *untold = types.untold(reason);

    return EnumAnswer{.underlying = untold, .constant_types = std::vector(question.constants.size(), untold)};
}

/** The verdict kind of a question whose typedef the C compiler rejects (asked_verdict). */
constexpr int REJECTED = -2;

/**
 * The answer to `question` from its verdict, as the enum cache keeps it, `<BuiltinKind> <letters>`: the kind of its
 * underlying type, -1 for none, REJECTED, and per asked constant `i` for `int`, `e` for the enum's type, `u` for one
 * it cannot tell; an unknown type with the reason for each type it does not give (spec 7.4).
 */
EnumAnswer verdict_answer(TypeTable &types, const EnumQuestion &question, const std::string &verdict) {
    std::istringstream in(verdict);
    int kind = -1;
    std::string letters;
    in >> kind >> letters;
    const std::string &name = question.tag->name;
    const SemType *untold = types.untold(kind == REJECTED ? "the C compiler rejects the question that asks the type of '" +
                                                                name + "'"
                                                          : "the C compiler gives '" + name + "' none of the integer types");
    EnumAnswer answer{.underlying = kind >= 0 ? types.builtin(static_cast<BuiltinKind>(kind)) : untold,
                      .constant_types = {}};

    for (size_t j = 0; j < question.constants.size(); j++) {
        char letter = j < letters.size() ? letters[j] : 'u';
        answer.constant_types.push_back(letter == 'i'   ? types.builtin(BuiltinKind::Int)
                                        : letter == 'e' ? types.tag_type(*question.tag)
                                                        : untold);
    }

    return answer;
}

/**
 * The verdict (verdict_answer) of the run on a question: the kind its one failed candidate line names, else none, and
 * per asked constant `i` when its line failed, else `e`; REJECTED and every constant `u` when its typedef failed.
 */
std::string asked_verdict(const std::set<unsigned> &type_lines, const std::set<size_t> &ints, size_t constants) {
    bool rejected = type_lines.contains(1);
    int kind = rejected ? REJECTED : type_lines.size() == 1 ? static_cast<int>(*type_lines.begin()) - 1 : -1;
    std::string letters;

    for (size_t j = 0; j < constants; j++) {
        letters += rejected ? 'u' : ints.contains(j) ? 'i' : 'e';
    }

    return std::to_string(kind) + " " + letters;
}

/**
 * Read the `errors` of a run over the enum probe `files`: per question, the lines of its typedef and candidates that
 * failed into `type_lines`, and the constants whose line failed into `ints`. Returns the first error that is no such
 * line, which makes the run one that cannot tell, or "".
 */
std::string read_enum_errors(const std::vector<std::string> &errors, const std::vector<EnumFile> &files,
                             std::vector<std::set<unsigned>> &type_lines, std::vector<std::set<size_t>> &ints) {
    for (const std::string &error : errors) {
        size_t k = 0;
        size_t i = 0;
        unsigned n = 0;
        bool probed = probe_line_at(error, ENUM_PROBE_NAME, k, i, n) && k < files.size() && i < files[k].pieces.size();
        const EnumPiece *piece = probed ? &files[k].pieces[i] : nullptr;

        if (piece != nullptr && n >= 1 && n < FIRST_CONSTANT_LINE && (n == 1 || piece->first == 0)) {
            type_lines[piece->question].insert(n);
        } else if (piece != nullptr && n >= FIRST_CONSTANT_LINE + piece->first &&
                   n < FIRST_CONSTANT_LINE + piece->first + piece->count) {
            ints[piece->question].insert(n - FIRST_CONSTANT_LINE);
        } else {
            return error;
        }
    }

    return "";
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
    std::set<std::string> &files = program.preprocessed_files;  // also when the run fails, for --watch

    // Every probe is asked again when one has no answer, so the cache lists the files of each answer it holds.
    if (!modules.empty() && !read_kept(cache, key, texts, kept, files)) {
        int errors_before = error_count();  // the probe reports errors only when it fails, so each stops it

        if (!run_kept_probe(cmd, c_dir, texts, first_conditional(*modules[0])->loc, kept, files)) {
            stop_since(errors_before);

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
        report_u8_literals(*module);
    }

    return ok;
}

std::vector<EnumAnswer> probe_enum_types(Program &program, const CcCommand &cmd, const std::string &c_dir,
                                         const std::vector<EnumQuestion> &questions, std::set<std::string> &kept) {
    std::string cache = c_dir + "/" + ENUM_CACHE_FILE;
    std::string key = cache_key(program, cmd);
    std::map<std::string, std::string> cached;  // each verdict of the cache by its digest
    std::vector<EnumAnswer> answers(questions.size());
    std::vector<std::string> digests(questions.size());
    std::vector<EnumFile> files;
    std::map<std::string, size_t> filling;  // per context, the file its next piece goes into
    std::set<size_t> asked;                  // the questions no cached answer covers
    std::vector<std::string> verdicts(questions.size());  // each answer that holds, cached or asked (verdict_answer)

    for (const std::string &line : read_cache(cache, key)) {
        cached.emplace(line.substr(0, line.find(' ')), line.substr(std::min(line.find(' ') + 1, line.size())));
    }

    // A question no context can ask has no type, and its constants none, for the reason.
    for (size_t q = 0; q < questions.size(); q++) {
        const EnumQuestion &question = questions[q];
        std::optional<std::string> context = enum_context(program, question);

        if (!context.has_value()) {
            answers[q] = untold_answer(program.types, question,
                                       question.spelling.empty()
                                           ? "an enum without a name, which no C text can name to ask the C compiler "
                                             "its underlying type"
                                           : "no module's C file reads the header that declares '" +
                                                 question.tag->name + "', after which the C compiler is asked");
            continue;
        }

        if (question.tag->def == nullptr) {
            warn_unsaved_headers({question.tag->c_place.file});
        }

        // The question as its first piece asks it, which a file's number and the place of its lines do not change.
        digests[q] = c_digest(*context + enum_piece_text(0, 0, question, 0, question.constants.size()));
        auto found = cached.find(digests[q]);

        if (found != cached.end()) {
            verdicts[q] = found->second;
        } else {
            place_enum_question(files, filling, *context, q, question.constants.size());
            asked.insert(q);
        }
    }

    std::vector<std::string> texts;

    for (size_t k = 0; k < files.size(); k++) {
        texts.push_back(files[k].context);

        for (size_t i = 0; i < files[k].pieces.size(); i++) {
            const EnumPiece &piece = files[k].pieces[i];
            texts.back() += enum_piece_text(k, i, questions[piece.question], piece.first, piece.count);
        }
    }

    std::string problem;
    std::vector<std::string> errors = files.empty() ? std::vector<std::string>{}
                                                    : syntax_errors(cmd, c_dir, ENUM_PROBE_NAME, texts, problem);
    std::vector<std::set<unsigned>> type_lines(questions.size());
    std::vector<std::set<size_t>> ints(questions.size());
    problem = problem.empty() ? read_enum_errors(errors, files, type_lines, ints) : problem;

    if (!problem.empty()) {
        warning(Loc{}, "Cove cannot tell the underlying types of enums or the types of their constants, since the C "
                       "compiler cannot be asked: " + problem + " (spec 7.4)");
    }

    for (size_t q : problem.empty() ? std::set<size_t>{} : asked) {
        answers[q] = untold_answer(program.types, questions[q], "the C compiler cannot be asked: " + problem);
    }

    for (size_t q : problem.empty() ? asked : std::set<size_t>{}) {
        verdicts[q] = asked_verdict(type_lines[q], ints[q], questions[q].constants.size());
    }

    // An answer without a type is kept too, as the run that gave it holds until the C changes.
    for (size_t q = 0; q < questions.size(); q++) {
        if (!verdicts[q].empty()) {
            answers[q] = verdict_answer(program.types, questions[q], verdicts[q]);
            kept.insert(digests[q] + " " + verdicts[q]);
        }
    }

    if (!key.empty() && !files.empty()) {
        write_cache(cache, key, std::vector<std::string>(kept.begin(), kept.end()));
    }

    return answers;
}

std::string c_target(const CcCommand &cmd, const std::string &cache_dir, std::string &problem) {
    problem.clear();
    std::string key = command_key(cmd);
    std::string path = cache_dir + "/" + key;
    std::vector<std::string> cached = cache_dir.empty() ? std::vector<std::string>{} : read_cache(path, key);

    if (cached.size() == 1 && !cached[0].empty()) {
        return cached[0];
    }

    std::vector<std::string> argv = cmd.cc;
    argv.insert(argv.end(), cmd.cflags.begin(), cmd.cflags.end());
    argv.emplace_back(DUMP_MACHINE_FLAG);
    std::string out;
    std::string err;
    int status = run_captured(argv, out, err);
    std::string triple = out.substr(0, out.find('\n'));
    std::string cc = join_path(cmd.cc, " ");

    if (status == -1) {
        problem = "the C compiler '" + cc + "' could not be started: " + err;
    } else if (status != 0 || triple.empty()) {
        problem = "the C compiler '" + cc + " " + DUMP_MACHINE_FLAG + "' " +
                  (status != 0 ? "failed (" + ending_text(status) + ")" : "printed no target");
    } else if (!cache_dir.empty()) {
        write_cache(path, key, {triple});
    }

    return problem.empty() ? triple : "";
}

} // namespace cove
