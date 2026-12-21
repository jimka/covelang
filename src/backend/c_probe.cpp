// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "backend/c_probe.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>

#include "backend/c_printer.h"
#include "backend/emit_c.h"
#include "parse/parser.h"
#include "sema/c_headers.h"
#include "support/diag.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

/** The cache of decide_conditionals in the generated C's directory; see write_kept. */
constexpr const char *KEPT_CACHE_FILE = "cove-c-kept.cache";

/**
 * What any answer of libclang depends on besides its input: reader_identity, which changes with an upgrade that may add
 * builtins, and the flags, which may define macros.
 */
std::string command_key(const CcCommand &cmd) {
    std::string key = reader_identity();

    for (const std::string &flag : cmd.cflags) {
        key += flag + "\n";
    }

    return text_digest(key);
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
 * The first of `module`'s own preprocessor lines that libclang decides, a conditional or an `#error`, which stops the
 * build where it applies (spec 2.4); or null.
 */
const Token *first_decided(const Module &module) {
    auto decided = [](const Token &token) {
        return token.kind == TokenKind::Directive &&
               (is_conditional_directive(token.text) || directive_name(token.text) == "error");
    };
    auto found = std::ranges::find_if(module.tokens, decided);

    return found != module.tokens.end() ? &*found : nullptr;
}

/**
 * The probe decide_conditionals asks libclang for `module`: the prelude, its C file's `import c` headers, then each of
 * its own preprocessor lines at its place (directive_chunks), where libclang reports an error, and an empty line, whose
 * line in the text goes into `lines`; the lines after a directive are kept when no range libclang skips holds it.
 */
std::string kept_probe(const Program &program, const Module &module, std::vector<unsigned> &lines) {
    std::string text = c_prelude() + headers_source(program.c_headers(module.component));

    for (const std::string &chunk : directive_chunks(module)) {
        text += chunk;
        lines.push_back(static_cast<unsigned>(std::ranges::count(text, '\n')) + 1);
        text += "\n";
    }

    return text;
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

    // A file the editor holds unsaved is read by its saved text in files_digest, so its answer is asked again.
    unchanged = unchanged && std::ranges::none_of(paths, [](auto &file) { return unsaved_text(file) != nullptr; });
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

/** Write read_kept's cache file: `files` and each answer of `texts`; nothing while a file has an unsaved text. */
void write_kept(const std::string &path, const std::string &key, const std::vector<std::string> &texts,
                const std::vector<std::vector<bool>> &kept, const std::set<std::string> &files) {
    if (std::ranges::any_of(files, [](const std::string &file) { return unsaved_text(file) != nullptr; })) {
        return;
    }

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

/**
 * The question whether C knows `name` in a module's C file (spec 2.4): an identifier that no macro names is used in
 * `__typeof__`, which takes a value or a type. clang rejects a builtin there with BUILTIN_NOT_CALLED, and a library
 * function no header declares, as `memcpy`, as an undeclared call. A keyword clang knows as a builtin, as
 * `__builtin_offsetof`, gets the same problem from an `#error`; a macro or another keyword asks nothing.
 */
std::string name_question(const std::string &name) {
    std::string unnamed = "!defined(" + name + ")";

    return "#if " + unnamed + " && __is_identifier(" + name + ")\n" +
           "void __cove_name__(void) { __typeof__(" + name + ") *__cove_use__; }\n" + "#elif " + unnamed +
           " && __has_builtin(" + name + ")\n#error " + BUILTIN_NOT_CALLED + "\n#endif\n";
}

} // namespace

std::vector<std::unordered_map<std::string, CAnswer>> probe_c_names(Program &program,
                                                                   const std::vector<std::vector<std::string>> &names) {
    std::vector<std::unordered_map<std::string, CAnswer>> answers(names.size());

    for (size_t m = 0; m < names.size(); m++) {
        for (const std::string &name : names[m]) {
            const MacroAnswer &asked = program.c_reader->ask(*program.modules[m], name_question(name), {});
            const std::string &problem = asked.problem;
            CAnswer answer = problem.empty()                  ? CAnswer::Known
                             : problem == BUILTIN_NOT_CALLED ? CAnswer::Builtin
                             : problem == UNPARSED_FLAGS     ? CAnswer::CannotTell
                                                             : CAnswer::Unknown;
            program.c_names_problem = answer == CAnswer::CannotTell ? problem : program.c_names_problem;
            answers[m][name] = answer;

            if (asked.note.starts_with(INCLUDE_HEADER)) {  // clang names the header of a C library function
                size_t start = INCLUDE_HEADER.size();
                program.c_library_headers[name] = asked.note.substr(start, asked.note.find('>') - start);
            }
        }
    }

    return answers;
}

bool decide_conditionals(Program &program, CReader &reader, const CcCommand &cmd, const std::string &c_dir) {
    std::vector<Module *> modules;
    std::vector<std::string> texts;
    std::vector<std::vector<unsigned>> lines;
    std::vector<std::vector<bool>> kept;

    for (const auto &module : program.modules) {
        if (first_decided(*module) != nullptr) {
            modules.push_back(module.get());
            texts.push_back(kept_probe(program, *module, lines.emplace_back()));
            kept.emplace_back(module->directive_lines.size(), false);
        }
    }

    std::string cache = c_dir + "/" + KEPT_CACHE_FILE;
    std::string key = command_key(cmd);
    std::set<std::string> &files = program.preprocessed_files;  // also when a parse fails, for --watch

    // Every probe is asked again when one has no answer, so the cache lists the files of each answer it holds.
    if (!modules.empty() && !read_kept(cache, key, texts, kept, files)) {
        int errors_before = error_count();  // a parse reports errors only when it fails, so each stops it

        for (size_t k = 0; k < modules.size(); k++) {
            if (!reader.kept_lines(texts[k], lines[k], first_decided(*modules[k])->loc, kept[k], files)) {
                stop_since(errors_before);

                return false;
            }
        }

        write_kept(cache, key, texts, kept, files);
    }

    for (size_t k = 0; k < modules.size(); k++) {
        drop_skipped_lines(*modules[k], kept[k]);
    }

    return true;
}

EnumAnswer enum_underlying(Program &program, const EnumQuestion &question) {
    const TagDecl &def = *question.tag->def;
    std::string attrs = attributes_text(def.attrs);
    std::string text = question.head + "typedef enum " + attrs + (attrs.empty() ? "{" : " {");

    for (size_t j = 0; j < question.values.size(); j++) {
        std::string value = question.values[j].empty() ? "" : " = " + question.values[j];
        text += (j == 0 ? " __cove_e" : ", __cove_e") + std::to_string(j) + "__" + value;
    }

    // `underlying` is a value of the enum's underlying type: a pointer to an enum is compatible only with a pointer to
    // its underlying type, one of the integer types C23 6.7.3.3 lets an enum be compatible with that are not
    // bit-precise, from `bool` to `unsigned __int128`. The answer is that type where the constants are `int`, and a
    // pointer to it where they have the enum's type.
    std::string underlying = "_Generic((__cove_enum__ *)0";

    for (auto kind = static_cast<int>(BuiltinKind::Bool); kind <= static_cast<int>(BuiltinKind::UnsignedInt128);
         kind++) {
        std::string type(builtin_spelling(static_cast<BuiltinKind>(kind), Spelling::C));
        underlying += ", " + type + " *: (" + type + ")0";
    }

    underlying += ")";
    text += " } __cove_enum__;\nvoid __cove_value__(void) { __typeof__((_Generic(__cove_e0__, int: " + underlying +
            ", default: (__typeof__(" + underlying + ") *)0))) *__cove_result__; }\n";
    const MacroAnswer &answer = program.c_reader->ask(*question.module, text, question.tags, nullptr, true);
    const SemType *type = answer.problem.empty() ? answer.value : nullptr;  // an error's recovery is no answer
    bool enum_typed = type != nullptr && type->kind == SemKind::Pointer;
    const std::string &name = question.tag->name;

    if (type != nullptr) {
        return {.underlying = enum_typed ? type->base : type, .enum_typed_constants = enum_typed};
    }

    return {.underlying = answer.problem == ENUM_TOO_LARGE
                              ? program.types.too_large_enum(name)
                              : program.types.untold("libclang gives no underlying type of '" + name + "': " +
                                                     answer.problem)};
}

} // namespace cove
