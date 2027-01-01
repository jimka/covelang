// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/index.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "lex/lexer.h"
#include "lex/words.h"
#include "modules/module_graph.h"
#include "sema/collect.h"
#include "sema/fixes.h"
#include "sema/impls.h"
#include "sema/lookup.h"
#include "sema/names.h"
#include "sema/query.h"
#include "support/diag.h"

// The editor index of `cove check --index` (docs/build/editor-index.md, The editor index): one line per name in a
// module's file, with what the name is, where it is declared and how it is used, and the lines of what the checker
// knows that an editor would otherwise guess: each declaration's lines and its type's declaration, each `.`'s receiver
// and its members. Each module's nodes are read from its arenas, one node kind at a time, so no walk of the syntax tree
// is needed.

namespace cove {

namespace {

/**
 * Where `sym` is declared in Cove; nowhere for the symbol an impl makes for a C struct, a built-in type or one instance
 * of a generic struct, so that no wrong place is given.
 */
Loc declared_at(const Symbol &sym) {
    return sym.module != nullptr ? sym.loc : Loc{};
}

/** A place in a file of the program, as three fields of a line: the file's number, the line and the column. */
struct Target {
    std::string_view file;
    uint32_t line = 0;
    uint32_t col = 0;

    auto operator<=>(const Target &) const = default;
};

/** The target of no declaration. */
constexpr Target NO_TARGET;

Target target_of(const Loc &loc) {
    const Spot spot = loc.spot();

    return loc.file == nullptr ? NO_TARGET : Target{loc.file->path, spot.line, spot.col};
}

Target target_of(const CPlace &place) {
    return {place.file, place.line, place.col};
}

/** The target of a module's name: its file's first place. */
Target target_of(const Module &module) {
    return {module.file->path, 1, 1};
}

/** The spot `bytes` after `loc`, on its line; none for no place. */
Spot spot_of(const Loc &loc, size_t bytes = 0) {
    const Spot spot = loc.spot();

    return loc.file == nullptr ? spot : Spot{spot.line, spot.col + static_cast<uint32_t>(bytes)};
}

/** A file alone, as one field, its number. */
struct FileNumber {
    std::string_view path;
};

/** A range in a file of the program, as five fields: the file's number, its start and its end. */
struct FileRange {
    Target start;
    Spot end;
};

/** What a name of a module names, as an export or import line ends: its kind, its place and whether it is static. */
struct Declared {
    const char *kind = "none";
    Target at;
    bool is_static = false;

    bool operator==(const Declared &) const = default;
};

/**
 * A type as `dot`, `member` and `shadowed` lines name it: the file that declares it, "" for none, and its name there.
 */
using TypeName = std::pair<std::string_view, std::string>;

/** What the index says of a name's place beside its record, a `place` line; what it does not say is empty. */
struct Facts {
    bool in_c = false;        // a C declaration
    bool callable = false;    // a value whose type reaches a function
    bool qualifier = false;   // a segment before `::`
    bool macro_call = false;  // a macro's name at a call
    Target type;              // where the type of what is declared, or of a macro's use, is declared
    std::array<uint32_t, 5> span{};  // the first token's line and column, the signature's end's, the last line
    std::string parameters;   // how many parameters the function declared here takes, `self` left out
    std::string type_params;  // the type parameters' names of what is declared here, joined by `,`
    std::string exported;     // the C name `[[export]]` gives
    std::string call_type;    // a macro call's type
    std::string_view untyped; // why Cove cannot tell it
    Target designates;        // the function an object-like macro's use designates, and its name
    std::string designated;
};

/** What the index needs of a file's text. */
struct FileText {
    const SourceFile *units = nullptr;  // the text, if it holds other than ASCII, where bytes and UTF-16 units differ
    std::string hash;                   // text_hash of the text this run read; "" where that is not known
};

/** The FileText of each file the index names. */
class FileTexts {
public:
    /** @param for_editor - whether the index is for an editor, which reads the texts too; else each is empty. */
    FileTexts(const Program &program, bool for_editor) : _for_editor(for_editor) {
        for (const auto &module : program.modules) {
            _texts[module->file->path] = for_editor ? told(*module->file) : FileText{};
        }
    }

    /** That of `path`, a module's or a header's, read again here: the hash is of the text libclang read (note_read). */
    const FileText &text_of(std::string_view path) {
        auto [found, added] = _texts.try_emplace(path);
        std::string name(path);

        if (std::unique_ptr<SourceFile> read = added && _for_editor ? load_source(name) : nullptr) {
            found->second = told(*read);

            if (!note_read(name, read->text)) {
                found->second.hash.clear();
            }

            if (found->second.units != nullptr) {
                _read.push_back(std::move(read));
            }
        }

        return found->second;
    }

private:
    /** 32-bit FNV-1a of `text`, in decimal, which the extension computes as well (textHash of check.js). */
    static std::string text_hash(std::string_view text) {
        uint32_t hash = 0x811C9DC5;  // the offset basis and the prime of FNV-1a's definition (RFC 9923)

        for (char byte : text) {
            hash = (hash ^ static_cast<unsigned char>(byte)) * 0x01000193;
        }

        return std::to_string(hash);
    }

    /** The FileText of `file`. */
    static FileText told(const SourceFile &file) {
        auto beyond = [](unsigned char c) { return c >= 0x80; };

        return {std::ranges::any_of(file.text, beyond) ? &file : nullptr, text_hash(file.text)};
    }

    bool _for_editor;
    std::unordered_map<std::string_view, FileText> _texts;
    std::vector<std::unique_ptr<SourceFile>> _read;
};

/** The lines of the index about one file, or about none, and the other files they name (write_index). */
class Section {
public:
    Section(std::string_view path, FileTexts &texts) : _path(path), _texts(&texts), _hash(texts.text_of(path).hash),
        _own{1, texts.text_of(path).units} {}

    /** The facts of the place at `line` and `col`, which write gives a line. */
    Facts &facts(uint32_t line, uint32_t col) { return _facts[{line, col}]; }

    /** Add the line of `parts`: a tab between its fields, those left out that are empty at its end. */
    template <typename... Parts> void add(const Parts &...parts) {
        append_line(_lines, parts...);
    }

    /** Add lines made before (append_line). */
    void add_text(std::string_view lines) { _lines += lines; }

    /** Add the line of `parts` to `text`, for add_text. */
    template <typename... Parts> void append_line(std::string &text, const Parts &...parts) {
        append(text, parts...);
        text.erase(text.find_last_not_of('\t') + 1);
        text += '\n';
    }

    /**
     * Write the section and drop its lines: its `section` line with the digest of its path, of all that follows and of
     * its file's text, and that text's hash (FileText), then its `path` lines and its lines; nothing if it has none.
     */
    void write(std::ostream &out) {
        for (const auto &[at, facts] : _facts) {
            std::string marks = std::string(facts.in_c ? "c" : "") + (facts.callable ? "f" : "") +
                                (facts.qualifier ? "q" : "") + (facts.macro_call ? "m" : "");
            const auto &[first, from, signature, to, last] = facts.span;
            add("place", Spot{at.first, at.second}, marks, facts.type, Spot{first, from}, Spot{signature, to},
                last != 0 ? std::to_string(last) : "", facts.parameters, facts.type_params, facts.exported,
                facts.call_type, facts.untyped, facts.designates, facts.designated);
        }

        if (_lines.empty()) {
            return;
        }

        std::string paths;
        std::ranges::for_each(_named, [&paths](std::string_view file) { paths.append("path\t").append(file) += '\n'; });
        std::string start = "section\t" + std::string(_path) + '\t';
        out << start << text_digest(start + paths + text_digest(_lines) + _hash) << '\t' << _hash << '\n'
            << paths << _lines;
        _facts.clear();
        _lines = {};
    }

private:
    /** Add `parts` to `text` as fields: a text as it is, true as `1`, a place and what else has a type of its own. */
    template <typename First, typename... Rest>
    void append(std::string &text, const First &first, const Rest &...rest) {
        if constexpr (requires { target_of(first); }) {
            append(text, target_of(first));
        } else if constexpr (std::is_same_v<First, Target>) {
            const File &at = file(first.file);
            text += at.number != 0 ? std::to_string(at.number) : "";
            append_spot(text += '\t', at.text, {first.line, first.col});
        } else if constexpr (std::is_same_v<First, Spot>) {
            append_spot(text, _own.text, first);
        } else if constexpr (std::is_same_v<First, TextRange>) {
            append(text, Spot{first.line, first.col}, Spot{first.end_line, first.end_col});
        } else if constexpr (std::is_same_v<First, FileNumber>) {
            text += first.path.empty() ? "" : std::to_string(file(first.path).number);
        } else if constexpr (std::is_same_v<First, FileRange>) {
            append(text, first.start);
            append_spot(text += '\t', file(first.start.file).text, first.end);
        } else if constexpr (std::is_same_v<First, Declared>) {
            append(text, first.kind, first.at, first.is_static);
        } else if constexpr (std::is_same_v<First, bool>) {
            text += first ? "1" : "";
        } else if constexpr (std::is_integral_v<First>) {
            text += std::to_string(first);
        } else {
            text += first;
        }

        ((text += '\t', append(text, rest)), ...);
    }

    /** A file the section names: its number, 0 for none, and FileTexts' text. */
    struct File {
        size_t number = 0;
        const SourceFile *text = nullptr;
    };

    /** Add `spot` of `file`, FileTexts' text: its column with a `/` and its UTF-16 units after it if they differ. */
    static void append_spot(std::string &text, const SourceFile *file, const Spot &spot) {
        text += spot.line != 0 ? std::to_string(spot.line) : "";
        text += '\t';
        text += spot.col != 0 ? std::to_string(spot.col) : "";

        if (file == nullptr || spot.line == 0 || spot.col == 0 || spot.line > file->line_starts.size()) {
            return;
        }

        std::string_view before = std::string_view(file->line_text(spot.line)).substr(0, spot.col - 1);
        // The bytes after a character's first count for nothing, but one from U+10000 on, which 0xF0 starts, is two.
        auto less = std::ranges::count_if(before, [](unsigned char c) { return (c & 0xC0) == 0x80; }) -
                    std::ranges::count_if(before, [](unsigned char c) { return c >= 0xF0; });
        text += less != 0 ? '/' + std::to_string(spot.col - less) : "";
    }

    /** `path` in the section: its own is number 1, and the others count from 2, in the order they are named. */
    const File &file(std::string_view path) {
        static const File none;

        if (path.empty() || path == _path) {
            return path.empty() ? none : _own;
        }

        auto [found, added] = _files.try_emplace(path);

        if (added) {
            _named.push_back(path);
            found->second = {_named.size() + 1, _texts->text_of(path).units};
        }

        return found->second;
    }

    std::string_view _path;
    FileTexts *_texts;
    std::string _hash;  // its file's text's
    std::string _lines;
    std::map<std::pair<uint32_t, uint32_t>, Facts> _facts;
    File _own;
    std::unordered_map<std::string_view, File> _files;
    std::vector<std::string_view> _named;  // those of `_files`, in order
};

/** The kinds of record whose use reads, writes, calls or takes the address of a value. */
const std::set<std::string_view> VALUE_KINDS = {"variable", "parameter", "property", "enumMember", "function", "method",
                                                "macro"};

} // namespace

const char *c_kind(const CName &c, bool as_type) {
    bool function = c.type != nullptr && c.type->kind == SemKind::Function;

    return as_type ? "type" : c.kind == CKind::Macro ? "macro" : function ? "function" : "variable";
}

const CName *called_macro(const Expr &e) {
    const CName *c = e.called->callee.c_name;

    return c != nullptr && c->kind == CKind::Macro ? c : nullptr;
}

Effect own_effect(const Expr &e, bool addressed) {
    const CName *called = called_macro(e);
    const CName *c = e.kind == ExprKind::Name ? e.name.to.c_name() : nullptr;
    const MacroAnswer *answer = e.rare->macro_answer;  // a call's, or an object-like macro's where it is used
    bool reads = e.kind == ExprKind::Name || e.kind == ExprKind::Member || e.kind == ExprKind::Index ||
                 (e.kind == ExprKind::Unary && e.op == "*");

    if ((e.kind == ExprKind::Call && (called == nullptr || !called->function_like)) ||
        e.called->callee.has_receiver() ||
        (reads && !addressed && e.sem != nullptr && (e.sem->quals & QUAL_VOLATILE) != 0)) {
        return Effect::Acts;
    }

    if (called == nullptr && (c == nullptr || c->kind != CKind::Macro)) {
        return Effect::None;
    }

    bool typed = c != nullptr && !is_unknown(c->type) && !c->names_type && !c->function_like;
    std::optional<bool> acts = answer != nullptr ? answer->effects : std::nullopt;
    acts = !acts && typed ? std::optional(c->effects) : acts;

    return !acts ? Effect::Untold : *acts ? Effect::Acts : Effect::None;
}

std::optional<std::pair<const char *, const CName *>> c_declared(const CMeaning &c) {
    const CName *name = c.macro.name != nullptr ? c.macro.name : c.type.name != nullptr ? c.type.name : c.value.name;

    return name != nullptr ? std::optional(std::pair{c_kind(*name, name->is_type()), name}) : std::nullopt;
}

namespace {

/**
 * Where a C file declares a doc statement's entry, as find_c_doc_entry found it there (spec 2.8): its member's place,
 * its tag's, or its name's, which has no file for a `-D` flag's macro; nothing where it found none.
 */
std::optional<Target> documented_place(const CDocEntry &entry) {
    if (!entry.member.name.empty()) {
        return entry.field != nullptr ? std::optional(target_of(entry.field->c_place)) : std::nullopt;
    }

    if (!entry.keyword.empty()) {
        return entry.tag != nullptr ? std::optional(target_of(entry.tag->c_place)) : std::nullopt;
    }

    const CName *c = entry.c_name;

    return c != nullptr ? std::optional(Target{c->file, c->line, c->col}) : std::nullopt;
}

/** What a symbol is and where it is declared. */
Declared declared(const Symbol &sym) {
    return {symbol_kind(sym), target_of(declared_at(sym)), sym.is_static};
}

/** A struct, union or enum's key among the program's tags: its keyword and its name, `struct P` (tag_keys). */
std::string tag_key(const Symbol &tag) {
    return std::string(tag_keyword(tag.tag_kind)) + " " + tag.name;
}

/**
 * The key of each of the program's structs, unions and enums, once per tag: every module's own, std's included
 * (tag_key), and each C tag of the headers it reads, whose name is its key (TypeTable::tags): a tag with no Cove
 * definition and no module's symbol, which a struct a module only declares has.
 */
std::multiset<std::string> tag_keys(Program &program) {
    std::multiset<std::string> keys;

    for (const auto &module : program.modules) {
        for (const auto &sym : module->scope.symbols | std::views::values) {
            if (sym->kind == SymbolKind::Tag && sym->module == module.get()) {
                keys.insert(tag_key(*sym));
            }
        }
    }

    for (const TagInfo &tag : program.types.tags()) {
        if (tag.def == nullptr && (tag.sym == nullptr || tag.sym->is_c_struct())) {
            keys.insert(tag.name());
        }
    }

    return keys;
}

/** The Markdown of `word`: its paragraphs, with its example and then `note` before the last one, its See:. */
std::string word_markdown(const Word &word, std::string_view note) {
    std::string markdown;
    size_t see = word.text.rfind('\n') + 1;
    auto add_paragraphs = [&markdown](std::string_view text) {
        for (char c : text) {
            markdown.append(c == '\n' ? 2 : 1, c);  // an empty line ends a paragraph
        }
    };

    add_paragraphs(word.text.substr(0, see));

    if (!word.example.empty()) {
        markdown += word.runs ? "Example:\n```cove" : "Example (not run):\n```cove";
        markdown += word.example;
        markdown += "```\n\n";
    }

    add_paragraphs(note);
    add_paragraphs(word.text.substr(see));

    return markdown;
}

/** The text of line `n` of `file`, one of the comment `doc`, without the marker it starts with and the blanks around. */
std::string_view comment_line(const SourceFile &file, const TextRange &doc, uint32_t n) {
    std::string_view text = trimmed(file.line_text(n).substr(n == doc.line ? doc.col - 1 : 0));
    bool opens = text.starts_with("/*") || text.starts_with("//");
    size_t marker = opens ? text.find_first_not_of(text[1], 1) : text.starts_with('*') ? 1 : 0;

    return trimmed(text.substr(std::min(marker, text.size())));
}

/**
 * The code spans that the paragraph at the start of `lines` starts with, separated by `,`, `and` and line ends, when a
 * `:` follows them; else none.
 */
std::vector<std::string_view> leading_names(std::span<const std::string_view> lines) {
    std::vector<std::string_view> names;

    for (std::string_view line : lines | std::views::take_while([](auto line) { return !line.empty(); })) {
        while (!line.empty()) {
            if (line[0] == ' ' || line[0] == '\t' || line[0] == ',') {
                line.remove_prefix(1);
            } else if (line == "and" || line.starts_with("and ")) {
                line.remove_prefix(3);  // `and`
            } else if (size_t end = line.find('`', 1); line[0] == '`' && end != std::string_view::npos) {
                names.push_back(line.substr(1, end - 1));
                line.remove_prefix(end + 1);
            } else {
                return line[0] == ':' ? names : std::vector<std::string_view>{};
            }
        }
    }

    return {};
}

/**
 * The marks `line` starts with where they may open or close a Markdown fence: three backticks or more with none after
 * them, or three `~` or more; else empty.
 */
std::string_view fence_marks(std::string_view line) {
    char mark = line.starts_with('~') ? '~' : '`';
    size_t end = std::min(line.find_first_not_of(mark), line.size());
    bool fences = end >= 3 && (mark == '~' || line.find(mark, end) == std::string_view::npos);

    return line.substr(0, fences ? end : 0);
}

/**
 * The lines of the comment of `statement` that belong only to other names than `entry`, one of its entries (spec 2.8),
 * as the ranges `first-last` joined by `,`; nothing when no paragraph belongs to `entry`, which is shown all of them.
 */
std::optional<std::string> lines_of_others(const CDoc &statement, const CDocEntry &entry) {
    std::vector<std::string_view> lines;

    for (uint32_t n = statement.doc.line; n <= statement.doc.end_line; n++) {
        lines.push_back(comment_line(*statement.loc.file, statement.doc, n));
    }

    std::string ranges;
    bool own = false;     // a paragraph belongs to `entry`
    bool others = false;  // the current one belongs only to others
    bool starts = true;   // the line starts a paragraph
    std::string_view fence;  // the marks that opened the fence the line is in, whose blank lines end no paragraph

    for (size_t i = 0; i < lines.size(); i++) {
        std::string_view line = lines[i];
        std::string_view marks = fence_marks(line);

        // An example and a fence go with the paragraph above them.
        if (starts && fence.empty() && marks.empty() && !line.empty() && line != "Example:" &&
            line != "Example (not run):") {
            std::vector<std::string_view> names = leading_names(std::span(lines).subspan(i));
            auto named = [&names](const CDocEntry &e) {
                return std::ranges::any_of(names, [&e](auto name) { return name == e.last().name || name == e.key(); });
            };
            bool belongs = named(entry);
            bool before = std::exchange(others, !belongs && std::ranges::any_of(statement.entries, named));
            own = own || belongs;

            if (others && !before) {
                ranges.append(ranges.empty() ? "" : ",").append(std::to_string(statement.doc.line + i)) += '-';
            } else if (before && !others) {
                ranges += std::to_string(statement.doc.line + i - 1);
            }
        }

        bool closes = marks == line && marks.starts_with(fence);
        fence = fence.empty() ? marks : closes ? "" : fence;
        starts = line.empty() || !marks.empty();
    }

    ranges += others ? std::to_string(statement.doc.end_line) : "";

    return own ? std::optional(ranges) : std::nullopt;
}

class Indexer {
public:
    explicit Indexer(Program &program, bool for_query = false)
        : _program(program), _for_query(for_query), _texts(program, !for_query), _tag_keys(tag_keys(program)) {}

