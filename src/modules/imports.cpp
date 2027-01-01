// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "modules/imports.h"

#include <algorithm>
#include <array>
#include <ranges>
#include <string_view>
#include <tuple>

#include "lex/lexer.h"
#include "support/diag.h"

namespace cove {

namespace {

/** The comparisons a package requirement may use, those pkg-config reads (spec 2.4). */
constexpr auto PACKAGE_COMPARISONS = std::to_array<std::string_view>({">=", "<=", "=", "!=", "<", ">"});

/** True if `word` can be a requirement's name or version: not empty, and no space, tab, ',' or comparison character. */
bool is_requirement_word(std::string_view word) {
    return !word.empty() && word.find_first_of(" \t,<>=!") == std::string_view::npos;
}

/** True if `text` is a package name, or a name, a comparison and a version separated by single spaces (spec 2.4). */
bool is_package_requirement(std::string_view text) {
    size_t first = text.find(' ');

    if (first == std::string_view::npos) {
        return is_requirement_word(text);
    }

    size_t second = text.find(' ', first + 1);

    // `second` is tested first, since substr(npos + 1) would be substr(0), the whole text.
    return second != std::string_view::npos && is_requirement_word(text.substr(0, first)) &&
           std::ranges::count(PACKAGE_COMPARISONS, text.substr(first + 1, second - first - 1)) == 1 &&
           is_requirement_word(text.substr(second + 1));
}

/**
 * Parses `import` statements from the start of a file, pulling tokens lazily.
 *
 * Grammar (spec 2):
 *     import c "header.h" [{ name (, name)* [,] }] [link "name" (, "name")*] [pkg "name" (, "name")*] ;
 *     import seg (:: seg)* [as alias] [{ (name [as alias] (, name [as alias])* [,] | *) }] ;
 * then the export lines (spec 2.2):
 *     export seg (:: seg)* ;
 *     export c "header.h" ;
 *     export { [seg ::] name (, [seg ::] name)* [,] } ;
 *
 * `export import …`, the earlier form, is read as its import line, with an error that gives the export line it means
 * (legacy_export).
 */
class ImportScanner {
public:
    explicit ImportScanner(const SourceFile &file) : _lexer(file, 0, &_records) {
        _tok = _lexer.next();
    }

    /** Parse every leading import and export line into `out`. Throws FatalError on malformed input. */
    void scan(ImportSection &out) {
        bool after_export = false;

        while (_tok.is("import") || _tok.is("export")) {
            if (_tok.is("export") && !peek().is("import")) {
                out.exports.push_back(parse_export());
                after_export = true;
                out.end = out.exports.back().end.offset + 1;

                continue;
            }

            if (after_export) {
                error(_tok.loc, "imports come before export lines (spec 2.1)");
            }

            out.imports.push_back(parse_import());
            out.end = out.imports.back().end.offset + 1;
        }

        out.words = std::move(_words);
        out.comments = std::move(_records.comments);
    }

private:
    Import parse_import() {
        Import import;
        import.loc = _tok.loc;
        bool is_export = _tok.is("export");

        if (is_export) {
            advance();
        }

        _words.push_back(_tok);
        advance();

        if (at_c_header()) {
            parse_c_header(import);
        } else {
            parse_module_import(import);
        }

        import.end = _tok.loc;
        expect(";", "after import");

        if (is_export) {
            error(import.loc, "'export import' is no longer Cove: drop 'export' here and add '" +
                                  legacy_export(import).text() + ";' after the imports (spec 2.2)");
        }

        return import;
    }

    /** The export line an `export import` line meant: its module or header whole, else its list (spec 2.2). */
    static Export legacy_export(const Import &import) {
        Export line;

        if (import.kind == ImportKind::CHeader) {
            line.kind = ExportKind::CHeader;
            line.header = import.header;
        } else if (import.names.empty()) {
            line.path = import.path;
        } else {
            line.kind = ExportKind::List;

            // A renamed entry is reached by its own name through the module's binding (spec 2.2).
            for (const ImportedName &name : import.names) {
                line.names.push_back({name.binding != name.name ? import.binding : "", {}, name.name, {}});
            }
        }

        return line;
    }

