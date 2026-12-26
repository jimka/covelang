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
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string_view>
#include <tuple>
#include <vector>

#include "support/diag.h"
#include "support/source.h"

// The answers of `cove query` (docs/build/queries.md), read from the text of `cove check --index` of each build: its
// records, its function `block` lines, its `implements`, `impl`, `alias` and `span` lines. The group of a trait's
// function, the calls of a function and the impls of a trait follow the rules of the VS Code extension's navigation
// (editors/vscode/index.js `related`, navigation.js `incoming`, `outgoing` and `implementation`).

namespace cove {

namespace {

namespace fs = std::filesystem;

/**
 * The fields of each kind of index line a query reads (docs/build/editor-index.md, The editor index): a record's
 * twelve, ending in its access and container; a `block`'s and an `implements`' seven; a `span`'s nine, ending in two
 * columns; an `impl`'s ten, ending in its type's declaration; an `alias`'s nine, ending in the impl as a typedef spells
 * it and whether it applies to the typedef's type; a `cdoc`'s eleven; a `doc`'s nine, ending in a C declaration's key; a
 * `designates`' eight, a macro's use, the function it designates there and its name; a `made`'s nine, a call no name spells; a `partial`'s,
 * a `callable`'s and a `cdecl`'s four; a `scope`'s, a `module`'s and a `spelling`'s three; a `header`'s two.
 */
const std::map<std::string_view, size_t> FIELDS = {
    {"top", 12},    {"decl", 12},    {"use", 12},  {"block", 7}, {"span", 9},  {"impl", 10},   {"implements", 7},
    {"partial", 4}, {"callable", 4}, {"scope", 3}, {"doc", 9},   {"cdoc", 11}, {"cdecl", 4},   {"module", 3},
    {"header", 2},  {"designates", 8}, {"alias", 9}, {"spelling", 3}, {"made", 9}};

/**
 * The source lines `show` prints of one declaration: about one screen, which keeps an answer under about 1,000 tokens;
 * its doc comment and signature come first, and a last line says where the rest ends.
 */
constexpr uint32_t MAX_SHOW_LINES = 50;

/**
 * A place as the index writes it: the file, the line and the byte column from 1; an empty file for none. Its file and
 * the texts of what follows are views of the indexes' text, or of the query's subject.
 */
struct Place {
    std::string_view file;
    uint32_t line = 0;
    uint32_t col = 0;

    auto operator<=>(const Place &) const = default;
};

/** A line of the index that names something: `top`, `decl` or `use`, where, what, and the declaration it names. */
struct Record {
    std::string_view role;
    Place at;
    uint32_t length = 0;
    std::string_view kind;
    Place target;
    std::string_view container;  // an impl function's impl, a field's struct or union, a trait function's trait
    std::string_view access;     // a use of a value: `read`, `write`, `call` or `address`
    const Record *use = nullptr;    // a C declaration found by a use: that use, whose name tells its `cdoc` line apart
    std::string_view spelled{};     // a name its place may not spell, as a macro can write a declaration: a function's
                                    // that a `designates` line names; else empty
};

/** A declaration's lines: its first, its signature's last and its last. */
struct Span {
    uint32_t first = 0;
    uint32_t signature = 0;
    uint32_t last = 0;
};

/** A typedef of an impl's type, from an `alias` line: its place, the impl as it spells it, whether the impl applies. */
struct Alias {
    Place place;
    std::string_view spelled;
    bool applies = false;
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
    std::multimap<Place, Alias> aliases;        // an impl head or function -> each typedef of its type
    std::map<Place, Span> spans;                // a declaration's name -> its lines
    std::set<Place> partial;                    // the name of each function whose body did not parse
    std::set<Place> callable;                   // each value a use names that can be called by its type
    std::map<Place, Record> designates;         // a use of an object-like macro -> a record standing for the
                                                // function its value designates, at the function's declaration
    std::vector<Record> made;                   // a call the checker makes where no name is written, a use with the
                                                // access `made`, by place (`made` lines)
    std::set<std::string_view> modules;         // the file of each module a build loaded
    std::map<std::string_view, std::string_view> module_names;  // a module's file -> its name, `geo`, `std::io`
    std::set<std::string_view> headers;         // each file the reading of the C headers read
    std::map<std::pair<Place, std::string_view>, TextRange> docs;  // a declaration, a C one with its key -> its comment
    std::set<Place> cdecls;                     // each place of a C declaration a record targets