    /**
     * Keep the lines that only the whole program tells: an `impl` line for each impl, with the declaration of the type
     * it is on; an `alias` line at each typedef for each impl, and function of one, of the type it names, saying
     * whether the impl applies to it (alias_lines); an `unreached` line where a module's call through such a typedef
     * does not reach a function (unreached_lines); an `implements` line for each function of a trait impl, to the
     * trait's declaration of it; an `unused` line for each unused import; the `number` lines; the `member` lines of
     * each type a `dot` line names, in the order completion offers them, with its `shadowed` lines; and the `doc` lines
     * of C declarations, the members' too.
     */
    void members(const std::vector<UnusedImport> &unused) {
        for (const ImplInfo &impl : _program.impls.all) {
            const TraitDecl *trait = impl.trait != nullptr ? impl.trait->trait_def : nullptr;
            impl_line(impl, impl_type_place(*impl.type));

            for (const auto &[name, function] : impl.defined) {
                const Decl *declared = trait != nullptr ? find_trait_function(*trait, name) : nullptr;

                if (declared != nullptr) {
                    keep("implements", function->loc, declared->name.loc);
                    inherited_type_params(*function, *declared);
                }
            }
        }

        alias_lines();

        for (auto first = unused.begin(); first != unused.end();) {
            auto other = [&first](const UnusedImport &finding) { return finding.import != first->import; };
            auto last = std::find_if(first, unused.end(), other);
            unused_lines({first, last});
            first = last;
        }

        for (const auto &[place, name, type] : _number_lines) {
            keep("number", place, type, name);
        }

        for (const auto &[name, type] : _receivers) {
            receiver_members(name, type);
        }

        for (const auto &[at, doc] : _c_docs) {
            keep("doc", at.first, doc, at.second);
        }
    }

    /**
     * Keep the records of `module`'s file, in the order of their places, and its block lines, the names it binds
     * and what `m::` reaches through it, which also gives completion the file's own names and C names, and the facts
     * editors read in place of its text: its import statements, argument and parameter lists, doc comments and
     * module name.
     */
    void module(const Module &module) {
        _module = &module;
        accesses();
        imports();
        export_lines();
        c_doc_statements();
        declarations();
        uses();
        labels();

        if (wants("list", "item", "call")) {
            lists();
        }

        keep("module", module.file->path, module.name);

        for (const std::string &line : _records | std::views::values) {
            section(module.file->path).add_text(line);
        }

        _records.clear();
        blocks();
        arguments();

        if (wants("dot")) {
            dots();
        }

        if (wants("word")) {
            words();
        }

        for (const auto &[at, type] : _module->type_words) {
            number_line(target_of(_module->tokens[at].loc), "", _program.types.builtin(type));
        }

        // The C declarations that only these lines name are none a query finds.
        if (wants("binding", "import", "tag", "passes", "export", "cprivate", "cname")) {
            bindings();
            tags();
            exports(module);
        }

        docs();

        // A test file reaches the statics of the modules it names (spec 7.9).
        if (module.is_test_file) {
            keep("test", module.file->path);
        }
    }

    /** Keep `module`'s `module`, `export`, `extends`, `span` and `doc` lines, for write_names. */
    void names(const Module &module) {
        _module = &module;
        std::set<const Module *> visited;
        std::set<std::string> offered = offered_names(module, visited);

        // Whether `name` is a C name whose header a submodule `module` passes on imports, as std::libc::io does for
        // std::libc: that one offers it.
        auto submodule_brings = [&](const std::string &name) {
            return meaning_in(module, module, name).cove.empty() &&
                   std::ranges::any_of(module.reexports, [&](const Module *source) {
                       return source->name.starts_with(module.name + "::") && source->c_exposed.contains(name) &&
                              owns(*source, name);
                   });
        };

        keep("module", module.file->path, module.name);

        for (const std::string &name : reached_names(module)) {
            const Symbol *own = module.scope.find_own(name);
            bool listed = offered.contains(name) && (declares(module, name) || !submodule_brings(name)) &&
                          !(name.starts_with("_") && !meaning_in(module, module, name).cove.empty());
            std::optional<Declared> found = listed ? resolved(module, name) : std::nullopt;

            if (!found || (own != nullptr && own->is_static)) {
                continue;
            }

            keep("export", module.file->path, name, *found);

            if (own != nullptr) {
                symbol_span(*own);

                if (own->type_params() != nullptr) {
                    own_type_params(*own->type_params(), declared_at(*own));
                }
            }
        }

        for (const ImplInfo &impl : _program.impls.all) {
            for (const auto &[name, function] : impl.defined) {
                if (impl.module == &module && impl.other == nullptr && !name.starts_with("_")) {
                    auto kind = function->decl->has_self ? ImplFunctionKind::Method : ImplFunctionKind::Static;
                    const SemType *owner = owner_type(_program.types, *impl.type);
                    keep("extends", module.file->path, function_keys(owner, name, kind).front());
                }
            }
        }

        docs();
    }

    /** Whether the index has lines of one of `kinds`: all, but for those a query's check leaves out (query_reads). */
    template <typename... Kinds> bool wants(const Kinds &...kinds) const {
        return !_for_query || (query_reads(kinds) || ...);
    }

    /**
     * Keep a line of `kind` in the section of `at`, a place, which the line starts with, or a file's path, which it
     * does not repeat, "" for the program's section; then its fields `parts`; if the index has such lines (wants).
     */
    template <typename At, typename... Parts> void keep(const char *kind, const At &at, const Parts &...parts) {
        if (!wants(kind)) {
            return;
        }

        if constexpr (requires { target_of(at); }) {
            keep(kind, target_of(at), parts...);
        } else if constexpr (std::is_same_v<At, Target>) {
            section(at.file).add(kind, Spot{at.line, at.col}, parts...);
        } else {
            section(at).add(kind, parts...);
        }
    }

    /**
     * Write the sections and drop them: the modules' in the program's order, then the others by path, so that the same
     * facts give the same text; with `only`, that module's alone.
     */
    void write(std::ostream &out, const Module *only = nullptr) {
        for (const auto &module : _program.modules) {
            if (only == nullptr || only == module.get()) {
                section(module->file->path).write(out);
            }
        }

        for (Section &section : _sections | std::views::values) {
            if (only == nullptr) {
                section.write(out);
            }
        }
    }

    /** Keep the `rewrite` lines of `module` (write_rewrites). */
    void rewrites(const Module &module) {
        std::ostringstream lines;
        write_rewrites(_program, module, lines);
        section(module.file->path).add_text(lines.view());
    }

    /**
     * Keep the `worddoc` lines: each line of the Markdown of every entry of WORDS but the shared ones, under its key,
     * a builtin's with the shared builtin text's first paragraph as its note; then of the shared text of each key of
     * `_unlisted` under that key.
     */
    void word_docs() {
        auto write_text = [this](const std::string &key, const std::string &markdown) {
            for (const auto &line : std::views::split(markdown, '\n')) {
                keep("worddoc", "", key, std::string_view(line.begin(), line.end()));
            }
        };
        std::string_view note = find_word(WordKind::Builtin, "")->text;
        note = note.substr(0, note.find('\n') + 1);  // the shared builtin text's first paragraph, with its '\n'

        for (const Word &entry : WORDS) {
            if (!entry.name.empty()) {  // the shared entries go out under _unlisted's keys
                write_text(word_key(entry), word_markdown(entry, entry.kind == WordKind::Builtin ? note : ""));
            }
        }

        for (const auto &[key, shared] : _unlisted) {
            write_text(key, word_markdown(*shared, ""));
        }
    }

private:
    /**
     * Keep the `export` lines of `module`, which an importer names as `m`, and whose names declared in `module`'s file
     * and C names are among those the file sees unqualified (spec 2.5): for each name `m::name` reaches, how it
     * resolves, where that differs from what the first module `module` passes on whole resolves it to, and a `passes`
     * line for each such module, in the imports' order. A module that passes on `module` in turn, a cycle, is not
     * inherited from.
     */
    void exports(const Module &module) {
        std::vector<const Module *> passed;

        for (const Import &import : module.imports.imports) {
            bool whole = import.passes_whole && import.target != nullptr;

            if (whole && std::ranges::find(import.target->reexports, &module) == import.target->reexports.end()) {
                passed.push_back(import.target);
                keep("passes", module.file->path, FileNumber{import.target->file->path});
            }
        }

        private_c_names(module);

        for (const std::string &name : reached_names(module)) {
            std::optional<Declared> own = resolved(module, name);
            std::optional<Declared> inherited;

            for (size_t i = 0; !inherited && i < passed.size(); i++) {
                inherited = resolved(*passed[i], name);
            }

            if (own != inherited) {
                keep("export", module.file->path, name, own.value_or(Declared{}));
            }

            shadowed_c_name(module, name);
        }
    }

    /** Every name `m::name` may reach when `m` names `module` (spec 2.5), statics and ambiguous ones included. */
    static std::set<std::string> reached_names(const Module &module) {
        std::set<std::string> names;
        auto add_names = [&names](const auto &map) {
            std::ranges::for_each(map, [&names](const auto &entry) { names.insert(entry.first); });
        };

        for (const Module *source : module.reexports) {
            add_names(source->scope.symbols);
        }

        add_names(module.scope.symbols);

        std::ranges::for_each(module.c_exposed | std::views::keys | std::views::filter(std::not_fn(is_tag_key)),
                              [&](std::string_view key) { names.emplace(key); });

        return names;
    }

    /** Whether `module` declares `name` for its importers, itself or through an `import c` header of its own. */
    static bool declares(const Module &module, const std::string &name) {
        NameMeaning found = meaning_in(module, module, name);

        return found.cove.empty() ? found.c != nullptr && owns(module, name)
                                  : found.cove[0]->module == &module && !found.cove[0]->is_static;
    }

    /**
     * The names `module` offers its importers as their source: those it declares, or, if it declares none, those its
     * export lists name and those that each module it passes on whole offers. So a module that passes on another whole,
     * as std's files without a target file do, offers no name that the other only takes from a third for its own
     * declarations. `visited` holds the modules already asked, as imports may form a cycle.
     */
    static std::set<std::string> offered_names(const Module &module, std::set<const Module *> &visited) {
        visited.insert(&module);
        std::set<std::string> names = reached_names(module);
        std::erase_if(names, [&](const std::string &name) { return !declares(module, name); });

        if (!names.empty()) {
            return names;
        }

        for (const Import &import : module.imports.imports) {
            names.insert(import.passed_names.begin(), import.passed_names.end());

            if (import.passes_whole && import.target != nullptr && !visited.contains(import.target)) {
                names.merge(offered_names(*import.target, visited));
            }
        }

        return names;
    }

    /**
     * Keep a `cprivate` line for each C name `module`'s own headers make visible to it that it does not pass on, which
     * its own file sees but its importers do not (spec 2.2).
     */
    void private_c_names(const Module &module) {
        for (std::string_view key : c_keys(module, true)) {
            bool hidden = !is_tag_key(key) && !module.c_exposed.contains(key);
            std::string name(key);

            if (auto c = hidden ? c_declared(c_meaning(module, name)) : std::nullopt) {
                keep("cprivate", module.file->path, name, c->first, c_target(*c->second, name));
            }
        }
    }

    /**
     * Keep a `cname` line for the C name `name` that `module` exposes when a Cove declaration of that name is what
     * `m::name` reaches (spec 2.5), so that its importers' scope completion still has the C name they see (spec 2.2).
     */
    void shadowed_c_name(const Module &module, const std::string &name) {
        bool shadowed = module.c_exposed.contains(name) && !meaning_in(module, module, name).cove.empty();
        auto c = shadowed ? c_declared(c_meaning(module, name)) : std::nullopt;

        if (c) {
            keep("cname", module.file->path, name, c->first, c_target(*c->second, name));
        }
    }

    /**
     * What `m::name` names when `m` names `module` (spec 2.5): the one Cove declaration, else the C name or macro
     * `module` exposes; nothing if it names nothing or is ambiguous.
     */
    std::optional<Declared> resolved(const Module &module, const std::string &name) {
        NameMeaning found = meaning_in(module, module, name);

        if (const Symbol *sym = found.sym()) {
            return declared(*sym);
        }

        auto c = found.c != nullptr ? c_declared(*found.c) : std::nullopt;

        return c ? std::optional(Declared{c->first, c_target(*c->second, name)}) : std::nullopt;
    }

    /**
     * Keep a `binding` line for each module name the file binds, which it can put before `::`, and an `import` line for
     * each name its imports bind unqualified, listed or by `*` (spec 2.5); an ambiguous `*` name binds none.
     */
    void bindings() {
        const std::string &file = _module->file->path;

        for (const auto &[name, bound] : _module->scope.module_bindings) {
            keep("binding", file, name, FileNumber{bound.module()->file->path});
        }

        for (const auto &[name, bound] : _module->scope.imported) {
            keep("import", file, name, declared(*bound.sym));
        }
    }

    /**
     * Write a `block` line for each scope a body opens (C23 6.2.1): a function definition's, from its name to its `}`,
     * which holds its parameters and type parameters, then each compound statement's and each `for`'s. A body that did
     * not parse, which `cove check` goes on past, leaves no nodes and so gives no line; a `partial` line marks it at
     * its function's name, so that an editor can keep an earlier index and say which body does not parse.
     */
    void blocks() {
        for (const Decl &decl : _module->ast.all<Decl>()) {
            bool in_impl = decl.sym != nullptr && decl.sym->impl != nullptr;

            if (decl.body != nullptr) {
                block(decl.name.loc, decl.body->end_loc, decl.has_self ? "method" : in_impl ? "impl" : "function");
            } else if (decl.has_body) {
                keep("partial", decl.name.loc);
            }
        }

        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
            if (stmt.kind == StmtKind::Compound || stmt.kind == StmtKind::For) {
                block(stmt.loc, stmt.end_loc, "block");
            }
        }

