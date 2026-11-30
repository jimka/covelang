// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_headers.h"

#include <clang-c/Index.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <map>
#include <ranges>
#include <sstream>
#include <string_view>

#include "program.h"
#include "support/diag.h"
#include "support/source.h"

namespace cove {

namespace {

/** Name of the in-memory C file that includes every header, in the generated C's directory; only libclang sees it. */
constexpr const char *HEADERS_FILE = "cove-c-headers.c";

/** The file in the generated C's directory that keeps what the last run read from the headers; see save_cache. */
constexpr const char *CACHE_FILE = "cove-c-headers.cache";

/** The running cove, whose content is part of the cache key, so another build of cove reads the headers anew. */
constexpr const char *SELF_EXE = "/proc/self/exe";

/** Lines headers_source writes per header, `#line` and `#include`; visit_inclusion maps a line back to its header. */
constexpr size_t LINES_PER_HEADER = 2;

/** Prefix of the probe variable type_macros declares for each macro: `__cove_macro_EOF`. */
constexpr std::string_view PROBE_PREFIX = "__cove_macro_";

/** C's builtin types as libclang names them after typedefs are resolved; any kind missing here is unknown. */
constexpr auto BUILTIN_KINDS = std::to_array<std::pair<CXTypeKind, BuiltinKind>>({
    {CXType_Void, BuiltinKind::Void}, {CXType_Bool, BuiltinKind::Bool}, {CXType_Char_S, BuiltinKind::Char},
    {CXType_Char_U, BuiltinKind::Char}, {CXType_SChar, BuiltinKind::SignedChar},
    {CXType_UChar, BuiltinKind::UnsignedChar}, {CXType_Short, BuiltinKind::Short},
    {CXType_UShort, BuiltinKind::UnsignedShort}, {CXType_Int, BuiltinKind::Int},
    {CXType_UInt, BuiltinKind::UnsignedInt}, {CXType_Long, BuiltinKind::Long},
    {CXType_ULong, BuiltinKind::UnsignedLong}, {CXType_LongLong, BuiltinKind::LongLong},
    {CXType_ULongLong, BuiltinKind::UnsignedLongLong}, {CXType_Float, BuiltinKind::Float},
    {CXType_Double, BuiltinKind::Double}, {CXType_LongDouble, BuiltinKind::LongDouble},
    {CXType_Int128, BuiltinKind::Int128}, {CXType_UInt128, BuiltinKind::UnsignedInt128},
});

/** Copy a libclang string and free it; a null string is empty. */
std::string take(CXString text) {
    const char *chars = clang_getCString(text);
    std::string copy = chars != nullptr ? chars : "";
    clang_disposeString(text);

    return copy;
}

/** Where `cursor` is, by libclang's expansion location, for cove check --index; no file when it has none. */
CPlace place_of(CXCursor cursor) {
    CPlace place;
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, &place.line, &place.col, nullptr);
    place.file = file != nullptr ? take(clang_getFileName(file)) : "";

    return place;
}

/** Each file of a parse: the indexes of the header lines its declarations belong to. */
using FileLines = std::unordered_map<CXFile, std::vector<size_t>>;

/**
 * Reads each module's `import c` headers through libclang into CDeclarations and C tags, sharing identical files. A
 * declaration belongs to the header lines its file has: with transitive visibility the line whose `#include` first
 * brought the file in, and with strict visibility every line whose header reaches it through private files. A tag is
 * shared by every file, and its members are read from the first file that defines it. Each file is parsed a second time
 * with a probe per object-like macro a file defines, which types those that are expressions (spec 2.4).
 */
class HeaderReader {
public:
    /**
     * Pass libclang the C compiler's flags but its `-g…` ones, with `-w` appended, and read the in-memory file in
     * `c_dir`.
     */
    HeaderReader(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir)
        : _program(program), _types(program.types), _path(c_dir + "/" + HEADERS_FILE),
          _cache_path(c_dir + "/" + CACHE_FILE), _c_dir(c_dir) {
        // A debug information flag changes only the object code, so it is left out, of the cache key too.
        for (const std::string &flag : cflags) {
            if (!flag.starts_with("-g")) {
                _args.push_back(flag.c_str());
            }
        }

        // No warnings, even those the flags make errors (-Werror, -pedantic-errors): this file is not the generated
        // C, which uses the headers, so the C compiler gives the warnings that apply.
        _args.push_back("-w");
    }

    bool read_exports(Module &module);
    bool load_cache();
    bool save_cache();

    /** Record one top-level cursor: a typedef, function, variable, tag, enumeration (its constants) or macro. */
    void read_declaration(CXCursor cursor);

private:
    std::vector<const Import *> context(const Module &module, std::string &key) const;
    std::string cache_key();
    void read_entries(std::istream &in);
    void read_tag_fields(std::istream &in, TagInfo &tag, const std::vector<const SemType *> &types);
    void write_entries(std::ostream &head, std::ostream &body);
    const SemType *read_type(std::istream &in, const std::vector<TagInfo *> &tags,
                             const std::vector<const SemType *> &types);
    size_t write_type(const SemType *type, std::ostream &out);
    bool parse(const std::vector<const Import *> &imports, bool strict, std::vector<CDeclarations> &out);
    void type_macros(CXIndex index, CXTranslationUnit unit, const std::string &headers);
    const SemType *expansion_type(CXCursor probe);
    void attribute_files_strictly(CXTranslationUnit unit, const std::vector<const Import *> &imports);
    void record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out);
    const SemType *convert(CXType type);
    const SemType *convert_unqualified(CXType type);
    const SemType *convert_function(CXType type);
    TagInfo &tag_of(CXCursor declaration);
    void collect_fields(CXType record, std::vector<Field> &out);

