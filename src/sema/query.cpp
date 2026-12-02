// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/query.h"

#include <algorithm>
#include <charconv>
#include <compare>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <tuple>
#include <vector>

#include "support/diag.h"
#include "support/source.h"

// The answers of `cove query` (docs/build.md, Queries), read from the text of `cove check --index` of each build: its
// records, its function `block` lines, its `implements`, `impl` and `span` lines. The group of a trait's function,
// the calls of a function and the impls of a trait follow the rules of the VS Code extension's navigation
// (editors/vscode/index.js `related`, navigation.js `incoming`, `outgoing` and `implementation`).

namespace cove {

namespace {

namespace fs = std::filesystem;

/**
 * The fields of each kind of index line a query reads (docs/build.md, The editor index): a record's twelve, ending in
 * its access and container; a `block`'s, an `implements`' and a `span`'s seven; an `impl`'s ten, ending in its type's
 * declaration; a `partial`'s and a `callable`'s four; a `scope`'s three.
 */
const std::map<std::string, size_t> FIELDS = {{"top", 12},       {"decl", 12},   {"use", 12},  {"block", 7},
                                              {"span", 7},       {"impl", 10},   {"implements", 7},
                                              {"partial", 4},    {"callable", 4}, {"scope", 3}};

/**
 * The source lines `show` prints of one declaration: about one screen, which keeps an answer under about 1,000 tokens;
 * its doc comment and signature come first, and a last line says where the rest ends.
 */
constexpr uint32_t MAX_SHOW_LINES = 50;

/** A place as the index writes it: the file, the line and the byte column from 1; an empty file for none. */
struct Place {
    std::string file;
    uint32_t line = 0;
    uint32_t col = 0;

    auto operator<=>(const Place &) const = default;
};

/** A line of the index that names something: `top`, `decl` or `use`, where, what, and the declaration it names. */
struct Record {
    std::string role;
    Place at;
    uint32_t length = 0;
    std::string kind;
    Place target;
    std::string container;  // an impl function's impl, a field's struct or union, a trait function's trait
    std::string access;     // a use of a value: `read`, `write`, `call` or `address`
};

/** A declaration's lines: its first, its signature's last and its last. */
struct Span {
    uint32_t first = 0;
    uint32_t signature = 0;
    uint32_t last = 0;
};

/** The scope of a function definition, from its name to its body's `}`. */
struct Block {
    Place from;
    Place to;
};

/** What a query reads of the indexes; a place that both builds' indexes hold keeps its first record. */
struct Index {
    std::vector<Record> records;
    std::map<Place, size_t> at;                 // record by place
    std::vector<Block> functions;
    std::map<Place, Place> implements;          // impl function -> trait function
    std::set<std::pair<Place, Place>> impls;    // impl head, its trait (an empty file for an inherent impl)
    std::map<Place, Span> spans;                // a declaration's name -> its lines
    std::set<Place> partial;                    // the name of each function whose body did not parse
    std::set<Place> callable;                   // each value a use names whose type is a pointer to a function
    std::set<std::string> modules;              // the file of each module a build loaded
};

/** Store `text` as a number in `value`; false, leaving it alone, unless `text` is all digits. */
bool parse_number(std::string_view text, uint32_t &value) {
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);