        scope_blocks();
    }

    /**
     * Write a `generic` block over each generic struct, from its name to its `}`, and each generic impl, from `impl`
     * to its `}`, which holds their type parameters; and a `prototype` block over each parameter list but a function
     * definition's, from its `(` to its `)`, which holds parameters of prototype scope (C23 6.2.1).
     */
    void scope_blocks() {
        std::set<const Type *> defined;  // each function definition's own type, whose parameters its block holds

        for (const Decl &decl : _module->ast.all<Decl>()) {
            if (decl.has_body) {
                defined.insert(decl.type);
            }
        }

        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            if (!tag.type_params.empty() && tag.has_body) {
                block(tag.name.segments.back().loc, tag.body_end, "generic");
            }
        }

        for (const ImplDecl &impl : _module->ast.all<ImplDecl>()) {
            if (!impl.type_params.empty()) {
                block(impl.loc, impl.end_loc, "generic");
            }
        }

        for (const TraitDecl &trait : _module->ast.all<TraitDecl>()) {
            if (!trait.type_params.empty()) {
                block(trait.loc, trait.end_loc, "generic");
            }
        }

        for (const Type &type : _module->ast.all<Type>()) {
            if (type.kind == TypeKind::Function && !defined.contains(&type)) {
                block(type.loc, type.end_loc, "prototype");
            }
        }
    }

    /**
     * Write a `dot` line at each `.`, `->` and `?.` whose operand's type is known, with the name of the type whose
     * members it reaches: the operand's, or for `->` what it points to.
     */
    void dots() {
        for (const Expr &expr : _module->ast.all<Expr>()) {
            const Loc &at = expr.access->op_loc;
            const SemType *type = expr.kind == ExprKind::Member && expr.lhs != nullptr ? expr.lhs->sem : nullptr;
            bool through = type != nullptr && (type->kind == SemKind::Pointer || type->kind == SemKind::Array);
            type = expr.op == "->" ? (through ? type->base : nullptr) : type;

            if (type != nullptr && type->kind != SemKind::Unknown && at.file == _module->file.get()) {
                const TypeName &name = type_name(type);
                keep("dot", at, FileNumber{name.first}, name.second);
            }
        }
    }

    /**
     * The parameters a named argument not finished may name, at its `.`, in order, each with its name's place, for
     * completion (spec 7.16).
     */
    void arguments() {
        for (const Expr &expr : _module->ast.all<Expr>()) {
            for (const ArgName &named : expr.called->arg_names) {
                for (size_t k = 0; k < named.offered.size(); k++) {
                    if (!named.offered[k].name.name.empty() && named.dot.file == _module->file.get()) {
                        keep("argument", named.dot, named.offered[k].name.name, described(named.offered_types[k]),
                              named.offered[k].name.loc);
                    }
                }
            }
        }
    }

    /** The offsets of the names of `_module` that libclang answered are clang builtins (CAnswer::Builtin, spec 2.4). */
    std::set<uint32_t> builtin_names() const {
        std::set<uint32_t> offsets;

        for (const NameFinding &finding : _module->name_findings) {
            if (finding.problem == NameProblem::Unknown &&
                c_name_answer(_program, *_module, *finding.path) == CAnswer::Builtin) {
                offsets.insert(finding.path->segments.back().loc.offset);
            }
        }

        return offsets;
    }

    /**
     * The `word` line of each keyword token, attribute name token and word of the import section, in order: an
     * attribute's name follows `[[` or a `,` of its list, with its `:: name`, and a `(`, `,` or `]` follows it (C23
     * 6.7.13.2); a list ends at its `]` or at a token its grammar does not allow there, as the parser stops; a keyword
     * anywhere else is one, also among an attribute's arguments; and so is each identifier token that names a clang
     * builtin (builtin_names).
     */
    void words() {
        for (const Token &t : _module->imports.words) {
            word(t, std::string(t.text));
        }

        const std::vector<Token> &tokens = _module->tokens;
        auto is_name = [](const Token &t) {
            return t.kind == TokenKind::Identifier || t.kind == TokenKind::Keyword;
        };
        std::set<uint32_t> builtins = builtin_names();
        bool list = false;
        bool name = false;
        int depth = 0;

        // Every `[` and `]` is followed by a token, at least the closing Eof, and every name and `::` by one.
        for (size_t i = 0; i < tokens.size(); i++) {
            const Token &t = tokens[i];
            bool top = list && depth == 0;
            bool named = top && name && is_name(t);
            bool prefixed = named && tokens[i + 1].is("::") && is_name(tokens[i + 2]);
            const Token &after = tokens[named ? i + (prefixed ? 3 : 1) : i];

            if (!list && t.is("[") && tokens[i + 1].is("[")) {
                list = name = true;
                i++;
            } else if (top && t.is("]")) {
                list = false;
                i += tokens[i + 1].is("]");
            } else if (top && t.is(",")) {
                name = true;
            } else if (named && (after.is("(") || after.is(",") || after.is("]"))) {
                const Token &last = prefixed ? tokens[i + 2] : t;
                std::string attribute =
                    (prefixed ? canonical_attribute_name(t.text) + "::" : "") + canonical_attribute_name(last.text);
                std::string key = "[[" + attribute + "]]";

                // An unknown attribute is the parser's error, with no text, unless prefixed: it shares one text.
                if (prefixed || find_word(WordKind::Attribute, attribute) != nullptr ||
                    find_word(WordKind::CoveAttribute, last.text) != nullptr) {
                    word(t, key);
                }

                if (prefixed) {
                    word(last, key);
                    i += 2;

                    if (find_word(WordKind::CompilerAttribute, attribute) == nullptr) {
                        _unlisted.emplace(key, find_word(WordKind::CompilerAttribute, ""));
                    }
                }

                name = false;
            } else {
                list = list && (!top || (!name && t.is("(")));
                depth += list ? int(t.is("(")) - int(t.is(")")) : 0;

                if (t.kind == TokenKind::Keyword) {
                    word(t, std::string(t.text));
                } else if (builtins.contains(t.loc.offset)) {
                    word(t, std::string(t.text));

                    if (find_word(WordKind::Builtin, t.text) == nullptr) {
                        _unlisted.emplace(t.text, find_word(WordKind::Builtin, ""));
                    }
                }
            }
        }
    }

    /** Write the `word` line of `token`, under `key`, which word_docs gives a text. */
    void word(const Token &token, const std::string &key) {
        keep("word", token.loc, token.text.size(), key);
    }

    /**
     * The name of `type` without its qualifiers, whose members `members` keeps: its spelling in full (in_full), in the
     * file that declares its struct, union, enum or type parameter, through pointers and arrays; ` #2` follows the
     * spelling for a second type of that file spelled so, as each function's `T`.
     */
    const TypeName &type_name(const SemType *type) {
        type = _program.types.without_quals(type);
        const TypeName *&known = _type_names[type];

        if (known == nullptr) {
            const SemType *base = type;

            for (; base->kind == SemKind::Pointer || base->kind == SemKind::Array; base = base->base) {
            }

            const TagInfo *tag = base->kind == SemKind::Tag ? base->tag : nullptr;
            const Loc at = base->kind == SemKind::Param              ? base->param->name.loc
                           : tag != nullptr && tag->sym != nullptr   ? declared_at(*tag->sym)
                           : tag != nullptr && tag->def != nullptr   ? tag->def->loc
                                                                     : Loc{};
            bool c_tag = at.file == nullptr && tag != nullptr;
            TypeName name{c_tag ? std::string_view(tag->c_place.file) : target_of(at).file, in_full(type)};
            const std::string spelled = name.second;

            for (size_t n = 2; _receivers.contains(name); n++) {
                name.second = spelled + " #" + std::to_string(n);
            }

            known = &_receivers.emplace(std::move(name), type).first->first;
        }

        return *known;
    }

    /**
     * A struct that a level's type composes, at one depth (spec 5.2): its type, its path, the names of the composed
     * fields that reach it, as `a.c`, and the structs on that path, the level's type first.
     */
    struct Composed {
        const SemType *type;
        std::string path;
        std::vector<const SemType *> on;
    };

    /**
     * Keep the `member` lines of `type`, named `of` (type_name), as completion offers them after `.` (spec 3.4, 4.1,
     * 5.2): at each pointer level, outermost first, its members, then one depth at a time those of the structs its
     * composed fields hold, by each path, but not a struct already on it, as the checker's `next_depth` walks them;
     * each level and depth one rank more, and within one, by name; each `member` line ending in whether `x.name` can
     * call it, then its path; then the type's `shadowed` lines (shadowed_lines).
     */
    void receiver_members(const TypeName &of, const SemType *type) {
        uint32_t rank = 0;

        for (const SemType *level = type; level != nullptr; level = pointee(level)) {
            std::vector<Composed> depth{{level, "", {level}}};

            for (; !depth.empty(); rank++) {
                // This rank's lines after the rank, sorted by name: the member's, its impl function, applies, owner,
                // path.
                std::set<std::tuple<std::string, std::string_view, Target, std::string, const Symbol *, bool,
                                    std::string, std::string>> lines;
                std::vector<Composed> next;

                for (const Composed &each : depth) {
                    own_members(each.type, [&](const std::string &name, const char *kind, const Target &at,
                                               const SemType *member_type, const Symbol *function, bool applies,
                                               const std::string &owner) {
                        lines.emplace(name, kind, at, described(member_type), function, applies, owner, each.path);
                        const SemType *held = _program.types.without_quals(member_type);

                        if (function != nullptr) {
                            shadowed_lines(of, each, *function);
                        }

                        if (std::string_view(kind) == "composed" && std::ranges::find(each.on, held) == each.on.end()) {
                            next.push_back({held, each.path.empty() ? name : each.path + '.' + name, each.on});
                            next.back().on.push_back(held);
                        }
                    });
                }

                for (const auto &[name, kind, at, member_type, function, applies, owner, path] : lines) {
                    keep("member", of.first, of.second, name, kind, at, member_type, rank, function != nullptr, owner,
                         applies, path);
                }

                depth = std::move(next);
            }
        }
    }

    /** What a pointer points to, without its qualifiers; null for another type. */
    const SemType *pointee(const SemType *type) {
        return type->kind == SemKind::Pointer ? _program.types.without_quals(type->base) : nullptr;
    }

    /**
     * A member's name, kind, place as a target, type, its impl function for a method of an impl, whose scope rule
     * decides whether a file can call it (spec 3.5), else null, whether `x.name` can call it, and for a C member its
     * struct's or union's name (owner_of).
     */
    using MemberSink = std::function<void(const std::string &, const char *, const Target &, const SemType *,
                                          const Symbol *, bool, const std::string &)>;

    /**
     * Give `sink` the members of `type` itself: the fields of a struct, union or instance; the methods of its impls
     * (functions_of), a generic's and a C tag declaration's included, with the instance's types, callable where the
     * impl applies to it (impl_applies); for a type parameter, its bounds' functions (bound_methods).
     */
    void own_members(const SemType *type, const MemberSink &sink) {
        TagInfo *tag = type->kind == SemKind::Tag && type->tag->kind != TagKind::Enum ? type->tag : nullptr;
        bool instance = tag != nullptr && !tag->type_args.empty();
        bool built = tag != nullptr && tag->fields_state == FieldsState::Built;
        const std::vector<Field> *fields = instance ? _program.types.instance_fields(*tag) : built ? &tag->fields : nullptr;

        for (size_t i = 0; fields != nullptr && i < fields->size(); i++) {
            const Field &field = (*fields)[i];
            sink(field.name, field.is_composed ? "composed" : "property", field_target(field), field.type, nullptr,
                 true, owner_of(field));
        }

        for (const Symbol *function : functions_of(_program.impls, type).every_function()) {
            const SemType *typed = function->decl->has_self ? function_type(type, *function) : nullptr;

            if (typed != nullptr) {
                sink(function->name, "method", target_of(function->loc), typed, function,
                     impl_applies(_program.impls, _program.types, *function->impl, type), "");
            }
        }

        if (type->kind == SemKind::Param) {
            bound_methods(type, sink);
        }
    }

    /**
     * Give `sink` the functions of type parameter `type`'s bounds that `x.name` looks up (bound_function, spec 8.7),
     * `type` for `Self` and the bound's arguments for the trait's parameters, each saying whether a body may call it: a
     * method of a trait other than an operator trait, or `Ord`'s (callable_on_bound), not a static function.
     */
    void bound_methods(const SemType *type, const MemberSink &sink) {
        for (const NamePath &bound : type->param->bounds) {
            const TraitDecl *trait = bound.to.sym() != nullptr ? bound.to.sym()->trait_def : nullptr;
            Substitution self =
                trait != nullptr ? bind_trait_params(*trait, type, bound.type_arg_types) : Substitution{};

            for (const DeclGroup *group : trait != nullptr ? trait->items : std::vector<DeclGroup *>{}) {
                if (const Decl *decl = group->decl; decl != nullptr) {
                    if (bound_function(bound, decl->name.name) == decl) {
                        sink(decl->name.name, decl->has_self ? "method" : "function", target_of(decl->name.loc),
                             _program.types.substitute(decl->sem, self), nullptr,
                             decl->has_self && callable_on_bound(*bound.to.sym()), "");
                    }
                }
            }
        }
    }

    /**
     * Keep a `shadowed` line for each module whose call `x.name()` on a value of the struct `at` holds, by
     * its path in the type named `of`, does not reach its impl method `function`, which the module can call (spec 3.4,
     * 3.5): where reach finds it shadowed, by an inherent method in the module's scope or by a field or swizzle of the
     * name.
     */
    void shadowed_lines(const TypeName &of, const Composed &at, const Symbol &function) {
        const TypeFunctions &functions = functions_of(_program.impls, at.type);

        for (const auto &module : _program.modules) {
            if (reach(at.type, functions, function, *module) == Reach::Shadowed) {
                keep("shadowed", of.first, of.second, FileNumber{module->file->path}, at.path, function.loc);
            }
        }
    }

    /** Write a block line: its start and end, the `}` or the last token of a `for`, and its kind. */
    void block(const Loc &from, const Loc &to, const char *kind) {
        if (to.file != nullptr) {
            keep("block", from, spot_of(to), kind);
        }
    }

    /**
     * Keep a `tag` line for each tag the file can name after `struct`, `union` or `enum`: its module's Cove tags, those
     * its imports bind and the C tags its module sees (spec 2.2), each under its keyword, with its declaration.
     */
    void tags() {
        auto add = [this](TagKind kind, const std::string &name, const Target &to) {
            if (to != NO_TARGET) {
                keep("tag", _module->file->path, tag_keyword(kind), name, to);
            }
        };

        auto add_symbol = [&add](const std::string &name, const Symbol &sym) {
            if (sym.kind == SymbolKind::Tag) {
                add(sym.tag_kind, name, target_of(declared_at(sym)));
            }
        };

        for (const auto &[name, sym] : _module->scope.symbols) {
            add_symbol(name, *sym);
        }

        for (const auto &[name, bound] : _module->scope.imported) {
            add_symbol(name, *bound.sym);
        }

        for (std::string_view key : c_keys(*_module, false)) {
            if (const TagInfo *tag = is_tag_key(key) ? c_meaning(*_module, std::string(key)).tag_info : nullptr) {
                add(tag->kind, without_keyword(tag->name()), c_tag_target(*tag));
            }
        }
    }

    /**
     * Each imported module's name, to the module's file, and each segment of its path; each listed name, to what it
     * names, a C name as `m::name` resolves it, or as the module sees it for a C header's list.
     */
    void imports() {
        for (const Import &import : _module->imports.imports) {
            import_path(import);
            statement(import);

            for (const ImportedName &listed : import.names) {
                auto bound = _module->scope.imported.find(listed.binding);
                const CMeaning *c = import.target != nullptr ? meaning_in(*_module, *import.target, listed.name).c
                                                             : &c_meaning(*_module, listed.name);
                auto c_name = c != nullptr ? c_declared(*c) : std::nullopt;

                if (bound != _module->scope.imported.end() && bound->second.entry == &listed) {
                    const Symbol &sym = *bound->second.sym;
                    Target to = target_of(declared_at(sym));
                    record("use", Ident{listed.name, listed.loc}, symbol_kind(sym), to);
                    record("use", Ident{listed.binding, listed.binding_loc}, symbol_kind(sym), to);
                } else if (c_name) {
                    record("use", Ident{listed.name, listed.loc}, c_name->first, c_target(*c_name->second, listed.name));
                }
            }
        }
    }