    Program &_program;
    TypeTable &_types;
    std::vector<const char *> _args;
    std::string _path;
    std::string _cache_path;
    std::string _c_dir;                  // the generated C's directory, left out of the cache key (cache_key)
    std::string _key;                    // the cache's key; empty when the cache is off (cache_key)
    std::vector<std::string> _contexts;  // the keys of _parsed, in the order the modules read them
    std::map<std::string, std::string> _files;  // every file a parse of this run read: the digest of what it read
    std::unordered_map<const TagInfo *, size_t> _tag_ids{{nullptr, 0}};   // save_cache: each tag's index
    std::unordered_map<const SemType *, size_t> _type_ids{{nullptr, 0}};  // save_cache: each type's index
    std::unordered_map<std::string, std::vector<CDeclarations>> _parsed;  // by the headers, joined with newlines
    std::vector<CDeclarations> *_out = nullptr;                           // one per header of the file being read
    FileLines _lines_of;          // each file of the unit: the line whose header first brought it
    FileLines _private_lines_of;  // each file: the lines whose header reaches it through private files
    bool _strict = false;         // the unit is read with strict visibility
    std::unordered_map<std::string, const SemType *> _macro_types;  // each typed macro of the file being read
    std::unordered_map<std::string, TagInfo *> _tags;               // by USR, which is the same in every unit
};

/** `clang_visitChildren`'s callback: hand each child cursor to the HeaderReader in `reader`. */
CXChildVisitResult visit_declaration(CXCursor cursor, CXCursor /*parent*/, CXClientData reader) {
    static_cast<HeaderReader *>(reader)->read_declaration(cursor);

    return CXChildVisit_Continue;
}

/** `clang_Type_visitFields`'s callback: append each field cursor to the `std::vector<CXCursor>` in `fields`. */
CXVisitorResult visit_field(CXCursor field, CXClientData fields) {
    static_cast<std::vector<CXCursor> *>(fields)->push_back(field);

    return CXVisit_Continue;
}

/** `clang_visitChildren`'s callback: set the `bool` in `found` when the child is a must-use attribute. */
CXChildVisitResult visit_attribute(CXCursor child, CXCursor /*parent*/, CXClientData found) {
    if (clang_getCursorKind(child) == CXCursor_WarnUnusedResultAttr) {
        *static_cast<bool *>(found) = true;
    }

    return CXChildVisit_Continue;
}

/**
 * `clang_visitChildren`'s callback: append each object-like macro a file defines to the `std::vector<std::string>` in
 * `names`. A built-in, predefined or command-line macro has no file, so read_declaration never uses its type.
 */
CXChildVisitResult visit_macro_name(CXCursor cursor, CXCursor /*parent*/, CXClientData names) {
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr, nullptr);

    if (clang_getCursorKind(cursor) == CXCursor_MacroDefinition && clang_Cursor_isMacroFunctionLike(cursor) == 0 &&
        file != nullptr) {
        static_cast<std::vector<std::string> *>(names)->push_back(take(clang_getCursorSpelling(cursor)));
    }

    return CXChildVisit_Continue;
}

/** `clang_visitChildren`'s callback: append each probe variable to the `std::vector<CXCursor>` in `probes`. */
CXChildVisitResult visit_probe(CXCursor cursor, CXCursor /*parent*/, CXClientData probes) {
    if (clang_getCursorKind(cursor) == CXCursor_VarDecl &&
        take(clang_getCursorSpelling(cursor)).starts_with(PROBE_PREFIX)) {
        static_cast<std::vector<CXCursor> *>(probes)->push_back(cursor);
    }

    return CXChildVisit_Continue;
}

/** `clang_visitChildren`'s callback: store the type of the first parenthesized expression in the `CXType` in `type`. */
CXChildVisitResult visit_paren(CXCursor cursor, CXCursor /*parent*/, CXClientData type) {
    if (clang_getCursorKind(cursor) != CXCursor_ParenExpr) {
        return CXChildVisit_Recurse;
    }

    *static_cast<CXType *>(type) = clang_getCursorType(cursor);

    return CXChildVisit_Break;
}

/**
 * True for a function its header marks `[[nodiscard]]` or `__attribute__((warn_unused_result))`: libclang reports
 * both spellings, and the attribute a redeclaration inherits, as a WarnUnusedResultAttr child (spec 6.1).
 */
bool is_must_use(CXCursor function) {
    bool found = false;
    clang_visitChildren(function, visit_attribute, &found);

    return found;
}

/**
 * True for a function its header says does not return: libclang shows GNU's attribute at the end of the function's
 * type, and `_Noreturn` and `[[noreturn]]` only in the declaration it prints, which a body may follow.
 */
bool is_noreturn(CXCursor function) {
    std::string type = take(clang_getTypeSpelling(clang_getCursorType(function)));
    std::string text = take(clang_getCursorPrettyPrinted(function, nullptr));
    std::string head = " " + text.substr(0, text.find('{'));  // a name holding it, set_Noreturn_handler, has no space

    return type.ends_with("__attribute__((noreturn))") || head.find(" _Noreturn") != std::string::npos ||
           head.find("[[noreturn]]") != std::string::npos;
}

/** `clang_getInclusions`' callback: map a file to the header whose `#include` in the in-memory file brought it. */
void visit_inclusion(CXFile file, CXSourceLocation *stack, unsigned depth, CXClientData lines_of) {
    if (depth > 0) {  // depth 0 is the in-memory file; the bottom of the stack is one of its `#include` lines
        unsigned line = 0;
        clang_getFileLocation(stack[depth - 1], nullptr, &line, nullptr, nullptr);
        static_cast<FileLines *>(lines_of)->try_emplace(file, std::vector<size_t>{line / LINES_PER_HEADER - 1});
    }
}

/** Each file of a parse: the files its `#include` directives name, also those an include guard skips. */
using IncludeGraph = std::unordered_map<CXFile, std::vector<CXFile>>;

