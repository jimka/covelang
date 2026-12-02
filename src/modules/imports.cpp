// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "modules/imports.h"

#include <algorithm>

#include "lex/lexer.h"
#include "support/diag.h"

namespace cove {

namespace {

/**
 * Parses `import` statements from the start of a file, pulling tokens lazily.
 *
 * Grammar (spec 2):
 *     import c "header.h" [{ name (, name)* [,] }] [link "name" (, "name")*] [pkg "name" (, "name")*] ;
 *     [export] import seg (:: seg)* [as alias] [{ (name [as alias] (, name [as alias])* [,] | *) }] ;
 *
 * `export` re-exports the module (spec 2.2), or with a list only the listed names; it takes no `as` alias, on the module
 * or in the list, and is not allowed before `import c`.
 */
class ImportScanner {
public:
    explicit ImportScanner(const SourceFile &file) : _lexer(file) {
        _tok = _lexer.next();
    }

    /** Parse every leading import into `out`. Throws FatalError on malformed input. */
    void scan(ImportSection &out) {
        while (_tok.is("import") || at_export_import()) {
            out.imports.push_back(parse_import());
        }
    }

private:
    Import parse_import() {
        Import import;
        import.loc = _tok.loc;
        import.is_export = !_tok.is("import");

        if (import.is_export) {
            advance();
        }

        advance();

        // A '<' follows no module path: 'import c <stdio.h>' is a header written as C writes it.
        bool is_c_header = _tok.kind == TokenKind::Identifier && _tok.text == "c" &&
                           (peek().kind == TokenKind::StringLiteral || peek().is("<"));

        if (is_c_header) {
            if (import.is_export) {
                error(import.loc, "'export' applies only to module imports, not to 'import c' (spec 2.2)");
            }

            parse_c_header(import);
        } else {
            parse_module_import(import);
        }

        import.end = _tok.loc;
        expect(";", "after import");

        return import;
    }

    /** The token after the current one, read from a copy of the lexer. */
    Token peek() {
        Lexer probe = _lexer;

        return probe.next();
    }

    /** True at `export import`: `export` is a word of its own only directly before `import` (spec 2.2). */
    bool at_export_import() {
        return _tok.kind == TokenKind::Identifier && _tok.text == "export" && peek().is("import");
    }

    void parse_c_header(Import &import) {
        import.kind = ImportKind::CHeader;
        advance();
        import.header = expect_plain_string("a plain \"header.h\" string after 'import c'");

        if (_tok.is("{")) {
            parse_name_list(import);
        }

        parse_name_strings("link", "a library name string, like \"z\", after 'link'", import.libs);
        parse_name_strings("pkg", "a package name string, like \"libpng\", after 'pkg'", import.packages);
    }

    void parse_module_import(Import &import) {
        import.binding_loc = _tok.loc;
        import.path_locs.push_back(_tok.loc);
        import.path.push_back(expect_identifier("module name", true));

        while (_tok.is("::")) {
            advance();
            import.binding_loc = _tok.loc;
            import.path_locs.push_back(_tok.loc);
            import.path.push_back(expect_identifier("module name", true));
        }

        import.binding = import.path.back();

        if (import.is_export && _tok.kind == TokenKind::Identifier && _tok.text == "as") {
            error(_tok.loc, "'export import' cannot rename the module with 'as'; importers reach it through this "
                            "module's name (spec 2.2)");
        }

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
        bool is_c_header = import.kind == ImportKind::CHeader;
        Loc open = _tok.loc;
        import.list_open = open;
        advance();

        if (import.is_export && _tok.is("}")) {
            error(open, "'export import' with an empty list passes nothing on; list names, or drop the list (spec 2.2)");
        }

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
                if (import.is_export && _tok.kind == TokenKind::Identifier && _tok.text == "as") {
                    error(_tok.loc, "'export import' cannot rename a listed name with 'as'; importers reach it by its "
                                    "own name (spec 2.2)");
                }

                parse_alias(name.binding, name.binding_loc);
            } else if (!text.starts_with("__")) {
                error(loc,
                      "only names starting with '__' can be listed after 'import c', not '" + text + "' (spec 2.4)");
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
            advance();
            binding_loc = _tok.loc;
            binding = expect_identifier("alias", true);
        }
    }

    /** Parse an optional `keyword "name" (, "name")*` clause into `names`; `what` describes a name in the error. */
    void parse_name_strings(const char *keyword, const char *what, std::vector<std::string> &names) {
        if (_tok.kind != TokenKind::Identifier || _tok.text != keyword) {
            return;
        }

        do {
            advance();
            names.push_back(expect_plain_string(what));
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

    Lexer _lexer;
    Token _tok;
};

} // namespace

std::string Import::module_name() const {
    return join_path(path, "::");
}

bool Import::passes_on(const std::string &name) const {
    auto is_name = [&name](const ImportedName &listed) { return listed.name == name; };

    return is_export && (names.empty() || std::ranges::any_of(names, is_name));
}

std::string join_path(const std::vector<std::string> &segments, const std::string &separator) {
    std::string out;

    for (size_t i = 0; i < segments.size(); i++) {
        out += (i > 0 ? separator : "") + segments[i];
    }

    return out;
}

bool scan_import_section(const SourceFile &file, ImportSection &out) {
    try {
        ImportScanner scanner(file);
        scanner.scan(out);

        return true;
    } catch (const FatalError &) {
        return false;
    }
}

} // namespace cove