    /** A module import's path segments, then the name it binds, which `as` may give, to the imported module. */
    void import_path(const Import &import) {
        record("use", Ident{import.binding, import.binding_loc}, "namespace", path_uses(import.path, import.path_locs));
    }

    /**
     * Each segment of a module path, as a module name: to the module the path up to it names when the program loaded
     * one, else to none.
     *
     * @returns the last segment's target.
     */
    Target path_uses(const std::vector<std::string> &path, const std::vector<Loc> &path_locs) {
        std::string name;
        Target to;

        for (size_t i = 0; i < path_locs.size(); i++) {
            name += (i == 0 ? "" : "::") + path[i];
            const Module *module = loaded(name);
            to = module != nullptr ? target_of(*module) : NO_TARGET;
            record("use", Ident{path[i], path_locs[i]}, "namespace", to);
        }

        return to;
    }

    /**
     * Keep the `exportstmt` line of each export line, from its `export` to its `;`, with its path's places, and record
     * what it names: a module path's segments as an import path's, and each list entry's module name before `::`, then
     * the entry, to what it passes on (spec 2.2).
     */
    void export_lines() {
        for (const Export &line : _module->imports.exports) {
            bool path = !line.path.empty();
            Spot path_end = path ? spot_of(line.path_locs.back(), line.path.back().size()) : Spot{};
            keep("exportstmt", line.loc, spot_of(line.end), spot_of(path ? line.path_locs[0] : Loc{}), path_end,
                 join_path(line.path, "::"));
            path_uses(line.path, line.path_locs);

            for (const ExportedName &entry : line.names) {
                exported_entry(entry);
            }
        }
    }

    /**
     * Keep, for each doc statement of the module (spec 2.8), a `span` line from its first `[` to after its `;` and a
     * `doc` line of its comment, both at its first entry's place, which no record targets; and for each entry a
     * `cdocentry` line, which ends with whether a paragraph belongs to it, and a `use` record at its name, or its
     * member's, to the C declaration the build has.
     */
    void c_doc_statements() {
        for (const CDoc &statement : _module->ast.c_docs) {
            Target at = target_of(statement.entries[0].loc);
            span_line(at, statement.loc, statement.end, statement.end.line());
            doc_line(at, statement.doc);

            for (const CDocEntry &entry : statement.entries) {
                const Ident &last = entry.last();
                size_t length = last.loc.offset + last.name.size() - entry.loc.offset;
                bool own = lines_of_others(statement, entry).has_value();
                keep("cdocentry", entry.loc, length, c_doc_shape(entry), own ? "1" : "", c_doc_kind(entry));

                if (entry.field != nullptr) {
                    record("use", entry.member, "property", field_target(*entry.field), "", entry.tag->name());
                } else if (!entry.keyword.empty() && entry.member.name.empty() && entry.tag != nullptr) {
                    const char *kind = entry.tag->kind == TagKind::Enum ? "enum" : "struct";
                    record("use", entry.name, kind, c_tag_target(*entry.tag));
                } else if (entry.keyword.empty() && entry.member.name.empty() && entry.c_name != nullptr) {
                    const CName &c = *entry.c_name;
                    record("use", entry.name, c_kind(c, c.kind == CKind::Typedef), c_target(c, entry.name.name));
                }
            }
        }
    }

    /**
     * What a doc statement's name is where its `use` record does not tell: for a typedef or a macro that names a type,
     * `number` when that is an arithmetic type and `type` for any other; `variable` for a variable and for a macro that
     * stands for an object by a declaration it names, as `errno` does; else empty.
     */
    static std::string c_doc_kind(const CDocEntry &entry) {
        const CName *c = entry.keyword.empty() && entry.member.name.empty() ? entry.c_name : nullptr;

        if (c == nullptr || c->type == nullptr) {
            return "";
        }

        if (c->is_type()) {
            return is_arithmetic(c->type) || c->type->scalar ? "number" : "type";
        }

        // A string literal and a function have an address too, but the one names nothing and the other is no object. What
        // a macro names is not read where it stands for an object of an incomplete type, whose type is unknown.
        bool named = !c->references.empty() || c->type->kind == SemKind::Unknown;
        bool object = c->addressable && c->type->kind != SemKind::Function && named;

        return object || c->kind == CKind::Variable ? "variable" : "";
    }

    /**
     * A `cdocentry` line's parameters and results: for a C function, its named parameters, with `...` after them for a
     * variadic one, and its results, 0 or 1; for a function-like macro, its parameters so and `-`, as a call's type
     * depends on its arguments; `-` and `-` for anything else; `?` and `?` for an entry the build does not declare.
     */
    static std::string c_doc_shape(const CDocEntry &entry) {
        const CName *c = entry.keyword.empty() && entry.member.name.empty() ? entry.c_name : nullptr;
        const SemType *type = c != nullptr && c->kind == CKind::Function ? c->type : nullptr;

        if (!documented_place(entry)) {
            return "?\t?";
        }

        if (type != nullptr && type->kind == SemKind::Function) {
            std::string variadic = type->variadic ? "..." : "";

            return std::to_string(type->params.size()) + variadic + (is_void(type->base) ? "\t0" : "\t1");
        }

        if (c != nullptr && c->function_like) {
            return std::to_string(c->params) + (c->variadic ? "..." : "") + "\t-";
        }

        return "-\t-";
    }

    /**
     * An export list entry's `m` as a module name, and its name to what it passes on: the one declaration `m::name`
     * names, else the C name the import's module passes on, or, for a bare entry no import gives, the module's own.
     */
    void exported_entry(const ExportedName &entry) {
        Ident qualifier{entry.qualifier, entry.qualifier_loc};
        qualifier_line(qualifier);
        const Module *target = entry.import != nullptr ? entry.import->target : nullptr;

        if (target != nullptr && !entry.qualifier.empty()) {
            record("use", qualifier, "namespace", target_of(*target));
        }

        bool own = entry.import == nullptr && owns(*_module, entry.name);
        NameMeaning found = target != nullptr ? meaning_in(*_module, *target, entry.name)
                            : own             ? NameMeaning{{}, &c_meaning(*_module, entry.name)}
                                              : NameMeaning{};
        auto c_name = found.c != nullptr ? c_declared(*found.c) : std::nullopt;

        if (const Symbol *sym = found.sym()) {
            record("use", Ident{entry.name, entry.loc}, symbol_kind(*sym), target_of(declared_at(*sym)));
        } else if (c_name) {
            record("use", Ident{entry.name, entry.loc}, c_name->first, c_target(*c_name->second, entry.name));
        }
    }

    /** The start and the end of `span` of `file`. */
    static TextRange range_of(const SourceFile &file, const ByteSpan &span) {
        const Spot begin = loc_at(file, span.begin).spot();
        const Spot end = loc_at(file, span.end).spot();

        return {begin.line, begin.col, end.line, end.col};
    }

    /**
     * Keep the `unused` line of each of `unused`, the findings of one import: its place, message, fix and share of the
     * fix that removes all of them, each span with the first finding in it.
     */
    void unused_lines(const std::vector<UnusedImport> &unused) {
        const Import &import = *unused[0].import;
        const SourceFile &file = *import.loc.file;
        std::vector<uint32_t> entries;

        for (const UnusedImport &finding : unused) {
            if (!finding.entry.empty()) {
                entries.push_back(finding.loc.offset);
            }
        }

        std::vector<ByteSpan> all = import_removal(*unused[0].module, import, entries);
        auto next = all.begin();

        for (const UnusedImport &finding : unused) {
            auto listed = std::ranges::find(import.names, finding.loc.offset,
                                            [](const ImportedName &name) { return name.loc.offset; });
            Spot end = listed != import.names.end() ? spot_of(listed->binding_loc, listed->binding.size())
                                                    : spot_of(entries.empty() ? import.end : finding.loc, 1);
            bool own = next != all.end() && next->begin <= finding.loc.offset;
            std::vector<uint32_t> alone(entries.empty() ? 0 : 1, finding.loc.offset);
            keep("unused", finding.loc, end, unused_import_message(finding), unused_import_title(finding),
                 range_of(file, import_removal(*unused[0].module, import, alone)[0]),
                 own ? range_of(file, *next++) : TextRange{});
        }
    }

    /**
     * Keep the `importstmt` line of `import`, with the insertion that lists another name in it, and an `importentry`
     * line for each listed name and `*`, with the span whose removal unlists it: from its `import` to its `;`, with
     * ends after their last byte.
     */
    void statement(const Import &import) {
        const SourceFile &file = *_module->file;
        auto entry = [&](const Loc &loc, const Spot &end, const std::string &name) {
            keep("importentry", import.loc, spot_of(loc), end, name,
                 range_of(file, import_removal(*_module, import, {loc.offset})[0]));
        };
        bool path = !import.path.empty();
        Edit listing = list_edit(*_module, import, "*");
        Spot path_end = path ? spot_of(import.path_locs.back(), import.path.back().size()) : Spot{};
        keep("importstmt", import.loc, spot_of(path ? import.path_locs[0] : Loc{}), path_end,
             spot_of(import.binding_loc, import.binding.size()), spot_of(import.end), import.module_name(),
             import.binding, spot_of(path ? listing.at : Loc{}), path ? listing.text : "");

        for (const ImportedName &listed : import.names) {
            entry(listed.loc, spot_of(listed.binding_loc, listed.binding.size()), listed.name);
        }

        if (import.is_wildcard) {
            entry(import.wildcard_loc, spot_of(import.wildcard_loc, 1), "*");
        }
    }

    /** The module the program loaded as `name` (`util::text`), or null. */
    const Module *loaded(const std::string &name) const {
        auto found =
            std::ranges::find_if(_program.modules, [&name](const auto &module) { return module->name == name; });

        return found != _program.modules.end() ? found->get() : nullptr;
    }

    /**
     * Every declaration: of tags, fields, enumerators, traits, functions, variables, typedefs and parameters; a typed
     * discard declares nothing (spec 6.3).
     */
    void declarations() {
        // The name each struct's or union's fields are reached by: its own, or, for an anonymous one, the typedef's that
        // names it, and for one with no declarator in another, whose fields are the other's (C23 6.7.3.2), the other's.
        std::unordered_map<const TagDecl *, std::string> reached;
        auto reach = [&reached](auto &self, const TagDecl &tag, const std::string &name) -> void {
            reached[&tag] = name;

            for (const DeclGroup *group : tag.members) {
                if (group->decl == nullptr && group->base != nullptr && group->base->tag != nullptr &&
                    !group->base->tag->has_name()) {
                    self(self, *group->base->tag, name);
                }
            }
        };

        for (const DeclGroup &group : _module->ast.all<DeclGroup>()) {
            if (group.base != nullptr && group.base->tag != nullptr && (group.storage & STORAGE_TYPEDEF) != 0 &&
                !group.base->tag->has_name() && group.decl != nullptr) {
                reach(reach, *group.base->tag, group.decl->name.name);
            }
        }

        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            if (tag.has_name()) {
                reach(reach, tag, tag.name.segments.back().name);
            }
        }

        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            const Ident *name = tag.has_name() ? &tag.name.segments.back() : nullptr;

            if (tag.has_body && name != nullptr) {
                declare(*name, tag.kind == TagKind::Enum ? "enum" : "struct", tag.name.to.sym());
                span(*name, tag.loc, tag.signature_end, tag.body_end.line());
            }

            for (const DeclGroup *group : tag.members) {
                if (const Decl *decl = group->decl; decl != nullptr) {
                    declare(decl->name, "property", nullptr, decl->sem, reached[&tag]);
                }
            }