/** `clang_visitChildren`'s callback: add each `#include` directive to the IncludeGraph in `includes`. */
CXChildVisitResult visit_include_directive(CXCursor cursor, CXCursor /*parent*/, CXClientData includes) {
    if (clang_getCursorKind(cursor) == CXCursor_InclusionDirective) {
        CXFile includer = nullptr;
        clang_getFileLocation(clang_getCursorLocation(cursor), &includer, nullptr, nullptr, nullptr);
        (*static_cast<IncludeGraph *>(includes))[includer].push_back(clang_getIncludedFile(cursor));
    }

    return CXChildVisit_Continue;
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

void HeaderReader::read_declaration(CXCursor cursor) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    std::string name = take(clang_getCursorSpelling(cursor));
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr, nullptr);

    // A name reserved for the implementation (C23 7.1.3), such as `__off_t`, is recorded for the line that first
    // brought its file, also with strict visibility: drop_unlisted leaves it out unless the module lists it, and a
    // listed name may come from any header its own headers include (spec 2.4).
    const FileLines &lines_of = _strict && !name.starts_with("__") ? _private_lines_of : _lines_of;
    auto lines = lines_of.find(file);

    if (kind == CXCursor_StructDecl || kind == CXCursor_UnionDecl) {
        // A struct that nothing else names, such as `struct tm` before any function uses it, still gets its members.
        tag_of(cursor);
    } else if (kind == CXCursor_EnumDecl) {
        tag_of(cursor);
        clang_visitChildren(cursor, visit_declaration, this);
    } else if (lines != lines_of.end()) {
        for (size_t line : lines->second) {
            record(cursor, kind, name, _out->at(line));
        }
    } else if (kind == CXCursor_MacroDefinition) {
        // A built-in or command-line macro, or with strict visibility one in a file no line reaches: every module's C
        // sees it.
        _program.c_macros.insert(name);
    }
}

/** Add the typedef, function, variable, enumeration constant or macro `cursor` declares as `name` to `out`. */
void HeaderReader::record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out) {
    CName *c = nullptr;

    if (kind == CXCursor_TypedefDecl) {
        c = &(out.typedefs[name] = CName{convert(clang_getTypedefDeclUnderlyingType(cursor))});
    } else if (kind == CXCursor_FunctionDecl || kind == CXCursor_VarDecl || kind == CXCursor_EnumConstantDecl) {
        bool function = kind == CXCursor_FunctionDecl;
        c = &(out.values[name] = CName{convert(clang_getCursorType(cursor)), function && is_must_use(cursor),
                                       function && is_noreturn(cursor)});
    } else if (kind == CXCursor_MacroDefinition) {
        auto typed = _macro_types.find(name);
        const SemType *type = typed != _macro_types.end() ? typed->second : _types.unknown();
        c = &(out.macros[name] = CName{type, false, false, true});
    }

    if (c != nullptr) {
        CPlace place = place_of(cursor);
        c->file = std::move(place.file);
        c->line = place.line;
        c->col = place.col;
    }
}

/**
 * Give each file of `unit` the lines of `imports` whose header reaches it through private files only (strict
 * visibility, spec 2.4). Every `#include` counts, also one a guard skips, so the order of the lines does not matter.
 */
void HeaderReader::attribute_files_strictly(CXTranslationUnit unit, const std::vector<const Import *> &imports) {
    IncludeGraph includes;
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_include_directive, &includes);

    // The in-memory file includes one header per line of `imports`, in order; a copy, as the walk inserts into the map.
    std::vector<CXFile> headers = includes[clang_getFile(unit, _path.c_str())];

    for (size_t line = 0; line < headers.size(); ++line) {
        std::vector<CXFile> pending{headers[line]};

        while (!pending.empty()) {
            CXFile file = pending.back();
            pending.pop_back();
            std::vector<size_t> &lines = _private_lines_of[file];

            // Lines are walked in order, so a file this line already reached has it last.
            if (!lines.empty() && lines.back() == line) {
                continue;
            }

            lines.push_back(line);

            for (CXFile included : includes[file]) {
                if (is_private(included, imports[line]->header)) {
                    pending.push_back(included);
                }
            }
        }
    }
}

/**
 * Fill `_macro_types` with the type of each object-like macro of `unit` whose expansion is an expression (spec 2.4).
 * The expansions are read by parsing `headers`, the file `unit` was parsed from, again with a probe per macro a file
 * defines after it: `static __auto_type __cove_macro_EOF = (EOF);`.
 */
void HeaderReader::type_macros(CXIndex index, CXTranslationUnit unit, const std::string &headers) {
    std::vector<std::string> macros;  // in definition order; a redefined macro's second probe is a redefinition error
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_macro_name, &macros);
    std::string source = headers;

    for (const std::string &name : macros) {
        source += "static __auto_type " + std::string(PROBE_PREFIX) + name + " = (" + name + ");\n";
    }

    // Many probes are errors, such as each macro that is not a constant. None is reported, and none stops the parse:
    // after the error limit or a fatal error, libclang only stops reporting, and still reads every probe.
    CXUnsavedFile file{_path.c_str(), source.data(), source.size()};
    CXTranslationUnit probes_unit = nullptr;
    _macro_types.clear();

    if (clang_parseTranslationUnit2(index, _path.c_str(), _args.data(), static_cast<int>(_args.size()), &file, 1,
                                    CXTranslationUnit_SkipFunctionBodies, &probes_unit) != CXError_Success) {
        return;  // every macro keeps the unknown type
    }

    std::vector<CXCursor> probes;
    clang_visitChildren(clang_getTranslationUnitCursor(probes_unit), visit_probe, &probes);

    for (CXCursor probe : probes) {
        if (const SemType *type = expansion_type(probe)) {
            _macro_types[take(clang_getCursorSpelling(probe)).substr(PROBE_PREFIX.size())] = type;
        }
    }

    clang_disposeTranslationUnit(probes_unit);
}

