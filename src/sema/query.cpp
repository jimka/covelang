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
#include <vector>

#include "support/diag.h"
#include "support/source.h"

// The answers of `cove query` (docs/build.md, Queries), read from the text of `cove check --index` of each build: its
// records, its function `block` lines, its `implements`, `impl` and `member` lines. The group of a trait's function,
// the calls of a function and the impls of a trait follow the rules of the VS Code extension's navigation
// (editors/vscode/index.js `related`, navigation.js `incoming`, `outgoing` and `implementation`).

namespace cove {

namespace {

namespace fs = std::filesystem;

/** The fields of a record line; the `top` line of an impl's function has one more, its impl. */
constexpr size_t RECORD_FIELDS = 10;

/** The fields of a `block`, `implements` and `impl` line. */
constexpr size_t LINK_FIELDS = 7;

/** The fields of a `member` line. */
constexpr size_t MEMBER_FIELDS = 8;

/** The fields of a `partial` line: `partial`, the file, and the line and column of a function whose body did not parse. */
constexpr size_t PARTIAL_FIELDS = 4;

/** The fields of a `scope` line: `scope`, a module's file, and a module's whose impls it can call, itself included. */
constexpr size_t SCOPE_FIELDS = 3;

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
    std::string container;  // the impl of an impl's function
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
    std::map<Place, std::string> member_types;  // a field's place -> the type it is a member of
    std::set<Place> partial;                    // the name of each function whose body did not parse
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

/** Read the index lines a query uses (docs/build.md, The editor index), skipping any other. */
Index parse_index(const std::string &text) {
    Index index;
    std::istringstream lines(text);
    std::string line;

    while (std::getline(lines, line)) {
        std::vector<std::string> f = split(line, "\t");
        bool link = f.size() == LINK_FIELDS;

        if (f.size() == RECORD_FIELDS || f.size() == RECORD_FIELDS + 1) {
            std::string container = f.size() > RECORD_FIELDS ? f[RECORD_FIELDS] : "";
            Record record{f[0], place_of(f, 1), 0, f[5], place_of(f, 6), container};
            parse_number(f[4], record.length);

            if (index.at.emplace(record.at, index.records.size()).second) {
                index.records.push_back(std::move(record));
            }
        } else if (link && f[0] == "block" && f[6] != "block") {
            Block block{place_of(f, 1), {f[1], 0, 0}};
            parse_number(f[4], block.to.line);
            parse_number(f[5], block.to.col);
            index.functions.push_back(block);
        } else if (link && f[0] == "implements") {
            index.implements.emplace(place_of(f, 1), place_of(f, 4));
        } else if (link && f[0] == "impl") {
            index.impls.emplace(place_of(f, 1), place_of(f, 4));
        } else if (f.size() == MEMBER_FIELDS && f[0] == "member" && f[3] == "property") {
            index.member_types.emplace(place_of(f, 4), f[1]);
        } else if (f.size() == PARTIAL_FIELDS && f[0] == "partial") {
            index.partial.insert(place_of(f, 1));
        } else if (f.size() == SCOPE_FIELDS && f[0] == "scope") {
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

/** Whether a record is a call: the use of a function or a method. */
bool is_call(const Record &r) {
    return r.role == "use" && (r.kind == "function" || r.kind == "method");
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

        if (source((fs::path(_base_dir) / file).string()) == nullptr) {
            error_general("cannot read '" + file + "'");
        } else if (!query.stopped.empty()) {
            error_general("no index holds '" + file + "': '" + query.stopped.front() + "' stopped before name "
                          "resolution; run it to see why");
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

        Record stand_in{"decl", place, hint.length, hint.kind, place, ""};

        return found != _index.at.end() ? _index.records[found->second] : stand_in;
    }

    /** The name a record spells. */
    std::string name(const Record &r) {
        std::string_view text = line(r.at.file, r.at.line);

        return std::string(text.substr(std::min<size_t>(r.at.col - 1, text.size()), r.length));
    }

    /** A record's container: an impl's function's impl, or the type a field is a member of, without type arguments. */
    std::string container(const Record &r) {
        auto member = _index.member_types.find(r.at);
        std::string type = member != _index.member_types.end() ? member->second : r.container;

        for (std::string_view tag : {"struct ", "union ", "enum "}) {
            if (type.starts_with(tag)) {
                type.erase(0, tag.size());
            }
        }

        return type.substr(0, type.find('<'));
    }

    /** A record's name after its container and `::`, as `Point::Area::area`. */
    std::string qualified(const Record &r) {
        std::string scope = container(r);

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

    /** A declaration's source line, trimmed, cut at its first `//` and without a `{` at its end. */
    std::string declaration(const Place &place) {
        std::string_view text = line(place.file, place.line);
        text = trimmed(text.substr(0, text.find("//")));

        return std::string(text.ends_with('{') ? trimmed(text.substr(0, text.size() - 1)) : text);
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
     * The declarations a subject names (docs/build.md, Queries): the target of the record at a place, else every `top`
     * record, trait function and field of that name whose scope path ends in the qualifier.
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

        for (const Record &r : _index.records) {
            bool declaration = r.role == "top" || (r.role == "decl" && (r.kind == "method" || r.kind == "property"));

            if (declaration && subject.ends_with(name(r)) && named(r, subject)) {
                found.push_back(r);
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

    /** The definition of the function declared at a place, or null for one without a body. */
    const Block *function_block(const Place &place) {
        auto found = std::ranges::find(_index.functions, place, &Block::from);

        return found != _index.functions.end() ? &*found : nullptr;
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

    /** The first line of a declaration's doc comment, the run of `//` lines or the block comment just above it. */
    uint32_t doc_start(const Place &place) {
        uint32_t first = place.line;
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

    /** A declaration's last line: its body's, else the line where the brackets opened since its start close. */
    uint32_t source_end(const Place &place) {
        const Block *body = function_block(place);
        const SourceFile *file = source(place.file);
        auto count = static_cast<uint32_t>(file != nullptr ? file->line_starts.size() : 0);
        uint32_t n = place.line;

        if (body != nullptr) {
            return body->to.line;
        }

        for (int open = 0; n <= count; n++) {
            for (char c : line(place.file, n)) {
                open += (c == '(' || c == '[' || c == '{' ? 1 : 0) - (c == ')' || c == ']' || c == '}' ? 1 : 0);
            }

            if (open <= 0) {
                break;
            }
        }

        return std::min(n, count);
    }

    /** `show`: per subject its declaration line, then its doc comment and source lines, at most MAX_SHOW_LINES. */
    void show(const std::vector<Record> &subjects) {
        for (const Record &s : subjects) {
            uint32_t last = source_end(s.at);
            uint32_t shown = std::min(last, s.at.line + MAX_SHOW_LINES - 1);
            _out << declaration_line(s) << '\n';

            for (uint32_t n = doc_start(s.at); n <= shown; n++) {
                _out << std::setw(5) << n << " | " << line(s.at.file, n) << '\n';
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

    /** `callers`: each function calling a subject, in the order of its first call, with the lines of its calls. */
    void callers(const std::vector<Record> &subjects) {
        std::set<Place> keys;
        std::vector<Place> order;
        std::map<Place, std::vector<uint32_t>> lines;  // a caller -> the lines of its calls

        for (const Record &s : subjects) {
            keys.merge(call_keys(s.at));
        }

        for (const Record &r : _index.records) {
            const Block *block = is_call(r) && keys.contains(r.target) ? function_at(r.at) : nullptr;

            if (block == nullptr) {
                continue;
            }

            std::vector<uint32_t> &calls = lines[block->from];

            if (calls.empty()) {
                order.push_back(block->from);
            }

            if (std::ranges::find(calls, r.at.line) == calls.end()) {
                calls.push_back(r.at.line);
            }
        }

        for (const Place &caller : order) {
            Record r = record(caller);
            std::string numbers;

            for (uint32_t n : lines[caller]) {
                numbers += (numbers.empty() ? "" : ", ") + std::to_string(n);
            }

            _out << format(caller) << ": " << r.kind << ' ' << qualified(r) << ": calls on line"
                 << (lines[caller].size() > 1 ? "s " : " ") << numbers << '\n';
        }

        none_unless(!order.empty());
    }

    /** `callees`: per subject its declaration line, then one for each function or method its body calls, each once. */
    void callees(const std::vector<Record> &subjects) {
        for (const Record &s : subjects) {
            const Block *body = function_block(s.at);
            std::set<Place> seen;
            _out << declaration_line(s) << '\n';

            for (const Record &r : _index.records) {
                bool inside = body != nullptr && body->from <= r.at && r.at <= body->to;

                if (inside && is_call(r) && !r.target.file.empty() && seen.insert(r.target).second) {
                    _out << "  " << declaration_line(record(r.target, r)) << '\n';
                }
            }

            if (seen.empty()) {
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