            for (const Enumerator &value : tag.enumerators) {
                declare(value.name, "enumMember", value.sym);
                span(value.name, value.name.loc, value.end, value.end.line());
                value_line(value, name);
            }
        }

        for (const TraitDecl &trait : _module->ast.all<TraitDecl>()) {
            declare(trait.name, "interface", trait.sym);
            span(trait.name, trait.loc, trait.signature_end, trait.end_loc.line());

            for (const DeclGroup *group : trait.items) {
                if (const Decl *decl = group->decl; decl != nullptr) {
                    declare(decl->name, decl->has_self ? "method" : "function", nullptr, decl->sem, trait.name.name);
                }
            }
        }

        std::set<const Decl *> discards;  // the typed discards, `T _`, which declare nothing (spec 6.3)

        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
            for (const DeclGroup *element : stmt.elements) {
                if (element != nullptr && is_typed_discard(*element)) {
                    discards.insert(element->decl);
                }
            }
        }

        for (const Decl &decl : _module->ast.all<Decl>()) {
            if (discards.contains(&decl)) {
                continue;
            }

            bool is_typedef = decl.group != nullptr && (decl.group->storage & STORAGE_TYPEDEF) != 0;
            const char *kind =
                is_typedef ? "type" : decl.has_self ? "method" : decl.is_function() ? "function" : "variable";
            declare(decl.name, kind, decl.sym, decl.sem);
            type_line(decl.name, type_target(decl.type, decl.sem));

            if (is_typedef && spells(decl.name)) {
                number_line(target_of(decl.name.loc), "", decl.sem);
            }

            bool exported = find_attribute(decl.attrs, "export") != nullptr ||
                            (decl.group != nullptr && find_attribute(decl.group->attrs, "export") != nullptr);

            if (exported && decl.sym != nullptr && spells(decl.name)) {
                facts(decl.name.loc).exported = decl.sym->c_name;
            }

            if (decl.group != nullptr && decl.end_loc.file != nullptr) {
                decl_span(decl);
            }
        }

        _module->ast.each_type_param_list([this](const std::vector<TypeParam> &params) { type_params(params); });
        type_param_docs();

        for (const ImplDecl &impl : _module->ast.all<ImplDecl>()) {
            impl_head(impl);
            path(impl.trait, nullptr, true);
        }

        for (const Type &type : _module->ast.all<Type>()) {
            for (const Param &param : type.params) {
                declare(param.name, "parameter", nullptr, param.sem);
                type_line(param.name, type_target(param.type, param.sem));

                if (param.loc.file != nullptr) {
                    span(param.name, param.loc, after(param.name), param.name.loc.line());
                }
            }

            declare(type.rare->va_param.name, "parameter", nullptr, type.rare->va_param.sem);
        }
    }

    /**
     * Keep the `impl` line of `impl`: where its head is (head_place), where its trait is, and `type`, where the type it
     * is on is declared (impl_type_place); and a `span` line at its head, from its `impl` to its `{`.
     */
    void impl_line(const ImplInfo &impl, const Target &type) {
        const ImplDecl &decl = *impl.decl;
        const Loc trait = impl.trait != nullptr ? declared_at(*impl.trait) : Loc{};
        Target at = head_place(impl);
        keep("impl", at, trait, type);
        span_line(at, decl.loc, decl.signature_end, decl.end_loc.line());
    }

    /** Where an impl's head is, as a target: its last name segment, else its `impl` keyword (`impl int`). */
    static Target head_place(const ImplInfo &impl) {
        return target_of(head_loc(*impl.decl));
    }

    /** The place head_place spells, of `impl`. */
    static const Loc &head_loc(const ImplDecl &impl) {
        return impl.target.segments.empty() ? impl.loc : impl.target.segments.back().loc;
    }

    /**
     * Keep an `alias` line at each typedef that names a type (typedef_names), one for the head of each impl the type
     * has and one for each of its functions (functions_of): the impls a method call and `T::f` search, each line ending
     * in `1` where the impl applies to the type, its bounds met (impl_applies), else `0`.
     */
    void alias_lines() {
        std::set<std::tuple<Target, Target, std::string, bool>> lines;  // two types one name spells may share a line

        for (const auto &[to, name, type] : typedef_names()) {
            const TypeFunctions &functions = functions_of(_program.impls, type);
            // The structured bindings captured by init-captures, which the static analyzer follows.
            auto alias = [&, of = type, &typedef_at = to, &spelled = name](const Target &at, const ImplInfo &impl) {
                bool applies = impl_applies(_program.impls, _program.types, impl, of);
                lines.emplace(typedef_at, at, spelled + trait_part(impl), applies);
            };

            for (const ImplInfo *impl : functions.impls) {
                alias(head_place(*impl), *impl);
            }

            for (const Symbol *function : functions.every_function()) {
                alias(target_of(function->loc), *function->impl);
                unreached_lines(type, functions, *function, to);
            }
        }

        for (const auto &[to, at, spelled, applies] : lines) {
            keep("alias", to, at, spelled, applies);
        }
    }

    /**
     * What the call `x.name()` or `T::name()` that a module writes does with one of a type's impl functions (spec 3.4,
     * 3.5): OutOfScope, the module cannot call the function's impl; Reached, the call reaches it; Ambiguous, the call
     * is ambiguous, the function among its candidates; Shadowed, the call reaches another function of the name and
     * kind, or, for a method, the field or swizzle of the name, which comes first.
     */
    enum class Reach : uint8_t { OutOfScope, Reached, Ambiguous, Shadowed };

    /**
     * What the call of `function`'s name and kind on `type`, whose impl functions are `functions`, that `module` writes
     * does with `function` (Reach): `lookup_impl_function`, which the checker's `x.m()` and `T::f` ask, and for a
     * method `reads_field`.
     */
    static Reach reach(const SemType *type, const TypeFunctions &functions, const Symbol &function,
                       const Module &module) {
        if (!impl_in_scope(module, *function.impl->module)) {
            return Reach::OutOfScope;
        }

        bool method = function.decl->has_self;
        ImplLookup found = lookup_impl_function(functions, function.name, module,
                                                method ? ImplFunctionKind::Method : ImplFunctionKind::Static);

        if ((method && reads_field(type, function.name)) ||
            (found.outcome == ImplLookup::Outcome::Found && found.function != &function)) {
            return Reach::Shadowed;
        }

        return found.outcome == ImplLookup::Outcome::Ambiguous ? Reach::Ambiguous : Reach::Reached;
    }

    /**
     * Keep an `unreached` line for each module that can call `function`, a function of `type`'s impls (spec 3.5), where
     * the call through `to`, a module's own typedef of `type` (_own_typedefs), whose hover reads these lines, does not
     * reach it (spec 3.4): where reach finds it shadowed, by another function of the name and kind or by a field or
     * swizzle, or the call ambiguous.
     */
    void unreached_lines(const SemType *type, const TypeFunctions &functions, const Symbol &function,
                         const Target &to) {
        if (!_own_typedefs.contains(to)) {
            return;
        }

        for (const auto &module : _program.modules) {
            Reach reached = reach(type, functions, function, *module);

            if (reached == Reach::Ambiguous || reached == Reach::Shadowed) {
                keep("unreached", to, FileNumber{module->file->path}, function.loc);
            }
        }
    }

    /** `::` and the name of an impl's trait, or empty for an inherent impl. */
    static std::string trait_part(const ImplInfo &impl) {
        return impl.trait != nullptr ? "::" + impl.trait->name : "";
    }

    /**
     * An impl as its functions' `top` lines name it: its type, `Point`, or for a type with no declaration of its own the
     * type in full (in_full), `float<3>` or `struct geo::Box<struct geo::P>`, then `::` and its trait.
     */
    static std::string impl_spelling(const ImplInfo &impl) {
        const Symbol &type = *impl.type;

        return (type.type != nullptr ? in_full(type.type) : type.name) + trait_part(impl);
    }

    /**
     * A type as the index's containers, `alias` lines and `cove query`'s answers name it, the same in every build: as
     * described, but an instance with every module path, `struct geo::Box<struct geo::P>`.
     */
    static std::string in_full(const SemType *type) {
        return describe_type(type, [](const Symbol &) { return true; });
    }

    /**
     * The type of impl function `function` as `type` has it, a generic impl's parameters bound (impl_arguments), or
     * null where the impl does not decide its parameters for `type` (spec 8.6), whose functions get no line.
     */
    const SemType *function_type(const SemType *type, const Symbol &function) {
        std::optional<std::vector<const SemType *>> arguments =
            impl_arguments(_program.impls, _program.types, *function.impl, type);

        if (!arguments) {
            return nullptr;
        }

        return _program.types.substitute(function.decl->sem, bind_function_type_args(function, *arguments));
    }

    /**
     * Keep a `static` line at `to`, the place of a segment before `::`, in the module being written, for `type`, the
     * type that segment names (Qualifier::type): for each static function name, the function `T::f` reaches from that
     * module, or each candidate where the call is ambiguous there (reach), each line ending in whether its impl applies
     * (impl_applies): what completion offers after `T::`.
     */
    void statics_at(const Target &to, const SemType *type) {
        const TypeFunctions &functions = functions_of(_program.impls, type);

        for (const Symbol *function : functions.every_function()) {
            Reach reached = function->decl->has_self ? Reach::OutOfScope : reach(type, functions, *function, *_module);

            const SemType *typed = reached == Reach::Reached || reached == Reach::Ambiguous
                                       ? function_type(type, *function)
                                       : nullptr;

            if (typed != nullptr) {
                bool applies = impl_applies(_program.impls, _program.types, *function->impl, type);
                keep("static", to, function->name, function->loc, described(typed), applies);
            }
        }
    }

    /**
     * The typedefs that name each type impls can be on, as `T::f` takes them (spec 3.4): each typedef's place, its name
     * and the type. They are every module's own Cove typedefs, the C typedefs its `import c` lines make
     * visible, the own spelling of each instance the generated C defines (Copies::instances) or another line spells
     * (_spelled_instances), `struct Pair<int>`, at its generic struct's place, but for an instance over a type
     * parameter, which is no one type, as each impl's or function's `Box<T>` spells alike, and each family's `float`
     * and `double` members' own spellings, `double<3>`, at NO_TARGET (spec 8.6). Notes the places of the Cove typedefs
     * in _own_typedefs, and keeps a `spelling` line for each such instance: its spelling and its spelling with every
     * module path, which `cove query` reads. An instance a walk made on its way to spec 8.5's limit is neither, so no
     * line spells it in full, 2^32 parts for a doubling one.
     */
    std::set<std::tuple<Target, std::string, const SemType *>> typedef_names() {
        std::set<std::tuple<Target, std::string, const SemType *>> names;  // no two alike but for the type
        std::set<std::pair<std::string, std::string>> spellings;
        TypeTable &types = _program.types;
        // Taken now: the spelling lines below describe instances too (described).
        std::unordered_set<const TagInfo *> listed(_spelled_instances.begin(), _spelled_instances.end());
        listed.insert(_program.copies.instances.begin(), _program.copies.instances.end());

        for (TagInfo &tag : types.tags()) {
            if (listed.contains(&tag) && !tag.type_args.empty() && std::ranges::none_of(tag.type_args, holds_param)) {
                const SemType *type = types.tag_type(tag);
                std::string full = in_full(type);
                names.emplace(impl_type_place(*tag.sym), full, type);
                spellings.emplace(described(type), full);
            }
        }

        for (const auto &[spelled, full] : spellings) {
            keep("spelling", "", spelled, full);
        }

        for (const Family &family : _program.impls.families | std::views::values) {
            for (BuiltinKind lane : {BuiltinKind::Float, BuiltinKind::Double}) {
                const SemType *member = owner_instance(types, family.symbol, {types.builtin(lane)});
                names.emplace(NO_TARGET, described(member), member);
            }
        }

        for (const auto &module : _program.modules) {
            for (const auto &[name, sym] : module->scope.symbols) {
                if (sym->kind == SymbolKind::Typedef) {
                    _own_typedefs.insert(target_of(declared_at(*sym)));
                    names.emplace(target_of(declared_at(*sym)), name, sym->decl->sem);
                }
            }

            // Each visible typedef is some module's own, or the command line's, which the entry gives.
            for (std::string_view key : c_keys(*module, module.get() != _program.entry)) {
                std::string name(key);
                const CName *c = is_tag_key(key) ? nullptr : c_meaning(*module, name).used(true, false);

                if (c != nullptr && c->kind == CKind::Typedef && c->type != nullptr) {
                    names.emplace(Target{c->file, c->line, c->col}, name, c->type);
                }
            }
        }

        return names;
    }

    /**
     * Where the struct, union or enum an impl is on is declared, through pointers and typedefs (spec 3.7, 3.8, 8.6):
     * for a generic impl or an instance's, the generic struct; NO_TARGET for a built-in type.
     */
    Target impl_type_place(const Symbol &type) {
        const SemType *sem = owner_type(_program.types, type);

        for (; sem->kind == SemKind::Pointer; sem = sem->base) {
        }

        return sem->kind == SemKind::Tag ? tag_target(*sem->tag) : NO_TARGET;
    }

    /**
     * Where the type a declaration is declared with is declared, through pointers, arrays and a function's result: the
     * declaration a written type name names, else for a struct, union or enum, as `auto` or `typeof` give one, its
     * tag's; NO_TARGET for any other type.
     */
    Target type_target(const Type *type, const SemType *sem) {
        for (; type != nullptr && type->base != nullptr && is_derived(type->kind); type = type->base) {
        }

        // A name whose declaration has no place, as a C typedef libclang gives no file, has its checked type's.
        bool by_name = type != nullptr && type->kind == TypeKind::Named;
        Target named = by_name ? name_target(type->name, true).second : NO_TARGET;

        if (named != NO_TARGET) {
            return named;
        }

        for (; sem != nullptr && sem->base != nullptr && is_derived_type(*sem); sem = sem->base) {
        }

        return sem != nullptr && sem->kind == SemKind::Tag ? tag_target(*sem->tag) : NO_TARGET;
    }

    /** Whether a checked type is a pointer, an array or a function, whose base the walk to a declaration follows. */
    static bool is_derived_type(const SemType &type) {
        return type.kind == SemKind::Pointer || type.kind == SemKind::Array || type.kind == SemKind::Function;
    }

    /**
     * Keep a `type` line from the declaration of `name` to `to`, the declaration of its type, unless that is none; at
     * the name's place in the module's file, also where it is not spelled, as `self` at its method's `(`, which its
     * uses target.
     */
    void type_line(const Ident &name, const Target &to) {
        if (to != NO_TARGET && name.loc.file == _module->file.get()) {
            type_of(target_of(name.loc), to);
        }
    }

    /** Keep `to` as where the type of the declaration, or the macro's use, at `at` is declared; of two, the greater. */
    void type_of(const Target &at, const Target &to) {
        Facts &known = facts(at);
        known.type = std::max(known.type, to);
    }

    /**
     * Keep a `span` line of the declaration of `name`, from `first`, its first token, to `signature_end`, the place
     * after its signature, and its last line; and the lines its doc comment is looked for by.
     */
    void span(const Ident &name, const Loc &first, const Loc &signature_end, uint32_t last) {
        if (spells(name)) {
            span_line(target_of(name.loc), first, signature_end, last);
            _docs[target_of(name.loc)] = {first.line(), first.col(), signature_end.line()};
        }
    }

    /** The `span` line of `decl`, and a function's number of parameters. */
    void decl_span(const Decl &decl) {
        span(decl.name, decl.group->loc, decl.signature_end, decl.end_loc.line());

        if (decl.is_function() && spells(decl.name)) {
            const Type &type = *decl.type;
            size_t count = type.params.size() + (type.variadic ? 1 : 0) - (decl.has_self ? 1 : 0);
            facts(decl.name.loc).parameters = std::to_string(count);
        }
    }

    /** The `span` line of `sym`, a symbol of the module, from its declaration (span). */
    void symbol_span(const Symbol &sym) {
        if (const Decl *decl = sym.decl; decl != nullptr && decl->group != nullptr && decl->end_loc.file != nullptr) {
            decl_span(*decl);
        } else if (const TagDecl *tag = sym.tag_def; tag != nullptr && tag->has_name()) {
            span(tag->name.segments.back(), tag->loc, tag->signature_end, tag->body_end.line());
        } else if (const TraitDecl *trait = sym.trait_def; trait != nullptr) {
            span(trait->name, trait->loc, trait->signature_end, trait->end_loc.line());
        } else if (const Enumerator *value = sym.enumerator; value != nullptr) {
            span(value->name, value->name.loc, value->end, value->end.line());
        }
    }

    /** Keep a `span` line at `to`: the first line, the signature's last, the last, then the two columns. */
    void span_line(const Target &to, const Loc &first, const Loc &signature_end, uint32_t last) {
        const Spot start = first.spot();
        const Spot end = signature_end.spot();
        facts(to).span = {start.line, start.col, end.line, end.col, last};
    }

    /** The place just after `name`, on its line. */
    static Loc after(const Ident &name) {
        return {name.loc.file, name.loc.offset + static_cast<uint32_t>(name.name.size())};
    }

    /**
     * Write a `doc` line for each declaration of `_docs` whose doc comment the module's file has (doc_comment), a
     * comment documenting only the declaration that starts first of those it is found for, as a one-line enum's and
     * not its enumerators'; and one for its module doc comment at its file's line 1, column 1, the place a use of its
     * name targets.
     */
    void docs() {
        std::vector<std::pair<std::tuple<uint32_t, uint32_t, uint32_t>, Target>> starts;
        std::set<std::pair<uint32_t, uint32_t>> given;  // the doc comments written, by their start

        for (const auto &[to, lines] : _docs) {
            starts.emplace_back(lines, to);
        }

        std::ranges::sort(starts);  // by the first token's line and column

        for (const auto &[lines, to] : starts) {
            TextRange doc = doc_comment(_module->comments, std::get<0>(lines), std::get<2>(lines));

            if (given.emplace(doc.line, doc.col).second) {
                doc_line(to, doc);
            }
        }

        _docs.clear();
        doc_line(target_of(*_module), _module->doc);
    }

    /**
     * Keep a `value` line for a Cove enumerator: its place, the place of its enum's name, `enum_name`, or none for an
     * anonymous enum, then its value in decimal and nothing, or `-` and why Cove cannot tell it.
     */
    void value_line(const Enumerator &enumerator, const Ident *enum_name) {
        auto found = _program.enumerator_values.find(&enumerator);

        if (found == _program.enumerator_values.end() || !spells(enumerator.name)) {
            return;
        }

        const auto *value = std::get_if<WideInt>(&found->second);
        keep("value", enumerator.name.loc, enum_name != nullptr ? enum_name->loc : Loc{},
             value != nullptr ? decimal_text(*value) : "-",
             value != nullptr ? "" : std::get<std::string>(found->second));
    }

    /** Keep a `doc` line for the declaration at `to`, a C one's with its key, unless it has no doc comment. */
    void doc_line(const Target &to, const TextRange &doc, const std::string &c_key = "") {
        if (doc.line != 0) {
            if (c_key.empty()) {
                keep("doc", to, doc);
            } else {
                _c_docs.insert_or_assign({to, c_key}, doc);
            }
        }
    }

    /** An impl's head: its module segment, then its last segment to head_target's declaration. */
    void impl_head(const ImplDecl &impl) {
        const NamePath &head = impl.target;

        if (head.segments.empty()) {
            return;
        }

        qualifiers(head);
        auto [kind, to] = head_target(impl);

        if (to != NO_TARGET) {
            record("use", head.segments.back(), kind, to);
        }
    }

    /**
     * What an impl's head names, which `Self` names in it too, as an index kind and a target, once per impl: the
     * declaration its name names as written (ImplDecl::target), a typedef or an instance's generic too; a C typedef by
     * its header place; the C struct of `impl struct X`; for a head written as a type (`impl box_t *`, `impl struct tm
     * *`, `impl int`), the declaration it names through pointers, by its spelling or else its type (type_target),
     * none for a built-in type.
     */
    std::pair<const char *, Target> head_target(const ImplDecl &impl) {
        auto known = _heads.find(&impl);

        if (known != _heads.end()) {
            return known->second;
        }

        const NamePath &head = impl.target;
        std::pair<const char *, Target> found{"type", NO_TARGET};

        if (impl.type != nullptr) {
            found.second = type_target(impl.type, impl.type_sym != nullptr ? impl.type_sym->type : nullptr);
        } else if (head.to.sym() != nullptr && head.to.sym()->module != nullptr) {
            found = {symbol_kind(*head.to.sym()), target_of(declared_at(*head.to.sym()))};
        } else if (head.to.c_name() != nullptr) {
            found = {"type", c_target(*head.to.c_name(), head.segments.back().name)};
        } else if (impl.target_is_tag && impl.type_sym != nullptr) {
            found = {"struct", impl_type_place(*impl.type_sym)};
        }

        return _heads.emplace(&impl, found).first->second;
    }

    /**
     * Keep the `typeparam` lines of the module's functions, types, traits and generic impls: each type parameter's to
     * its own declaration, and an impl's to the struct's or the trait's too (impl_param_docs). A generic impl gets the
     * lines its doc comment is looked for by, which start before its type parameters'.
     */
    void type_param_docs() {
        for (const Decl &decl : _module->ast.all<Decl>()) {
            own_type_params(decl.type_params, decl.name.loc);
        }

        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            if (tag.has_name()) {
                own_type_params(tag.type_params, tag.name.segments.back().loc);
            }
        }

        for (const TraitDecl &trait : _module->ast.all<TraitDecl>()) {
            own_type_params(trait.type_params, trait.name.loc);
        }

        for (const ImplDecl &impl : _module->ast.all<ImplDecl>()) {
            if (!impl.type_params.empty()) {
                own_type_params(impl.type_params, head_loc(impl));
                impl_param_docs(impl);
                _docs[target_of(head_loc(impl))] = {impl.loc.line(), impl.loc.col(), impl.signature_end.line()};
            }
        }
    }

    /** Keep the `typeparam` line of each of `params` to its own declaration, that of the name at `owner`, and names. */
    void own_type_params(const std::vector<TypeParam> &params, const Loc &owner) {
        for (const TypeParam &param : params) {
            std::string &names = facts(owner).type_params;
            type_param_line(param, owner, param);
            names += (names.empty() ? "" : ",") + param.name.name;
        }
    }

    /**
     * Keep the `typeparam` line of each type parameter of `impl` that another declaration describes: the struct's at
     * its position, as spec 8.6 has an impl name the struct's in order; of a later one, or one of an impl on no generic
     * struct, the trait's that it is the type argument for, of the impl's trait, else of the first bound.
     */
    void impl_param_docs(const ImplDecl &impl) {
        const Symbol *type = impl.type_sym;
        const std::vector<TypeParam> *owned = type != nullptr ? type->type_params() : nullptr;
        std::vector<const NamePath *> traits{&impl.trait};

        for (const TypeParam &param : impl.type_params) {
            std::ranges::transform(param.bounds, std::back_inserter(traits), [](const NamePath &b) { return &b; });
        }

        for (size_t i = 0; i < impl.type_params.size(); i++) {
            const TypeParam &param = impl.type_params[i];

            if (owned != nullptr && i < owned->size()) {
                type_param_line(param, type->tag_def->name.segments.back().loc, (*owned)[i]);
                continue;
            }

            for (const NamePath *trait : traits) {
                const std::vector<const SemType *> &args = trait->type_arg_types;
                auto n = static_cast<size_t>(std::ranges::find(args, _program.types.type_param(param)) - args.begin());
                const TraitDecl *decl = trait->to.sym() != nullptr ? trait->to.sym()->trait_def : nullptr;

                if (n < args.size() && decl != nullptr && n < decl->type_params.size()) {
                    type_param_line(param, decl->name.loc, decl->type_params[n]);
                    break;
                }
            }
        }
    }

    /** Keep the `typeparam` line of each type parameter of `function`, a trait impl's, to that of the trait's. */
    void inherited_type_params(const Symbol &function, const Decl &declared) {
        const std::vector<TypeParam> *params = function.type_params();

        for (size_t i = 0; params != nullptr && i < std::min(params->size(), declared.type_params.size()); i++) {
            type_param_line((*params)[i], declared.name.loc, declared.type_params[i]);
        }
    }

    /** Keep a `typeparam` line: `param`, then `described`, the one the doc comment of the name at `owner` describes. */
    void type_param_line(const TypeParam &param, const Loc &owner, const TypeParam &described) {
        keep("typeparam", param.name.loc, owner, described.name.loc);
    }

    /** Type parameters, and the traits their bounds name. */
    void type_params(const std::vector<TypeParam> &params) {
        for (const TypeParam &param : params) {
            declare(param.name, "typeParameter", nullptr);

            for (const NamePath &bound : param.bounds) {
                path(bound, nullptr, true);
            }
        }
    }

    /**
     * Declare `name`: with `sym`, a module-level symbol or impl function, which an outline shows, at the symbol's
     * place (a function's first declaration), with a function's or a typedef's type, `type`, as its detail and an
     * impl function's impl as its container; else at its own place, with `type`, its declared type, as its detail, and
     * `container`, a field's struct or union or a trait function's trait.
     */
    void declare(const Ident &name, const char *kind, const Symbol *sym, const SemType *type = nullptr,
                 const std::string &container = "") {
        if (spells(name)) {
            _docs.try_emplace(target_of(name.loc), name.loc.line(), name.loc.col(), name.loc.line());
        }

        if (sym == nullptr) {
            record("decl", name, kind, target_of(name.loc), described(type), container);

            return;
        }

        std::string impl = sym->impl != nullptr ? impl_spelling(*sym->impl) : "";
        std::string detail =
            sym->kind == SymbolKind::Function || sym->kind == SymbolKind::Typedef ? described(type) : "";
        record("top", name, symbol_kind(*sym), target_of(declared_at(*sym)), detail, impl);
    }

    /**
     * Fill `_access` with how each name of an expression is used (docs/build/editor-index.md, The editor index): an
     * argument of a call a function-like macro takes, as its expansion uses it (macro_arguments), then the name a store
     * writes, a designator or a named argument's name, then a call's callee, then the operand of `&`, after
     * parentheses, a name's last segment or a member's name; then every other name of an expression, which is read.
     */
    void accesses() {
        _access.clear();
        auto mark = [this](const Expr *expr, const char *access) {
            expr = expr != nullptr ? strip_parens(expr) : nullptr;
            bool named = expr != nullptr && expr->kind == ExprKind::Name && !expr->name.segments.empty();
            const Ident *name = named                                               ? &expr->name.segments.back()
                                : expr != nullptr && expr->kind == ExprKind::Member ? &expr->access->member
                                                                                    : nullptr;

            if (name != nullptr) {
                _access.try_emplace(name->loc.offset, access);
            }
        };
        const auto &exprs = _module->ast.all<Expr>();

        for (const Expr &e : exprs) {
            const CName *macro = called_macro(e);

            if (macro != nullptr && (macro->function_like || taken_by_macro(e, *macro))) {
                macro_arguments(e, mark);
            }
        }

        std::ranges::for_each(exprs, [&](const Expr &e) { mark(written_operand(e), "write"); });

        for (const Initializer &init : _module->ast.all<Initializer>()) {
            for (const InitItem &item : init.items) {
                std::ranges::for_each(item.designators, [this](const Designator &d) {
                    if (d.is_field) {
                        _access.try_emplace(d.field.loc.offset, "write");
                    }
                });
            }
        }

        // A named argument gives its parameter a value, as a designator gives a field one (spec 7.16).
        for (const Expr &e : exprs) {
            std::ranges::for_each(e.called->arg_names, [this](const ArgName &named) {
                _access.try_emplace(named.name.loc.offset, "write");
            });
        }

        std::ranges::for_each(exprs, [&](const Expr &e) {
            mark(e.kind == ExprKind::Call ? callee_of(e.lhs) : nullptr, "call");
        });
        std::ranges::for_each(exprs, [&](const Expr &e) {
            mark(e.kind == ExprKind::Unary && e.op == "&" ? e.lhs : nullptr, "address");
        });
        std::ranges::for_each(exprs, [&](const Expr &e) { mark(&e, "read"); });
    }

    /**
     * Whether a function-like macro takes `call`, which `c`, an object-like macro, is written as the callee of, or Cove
     * cannot tell: the expansion of `c` ends as one's name, or has no type and no end (expansion_of). None takes
     * `(c)(1)`, where a `)` follows the expansion.
     */
    bool taken_by_macro(const Expr &call, const CName &c) {
        if (call.lhs->kind == ExprKind::Paren) {
            return false;
        }

        auto [last, taken] = expansion_of(call.lhs->name.segments.back().name, c);

        return taken || (last.empty() && is_unknown(call.lhs->sem));
    }

    /**
     * Mark each argument of `call`, a function-like macro's, that C looks up as a value, as its expansion uses it where
     * libclang reads the call's question (MacroAnswer::accesses), as that use would at its place: a write or the
     * address taken marks the argument, a call its callee, a read nothing, which the other rules then decide; and
     * `macro`, not known, where the answer does not tell.
     */
    template <typename Mark> void macro_arguments(const Expr &call, const Mark &mark) {
        const std::string none;
        const std::string &accesses = call.rare->macro_answer != nullptr ? call.rare->macro_answer->accesses : none;

        for (size_t i = 0; i < call.args.size(); i++) {
            const Expr *arg = call.args[i];
            MacroRole::Kind role = arg->macro_role.kind;
            char access = i < accesses.size() ? accesses[i] : '?';

            if (role != MacroRole::Value && role != MacroRole::Unknown) {
                continue;  // a type, a member or a name C does not look up is no value
            }

            if (access == 'w' || access == 'a') {
                mark(arg, access == 'w' ? "write" : "address");
            } else if (access == 'c') {
                mark(callee_of(arg), "call");
            } else if (access != 'r') {
                mark(arg, "macro");
            }
        }
    }

    /**
     * The expression a call calls, after parentheses, each `*` and each subscript's array or pointer operand, as
     * `(*fp)(1)`, `(**pp)(1)` and `fps[0](1)` call `fp`, `pp` and `fps` (C23 6.5.3.2, 6.5.4.2).
     */
    static const Expr *callee_of(const Expr *callee) {
        auto indexed = [](const Expr *operand) {
            const SemType *type = operand != nullptr ? operand->sem : nullptr;

            return type != nullptr && (type->kind == SemKind::Array || type->kind == SemKind::Pointer);
        };

        while (callee != nullptr) {
            callee = strip_parens(callee);
            bool deref = callee->kind == ExprKind::Unary && callee->op == "*";
            bool subscript = callee->kind == ExprKind::Index;

            if (!deref && !(subscript && (indexed(callee->lhs) || indexed(callee->rhs)))) {
                return callee;
            }

            callee = deref || indexed(callee->lhs) ? callee->lhs : callee->rhs;
        }

        return nullptr;
    }

    /**
     * Keep a `callable` line for the declaration at `to`, a value a use names, when `type`, its type, reaches a
     * function through arrays and pointers, so that `cove query callers` lists the uses of what can be called by its
     * type, not its kind.
     */
    void callable_line(const Target &to, const SemType *type) {
        const SemType *reached = type;

        for (; reached != nullptr && (reached->kind == SemKind::Pointer || reached->kind == SemKind::Array);
             reached = reached->base) {
        }

        if (to != NO_TARGET && reached != type && reached != nullptr && reached->kind == SemKind::Function) {
            facts(to).callable = true;
        }
    }

    /**
     * Keep a `designates` line from the use `name` of `c`, of type `type`, when `c` is an object-like macro whose value
     * designates a function in the module's C file, to that function, with its name, so that the use is a use of the
     * function (`#define cb real`). Its value is of function type and its replacement list names one identifier
     * (CName::uses, keywords included), so it is that name under parentheses or `*`, as `(real)`, not `(*hook)`, a
     * cast or `_Generic`; that name's expansion (expansion_of) is a function, none where a function-like macro has its
     * name, at a call, which the macro takes, and at a read alike. The line is the use's, as another module's C file may
     * give the expansion another meaning.
     */
    void designates_line(const Ident &name, const CName *c, const SemType *type) {
        bool object_like = c != nullptr && c->kind == CKind::Macro && !c->function_like;

        if (!spells(name) || !object_like || type == nullptr || type->kind != SemKind::Function) {
            return;
        }

        auto [last, taken] = expansion_of(name.name, *c);

        if (!last.empty() && !taken) {
            function_line(name, last);
        }
    }

    /**
     * What the expansion of `c`, an object-like macro written as `name`, ends as while each replacement list names one
     * identifier: that identifier, followed through object-like macros as the C compiler rescans the expansion, a
     * macro's own name in it left as it is (C23 6.10.5.5), and whether it names a function-like macro, which takes a
     * call written after it; an empty name where a list names none or several.
     */
    std::pair<std::string, bool> expansion_of(const std::string &name, const CName &c) {
        std::set<std::string> expanding{name};  // the macros the expansion is in, whose names it leaves

        for (const CName *macro = &c; macro->uses.size() == 1;) {
            const std::string &next = macro->uses[0];
            macro = expanding.contains(next) ? nullptr : c_meaning(*_module, next).macro.name;

            if (macro == nullptr || macro->function_like) {
                return {next, macro != nullptr};
            }

            expanding.insert(next);
        }

        return {"", false};
    }

    /** The `designates` line from the use `name` to the function `key` of the module's C file, if it is one. */
    void function_line(const Ident &name, const std::string &key) {
        const CName *value = c_meaning(*_module, key).value.name;
        Target to = value != nullptr && value->kind == CKind::Function ? c_target(*value, key) : NO_TARGET;

        if (to != NO_TARGET) {
            facts(name.loc).designates = to;
            facts(name.loc).designated = key;
        }
    }

    /** Names in types, calls, expressions and designators, and tags named without a body. */
    void uses() {
        // Calls first: the name a method call calls is the method's, which no other record may take.
        for (const Expr &expr : _module->ast.all<Expr>()) {
            if (expr.kind == ExprKind::Call && expr.lhs != nullptr) {
                callee(expr, *expr.lhs);
            }
        }

        for (const Type &type : _module->ast.all<Type>()) {
            if (type.kind == TypeKind::Named || type.kind == TypeKind::Macro) {
                path(type.name, nullptr, type.kind == TypeKind::Named);
            }
        }

        // A C tag named without a body, `struct tm`, to where its header declares it, before `path` finds no target.
        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            const NamePath &name = tag.name;
            bool bare = !tag.has_body && tag.has_name() && name.to.sym() == nullptr && !name.to.is_local();
            const TagInfo *c_tag = name.to.c_tag();

            if (bare && c_tag == nullptr) {
                c_tag = _program.types.find_c_tag(tag.kind, name.segments[0].name);
            }

            if (c_tag != nullptr) {
                const char *kind = tag.kind == TagKind::Enum ? "enum" : "struct";
                record("use", name.segments[0], kind, c_tag_target(*c_tag));
            }

            path(name, nullptr, true);
        }

        for (const NamePath &name : _module->dropped_names) {
            _access.try_emplace(name.loc().offset, "macro");
            path(name, nullptr, false);
        }

        for (const Expr &expr : _module->ast.all<Expr>()) {
            // A name printing has not settled names the macro or the declaration it hides, which the index cannot tell
            // apart, unless the macro hides none (settle_expansion).
            bool told = !expr.name.printing_settles || expr.name.rare->c_hidden == nullptr ||
                        (expr.uses & (Called | Bare)) != 0;

            if (expr.kind == ExprKind::Name && told) {
                path(expr.name, expr.sem, false);
            } else if (expr.kind == ExprKind::Member) {
                field(expr.access->member, expr.access->field);
            } else if (expr.kind == ExprKind::Binary && expr.called->callee.has_receiver()) {
                operator_call(expr);
            }

            for (const ArgName &named : expr.called->arg_names) {
                if (named.param != nullptr) {
                    record("use", named.name, "parameter", target_of(named.param->name.loc), described(named.type));
                }
            }
        }

        for (const Initializer &init : _module->ast.all<Initializer>()) {
            for (const InitItem &item : init.items) {
                for (const Designator &designator : item.designators) {
                    field(designator.field, designator.named_field);
                }
            }
        }
    }

    /**
     * For a C member, the name of the struct or union whose fields hold it, as its `cdoc` line names it (c_doc_key);
     * empty for a Cove field.
     */
    std::string owner_of(const Field &field) {
        if (_owners.empty()) {
            for (const TagInfo &tag : _program.types.tags()) {
                std::ranges::for_each(tag.fields, [&](const Field &each) { _owners.emplace(&each, &tag); });
            }
        }

        auto owner = field.loc.file == nullptr ? _owners.find(&field) : _owners.end();

        return owner != _owners.end() ? owner->second->name() : "";
    }

    /** Where a field is declared: in a Cove struct, else in a C header (c_place_target). */
    Target field_target(const Field &field) {
        std::string key = field.is_macro ? field.name : owner_of(field) + "." + field.name;

        return field.loc.file != nullptr ? target_of(field.loc) : c_place_target(field.c_place, key);
    }

    /** Where a C tag is declared (c_place_target). */
    Target c_tag_target(const TagInfo &tag) { return c_place_target(tag.c_place, tag.name()); }

    /**
     * Where a struct, union or enum is declared: a Cove tag's name, the generic's for an instance, a block-scope
     * definition's name, else the header's place for a C tag (c_tag_target); NO_TARGET for none.
     */
    Target tag_target(const TagInfo &tag) {
        if (tag.sym != nullptr && tag.sym->module != nullptr) {
            return target_of(tag.sym->loc);
        }

        return tag.def != nullptr && tag.def->has_name() ? target_of(tag.def->name.segments.back().loc)
                                                         : c_tag_target(tag);
    }

    /**
     * A member or designator, to the field the checker found, if it found one, a macro's use for a member a macro
     * replaces, as C's tools have it; for a C member, a `type` line from the use to its type's declaration, as one macro
     * call or definition may declare several members at one place.
     */
    void field(const Ident &name, const Field *found) {
        record("use", name, found != nullptr && found->is_macro ? "macro" : "property",
               found != nullptr ? field_target(*found) : NO_TARGET,
               found != nullptr ? described(found->type) : "", found != nullptr ? owner_of(*found) : "");

        if (found != nullptr) {
            callable_line(field_target(*found), found->type);
        }

        if (found != nullptr && found->loc.file == nullptr && !found->c_type_place.file.empty()) {
            type_of(target_of(name.loc), target_of(found->c_type_place));
        }
    }

    /**
     * A record for each label, which declares it, and for each `goto`, to the label of its name in the same function,
     * or to none; a function is found by the start of its body, as bodies do not nest.
     */
    void labels() {
        std::set<uint32_t> bodies;  // the offset of each function body's `{`

        for (const Decl &decl : _module->ast.all<Decl>()) {
            if (decl.body != nullptr) {
                bodies.insert(decl.body->loc.offset);
            }
        }

        auto function_of = [&bodies](const Loc &at) {
            auto next = bodies.upper_bound(at.offset);

            return next == bodies.begin() ? UINT32_MAX : *std::prev(next);
        };
        std::map<std::pair<uint32_t, std::string>, Loc> declared;  // (function, name) -> the label's place

        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
            if (stmt.kind == StmtKind::Label) {
                const Ident &label = stmt.rare->label;
                declared.emplace(std::pair{function_of(stmt.loc), label.name}, label.loc);
                record("decl", label, "label", target_of(label.loc));
                _docs.try_emplace(target_of(label.loc), label.loc.line(), label.loc.col(), label.loc.line());
            }
        }

        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
            if (stmt.kind == StmtKind::Goto) {
                auto found = declared.find({function_of(stmt.loc), stmt.rare->label.name});
                record("use", stmt.rare->label, "label", target_of(found != declared.end() ? found->second : Loc{}));
            }
        }
    }

    /**
     * Keep a `list` line and an `item` line per argument or parameter (docs/build/editor-index.md, The editor index)
     * for each call in a module of the source root whose callee (callee_of) has a name and parameters Cove can tell,
     * after its `call` line (call_line), with each argument's effect (effect_of), and for each declaration of every
     * module whose own type is a function type, with each parameter's name place, a named variadic one's too.
     */
    void lists() {
        for (const Expr &call : _module->ast.all<Expr>()) {
            bool written = _module->in_source_root && call.kind == ExprKind::Call && call.called->close.file != nullptr;
            const Expr *callee = written ? callee_of(call.lhs) : nullptr;
            const Ident *name = callee != nullptr ? called_name(*callee) : nullptr;

            if (name != nullptr && spells(*name) && call_line(call, *callee, *name)) {
                bool receiver = receives_first(call, named_function(call, *callee));
                std::vector<Item> items;
                std::ranges::transform(call.args, std::back_inserter(items), [this](const Expr *arg) {
                    return Item{EFFECTS.at(effect_of(arg)), {}};
                });
                list(*name, call.loc, call.called->commas, call.called->close, receiver, items);
            }
        }

        for (const Decl &decl : _module->ast.all<Decl>()) {
            const Type *type = decl.type;

            if (type != nullptr && type->kind == TypeKind::Function && type->end_loc.file != nullptr) {
                // `self` is not written in the list, where the parser places it at the `(` (Param::loc).
                std::vector<Item> items;

                for (const Param &param : type->params) {
                    bool named = !param.name.name.empty();
                    items.insert(items.end(), param.loc.file != nullptr ? 1 : 0,
                                 {"", spot_of(named ? param.name.loc : Loc{})});
                }

                items.insert(items.end(), type->variadic ? 1 : 0, {"", spot_of(type->rare->va_param.name.loc)});
                list(decl.name, type->loc, type->commas, type->end_loc, false, items);
            }
        }
    }

    /** What an `item` line says of an entry of a list: an argument's effect or a parameter's name's place. */
    struct Item {
        std::string_view effect;
        Spot name;
    };

    /** The name a call spells for what it calls, after `::` or `.`; null where its callee is no name. */
    static const Ident *called_name(const Expr &callee) {
        return callee.kind == ExprKind::Member ? &callee.access->member
               : callee.kind == ExprKind::Name ? &callee.name.segments.back()
                                               : nullptr;
    }

    /** The Cove function, method or bound's trait function `call` names, through a `*` too; null for another callee. */
    static const Decl *named_function(const Expr &call, const Expr &callee) {
        const Symbol *sym = callee.kind == ExprKind::Name ? callee.name.to.sym() : nullptr;
        const Decl *called = call.called->callee.declaration;

        return called == nullptr && sym != nullptr && sym->kind == SymbolKind::Function ? sym->decl : called;
    }

    /** Whether the first argument of `call` is the `self` of `function`, which it names, as in `Tr::m(p)`. */
    static bool receives_first(const Expr &call, const Decl *function) {
        return function != nullptr && function->has_self && call.receiver == ReceiverKind::None;
    }

    /**
     * Keep the `call` line of `call` at `name`, its callee's name: the parameter each argument gives (passed_parameter),
     * one more after a `,` that no argument follows, and the signature of a callee no Cove function declares.
     *
     * @returns false when Cove cannot tell the callee's parameters, and the call gets no lines.
     */
    bool call_line(const Expr &call, const Expr &callee, const Ident &name) {
        const Decl *function = named_function(call, callee);
        const SemType *type = callee.sem;

        while (type != nullptr && (type->kind == SemKind::Pointer || type->kind == SemKind::Array)) {
            type = type->base;
        }

        if (function == nullptr && (type == nullptr || type->kind != SemKind::Function)) {
            return false;
        }

        size_t params = function != nullptr ? function->type->params.size() - (function->has_self ? 1 : 0)
                                            : type->params.size();
        bool variadic = function != nullptr ? function->type->variadic : type->variadic;
        size_t skipped = receives_first(call, function) ? 1 : 0;
        std::string passed;

        for (size_t i = 0; i < std::max(call.args.size(), call.called->commas.size() + 1); i++) {
            size_t at = passed_parameter(call, i, skipped, params);
            at = variadic && at != SIZE_MAX ? std::min(at, params) : at;
            passed += (i == 0 ? "" : ",") + (at < params + (variadic ? 1 : 0) ? std::to_string(at) : "-");
        }

        keep("call", name.loc, passed, function != nullptr ? "\t" : signature_fields(name.name, *type));

        return true;
    }

    /**
     * The number, from 0 without `self`, of the parameter argument `i` of `call` gives, `params` or more for `...`;
     * SIZE_MAX for none: one of the first `skipped`, a name not finished or in error, or nothing typed after a name.
     */
    static size_t passed_parameter(const Expr &call, size_t i, size_t skipped, size_t params) {
        size_t first_named = call.args.size() - call.called->arg_names.size();

        if (!call.called->arg_names.empty() && i >= first_named) {
            const ArgName *named = i < call.args.size() ? &call.called->arg_names[i - first_named] : nullptr;

            return named != nullptr && named->param != nullptr ? named->position : SIZE_MAX;
        }

        if (i < skipped) {
            return SIZE_MAX;
        }

        // `...e` gives all of `...` (spec 7.6).
        return call.forwards_va && i + 1 == call.args.size() ? params : i - skipped;
    }

    /** The signature of `name`, of type `function`, and the byte ranges of its parameters in it, as two fields. */
    static std::string signature_fields(const std::string &name, const SemType &function) {
        std::string signature = describe_type(function.base) + ' ' + name + '(';
        std::string ranges;
        auto add = [&](const std::string &param) {
            signature += ranges.empty() ? "" : ", ";
            ranges += (ranges.empty() ? "" : ",") + std::to_string(signature.size()) + '-';
            signature += param;
            ranges += std::to_string(signature.size());
        };
        std::ranges::for_each(function.params, [&](const SemType *param) { add(describe_type(param)); });

        if (function.variadic) {
            add("...");
        }

        return signature + ")\t" + ranges;
    }

    /**
     * Keep the `list` line of the list after `name`, from `open` to `close` with `commas` between its items, and an
     * `item` line per entry of `items`: from after the `(` or `,` before it to the `,` or `)` after it, then the entry,
     * an argument's effect or nothing, and a parameter's name place or `0` and `0`; `receiver` when its first item is a
     * receiver, as in `Tr::m(p)`.
     */
    void list(const Ident &name, const Loc &open, const std::vector<Loc> &commas, const Loc &close, bool receiver,
              const std::vector<Item> &items) {
        if (!spells(name)) {
            return;
        }

        auto start = [&](const Comment &c) { return offset_of(c.range); };
        auto inside = std::ranges::subrange(std::ranges::upper_bound(_module->comments, open.offset, {}, start),
                                            std::ranges::lower_bound(_module->comments, close.offset, {}, start));
        bool comment = std::ranges::any_of(inside, &Comment::line_comment);
        keep("list", name.loc, spot_of(open), spot_of(close), receiver, comment);

        for (size_t i = 0; i < items.size() && i <= commas.size(); i++) {
            const Loc &before = i == 0 ? open : commas[i - 1];
            const Loc &after = i < commas.size() ? commas[i] : close;
            keep("item", name.loc, i, spot_of(before, 1), spot_of(after), items[i].effect, items[i].name);
        }
    }

    /** The offset in the module's file where a comment's range starts. */
    uint32_t offset_of(const TextRange &range) const {
        return _module->file->line_starts.at(range.line - 1) + range.col - 1;
    }

    /** The words of `item` lines for an argument's effect_of, by Effect. */
    static constexpr std::array<std::string_view, 3> EFFECTS = {"none", "macro", "effect"};

    /**
     * What evaluating an argument `e` may do beyond giving its value, as an index into EFFECTS: an `effect` for a
     * store, `++` or `--`; else the strongest of its own_effect, `addressed` or not, and of what it evaluates. C
     * evaluates no operand of `alignof`, nor one of `sizeof` but a variable-length array's (C23 6.5.4.4), so a `sizeof`
     * operand counts only where its type may be such an array, a length Cove does not compute, and a type name after
     * `sizeof` by its arrays' sizes.
     */
    size_t effect_of(const Expr *e, bool addressed = false) const {
        if (e == nullptr) {
            return 0;
        }

        if (e->kind == ExprKind::AlignofType) {
            return 0;
        }

        if (e->kind == ExprKind::SizeofType || e->kind == ExprKind::TypeArg) {
            return array_sizes_effect(e->type);
        }

        if (e->kind == ExprKind::SizeofExpr) {
            const SemType *operand = e->lhs != nullptr ? e->lhs->sem : nullptr;
            bool variable = operand != nullptr && operand->kind == SemKind::Array && !operand->length;

            return variable ? effect_of(e->lhs) : 0;
        }

        const CName *macro = called_macro(*e);
        bool pass_address = (e->kind == ExprKind::Unary && e->op == "&") || e->kind == ExprKind::Paren ||
                            (e->kind == ExprKind::Member && e->op == ".");
        Effect own = written_operand(*e) != nullptr ? Effect::Acts : own_effect(*e, addressed);
        auto strongest = static_cast<size_t>(own);

        for_children(*e, [&](const Expr *child) {
            bool address = child == e->lhs && pass_address && (addressed || e->op == "&");
            strongest = std::max(strongest, macro != nullptr && child == e->lhs ? 0 : effect_of(child, address));
        });

        return strongest;
    }

    /** The strongest effect_of of the array sizes a type name writes, through its derived types. */
    size_t array_sizes_effect(const Type *type) const {
        size_t strongest = 0;

        for (; type != nullptr; type = type->base) {
            strongest = std::max(strongest, effect_of(type->array_size));
        }

        return strongest;
    }

    /**
     * The function a call calls through `x.m()` or `Tr::m(p)`, with its type as the call has it, or the trait function
     * a bound's method call calls, whose type is not known: a `use` record where the name is written, a `made` line
     * where the checker made the callee, a view, `s[i]` or `x[a:b]` (spec 7.7, 7.14, 8.8).
     */
    void callee(const Expr &call, const Expr &function) {
        const Callee &called = call.called->callee;
        const CName *macro = called_macro(call);
        const Expr &bare = *strip_parens(&function);  // `(cb)(1)` calls through `cb`'s value as `cb(1)` does

        if (function.kind == ExprKind::Member && called.has_receiver()) {
            Target to = called_target(called);

            if (function.made) {
                made_line(function.access->member.loc, to, function.access->member.name);
            } else {
                record("use", function.access->member, "method", to, described(function.sem));
            }
        } else if (called.has_receiver()) {
            qualifiers(function.name);
            const Ident &last = function.name.segments.back();
            record("use", last, "method", called_target(called), described(function.sem));
        } else if (macro != nullptr && macro->function_like) {
            macro_call(call, function.name);
        } else if (macro != nullptr) {
            macrocall_line(bare.name.segments.back(), call.sem);  // through an object-like macro's value
        } else if (bare.kind == ExprKind::Member && bare.access->field != nullptr && bare.access->field->is_macro) {
            macrocall_line(bare.access->member, call.sem);  // through a member macro's value, as glibc's `sa_handler`
        }
    }

    /**
     * A `macrocall` line at `name`, a macro's name at a call of it, function-like or not, with `type`, the call's type,
     * which hover gives there, as for a direct call of a function, for an object-like macro in place of its value's;
     * and an `untyped` line there with the reason when Cove cannot tell that type (spec 2.4).
     */
    void macrocall_line(const Ident &name, const SemType *type) {
        if (!spells(name)) {
            return;
        }

        Facts &known = facts(name.loc);
        known.macro_call = true;
        known.call_type = described(type);
        known.untyped = type != nullptr && type->kind == SemKind::Unknown ? std::string_view(type->reason) : "";
    }

    /**
     * The target of the impl's function `callee` calls, or of the trait's that a bound's call or an operator on a `T`
     * calls (spec 8.7, 8.8).
     */
    Target called_target(const Callee &callee) const {
        return target_of(callee.kind == Callee::Kind::Method ? callee.sym->loc : callee.declaration->name.loc);
    }

    /**
     * Keep a `made` line for a call the checker makes where no name is written (spec 7.7, 7.14, 8.8): at `at`, the
     * token that stands for it, the operator, the subscript's `[` or the call's `(`, with that token's length, to `to`,
     * the function's declaration, named `name`. None for NO_TARGET or a place outside the module's file.
     */
    void made_line(const Loc &at, const Target &to, const std::string &name) {
        const std::vector<Token> &tokens = _module->tokens;
        auto token = std::ranges::lower_bound(tokens, at.offset, {}, [](const Token &t) { return t.loc.offset; });

        if (to == NO_TARGET || at.file != _module->file.get() || token == tokens.end() ||
            token->loc.offset != at.offset) {
            return;
        }

        if (_made.emplace(at.file, at.offset, to).second) {
            keep("made", at, token->text.size(), to, name);
        }
    }

    /** The `made` line of an operator of std::ops, which calls its impl's function, on a `T` its trait's (spec 8.8). */
    void operator_call(const Expr &op) {
        made_line(op.loc, called_target(op.called->callee), op.called->callee.declaration->name.name);
    }

    /** A function-like macro's name at its call, with the call's type as its detail and on a `macrocall` line. */
    void macro_call(const Expr &call, const NamePath &macro) {
        const Ident &last = macro.segments.back();
        record("use", last, "macro", c_target(*macro.to.c_name(), last.name), described(call.sem));
        type_line(last, type_target(nullptr, call.sem));
        macrocall_line(last, call.sem);
    }

    /** A name as written: its qualifiers, then its last segment, by what resolution bound it to. */
    void path(const NamePath &name, const SemType *type, bool as_type) {
        if (name.segments.empty()) {
            return;
        }

        qualifiers(name);
        auto [kind, to] = name_target(name, as_type);

        if (kind != nullptr) {
            record("use", name.segments.back(), kind, to, described(type));
            callable_line(to, type);
            designates_line(name.segments.back(), name.to.c_name(), type);
        }

        // A macro's type is its use's, which no declaration of it gives: a `type` line at the use.
        if (name.to.c_name() != nullptr && name.to.c_name()->kind == CKind::Macro) {
            type_line(name.segments.back(), type_target(nullptr, type));
        }
    }

    /**
     * What resolution bound a name's last segment to: its index kind and its declaration as a target; a null kind for
     * nothing, or for a type name, `type` and NO_TARGET.
     */
    std::pair<const char *, Target> name_target(const NamePath &name, bool as_type) {
        const Binding &to = name.to;

        if (name.rare->self_impl != nullptr && !name.is_qualified()) {
            return head_target(*name.rare->self_impl);
        }

        if (to.sym() != nullptr) {
            return {symbol_kind(*to.sym()), target_of(declared_at(*to.sym()))};
        }

        if (to.decl() != nullptr) {
            return {as_type ? "type" : "variable", target_of(to.decl()->name.loc)};
        }

        if (to.param() != nullptr) {
            return {"parameter", target_of(to.param()->name.loc)};
        }

        if (to.tag() != nullptr) {
            return {to.tag()->kind == TagKind::Enum ? "enum" : "struct",
                    target_of(to.tag()->name.segments.back().loc)};
        }

        if (to.enumerator() != nullptr) {
            return {"enumMember", target_of(to.enumerator()->name.loc)};
        }

        if (to.type_param() != nullptr) {
            return {"typeParameter", target_of(to.type_param()->name.loc)};
        }

        if (to.c_name() != nullptr) {
            return {c_kind(*to.c_name(), as_type), c_target(*to.c_name(), name.segments.back().name)};
        }

        return {as_type ? "type" : nullptr, NO_TARGET};
    }

    /**
     * Where a C name is declared, as a target: its header's place, with a `span` line of its extent and a `type` line
     * to its type's declaration when the header reader gave them, and a type's `number` line; else NO_TARGET.
     */
    Target c_target(const CName &c, const std::string &name) {
        Target to{c.file, c.line, c.col};

        if (c.file.empty()) {
            return NO_TARGET;
        }

        if (!_c_written.insert(&c).second) {
            return to;
        }

        c_place_lines(to, c.doc, name);

        if (c.first_line != 0) {
            std::array<uint32_t, 5> span{c.first_line, 0, c.last_line, 0, c.last_line};  // no columns are kept of these
            facts(to).span = std::max(facts(to).span, span);  // of two that one place declares, the greater
        }

        if (c.kind == CKind::Function && c.type != nullptr && c.type->kind == SemKind::Function) {
            facts(to).parameters = std::to_string(c.type->params.size() + (c.type->variadic ? 1 : 0));
        }

        if (!c.type_place.file.empty()) {
            type_of(to, target_of(c.type_place));
        }

        if (c.is_type()) {
            number_line(to, name, c.type);
        }

        return to;
    }

    /**
     * Keep the `number` line of `place`, a keyword or a typedef's name, where `type`, which may be null, is a number
     * type, without its qualifiers; `c_name` is the C name declared there, empty for a Cove file's place.
     */
    void number_line(const Target &place, const std::string &c_name, const SemType *type) {
        if (type != nullptr && type->kind == SemKind::Builtin && type->builtin >= BuiltinKind::Bool &&
            type->builtin <= BuiltinKind::LongDouble) {
            _number_lines.emplace(place, c_name, builtin_spelling(type->builtin, Spelling::Cove));
        }
    }

    /**
     * The place of the C declaration `key` (c_place_lines) as a target, its lines kept the first time; NO_TARGET for one
     * without a file.
     */
    Target c_place_target(const CPlace &place, const std::string &key) {
        if (place.file.empty()) {
            return NO_TARGET;
        }

        if (_c_written.insert(&place).second) {
            c_place_lines(target_of(place), place.doc, key);
        }

        return target_of(place);
    }

    /**
     * Keep the `cdecl` line at `to`, which tells a reader that a C declaration is there, and the `doc` line of its doc
     * comment, the header reader's (CPlace::doc), with its `key`, as a `cdoc` line has it: a member's, `struct tm.tm_year`,
     * a tag's, `struct tm`, or the name.
     */
    void c_place_lines(const Target &to, const TextRange &doc, const std::string &key) {
        facts(to).in_c = true;
        doc_line(to, doc, key);
    }

    /**
     * The segments before a name's last, by what resolution recorded (NamePath::import_at and qualifiers): a module,
     * `Self` by what its impl's head names, a symbol or a block's type at its declaration, a C typedef at its header
     * place; at the segment's own place, for a type, the static functions `T::f` reaches there (statics_at).
     */
    void qualifiers(const NamePath &name) {
        for (size_t i = 0; i + 1 < name.segments.size(); i++) {
            const Ident &ident = name.segments[i];
            const Qualifier qualifier = i < name.rare->qualifiers.size() ? name.rare->qualifiers[i] : Qualifier{};
            const ImportBinding *import = name.import_at(i);
            qualifier_line(ident);

            if (import != nullptr && import->module() != nullptr) {
                record("use", ident, "namespace", target_of(*import->module()));
                continue;
            }

            Target at = target_of(ident.loc);

            if (i == 0 && name.rare->self_impl != nullptr) {
                auto [kind, to] = head_target(*name.rare->self_impl);
                record("use", ident, kind, to);
                statics_at(at, qualifier.type);
            } else if (qualifier.to.sym() != nullptr && qualifier.to.sym()->module != nullptr) {
                record("use", ident, symbol_kind(*qualifier.to.sym()), target_of(declared_at(*qualifier.to.sym())));
                statics_at(at, qualifier.type);
            } else if (qualifier.to.is_local()) {
                NamePath named;
                named.to = qualifier.to;
                auto [kind, to] = name_target(named, true);
                record("use", ident, kind, to);
                statics_at(at, qualifier.type);
            } else if (qualifier.to.c_name() != nullptr) {
                record("use", ident, "type", c_target(*qualifier.to.c_name(), ident.name));
                statics_at(at, qualifier.type);
            }
        }
    }

    /** Keep a `qualifier` line at `ident`, a segment spelled before `::` outside an import. */
    void qualifier_line(const Ident &ident) {
        if (spells(ident)) {
            facts(ident.loc).qualifier = true;
        }
    }

    /**
     * How the index spells a type: as cove's messages do, but an instance's spelling gives its generic and each struct,
     * union or enum in its arguments the module path where another of the program's tags has its key (_tag_keys), as
     * `struct Box<struct geo::P>`; empty when the frontend does not know the type.
     */
    std::string described(const SemType *type) const {
        auto shared = [this](const Symbol &tag) { return _tag_keys.count(tag_key(tag)) > 1; };

        if (is_unknown(type)) {
            return "";
        }

        note_spelled(type);

        return describe_type(type, shared);
    }

    /** Note each instance among `type`'s parts in _spelled_instances, each part once, as described spells them. */
    void note_spelled(const SemType *type) const {
        if (!_spelled_types.insert(type).second) {
            return;
        }

        if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
            _spelled_instances.insert(type->tag);
        }

        for (const SemType *part : type_parts(type)) {
            note_spelled(part);
        }
    }

    /**
     * Whether `name` is spelled at its place in the module's file, unlike `self`, which the parser places at its
     * method's `(`, and its type `Self`, at the method's name.
     */
    bool spells(const Ident &name) const {
        const Loc &at = name.loc;

        return at.file == _module->file.get() && !name.name.empty() &&
               at.file->text.compare(at.offset, name.name.size(), name.name) == 0;
    }

    /**
     * Keep a record of twelve fields, unless its place has one already or the name is not spelled there: its access,
     * for a use of a value, how `_access` says the name is used, a function's or method's `address` where it is read;
     * `container`, an impl function's impl, a field's struct or union or a trait function's trait.
     */
    void record(const char *role, const Ident &name, const char *kind, const Target &to,
                const std::string &detail = "", const std::string &container = "") {
        auto [kept, added] = spells(name) ? _records.try_emplace(name.loc.offset) : std::pair{_records.end(), false};

        if (!added) {
            return;
        }

        const Loc &at = name.loc;
        auto found = std::string_view(role) == "use" && VALUE_KINDS.contains(kind) ? _access.find(at.offset)
                                                                                    : _access.end();
        bool function = std::string_view(kind) == "function" || std::string_view(kind) == "method";
        std::string_view access = found == _access.end()                           ? ""
                                  : function && std::string_view(found->second) == "read" ? "address"
                                                                                           : found->second;
        section(at.file->path).append_line(kept->second, role, spot_of(at), name.name.size(), kind, to, detail,
                                          access, container);
    }

    /** The section of `file`, "" for the program's. */
    Section &section(std::string_view file) {
        if (_last == nullptr || _last->first != file) {
            _last = &*_sections.try_emplace(file, file, _texts).first;
        }

        return _last->second;
    }

    /** The facts of the place `at`, a Loc or a Target. */
    template <typename At> Facts &facts(const At &at) {
        if constexpr (std::is_same_v<At, Target>) {
            return section(at.file).facts(at.line, at.col);
        } else {
            return facts(target_of(at));
        }
    }

    Program &_program;

    /** Whether the lines are those of a query's check (Program::index_for_query). */
    bool _for_query;

    /** The files the lines name, and the lines, by the file they are about. */
    FileTexts _texts;
    std::map<std::string_view, Section> _sections;
    std::pair<const std::string_view, Section> *_last = nullptr;  // the section asked for last, as most lines follow

    /**
     * The key of each of the program's tags (tag_keys); one held twice is shared, and instance spellings give its tags
     * their module (described).
     */
    std::multiset<std::string> _tag_keys;
    const Module *_module = nullptr;

    /** How the current module's expressions use each name, by its offset (accesses). */
    std::unordered_map<uint32_t, const char *> _access;

    /** The struct or union whose fields hold each field, built on owner_of's first call. */
    std::unordered_map<const Field *, const TagInfo *> _owners;

    /** The types described has spelled, each walked once (note_spelled), and the instances among their parts. */
    mutable std::unordered_set<const SemType *> _spelled_types;
    mutable std::unordered_set<const TagInfo *> _spelled_instances;

    /** What each impl's head names (head_target). */
    std::unordered_map<const ImplDecl *, std::pair<const char *, Target>> _heads;

    /** The places of the modules' own typedefs, the only ones whose hover reads `unreached` lines (typedef_names). */
    std::set<Target> _own_typedefs;

    /** The types `dot` lines name, by their name, whose `member` lines `members` keeps, and the name of each. */
    std::map<TypeName, const SemType *> _receivers;
    std::unordered_map<const SemType *, const TypeName *> _type_names;

    /** The `number` lines: a place, the C name declared there or "", and its number type (number_line). */
    std::set<std::tuple<Target, std::string, std::string_view>> _number_lines;

    /** The `doc` lines of C declarations: a place, the key of what it declares and its doc comment (doc_line). */
    std::map<std::pair<Target, std::string>, TextRange> _c_docs;

    /**
     * The current module's declarations by their target, with their first token's line and column and their
     * signature's last line (docs).
     */
    std::map<Target, std::tuple<uint32_t, uint32_t, uint32_t>> _docs;

    /** The current module's records by their offset: the first record for a place wins, and they print in order. */
    std::map<uint32_t, std::string> _records;

    /** The calls `made` lines are kept for, as two expressions may hold one: a view of a call's result (made_line). */
    std::set<std::tuple<const SourceFile *, uint32_t, Target>> _made;

    /** Each CName and CPlace whose lines are kept, so that its next use keeps none (c_target, c_place_target). */
    std::unordered_set<const void *> _c_written;

    /**
     * The keys of the prefixed attributes and the builtins `word` lines name that WORDS has no entry for, each with the
     * shared entry whose text it takes (word_docs).
     */
    std::map<std::string, const Word *> _unlisted;
};