/**
 * The type of the macro expansion in the probe variable `probe`: that of its parenthesized initializer, before C's
 * conversions (`"hello"` is `char[6]`). Null when the probe is invalid, as when the expansion is a type, a keyword or
 * empty.
 */
const SemType *HeaderReader::expansion_type(CXCursor probe) {
    CXType type{};  // CXType_Invalid until visit_paren finds the initializer

    if (clang_isInvalidDeclaration(probe) == 0) {
        clang_visitChildren(probe, visit_paren, &type);
    }

    return type.kind != CXType_Invalid ? convert(type) : nullptr;
}

/** The semantic type of a C type: its canonical type (typedefs resolved), with its qualifiers. */
const SemType *HeaderReader::convert(CXType type) {
    CXType canonical = clang_getCanonicalType(type);
    unsigned quals = (clang_isConstQualifiedType(canonical) != 0 ? QUAL_CONST : 0U) |
                     (clang_isVolatileQualifiedType(canonical) != 0 ? QUAL_VOLATILE : 0U) |
                     (clang_isRestrictQualifiedType(canonical) != 0 ? QUAL_RESTRICT : 0U);

    return _types.with_quals(convert_unqualified(canonical), static_cast<uint8_t>(quals));
}

/** The semantic type of a canonical C type, ignoring its qualifiers; unknown for a type Cove does not model. */
const SemType *HeaderReader::convert_unqualified(CXType type) {
    auto builtin = std::ranges::find(BUILTIN_KINDS, type.kind, &std::pair<CXTypeKind, BuiltinKind>::first);

    if (builtin != BUILTIN_KINDS.end()) {
        return _types.builtin(builtin->second);
    }

    if (type.kind == CXType_Pointer) {
        return _types.pointer_to(convert(clang_getPointeeType(type)));
    }

    if (type.kind == CXType_ConstantArray || type.kind == CXType_IncompleteArray ||
        type.kind == CXType_VariableArray) {
        return _types.array_of(convert(clang_getArrayElementType(type)));
    }

    if (type.kind == CXType_FunctionProto || type.kind == CXType_FunctionNoProto) {
        return convert_function(type);
    }

    if (type.kind == CXType_Atomic) {
        return _types.with_quals(convert(clang_Type_getValueType(type)), QUAL_ATOMIC);
    }

    if (type.kind == CXType_NullPtr) {
        return _types.nullptr_type();
    }

    if (type.kind == CXType_Record || type.kind == CXType_Enum) {
        return _types.tag_type(tag_of(clang_getTypeDeclaration(type)));
    }

    // gcc's `vector_size` and clang's `ext_vector_type` (spec 7.11).
    if (type.kind == CXType_Vector || type.kind == CXType_ExtVector) {
        const SemType *lane = _types.without_quals(convert(clang_getElementType(type)));
        long long lanes = clang_getNumElements(type);

        return valid_vector(lane, lanes) ? _types.vector(lane, static_cast<uint8_t>(lanes)) : _types.unknown();
    }

    return _types.unknown();
}

/** The semantic type of a C function type; libclang gives its parameters already adjusted to pointers. */
const SemType *HeaderReader::convert_function(CXType type) {
    std::vector<const SemType *> params;
    int count = clang_getNumArgTypes(type);  // -1 for a function without a prototype

    for (int i = 0; i < count; ++i) {
        params.push_back(convert(clang_getArgType(type, static_cast<unsigned>(i))));
    }

    return _types.function(convert(clang_getResultType(type)), std::move(params),
                           clang_isFunctionTypeVariadic(type) != 0);
}

/**
 * The one TagInfo of a C struct, union or enum: the tag Cove source shares when it has a name of its own, else an
 * anonymous one. A struct or union's members are read from the first set of headers that defines it; a set read
 * before may only declare it.
 */
TagInfo &HeaderReader::tag_of(CXCursor declaration) {
    auto [entry, is_new] = _tags.try_emplace(take(clang_getCursorUSR(declaration)), nullptr);

    if (is_new) {
        CXCursorKind cursor_kind = clang_getCursorKind(declaration);
        TagKind kind = cursor_kind == CXCursor_UnionDecl  ? TagKind::Union
                       : cursor_kind == CXCursor_EnumDecl ? TagKind::Enum
                                                          : TagKind::Struct;
        std::string name = take(clang_getCursorSpelling(declaration));
        std::string spelled = take(clang_getTypeSpelling(clang_getCursorType(declaration)));

        // libclang spells a tag with a name of its own as `struct tm`, a typedef-named one as the typedef, `div_t`,
        // and an unnamed one as `struct (unnamed at …)`.
        bool own_name = spelled == std::string(tag_keyword(kind)) + " " + name;
        std::string typedef_name = spelled.find(' ') == std::string::npos ? spelled : "";
        entry->second = own_name ? &_types.c_tag(kind, name) : &_types.anonymous_c_tag(kind, typedef_name);
        entry->second->c_place = place_of(declaration);
    }

    TagInfo &tag = *entry->second;
    CXCursor definition = clang_getCursorDefinition(declaration);

    if (tag.kind != TagKind::Enum && tag.fields_state != FieldsState::Built && clang_Cursor_isNull(definition) == 0) {
        tag.fields_state = FieldsState::Built;  // before the fields, so a struct that points to itself stops here
        tag.c_place = place_of(definition);
        collect_fields(clang_getCursorType(definition), tag.fields);
    }

    return tag;
}

/**
 * Append the named members of the struct or union `record` to `out`, flattening C11 anonymous members and skipping
 * unnamed bit-fields.
 */
