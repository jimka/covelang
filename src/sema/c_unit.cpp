// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_reader.h"

#include <algorithm>
#include <iterator>
#include <ranges>

#include "support/diag.h"

namespace cove {

namespace {

/** Lines headers_source writes per header, `#line` and `#include`; note_inclusions maps a line back to its header. */
constexpr size_t LINES_PER_HEADER = 2;

/** The lines `map` gives `file`, or none. */
const std::vector<size_t> &lines_in(const FileLines &map, CXFile file) {
    static const std::vector<size_t> NONE;
    auto found = map.find(file);

    return found != map.end() ? found->second : NONE;
}

/** `clang_getInclusions`' callback: add each entry into a file but the in-memory file's to the vector `entries`. */
void visit_entry(CXFile file, CXSourceLocation *stack, unsigned depth, CXClientData entries) {
    if (depth > 0) {
        Inclusion entry{file};
        clang_getFileLocation(stack[0], &entry.from, &entry.line, nullptr, nullptr);
        clang_getFileLocation(stack[depth - 1], nullptr, &entry.own_line, nullptr, nullptr);
        static_cast<std::vector<Inclusion> *>(entries)->push_back(entry);
    }
}

/**
 * True for a file that strict visibility counts as part of the header `header` that reaches it (spec 2.4): one in a
 * `bits` directory or with a name starting with `_`, as C libraries name their internal headers, or one with the
 * header's own name, which a wrapper header such as clang's `stdint.h` reaches with `#include_next`.
 */
bool is_private(CXFile file, const std::string &header) {
    std::string path = "/" + take(clang_getFileName(file));  // the leading `/` lets a relative `bits/x.h` match

    return path.find("/bits/") != std::string::npos || path[path.rfind('/') + 1] == '_' ||
           path.ends_with("/" + header);
}

/**
 * Give each file of the parse, in `out`, and each entry of `graph`, in `entry_lines` if given, the lines of `lines`
 * whose header reaches it through the includes `follows` accepts, `follows(file, header)`. Every `#include` counts,
 * also one a guard skips, so the order of the lines does not matter (spec 2.4).
 */
template <typename Follows>
void attribute_files(const IncludeGraph &graph, const std::vector<CHeaderLine> &lines, Follows follows, FileLines &out,
                     std::vector<std::vector<size_t>> *entry_lines = nullptr) {
    const std::vector<size_t> &headers = graph.includes.front();  // the in-memory file's: one header per line, in order
    std::vector<std::vector<size_t>> unused;
    std::vector<std::vector<size_t>> &by_entry = entry_lines != nullptr ? *entry_lines : unused;
    by_entry.assign(graph.files.size(), {});

    for (size_t line = 0; line < lines.size() && line < headers.size(); ++line) {
        std::vector<bool> walked(graph.files.size());
        std::vector<size_t> pending{headers[line]};

        while (!pending.empty()) {
            size_t entry = pending.back();
            pending.pop_back();

            if (walked[entry]) {
                continue;
            }

            walked[entry] = true;
            by_entry[entry].push_back(line);
            std::vector<size_t> &reaching = out[graph.files[entry]];

            // Lines are walked in order, so a file this line already reached has it last.
            if (reaching.empty() || reaching.back() != line) {
                reaching.push_back(line);
            }

            for (size_t included : graph.includes[entry]) {
                if (follows(graph.files[included], lines[line].import->header)) {
                    pending.push_back(included);
                }
            }
        }
    }
}

/**
 * Each name and tag that `parent`'s children declare, at any depth of a tag, by its key, with its cursor and whether it
 * is complete, a tag or typedef only where its type has a size by the end of the parse, to `found`.
 */
template <typename Found> void declared_keys(CXCursor parent, Found found) {
    for (CXCursor child : children_of(parent)) {
        CXCursorKind kind = clang_getCursorKind(child);
        bool tag = kind == CXCursor_StructDecl || kind == CXCursor_UnionDecl || kind == CXCursor_EnumDecl;
        CXType type = clang_getCursorType(child);
        bool sized = clang_Type_getSizeOf(type) != CXTypeLayoutError_Incomplete ||
                     clang_getCanonicalType(type).kind == CXType_Void;  // void never completes, in any reading

        if (tag) {
            declared_keys(child, found);
        }

        if (tag || kind == CXCursor_TypedefDecl || kind == CXCursor_FunctionDecl || kind == CXCursor_VarDecl ||
            kind == CXCursor_EnumConstantDecl) {
            found(reference_key(child), child, (!tag && kind != CXCursor_TypedefDecl) || sized);
        }
    }
}

} // namespace

std::vector<Inclusion> entries_of(CXTranslationUnit unit) {
    std::vector<Inclusion> entries;
    clang_getInclusions(unit, visit_entry, &entries);

    return entries;
}

/** Note for each file of `entries`, a parse's, the header line that first brought it in, or a `-include` flag. */
void UnitReader::note_inclusions(const std::vector<Inclusion> &entries) {
    for (const Inclusion &entry : entries) {
        // A file a `-include` flag brings, whose `#include` is no header line, belongs with the command line's macros.
        unsigned before = _run._command_lines;
        bool header = entry.own_line > before && entry.own_line - before <= _headers * LINES_PER_HEADER;
        size_t line = header ? (entry.own_line - before) / LINES_PER_HEADER - 1 : _headers + COMMAND_LINE;
        _lines_of.try_emplace(entry.file, std::vector<size_t>{line});
    }
}

/**
 * Give each file of the C file being read a part with an empty draft, and clang's own typedefs the last one. The `-D`
 * and `-include` flags' files are COMMAND_LINE's; `visible` has the lines that make each other file visible.
 */
void UnitReader::make_parts(const IncludeGraph &includes, const FileLines &visible) {
    for (CXFile file : includes.files) {
        if (_names_of.contains(file)) {
            continue;  // entered again
        }

        auto brought = _lines_of.find(file);
        size_t first = brought != _lines_of.end() ? brought->second.front() : _headers + COMMAND_LINE;
        CPart part{{}, {static_cast<uint32_t>(first)}};

        for (size_t line : first < _headers ? lines_in(_reaching_lines_of, file) : std::vector{first}) {
            bool hidden = first < _headers && !std::ranges::binary_search(lines_in(visible, file), line);
            part.reach.push_back({static_cast<uint32_t>(line), hidden});
        }

        _names_of[file] = &add_draft(std::move(part));
    }

    CReach clang{static_cast<uint32_t>(_headers + CLANG_OWN)};
    add_draft({{clang}, clang});
}

/** Add `part` to the C file being read as its last, with an empty draft for its names. */
CDeclarations &UnitReader::add_draft(CPart part) {
    part.names = &_drafts.emplace_back();
    _out->parts.push_back(std::move(part));

    return _drafts.back();
}

/**
 * The `entries` of the parse and the `#include` directives and macro expansions of its top level that each holds, both
 * in the order the preprocessor met them: a directive opens the next entry when it names that entry's file from its
 * place, and is otherwise one a guard skipped; a directive or an expansion belongs to its file's first entry when it
 * lies there, else to the latest entry of its file, so a guarded header that re-enters itself while open keeps the
 * #include lines after that.
 * Each file is named as the unit's locations name it (_lines_of): an include directive names its file by the include's
 * spelling, a file `--unsaved` gives by the path read in its place (unsaved_c_files), one file, which the unit's
 * locations name as the latter.
 */
IncludeGraph UnitReader::include_graph(const std::vector<Inclusion> &entries) const {
    using FileId = std::array<unsigned long long, 3>;
    std::map<FileId, CXFile> by_id;  // each file of the unit as its locations name it
    auto id_of = [](CXFile file) {
        CXFileUniqueID id{};
        clang_getFileUniqueID(file, &id);

        return std::to_array(id.data);
    };

    for (const auto &[file, first] : _lines_of) {
        by_id.emplace(id_of(file), file);
    }

    IncludeGraph graph{{_own_file}, {{}}, {}, {}};
    std::unordered_map<CXFile, size_t> latest{{_own_file, 0}};  // each file: its latest entry
    std::unordered_map<CXFile, size_t> first{{_own_file, 0}};    // each file: its first entry
    size_t next = 0;                                             // the next entry a directive opens

    for (CXCursor directive : _tops) {
        bool expansion = clang_getCursorKind(directive) == CXCursor_MacroExpansion;

        if (!expansion && clang_getCursorKind(directive) != CXCursor_InclusionDirective) {
            continue;
        }

        CXSourceLocation place = clang_getCursorLocation(directive);
        CXFile from = nullptr;
        unsigned line = 0;
        unsigned column = 0;
        clang_getExpansionLocation(place, &from, &line, &column, nullptr);
        auto in = latest.find(from);
        std::optional<size_t> owner = in != latest.end() ? std::optional{in->second} : std::nullopt;

        // libclang gives a file's line and column in the file's first entry, so the two are equal only there.
        if (owner && *owner != first.at(from) &&
            clang_equalLocations(place, clang_getLocation(clang_Cursor_getTranslationUnit(directive), from, line,
                                                          column)) != 0) {
            owner = first.at(from);
        }

        if (expansion) {
            graph.expansions.emplace_back(directive, owner.value_or(0));
            continue;
        }

        CXFile named = clang_getIncludedFile(directive);
        auto found = by_id.find(id_of(named));
        CXFile file = found != by_id.end() ? found->second : named;
        bool opens = next < entries.size() && entries[next].file == file && entries[next].from == from &&
                     entries[next].line == line;
        auto [known, is_new] = first.try_emplace(file, graph.files.size());
        size_t to = opens || is_new ? graph.files.size() : known->second;

        if (to == graph.files.size()) {
            graph.files.push_back(file);
            graph.includes.emplace_back();
            graph.opened[file].emplace_back(place, to);
        }

        if (owner) {
            graph.includes[*owner].push_back(to);
        }

        if (opens) {
            latest[file] = to;
            ++next;
        }
    }

    return graph;
}

/**
 * The entry `declaration` lies in, as include_graph places a directive: its file's only entry; else its file's first
 * where its place is the one libclang gives its line and column there; else the last entry of its file whose directive
 * comes before it (clang_isBeforeInTranslationUnit over `opened`); 0, the in-memory file's, for a file no directive
 * opened.
 */
size_t IncludeGraph::entry_of(CXCursor declaration) const {
    CXSourceLocation place = clang_getCursorLocation(declaration);
    CXFile file = nullptr;
    unsigned line = 0;
    unsigned column = 0;
    clang_getExpansionLocation(place, &file, &line, &column, nullptr);
    auto found = opened.find(file);

    if (found == opened.end()) {
        return 0;
    }

    const std::vector<std::pair<CXSourceLocation, size_t>> &entries = found->second;
    CXTranslationUnit unit = clang_Cursor_getTranslationUnit(declaration);

    if (entries.size() == 1 || clang_equalLocations(place, clang_getLocation(unit, file, line, column)) != 0) {
        return entries.front().second;
    }

    auto after = std::ranges::partition_point(
        entries, [&](const auto &entry) { return clang_isBeforeInTranslationUnit(entry.first, place) != 0; });

    return after != entries.begin() ? std::prev(after)->second : entries.front().second;
}

/**
 * Note what `unit`, parsed with the preprocessing record into the top level `tops` and the `entries` into files, read:
 * each file it includes (note_contents), and each name an `#include` asks for as a lookup of its including file, from
 * that file's directory. The in-memory file's header lines differ per C file, so looks_of gives them; a `-include`
 * flag's file is included from no file, and clang searches the current directory first for it.
 *
 * @returns the names of the files it includes.
 */
std::set<std::string> HeaderReader::note_unit(CXTranslationUnit unit, const std::vector<CXCursor> &tops,
                                              const std::vector<Inclusion> &entries) {
    std::set<std::string> names;

    for (const Inclusion &entry : entries) {
        note_contents(unit, entry.file);
        names.insert(take(clang_getFileName(entry.file)));
    }

    for (CXCursor directive : of_kind(tops, CXCursor_InclusionDirective)) {
        CXFile from = file_of(directive);
        std::string includer = from == nullptr ? "" : take(clang_getFileName(from));

        if (includer != _path) {
            _looks[includer].emplace(from == nullptr ? "." : directory_of(includer),
                                     take(clang_getCursorSpelling(directive)));
        }
    }

    return names;
}

/**
 * Fill Context::relies, from the parse's top level and its macros' `definitions`, for the header lines of `lines`
 * whose module is in the source root: the other lines whose files the files its headers reach rely on. A line's reach
 * is every file its headers include, at any depth, every `#include` counting, also one an include guard skips
 * (_reaching_lines_of). A declaration that an entry the line reaches holds references (IncludeGraph::entry_of), or a
 * macro an entry of `includes` the line reaches expands (`entry_lines`), `#if` and `#ifdef` included, and each macro
 * that macro reaches through CName::uses, whose file lies outside the reach is relied on through the line that first
 * brought its file (_lines_of), since removing that line's import drops it from the C file.
 *
 * @returns every header line, of any module, whose reach tests a macro of a file outside it in a conditional
 * (on_conditional_line), which may have skipped what its header declares alone (read_alone), with what it relies on
 * that the alone reading may make unneeded, for a line of a source-root module: those tests, and its references of
 * declarations outside its reach, by key.
 */
GuardedLines UnitReader::read_reliance(const std::vector<MacroDefinition> &definitions, const IncludeGraph &includes,
                                       const std::vector<std::vector<size_t>> &entry_lines,
                                       const std::vector<CHeaderLine> &lines) {
    auto judged = [&](size_t l) { return lines[l].module->in_source_root; };
    GuardedLines guarded;

    MacrosByName by_name;
    std::map<std::pair<CXFile, unsigned>, const MacroDefinition *> by_place;
    std::unordered_map<const MacroDefinition *, std::vector<CXFile>> reached;  // macro_files of each expanded
    FileTexts texts;
    auto place_in = [](CXCursor cursor) {  // its file and offset
        std::pair<CXFile, unsigned> place;
        clang_getFileLocation(clang_getCursorLocation(cursor), &place.first, nullptr, nullptr, &place.second);

        return place;
    };

    for (const MacroDefinition &definition : definitions) {
        by_name[definition.name].push_back(&definition);
        by_place[place_in(definition.cursor)] = &definition;
    }

    // What the lines `reaching` reach relies on `files`: each file outside a line's reach marks the line that brought
    // it, for a judged line. A test, `key` empty, or for a guarded line a reference with a key, waits in `guarded` for
    // the alone reading (rely_where_needed); a null `key` never waits.
    auto rely = [&](const std::vector<size_t> &reaching, const std::vector<CXFile> &files, const std::string *key) {
        for (size_t l : reaching) {
            for (CXFile file : files) {
                auto brought = _lines_of.find(file);
                size_t k = brought != _lines_of.end() ? brought->second.front() : lines.size();
                bool outside = std::ranges::count(lines_in(_reaching_lines_of, file), l) == 0 && k < lines.size() &&
                               k != l;
                bool waits = key != nullptr && (key->empty() || guarded.contains(l));
                auto *wait = outside && waits ? &guarded[l] : nullptr;

                if (outside && judged(l) && wait != nullptr) {
                    wait->emplace_back(static_cast<uint32_t>(k), *key);
                } else if (outside && judged(l) && std::ranges::count(_out->relies[l], k) == 0) {
                    _out->relies[l].push_back(static_cast<uint32_t>(k));
                }
            }
        }
    };
    const std::string test;  // a conditional's test waits for every name its line's entries hold

    // An expansion counts for the lines that reach its entry, as a header entered once per `#include`, as `stddef.h`,
    // expands another line's `__need_` macros only in the entry that line's header opened.
    for (const auto &[expansion, entry] : includes.expansions) {
        auto definition = by_place.find(place_in(clang_getCursorReferenced(expansion)));

        if (definition == by_place.end()) {
            continue;  // a built-in or predefined macro, which no line brings
        }

        auto [files, is_new] = reached.try_emplace(definition->second);
        files->second = is_new ? macro_files(*definition->second, by_name) : files->second;
        rely(entry_lines[entry], files->second, on_conditional_line(expansion, texts) ? &test : nullptr);
    }

    for (CXCursor top : _tops) {
        if (clang_isPreprocessing(clang_getCursorKind(top)) != 0) {
            continue;
        }

        const std::vector<size_t> &reaching = entry_lines.at(includes.entry_of(top));

        if (std::ranges::any_of(reaching, judged)) {
            visit_references(top, [&](CXCursor reference) {
                CXCursor declaration = clang_getCursorReferenced(reference);
                std::string key = reference_key(declaration);
                rely(reaching, {file_of(declaration)}, key.empty() ? nullptr : &key);
            });
        }
    }

    for (std::vector<uint32_t> &relied : _out->relies) {
        std::ranges::sort(relied);
    }

    return guarded;
}

/**
 * Add to `line`'s Context::relies each line of `waiting` that its header needs: every one where the header does not
 * compile alone (`alone`); else a reference where the header does not declare its key alone, complete for a tag or
 * typedef, and a test where it does not declare every name and tag, `__` names apart, that the C file gives the line,
 * complete for a tag the C file defines. A test that skipped only what the header declares alone, and a reference of
 * a declaration the header has alone, take nothing from it when that line goes (spec 2.4).
 */
void UnitReader::rely_where_needed(size_t line, const AloneRead &alone,
                                   const std::vector<std::pair<uint32_t, std::string>> &waiting) {
    auto reached = [&](const CPart &part) { return std::ranges::count(part.reach, line, &CReach::line) != 0; };
    bool lacking = std::ranges::any_of(_out->parts | std::views::filter(reached), [&](const CPart &part) {
        auto has = [&](const std::string &key) {
            return !key.starts_with("__") && std::ranges::count(part.reach_of(key), line, &CReach::line) != 0;
        };
        auto lacks = [&](const auto &declared) {
            return std::ranges::any_of(declared | std::views::keys,
                                       [&](const std::string &key) { return has(key) && !alone.names.has(key); });
        };

        return lacks(part.names->typedefs) || lacks(part.names->values) || lacks(part.names->macros) ||
               lacks(part.names->tags) || std::ranges::any_of(part.names->tags, [&](const auto &tag) {
                   return has(tag.first) && !tag.second.tag->c_declared_only && !alone.complete.contains(tag.first);
               });
    });

    std::vector<uint32_t> &relies = _out->relies.at(line);

    for (const auto &[relied, key] : waiting) {
        bool needed = !alone.error.empty() || (key.empty() ? lacking : !alone.complete.contains(key));

        if (needed && std::ranges::count(relies, relied) == 0) {
            relies.push_back(relied);
        }
    }

    std::ranges::sort(relies);
}

bool report_header_errors(CXTranslationUnit unit, std::vector<CXSourceLocation> *too_large,
                          std::string *first) {
    bool ok = true;
    int errors_before = error_count();  // each error it reports stops the reading

    for (unsigned i = 0; i < clang_getNumDiagnostics(unit); ++i) {
        CXDiagnostic diagnostic = clang_getDiagnostic(unit, i);
        CXSourceLocation location = clang_getDiagnosticLocation(diagnostic);
        CXString file;
        unsigned line = 0;
        unsigned column = 0;

        clang_getPresumedLocation(location, &file, &line, &column);
        std::string path = take(file);
        std::string option = take(clang_getDiagnosticOption(diagnostic, nullptr));
        // A warning in a system header, an error by default too, is one the build hides (`-Wsystem-headers`, parse).
        bool hidden = !option.empty() && clang_Location_isInSystemHeader(location) != 0;

        if (clang_getDiagnosticSeverity(diagnostic) >= CXDiagnostic_Error && !path.empty() && !hidden) {
            std::string message = take(clang_getDiagnosticSpelling(diagnostic));

            if (first == nullptr) {
                error(path, line, column, message);
            } else if (ok) {
                *first = path.substr(path.rfind('/') + 1) + ":" + std::to_string(line) + ": " + message;
            }

            ok = false;
        } else if (too_large != nullptr && option == "-Wenum-too-large") {
            too_large->push_back(location);
        }

        clang_disposeDiagnostic(diagnostic);
    }

    stop_since(errors_before);

    return ok;
}

/**
 * Give header line `line` of the C file being read, as a part, what its header has read alone and the line lacks,
 * with `strict` visibility through private files only: a declaration as another line has it; a macro with the tokens of
 * the one C reads as that one; else, where C reads something under the name, what the header has alone, in `replaced`.
 * When its header does not compile alone, libclang's error (Context::unreadable). Its hidden names stay those of the
 * files it reaches, for the warning that it includes a name's file but does not make it visible.
 */
void UnitReader::give_alone_names(size_t line, const AloneRead &alone, bool strict) {
    CReach to{static_cast<uint32_t>(line)};
    CDeclarations given;
    _out->unreadable.at(line) = alone.error;
    _out->files.insert(alone.files.begin(), alone.files.end());

    auto give = [&](auto CDeclarations::*kind, auto CHolder::*record, bool macros) {
        for (const auto &[key, had] : alone.names.*kind) {
            bool visible = !strict || alone.through_private.contains(key);
            std::vector<CHolder> held = visible ? _out->holders(key) : std::vector<CHolder>();

            if (!visible || std::ranges::count(held, to, &CHolder::at) != 0) {
                continue;
            }

            auto read = _tokens.find(key);
            bool other = macros && (read == _tokens.end() ||
                                    (!read->second.empty() && read->second != alone.tokens.at(key)));
            std::ranges::stable_partition(held, [](const CHolder &holder) { return !holder.at.hidden; });
            auto from = std::ranges::find_if(held, [&](const CHolder &holder) { return holder.*record != nullptr; });

            if (from != held.end() && !other) {
                (given.*kind).emplace(key, *((*from).*record));
            } else if constexpr (!std::is_same_v<decltype(kind), decltype(&CDeclarations::tags)>) {
                if (!held.empty() && !given.macros.contains(key)) {
                    given.replaced.emplace(key, had);
                }
            }
        }
    };

    give(&CDeclarations::tags, &CHolder::tag, false);
    give(&CDeclarations::macros, &CHolder::macro, true);
    give(&CDeclarations::typedefs, &CHolder::type, false);
    give(&CDeclarations::values, &CHolder::value, false);
    add_draft({{to}, to}) = std::move(given);
    _out->index(_out->parts.size() - 1);
}

std::string defined_probes(CXTranslationUnit unit, CXFile own) {
    std::set<std::string> names;

    for (CXCursor macro : of_kind(top_level(unit), CXCursor_MacroDefinition)) {
        std::string name = take(clang_getCursorSpelling(macro));
        CXFile in = file_of(macro);

        if (in != nullptr && in != own && !name.starts_with("__")) {
            names.insert(name);
        }
    }

    std::string lines;

    for (const std::string &name : names) {
        lines += "#ifdef " + name + "\n#endif\n";
    }

    return lines;
}

/**
 * Fill `out` from the parse, of `line`'s header alone with read_alone's `#ifdef` lines after it: its keys and the files
 * it read.
 */
void UnitReader::read_alone_keys(const CHeaderLine &line, AloneRead &out) {
    _headers = 1;
    std::vector<Inclusion> entries = entries_of(_unit);
    note_inclusions(entries);
    IncludeGraph includes = include_graph(entries);
    FileTexts texts;
    FileLines visible;  // the files the header reaches through private files
    attribute_files(includes, {line}, is_private, visible);
    auto add = [&](const std::string &key, CXCursor cursor, bool complete) {
        auto brought = _lines_of.find(file_of(cursor));

        if (key.empty() || key.starts_with("__") || brought == _lines_of.end() || brought->second.front() != 0) {
            return;
        }

        CXCursorKind kind = clang_getCursorKind(cursor);

        if (is_tag_key(key)) {
            out.names.tags.try_emplace(key);
        } else if (kind == CXCursor_MacroDefinition) {
            MacroShape shape = macro_shape(cursor, texts);
            out.tokens[key] = shape.tokens;
            record(cursor, kind, key, out.names, nullptr, &shape);
        } else {
            bool type = kind == CXCursor_TypedefDecl;
            (type ? out.names.typedefs : out.names.values)[key] = {
                .type = _types.unknown(), .kind = type ? CKind::Typedef : CKind::Variable, .file = place_of(cursor).file};
        }

        if (visible.contains(brought->first)) {
            out.through_private.insert(key);
        }

        if (complete) {
            out.complete.insert(key);
        }
    };

    declared_keys(clang_getTranslationUnitCursor(_unit), add);

    // An `#ifdef` of a defined macro references the definition in effect.
    for (CXCursor probe : of_kind(_tops, CXCursor_MacroExpansion)) {
        if (file_of(probe) == _own_file) {
            add(take(clang_getCursorSpelling(probe)), clang_getCursorReferenced(probe), true);
        }
    }

    _run.note_unit(_unit, _tops, entries);
    out.asserts = _asserts;

    for (const auto &[read, first] : _lines_of) {
        out.files.push_back(take(clang_getFileName(read)));
    }
}

/**
 * Read the parse of a module's C file, `lines`, whose text is `source`: each declaration into the part of `out` of its
 * file, with strict visibility if `strict`, each macro as the headers leave it (read_macros), and each tag into
 * `record`; false after reporting libclang's errors.
 */
bool UnitReader::read_headers(const std::vector<CHeaderLine> &lines, bool strict, const Index &index,
                              const std::string &source, Context &out, ContextRecord &record) {
    std::vector<Inclusion> entries = entries_of(_unit);

    // Also of a C file that does not compile, which a change of these files or of what their names find may repair.
    out.files = _run.note_unit(_unit, _tops, entries);

    if (!report_header_errors(_unit, &_too_large)) {
        return false;
    }

    _record = &record;
    _out = &out;
    _headers = lines.size();
    note_inclusions(entries);
    IncludeGraph includes = include_graph(entries);
    FileLines visible;
    std::vector<std::vector<size_t>> entry_lines;  // each entry of `includes`: the lines whose header reaches it

    attribute_files(includes, lines, [](CXFile, const std::string &) { return true; }, _reaching_lines_of,
                    &entry_lines);

    if (strict) {
        attribute_files(includes, lines, is_private, visible);
    }

    make_parts(includes, strict ? visible : _reaching_lines_of);
    std::ranges::for_each(_tops, [this](CXCursor top) { read_declaration(top); });
    std::vector<MacroDefinition> macros = read_macros(index, source);
    out.index();

    for (const auto &[line, waiting] : read_reliance(macros, includes, entry_lines, lines)) {
        const AloneRead &alone = _run.read_alone(lines[line]);
        give_alone_names(line, alone, strict);
        rely_where_needed(line, alone, waiting);
        _asserts = _asserts || alone.asserts;
    }

    record.asserts = _asserts;

    return true;
}

} // namespace cove
