// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_reader.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <ranges>

#include "lex/lexer.h"
#include "parse/parser.h"
#include "support/diag.h"

namespace cove {

namespace {

/** True for a flag that defines or undefines a macro, `-DBUF=64` or `-U NDEBUG`, which command_line_source reads. */
bool is_macro_flag(const std::string &flag) {
    return flag.starts_with("-D") || flag.starts_with("-U");
}

/**
 * What clang's command-line buffer amounts to for the -D and -U flags of `cflags`, after `#line 1 "<command line>"`:
 * for each name they name, in the order of its first flag, an `#undef` when a -U flag names it, which removes a
 * predefined macro too, then the `#define` of its last -D flag unless a -U flag follows that one, so that the text
 * defines each macro once, as the flags leave it (spec 2.4); empty for no such flag. A flag's value is joined, `-DX=1`,
 * or the next argument, `-D X=1`; `=` ends the name, a name followed by `(` keeps its parameter list, and a name
 * without `=` is defined as 1, as clang does.
 */
std::string command_line_source(const std::vector<std::string> &cflags) {
    struct Flags {
        bool undefined = false;  // a -U flag names it
        std::string definition;  // the `#define` of its last -D flag, or empty after a -U flag
    };

    std::vector<std::string> names;      // in the order of their first flag
    std::map<std::string, Flags> flags;  // by name

    for (size_t i = 0; i < cflags.size(); ++i) {
        bool define = cflags[i].starts_with("-D");
        std::string value = !is_macro_flag(cflags[i])  ? ""
                            : cflags[i].size() > 2     ? cflags[i].substr(2)
                            : i + 1 < cflags.size()    ? cflags[++i]
                                                       : "";
        size_t equals = value.find('=');
        std::string head = value.substr(0, equals);  // the name with its parameter list
        std::string name = head.substr(0, head.find('('));

        if (name.empty()) {
            continue;
        }

        if (!flags.contains(name)) {
            names.push_back(name);
        }

        Flags &named = flags[name];
        named.undefined = named.undefined || !define;
        named.definition = !define ? ""
                           : "#define " + head + " " + (equals == std::string::npos ? "1" : value.substr(equals + 1));
    }

    std::string source;

    for (const std::string &name : names) {
        const Flags &named = flags.at(name);
        source += (named.undefined ? "#undef " + name + "\n" : "") +
                  (named.definition.empty() ? "" : named.definition + "\n");
    }

    return source.empty() ? "" : "#line 1 \"<command line>\"\n" + source;
}

/** The headers of a module's C file as C: per line of `lines`, a `#line` naming its `import c`, then the `#include`. */
std::string headers_source(const std::vector<CHeaderLine> &lines) {
    std::string source;

    for (const CHeaderLine &line : lines) {  // LINES_PER_HEADER lines each
        const Import &import = *line.import;
        source += "#line " + std::to_string(import.loc.line()) + " \"" + import.loc.file->path + "\"\n";
        source += "#include \"" + import.header + "\"\n";
    }

    return source;
}

/** Whether `token` is a preprocessor line that libclang decides: a conditional or an `#error` (spec 2.4). */
bool is_decided(const Token &token) {
    return token.kind == TokenKind::Directive &&
           (is_conditional_directive(token.text) || directive_name(token.text) == "error");
}

/**
 * The question which lines `module`'s conditionals keep: each of its decided directives, at its column, then a marker,
 * the declaration of KEPT_MARKER with the directive's index in Module::directive_lines, which exists where the lines
 * after the directive are kept. A `#pragma`, which only a function body takes, and a `#warning` decide nothing and are
 * left out.
 *
 * @param placed - put each directive on its own line of the file, so that errors have their places and `__LINE__` its
 * value, by empty lines, as a `#line` among skipped lines does nothing. A directive on the line after another leaves
 * no line for a marker, nor any between them to keep.
 */
std::string conditionals_question(const Module &module, bool placed) {
    std::string text;
    std::string marker;  // of the directive before
    uint32_t line = 1;   // where the text goes on, if placed
    size_t index = 0;

    for (const Token &token : module.tokens) {
        if (is_decided(token)) {
            if (!placed || line < token.loc.line()) {
                text += marker;
                line += marker.empty() ? 0 : 1;
            }

            text.append(placed ? token.loc.line() - line : 0, '\n');
            text += std::string(token.loc.col() - 1, ' ') + std::string(token.text) + "\n";
            line = module.directive_lines[index].second + 1;
            marker = "extern int " + std::string(KEPT_MARKER) + std::to_string(index) + "__;\n";
        }

        index += token.kind == TokenKind::Directive ? 1 : 0;
    }

    return text + marker;
}

} // namespace

HeaderReader::HeaderReader(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir)
    : _program(program), _types(program.types), _path(c_dir + "/" + HEADERS_FILE),
      _command_line(command_line_source(cflags)),
      _command_lines(static_cast<unsigned>(std::ranges::count(_command_line, '\n'))) {
    // A debug information flag changes only the object code, so it is left out, of the cache key too. A macro
    // flag is a line of the in-memory file, so its macro has a place, tokens and a type as a header's has.
    for (size_t i = 0; i < cflags.size(); ++i) {
        if (is_macro_flag(cflags[i])) {
            i += cflags[i].size() == 2 ? 1 : 0;  // a value of its own: `-D X=1`
        } else if (!cflags[i].starts_with("-g") && !cflags[i].starts_with("-Werror") && cflags[i] != "-w" &&
                   cflags[i] != "--no-warnings" && cflags[i] != "-pedantic-errors") {
            _args.push_back(cflags[i].c_str());
            continue;
        }

        if (!_args.empty() && std::string_view(_args.back()).starts_with("-X")) {
            _args.pop_back();  // `-Xclang` or `-Xpreprocessor`, which passed on the flag left out
        }
    }

    // No warnings, and none made errors: this file is not the generated C, which uses the headers, so the C
    // compiler gives the warnings that apply. The header parse reads one, `-Wenum-too-large`, in place of `-w`.
    _args.push_back("-w");
    _include_dirs = include_dirs(cflags);

    // libclang's driver searches CPATH's directories after the -I ones, C_INCLUDE_PATH's as system ones.
    for (const char *variable : {"CPATH", "C_INCLUDE_PATH"}) {
        const char *value = std::getenv(variable);

        for (auto dir : std::views::split(std::string_view(value == nullptr ? "" : value), ':')) {
            _include_dirs.emplace_back(dir.empty() ? "." : std::string_view(dir.begin(), dir.end()));
        }
    }

    name_unsaved_headers();

    // Every program and check shares the cache; without a home for it, it goes with the generated C.
    std::string shared = cache_dir();
    _cache_dir = shared.empty() ? c_dir : shared;
    _key = flags_key({_args.begin(), _args.end()}, _command_line);
    _headerless.digest = context_digest(_command_line, _headerless);
}

/**
 * The `import c` lines of `module`'s C file (Program::c_headers), with in `key` the text that tells that file from
 * others: its headers, then the command-line lines, which Cove's `-D_DEFAULT_SOURCE` gives every file. A
 * module's own preprocessor lines are no part of it (spec 2.4).
 */
std::vector<CHeaderLine> HeaderReader::context(const Module &module, std::string &key) const {
    std::vector<CHeaderLine> lines = _program.c_headers(module.component);

    // Strict visibility applies to the source root's modules only, so a library reads its headers the same way in
    // every program (spec 2.4). No header name is empty, so a key starting with an empty line is a strict parse's.
    key = _program.strict_c_visibility && module.in_source_root ? "\n" : "";

    for (const CHeaderLine &line : lines) {
        key += line.import->header + "\n";
    }

    key += _command_line;

    return lines;
}

/** The text libclang reads as a module's C file: the command-line lines, then per header of `lines` a `#line` and its
 * `#include`. */
std::string HeaderReader::context_source(const std::vector<CHeaderLine> &lines) const {
    return _command_line + headers_source(lines);
}

/**
 * Name each text `--unsaved` gave a file that is no Cove source, as a C header the editor holds unsaved, as each `-I`,
 * `CPATH` or `C_INCLUDE_PATH` directory under which it lies spells it, which is the name libclang gives the saved file
 * it finds there; by its own path when none does.
 */
void HeaderReader::name_unsaved_headers() {
    for (const std::string &path : unsaved_paths()) {
        size_t named = _unsaved.size();

        for (const std::string &dir : path.ends_with(".cove") ? std::vector<std::string>{} : _include_dirs) {
            std::error_code ec;
            std::filesystem::path relative =
                std::filesystem::path(path).lexically_relative(std::filesystem::weakly_canonical(dir, ec));

            if (!dir.empty() && !relative.empty() && *relative.begin() != "..") {
                _unsaved.emplace_back((std::filesystem::path(dir) / relative).string(), unsaved_text(path));
            }
        }

        if (_unsaved.size() == named && !path.ends_with(".cove")) {
            _unsaved.emplace_back(path, unsaved_text(path));
        }
    }
}

/** What a parse gives libclang in place of files: `source`, the in-memory C file, then name_unsaved_headers' texts. */
std::vector<CXUnsavedFile> HeaderReader::unsaved_c_files(const std::string &source) const {
    std::vector<CXUnsavedFile> files = {{_path.c_str(), source.data(), source.size()}};

    for (const auto &[name, text] : _unsaved) {
        files.push_back({name.c_str(), text->data(), static_cast<unsigned long>(text->size())});
    }

    return files;
}

/** The parse of `source` as the in-memory C file with the flags `args`; null when libclang cannot parse with them. */
Unit HeaderReader::parse_unit(const Index &index, const std::string &source, const std::vector<const char *> &args,
                              unsigned options) const {
    std::vector<CXUnsavedFile> files = unsaved_c_files(source);
    CXTranslationUnit unit = nullptr;
    clang_parseTranslationUnit2(index.get(), _path.c_str(), args.data(), static_cast<int>(args.size()), files.data(),
                                static_cast<unsigned>(files.size()), options, &unit);

    return Unit(unit);
}

/**
 * Parse `source`, the C file of one header line, as read_alone reads it: with the build's flags, the preprocessing
 * record and no function bodies, in `index`; null when it does not compile, with libclang's first error in `error`.
 */
Unit HeaderReader::alone_unit(const Index &index, const std::string &source, std::string &error) const {
    unsigned options = CXTranslationUnit_DetailedPreprocessingRecord | CXTranslationUnit_SkipFunctionBodies;
    Unit unit = parse_unit(index, source, _args, options);
    error = unit == nullptr ? UNPARSED_FLAGS : "";

    return unit != nullptr && report_header_errors(unit.get(), nullptr, &error) ? std::move(unit) : nullptr;
}

/**
 * What `line`'s header declares read alone, after the command line only, once a run per header (_alone): libclang's
 * first error when it does not compile so, else each name and tag its files declare, with whether one it reaches
 * through private files declares it, and each macro they leave defined. A first parse lists the macros its files
 * define; a second with an `#ifdef` per macro after the header tells which are still defined, and where (spec 2.4).
 */
const AloneRead &HeaderReader::read_alone(const CHeaderLine &line) {
    auto [found, is_new] = _alone.try_emplace(line.import->header);
    AloneRead &out = found->second;

    if (!is_new) {
        return out;
    }

    Index index(clang_createIndex(0, 0));
    std::string source = context_source({line});
    Unit unit = alone_unit(index, source, out.error);

    if (unit != nullptr) {
        source += defined_probes(unit.get(), clang_getFile(unit.get(), _path.c_str()));
        unit.reset();
        unit = alone_unit(index, source, out.error);
    }

    if (unit != nullptr) {
        UnitReader(*this, unit.get()).read_alone_keys(line, out);
    }

    return out;
}

/** Parse a module's C file, `lines`, into `out` and its record (UnitReader::read_headers); false after its errors. */
bool HeaderReader::parse(const std::vector<CHeaderLine> &lines, bool strict, Context &out) {
    std::string source = context_source(lines);
    std::vector<const char *> args = _args;
    args.back() = "-Wsystem-headers";  // in place of `-w`, so that -Wenum-too-large tells its enums (tag_of)
    args.push_back("-Wenum-too-large");
    Index index(clang_createIndex(0, 0));
    // Bodies too, so that what a header's `inline` function uses counts for its line's reliance (read_reliance).
    Unit unit = parse_unit(index, source, args, CXTranslationUnit_DetailedPreprocessingRecord);

    if (unit == nullptr) {
        error_general(UNPARSED_FLAGS);

        return false;
    }

    UnitReader reader(*this, unit.get());
    ContextRecord record;

    if (!reader.read_headers(lines, strict, index, source, out, record)) {
        return false;
    }

    // Its section lists the files its parse read, and `<assert.h>`'s when it has a system header's assert.
    for (const std::string &read : out.files) {
        record.files.emplace(read, file_digest(read));
    }

    for (const std::string &read : record.asserts ? _assert_files : std::vector<std::string>{}) {
        record.files.emplace(read, file_digest(read));
    }

    // A file whose lookups its text does not tell keeps the C file out of the cache (_unknown_lookups).
    record.looks = looks_of(lines, record);
    record.found = found_digest(record.looks, _include_dirs);
    record.parsed = true;
    record.cached = std::ranges::none_of(record.files | std::views::keys,
                                         [&](const auto &read) { return _unknown_lookups.contains(read); });
    seal(out, record, reader.drafts());
    _records.emplace(&out, std::move(record));

    return true;
}

/**
 * Set Program::c_assert_file, once a run, to the file that defines the macro `assert` in effect after `#include
 * <assert.h>` with this reader's flags, as place_of names it, which, when it is a system header, is the C
 * implementation's (spec 7.4); empty when there is none. The files that parse reads join the files of each cache section
 * whose C file has a system `assert` (parse), so that an edit of them reads that C file again.
 */
void HeaderReader::find_assert_file() {
    if (std::exchange(_assert_read, true)) {
        return;
    }

    Index index(clang_createIndex(0, 0));

    if (Unit unit = parse_unit(index, _command_line + "#include <assert.h>\n", _args,
                               CXTranslationUnit_DetailedPreprocessingRecord)) {
        std::vector<CXCursor> tops = top_level(unit.get());

        // The last definition, as a header may define it again.
        for (CXCursor macro : of_kind(tops, CXCursor_MacroDefinition)) {
            bool named = take(clang_getCursorSpelling(macro)) == "assert";
            _program.c_assert_file = named ? place_of(macro).file : _program.c_assert_file;
        }

        const std::set<std::string> files = note_unit(unit.get(), tops, entries_of(unit.get()));
        _assert_files.assign(files.begin(), files.end());
    }
}

/** The reader of a check's C files, which CReader keeps for the questions after the headers. */
struct CReader::State {
    HeaderReader reader;