void HeaderReader::collect_fields(CXType record, std::vector<Field> &out) {
    std::vector<CXCursor> fields;
    clang_Type_visitFields(record, visit_field, &fields);

    for (CXCursor field : fields) {
        CXType type = clang_getCanonicalType(clang_getCursorType(field));

        if (clang_Cursor_isAnonymousRecordDecl(clang_getTypeDeclaration(type)) != 0) {
            collect_fields(type, out);
        } else if (std::string name = take(clang_getCursorSpelling(field)); !name.empty()) {
            out.push_back(Field{std::move(name), convert(type), false, Loc{}, place_of(field)});
        }
    }
}

/** The in-memory C file: per header, a `#line` naming its `import c`, then the `#include`. */
std::string headers_source(const std::vector<const Import *> &imports) {
    std::string source;

    for (const Import *import : imports) {  // LINES_PER_HEADER lines each
        source += "#line " + std::to_string(import->loc.line) + " \"" + import->loc.file->path + "\"\n";
        source += "#include \"" + import->header + "\"\n";
    }

    return source;
}

/**
 * Report each error libclang found at a source location, at the location `#line` gives it. Errors without a
 * location concern flags only the C compiler knows, so they are left to it.
 *
 * @returns true if there was no such error.
 */
bool report_header_errors(CXTranslationUnit unit) {
    bool ok = true;

    for (unsigned i = 0; i < clang_getNumDiagnostics(unit); ++i) {
        CXDiagnostic diagnostic = clang_getDiagnostic(unit, i);
        CXString file;
        unsigned line = 0;
        unsigned column = 0;

        clang_getPresumedLocation(clang_getDiagnosticLocation(diagnostic), &file, &line, &column);
        std::string path = take(file);

        if (clang_getDiagnosticSeverity(diagnostic) >= CXDiagnostic_Error && !path.empty()) {
            error(path, line, column, take(clang_getDiagnosticSpelling(diagnostic)));
            ok = false;
        }

        clang_disposeDiagnostic(diagnostic);
    }

    return ok;
}

/** Add to `seen` every module `module` imports, directly or not. */
void add_imported_modules(const Module &module, std::unordered_set<const Module *> &seen) {
    for (const Import &import : module.imports.imports) {
        if (import.target != nullptr && seen.insert(import.target).second) {
            add_imported_modules(*import.target, seen);
        }
    }
}

/** Add the names of `from` to `into`; a name `into` has already keeps its entry. */
void merge(CDeclarations &into, const CDeclarations &from) {
    into.typedefs.insert(from.typedefs.begin(), from.typedefs.end());
    into.values.insert(from.values.begin(), from.values.end());
    into.macros.insert(from.macros.begin(), from.macros.end());
}

/** Remove the typedefs and values `c`'s headers also define as macros: such a name is used as the macro (spec 2.4). */
void drop_macros(CDeclarations &c) {
    for (const auto &entry : c.macros) {
        c.typedefs.erase(entry.first);
        c.values.erase(entry.first);
    }
}

/**
 * Add to `into` the C names `import` passes on from its target (spec 2.2); none for a plain import.
 *
 * @returns true if `into` gained a name.
 */
bool merge_reexported(CDeclarations &into, const Import &import) {
    // A plain import passes nothing on; checking here skips its target's names, which passes_on would each reject.
    if (!import.is_export || import.target == nullptr) {
        return false;
    }

    const CDeclarations &from = import.target->c_exported;
    bool grew = false;

    for (auto [to, source] : {std::pair{&into.typedefs, &from.typedefs}, {&into.values, &from.values},
                              {&into.macros, &from.macros}}) {
        for (const auto &entry : *source) {
            grew = (import.passes_on(entry.first) && to->insert(entry).second) || grew;
        }
    }

    return grew;
}

/**
 * Add to `module.c_listed` the C names `import` passes on through its list, or, when it re-exports its target whole,
 * the names the target passes on so (warn_c_names); none for a plain import.
 *
 * @returns true if `module.c_listed` gained a name.
 */
bool add_listed(Module &module, const Import &import) {
    if (!import.is_export || import.target == nullptr) {
        return false;
    }

    size_t before = module.c_listed.size();

    // An `export import` without a list, `{ * }` included, passes its target on whole (spec 2.2, 2.5).
    if (import.names.empty()) {
        module.c_listed.insert(import.target->c_listed.begin(), import.target->c_listed.end());
    }

    for (const ImportedName &name : import.names) {
        if (import.target->c_exported.has(name.name)) {
            module.c_listed.insert(name.name);
        }
    }

    return module.c_listed.size() != before;
}

/**
 * Remove from `c` each name starting with `__` (C23 7.1.3) that `module`'s `import c` lines do not list, and add each
 * listed one from `file`, which also holds what the headers of the modules below brought first (spec 2.4); the C types
 * that use an unlisted name keep its meaning.
 *
 * @param file - every declaration of the module's C file, whichever header brought it.
 * @returns false after reporting a listed name that `file` lacks.
 */
bool drop_unlisted(const Module &module, CDeclarations &c, CDeclarations file) {
    std::unordered_set<std::string> listed;
    bool ok = true;

    for (const Import &line : module.imports.imports) {
        for (const ImportedName &name : line.names) {
            listed.insert(name.name);

            if (!line.header.empty() && !file.has(name.name)) {
                error(name.loc, "C header '" + line.header + "' has no declaration named '" + name.name + "'");
                ok = false;
            }
        }
    }

    // Remove from `d` every name `drop` matches.
    auto erase = [](CDeclarations &d, const auto &drop) {
        std::erase_if(d.typedefs, [&](const auto &entry) { return drop(entry.first); });
        std::erase_if(d.values, [&](const auto &entry) { return drop(entry.first); });
        std::erase_if(d.macros, [&](const auto &entry) { return drop(entry.first); });
    };

    erase(c, [&](const std::string &name) { return name.starts_with("__") && !listed.contains(name); });
    erase(file, [&](const std::string &name) { return !name.starts_with("__") || !listed.contains(name); });
    merge(c, file);

    return ok;
}