    /** Parse an export line, `export a::b;`, `export c "h";` or `export { n, m::k };` (spec 2.2). */
    Export parse_export() {
        Export line;
        line.loc = _tok.loc;
        _words.push_back(_tok);
        advance();

        if (at_c_header()) {
            line.kind = ExportKind::CHeader;
            _words.push_back(_tok);
            advance();
            line.header = expect_plain_string("a plain \"header.h\" string after 'export c'");
            reject_import_clause("link");
            reject_import_clause("pkg");
        } else if (_tok.is("{")) {
            line.kind = ExportKind::List;
            parse_export_list(line);
        } else {
            parse_path(line.path, line.path_locs, false);
        }

        line.end = _tok.loc;
        expect(";", "after export line");

        return line;
    }

    /** Report and skip a `link` or `pkg` clause after `export c "h"`: it belongs on the import line (spec 2.2). */
    void reject_import_clause(const char *keyword) {
        if (_tok.kind == TokenKind::Identifier && _tok.text == keyword) {
            error(_tok.loc,
                  std::string("'") + keyword + "' belongs on the 'import c' line, not on 'export c' (spec 2.2)");
            std::vector<std::string> skipped;
            parse_name_strings(keyword, "a name string", skipped);
        }
    }

    /** Parse the entries of an export list, `n` or `m::n` each (spec 2.2). */
    void parse_export_list(Export &line) {
        Loc open = _tok.loc;
        advance();

        if (_tok.is("}")) {
            error(open, "an empty export list passes nothing on (spec 2.2)");
        }

        while (!_tok.is("}")) {
            if (_tok.is("*")) {
                error(_tok.loc,
                      "'*' cannot be listed after 'export'; 'export a::b;' passes a module on whole (spec 2.2)");
                advance();
            } else {
                parse_export_entry(line);
            }

            if (!_tok.is(",")) {
                break;
            }

            advance();
        }

        expect("}", "to close the export list");
    }

    /** Parse one export list entry, `n` or `m::n`, with the errors of a name it cannot list (spec 2.2). */
    void parse_export_entry(Export &line) {
        ExportedName &entry = line.names.emplace_back();
        entry.loc = _tok.loc;
        entry.name = expect_identifier("name", false);

        if (_tok.is("::")) {
            advance();
            entry.qualifier = std::move(entry.name);
            entry.qualifier_loc = entry.loc;
            entry.loc = _tok.loc;
            entry.name = expect_identifier("name", false);
        }

        if (entry.name.starts_with("__")) {
            error(entry.loc, "a listed name may not contain '__' (spec 3.6); 'export c \"h\";' passes on the '__' "
                             "names its 'import c' line lists (spec 2.4)");
        } else {
            check_declared_name(entry.name, entry.loc);
        }

        if (_tok.kind == TokenKind::Identifier && _tok.text == "as") {
            error(_tok.loc,
                  "an export list cannot rename with 'as': importers reach a name by its own name (spec 2.2)");
            advance();
            expect_identifier("alias", false);
        }
    }

    /** True at the `c` of `import c "h"` or `export c "h"`; a '<' follows no module path, as in C's `<stdio.h>`. */
    bool at_c_header() {
        return _tok.kind == TokenKind::Identifier && _tok.text == "c" &&
               (peek().kind == TokenKind::StringLiteral || peek().is("<"));
    }

    /** The token after the current one, read from a copy of the lexer. */
    Token peek() {
        Lexer probe = _lexer;

        return probe.next();
    }

    void parse_c_header(Import &import) {
        import.kind = ImportKind::CHeader;
        _words.push_back(_tok);
        advance();
        import.header = expect_plain_string("a plain \"header.h\" string after 'import c'");

        if (_tok.is("{")) {
            parse_name_list(import);
        }

        parse_name_strings("link", "a library name string, like \"z\", after 'link'", import.libs);
        parse_name_strings("pkg", "a package string, like \"libpng\" or \"libpng >= 1.6\", after 'pkg'",
                           import.packages, true);
    }

    /** Parse a module path, `seg (:: seg)*`, into `path` and the place of each segment; `declares` as for one. */
    void parse_path(std::vector<std::string> &path, std::vector<Loc> &path_locs, bool declares) {
        do {
            if (!path.empty()) {
                advance();
            }

            path_locs.push_back(_tok.loc);
            path.push_back(expect_identifier("module name", declares));
        } while (_tok.is("::"));
    }