    return !text.empty() && ec == std::errc() && end == text.data() + text.size();
}

/** `text` split at each `separator`. */
std::vector<std::string> split(std::string_view text, std::string_view separator) {
    std::vector<std::string> parts;

    for (size_t start = 0;;) {
        size_t end = text.find(separator, start);
        parts.emplace_back(text.substr(start, end - start));

        if (end == std::string_view::npos) {
            return parts;
        }

        start = end + separator.size();
    }
}

/** `text` without the blanks at its ends. */
std::string_view trimmed(std::string_view text) {
    size_t first = text.find_first_not_of(" \t");

    return first == std::string_view::npos ? "" : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

/** The place in fields `i` to `i + 2` of an index line. */
Place place_of(const std::vector<std::string> &fields, size_t i) {
    Place place{fields[i], 0, 0};
    parse_number(fields[i + 1], place.line);
    parse_number(fields[i + 2], place.col);

    return place;
}

/** A place as an answer line starts with it, `file:line:col`. */
std::string format(const Place &place) {
    return place.file + ':' + std::to_string(place.line) + ':' + std::to_string(place.col);
}

/** The kinds of `block` line that are a function's definition, from its name to its `}`. */
const std::set<std::string> FUNCTION_BLOCKS = {"function", "method", "impl"};

/** Read the index lines a query uses (docs/build.md, The editor index), skipping any other. */
Index parse_index(const std::string &text) {
    Index index;
    std::istringstream lines(text);
    std::string line;

    while (std::getline(lines, line)) {
        std::vector<std::string> f = split(line, "\t");
        auto kind = FIELDS.find(f[0]);
        const std::string &head = f[0];

        if (kind == FIELDS.end() || kind->second != f.size()) {
            continue;
        }

        if (head == "top" || head == "decl" || head == "use") {
            Record record{f[0], place_of(f, 1), 0, f[5], place_of(f, 6), f[11], f[10]};
            parse_number(f[4], record.length);

            if (index.at.emplace(record.at, index.records.size()).second) {
                index.records.push_back(std::move(record));
            }
        } else if (head == "block" && FUNCTION_BLOCKS.contains(f[6])) {
            Block block{place_of(f, 1), {f[1], 0, 0}};
            parse_number(f[4], block.to.line);
            parse_number(f[5], block.to.col);
            index.functions.push_back(block);
        } else if (head == "implements") {
            index.implements.emplace(place_of(f, 1), place_of(f, 4));
        } else if (head == "impl") {
            index.impls.emplace(place_of(f, 1), place_of(f, 4));
        } else if (head == "span") {
            Span &span = index.spans[place_of(f, 1)];
            parse_number(f[4], span.first);
            parse_number(f[5], span.signature);
            parse_number(f[6], span.last);
        } else if (head == "partial") {
            index.partial.insert(place_of(f, 1));
        } else if (head == "callable") {
            index.callable.insert(place_of(f, 1));
        } else if (head == "scope") {
            index.modules.insert(f[1]);
        }
    }

    return index;
}

/**
 * A subject that is a place, `file:line` or `file:line:col`: up to two `:<digits>` groups from the right, a `:` after
 * another `:` ending the search, so that `geo::twice` is a name.
 */
std::optional<Place> parse_place(const std::string &subject) {
    Place place{subject, 0, 0};

    for (uint32_t *number : {&place.col, &place.line}) {
        size_t colon = place.file.rfind(':');

        if (colon == std::string::npos || colon == 0 || place.file[colon - 1] == ':' ||
            !parse_number(std::string_view(place.file).substr(colon + 1), *number)) {
            break;
        }

        place.file.resize(colon);
    }

    // With one group, it is the line's.
    if (place.line == 0) {
        std::swap(place.line, place.col);
    }

    return place.line != 0 ? std::optional(place) : std::nullopt;
}

/** Whether a record names a function or a method. */
bool is_function(const Record &r) {
    return r.kind == "function" || r.kind == "method";
}

/** `n` lines as an answer lists them: `line 4`, `lines 4, 6`. */
std::string line_list(const std::vector<uint32_t> &lines) {
    std::string numbers;

    for (uint32_t n : lines) {
        numbers += (numbers.empty() ? "" : ", ") + std::to_string(n);
    }

    return (lines.size() > 1 ? "lines " : "line ") + numbers;
}

/**
 * A line's code before a comment that starts outside string and character literals: a block comment that closes on
 * the line with code after it is skipped, so the `//` in `"http://x"` starts no comment, nor does a block comment
 * between a function's parameters.
 */
std::string_view code_of(std::string_view line) {
    char quote = 0;

    for (size_t i = 0; i < line.size(); i++) {
        if (quote != 0 && line[i] == '\\') {
            i++;  // an escape: the next character ends no literal
        } else if (quote != 0) {
            quote = line[i] == quote ? 0 : quote;
        } else if (line[i] == '"' || line[i] == '\'') {
            quote = line[i];
        } else if (line.substr(i, 2) == "//") {
            return line.substr(0, i);
        } else if (line.substr(i, 2) == "/*") {
            size_t close = line.find("*/", i + 2);

            if (close == std::string_view::npos || trimmed(line.substr(close + 2)).empty()) {
                return line.substr(0, i);
            }

            i = close + 1;
        }
    }

    return line;
}

/** Answers the kinds of query from one parsed index, reading source lines as the checks read them. */
class Querier {
public:
    Querier(Index index, std::string base_dir, std::ostream &out)
        : _index(std::move(index)), _base_dir(std::move(base_dir)), _out(out) {}

    /** Answer `query`; false after reporting a subject that names nothing. */
    bool answer(const Query &query) {
        using Kind = void (Querier::*)(const std::vector<Record> &);
        const std::map<std::string, Kind> kinds = {{"def", &Querier::def},         {"show", &Querier::show},
                                                   {"refs", &Querier::refs},       {"callers", &Querier::callers},
                                                   {"callees", &Querier::callees}, {"impls", &Querier::impls}};
        std::vector<Record> subjects;
        std::optional<Place> place = parse_place(query.subject);
        std::string file = query.kind == "outline" ? query.subject : place ? place->file : "";

        if (!file.empty() && !loaded(file)) {
            report_unloaded(file, query);

            return false;
        }

        if (query.kind == "outline") {
            outline(query.subject);
        } else if (find_subjects(query.subject, subjects)) {
            (this->*kinds.at(query.kind))(subjects);
        } else {
            return false;
        }

        // What the answer could not read: the calls and uses inside a body that does not parse.
        for (const Place &body : _index.partial) {
            _out << "note: " << format(body) << ": the body of '" << name(record(body)) << "' does not parse, so its "
                 << "calls and uses are left out\n";
        }

        return true;
    }

private:
    Index _index;
    std::string _base_dir;
    std::ostream &_out;
    std::map<std::string, std::unique_ptr<SourceFile>> _sources;
    std::map<std::string, std::string> _canonical;

    /** A file, read once through load_source, so an unsaved text as the check read it; null if it cannot be read. */
    const SourceFile *source(const std::string &file) {
        std::unique_ptr<SourceFile> &source = _sources[file];

        if (source == nullptr) {
            source = load_source(file);
        }

        return source.get();
    }

    /** Line `n` (from 1) of `file`, "" past its end. */
    std::string_view line(const std::string &file, uint32_t n) {
        const SourceFile *text = source(file);

        return text != nullptr ? text->line_text(n) : "";
    }

    /** `path` made absolute with its symbolic links resolved, each path once. */
    const std::string &canonical(const fs::path &path) {
        auto [found, added] = _canonical.try_emplace(path.string());
        std::error_code ec;

        if (added) {
            found->second = fs::weakly_canonical(path, ec).string();
        }

        return found->second;
    }

    /** Whether the subject's `file`, relative to the base directory, is an index's `indexed` file. */
    bool same_file(const std::string &file, const std::string &indexed) {
        return canonical(fs::path(_base_dir) / file) == canonical(indexed);
    }

    /**
     * Why no index holds the Cove file `file`: it cannot be read; a check stopped, which may have loaded it; or no
     * build loads it, as no import reaches it, or a target file of another architecture stands for it (spec 2.7).
     */
    void report_unloaded(const std::string &file, const Query &query) {
        const std::vector<std::string> &checks = query.checks;
        std::string path = (fs::path(_base_dir) / file).string();

        if (source(path) == nullptr) {
            error_general(unreadable_source(path, file));
        } else if (!query.stopped.empty()) {
            error_general("no index holds '" + file + "': '" + query.stopped.front() + "' stopped before name "
                          "resolution; its errors are shown above");
        } else {
            error_general("'" + file + "' is in no build: " +
                          (checks.size() == 1 ? "'" + checks[0] + "' does not load it"
                                              : "neither '" + checks.at(0) + "' nor '" + checks.at(1) + "' loads it"));
        }
    }

    /** Whether a subject's Cove `file` is a module a build loaded; any other file is not judged here. */
    bool loaded(const std::string &file) {
        auto same = [&](const std::string &module) { return same_file(file, module); };

        return !file.ends_with(".cove") || std::ranges::any_of(_index.modules, same);
    }

    /** The record at `place`, else one standing for it, with `hint`'s kind and length, as for a C declaration. */
    Record record(const Place &place, const Record &hint = {}) {
        auto found = _index.at.find(place);

        Record stand_in{"decl", place, hint.length, hint.kind, place, "", ""};

        return found != _index.at.end() ? _index.records[found->second] : stand_in;
    }

    /** The name a record spells. */
    std::string name(const Record &r) {
        std::string_view text = line(r.at.file, r.at.line);

        return std::string(text.substr(std::min<size_t>(r.at.col - 1, text.size()), r.length));
    }

    /** A record's name after its container, without type arguments, and `::`, as `Point::Area::area`. */
    std::string qualified(const Record &r) {
        std::string scope = r.container.substr(0, r.container.find('<'));

        return scope.empty() ? name(r) : scope + "::" + name(r);
    }

    /**
     * Whether a subject, `name` or `Q::…::name`, ends the record's scope path: the segments of its file's path up to
     * the first `.` of the file name, then those of its container, then its name.
     */
    bool named(const Record &r, const std::string &subject) {
        fs::path file = r.at.file;
        std::string base = file.filename().string();
        std::string path;

        for (char c : (file.parent_path() / base.substr(0, base.find('.'))).string()) {
            path += c == '/' ? std::string("::") : std::string(1, c);
        }

        return ("::" + path + "::" + qualified(r)).ends_with("::" + subject);
    }

    /** A declaration's lines (span_of), its first to its signature's last. */
    Span span_of(const Place &place) {
        auto found = _index.spans.find(place);

        return found != _index.spans.end() ? found->second : Span{place.line, place.line, place.line};
    }

    /**
     * A declaration as one line: its lines from its first to its signature's last, each trimmed and cut at a comment
     * (code_of), joined by spaces, without a `{` at the end; a declaration without a `span` line, its name's line.
     */
    std::string declaration(const Place &place) {
        Span span = span_of(place);
        std::string text;

        for (uint32_t n = span.first; n <= span.signature; n++) {
            std::string_view code = trimmed(code_of(line(place.file, n)));
            text += std::string(!text.empty() && !code.empty() ? " " : "") + std::string(code);
        }

        return std::string(text.ends_with('{') ? trimmed(std::string_view(text).substr(0, text.size() - 1)) : text);
    }

    /** A declaration line: the place, the index's kind, the qualified name and the declaration. */
    std::string declaration_line(const Record &r) {
        return format(r.at) + ": " + r.kind + ' ' + qualified(r) + ": " + declaration(r.at);
    }

    /**
     * The record a place names: the one whose span holds the column on that line, or with no column the line's first
     * declaration, else its first record.
     */
    const Record *record_at(const Place &place) {
        const Record *first = nullptr;

        for (const Record &r : _index.records) {
            bool holds = place.col == 0 || (r.at.col <= place.col && place.col <= r.at.col + r.length);

            if (r.at.line != place.line || !holds || !same_file(place.file, r.at.file)) {
                continue;
            }

            if (place.col != 0 || r.role != "use") {
                return &r;
            }

            first = first != nullptr ? first : &r;
        }

        return first;
    }

    /**
     * The declarations a subject names (docs/build.md, Queries): the target of the record at a place, else every first
     * declaration's `top` record, trait function and field of that name whose scope path ends in the qualifier, and
     * for a name alone, the C declarations of that name that records use, a file's own macros included.
     *
     * @returns false after reporting that it names none.
     */
    bool find_subjects(const std::string &subject, std::vector<Record> &found) {
        if (std::optional<Place> place = parse_place(subject)) {
            const Record *at = record_at(*place);

            if (at != nullptr && !at->target.file.empty()) {
                found.push_back(record(at->target, *at));
            } else {
                error_general("no name with a known declaration at " + subject);
            }

            return !found.empty();
        }

        // A function is named by its first declaration, which its later ones target.
        for (const Record &r : _index.records) {
            bool declaration = (r.role == "top" && r.target == r.at) ||
                               (r.role == "decl" && (r.kind == "method" || r.kind == "property"));

            if (declaration && subject.ends_with(name(r)) && named(r, subject)) {
                found.push_back(r);
            }
        }

        // A bare name also names the C declarations the records use by that name, a macro of a file's own `#define`
        // among them, wherever its directive is.
        std::set<Place> c_declarations;

        for (const Record &r : _index.records) {
            bool in_c = !r.target.file.ends_with(".cove") || r.kind == "macro";
            bool bare = r.role == "use" && !r.target.file.empty() && in_c && subject.find("::") == std::string::npos;

            if (bare && name(r) == subject && c_declarations.insert(r.target).second) {
                found.push_back(record(r.target, r));
            }
        }

        if (found.empty()) {
            error_general("no declaration named '" + subject + "' (a local is found by its place, FILE:LINE:COL)");
        }

        return !found.empty();
    }

    /** The places of a declaration's group: a trait's function and the impl functions that define it, else itself. */
    std::set<Place> group(const Place &place) {
        auto link = _index.implements.find(place);
        Place trait = link != _index.implements.end() ? link->second : place;
        std::set<Place> keys = {trait};

        for (const auto &[impl, to] : _index.implements) {
            if (to == trait) {
                keys.insert(impl);
            }
        }

        return keys;
    }

    /** The places whose calls call a function: an impl's function and its trait's function, else its group. */
    std::set<Place> call_keys(const Place &place) {
        auto link = _index.implements.find(place);

        return link != _index.implements.end() ? std::set<Place>{place, link->second} : group(place);
    }

    /** The function definition holding a place, or null. */
    const Block *function_at(const Place &place) {
        auto holds = [&](const Block &b) { return b.from <= place && place <= b.to; };
        auto found = std::ranges::find_if(_index.functions, holds);

        return found != _index.functions.end() ? &*found : nullptr;
    }

    /**
     * The definition of the function declared at a place, as a prototype is before it: the block that starts at a `top`
     * record targeting the place; null for a function without a body.
     */
    const Block *function_block(const Place &place) {
        for (const Record &r : _index.records) {
            auto found = r.role == "top" && r.target == place ? std::ranges::find(_index.functions, r.at, &Block::from)
                                                               : _index.functions.end();

            if (found != _index.functions.end()) {
                return &*found;
            }
        }

        return nullptr;
    }

    /** Write `(none)` for an answer with no line. */
    void none_unless(bool answered) {
        if (!answered) {
            _out << "(none)\n";
        }
    }

    /** `def`: a declaration line per subject. */
    void def(const std::vector<Record> &subjects) {
        for (const Record &s : subjects) {
            _out << declaration_line(s) << '\n';
        }
    }

    /** `outline`: a declaration line per `top` record and trait function of a file. */
    void outline(const std::string &file) {
        bool answered = false;

        for (const Record &r : _index.records) {
            if ((r.role == "top" || (r.role == "decl" && r.kind == "method")) && same_file(file, r.at.file)) {
                _out << declaration_line(r) << '\n';
                answered = true;
            }
        }

        none_unless(answered);
    }

    /**
     * The first line of a declaration's doc comment, the run of `//` lines or the block comment just above its first
     * line, else that line.
     */
    uint32_t doc_start(const Place &place) {
        uint32_t first = span_of(place).first;
        std::string_view above = trimmed(line(place.file, first - 1));

        if (above.starts_with("//")) {
            while (first > 1 && trimmed(line(place.file, first - 1)).starts_with("//")) {
                first--;
            }
        } else if (above.ends_with("*/")) {
            do {
                first--;
            } while (first > 1 && line(place.file, first).find("/*") == std::string_view::npos);
        }

        return first;
    }

    /**
     * `show`: per subject its declaration line, then its doc comment and its lines, at most MAX_SHOW_LINES; for a
     * function, those of its definition.
     */
    void show(const std::vector<Record> &subjects) {
        for (const Record &s : subjects) {
            const Block *body = function_block(s.at);
            Place at = body != nullptr ? body->from : s.at;
            uint32_t last = body != nullptr ? body->to.line : span_of(at).last;
            uint32_t first = doc_start(at);
            uint32_t shown = std::min(last, first + MAX_SHOW_LINES - 1);
            _out << declaration_line(s) << '\n';

            for (uint32_t n = first; n <= shown; n++) {
                _out << std::setw(5) << n << " | " << line(at.file, n) << '\n';
            }

            if (shown < last) {
                _out << "      | … (to line " << last << ")\n";
            }
        }
    }

    /** `refs`: every use of the subjects' groups, with the function it is in. */
    void refs(const std::vector<Record> &subjects) {
        std::set<Place> keys;
        bool answered = false;

        for (const Record &s : subjects) {
            keys.merge(group(s.at));
        }

        for (const Record &r : _index.records) {
            if (r.role != "use" || !keys.contains(r.target)) {
                continue;
            }

            const Block *block = function_at(r.at);
            std::string in = block != nullptr ? "in " + qualified(record(block->from)) + ": " : "";
            _out << format(r.at) << ": " << in << trimmed(line(r.at.file, r.at.line)) << '\n';
            answered = true;
        }

        none_unless(answered);
    }

    /**
     * `callers`: each function using a subject as a function, in the order of its first such use, with the lines of its
     * calls, of the calls through the subject's trait from an impl function's, and, for what can be called, a function,
     * a method or a pointer to a function (a `callable` line), of its address taken, of a macro call's arguments that
     * name it and of a pointer's value read; such uses outside every function body under their file.
     */
    void callers(const std::vector<Record> &subjects) {
        std::set<Place> keys;
        std::set<Place> traits;  // the trait functions whose calls may call an impl function among the subjects
        using Use = std::tuple<Place, std::string, std::string>;  // the caller, the access, the trait called through
        std::vector<Use> order;
        std::map<Use, std::vector<uint32_t>> lines;

        for (const Record &s : subjects) {
            keys.merge(call_keys(s.at));
            auto link = _index.implements.find(s.at);

            if (link != _index.implements.end()) {
                traits.insert(link->second);
            }
        }

        for (const Record &r : _index.records) {
            // A call of any kind; another use of a value only of what can be called, by its type, as a read of a
            // pointer passes on what it points to, while a function's is its address (docs/build.md, The editor index).
            bool callable = is_function(r) || _index.callable.contains(r.target);
            bool passed = r.access == "address" || r.access == "macro" || r.access == "read";
            bool as_function = r.access == "call" || (callable && passed);

            if (r.role != "use" || !as_function || !keys.contains(r.target)) {
                continue;
            }

            const Block *block = function_at(r.at);
            bool through = r.access == "call" && traits.contains(r.target);
            Use use{block != nullptr ? block->from : Place{r.at.file, 0, 0}, r.access,
                    through ? record(r.target).container : ""};
            std::vector<uint32_t> &calls = lines[use];

            if (calls.empty()) {
                order.push_back(use);
            }

            if (std::ranges::find(calls, r.at.line) == calls.end()) {
                calls.push_back(r.at.line);
            }
        }

        for (const Use &use : order) {
            _out << caller_line(use, lines[use]) << '\n';
        }

        none_unless(!order.empty());
    }

    /**
     * A line of `callers`: the caller, or its file for uses outside every function, then how it uses the subject on
     * `lines`, a call, a call through a trait, its address taken, a macro's argument or its value read, and what the
     * answer cannot follow from there.
     */
    std::string caller_line(const std::tuple<Place, std::string, std::string> &use, const std::vector<uint32_t> &lines) {
        const auto &[caller, access, trait] = use;
        Record r = record(caller);
        std::string head =
            caller.line != 0 ? format(caller) + ": " + r.kind + ' ' + qualified(r) : caller.file + ": file scope";

        if (access == "address") {
            return head + ": takes its address on " + line_list(lines) + " (calls through that pointer are not followed)";
        }

        if (access == "read") {
            return head + ": reads it on " + line_list(lines) + " (calls through the value read are not followed)";
        }

        if (access == "macro") {
            return head + ": passes it to a macro on " + line_list(lines) + " (what the expansion does with it is not " +
                   "followed)";
        }

        if (!trait.empty()) {
            return head + ": calls through trait '" + trait + "' on " + line_list(lines) + ", which may call another impl";
        }

        return head + ": calls on " + line_list(lines);
    }

    /**
     * `callees`: per subject its declaration line, then one for each function or method its body calls, each once,
     * and for each pointer and function-like macro it calls, the lines of those calls and what the answer cannot follow.
     */
    void callees(const std::vector<Record> &subjects) {
        for (const Record &s : subjects) {
            const Block *body = function_block(s.at);
            std::vector<Place> order;
            std::map<Place, std::pair<Record, std::vector<uint32_t>>> calls;  // callee -> its record and the lines
            _out << declaration_line(s) << '\n';

            for (const Record &r : _index.records) {
                bool inside = body != nullptr && body->from <= r.at && r.at <= body->to;

                if (!inside || r.access != "call" || r.target.file.empty()) {
                    continue;
                }

                auto [found, added] = calls.try_emplace(r.target, record(r.target, r), std::vector<uint32_t>{});
                order.insert(order.end(), added ? 1 : 0, r.target);

                if (std::ranges::find(found->second.second, r.at.line) == found->second.second.end()) {
                    found->second.second.push_back(r.at.line);
                }
            }

            for (const Place &callee : order) {
                const auto &[t, lines] = calls.at(callee);
                bool macro = t.kind == "macro";
                std::string through = macro ? "calls on " + line_list(lines) + ": the calls in its expansion are not "
                                                                              "followed"
                                            : "calls through it on " + line_list(lines) + ": the functions it points "
                                                                                          "to are not followed";
                _out << "  " << (is_function(t) ? declaration_line(t) : format(t.at) + ": " + t.kind + ' ' +
                                                                            qualified(t) + ": " + through)
                     << '\n';
            }

            if (order.empty()) {
                _out << "  (none)\n";
            }
        }
    }

    /** `impls`: the heads of the impls of a trait or on a type, else the impl functions defining a trait's function. */
    void impls(const std::vector<Record> &subjects) {
        std::set<Place> keys;
        bool heads = false;
        bool functions = false;

        for (const Record &s : subjects) {
            keys.insert(s.at);
        }

        // Both are sorted by their first place, the head or the impl function.
        for (const auto &[head, trait] : _index.impls) {
            if (keys.contains(trait) || keys.contains(record(head).target)) {
                _out << format(head) << ": " << declaration(head) << '\n';
                heads = true;
            }
        }

        for (const auto &[impl, trait] : _index.implements) {
            if (!heads && keys.contains(trait)) {
                _out << declaration_line(record(impl)) << '\n';
                functions = true;
            }
        }

        none_unless(heads || functions);
    }
};

} // namespace

bool answer_query(const Query &query, const std::string &index, std::ostream &out) {
    return Querier(parse_index(index), query.base_dir, out).answer(query);
}

} // namespace cove