    State(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir)
        : reader(program, cflags, c_dir) {}
};

CReader::CReader(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir)
    : _state(std::make_unique<State>(program, cflags, c_dir)), _program(program) {}

CReader::~CReader() = default;

const MacroAnswer &CReader::ask(const Module &module, const CQuestion &question) {
    return _state->reader.ask(module, question);
}

bool CReader::decide_lines(Module &module) {
    auto first = std::ranges::find_if(module.tokens, is_decided);

    if (first == module.tokens.end()) {
        return true;
    }

    HeaderReader &reader = _state->reader;
    CQuestion question{CQuestion::Kind::Conditionals, conditionals_question(module, false)};
    question.lasting = reader.note_own_tests(question.text);
    bool reads_line = std::ranges::any_of(c_identifiers(question.text), [&](std::string_view name) {
        return names_through(module, std::string(name)).contains("__LINE__");
    });
    const MacroAnswer *answer = reads_line ? nullptr : &ask(module, question);

    if (answer == nullptr || !answer->problem.empty()) {
        answer = &ask(module, {.kind = question.kind, .text = conditionals_question(module, true), .lasting = false});
    }

    if (!answer->problem.empty()) {
        int errors_before = error_count();

        for (const MacroAnswer::Error &each : answer->errors) {
            error(module.file->path, each.line, each.column, each.text);
        }

        if (answer->errors.empty()) {
            error(first->loc, "Cove needs libclang to tell which lines '#if' keeps, and libclang reports: " +
                                  answer->problem + " (spec 2.4)");
        }

        stop_since(errors_before);

        return false;
    }

    std::vector<bool> kept;

    for (const Token &token : module.tokens) {
        if (is_decided(token)) {
            kept.push_back(kept.size() < answer->kept.size() && answer->kept[kept.size()] == '1');
        } else if (token.kind == TokenKind::Directive) {
            kept.push_back(kept.empty() || kept.back());  // the lines after a `#pragma` are as those before it
        }
    }

    drop_skipped_lines(module, kept);

    return true;
}

std::string CReader::lookups() const {
    return _state->reader.lookups();
}

std::set<std::string> CReader::unknown_lookup_dirs() const {
    return _state->reader.unknown_lookup_dirs();
}

std::string CReader::found(const std::string &lookups) {
    return _state->reader.found(lookups);
}

bool CReader::read_kept(const std::string &key, std::string &text) const {
    return _state->reader.read_kept(key, text);
}

void CReader::keep(const std::string &key, const std::string &text) {
    _state->reader.keep(key, text);
}

void CReader::free_parses() {
    _state->reader.free_questions();
}

void CReader::save() {
    _state->reader.save_answers();
}

bool CReader::read() {
    Program &program = _program;
    HeaderReader &reader = _state->reader;

    for (const auto &module : program.modules) {
        if (!reader.read_exports(*module)) {
            return false;
        }
    }

    // Every macro of every module's C file (mock_refusal, the checker's member rule), and every
    // name and tag one declares, and the predefined macros (check_c_names).
    auto identify = [&](std::string_view key) { program.c_identifiers.insert(key.substr(key.find(' ') + 1)); };

    for (const CDeclarations &part : program.c_parts | std::views::values) {
        for (const std::string &name : part.macros | std::views::keys) {
            program.c_macros.insert(name);
        }

        part.each_key(identify);
    }

    program.predefined_macros.each_key(identify);

    // A module also passes on what the import lines its export lines name pass on: all of a module's, or the names a
    // list gives (spec 2.2). A module passed on may still gain names from its own export lines, so repeat until no
    // module gains any. `c_listed` gathers, the same way, what each module passes on by a list.
    for (bool grew = true; grew;) {
        grew = false;

        for (const auto &module : program.modules) {
            for (const Import &import : module->imports.imports) {
                grew = merge_reexported(*module, import) || grew;
                grew = add_listed(*module, import) || grew;
            }
        }
    }

    reader.save_cache();

    return true;
}

} // namespace cove