    /** Each instance's spelling and its spelling with every module path (`spelling` lines). */
    std::set<std::pair<std::string_view, std::string_view>> spellings;

    /**
     * A C declaration's place and a name it declares -> the file and range of the comment of the doc statement that
     * documents the name (spec 2.8).
     */
    std::map<std::pair<Place, std::string_view>, std::pair<std::string_view, TextRange>> cdocs;
};

/** Store `text` as a number in `value`; false, leaving it alone, unless `text` is all digits. */
bool parse_number(std::string_view text, uint32_t &value) {
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);

    return !text.empty() && ec == std::errc() && end == text.data() + text.size();
}

/** Put the fields of `line`, which its tabs separate, in `fields`. */
void split_fields(std::string_view line, std::vector<std::string_view> &fields) {
    fields.clear();

    for (size_t tab = line.find('\t'); tab != std::string_view::npos; tab = line.find('\t')) {
        fields.push_back(line.substr(0, tab));
        line.remove_prefix(tab + 1);
    }

    fields.push_back(line);
}

/** `text` without the blanks at its ends. */
std::string_view trimmed(std::string_view text) {
    size_t first = text.find_first_not_of(" \t");

    return first == std::string_view::npos ? "" : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

/** The place in fields `i` to `i + 2` of an index line. */
Place place_of(const std::vector<std::string_view> &fields, size_t i) {
    Place place{fields[i], 0, 0};
    parse_number(fields[i + 1], place.line);
    parse_number(fields[i + 2], place.col);

    return place;
}

/** A place as an answer line starts with it, `file:line:col`. */
std::string format(const Place &place) {
    return std::string(place.file) + ':' + std::to_string(place.line) + ':' + std::to_string(place.col);
}

/** The kinds of `block` line that are a function's definition, from its name to its `}`. */
const std::set<std::string_view> FUNCTION_BLOCKS = {"function", "method", "impl"};

/** Read the lines of `text` that a query uses (docs/build/editor-index.md, The editor index) into `index`. */
void read_index(std::string_view text, Index &index) {
    std::vector<std::string_view> f;

    // Each line ends in a line end.
    for (size_t end = text.find('\n'); end != std::string_view::npos; end = text.find('\n')) {
        split_fields(text.substr(0, end), f);
        text.remove_prefix(end + 1);
        std::string_view head = f[0];
        auto kind = FIELDS.find(head);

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
        } else if (head == "alias") {
            index.aliases.emplace(place_of(f, 1), Alias{place_of(f, 4), f[7], f[8] == "1"});
        } else if (head == "span") {
            Span &span = index.spans[place_of(f, 1)];
            parse_number(f[4], span.first);
            parse_number(f[5], span.signature);
            parse_number(f[6], span.last);
        } else if (head == "partial") {
            index.partial.insert(place_of(f, 1));
        } else if (head == "callable") {
            index.callable.insert(place_of(f, 1));
        } else if (head == "designates") {
            Place function = place_of(f, 4);
            auto length = static_cast<uint32_t>(f[7].size());
            index.designates.emplace(place_of(f, 1),
                                     Record{"decl", function, length, "function", function, "", "", nullptr, f[7]});
        } else if (head == "made") {
            Record &call =
                index.made.emplace_back(Record{"use", place_of(f, 1), 0, "method", place_of(f, 5), "", "made"});
            parse_number(f[4], call.length);
        } else if (head == "scope") {
            index.modules.insert(f[1]);
        } else if (head == "module") {
            index.module_names.emplace(f[1], f[2]);
        } else if (head == "header") {
            index.headers.insert(f[1]);
        } else if (head == "spelling") {
            index.spellings.emplace(f[1], f[2]);
        } else if (head == "cdecl") {
            index.cdecls.insert(place_of(f, 1));
        } else if (head == "cdoc") {
            auto &[file, doc] = index.cdocs.try_emplace({place_of(f, 1), f[4]}, f[5], TextRange{}).first->second;
            parse_number(f[6], doc.line);
            parse_number(f[7], doc.col);
            parse_number(f[8], doc.end_line);
            parse_number(f[9], doc.end_col);
        } else if (head == "doc") {
            TextRange &doc = index.docs[{place_of(f, 1), f[8]}];
            parse_number(f[4], doc.line);
            parse_number(f[5], doc.col);
            parse_number(f[6], doc.end_line);
            parse_number(f[7], doc.end_col);
        }
    }
}

/** What a query reads of `texts`, the builds' indexes. */
Index read_indexes(const std::vector<std::string_view> &texts) {
    Index index;
    std::ranges::for_each(texts, [&index](std::string_view text) { read_index(text, index); });
    std::ranges::sort(index.made, {}, [](const Record &r) { return std::tie(r.at, r.target); });

    return index;
}

/**
 * A subject that is a place, `file:line` or `file:line:col`: up to two `:<digits>` groups from the right, a `:` after
 * another `:` ending the search, so that `geo::twice` is a name.
 */
std::optional<Place> parse_place(std::string_view subject) {
    Place place{subject, 0, 0};

    for (uint32_t *number : {&place.col, &place.line}) {
        size_t colon = place.file.rfind(':');

        if (colon == std::string_view::npos || colon == 0 || place.file[colon - 1] == ':' ||
            !parse_number(place.file.substr(colon + 1), *number)) {
            break;
        }

        place.file = place.file.substr(0, colon);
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

/** Whether a use calls what it names, where its name is written or where Cove makes the call (a `made` line). */
bool is_call(const Record &r) {
    return r.access == "call" || r.access == "made";
}

/** What an answer says of a call made where no name is written, so that no reader looks for the name. */
constexpr std::string_view MADE = "where no name is written (an operator, a subscript or a conversion)";

/** `n` lines as an answer lists them: `line 4`, `lines 4, 6`. */
std::string line_list(const std::vector<uint32_t> &lines) {
    std::string numbers;

    for (uint32_t n : lines) {
        numbers += (numbers.empty() ? "" : ", ") + std::to_string(n);
    }

    return (lines.size() > 1 ? "lines " : "line ") + numbers;
}

/**
 * What a use of a callee does on `lines`, by its access (docs/build/editor-index.md, The editor index), and what an
 * answer cannot follow from there: a call, its address taken, a macro's argument, its value read or a call made where
 * no name is written.
 */
std::string use_text(std::string_view access, const std::vector<uint32_t> &lines) {
    if (access == "address") {
        return "takes its address on " + line_list(lines) + " (calls through that pointer are not followed)";
    }

    if (access == "read") {
        return "reads it on " + line_list(lines) + " (calls through the value read are not followed)";
    }

    if (access == "macro") {
        return "passes it to a macro on " + line_list(lines) + " (what the expansion does with it is not followed)";
    }

    if (access == "made") {
        return "calls on " + line_list(lines) + ' ' + std::string(MADE);
    }

    return "calls on " + line_list(lines);
}

/**
 * How much of `subject`, from its start, spells the type that `full` spells with every struct, union and enum's module
 * path (a `spelling` line), each path written in full or left out: `struct Box<struct P>` and
 * `struct box::Box<struct geo::P>` spell `struct box::Box<struct geo::P>`, `struct Box<struct ui::P>` does not;
 * npos where it spells another.
 */
size_t spelled_length(std::string_view subject, std::string_view full) {
    constexpr std::string_view WORD = "0123456789:ABCDEFGHIJKLMNOPQRSTUVWXYZ_abcdefghijklmnopqrstuvwxyz";
    size_t length = subject.size();

    while (!full.empty()) {
        std::string_view word = full.substr(0, std::max<size_t>(full.find_first_not_of(WORD), 1));
        size_t colons = word.rfind("::");
        size_t path = colons == std::string_view::npos ? 0 : colons + 2;

        if (path > 0 && subject.starts_with(word.substr(0, path))) {
            subject.remove_prefix(path);
        }

        if (!subject.starts_with(word.substr(path))) {
            return std::string_view::npos;
        }

        subject.remove_prefix(word.size() - path);
        full.remove_prefix(word.size());
    }

    return length - subject.size();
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
        std::string_view file = query.kind == "outline" ? query.subject : place ? place->file : "";

        if (!file.empty() && !loaded(file)) {
            report_unloaded(std::string(file), query);

            return false;
        }

        if (query.kind == "outline") {
            outline(query.subject);
        } else if (find_subjects(query.subject, subjects)) {
            (this->*kinds.at(query.kind))(subjects);
        } else {
            return false;
        }

        for (const std::string &note : _notes) {
            _out << "note: " << note << '\n';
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
    std::map<std::string, std::unique_ptr<SourceFile>, std::less<>> _sources;
    std::map<std::string, std::string> _canonical;
    std::vector<std::string> _notes;  // for each declaration named only through an impl that does not apply (named)
    std::map<const Record *, Record> _calls;  // called's records, by the use each stands for

    /**
     * What a use uses: for a use of an object-like macro whose value designates a function there (a `designates`
     * line), a use of that function at the macro's name, which names it by the function's record (Record::use), a read
     * taking its address as a function's does; else the use.
     */
    const Record &called(const Record &use) {
        bool as_function = use.access == "call" || use.access == "address" || use.access == "read" ||
                           use.access == "macro";
        auto found = as_function ? _index.designates.find(use.at) : _index.designates.end();

        if (found == _index.designates.end()) {
            return use;
        }

        Record call = use;
        call.kind = "function";
        call.target = found->second.at;
        call.access = use.access == "read" ? "address" : use.access;
        call.use = &found->second;

        return _calls.try_emplace(&use, std::move(call)).first->second;
    }

    /** The records, then the calls made where no name is written (`made` lines), which callers and callees read. */
    std::vector<const Record *> with_made() const {
        std::vector<const Record *> all;

        for (const std::vector<Record> *list : {&_index.records, &_index.made}) {
            std::ranges::transform(*list, std::back_inserter(all), [](const Record &r) { return &r; });
        }

        return all;
    }

    /** A file, read once through load_source, so an unsaved text as the check read it; null if it cannot be read. */
    const SourceFile *source(std::string_view file) {
        auto found = _sources.find(file);

        if (found == _sources.end()) {
            found = _sources.emplace(file, load_source(std::string(file))).first;
        }

        return found->second.get();
    }

    /** Line `n` (from 1) of `file`, "" past its end. */
    std::string_view line(std::string_view file, uint32_t n) {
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
    bool same_file(std::string_view file, std::string_view indexed) {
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

    /** Whether a subject's `file` is a module's or a header's that a build read. */
    bool loaded(std::string_view file) {
        auto same = [&](std::string_view read) { return same_file(file, read); };

        return std::ranges::any_of(_index.modules, same) || std::ranges::any_of(_index.headers, same);
    }

    /**
     * The record at `place`, else one standing for it, with `hint`'s kind and length, as for a C declaration, and
     * `hint` as its use when it is one, a record of the index.
     */
    Record record(const Place &place, const Record &hint = {}) {
        auto found = _index.at.find(place);

        Record stand_in{"decl", place, hint.length, hint.kind, place, "", "", hint.role == "use" ? &hint : nullptr};

        return found != _index.at.end() ? _index.records[found->second] : stand_in;
    }

    /**
     * The name a record spells, or for one standing for a C declaration found by a use, the use's, or for a function a
     * `designates` line names, its name there.
     */
    std::string_view name(const Record &r) {
        if (r.use != nullptr) {
            return name(*r.use);
        }

        if (!r.spelled.empty()) {
            return r.spelled;
        }

        std::string_view text = line(r.at.file, r.at.line);

        return text.substr(std::min<size_t>(r.at.col - 1, text.size()), r.length);
    }

    /**
     * A record's name after its container and `::`, as `Point::Area::area` or `float<3>::sum`; for one standing for a C
     * member found by a use, its key, as `struct tm.tm_year` (c_doc_keys).
     */
    std::string qualified(const Record &r) {
        bool member = r.use != nullptr && r.kind == "property";
        std::string scope(member ? r.use->container : r.container);

        return scope.append(member ? "." : scope.empty() ? "" : "::").append(name(r));
    }

    /**
     * Whether a subject, `name` or `Q::…::name`, ends the record's scope path: its module's name (a `module` line),
     * then its container, or that container as a typedef of its type spells it (an `alias` line), each naming an
     * instance with every module path, then its name. A declaration named through a typedef whose type its impl does
     * not apply to gets a note, as `T::f` reaches it in code and reports the bounds (spec 3.4, 8.7), also where another
     * type spelled alike has an impl that applies.
     */
    bool named(const Record &r, const std::string &subject) {
        auto module = _index.module_names.find(r.at.file);
        std::string path = module != _index.module_names.end() ? "::" + std::string(module->second) : "";
        auto ends = [&](const std::string &scope) { return (path + "::" + scope).ends_with("::" + subject); };
        auto through = [&](const Alias &alias) {
            return ends(std::string(alias.spelled).append("::").append(name(r)));
        };

        if (ends(qualified(r))) {
            return true;
        }

        bool unmet = aliased(r.at, false, through);

        if (unmet) {
            _notes.push_back(format(r.at) + ": '" + subject +
                             "' names it through a type its impl does not apply to; a call through that type " +
                             "reports why (spec 8.6, 8.7)");
        }

        return unmet || aliased(r.at, true, through);
    }

    /**
     * Spell the instance `subject` starts with, after a module path and before `::` or a pointer's ` *`, with every
     * module path (`spelling` lines), as containers and `alias` lines name an instance in every build, where it writes
     * one with each module path in full or left out and its keyword or not (spelled_length); of several, those it
     * writes as an index spells them or with every path; false after reporting that it still writes several.
     */
    bool respelled(std::string &subject) {
        struct Fit {
            size_t length = 0;   // of the instance in `subject`
            bool exact = false;  // written as an index spells it or with every module path
        };
        constexpr std::string_view KEYWORD = "struct ";  // an instance's spelling starts with it: a generic is a struct
        std::map<std::string_view, Fit> fits;              // each instance it writes, with every module path
        size_t keyword = subject.find(KEYWORD);
        size_t start = keyword != std::string::npos && keyword >= 2 && subject.compare(keyword - 2, 2, "::") == 0
                           ? keyword : 0;
        std::string_view rest = std::string_view(subject).substr(start);  // after the module path before the instance

        for (const auto &[spelling, full] : _index.spellings) {
            size_t length = spelled_length(rest, rest.starts_with(KEYWORD) ? full : full.substr(KEYWORD.size()));
            size_t after = length;  // past each ` *` of a pointer to the instance

            while (after != std::string_view::npos && rest.substr(after).starts_with(" *")) {
                after += 2;
            }

            if (after != std::string_view::npos && rest.substr(after).starts_with("::")) {
                std::string_view written = rest.substr(0, length);
                fits[full] = {length, fits[full].exact || written == spelling || written == full};
            }
        }

        if (std::ranges::any_of(fits | std::views::values, &Fit::exact)) {
            std::erase_if(fits, [](const auto &fit) { return !fit.second.exact; });
        }

        if (fits.size() > 1) {
            std::string list;

            for (std::string_view full : fits | std::views::keys) {
                list.append(list.empty() ? "'" : ", '").append(full).append("'");
            }

            error_general("'" + std::string(rest.substr(0, fits.begin()->second.length)) +
                          "' names more than one type: " + list);

            return false;
        }

        if (!fits.empty()) {
            const auto &[full, fit] = *fits.begin();
            subject.replace(start, fit.length, full);
        }

        return true;
    }

    /** Whether an `alias` line at `at`, its impl applying or not as `applies` says, has a typedef `matches` takes. */
    bool aliased(const Place &at, bool applies, const auto &matches) const {
        auto [from, to] = _index.aliases.equal_range(at);

        return std::any_of(from, to, [&](const auto &alias) {
            return alias.second.applies == applies && matches(alias.second);
        });
    }

    /** A declaration's lines (span_of), its first to its signature's last. */
    Span span_of(const Place &place) {
        auto found = _index.spans.find(place);

        return found != _index.spans.end() ? found->second : Span{place.line, place.line, place.line};
    }

    /** The doc comment of the declaration at `place`, a C one's that `use` names there (c_doc_keys); null for none. */
    const TextRange *doc_of(const Place &place, const Record *use = nullptr) {
        bool c = use != nullptr && _index.cdecls.contains(place);

        for (const std::string &key : c ? c_doc_keys(*use) : std::vector<std::string>{""}) {
            if (auto doc = _index.docs.find({place, key}); doc != _index.docs.end()) {
                return &doc->second;
            }
        }

        return nullptr;
    }

    /**
     * A declaration, a C one that `use` names, as one line: its lines from its first to its signature's last, the last cut where a doc comment
     * on it starts (a `doc` line), each trimmed, joined by spaces, without a `{` at the end; a declaration without a
     * `span` line, its name's line.
     */
    std::string declaration(const Place &place, const Record *use = nullptr) {
        Span span = span_of(place);
        const TextRange *doc = doc_of(place, use);
        bool trailing = doc != nullptr && doc->line == span.signature;
        uint32_t cut = trailing ? doc->col - 1 : UINT32_MAX;  // the byte where the doc comment starts
        std::string text;

        for (uint32_t n = span.first; n <= span.signature; n++) {
            std::string_view code = trimmed(line(place.file, n).substr(0, n == span.signature ? cut : UINT32_MAX));
            text += std::string(!text.empty() && !code.empty() ? " " : "") + std::string(code);
        }

        return std::string(text.ends_with('{') ? trimmed(std::string_view(text).substr(0, text.size() - 1)) : text);
    }

    /** How a line starts that names a declaration: the place, the index's kind and the qualified name. */
    std::string heading(const Place &at, const Record &r) {
        return (format(at) + ": ").append(r.kind) + ' ' + qualified(r);
    }

    /** A declaration line: its heading and the declaration. */
    std::string declaration_line(const Record &r) {
        return heading(r.at, r) + ": " + declaration(r.at, r.use);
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
     * The declarations a subject names (docs/build/queries.md): the target of the record at a place, else every first
     * declaration's `top` record, trait function and field of that name whose scope path ends in the qualifier, and
     * for a name alone, the C declarations of that name that records use, a file's own macros included; a subject's
     * instance with each module path written in full or left out (respelled).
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

        std::string named_as = subject;  // its instance with every module path (respelled)

        if (!respelled(named_as)) {
            return false;
        }

        // A function is named by its first declaration, which its later ones target.
        for (const Record &r : _index.records) {
            bool declaration = (r.role == "top" && r.target == r.at) ||
                               (r.role == "decl" && (r.kind == "method" || r.kind == "property"));

            if (declaration && named_as.ends_with(name(r)) && named(r, named_as)) {
                found.push_back(r);
            }
        }

        // A bare name also names the C declarations the records use by that name, those one place declares, as a
        // macro call can, apart by their name spaces (c_doc_keys).
        // A call of a macro that designates a function uses both (called).
        std::set<std::pair<Place, std::string>> c_declarations;

        for (const Record &each : _index.records) {
            for (const Record *r : {&each, &called(each)}) {
                bool bare =
                    r->role == "use" && _index.cdecls.contains(r->target) && subject.find("::") == std::string::npos;

                if (bare && name(*r) == subject && c_declarations.insert({r->target, c_doc_keys(*r)[0]}).second) {
                    found.push_back(record(r->target, *r));
                }
            }
        }

        if (found.empty()) {
            error_general("no declaration named '" + subject + "' (a local is found by its place, FILE:LINE:COL)");
        }

        return !found.empty();
    }

    /**
     * The declarations whose uses answer for subjects: each place, with the key in C's name spaces of a C declaration
     * found by a use (c_doc_keys), as one macro call's place declares several, else empty for every use of the place.
     */
    using Targets = std::set<std::pair<Place, std::string>>;

    /** Add a subject's places to `keys`, with its key (Targets). */
    void add_targets(Targets &keys, const Record &subject, const std::set<Place> &places) {
        std::string key = subject.use != nullptr ? c_doc_keys(*subject.use)[0] : "";

        for (const Place &place : places) {
            keys.insert({place, key});
        }
    }

    /** Whether a use `r` names one of the declarations of `keys` (Targets). */
    bool targets(const Targets &keys, const Record &r) {
        bool c = _index.cdecls.contains(r.target);

        return keys.contains({r.target, ""}) || (c && keys.contains({r.target, c_doc_keys(r)[0]}));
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
     * `show`: per subject its declaration line, then its doc comment and its lines, at most MAX_SHOW_LINES; for a
     * function, those of its definition; for a function of a trait impl, then the trait function's doc comment; for a
     * C declaration, then the comment of the doc statement that documents the name its use spells (spec 2.8).
     */
    void show(const std::vector<Record> &subjects) {
        for (const Record &s : subjects) {
            const Block *body = function_block(s.at);
            Place at = body != nullptr ? body->from : s.at;
            uint32_t last = body != nullptr ? body->to.line : span_of(at).last;
            const TextRange *doc = doc_of(at, s.use);  // its doc comment's first line, when it stands above it
            uint32_t first = std::min(span_of(at).first, doc != nullptr ? doc->line : UINT32_MAX);
            uint32_t shown = std::min(last, first + MAX_SHOW_LINES - 1);
            _out << declaration_line(s) << '\n';

            for (uint32_t n = first; n <= shown; n++) {
                _out << std::setw(5) << n << " | " << line(at.file, n) << '\n';
            }

            if (shown < last) {
                _out << "      | … (to line " << last << ")\n";
            }

            trait_doc(s.at);
            c_docs(at, s.use);
        }
    }

    /**
     * The keys a `cdoc` line may give what a use names (spec 2.8), its name in its name space of C (C23 6.2.3), as
     * hover looks it up (cdocOf in editors/vscode/index.js): a member after its struct's or union's name, its
     * container, a tag after its keyword, any other name as it is.
     */
    std::vector<std::string> c_doc_keys(const Record &use) {
        std::string n(name(use));

        if (use.kind == "property") {
            return {std::string(use.container) + '.' + n};
        }

        return use.kind == "struct" ? std::vector<std::string>{"struct " + n, "union " + n}
                                    : std::vector<std::string>{use.kind == "enum" ? "enum " + n : n};
    }

    /**
     * For a C declaration found by a use, the comment of the doc statement that documents what the use names (spec
     * 2.8): `Documented for `name`, … (place):` with each key it documents at the declaration's place, then its lines.
     */
    void c_docs(const Place &c_declaration, const Record *use) {
        std::vector<std::string> keys = use != nullptr ? c_doc_keys(*use) : std::vector<std::string>{};

        for (const auto &[key, text] : _index.cdocs) {
            if (key.first != c_declaration || std::ranges::find(keys, key.second) == keys.end()) {
                continue;
            }

            std::string names;

            for (const auto &[other, same] : _index.cdocs) {
                if (other.first == c_declaration && same.first == text.first && same.second.line == text.second.line) {
                    names.append(names.empty() ? "`" : ", `").append(other.second) += '`';
                }
            }

            _out << "Documented for " << names << " (" << text.first << ':' << text.second.line << "):\n";

            for (uint32_t n = text.second.line; n <= text.second.end_line; n++) {
                _out << std::setw(5) << n << " | " << line(text.first, n) << '\n';
            }
        }
    }

    /** For a function of a trait impl, `From `Trait::name` (place):` and the trait function's doc comment's lines. */
    void trait_doc(const Place &impl_function) {
        auto link = _index.implements.find(impl_function);
        const TextRange *doc = link != _index.implements.end() ? doc_of(link->second) : nullptr;

        if (doc == nullptr) {
            return;
        }

        _out << "From `" << qualified(record(link->second)) << "` (" << format(link->second) << "):\n";

        for (uint32_t n = doc->line; n <= doc->end_line; n++) {
            _out << std::setw(5) << n << " | " << line(link->second.file, n) << '\n';
        }
    }

    /**
     * `refs`: every use of the subjects' groups, with the function it is in, then each call made where no name is
     * written, which says so before the line (MADE).
     */
    void refs(const std::vector<Record> &subjects) {
        Targets keys;
        bool answered = false;

        for (const Record &s : subjects) {
            add_targets(keys, s, group(s.at));
        }

        for (const Record *r : with_made()) {
            if (r->role != "use" || !targets(keys, *r)) {
                continue;
            }

            const Block *block = function_at(r->at);
            std::string in = block != nullptr ? "in " + qualified(record(block->from)) + ": " : "";
            std::string made = r->access == "made" ? "called " + std::string(MADE) + ": " : "";
            _out << format(r->at) << ": " << in << made << trimmed(line(r->at.file, r->at.line)) << '\n';
            answered = true;
        }

        none_unless(answered);
    }

    /**
     * `callers`: each function using a subject as a function, in the order of its first such use, with the lines of its
     * calls, of the calls through the subject's trait from an impl function's, and, for what can be called, a function,
     * a method or a pointer to a function (a `callable` line), of its address taken, of a macro call's arguments that
     * name it and of a pointer's value read, a use of a macro that designates it as its own (called); such uses outside
     * every function body under their file; a call made where no name is written counts as a call, on a line of its
     * own after the spelled uses.
     */
    void callers(const std::vector<Record> &subjects) {
        Targets keys;
        std::set<Place> traits;  // the trait functions whose calls may call an impl function among the subjects
        using Use = std::tuple<Place, std::string, std::string>;  // the caller, the access, the trait called through
        std::vector<Use> order;
        std::map<Use, std::vector<uint32_t>> lines;

        for (const Record &s : subjects) {
            add_targets(keys, s, call_keys(s.at));
            auto link = _index.implements.find(s.at);

            if (link != _index.implements.end()) {
                traits.insert(link->second);
            }
        }

        for (const Record *each : with_made()) {
            // A call of any kind, a macro's also of the function it designates; another use of a value only of what
            // can be called, by its type, as a read of a pointer passes on what it points to, while a function's is
            // its address (docs/build/editor-index.md, The editor index).
            const Record &r = targets(keys, *each) ? *each : called(*each);
            bool callable = is_function(r) || _index.callable.contains(r.target);
            bool passed = r.access == "address" || r.access == "macro" || r.access == "read";
            bool as_function = is_call(r) || (callable && passed);

            if (r.role != "use" || !as_function || !targets(keys, r)) {
                continue;
            }

            const Block *block = function_at(r.at);
            bool through = is_call(r) && traits.contains(r.target);
            Use use{block != nullptr ? block->from : Place{r.at.file, 0, 0}, through ? "call" : r.access,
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
        std::string head = caller.line != 0 ? heading(caller, r) : std::string(caller.file) + ": file scope";

        if (!trait.empty()) {
            return head + ": calls through trait '" + trait + "' on " + line_list(lines) + ", which may call another impl";
        }

        return head + ": " + use_text(access, lines);
    }

    /**
     * `callees`: per subject its declaration line, then a line per callee and use its body makes, in the order of their
     * first use: a function or method it calls, each once, a use of a macro that designates it as its own (called); a
     * pointer and any other macro it calls, with the lines of those calls and what the answer cannot follow; and what
     * can be called, a function, a method or a value of a `callable` line, whose address it takes, that it passes to a
     * macro or whose value it reads, as `callers` says; and after them each call made where no name is written.
     */
    void callees(const std::vector<Record> &subjects) {
        for (const Record &s : subjects) {
            const Block *body = function_block(s.at);
            using Use = std::pair<Place, std::string>;  // the callee, the access
            std::vector<Use> order;
            std::map<Use, std::pair<Record, std::vector<uint32_t>>> uses;  // its record and the lines
            _out << declaration_line(s) << '\n';

            for (const Record *each : with_made()) {
                const Record &r = called(*each);  // a macro's use, of the function it designates
                bool inside = body != nullptr && body->from <= r.at && r.at <= body->to;
                bool callable = is_function(r) || _index.callable.contains(r.target);
                bool passed = r.access == "address" || r.access == "macro" || r.access == "read";

                if (!inside || r.target.file.empty() || (!is_call(r) && !(callable && passed))) {
                    continue;
                }

                Use use{r.target, r.access};
                auto [found, added] = uses.try_emplace(use, record(r.target, r), std::vector<uint32_t>{});
                order.insert(order.end(), added ? 1 : 0, use);

                if (std::ranges::find(found->second.second, r.at.line) == found->second.second.end()) {
                    found->second.second.push_back(r.at.line);
                }
            }

            for (const Use &use : order) {
                const auto &[t, lines] = uses.at(use);
                std::string head = heading(t.at, t) + ": ";
                // A macro whose value can be called, as glibc's `sa_handler`, is called through, as a pointer is.
                bool expanded = t.kind == "macro" && !_index.callable.contains(use.first);
                std::string unfollowed = expanded ? "the calls in its expansion are not followed"
                                                  : "the functions it points to are not followed";
                std::string through =
                    (expanded ? "calls on " : "calls through it on ") + line_list(lines) + ": " + unfollowed;
                _out << "  "
                     << (use.second != "call" ? head + use_text(use.second, lines)
                         : is_function(t)     ? declaration_line(t)
                                              : head + through)
                     << '\n';
            }

            if (order.empty()) {
                _out << "  (none)\n";
            }
        }
    }

    /**
     * `impls`: the heads of the impls of a trait or on a type, a typedef's through its `alias` lines however their
     * heads name the type, else the impl functions defining a trait's function.
     */
    void impls(const std::vector<Record> &subjects) {
        std::set<Place> keys;
        bool heads = false;
        bool functions = false;

        for (const Record &s : subjects) {
            keys.insert(s.at);
        }

        // Both are sorted by their first place, the head or the impl function.
        for (const auto &[head, trait] : _index.impls) {
            auto listed = [&](const Alias &alias) { return keys.contains(alias.place); };
            bool own = keys.contains(trait) || keys.contains(record(head).target) || aliased(head, true, listed);

            if (own || aliased(head, false, listed)) {
                _out << format(head) << ": " << declaration(head)
                     << (own ? "" : " (does not apply to the type, spec 8.6, 8.7)")
                     << '\n';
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

bool query_reads(std::string_view kind) {
    return FIELDS.contains(kind);
}

bool answer_query(const Query &query, const std::vector<std::string_view> &indexes, std::ostream &out) {
    return Querier(read_indexes(indexes), query.base_dir, out).answer(query);
}

} // namespace cove