    void parse_module_import(Import &import) {
        parse_path(import.path, import.path_locs, true);
        import.binding = import.path.back();
        import.binding_loc = import.path_locs.back();

        parse_alias(import.binding, import.binding_loc);

        if (_tok.is("{")) {
            parse_name_list(import);
        }
    }

    /**
     * Parse a brace list of names: for a module, each with an optional `as` alias (spec 2.5); for a C header, names
     * starting with `__` (spec 2.4).
     */
    void parse_name_list(Import &import) {
        import.list_open = _tok.loc;
        bool is_c_header = import.kind == ImportKind::CHeader;
        advance();

        while (!_tok.is("}")) {
            if (_tok.is("*")) {
                parse_wildcard(import);

                continue;
            }

            Loc loc = _tok.loc;
            std::string text = expect_identifier("name", false);

            // A C name starting with `__` gets the way to make it visible (spec 2.5); other names the usual error.
            if (!is_c_header && text.starts_with("__")) {
                error(loc, "a listed name may not contain '__' (spec 3.6); 'import c \"h\" { " + text +
                               " };' makes a C name starting with '__' visible (spec 2.4)");
            } else if (!is_c_header) {
                check_declared_name(text, loc);
            }
            ImportedName &name = import.names.emplace_back(ImportedName{text, loc, text, loc});

            if (!is_c_header) {
                parse_alias(name.binding, name.binding_loc);
            } else if (!text.starts_with("__")) {
                error(loc,
                      "only names starting with '__' can be listed after 'import c', not '" + text + "' (spec 2.4)");
            } else if (std::string unsupported = unsupported_word_error(text); !unsupported.empty()) {
                error(loc, unsupported);  // as in code, `__int128_t` and its kin (spec 7.1)
            }

            if (!_tok.is(",")) {
                break;
            }

            advance();
        }

        import.list_close = _tok.loc;
        expect("}", "to close the import list");
    }

    /** Parse `*`, the only entry of a module import's list (spec 2.5); a C header's list cannot hold it (spec 2.4). */
    void parse_wildcard(Import &import) {
        Loc loc = _tok.loc;
        advance();

        if (_tok.is(",")) {
            advance();
        }

        if (import.kind == ImportKind::CHeader) {
            error(loc, "'*' cannot be listed after 'import c'; list the names starting with '__' (spec 2.4)");
        } else if (!import.names.empty() || !_tok.is("}")) {
            error(loc, "'*' must be the only name in an import list (spec 2.5)");
        } else {
            import.is_wildcard = true;
            import.wildcard_loc = loc;
        }
    }

    /** Parse an optional `as alias`, which replaces `binding` and `binding_loc` (spec 2.5). */
    void parse_alias(std::string &binding, Loc &binding_loc) {
        if (_tok.kind == TokenKind::Identifier && _tok.text == "as") {
            _words.push_back(_tok);
            advance();
            binding_loc = _tok.loc;
            binding = expect_identifier("alias", true);
        }
    }

    /**
     * Parse an optional `keyword "name" (, "name")*` clause into `names`; `what` describes a name in the error. With
     * `requirements`, each string must be a package requirement (spec 2.4).
     */
    void parse_name_strings(const char *keyword, const char *what, std::vector<std::string> &names,
                            bool requirements = false) {
        if (_tok.kind != TokenKind::Identifier || _tok.text != keyword) {
            return;
        }

        _words.push_back(_tok);

        do {
            advance();
            Loc loc = _tok.loc;
            names.push_back(expect_plain_string(what));

            if (requirements && !is_package_requirement(names.back())) {
                error(loc, "'" + names.back() +
                               "' is not a package requirement: write a package name, like \"libpng\", or a name, a "
                               "comparison (>=, <=, =, !=, < or >) and a version, separated by single spaces, like "
                               "\"libpng >= 1.6\" (spec 2.4)");
            }
        } while (_tok.is(","));
    }

    /** Consume an identifier; one this import declares (`declares`) is reported if it contains `__` (spec 3.6). */
    std::string expect_identifier(const char *what, bool declares) {
        if (_tok.kind != TokenKind::Identifier) {
            fatal(_tok.loc, std::string("expected ") + what + " in import");
        }

        std::string text(_tok.text);

        if (declares) {
            check_declared_name(text, _tok.loc);
        }

        advance();

        return text;
    }