/**
 * The `import c` lines of `module`'s file: the headers of every module it imports, directly or not, then its own, each
 * group in cove_types.h order and each header once. `key` gets the headers, joined with newlines.
 */
std::vector<const Import *> file_headers(const Program &program, const Module &module, std::string &key) {
    std::unordered_set<const Module *> below{&module};
    add_imported_modules(module, below);
    std::vector<const Import *> imports;
    std::unordered_set<std::string> included;

    // Append each `import c` of `from` whose header is not included yet.
    auto add_headers = [&](const Module &from) {
        for (const Import &import : from.imports.imports) {
            if (import.kind == ImportKind::CHeader && included.insert(import.header).second) {
                imports.push_back(&import);
                key += import.header + "\n";
            }
        }
    };

    for (const Module *other : program.build_order | std::views::join) {
        if (other != &module && below.contains(other)) {
            add_headers(*other);
        }
    }

    add_headers(module);

    return imports;
}

/**
 * Fill `module.c_exported` with what its own headers bring (spec 2.5), read after the headers of every module it
 * imports, directly or not, which keep what they bring; a name starting with `__` only when its lines list it (spec
 * 2.4). False after reporting libclang's errors or a listed name that none of its own headers brings.
 */
bool HeaderReader::read_exports(Module &module) {
    std::string key;
    std::vector<const Import *> imports = context(module, key);

    // With no header of its own, the module exports nothing, so nothing needs reading.
    if (imports.empty()) {
        return true;
    }

    auto [entry, is_new] = _parsed.try_emplace(key, imports.size());

    if (is_new && !parse(imports, key.starts_with("\n"), entry->second)) {
        return false;
    }

    // An own header that a module below includes too is still the module's own.
    for (size_t i = 0; i < imports.size(); ++i) {
        auto is_own = [&](const Import &import) { return import.header == imports[i]->header; };

        if (std::ranges::any_of(module.imports.imports, is_own)) {
            merge(module.c_exported, entry->second[i]);
        }
    }

    CDeclarations file;

    for (const CDeclarations &header : entry->second) {
        merge(file, header);
    }

    return drop_unlisted(module, module.c_exported, std::move(file));
}

/**
 * The `import c` lines of `module`'s C file (file_headers), with in `key` the text that tells that file from others;
 * none when the module has no header of its own.
 */
std::vector<const Import *> HeaderReader::context(const Module &module, std::string &key) const {
    if (std::ranges::none_of(module.imports.imports, [](const Import &import) { return !import.header.empty(); })) {
        return {};
    }

    // Strict visibility applies to the source root's modules only, so a library reads its headers the same way in
    // every program (spec 2.4). No header name is empty, so a key starting with an empty line is a strict parse's.
    key = _program.strict_c_visibility && module.in_source_root ? "\n" : "";

    return file_headers(_program, module, key);
}

/**
 * Parse `imports` as one C file, each declaration into the entries of `out` for the header lines its file belongs to,
 * with strict visibility if `strict`; false after reporting libclang's errors. Its object-like macros are typed first.
 */
bool HeaderReader::parse(const std::vector<const Import *> &imports, bool strict, std::vector<CDeclarations> &out) {
    std::string source = headers_source(imports);
    CXUnsavedFile file{_path.c_str(), source.data(), source.size()};
    CXIndex index = clang_createIndex(0, 0);
    CXTranslationUnit unit = nullptr;
    unsigned options = CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_DetailedPreprocessingRecord;
    CXErrorCode status = clang_parseTranslationUnit2(index, _path.c_str(), _args.data(), static_cast<int>(_args.size()),
                                                     &file, 1, options, &unit);

    if (status != CXError_Success) {
        error_general("libclang cannot read the C headers");
    }

    bool ok = status == CXError_Success && report_header_errors(unit);

    if (ok) {
        _out = &out;
        _strict = strict;
        _lines_of.clear();
        _private_lines_of.clear();
        clang_getInclusions(unit, visit_inclusion, &_lines_of);

        // The text libclang read, not the file as it is now, which may have been edited since.
        for (const auto &[included, lines] : _lines_of) {
            size_t size = 0;
            const char *text = clang_getFileContents(unit, included, &size);
            std::string digest = text == nullptr ? "" : text_digest(std::string_view(text, size));
            _files.emplace(take(clang_getFileName(included)), digest);
        }

        if (strict) {
            attribute_files_strictly(unit, imports);
        }

        // Before the declarations, so record gives each macro its type.
        type_macros(index, unit, source);
        clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_declaration, this);
    }

    if (unit != nullptr) {
        clang_disposeTranslationUnit(unit);
    }

    clang_disposeIndex(index);

    return ok;
}

/**
 * The cache's key: libclang's version, the cove executable, libclang's flags without the generated C's directory and
 * each distinct header context, in the order the modules read them, which `_contexts` receives; each part after its
 * length, so that different lists never give the same text. Empty, which turns the cache off, when no module has a
 * header or the executable cannot be read.
 */
std::string HeaderReader::cache_key() {
    for (const auto &module : _program.modules) {
        std::string key;

        if (!context(*module, key).empty() && std::ranges::find(_contexts, key) == _contexts.end()) {
            _contexts.push_back(key);
        }
    }

    std::string exe = _contexts.empty() ? "" : files_digest({SELF_EXE});
    std::vector<std::string> parts{exe.empty() ? "" : take(clang_getClangVersion()), exe};

    // The generated C's directory is left out, so that `cove run`, which builds in a new one each time, finds its
    // cache: no header is found there before the C is written. Any other cache lives in that directory.
    for (const char *arg : _args) {
        parts.emplace_back(arg == _c_dir ? "" : arg);
    }

    parts.insert(parts.end(), _contexts.begin(), _contexts.end());
    std::string key;

    for (const std::string &part : parts) {
        key += std::to_string(part.size()) + "\n" + part;
    }

    return exe.empty() ? "" : std::to_string(std::hash<std::string>{}(key));
}