/**
 * Keep in `indexer` a `cdoc` line for each documented C name, tag or member (spec 2.8) at each place a parse of a C
 * file of the program declares it, with its key (c_doc_key), which tells apart what one place declares, its doc
 * comment's place, for a function its prototype, and the comment's lines that belong only to other names.
 */
void c_doc_lines(const Program &program, Indexer &indexer) {
    // The documented entries by the name or tag each starts from, each with its doc comment's start and end and the lines
    // of it that belong only to other names.
    std::unordered_multimap<std::string, std::tuple<CDocEntry, Target, Target, std::string>> documented;

    for (const DocumentedC &each : program.documented_c | std::views::values) {
        const TextRange &doc = each.statement->doc;
        std::string_view file = each.module->file->path;
        documented.emplace(each.entry->base(), std::tuple{*each.entry, Target{file, doc.line, doc.col},
                                                          Target{file, doc.end_line, doc.end_col},
                                                          lines_of_others(*each.statement, *each.entry).value_or("")});
    }

    std::set<std::tuple<Target, std::string, Target, Target, std::string, std::string>> lines;

    for (const CDeclarations &c : program.c_parts | std::views::values) {
        // A name that is both a typedef and a macro, which hides it, comes twice, and `lines` keeps its line once.
        c.each_key([&](const std::string &name) {
            auto [first, last] = documented.equal_range(name);
            CHolder has;
            has.take(c, name);
            const CName *c_name = has.macro != nullptr ? has.macro : has.value != nullptr ? has.value : has.type;

            for (auto &[entry, start, end, others] : std::ranges::subrange(first, last) | std::views::values) {
                find_c_doc_entry(c_name, has.tag != nullptr ? has.tag->tag : nullptr, entry);
                std::optional<Target> place = documented_place(entry);

                if (place && !place->file.empty()) {
                    bool function = entry.c_name != nullptr && entry.c_name->kind == CKind::Function;
                    lines.emplace(*place, c_doc_key(entry), start, end,
                                  function ? entry.c_name->definition : "", others);
                }
            }
        });
    }

    for (const auto &[place, key, start, end, prototype, others] : lines) {
        indexer.keep("cdoc", place, key, FileRange{start, {end.line, end.col}}, prototype, others);
    }
}

} // namespace