    /** Consume a non-empty string literal and return its text without the quotes. */
    std::string expect_plain_string(const char *what) {
        if (_tok.text.size() < 3 || _tok.text.front() != '"') {
            fatal(_tok.loc, std::string("expected ") + what);
        }

        std::string text(_tok.text.substr(1, _tok.text.size() - 2));
        advance();

        return text;
    }

    void expect(const char *punct, const char *context) {
        if (!_tok.is(punct)) {
            fatal(_tok.loc, std::string("expected '") + punct + "' " + context);
        }

        advance();
    }

    void advance() {
        _tok = _lexer.next();
    }

    LexRecords _records;  // before the lexer, which fills it
    Lexer _lexer;
    Token _tok;
    std::vector<Token> _words;  // ImportSection::words, kept as the scan reads them
};

/** The import line of `section` that `matches` accepts, or null. */
template <typename Matches> Import *find_import(ImportSection &section, const Matches &matches) {
    auto found = std::ranges::find_if(section.imports, matches);

    return found == section.imports.end() ? nullptr : &*found;
}

/**
 * Attach `export a::b;` or `export c "h";` to the import line of the same path or header, and mark it passed on whole,
 * or report what to write (spec 2.2).
 */
void attach_whole(ImportSection &section, Export &line) {
    auto same = [&](const Import &each) { return each.path == line.path && each.header == line.header; };

    if (Import *import = find_import(section, same)) {
        import->passes_whole = true;
        line.import = import;

        return;
    }

    if (line.kind == ExportKind::CHeader) {
        error(line.loc, "'" + line.header + "' is not a header this file imports; import it first: 'import c \"" +
                            line.header + "\";' (spec 2.2)");

        return;
    }

    std::string path = join_path(line.path, "::");
    std::vector<std::string> parent(line.path.begin(), line.path.end() - 1);
    auto is_parent = [&](const Import &each) { return each.kind == ImportKind::Module && each.path == parent; };

    if (const Import *import = find_import(section, is_parent)) {
        error(line.path_locs[0], "'" + path + "' is not a module this file imports; to pass on the name '" +
                                     line.path.back() + "', write 'export { " + import->binding + "::" +
                                     line.path.back() + " };' (spec 2.2)");
    } else {
        error(line.path_locs[0], "'" + path + "' is not a module this file imports; import it first: 'import " + path +
                                     ";' (spec 2.2)");
    }
}

/**
 * Attach an export list entry to the import line it passes its name on from, and add the name to that line's
 * passed_names: for `m::n` the import binding `m`, for a bare `n` the import whose list binds `n` by its own name; a
 * bare name no list binds stays unattached, a C name of the file's own headers (spec 2.2).
 */
void attach_entry(ImportSection &section, ExportedName &entry) {
    Import *import = nullptr;

    if (!entry.qualifier.empty()) {
        auto binds = [&](const Import &each) {
            return each.kind == ImportKind::Module && each.binding == entry.qualifier;
        };
        import = find_import(section, binds);

        if (import == nullptr) {
            error(entry.qualifier_loc,
                  "'" + entry.qualifier + "' is not a module name this file's imports bind (spec 2.5)");

            return;
        }
    } else {
        // Two lists may hold one C name; the first by place passes it on, as the lines' order means nothing (spec 2.4).
        for (Import &each : section.imports) {
            bool lists = each.kind == ImportKind::Module &&
                         std::ranges::count(each.names, entry.name, &ImportedName::binding) > 0;

            if (lists && (!import || module_place(each.module_name()) < module_place(import->module_name()))) {
                import = &each;
            }
        }

        if (import == nullptr) {
            return;
        }

        const ImportedName &listed = *std::ranges::find(import->names, entry.name, &ImportedName::binding);

        if (listed.name != listed.binding) {
            std::string written = import->binding + "::" + listed.name;
            error(entry.loc, "'" + entry.name + "' is '" + written + "' renamed with 'as'; write 'export { " + written +
                                 " };', as importers reach a name by its own name (spec 2.2)");

            return;
        }
    }

    import->passed_names.push_back(entry.name);
    entry.import = import;
}

/**
 * Attach each export line to the import line it names, by the text of the file alone, and mark that line: passed on
 * whole, or for the names a list gives (spec 2.2). Runs once `section.imports` has stopped growing, so the pointers
 * stay valid.
 */
void attach_exports(ImportSection &section) {
    for (Export &line : section.exports) {
        if (line.kind != ExportKind::List) {
            attach_whole(section, line);
        }

        for (ExportedName &entry : line.names) {
            attach_entry(section, entry);
        }
    }
}

/** Where a part of the import section stands: its section, then its order there. */
using Place = std::tuple<int, int, std::string>;

/** The places after the modules' (module_place): of C headers, and of export lines, or of lists among those. */
constexpr int C_HEADERS = 3;
constexpr int EXPORTS = 4;

/** The bytes of `comment` in `file`. */
ByteSpan span_of(const SourceFile &file, const Comment &comment) {
    const TextRange &range = comment.range;

    return {file.line_starts[range.line - 1] + range.col - 1, file.line_starts[range.end_line - 1] + range.end_col - 1};
}

/**
 * Where the `#!` line and the comments that may be about the file end: the one that starts it, every `//` and every doc
 * comment, with what stands above them or on their last line, but not on a line that goes on with the first import.
 */
uint32_t head_end(const SourceFile &file, const ImportSection &section) {
    uint32_t end = file.text.starts_with("#!") ? file.line_starts[1] - 1 : 0;
    uint32_t line = 0;  // the last line of the last comment that stays

    for (const Comment &comment : section.comments) {
        ByteSpan at = span_of(file, comment);

        if (at.begin < section.imports[0].loc.offset &&
            (comment.line_comment || file.text.compare(at.begin, 3, "/**") == 0 || comment.range.line == line ||
             &comment == section.comments.data())) {
            line = comment.range.end_line;
            end = comment.alone_after ? at.end : end;
        }
    }

    return end;
}

/** Sorts one file's import section (sorted_imports). */
class ImportSorter {
public:
    ImportSorter(const SourceFile &file, const ImportSection &section) : _file(file), _section(section) {}

