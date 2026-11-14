#include "modules/imports.h"

#include "lex/lexer.h"
#include "support/diag.h"

namespace cove {

namespace {

/**
 * Parses `import` statements from the start of a file, pulling tokens lazily.
 *
 * Grammar (spec 2):
 *     import c "header.h" [{ name (, name)* [,] }] [link "name" (, "name")*] [pkg "name" (, "name")*] ;
 *     import seg (:: seg)* [as alias] [{ name [as alias] (, name [as alias])* [,] }] ;
 */
class ImportScanner {
public:
    explicit ImportScanner(const SourceFile &file) : _lexer(file) {
        _tok = _lexer.next();
    }

    /** Parse every leading import into `out`. Throws FatalError on malformed input. */
    void scan(ImportSection &out) {
        while (_tok.is("import")) {
            out.imports.push_back(parse_import());
        }

        out.body_offset = _tok.loc.offset;
    }

private:
    Import parse_import() {
        Import import;
        import.loc = _tok.loc;
        advance();

        bool is_c_header = _tok.kind == TokenKind::Identifier && _tok.text == "c" && peek_is_string();

        if (is_c_header) {
            parse_c_header(import);
        } else {
            parse_module_import(import);
        }

        expect(";", "after import");

        return import;
    }

    /** True if the token after the current one is a string literal; `import c;` imports a module named c. */
    bool peek_is_string() {
        Lexer probe = _lexer;

        return probe.next().kind == TokenKind::StringLiteral;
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
        import.path.push_back(expect_identifier("module name", true));
        import.binding_loc = _tok.loc;

        while (_tok.is("::")) {
            advance();
            import.binding_loc = _tok.loc;
            import.path.push_back(expect_identifier("module name", true));
        }

        import.binding = import.path.back();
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
        advance();

        while (!_tok.is("}")) {
            Loc loc = _tok.loc;
            std::string text = expect_identifier("name", !is_c_header);
            ImportedName &name = import.names.emplace_back(ImportedName{text, loc, text, loc});

            if (!is_c_header) {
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

        expect("}", "to close the import list");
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