/**
 * Fill `_parsed`, the C tags and `program.c_macros` from the cache file, when save_cache wrote it whole and with this
 * run's key, and every file it lists still has the content the parses read then.
 *
 * @returns true if the cache was read; false leaves everything as it was.
 */
bool HeaderReader::load_cache() {
    _key = cache_key();
    std::string text;

    if (_key.empty() || !read_file(_cache_path, text)) {
        return false;
    }

    // The first line is the digest of the rest, so a file that was edited or cut short is not read.
    size_t end = std::min(text.find('\n'), text.size());
    std::istringstream in(text.substr(end));
    std::string word;
    size_t count = 0;

    if (text.substr(0, end) != text_digest(in.str()) || !(in >> word >> count) || word != _key) {
        return false;
    }

    for (size_t i = 0; i < count; ++i) {
        std::string digest;
        std::string path;
        in >> digest;
        in.get();  // the space before the path, which may contain spaces
        std::getline(in, path);

        if (!read_file(path, text) || text_digest(text) != digest) {
            return false;
        }
    }

    read_entries(in);

    return true;
}

/** Read the cache file's lines after its files (write_entries): the C tags, types, members, names and C macros. */
void HeaderReader::read_entries(std::istream &in) {
    std::vector<TagInfo *> tags{nullptr};  // by the index save_cache gave them; 0 is none
    std::vector<const SemType *> types{nullptr};
    std::vector<CDeclarations> *lines = nullptr;  // the context whose names follow
    std::string word;

    while (in >> word) {
        size_t index = 0;
        size_t count = 0;
        size_t type = 0;
        int must_use = 0;
        int noreturn = 0;
        std::string name;

        if (word == "tag") {
            in >> count;
            in.get();  // the space before the name, which may contain spaces
            std::getline(in, name);
            auto kind = static_cast<TagKind>(count);
            std::string keyword = std::string(tag_keyword(kind)) + " ";
            std::string own = name.starts_with(keyword) ? name.substr(keyword.size()) : "";

            // The name messages use (TagInfo::name): `struct tm`, `struct <anonymous>`, or a typedef's, `div_t`.
            tags.push_back(own.empty() || own == "<anonymous>"
                               ? &_types.anonymous_c_tag(kind, own.empty() ? name : "")
                               : &_types.c_tag(kind, own));
        } else if (word == "type") {
            types.push_back(read_type(in, tags, types));
        } else if (word == "place") {
            in >> index;
            CPlace &place = tags.at(index)->c_place;
            in >> place.line >> place.col;
            in.get();  // the space before the file, which may contain spaces
            std::getline(in, place.file);
        } else if (word == "fields") {
            in >> index;
            read_tag_fields(in, *tags.at(index), types);
        } else if (word == "context") {
            in >> count;
            // Contexts come in `_contexts` order, so the next one is the first `_parsed` does not have yet.
            lines = &_parsed[_contexts.at(_parsed.size())];
            lines->resize(count);
        } else if (word == "cmacro") {
            in >> name;
            _program.c_macros.insert(name);
        } else {
            in >> index >> type >> must_use >> noreturn >> name;
            CDeclarations &c = lines->at(index);
            auto &names = word == "typedef" ? c.typedefs : word == "value" ? c.values : c.macros;
            CName &read = names[name] = CName{types.at(type), must_use != 0, noreturn != 0, word == "macro"};
            in >> read.line >> read.col;
            in.get();  // the space before the file, which may contain spaces
            std::getline(in, read.file);
        }
    }
}

/** Read the rest of a `fields` line, its member count, and a line per member after it (write_entries) into `tag`. */
void HeaderReader::read_tag_fields(std::istream &in, TagInfo &tag, const std::vector<const SemType *> &types) {
    size_t count = 0;
    in >> count;
    tag.fields_state = FieldsState::Built;
    tag.fields.resize(count);

    for (Field &field : tag.fields) {
        size_t type = 0;
        in >> type >> field.c_place.line >> field.c_place.col >> field.name;
        in.get();  // the space before the file, which may contain spaces
        std::getline(in, field.c_place.file);
        field.type = types.at(type);
    }
}

/** Read the rest of a `type` line (write_type) and make its type from the `tags` and `types` read before it. */
const SemType *HeaderReader::read_type(std::istream &in, const std::vector<TagInfo *> &tags,
                                       const std::vector<const SemType *> &types) {
    int kind = 0;
    int quals = 0;
    int builtin = 0;
    int variadic = 0;
    size_t tag = 0;
    size_t base = 0;
    size_t count = 0;
    int lanes = 0;
    in >> kind >> quals >> builtin >> variadic >> tag >> base >> count;
    std::vector<const SemType *> params(count);

    for (const SemType *&param : params) {
        size_t index = 0;
        in >> index;
        param = types.at(index);
    }

    in >> lanes;

    auto sem = static_cast<SemKind>(kind);
    const SemType *type = sem == SemKind::Builtin    ? _types.builtin(static_cast<BuiltinKind>(builtin))
                          : sem == SemKind::Pointer  ? _types.pointer_to(types.at(base))
                          : sem == SemKind::Array    ? _types.array_of(types.at(base))
                          : sem == SemKind::Function ? _types.function(types.at(base), std::move(params), variadic != 0)
                          : sem == SemKind::Tag      ? _types.tag_type(*tags.at(tag))
                          : sem == SemKind::Nullptr  ? _types.nullptr_type()
                          : sem == SemKind::Vector   ? _types.vector(types.at(base), static_cast<uint8_t>(lanes))
                                                     : _types.unknown();

    return _types.with_quals(type, static_cast<uint8_t>(quals));
}