    SortedImports run() {
        const uint32_t head = _end;
        size_t first = _file.text.find_first_not_of(" \t\n", head);

        for (const Import &import : _section.imports) {
            bool header = import.kind == ImportKind::CHeader;
            auto [place, name] = module_place(import.module_name());
            add({header ? C_HEADERS : place, header ? _next : 0, name}, import);  // headers as written
        }

        for (const Export &line : _section.exports) {
            auto [place, name] = module_place(join_path(line.path, "::") + line.header);
            place = line.kind == ExportKind::List ? EXPORTS : line.kind == ExportKind::CHeader ? C_HEADERS : place;
            add({EXPORTS, place, name}, line);
        }

        std::string above = _parts.front().second;
        std::ranges::stable_sort(_parts, {}, &std::pair<Place, std::string>::first);
        bool spaced = head == 0 || _parts.front().second == above || std::ranges::count(slice(head, first), '\n') > 1;
        std::string sorted = spaced ? "" : "\n";

        for (size_t i = 0; i < _parts.size(); i++) {
            bool apart = i > 0 && std::get<0>(_parts[i - 1].first) != std::get<0>(_parts[i].first);
            sorted += (apart ? "\n" : "") + _parts[i].second;
        }

        return {static_cast<uint32_t>(_file.text.rfind('\n', first) + 1), _end, sorted};
    }

private:
    /** The file's text from byte `begin` to `end`. */
    std::string slice(size_t begin, size_t end) const {
        return _file.text.substr(begin, end - begin);
    }

    /**
     * Add `line`, the section's next import or export, and the comments above it that head its section. Each name of
     * its list goes where another stood, so that commas and line breaks stay; a comment before the `;` keeps the list
     * as it is, since it may be about one name or several.
     */
    void add(Place place, const auto &line) {
        const ByteSpan &whole = _lines[static_cast<size_t>(_next++)];
        size_t heading = _file.text.find_first_not_of(" \t\n", _end);
        size_t at = whole.begin;
        auto names = line.names;
        std::string text;

        auto inside = [&](const Comment &comment) {
            return span_of(_file, comment).begin > line.loc.offset && span_of(_file, comment).end <= line.end.offset;
        };

        if (std::ranges::none_of(_section.comments, inside)) {
            std::ranges::sort(names, {}, [](const auto &name) { return name_order(name.text()); });
        }

        for (size_t i = 0; i < names.size(); i++) {
            ByteSpan old = line.names[i].span();
            text += slice(at, old.begin) + slice(names[i].span().begin, names[i].span().end);
            std::get<2>(place) += name_order(names[i].text());
            at = old.end;
        }

        // With the blank line below it, which keeps a `//` comment from being the next line's.
        if (heading < whole.begin) {
            _parts.push_back({{std::get<0>(place), -1, ""}, slice(heading, whole.begin)});
        }

        _parts.emplace_back(std::move(place), text + slice(at, whole.end) + "\n");
        _end = whole.end;
    }