const char *symbol_kind(const Symbol &sym) {
    switch (sym.kind) {
    case SymbolKind::Function:
        return sym.decl != nullptr && sym.decl->has_self ? "method" : "function";
    case SymbolKind::Variable:
        return "variable";
    case SymbolKind::Typedef:
        return "type";
    case SymbolKind::Tag:
        return sym.tag_kind == TagKind::Enum ? "enum" : "struct";
    case SymbolKind::EnumConstant:
        return "enumMember";
    case SymbolKind::Trait:
        return "interface";
    }

    return "variable";
}

void write_names(Program &program, const std::vector<const Module *> &modules, std::ostream &out) {
    Indexer indexer(program);

    for (const Module *module : modules) {
        indexer.names(*module);
    }

    indexer.write(out);
}

void write_index(Program &program, const std::vector<std::string> &cflags, std::ostream &out,
                 const std::vector<UnusedImport> *unused) {
    Indexer indexer(program, program.index_for_query);
    out << INDEX_START << '\n';

    if (program.index_entry_only) {
        indexer.module(*program.entry);
        indexer.write(out, program.entry);

        return;
    }

    for (const auto &module : program.modules) {
        indexer.module(*module);
    }

    static const std::vector<UnusedImport> none;
    indexer.members(unused != nullptr ? *unused : none);

    // Each module, then each module whose impls it can call (spec 3.5), so that completion offers only their methods.
    for (const auto &from : program.modules) {
        for (const auto &to : program.modules) {
            if (impl_in_scope(*from, *to)) {
                indexer.keep("scope", from->file->path, FileNumber{to->file->path});
            }
        }
    }

    c_doc_lines(program, indexer);

    // Each file the headers' reading read, so that an editor checks again when one of them changes.
    std::set<std::string> headers;

    for (const Context &context : program.c_contexts | std::views::values) {
        headers.insert(context.files.begin(), context.files.end());
    }

    for (const std::string &header : headers) {
        indexer.keep("header", header);
    }

    if (program.index_for_query) {
        indexer.write(out);

        return;  // it reads none of what follows
    }

    // Each run of lines the build skips (spec 2.4), whose words rename offers as edits to confirm, and each rewrite.
    for (const auto &module : program.modules) {
        for (const auto &[first, last] : module->skipped) {
            indexer.keep("skip", module->file->path, first, last);
        }

        indexer.rewrites(*module);
    }

    // Each module an import could name, so that an editor completes import paths (spec 2.6).
    for (const auto &[name, module] : importable_modules(program)) {
        indexer.keep("importable", "", module.file, name, module.test_file);
    }

    if (unused == nullptr) {
        indexer.keep("paused", "", error_count());
    }

    // Each number type's size and limits in this build, as hover shows them.
    for (const auto &[kind, text] : number_limits(cflags)) {
        indexer.keep("limits", "", builtin_spelling(kind, Spelling::Cove), text + " on " + program.target_triple);
    }

    for (std::string_view word : keywords()) {
        indexer.keep("keyword", "", word);
    }

    indexer.word_docs();
    indexer.write(out);
}

void each_index_line(std::string_view text, const std::function<void(const IndexLine &)> &take) {
    IndexLine line;

    // Each line ends in a line end; those before the first section say the format.
    for (size_t end = text.find('\n'); end != std::string_view::npos; end = text.find('\n')) {
        std::string_view rest = text.substr(0, end);
        text.remove_prefix(end + 1);
        line.fields.clear();

        for (size_t tab = rest.find('\t'); tab != std::string_view::npos; tab = rest.find('\t')) {
            line.fields.push_back(rest.substr(0, tab));
            rest.remove_prefix(tab + 1);
        }

        line.fields.push_back(rest);

        if (line[0] == "section") {
            line.files.assign({"", line[1]});
        } else if (line[0] == "path") {
            line.files.push_back(line[1]);
        } else if (!line.files.empty()) {
            take(line);
        }
    }
}

std::string_view IndexLine::file(size_t i) const {
    size_t number = 0;
    std::from_chars((*this)[i].data(), (*this)[i].data() + (*this)[i].size(), number);

    return files.at(number);
}

} // namespace cove