/**
 * The index of `type` in the cache file. On its first use, append to `out` the `type` lines of its parts, then its own:
 * kind, qualifiers, builtin, variadic flag, tag, base, the number and indexes of its parameters, and its lanes.
 */
size_t HeaderReader::write_type(const SemType *type, std::ostream &out) {
    if (auto found = _type_ids.find(type); found != _type_ids.end()) {
        return found->second;
    }

    std::vector<size_t> params;

    for (const SemType *param : type->params) {
        params.push_back(write_type(param, out));
    }

    size_t base = write_type(type->base, out);
    out << "type " << static_cast<int>(type->kind) << ' ' << static_cast<int>(type->quals) << ' '
        << static_cast<int>(type->builtin) << ' ' << static_cast<int>(type->variadic) << ' ' << _tag_ids.at(type->tag)
        << ' ' << base << ' ' << params.size();

    for (size_t param : params) {
        out << ' ' << param;
    }

    out << ' ' << static_cast<int>(type->lanes) << '\n';
    size_t index = _type_ids.size();
    _type_ids.emplace(type, index);

    return index;
}

/**
 * Write what this run read to the cache file: the digest of the rest, the key, and each file the parses read with the
 * digest of what they read, then write_entries' lines. A run that stops halfway leaves a file whose digest is wrong.
 */
bool HeaderReader::save_cache() {
    if (_key.empty()) {
        return true;
    }

    std::ostringstream head;  // the key, the files and the tags, then the types write_type adds
    std::ostringstream body;
    head << '\n' << _key << ' ' << _files.size() << '\n';

    for (const auto &[file, digest] : _files) {
        head << digest << ' ' << file << '\n';
    }

    write_entries(head, body);
    std::string text = head.str() + body.str();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(_cache_path).parent_path(), ec);

    // The cache only saves time, so a directory that cannot be made, as under a HOME of /, turns it off.
    return ec || write_file(_cache_path, text_digest(text) + text);
}

/**
 * Append to `head` the C tags and the types, and to `body` the tags' members, each context's names by header line, and
 * `program.c_macros`, so that every type line comes before the lines that use it.
 */
void HeaderReader::write_entries(std::ostream &head, std::ostream &body) {
    // Two USRs may share one tag (c_tag shares by kind and name), which is written once.
    std::vector<const TagInfo *> tags;  // in index order; _tag_ids' own order follows addresses, which change per run

    for (const auto &[usr, tag] : _tags) {
        if (_tag_ids.emplace(tag, _tag_ids.size()).second) {
            tags.push_back(tag);
            head << "tag " << static_cast<int>(tag->kind) << ' ' << tag->name << '\n';
        }
    }

    // A member's line ends in its file, which may contain spaces, so each member has a line of its own.
    for (const TagInfo *tag : tags) {
        if (!tag->c_place.file.empty()) {
            body << "place " << _tag_ids.at(tag) << ' ' << tag->c_place.line << ' ' << tag->c_place.col << ' '
                 << tag->c_place.file << '\n';
        }

        if (tag->fields_state == FieldsState::Built) {
            body << "fields " << _tag_ids.at(tag) << ' ' << tag->fields.size() << '\n';

            for (const Field &field : tag->fields) {
                body << write_type(field.type, head) << ' ' << field.c_place.line << ' ' << field.c_place.col << ' '
                     << field.name << ' ' << field.c_place.file << '\n';
            }
        }
    }

    for (const std::string &key : _contexts) {
        const std::vector<CDeclarations> &lines = _parsed.at(key);
        body << "context " << lines.size() << '\n';

        for (size_t line = 0; line < lines.size(); ++line) {
            for (const auto &[word, names] : {std::pair{"typedef", &lines[line].typedefs},
                                              {"value", &lines[line].values}, {"macro", &lines[line].macros}}) {
                for (const auto &[name, c] : *names) {
                    body << word << ' ' << line << ' ' << write_type(c.type, head) << ' '
                         << static_cast<int>(c.must_use) << ' ' << static_cast<int>(c.noreturn) << ' ' << name << ' '
                         << c.line << ' ' << c.col << ' ' << c.file << '\n';
                }
            }
        }
    }

    for (const std::string &macro : _program.c_macros) {
        body << "cmacro " << macro << '\n';
    }
}

} // namespace

bool read_c_headers(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir) {
    HeaderReader reader(program, cflags, c_dir);
    bool cached = reader.load_cache();

    for (const auto &module : program.modules) {
        if (!reader.read_exports(*module)) {
            return false;
        }

        for (const auto &entry : module->c_exported.macros) {
            program.c_macros.insert(entry.first);
        }

        drop_macros(module->c_exported);
    }

    // A module also exports what its re-exports pass on: all of a module's exports, or the names a list gives (spec
    // 2.2). A re-exported module may still gain names from its own re-exports, so repeat until no module gains any.
    // `c_listed` gathers, the same way, what each module passes on by a list.
    for (bool grew = true; grew;) {
        grew = false;

        for (const auto &module : program.modules) {
            for (const Import &import : module->imports.imports) {
                grew = merge_reexported(module->c_exported, import) || grew;
                grew = add_listed(*module, import) || grew;
            }
        }
    }

    for (const auto &module : program.modules) {
        drop_macros(module->c_exported);
    }

    for (const auto &module : program.modules) {
        merge(module->c_visible, module->c_exported);

        for (const Import &import : module->imports.imports) {
            if (import.target != nullptr) {
                merge(module->c_visible, import.target->c_exported);
            }
        }

        drop_macros(module->c_visible);
    }

    return cached || reader.save_cache();
}

} // namespace cove