    const SourceFile &_file;
    const ImportSection &_section;
    std::vector<ByteSpan> _lines = import_lines(_file, _section);
    int _next = 0;                              // the index in _lines of the line to add
    uint32_t _end = head_end(_file, _section);  // where the last line added ends
    std::vector<std::pair<Place, std::string>> _parts;  // the lines and the headings, each with its line breaks
};

} // namespace

std::string name_order(const std::string &name) {
    std::string key;

    for (size_t i = 0; i < name.size();) {
        size_t end = std::min(name.find_first_not_of("0123456789", i), name.size());
        size_t start = std::min(name.find_first_not_of('0', i), end);

        // A 9 for each digit, then a 0, puts a longer number after a shorter one.
        key += end > i ? std::string(end - start, '9') + "0" + name.substr(start, end - start) : name.substr(i, 1);
        i = std::max(end, i + 1);
    }

    return key + '\0' + name;
}

std::pair<int, std::string> module_place(const std::string &name) {
    return {name.starts_with("std::") ? 0 : name.starts_with("ext::") ? 1 : 2, name_order(name)};
}

std::vector<ByteSpan> import_lines(const SourceFile &file, const ImportSection &section) {
    std::vector<ByteSpan> lines;
    uint32_t last = section.imports.empty() ? 0 : head_end(file, section);

    auto add = [&](const auto &line) {
        ByteSpan at{line.loc.offset, line.end.offset + 1};
        uint32_t top = line.loc.line();

        for (const Comment &comment : section.comments | std::views::reverse) {
            uint32_t begin = span_of(file, comment).begin;

            if (begin >= last && begin < at.begin && comment.range.end_line + (comment.line_comment ? 1 : 0) == top) {
                at.begin = begin;
                top = comment.range.line;
            }
        }

        uint32_t end = at.end;

        // A comment with code after it on its last line is that code's, as where cove fmt splits lines.
        for (const Comment &comment : section.comments) {
            if (ByteSpan next = span_of(file, comment); file.text.find_first_not_of(" \t", end) == next.begin) {
                at.end = comment.range.line < comment.range.end_line ? end : at.end;
                end = next.end;
                at.end = comment.alone_after ? end : at.end;
            }
        }

        last = at.end;
        lines.push_back(at);
    };

    std::ranges::for_each(section.imports, add);
    std::ranges::for_each(section.exports, add);

    return lines;
}

SortedImports sorted_imports(const SourceFile &file, const ImportSection &section) {
    return ImportSorter(file, section).run();
}

std::string Import::module_name() const {
    return join_path(path, "::");
}

bool Import::passes_any() const {
    return passes_whole || !passed_names.empty();
}

bool Import::passes_on(std::string_view name) const {
    return passes_whole || std::ranges::count(passed_names, name) > 0;
}

std::string Export::text() const {
    if (kind == ExportKind::CHeader) {
        return "export c \"" + header + "\"";
    }

    if (kind == ExportKind::Module) {
        return "export " + join_path(path, "::");
    }

    std::string entries;

    for (const ExportedName &entry : names) {
        entries += (entries.empty() ? "" : ", ") + entry.text();
    }

    return "export { " + entries + " }";
}

std::string join_path(const std::vector<std::string> &segments, const std::string &separator) {
    std::string out;

    for (size_t i = 0; i < segments.size(); i++) {
        out += (i > 0 ? separator : "") + segments[i];
    }

    return out;
}

std::string requirement_package(const std::string &requirement) {
    return requirement.substr(0, requirement.find(' '));
}

bool scan_import_section(const SourceFile &file, ImportSection &out) {
    try {
        ImportScanner scanner(file);
        scanner.scan(out);
        attach_exports(out);

        return true;
    } catch (const FatalError &) {
        return false;
    }
}

} // namespace cove
