// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_headers.h"

#include <clang-c/Index.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <set>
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

/** How the header cache's `tag` line says a C tag with a name of its own was made; one without is anonymous. */
constexpr int TAG_SHARED = 0;    // TypeTable::c_tag, the tag Cove source shares
constexpr int TAG_DISTINCT = 1;  // TypeTable::distinct_c_tag
constexpr int TAG_DECLARED = 2;  // TypeTable::declared_c_tag

/** The file in the generated C's directory that keeps libclang's answers to questions; see save_answers. */
constexpr const char *ANSWERS_FILE = "cove-c-macros.cache";

/** The file name `#line` gives a question's C, after its C file and the prelude, so its errors are told apart. */
constexpr std::string_view QUESTION_FILE = "cove-question";

/** The running cove, whose content is part of the cache key, so another build of cove reads the headers anew. */
constexpr const char *SELF_EXE = "/proc/self/exe";

/** Lines headers_source writes per header, `#line` and `#include`; visit_inclusion maps a line back to its header. */
constexpr size_t LINES_PER_HEADER = 2;

/** Prefix of the marker macro context_source defines after the headers and each own line: `__cove_point_0__`. */
constexpr std::string_view POINT_PREFIX = "__cove_point_";

/** Prefix of the probe variable read_macros declares for each macro at a point: `__cove_macro_0_EOF`. */
constexpr std::string_view PROBE_PREFIX = "__cove_macro_";

/** Prefix of the probe variable read_macros declares for each macro at a point to ask whether C takes its address. */
constexpr std::string_view ADDRESS_PROBE_PREFIX = "__cove_addr_";

/** Prefix of the probe typedef read_macros declares for each macro at a point: `__cove_type_0_u8`. */
constexpr std::string_view TYPE_PROBE_PREFIX = "__cove_type_";

/** Prefix of the variable read_macros declares for a macro a point does not define: `__cove_gone_3_SIZE`. */
constexpr std::string_view GONE_PROBE_PREFIX = "__cove_gone_";

/** The file name `#line` gives a probe batch after its role probes, so that read_roles reads no error of it. */
constexpr std::string_view BATCH_FILE = "cove-batch";

/** The marker a role probe passes as a macro's argument `i`: `__cove_arg_0__` (role_probes). */
constexpr std::string_view ARGUMENT_MARKER = "__cove_arg_";

/** The struct a role probe gives marker `k` as its type, `struct __cove_of_0`, whose members it names (role_probes). */
constexpr std::string_view MARKER_STRUCT = "__cove_of_";

/** The file name `#line` gives the role probes of the header probe parse's batches (read_macros). */
constexpr std::string_view ROLES_FILE = "cove-roles";

/** The lines of a role probe's text before its first probe: the marker structs (role_probes). */
constexpr unsigned ROLE_PROBES_START = 2;

/** The lines, one per view, of each role probe (role_probes). */
constexpr unsigned ROLE_VIEWS = 3;

/**
 * What the returns question's parse passes libclang in place of `-w` (CReader::returns): every warning off, the user's
 * `-Werror` ones and the null-pointer warnings its stand-ins would give among them, then the one it reads.
 */
constexpr std::array<const char *, 2> RETURNS_FLAGS = {"-Wno-everything", "-Wreturn-type"};

/** The text of clang 18's warning that control reaches the end of a function that returns a value (read_answer). */
constexpr std::string_view FALLS_OFF = "non-void function does not return a value";

/** What a role probe's parse passes libclang besides the flags: every error reported, each once (read_roles). */
constexpr std::array<const char *, 2> ROLE_FLAGS = {"-ferror-limit=0", "-fno-spell-checking"};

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

/**
 * Where the declaration of `type`'s struct, union, enum or typedef is, through pointers and arrays, for cove check
 * --index's type lines; no file for a built-in or function type, which has none.
 */
CPlace type_place_of(CXType type) {
    while (type.kind == CXType_Pointer || clang_getArrayElementType(type).kind != CXType_Invalid) {
        type = type.kind == CXType_Pointer ? clang_getPointeeType(type) : clang_getArrayElementType(type);
    }

    CXCursor declaration = clang_getTypeDeclaration(type);

    return clang_isDeclaration(clang_getCursorKind(declaration)) != 0 ? place_of(declaration) : CPlace{};
}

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

/** What a macro's definition says before its expansion is read. */
struct MacroShape {
    bool function_like = false;  // CName::function_like
    size_t parameters = 0;       // its variadic part counted as one
    bool variadic = false;       // CName::variadic
    bool parenthesized = false;  // CName::parenthesized
    bool balanced = true;        // each `(`, `[` and `{` of its replacement list closes, in order, and none first
    std::vector<std::string> uses;  // CName::uses
    std::vector<std::string> lookups;  // CName::lookups
    std::vector<std::pair<std::string, std::string>> pastes;  // CName::pastes
    std::string definition;      // CName::definition
};

/** What the probes of one point of a C file say of one macro (read_macros). */
struct MacroProbes {
    const SemType *type = nullptr;       // its expansion's, when that is an expression
    std::optional<WideInt> constant;     // the expansion's value, when it is an integer constant (spec 7.13)
    bool addressable = false;            // C takes the address of its expansion (spec 3.4 step 6)
    const SemType *type_name = nullptr;  // the type its expansion names, when it is a type (spec 2.4)
    std::vector<MacroRole> roles;        // a function-like one's: the roles of its canonical call's arguments
    std::vector<std::string> references; // what its value or type probe references (CName::references)
    bool effects = false;                // its value probe's expansion may do more than give its value (has_effects)
};

/** A macro definition of a C file, in the order its preprocessing record lists them (read_macros). */
struct MacroDefinition {
    CXCursor cursor;
    std::string name;
    size_t point = 0;  // the point markers before it: 0 for the command line and the headers, d + 1 for own line d
    MacroShape shape;
};

/**
 * A macro a point probes (read_macros): its last definition before the point, and whether it has several of different
 * text, of which the one in effect is to be told; identical ones mean the same, and the last stands for them.
 */
struct ProbedMacro {
    std::string name;
    size_t last = 0;  // an index of the definitions
    bool several = false;
};

/** A point and a macro name, `(3, "SIZE")`, by which a probe batch's results are kept. */
using PointName = std::pair<size_t, std::string>;

/** The probe parse's text, its role probes in order with the point and macro of each, and its expansion probes. */
struct ProbeText {
    std::string text;
    std::vector<RoleProbe> calls;
    std::vector<PointName> call_places;
    std::map<unsigned, PointName> expansions;  // by the physical line that expands the macro
};

/** What a probe parse said: each point's probes of each macro, the macros a point no longer defines, and the
 *  definition the expansion of a macro with several definitions references, by its index. */
struct PointProbes {
    std::map<PointName, MacroProbes> probes;
    std::set<PointName> gone;
    std::map<PointName, size_t> referenced;
};

/** Each file of a parse: the files its `#include` directives name, also those an include guard skips. */
using IncludeGraph = std::unordered_map<CXFile, std::vector<CXFile>>;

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
     * Pass libclang the C compiler's flags but its `-g…` ones and those that define or undefine macros, with `-w`
     * appended, and read the in-memory file in `c_dir`, which starts with the lines those flags amount to.
     */
    HeaderReader(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir)
        : _program(program), _types(program.types), _path(c_dir + "/" + HEADERS_FILE),
          _cache_path(c_dir + "/" + CACHE_FILE), _c_dir(c_dir), _command_line(command_line_source(cflags)),
          _command_lines(static_cast<unsigned>(std::ranges::count(_command_line, '\n'))) {
        // A debug information flag changes only the object code, so it is left out, of the cache key too. A macro
        // flag is a line of the in-memory file, so its macro has a place, tokens and a type as a header's has.
        for (size_t i = 0; i < cflags.size(); ++i) {
            if (is_macro_flag(cflags[i])) {
                i += cflags[i].size() == 2 ? 1 : 0;  // a value of its own: `-D X=1`
            } else if (!cflags[i].starts_with("-g")) {
                _args.push_back(cflags[i].c_str());
            }
        }

        // No warnings, even those the flags make errors (-Werror, -pedantic-errors): this file is not the generated
        // C, which uses the headers, so the C compiler gives the warnings that apply.
        _args.push_back("-w");
        name_unsaved_headers(cflags);
    }

    ~HeaderReader() {
        if (_question != nullptr) {
            clang_disposeTranslationUnit(_question);
        }

        if (_question_index != nullptr) {
            clang_disposeIndex(_question_index);
        }
    }

    HeaderReader(const HeaderReader &) = delete;
    HeaderReader &operator=(const HeaderReader &) = delete;

    bool read_exports(Module &module);
    bool load_cache();
    bool save_cache();
    const MacroAnswer &ask(const Module &module, const std::string &snippet, const std::vector<TagInfo *> &cove_tags,
                           std::optional<uint32_t> line, const RoleProbe *probe, bool warnings = false);
    void load_answers();
    bool save_answers();

    /** Record one top-level cursor: a typedef, function, variable, tag (its nested names) or macro. */
    void read_declaration(CXCursor cursor);

    /** Note the in-memory file's `#include` on `line` that first brought in `file`: a header line, or the module's. */
    void note_inclusion(CXFile file, unsigned line);

private:
    std::vector<CHeaderLine> context(const Module &module, std::string &key) const;
    std::string context_source(const Module &module, const std::vector<CHeaderLine> &lines,
                               std::vector<unsigned> *starts) const;
    std::string question_source(const Module &module, const std::vector<CHeaderLine> &lines,
                                const std::string &applying) const;
    CXTranslationUnit question_unit(const std::string &key, const std::string &source, bool warnings);
    MacroAnswer read_answer(CXTranslationUnit unit, const RoleProbe *probe);
    std::string encoded(const MacroAnswer &answer, const std::vector<TagInfo *> &cove_tags);
    MacroAnswer decoded(const std::string &text, const std::vector<TagInfo *> &cove_tags);
    std::string cache_key();
    void read_entries(std::istream &in);
    void read_tag_fields(std::istream &in, TagInfo &tag, const std::vector<const SemType *> &types);
    void write_entries(std::ostream &head, std::ostream &body);
    const SemType *read_type(std::istream &in, const std::function<TagInfo *(const std::string &)> &tag,
                             const std::vector<const SemType *> &types);
    static size_t write_type(const SemType *type, std::ostream &out, std::unordered_map<const SemType *, size_t> &ids,
                             const std::function<std::string(const TagInfo *)> &tag);
    bool parse(const Module &module, const std::vector<CHeaderLine> &lines, bool strict, Context &out);
    void name_unsaved_headers(const std::vector<std::string> &cflags);
    std::vector<CXUnsavedFile> unsaved_c_files(const CXUnsavedFile &main) const;
    uint32_t directive_at(unsigned line) const;
    void read_macros(CXIndex index, CXTranslationUnit unit, const std::string &source, const Module &module);
    void read_probes(CXTranslationUnit unit, const ProbeText &text, const std::vector<MacroDefinition> &definitions,
                     PointProbes &out);
    void place_macros(const std::vector<MacroDefinition> &definitions,
                      const std::vector<std::vector<ProbedMacro>> &batches, const PointProbes &probes);
    std::vector<CDeclarations *> entries_of(CXFile file, unsigned line, const std::string &name, uint32_t &directive);
    const SemType *expansion_type(CXCursor probe);
    IncludeGraph include_graph(CXTranslationUnit unit) const;
    void attribute_files_strictly(IncludeGraph &includes, const std::vector<CHeaderLine> &lines);
    void read_reliance(CXTranslationUnit unit, const Module &module, const std::vector<CHeaderLine> &lines,
                       IncludeGraph &includes);
    void record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out, uint32_t directive,
                const MacroProbes *probes = nullptr, const MacroShape *shape = nullptr);
    const SemType *convert(CXType type);
    const SemType *convert_unqualified(CXType type);
    const SemType *convert_function(CXType type);
    TagInfo &tag_of(CXCursor declaration);
    void collect_fields(CXType record, std::vector<Field> &out);
    std::string assert_file();
    void note_contents(CXTranslationUnit unit, CXFile file);
    const std::vector<Comment> &comments_of(CXCursor cursor);
    TextRange documented(CXCursor cursor, unsigned signature);

    Program &_program;
    TypeTable &_types;
    std::vector<const char *> _args;
    std::string _path;
    std::string _cache_path;
    std::string _c_dir;                  // the generated C's directory, left out of the cache key (cache_key)
    std::string _command_line;           // the lines the -D and -U flags amount to (command_line_source)
    unsigned _command_lines = 0;         // its number of lines, which come first in every in-memory file
    std::string _key;                    // the cache's key; empty when the cache is off (cache_key)
    std::vector<std::string> _contexts;  // the keys of Program::c_contexts, in the order the modules read them
    std::map<std::string, std::string> _files;  // every file a parse of this run read: the digest of what it read
    std::vector<std::pair<std::string, const std::string *>> _unsaved;  // name_unsaved_headers: names and texts
    std::unordered_map<const TagInfo *, size_t> _tag_ids{{nullptr, 0}};   // save_cache: each tag's index
    std::unordered_map<const SemType *, size_t> _type_ids{{nullptr, 0}};  // save_cache: each type's index
    Context *_out = nullptr;  // the entries of the file being read
    size_t _headers = 0;      // its number of header lines
    std::vector<unsigned> _starts;  // the line where each of its own preprocessor lines starts (context_source)
    CXFile _own_file = nullptr;     // the in-memory file, which holds its own `#define`s
    FileLines _lines_of;            // each file of the unit: the entry of the line whose `#include` first brought it
    FileLines _private_lines_of;    // each file: the lines whose header reaches it through private files
    std::unordered_map<CXFile, uint32_t> _own_directive_of;  // each file an own `#include` first brought: its index
    bool _strict = false;                                    // the unit is read with strict visibility
    bool _assert_read = false;  // Program::c_assert_file is set (record)
    std::unordered_map<std::string, TagInfo *> _tags;  // by USR, the same in every unit, and a definition's place
    std::unordered_map<std::string, std::vector<CPlace>> _definitions;  // each USR's definitions read (tag_of)
    std::vector<TagInfo *> _tag_list{nullptr};  // the header cache's tags by index, read or written
    std::unordered_map<std::string, MacroAnswer> _answers;  // this run's, by the question's digest
    std::map<std::string, std::string> _encoded;  // each answer of this run as save_answers writes it, "" if not kept
    std::unordered_map<std::string, std::string> _cached;  // the answers load_answers read, as save_answers wrote them
    bool _asked = false;                          // this run asked a question the cache did not answer
    CXIndex _question_index = nullptr;            // the parse of the last question's C file (question_unit)
    CXTranslationUnit _question = nullptr;
    std::string _question_key;                     // its context's key
    bool _question_warnings = false;               // it was parsed with RETURNS_FLAGS
    std::vector<TagInfo *> _question_tags;         // the Cove tags of the question being read, which tag_of returns
    std::unordered_map<std::string, std::vector<Comment>> _comments;  // each file's by name, once a run (comments_of)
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
 * `clang_visitChildren`'s callback: append each macro a file defines to the `std::vector<CXCursor>` in `macros`, a
 * `-D` flag's included (command_line_source). A built-in or predefined macro has no file, so read_declaration never
 * uses its type.
 */
CXChildVisitResult visit_macro_name(CXCursor cursor, CXCursor /*parent*/, CXClientData macros) {
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr, nullptr);

    if (clang_getCursorKind(cursor) == CXCursor_MacroDefinition && file != nullptr) {
        static_cast<std::vector<CXCursor> *>(macros)->push_back(cursor);
    }

    return CXChildVisit_Continue;
}

/**
 * The shape of the macro `cursor`, from its tokens: function-like when a `(` follows its name directly, then the
 * parameters to the first `)`, each an identifier or `...` between commas, then its replacement list, whose
 * identifiers other than the parameters are its uses, and whose `##` operators paste the operands around them; its
 * definition is the file's text from its name to its last token. A macro without a file, a built-in or predefined one,
 * has no tokens, and libclang's clang_Cursor_isMacroFunctionLike answers for it.
 */
MacroShape macro_shape(CXCursor cursor) {
    CXTranslationUnit unit = clang_Cursor_getTranslationUnit(cursor);
    CXToken *tokens = nullptr;
    unsigned count = 0;
    clang_tokenize(unit, clang_getCursorExtent(cursor), &tokens, &count);
    std::vector<std::string> text;
    std::vector<CXTokenKind> kinds;
    std::vector<unsigned> offsets;
    CXFile file = nullptr;

    for (unsigned i = 0; i < count; i++) {
        text.push_back(take(clang_getTokenSpelling(unit, tokens[i])));
        kinds.push_back(clang_getTokenKind(tokens[i]));
        offsets.push_back(0);
        clang_getSpellingLocation(clang_getTokenLocation(unit, tokens[i]), &file, nullptr, nullptr, &offsets.back());
    }

    clang_disposeTokens(unit, tokens, count);
    MacroShape shape;
    size_t size = 0;
    const char *contents = count > 0 && file != nullptr ? clang_getFileContents(unit, file, &size) : nullptr;
    size_t end = count > 0 ? offsets.back() + text.back().size() : 0;
    std::string written = contents == nullptr ? "" : std::string(contents + offsets[0], end - offsets[0]);

    // On one line, as C reads it: a backslash-newline joins its lines (C23 5.1.1.2), and any other newline is in a
    // comment; a carriage return before a newline is whitespace.
    std::erase(written, '\r');

    for (size_t i = 0; i < written.size(); i++) {
        bool joined = written[i] == '\\' && i + 1 < written.size() && written[i + 1] == '\n';
        shape.definition += joined ? "" : written[i] == '\n' ? " " : std::string(1, written[i]);
        i += joined ? 1 : 0;
    }

    shape.function_like = count == 0 ? clang_Cursor_isMacroFunctionLike(cursor) != 0
                                     : count > 1 && text[1] == "(" && offsets[1] == offsets[0] + text[0].size();
    auto close_at = shape.function_like ? std::ranges::find(text, ")") : text.begin();
    auto close = static_cast<size_t>(close_at - text.begin());  // the token before the replacement list
    std::vector<std::string> parameters(text.begin() + std::min<ptrdiff_t>(2, close_at - text.begin()), close_at);
    // A keyword too, which a macro may define; not a prefixed literal, as `L"a b"`.
    auto identifier = [&](size_t i) { return kinds[i] == CXToken_Identifier || kinds[i] == CXToken_Keyword; };
    bool listed = shape.function_like && close > 2 && close < text.size();  // after the name and `(`
    shape.parameters = listed ? static_cast<size_t>(std::count(text.begin(), close_at, ",")) + 1 : 0;
    shape.variadic = listed && text[close - 1] == "...";  // `...` or GNU's `args...`

    // A `##` operand that is a parameter is the argument as written, `#<index>` (C23 6.10.5.3).
    auto operand = [&](size_t i) {
        auto named = std::ranges::find(parameters, text[i]);
        bool rest = text[i] == "__VA_ARGS__" && shape.variadic;
        size_t index = rest ? shape.parameters - 1 : static_cast<size_t>(std::count(parameters.begin(), named, ","));

        return named != parameters.end() || rest ? "#" + std::to_string(index) : text[i];
    };
    std::string open;  // the brackets of the replacement list still open, innermost last

    for (size_t i = close + 1; i < text.size(); i++) {
        size_t closes = text[i].size() == 1 ? std::string_view(")]}").find(text[i][0]) : std::string_view::npos;

        if (identifier(i) && std::ranges::find(parameters, text[i]) == parameters.end()) {
            shape.uses.push_back(text[i]);
            bool member = i > close + 1 && (text[i - 1] == "." || text[i - 1] == "->");
            bool pasted = (i > close + 1 && text[i - 1] == "##") || (i + 1 < text.size() && text[i + 1] == "##");

            if (!member && !pasted) {
                shape.lookups.push_back(text[i]);
            }
        }

        if (text[i] == "##" && i > close + 1 && i + 1 < text.size()) {
            bool chained = i >= close + 3 && text[i - 2] == "##";  // `a ## b ## c`: b's `##` pastes onto a's result
            shape.pastes.emplace_back(chained ? "##" : operand(i - 1), operand(i + 1));
        }

        if (text[i] == "(" || text[i] == "[" || text[i] == "{") {
            open += text[i];
        } else if (closes != std::string_view::npos && shape.balanced) {
            shape.balanced = !open.empty() && open.back() == "([{"[closes];
            open = shape.balanced ? open.substr(0, open.size() - 1) : open;
        }
    }

    shape.balanced = shape.balanced && open.empty();

    if (!shape.function_like) {
        return shape;
    }

    int depth = 0;
    size_t closes = text.size();  // where the group that opens the replacement list closes

    for (size_t i = close + 1; i < text.size() && closes == text.size(); i++) {
        depth += static_cast<int>(text[i] == "(") - static_cast<int>(text[i] == ")");
        closes = depth == 0 ? i : closes;
    }

    // No C declaration and no type name starts with `(`, so such a macro's call is an expression (spec 2.4).
    shape.parenthesized = close + 1 >= text.size() || (text[close + 1] == "(" && closes + 1 == text.size());

    return shape;
}

/**
 * `clang_visitChildren`'s callback: append each probe variable, address probe, probe typedef and gone probe to the
 * `std::vector<CXCursor>` in `probes`.
 */
CXChildVisitResult visit_probe(CXCursor cursor, CXCursor /*parent*/, CXClientData probes) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    std::string name = take(clang_getCursorSpelling(cursor));

    bool variable = name.starts_with(PROBE_PREFIX) || name.starts_with(ADDRESS_PROBE_PREFIX) ||
                    name.starts_with(GONE_PROBE_PREFIX);

    if ((kind == CXCursor_VarDecl && variable) || (kind == CXCursor_TypedefDecl && name.starts_with(TYPE_PROBE_PREFIX))) {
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
 * The value clang's constant evaluator gives `probe`, a valid probe variable of integer type: its macro's value (spec
 * 7.13). Nullopt when the expansion is no integer constant, or wider than libclang's results, which hold 64 bits.
 */
std::optional<WideInt> probe_value(CXCursor probe) {
    constexpr long long EVALUATED_BYTES = 8;  // the `long long` clang_EvalResult_getAsLongLong returns

    if (clang_Type_getSizeOf(clang_getCursorType(probe)) > EVALUATED_BYTES) {
        return std::nullopt;
    }

    CXEvalResult result = clang_Cursor_Evaluate(probe);
    std::optional<WideInt> value;

    if (result != nullptr && clang_EvalResult_getKind(result) == CXEval_Int) {
        value = clang_EvalResult_isUnsignedInt(result) != 0 ? WideInt{clang_EvalResult_getAsUnsigned(result)}
                                                             : WideInt{clang_EvalResult_getAsLongLong(result)};
    }

    if (result != nullptr) {
        clang_EvalResult_dispose(result);
    }

    return value;
}

/**
 * The value of the enumeration constant `constant`, read as its enum's integer type is signed or not (spec 7.13);
 * nullopt for a 128-bit type, as libclang's values hold 64 bits.
 */
std::optional<WideInt> enum_constant_value(CXCursor constant) {
    CXTypeKind integer = clang_getCanonicalType(clang_getEnumDeclIntegerType(clang_getCursorSemanticParent(constant))).kind;

    if (integer == CXType_Int128 || integer == CXType_UInt128) {
        return std::nullopt;
    }

    // CXTypeKind lists `bool` and the unsigned integer kinds together, from CXType_Bool to CXType_UInt128.
    bool is_unsigned = integer >= CXType_Bool && integer <= CXType_UInt128;

    return is_unsigned ? WideInt{clang_getEnumConstantDeclUnsignedValue(constant)}
                       : WideInt{clang_getEnumConstantDeclValue(constant)};
}

/** A CName::constant as the header cache writes it: its value in decimal, or `-` for none (read_constant). */
std::string constant_text(std::optional<WideInt> constant) {
    return constant.has_value() ? decimal_text(*constant) : "-";
}

/** Read a CName::constant that constant_text wrote. */
std::optional<WideInt> read_constant(std::istream &in) {
    std::string word;
    in >> word;

    if (word == "-") {
        return std::nullopt;
    }

    // constant_text wrote a `long long` or an `unsigned long long`.
    bool negative = word.starts_with('-');
    unsigned long long magnitude = std::stoull(negative ? word.substr(1) : word);

    return negative ? -WideInt{magnitude} : WideInt{magnitude};
}

/** Marker `i` of a role probe, `__cove_arg_0__`. */
std::string argument_marker(size_t i) {
    return std::string(ARGUMENT_MARKER) + std::to_string(i) + "__";
}

/**
 * The C that starts a role probe's text, on one line: `struct __cove_of_<k> { char __cove_none__; };` for each `k`
 * below `pieces`, the largest piece count of its probes, so that any member a probe names in one is reported.
 */
std::string marker_structs(size_t pieces) {
    std::string text;

    for (size_t k = 0; k < pieces; k++) {
        text += "struct " + std::string(MARKER_STRUCT) + std::to_string(k) + " { char __cove_none__; }; ";
    }

    return text + "\n";
}

/** `roles` as the caches write them: a word per role, `v`, `t`, `o`, `?` or `m<base>`, joined by `,`; `-` for none. */
std::string role_word(const std::vector<MacroRole> &roles) {
    std::string word;

    for (const MacroRole &role : roles) {
        word += (word.empty() ? "" : ",") + std::string(1, "vtmo?"[role.kind]) +
                (role.kind == MacroRole::Member ? std::to_string(role.base) : "");
    }

    return word.empty() ? "-" : word;
}

/** The roles role_word wrote as `word`. */
std::vector<MacroRole> read_role_word(const std::string &word) {
    std::vector<MacroRole> roles;
    std::istringstream in(word == "-" ? "" : word);

    for (std::string part; std::getline(in, part, ',');) {
        auto kind = static_cast<MacroRole::Kind>(std::string_view("vtmo?").find(part[0]));
        roles.push_back({kind, static_cast<uint8_t>(kind == MacroRole::Member ? std::stoul(part.substr(1)) : 0)});
    }

    return roles;
}

/**
 * `uses`, CName::uses or a list of keys such as CName::references, as the caches write it: comma-separated, a tag key's
 * space as `:`, `-` for none.
 */
std::string uses_word(const std::vector<std::string> &uses) {
    std::string word;

    for (const std::string &name : uses) {
        word += (word.empty() ? "" : ",") + name;
    }

    std::ranges::replace(word, ' ', ':');

    return word.empty() ? "-" : word;
}

/** The uses uses_word wrote as `word`. */
std::vector<std::string> read_uses_word(const std::string &word) {
    std::vector<std::string> uses;
    std::istringstream in(word == "-" ? "" : word);

    for (std::string name; std::getline(in, name, ',');) {
        std::ranges::replace(name, ':', ' ');
        uses.push_back(name);
    }

    return uses;
}

/** A doc comment's range as the header cache writes it: `line:col:end_line:end_col`, `-` for none. */
std::string range_word(const TextRange &range) {
    return range.line == 0 ? "-"
                           : std::to_string(range.line) + ':' + std::to_string(range.col) + ':' +
                                 std::to_string(range.end_line) + ':' + std::to_string(range.end_col);
}

/** The range range_word wrote as `word`. */
TextRange read_range_word(const std::string &word) {
    TextRange range;
    char colon = 0;
    std::istringstream(word) >> range.line >> colon >> range.col >> colon >> range.end_line >> colon >> range.end_col;

    return word == "-" ? TextRange{} : range;
}

/** A referenced declaration's key: `struct tm` for a named tag, else its spelling; empty for an anonymous tag. */
std::string reference_key(CXCursor declaration) {
    CXCursorKind kind = clang_getCursorKind(declaration);
    std::string name = take(clang_getCursorSpelling(declaration));
    std::optional<TagKind> tag = kind == CXCursor_StructDecl ? std::optional(TagKind::Struct)
                                 : kind == CXCursor_UnionDecl ? std::optional(TagKind::Union)
                                 : kind == CXCursor_EnumDecl  ? std::optional(TagKind::Enum)
                                                              : std::nullopt;

    if (!tag) {
        return name;
    }

    return clang_Cursor_isAnonymous(declaration) != 0 || name.empty() ? "" : c_tag_key(*tag, name);
}

/** `clang_visitChildren`'s callback: hand the declaration of each DeclRefExpr and TypeRef, at any depth, to `found`. */
CXChildVisitResult visit_referencing(CXCursor cursor, CXCursor /*parent*/, CXClientData found) {
    CXCursorKind kind = clang_getCursorKind(cursor);

    if (kind == CXCursor_DeclRefExpr || kind == CXCursor_TypeRef) {
        (*static_cast<std::function<void(CXCursor)> *>(found))(clang_getCursorReferenced(cursor));
    }

    return CXChildVisit_Recurse;
}

/**
 * Call `found` with the declaration each DeclRefExpr and TypeRef under `root` references, at any depth
 * (clang_getCursorReferenced).
 */
void visit_references(CXCursor root, std::function<void(CXCursor)> found) {
    clang_visitChildren(root, visit_referencing, &found);
}

/** `pastes`, CName::pastes, as the header cache writes it: each operand as its length, `:` and its text; `-` for none. */
std::string pastes_word(const std::vector<std::pair<std::string, std::string>> &pastes) {
    std::string word;

    for (const auto &[left, right] : pastes) {
        word += std::to_string(left.size()) + ":" + left + std::to_string(right.size()) + ":" + right;
    }

    return word.empty() ? "-" : word;
}

/** The pastes pastes_word wrote as `word`. */
std::vector<std::pair<std::string, std::string>> read_pastes_word(const std::string &word) {
    std::vector<std::pair<std::string, std::string>> pastes;
    std::vector<std::string> operands;

    for (size_t at = 0; word != "-" && at < word.size();) {
        size_t colon = word.find(':', at);
        size_t size = std::stoul(word.substr(at, colon - at));
        operands.push_back(word.substr(colon + 1, size));
        at = colon + 1 + size;
    }

    for (size_t i = 0; i + 1 < operands.size(); i += 2) {
        pastes.emplace_back(operands[i], operands[i + 1]);
    }

    return pastes;
}

/**
 * The role probe numbered `index` of a call of `probe.callee` (spec 2.4): three functions, one per line, that call it
 * with a marker per piece that has tokens, and none for an empty piece, the markers being undeclared in the first,
 * values of their marker structs in the second and those structs' typedefs in the third (read_roles).
 */
std::string role_probes(const RoleProbe &probe, size_t index) {
    std::string call = probe.callee + "(";
    std::string values;
    std::string types;

    for (size_t i = 0; i < probe.shape.size(); i++) {
        std::string marker = probe.shape[i] == 'a' ? argument_marker(i) : "";
        std::string of = "struct " + std::string(MARKER_STRUCT) + std::to_string(i) + " " + marker + "; ";
        call += (i > 0 ? ", " : "") + marker;
        values += marker.empty() ? "" : "extern " + of;
        types += marker.empty() ? "" : "typedef " + of;
    }

    std::string name = "void __cove_roles_" + std::to_string(index) + "_";
    call += ");";

    return name + "0(void) { " + call + " }\n" + name + "1(void) { " + values + "{ " + call + " } }\n" + name +
           "2(void) { " + types + "{ " + call + " } }\n";
}

/**
 * The role of each piece of each of `probes`, whose text role_probes wrote after a `#line 1` naming `file` and the
 * marker structs, read from the errors libclang reports on its lines (spec 2.4). libclang gives no other record of how
 * an expansion looks a name up: a reference to a declared marker is lost where the expansion is invalid with it, so
 * the errors at undeclared or mismatched markers, which C reports whatever follows, are read, each by the fixed text
 * of its diagnostic in libclang 18, the version Cove links. A marker that is undeclared where C looks it up as an
 * ordinary identifier is a type (`unknown type name`) or a value (`use of undeclared identifier`, `call to undeclared
 * function`, or as a typedef `unexpected type name`); one that a marker struct lacks as a member is a member of that
 * argument; any other is not looked up. A callee libclang does not know gives Unknown roles.
 */
std::vector<std::vector<MacroRole>> read_roles(CXTranslationUnit unit, std::string_view file,
                                               const std::vector<RoleProbe> &probes) {
    std::vector<std::vector<MacroRole>> roles;
    std::vector<bool> unknown(probes.size(), false);

    for (const RoleProbe &probe : probes) {
        roles.emplace_back(probe.shape.size(), MacroRole{MacroRole::Other});
    }

    // clang_getNumDiagnostics builds the diagnostics again on each call when they hold notes, so it is called once.
    for (unsigned d = 0, count = clang_getNumDiagnostics(unit); d < count; ++d) {
        CXDiagnostic diagnostic = clang_getDiagnostic(unit, d);
        CXString name;
        unsigned line = 0;
        clang_getPresumedLocation(clang_getDiagnosticLocation(diagnostic), &name, &line, nullptr);
        std::string text = take(clang_getDiagnosticSpelling(diagnostic));
        bool error = clang_getDiagnosticSeverity(diagnostic) >= CXDiagnostic_Error;
        clang_disposeDiagnostic(diagnostic);
        size_t p = (line - ROLE_PROBES_START) / ROLE_VIEWS;
        unsigned view = (line - ROLE_PROBES_START) % ROLE_VIEWS;
        size_t open = text.find('\'');
        size_t close = open != std::string::npos ? text.find('\'', open + 1) : std::string::npos;

        if (!error || take(name) != file || line < ROLE_PROBES_START || p >= probes.size() ||
            close == std::string::npos) {
            continue;
        }

        std::string kind = text.substr(0, open);
        std::string quoted = text.substr(open + 1, close - open - 1);
        bool undeclared =
            view == 0 && (kind == "use of undeclared identifier " || kind == "call to undeclared function ");
        unknown[p] = unknown[p] || (undeclared && quoted == probes[p].callee);

        for (size_t i = 0; i < probes[p].shape.size(); i++) {
            size_t base = text.find(MARKER_STRUCT, close);
            MacroRole &role = roles[p][i];

            if (quoted != argument_marker(i)) {
                continue;
            }

            if (view == 0 && kind == "unknown type name ") {
                role = {MacroRole::Type};
            } else if ((undeclared || (view == 2 && kind == "unexpected type name ")) && role.kind != MacroRole::Type) {
                role = {MacroRole::Value};
            } else if (view > 0 && kind == "no member named " && base != std::string::npos &&
                       role.kind == MacroRole::Other) {
                role = {MacroRole::Member, static_cast<uint8_t>(std::stoul(text.substr(base + MARKER_STRUCT.size())))};
            }
        }
    }

    for (size_t p = 0; p < probes.size(); p++) {
        if (unknown[p]) {
            std::ranges::fill(roles[p], MacroRole{MacroRole::Unknown});
        }
    }

    return roles;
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

/** `clang_getInclusions`' callback: hand each file and the in-memory file's line that included it to `reader`. */
void visit_inclusion(CXFile file, CXSourceLocation *stack, unsigned depth, CXClientData reader);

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

void visit_inclusion(CXFile file, CXSourceLocation *stack, unsigned depth, CXClientData reader) {
    if (depth > 0) {  // depth 0 is the in-memory file; the bottom of the stack is one of its `#include` lines
        unsigned line = 0;
        clang_getFileLocation(stack[depth - 1], nullptr, &line, nullptr, nullptr);
        static_cast<HeaderReader *>(reader)->note_inclusion(file, line);
    }
}

void HeaderReader::note_inclusion(CXFile file, unsigned line) {
    unsigned header_line = line - _command_lines;  // no `#include` is a command-line line

    if (header_line <= _headers * LINES_PER_HEADER) {
        _lines_of.try_emplace(file, std::vector<size_t>{header_line / LINES_PER_HEADER - 1});
    } else if (_lines_of.try_emplace(file, std::vector<size_t>{_headers + OWN_INCLUDES}).second) {
        _own_directive_of.emplace(file, directive_at(line));
    }
}

/** The index of the module's own preprocessor line that `line` of the in-memory file belongs to (context_source). */
uint32_t HeaderReader::directive_at(unsigned line) const {
    auto after = std::ranges::upper_bound(_starts, line);

    return after == _starts.begin() ? 0 : static_cast<uint32_t>(after - _starts.begin() - 1);
}

void HeaderReader::read_declaration(CXCursor cursor) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    std::string name = take(clang_getCursorSpelling(cursor));
    CXFile file = nullptr;
    unsigned line = 0;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, &line, nullptr, nullptr);

    // A macro of a file is recorded by the places it takes effect from (read_macros); a built-in or predefined one,
    // which every module's C sees, here.
    if (kind == CXCursor_MacroDefinition) {
        if (file == nullptr) {
            _program.c_macros.insert(name);
            record(cursor, kind, name, _program.predefined_macros, 0);
        }

        return;
    }

    uint32_t directive = 0;  // 1 + the index of the module's own line that brings it (CName::directive)
    std::vector<CDeclarations *> entries = entries_of(file, line, name, directive);

    if (kind == CXCursor_StructDecl || kind == CXCursor_UnionDecl || kind == CXCursor_EnumDecl) {
        // A struct that nothing else names, such as `struct tm` before any function uses it, still gets its members.
        // C gives the constants of an enum and the tags nested in a struct file scope.
        TagInfo &tag = tag_of(cursor);

        for (CDeclarations *entry : entries) {
            if (tag.name == c_tag_key(tag.kind, name)) {
                entry->tags.emplace(tag.name, CTag{directive, &tag});
            }
        }

        clang_visitChildren(cursor, visit_declaration, this);
    } else {
        for (CDeclarations *entry : entries) {
            record(cursor, kind, name, *entry, directive);
        }
    }
}

/**
 * The entries of the file being read that a declaration of `name` in `file`, on `line`, belongs to, with in `directive`
 * 1 + the index of the module's own preprocessor line that brings it, or 0 (CName::directive).
 */
std::vector<CDeclarations *> HeaderReader::entries_of(CXFile file, unsigned line, const std::string &name,
                                                      uint32_t &directive) {
    // A name reserved for the implementation (C23 7.1.3), such as `__off_t`, is recorded for the line that first
    // brought its file, also with strict visibility: drop_unlisted leaves it out unless the module lists it, and a
    // listed name may come from any header its own headers include (spec 2.4).
    const FileLines &lines_of = _strict && !name.starts_with("__") ? _private_lines_of : _lines_of;
    auto lines = lines_of.find(file);
    auto first = _lines_of.find(file);
    auto own = _own_directive_of.find(file);
    std::vector<CDeclarations *> entries;

    if (file != nullptr && file == _own_file && line <= _command_lines) {
        entries = {&_out->names.at(_headers + COMMAND_LINE)};
    } else if (file != nullptr && file == _own_file) {
        entries = {&_out->names.at(_headers + OWN_DEFINES)};
        directive = directive_at(line) + 1;
    } else if (own != _own_directive_of.end()) {
        entries = {&_out->names.at(_headers + OWN_INCLUDES)};
        directive = own->second + 1;
    } else if (lines != lines_of.end()) {
        for (size_t entry : lines->second) {
            entries.push_back(&_out->names.at(entry));
        }
    } else if (first != _lines_of.end()) {
        entries = {&_out->hidden.at(first->second.front())};  // strict visibility: a file no line makes visible
    }

    return entries;
}

/**
 * Add the typedef, function, variable, enumeration constant or macro `cursor` declares as `name` to `out`. At the first
 * macro `assert` of a system header, set `Program::c_assert_file` too, which parses `#include <assert.h>` (assert_file).
 *
 * @param directive - 1 + the index of the module's own preprocessor line that brings it, or 0 (CName::directive).
 * @param probes - a macro's: what the probes at the place it is recorded for say of it; none for a predefined one.
 * @param known - a macro's shape, when read already (macro_shape).
 */
void HeaderReader::record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out,
                          uint32_t directive, const MacroProbes *probes, const MacroShape *known) {
    CName *c = nullptr;

    if (kind == CXCursor_TypedefDecl) {
        c = &(out.typedefs[name] = CName{.type = convert(clang_getTypedefDeclUnderlyingType(cursor)),
                                         .kind = CKind::Typedef});
        c->type_place = type_place_of(clang_getTypedefDeclUnderlyingType(cursor));
    } else if (kind == CXCursor_FunctionDecl || kind == CXCursor_VarDecl || kind == CXCursor_EnumConstantDecl) {
        bool function = kind == CXCursor_FunctionDecl;
        CXType type = clang_getCursorType(cursor);
        CKind value = function ? CKind::Function : kind == CXCursor_VarDecl ? CKind::Variable : CKind::Constant;
        c = &(out.values[name] = CName{convert(type), function && is_must_use(cursor), value});
        c->type_place = type_place_of(function ? clang_getResultType(type) : type);
        c->internal = kind != CXCursor_EnumConstantDecl && clang_getCursorLinkage(cursor) == CXLinkage_Internal;

        if (kind == CXCursor_EnumConstantDecl) {
            c->constant = enum_constant_value(cursor);
            c->enum_type = convert(clang_getCursorType(clang_getCursorSemanticParent(cursor)));
        }
    } else if (kind == CXCursor_MacroDefinition) {
        const MacroProbes none;
        const MacroProbes &found = probes != nullptr ? *probes : none;
        const SemType *type = found.type_name != nullptr ? found.type_name
                              : found.type != nullptr    ? found.type
                                                         : _types.unknown();
        c = &(out.macros[name] = CName{.type = type, .kind = CKind::Macro, .addressable = found.addressable});
        MacroShape shape = known != nullptr ? *known : macro_shape(cursor);
        c->function_like = shape.function_like;
        c->params = static_cast<uint8_t>(shape.parameters - (shape.variadic ? 1 : 0));
        c->variadic = shape.variadic;
        c->parenthesized = shape.parenthesized;
        c->names_type = found.type_name != nullptr;
        c->uses = std::move(shape.uses);
        c->lookups = std::move(shape.lookups);
        c->constant = found.constant;
        c->roles = found.roles;
        c->references = found.references;
        c->effects = found.effects;
        c->definition = std::move(shape.definition);
        c->pastes = std::move(shape.pastes);
    }

    if (c == nullptr) {
        return;
    }

    c->directive = directive;
    c->system = clang_Location_isInSystemHeader(clang_getCursorLocation(cursor)) != 0;
    CPlace place = place_of(cursor);
    c->command_line = place.file == _path && place.line <= _command_lines;

    // Whether a system header's `assert` is the C implementation's needs the file of `<assert.h>`'s (spec 7.4).
    if (c->kind == CKind::Macro && c->system && name == "assert" && !_assert_read) {
        _assert_read = true;
        _program.c_assert_file = assert_file();
    }

    // A macro of the module's own has no place in a header; cove check --index places it in the module's file.
    if (place.file != _path) {
        CXSourceRange extent = clang_getCursorExtent(cursor);
        clang_getExpansionLocation(clang_getRangeStart(extent), nullptr, &c->first_line, nullptr, nullptr);
        clang_getExpansionLocation(clang_getRangeEnd(extent), nullptr, &c->last_line, nullptr, nullptr);
        c->file = std::move(place.file);
        c->line = place.line;
        c->col = place.col;
        c->doc = documented(cursor, c->last_line);
    }
}

/**
 * The comments of the file `cursor` is in, where its macro expansion puts it, from libclang's tokens, which hold them,
 * once per file this run reads: each with whether only blanks stand before it and after it on its lines.
 */
const std::vector<Comment> &HeaderReader::comments_of(CXCursor cursor) {
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr, nullptr);
    auto [found, is_new] = _comments.try_emplace(file != nullptr ? take(clang_getFileName(file)) : "");
    CXTranslationUnit unit = clang_Cursor_getTranslationUnit(cursor);
    size_t size = 0;
    const char *text = is_new && file != nullptr ? clang_getFileContents(unit, file, &size) : nullptr;

    if (text == nullptr) {
        return found->second;
    }

    std::string_view bytes(text, size);
    auto blank = [&bytes](size_t from, size_t to) {
        return bytes.substr(from, to - from).find_first_not_of(" \t\f\v") == std::string_view::npos;
    };
    CXSourceRange whole = clang_getRange(clang_getLocationForOffset(unit, file, 0),
                                         clang_getLocationForOffset(unit, file, static_cast<unsigned>(size)));
    CXToken *tokens = nullptr;
    unsigned count = 0;
    clang_tokenize(unit, whole, &tokens, &count);

    for (unsigned i = 0; i < count; i++) {
        if (clang_getTokenKind(tokens[i]) != CXToken_Comment) {
            continue;
        }

        CXSourceRange extent = clang_getTokenExtent(unit, tokens[i]);
        Comment comment;
        unsigned start = 0;
        unsigned end = 0;
        TextRange &range = comment.range;
        clang_getSpellingLocation(clang_getRangeStart(extent), nullptr, &range.line, &range.col, &start);
        clang_getSpellingLocation(clang_getRangeEnd(extent), nullptr, &range.end_line, &range.end_col, &end);
        size_t line_start = start == 0 ? 0 : bytes.rfind('\n', start - 1) + 1;  // npos + 1 is 0
        comment.line_comment = bytes.substr(start, 2) == "//";
        comment.alone_before = blank(line_start, start);
        comment.alone_after = blank(end, std::min(bytes.find('\n', end), size));
        found->second.push_back(comment);
    }

    clang_disposeTokens(unit, tokens, count);

    return found->second;
}

/** The doc comment of the declaration `cursor`, whose signature ends on line `signature` (doc_comment). */
TextRange HeaderReader::documented(CXCursor cursor, unsigned signature) {
    unsigned first = 0;
    clang_getExpansionLocation(clang_getRangeStart(clang_getCursorExtent(cursor)), nullptr, &first, nullptr, nullptr);

    return doc_comment(comments_of(cursor), first, signature);
}

/**
 * Add `file`, which `unit` read, to the files the cache lists, with the digest of the text libclang read, not of the
 * file as it is now, which may have been edited since.
 */
void HeaderReader::note_contents(CXTranslationUnit unit, CXFile file) {
    size_t size = 0;
    const char *text = clang_getFileContents(unit, file, &size);
    _files.emplace(take(clang_getFileName(file)), text == nullptr ? "" : text_digest(std::string_view(text, size)));
}

/** `clang_visitChildren`'s callback: append each child cursor to the `std::vector<CXCursor>` in `children`. */
CXChildVisitResult visit_child(CXCursor cursor, CXCursor /*parent*/, CXClientData children) {
    static_cast<std::vector<CXCursor> *>(children)->push_back(cursor);

    return CXChildVisit_Continue;
}

/** The children of `cursor` of kind `kind`. */
std::vector<CXCursor> children_of(CXCursor cursor, CXCursorKind kind) {
    std::vector<CXCursor> children;
    clang_visitChildren(cursor, visit_child, &children);
    std::erase_if(children, [kind](CXCursor child) { return clang_getCursorKind(child) != kind; });

    return children;
}

/**
 * True for a value question's address and null pointer probes, `__cove_address__` and `__cove_null__`, whose own `&`
 * and initialization are no use the expansion makes, so read_accesses and has_effects leave them out.
 */
bool probe_only(CXCursor cursor) {
    std::string name = take(clang_getCursorSpelling(cursor));

    return clang_getCursorKind(cursor) == CXCursor_VarDecl && (name == "__cove_address__" || name == "__cove_null__");
}

/**
 * True if evaluating the expression under `cursor` may do more than give its value, an `item` line's `effect`: a call,
 * an assignment, `++`, `--` or a read of a volatile object, a name's, a member's, an element's or a dereference's, not
 * `addressed`, past parentheses and `.`. C evaluates no operand of `alignof`, nor one of `sizeof` but a variable-length
 * array's, which alone makes it no integer constant, nor a `_Generic`'s controlling expression (C23 6.5.1.1,
 * 6.5.3.4), which are left out, as are a value question's own probes (probe_only); a `_Generic`'s associations all
 * count, as libclang's cursors do not say which it selects.
 */
bool has_effects(CXCursor cursor, bool addressed = false) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    CXUnaryOperatorKind unary = kind == CXCursor_UnaryOperator ? clang_getCursorUnaryOperatorKind(cursor)
                                                               : CXUnaryOperator_Invalid;
    bool stores = kind == CXCursor_CompoundAssignOperator || unary == CXUnaryOperator_PreInc ||
                  unary == CXUnaryOperator_PostInc || unary == CXUnaryOperator_PreDec ||
                  unary == CXUnaryOperator_PostDec ||
                  (kind == CXCursor_BinaryOperator && clang_getCursorBinaryOperatorKind(cursor) == CXBinaryOperator_Assign);
    bool lvalue = kind == CXCursor_DeclRefExpr || kind == CXCursor_MemberRefExpr || kind == CXCursor_ArraySubscriptExpr ||
                  unary == CXUnaryOperator_Deref;

    if (probe_only(cursor)) {
        return false;
    }

    if (kind == CXCursor_CallExpr || stores ||
        (lvalue && !addressed && clang_isVolatileQualifiedType(clang_getCursorType(cursor)) != 0)) {
        return true;
    }

    std::vector<CXCursor> children;
    clang_visitChildren(cursor, visit_child, &children);
    size_t first = kind == CXCursor_GenericSelectionExpr ? 1 : 0;  // the controlling expression
    bool dot = kind == CXCursor_MemberRefExpr && !children.empty() &&
               clang_getCursorType(children.front()).kind != CXType_Pointer;  // `.`, not `->`, which reads the pointer
    bool passes = unary == CXUnaryOperator_AddrOf || (kind == CXCursor_ParenExpr && addressed) || (dot && addressed);
    CXEvalResult constant = kind == CXCursor_UnaryExpr ? clang_Cursor_Evaluate(cursor) : nullptr;  // sizeof, alignof

    if (constant != nullptr) {
        clang_EvalResult_dispose(constant);

        return false;
    }

    return std::any_of(children.begin() + static_cast<std::ptrdiff_t>(std::min(first, children.size())), children.end(),
                       [passes](CXCursor child) { return has_effects(child, passes); });
}

/**
 * The `#include` directives of `unit` (visit_include_directive), each file named as the unit's locations name it
 * (_lines_of): an include directive names its file by the include's spelling, a file `--unsaved` gives by the path read
 * in its place (unsaved_c_files), one file, which the unit's locations name as the latter.
 */
IncludeGraph HeaderReader::include_graph(CXTranslationUnit unit) const {
    IncludeGraph includes;
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_include_directive, &includes);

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

    for (std::vector<CXFile> &files : includes | std::views::values) {
        for (CXFile &file : files) {
            auto found = by_id.find(id_of(file));
            file = found != by_id.end() ? found->second : file;
        }
    }

    return includes;
}

/**
 * Give each file of the parse the lines of `imports` whose header reaches it through private files only (strict
 * visibility, spec 2.4). Every `#include` counts, also one a guard skips, so the order of the lines does not matter.
 */
void HeaderReader::attribute_files_strictly(IncludeGraph &includes, const std::vector<CHeaderLine> &lines) {
    // The in-memory file includes one header per line of `lines`, in order, then those of the module's own lines; a
    // copy, as the walk inserts into the map.
    std::vector<CXFile> headers = includes[_own_file];

    for (size_t line = 0; line < lines.size() && line < headers.size(); ++line) {
        std::vector<CXFile> pending{headers[line]};

        while (!pending.empty()) {
            CXFile file = pending.back();
            pending.pop_back();
            std::vector<size_t> &reaching = _private_lines_of[file];

            // Lines are walked in order, so a file this line already reached has it last.
            if (!reaching.empty() && reaching.back() == line) {
                continue;
            }

            reaching.push_back(line);

            for (CXFile included : includes[file]) {
                if (is_private(included, lines[line].import->header)) {
                    pending.push_back(included);
                }
            }
        }
    }
}

/** The file of `cursor`'s place, where its macro expansion puts it, or null. */
CXFile file_of(CXCursor cursor) {
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr, nullptr);

    return file;
}

/**
 * The files of the macro `definition` and of the definitions its replacement list reaches through CName::uses, at any
 * depth, of each name in `definitions`.
 */
std::vector<CXFile> macro_files(CXCursor definition,
                                const std::unordered_map<std::string, std::vector<CXCursor>> &definitions) {
    std::vector<CXFile> files{file_of(definition)};
    std::vector<std::string> pending = macro_shape(definition).uses;
    std::set<std::string> seen;

    while (!pending.empty()) {
        std::string name = std::move(pending.back());
        pending.pop_back();
        auto found = seen.insert(name).second ? definitions.find(name) : definitions.end();

        for (CXCursor reached : found != definitions.end() ? found->second : std::vector<CXCursor>{}) {
            files.push_back(file_of(reached));
            std::ranges::copy(macro_shape(reached).uses, std::back_inserter(pending));
        }
    }

    return files;
}

/**
 * Fill Context::relies for the header lines of `lines` whose module is in the source root, and for the own `#include`s
 * of `module` when it is: the other lines whose files the files its headers reach rely on. A line's reach is every file
 * its headers include, at any depth, every `#include` counting, also one an include guard skips, as for strict
 * visibility. A declaration a file of the reach references, or a macro one expands, `#if` and `#ifdef` included, and
 * each macro that macro reaches through CName::uses, whose file lies outside the reach is relied on through the line
 * that first brought its file (_lines_of), since removing that line's import drops it from the C file.
 */
void HeaderReader::read_reliance(CXTranslationUnit unit, const Module &module, const std::vector<CHeaderLine> &lines,
                                 IncludeGraph &includes) {
    std::vector<CXFile> headers = includes[_own_file];  // one per line, then the own `#include`s
    std::vector<std::set<CXFile>> reach(lines.size() + 1);
    std::unordered_map<CXFile, std::vector<size_t>> owners;  // each file: the judged lines whose reach holds it
    _out->relies.assign(lines.size() + 1, {});

    for (size_t l = 0; l <= lines.size(); ++l) {
        bool judged = l < lines.size() ? lines[l].module->in_source_root : module.in_source_root;
        size_t first = std::min(l, headers.size());
        size_t last = l < lines.size() ? std::min(l + 1, headers.size()) : headers.size();
        std::vector<CXFile> pending(headers.begin() + static_cast<ptrdiff_t>(first),
                                    headers.begin() + static_cast<ptrdiff_t>(judged ? last : first));

        while (!pending.empty()) {
            CXFile file = pending.back();
            pending.pop_back();

            if (reach[l].insert(file).second) {
                owners[file].push_back(l);
                pending.insert(pending.end(), includes[file].begin(), includes[file].end());
            }
        }
    }

    std::vector<CXCursor> tops;
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_child, &tops);
    std::unordered_map<std::string, std::vector<CXCursor>> definitions;  // each macro's, by name

    for (CXCursor top : tops) {
        if (clang_getCursorKind(top) == CXCursor_MacroDefinition) {
            definitions[take(clang_getCursorSpelling(top))].push_back(top);
        }
    }

    // A file `from` of the reach relies on `files`: each outside a judged line's reach marks the line that brought it.
    auto rely = [&](CXFile from, const std::vector<CXFile> &files) {
        for (size_t l : owners[from]) {
            for (CXFile file : files) {
                auto brought = _lines_of.find(file);
                size_t k = brought != _lines_of.end() ? brought->second.front() : lines.size();

                if (!reach[l].contains(file) && k < lines.size() && k != l &&
                    std::ranges::count(_out->relies[l], k) == 0) {
                    _out->relies[l].push_back(static_cast<uint32_t>(k));
                }
            }
        }
    };

    for (CXCursor top : tops) {
        CXFile from = file_of(top);

        if (!owners.contains(from)) {
            continue;
        }

        if (clang_getCursorKind(top) == CXCursor_MacroExpansion) {
            rely(from, macro_files(clang_getCursorReferenced(top), definitions));
        } else if (clang_getCursorKind(top) != CXCursor_MacroDefinition) {
            visit_references(top, [&](CXCursor declaration) { rely(from, {file_of(declaration)}); });
        }
    }

    for (std::vector<uint32_t> &relied : _out->relies) {
        std::ranges::sort(relied);
    }
}

/** The marker context_source writes after the headers, `point` 0, and after the own preprocessor line `point - 1`. */
std::string point_marker(size_t point) {
    return "#define " + std::string(POINT_PREFIX) + std::to_string(point) + "__\n";
}

/** The point and macro of the probe `name`, which starts with `prefix`: `__cove_macro_3_SIZE` gives 3 and `SIZE`. */
PointName probe_place(const std::string &name, std::string_view prefix) {
    size_t end = name.find('_', prefix.size());

    return {std::stoul(name.substr(prefix.size(), end - prefix.size())), name.substr(end + 1)};
}

/** The macro an own preprocessor line defines, removes or restores: `#define X`, `#undef X`, `#pragma pop_macro("X")`. */
std::string changed_macro(std::string_view line) {
    std::string word = directive_name(line);
    size_t open = word == "pragma" && line.find("pop_macro") != std::string_view::npos ? line.find('"') : line.npos;
    size_t close = open != line.npos ? line.find('"', open + 1) : line.npos;

    return word == "define" || word == "undef" ? macro_name(line)
           : close != line.npos                ? std::string(line.substr(open + 1, close - open - 1))
                                               : "";
}

/**
 * The macros each point of the C file of `module` probes (spec 2.4), each by its last definition before the point:
 * at point 0, every macro of the command line and the headers; after an own `#include`, every macro defined so far;
 * after an own `#define`, `#undef` or `#pragma pop_macro` of a macro, that macro and each whose expansion reaches it
 * through the CName::uses of the definitions so far; after any other line, none. `points` is the number of points.
 */
std::vector<std::vector<ProbedMacro>> probed_macros(const std::vector<MacroDefinition> &definitions,
                                                    const Module &module, size_t points) {
    std::vector<std::string_view> lines;  // the text of each own preprocessor line
    std::map<std::string, std::pair<size_t, bool>> seen;  // each macro defined so far: its last definition, and whether
                                                          // an earlier one has other text, so the one in effect is
                                                          // to be told (probe_text)
    std::unordered_map<std::string, std::set<std::string>> users;  // each name: the macros whose expansion uses it
    std::vector<std::vector<ProbedMacro>> batches(points);
    size_t next = 0;

    for (const Token &token : module.tokens) {
        if (token.kind == TokenKind::Directive) {
            lines.push_back(token.text);
        }
    }

    for (size_t point = 0; point < points; ++point) {
        for (; next < definitions.size() && definitions[next].point <= point; ++next) {
            auto &[last, several] = seen.try_emplace(definitions[next].name, next, false).first->second;
            several = several || definitions[last].shape.definition != definitions[next].shape.definition;
            last = next;

            // Only an own `#define`, `#undef` or `#pragma pop_macro` needs the macros that reach a name.
            for (size_t i = 0; points > 1 && i < definitions[next].shape.uses.size(); i++) {
                users[definitions[next].shape.uses[i]].insert(definitions[next].name);
            }
        }

        std::string_view line = point > 0 && point <= lines.size() ? lines[point - 1] : "";
        bool every = point == 0 || directive_name(line) == "include";
        std::vector<std::string> pending{every ? "" : changed_macro(line)};
        std::set<std::string> names;

        for (auto macro = seen.begin(); every && macro != seen.end(); ++macro) {
            batches[point].push_back({macro->first, macro->second.first, macro->second.second});
        }

        while (!pending.empty()) {
            std::string name = std::move(pending.back());
            pending.pop_back();

            if (!name.empty() && names.insert(name).second) {
                pending.insert(pending.end(), users[name].begin(), users[name].end());
            }
        }

        for (const std::string &name : names) {
            if (auto found = seen.find(name); found != seen.end()) {
                batches[point].push_back({name, found->second.first, found->second.second});
            }
        }
    }

    return batches;
}

/** True for a function-like macro that a point's batch gives a role probe (probe_text). */
bool role_probed(const ProbedMacro &macro, const MacroShape &shape) {
    return shape.function_like && shape.parameters > 0 && shape.balanced && !macro.name.starts_with("__");
}

/**
 * The C file `source` with a batch of probes after each point marker, for each macro of the point's `batches`, under
 * `#ifdef`: for an object-like one, `static __auto_type __cove_macro_0_EOF = (EOF);`, `static __typeof__(&(EOF))
 * __cove_addr_0_EOF;`, which C's `&` makes valid exactly for a function designator or an lvalue that is no bit-field
 * (C23 6.5.3.2), and `typedef EOF __cove_type_0_EOF;`; for a function-like one with parameters whose name does not start
 * with `__`, a role probe (role_probes), numbered across the batches, after the marker structs. A replacement list that
 * does not balance its brackets gets neither, as it would swallow the probes after it. Under `#else`, a gone probe,
 * `static int __cove_gone_0_EOF;`. A macro with several definitions is expanded in the last one's form, by its value
 * probe or, for a function-like one, a call with empty arguments in a function after the batch, whose expansion tells
 * the definition in effect (read_probes).
 */
ProbeText probe_text(const std::string &source, const std::vector<MacroDefinition> &definitions,
                     const std::vector<std::vector<ProbedMacro>> &batches) {
    ProbeText probe;
    size_t pieces = 0;   // the largest piece count among the role probes
    unsigned lines = 1;  // the physical line after the text counted so far
    size_t counted = 0;  // the size of that text
    size_t at = 0;       // where the rest of `source` starts
    std::string reset = "#line 1 \"" + std::string(BATCH_FILE) + "\"\n";
    auto append = [&](const std::string &text) { probe.text += text; };
    auto next_line = [&] {  // the physical line the text appended next starts on
        lines += static_cast<unsigned>(std::count(probe.text.begin() + static_cast<ptrdiff_t>(counted), probe.text.end(), '\n'));
        counted = probe.text.size();

        return lines;
    };

    for (const ProbedMacro &macro : batches | std::views::join) {
        const MacroShape &shape = definitions[macro.last].shape;
        pieces = role_probed(macro, shape) ? std::max(pieces, shape.parameters) : pieces;
    }

    for (size_t point = 0; point < batches.size(); ++point) {
        std::string marker = point_marker(point);
        size_t end = source.find(marker, at) + marker.size();
        append(source.substr(at, end - at));
        at = end;
        std::vector<const ProbedMacro *> calls;  // the function-like macros with several definitions, after the batch

        if (point == 0) {
            append("#line 1 \"" + std::string(ROLES_FILE) + "\"\n" + marker_structs(pieces) + reset);
        }

        for (const ProbedMacro &macro : batches[point]) {
            const MacroShape &shape = definitions[macro.last].shape;
            std::string tag = std::to_string(point) + "_" + macro.name;
            append("#ifdef " + macro.name + "\n");

            if (!shape.function_like && shape.balanced) {
                if (macro.several) {
                    probe.expansions.emplace(next_line(), PointName{point, macro.name});
                }

                append("static __auto_type " + std::string(PROBE_PREFIX) + tag + " = (" + macro.name + ");\n");
                append("static __typeof__(&(" + macro.name + ")) " + std::string(ADDRESS_PROBE_PREFIX) + tag + ";\n");
                append("typedef " + macro.name + " " + std::string(TYPE_PROBE_PREFIX) + tag + ";\n");
            } else if (role_probed(macro, shape)) {
                size_t index = probe.calls.size();
                probe.calls.push_back({macro.name, std::string(shape.parameters, 'a')});
                probe.call_places.emplace_back(point, macro.name);
                append("#line " + std::to_string(ROLE_PROBES_START + index * ROLE_VIEWS) + " \"" +
                       std::string(ROLES_FILE) + "\"\n" + role_probes(probe.calls.back(), index) + reset);
            }

            append("#else\nstatic int " + std::string(GONE_PROBE_PREFIX) + tag + ";\n#endif\n");

            if (macro.several && shape.function_like && shape.balanced) {
                calls.push_back(&macro);
            }
        }

        for (const ProbedMacro *macro : calls) {
            size_t parameters = definitions[macro->last].shape.parameters;
            probe.expansions.emplace(next_line() + 1, PointName{point, macro->name});  // after its `#ifdef`
            append("#ifdef " + macro->name + "\nvoid __cove_call_" + std::to_string(point) + "_" + macro->name +
                   "(void) { " + macro->name + "(" + std::string(parameters > 0 ? parameters - 1 : 0, ',') +
                   "); }\n#endif\n");
        }
    }

    append(source.substr(at));

    return probe;
}

/**
 * Read the probe parse `unit` of `text` (probe_text) into `out`: the types, constants, addresses and type names of
 * the value probes, the roles of the role probes (read_roles), the gone probes, and for each expansion probe the
 * definition its expansion references, by its index in `definitions`, the parse's own definitions in the same order.
 */
void HeaderReader::read_probes(CXTranslationUnit unit, const ProbeText &text,
                               const std::vector<MacroDefinition> &definitions, PointProbes &out) {
    std::vector<CXCursor> probes;
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_probe, &probes);
    CXFile own = clang_getFile(unit, _path.c_str());
    auto references_of = [own](CXCursor probe) {  // the declarations outside the C file itself, by key
        std::set<std::string> keys;

        visit_references(probe, [&](CXCursor declaration) {
            CXFile file = nullptr;
            clang_getFileLocation(clang_getCursorLocation(declaration), &file, nullptr, nullptr, nullptr);
            std::string key = file != own ? reference_key(declaration) : "";

            if (!key.empty()) {
                keys.insert(std::move(key));
            }
        });

        return std::vector<std::string>(keys.begin(), keys.end());
    };

    for (CXCursor probe : probes) {
        std::string name = take(clang_getCursorSpelling(probe));
        bool valid = clang_isInvalidDeclaration(probe) == 0;

        if (name.starts_with(GONE_PROBE_PREFIX)) {
            out.gone.insert(probe_place(name, GONE_PROBE_PREFIX));
        } else if (clang_getCursorKind(probe) == CXCursor_TypedefDecl && valid) {
            MacroProbes &found = out.probes[probe_place(name, TYPE_PROBE_PREFIX)];
            found.type_name = convert(clang_getTypedefDeclUnderlyingType(probe));
            found.references = references_of(probe);
        } else if (name.starts_with(ADDRESS_PROBE_PREFIX) && valid) {
            out.probes[probe_place(name, ADDRESS_PROBE_PREFIX)].addressable = true;
        } else if (const SemType *type = name.starts_with(PROBE_PREFIX) ? expansion_type(probe) : nullptr) {
            MacroProbes &found = out.probes[probe_place(name, PROBE_PREFIX)];
            found.type = type;
            found.constant = is_integer(type) ? probe_value(probe) : std::nullopt;
            found.references = references_of(probe);
            found.effects = has_effects(probe);
        }
    }

    std::vector<std::vector<MacroRole>> roles = read_roles(unit, ROLES_FILE, text.calls);

    for (size_t i = 0; i < text.calls.size(); i++) {
        out.probes[text.call_places[i]].roles = std::move(roles[i]);
    }

    std::vector<CXCursor> made;  // the parse's own definitions, which `definitions` lists in its order
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_macro_name, &made);
    std::erase_if(made, [](CXCursor macro) { return take(clang_getCursorSpelling(macro)).starts_with(POINT_PREFIX); });

    for (CXCursor expansion : text.expansions.empty() || made.size() != definitions.size()
                                  ? std::vector<CXCursor>{}
                                  : children_of(clang_getTranslationUnitCursor(unit), CXCursor_MacroExpansion)) {
        CXFile file = nullptr;
        unsigned line = 0;
        clang_getFileLocation(clang_getCursorLocation(expansion), &file, &line, nullptr, nullptr);
        auto probe = file == own ? text.expansions.find(line) : text.expansions.end();

        if (probe == text.expansions.end() || take(clang_getCursorSpelling(expansion)) != probe->second.second) {
            continue;
        }

        CXCursor definition = clang_getCursorReferenced(expansion);
        auto found = std::ranges::find_if(made, [&](CXCursor macro) { return clang_equalCursors(macro, definition) != 0; });

        if (found != made.end()) {
            out.referenced[probe->second] = static_cast<size_t>(found - made.begin());
        }
    }
}

/** True if two records of a macro's one definition say the same of it: its type, value, address, roles, references. */
bool same_probes(const CName &a, const CName &b) {
    return a.type == b.type && a.constant == b.constant && a.addressable == b.addressable &&
           a.names_type == b.names_type && a.roles == b.roles && a.shape_unknown == b.shape_unknown &&
           a.references == b.references;
}

/**
 * Record each macro the points of the file being read define, by the definition in effect there, typed by the probes
 * there (spec 2.4): at point 0 in the entries of its file (entries_of); at point d + 1 in `own_macros[d]` when its
 * record changes there, and in OWN_DEFINES or OWN_INCLUDES when own line d defines it. A macro that point d + 1 no
 * longer defines, which the points before it did, goes into `own_removed[d]`. The definition in effect is the only one
 * before the point, or the one the expansion of a macro with several references; where none does, as after a `#pragma
 * pop_macro` that restores a definition of another form or parameter count, the last one stands in, `shape_unknown`.
 */
void HeaderReader::place_macros(const std::vector<MacroDefinition> &definitions,
                                const std::vector<std::vector<ProbedMacro>> &batches, const PointProbes &probes) {
    std::unordered_map<std::string, std::pair<size_t, const CName *>> live;  // each macro defined so far: definition,
                                                                           // the record in effect

    for (size_t point = 0; point < batches.size(); ++point) {
        for (const ProbedMacro &macro : batches[point]) {
            PointName key{point, macro.name};
            auto referenced = probes.referenced.find(key);
            auto found = probes.probes.find(key);

            if (probes.gone.contains(key)) {
                if (point > 0 && live.erase(macro.name) > 0) {
                    _out->own_removed[point - 1].push_back(macro.name);
                }

                continue;
            }

            bool told = !macro.several || (referenced != probes.referenced.end() &&
                                           definitions[referenced->second].name == macro.name);
            size_t index = macro.several && told ? referenced->second : macro.last;
            const MacroDefinition &definition = definitions[index];
            CDeclarations made;
            record(definition.cursor, CXCursor_MacroDefinition, macro.name, made, static_cast<uint32_t>(definition.point),
                   found != probes.probes.end() ? &found->second : nullptr, &definition.shape);
            CName &c = made.macros.at(macro.name);
            c.shape_unknown = !told;
            CXFile file = nullptr;
            unsigned line = 0;
            clang_getExpansionLocation(clang_getCursorLocation(definition.cursor), &file, &line, nullptr, nullptr);
            uint32_t directive = 0;
            auto before = live.find(macro.name);
            bool changed = before == live.end() || before->second.first != index || !same_probes(*before->second.second, c);
            std::vector<CDeclarations *> entries = point == 0 ? entries_of(file, line, macro.name, directive)
                                                   : changed  ? std::vector{&_out->own_macros[point - 1]}
                                                              : std::vector<CDeclarations *>{};

            if (point > 0 && definition.point == point) {
                _out->names.at(_headers + (file == _own_file ? OWN_DEFINES : OWN_INCLUDES)).macros[macro.name] = c;
            }

            for (size_t i = entries.size(); i-- > 0;) {  // the first last, which takes the record
                CName &placed = entries[i]->macros[macro.name] = i > 0 ? c : std::move(c);
                live.insert_or_assign(macro.name, std::pair{index, &placed});
            }
        }
    }
}

/**
 * Record the macros of `unit`, the parse of `module`'s C file `source` (context_source), by the places they take effect
 * from (spec 2.4). `source` is parsed again with a batch of probes after each point marker (probe_text) for the macros
 * the point may change (probed_macros), which types their expansions there: each record holds what the probes at its
 * point say (place_macros).
 */
void HeaderReader::read_macros(CXIndex index, CXTranslationUnit unit, const std::string &source, const Module &module) {
    std::vector<CXCursor> cursors;  // the definitions and the point markers, in the order the file makes them
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_macro_name, &cursors);
    std::vector<MacroDefinition> definitions;
    size_t points = 0;

    for (CXCursor cursor : cursors) {
        std::string name = take(clang_getCursorSpelling(cursor));

        if (name.starts_with(POINT_PREFIX)) {
            points++;
            continue;
        }

        _program.c_macros.insert(name);
        definitions.push_back({cursor, name, points, macro_shape(cursor)});
    }

    std::vector<std::vector<ProbedMacro>> batches = probed_macros(definitions, module, points);
    ProbeText text = probe_text(source, definitions, batches);
    _out->own_macros.assign(points > 0 ? points - 1 : 0, {});
    _out->own_removed.assign(points > 0 ? points - 1 : 0, {});

    // Many probes are errors, such as each macro that is not a constant. None is reported, and none stops the parse.
    // The role probes are function bodies, so the parse reads bodies; every error is reported, each once. Only an
    // expansion probe needs the preprocessing record.
    CXUnsavedFile file{_path.c_str(), text.text.data(), text.text.size()};
    CXTranslationUnit probes_unit = nullptr;
    std::vector<const char *> args = _args;
    args.insert(args.end(), ROLE_FLAGS.begin(), ROLE_FLAGS.end());
    std::vector<CXUnsavedFile> files = unsaved_c_files(file);
    unsigned options = text.expansions.empty() ? CXTranslationUnit_None : CXTranslationUnit_DetailedPreprocessingRecord;
    PointProbes probes;

    if (clang_parseTranslationUnit2(index, _path.c_str(), args.data(), static_cast<int>(args.size()), files.data(),
                                    static_cast<unsigned>(files.size()), options, &probes_unit) == CXError_Success) {
        read_probes(probes_unit, text, definitions, probes);
        clang_disposeTranslationUnit(probes_unit);
    }

    place_macros(definitions, batches, probes);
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

/**
 * The semantic type of a canonical C type, ignoring its qualifiers; for a type Cove does not model, the unknown type of
 * its spelling.
 */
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
        long long size = clang_getArraySize(type);  // -1 for `[]` and a variable length
        std::optional<uint64_t> length = size >= 0 ? std::optional(static_cast<uint64_t>(size)) : std::nullopt;

        return _types.array_of(convert(clang_getArrayElementType(type)), length);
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

    std::string spelling = take(clang_getTypeSpelling(clang_getUnqualifiedType(type)));  // convert adds them

    // `double _Complex` by its element type; GNU's complex integers stay unknown.
    if (type.kind == CXType_Complex) {
        constexpr auto COMPLEX_KINDS = std::to_array<std::pair<CXTypeKind, BuiltinKind>>({
            {CXType_Float, BuiltinKind::FloatComplex}, {CXType_Double, BuiltinKind::DoubleComplex},
            {CXType_LongDouble, BuiltinKind::LongDoubleComplex},
        });
        CXTypeKind element = clang_getElementType(type).kind;
        const auto *row = std::ranges::find(COMPLEX_KINDS, element, &std::pair<CXTypeKind, BuiltinKind>::first);

        return row != COMPLEX_KINDS.end() ? _types.builtin(row->second) : _types.unknown(spelling, true);
    }

    // libclang 18 has no kind for a bit-precise type, which it spells `_BitInt(24)` or `unsigned _BitInt(24)`.
    constexpr std::string_view UNSIGNED = "unsigned ";
    constexpr std::string_view BIT_INT = "_BitInt(";
    bool is_unsigned = spelling.starts_with(UNSIGNED);
    std::string bits = spelling.substr(is_unsigned ? UNSIGNED.size() : 0);

    if (type.kind == CXType_Unexposed && bits.starts_with(BIT_INT) && bits.ends_with(")")) {
        long long width = decimal_count(bits.substr(BIT_INT.size(), bits.size() - BIT_INT.size() - 1));

        return width > 0 ? _types.bit_int(is_unsigned, static_cast<uint32_t>(width)) : _types.unknown(spelling, true);
    }

    // gcc's `vector_size` and clang's `ext_vector_type` (spec 7.11).
    if (type.kind == CXType_Vector || type.kind == CXType_ExtVector) {
        const SemType *lane = _types.without_quals(convert(clang_getElementType(type)));
        long long lanes = clang_getNumElements(type);

        return valid_vector(lane, lanes) ? _types.vector(lane, static_cast<uint8_t>(lanes)) : _types.unknown(spelling);
    }

    // A builtin type Cove does not model, as `_Float16`, is arithmetic, a scalar a brace list may hold (C23 6.2.5).
    return _types.unknown(spelling, type.kind >= CXType_FirstBuiltin && type.kind <= CXType_LastBuiltin);
}

/** The semantic type of a C function type; libclang gives its parameters already adjusted to pointers. */
const SemType *HeaderReader::convert_function(CXType type) {
    std::vector<const SemType *> params;
    int count = clang_getNumArgTypes(type);  // -1 for a function without a prototype

    for (int i = 0; i < count; ++i) {
        params.push_back(convert(clang_getArgType(type, static_cast<unsigned>(i))));
    }

    // A function without a prototype, only under a `-std` before C23, takes any number of arguments (spec 3.4).
    return _types.function(convert(clang_getResultType(type)), std::move(params),
                           clang_isFunctionTypeVariadic(type) != 0 || count < 0);
}

/**
 * The TagInfo of a C struct, union or enum, as the parse `declaration` is in reads it (spec 2.4): one per definition,
 * by its USR and place, whose members it reads; for a tag with a name of its own, the first definition of its kind
 * and name is the tag Cove source shares (TypeTable::c_tag), and in a parse that only declares it, one tag per USR,
 * declared only, which lists the places of the definitions the program reads (TagInfo::c_definitions).
 */
TagInfo &HeaderReader::tag_of(CXCursor declaration) {
    std::string spelling = take(clang_getTypeSpelling(clang_getCursorType(declaration)));

    // A Cove tag a question defines or declares is never a C tag (CReader::ask).
    for (TagInfo *tag : _question_tags) {
        if (c_type_spelling(_types.tag_type(*tag)) == spelling) {
            return *tag;
        }
    }

    std::string usr = take(clang_getCursorUSR(declaration));
    CXCursor definition = clang_getCursorDefinition(declaration);
    bool defined = clang_Cursor_isNull(definition) == 0;
    CPlace place = place_of(defined ? definition : declaration);
    std::string at = " " + place.file + ":" + std::to_string(place.line) + ":" + std::to_string(place.col);
    auto [entry, is_new] = _tags.try_emplace(defined ? usr + at : usr, nullptr);

    if (is_new) {
        CXCursorKind cursor_kind = clang_getCursorKind(declaration);
        TagKind kind = cursor_kind == CXCursor_UnionDecl  ? TagKind::Union
                       : cursor_kind == CXCursor_EnumDecl ? TagKind::Enum
                                                          : TagKind::Struct;
        std::string name = take(clang_getCursorSpelling(declaration));

        // libclang spells a tag with a name of its own as `struct tm`, a typedef-named one as the typedef, `div_t`,
        // and an unnamed one as `struct (unnamed at …)`.
        bool own_name = spelling == std::string(tag_keyword(kind)) + " " + name;
        std::string typedef_name = spelling.find(' ') == std::string::npos ? spelling : "";
        std::vector<CPlace> &definitions = _definitions[usr];
        entry->second = !own_name             ? &_types.anonymous_c_tag(kind, typedef_name)
                        : !defined            ? &_types.declared_c_tag(kind, name)
                        : definitions.empty() ? &_types.c_tag(kind, name)
                                              : &_types.distinct_c_tag(kind, name);
        entry->second->c_place = place;
        entry->second->c_place.doc = documented(defined ? definition : declaration, place.line);
        entry->second->c_definitions = own_name && !defined ? definitions : std::vector<CPlace>{};

        // A definition goes to the tag of the parses that only declare its kind and name, whichever is read first.
        if (auto declared = _tags.find(usr); own_name && defined && declared != _tags.end()) {
            declared->second->c_definitions.push_back(place);
        }

        if (own_name && defined) {
            definitions.push_back(place);
        }
    }

    TagInfo &tag = *entry->second;

    if (tag.kind != TagKind::Enum && tag.fields_state != FieldsState::Built && defined) {
        tag.fields_state = FieldsState::Built;  // before the fields, so a struct that points to itself stops here
        collect_fields(clang_getCursorType(definition), tag.fields);
    }

    return tag;
}

/**
 * Append the named members of the struct or union `record` to `out`, flattening C11 anonymous members, each field of
 * one marked with its tag (Field::anonymous), and skipping unnamed bit-fields.
 */
void HeaderReader::collect_fields(CXType record, std::vector<Field> &out) {
    std::vector<CXCursor> fields;
    clang_Type_visitFields(record, visit_field, &fields);

    for (CXCursor field : fields) {
        CXType type = clang_getCanonicalType(clang_getCursorType(field));

        if (clang_Cursor_isAnonymousRecordDecl(clang_getTypeDeclaration(type)) != 0) {
            TagInfo &inner = tag_of(clang_getTypeDeclaration(type));

            for (Field member : inner.fields) {
                member.anonymous = &inner;
                out.push_back(std::move(member));
            }
        } else if (std::string name = take(clang_getCursorSpelling(field)); !name.empty()) {
            CPlace place = place_of(field);
            unsigned last = 0;
            CXSourceLocation end = clang_getRangeEnd(clang_getCursorExtent(field));
            clang_getExpansionLocation(end, nullptr, &last, nullptr, nullptr);
            place.doc = documented(field, last);
            out.push_back(Field{std::move(name), convert(type), false, Loc{}, std::move(place),
                                type_place_of(clang_getCursorType(field))});
        }
    }
}

} // namespace

std::string headers_source(const std::vector<CHeaderLine> &lines) {
    std::string source;

    for (const CHeaderLine &line : lines) {  // LINES_PER_HEADER lines each
        const Import &import = *line.import;
        source += "#line " + std::to_string(import.loc.line) + " \"" + import.loc.file->path + "\"\n";
        source += "#include \"" + import.header + "\"\n";
    }

    return source;
}

std::vector<std::string> directive_chunks(const Module &module) {
    std::vector<std::string> chunks;

    for (const Token &token : module.tokens) {
        if (token.kind != TokenKind::Directive) {
            continue;
        }

        // The parser reports a `.cove` file's `#include` (spec 2.4).
        std::string text = includes_cove_file(token.text) ? "" : std::string(token.text);
        chunks.push_back("#line " + std::to_string(token.loc.line) + " \"" + module.file->path + "\"\n" + text + "\n");
    }

    return chunks;
}

namespace {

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

/** Add the names of `from` to `into`; a name `into` has already keeps its entry. */
void merge(CDeclarations &into, const CDeclarations &from) {
    into.typedefs.insert(from.typedefs.begin(), from.typedefs.end());
    into.values.insert(from.values.begin(), from.values.end());
    into.macros.insert(from.macros.begin(), from.macros.end());
    into.tags.insert(from.tags.begin(), from.tags.end());
}

/** Remove from `c` every name and tag `drop` matches. */
template <typename Drop> void erase_names(CDeclarations &c, const Drop &drop) {
    auto named = [&](const auto &entry) { return drop(entry.first); };
    std::erase_if(c.typedefs, named);
    std::erase_if(c.values, named);
    std::erase_if(c.macros, named);
    std::erase_if(c.tags, named);
}

/**
 * Move the typedefs and values `c`'s headers also define as macros into `hidden`: such a name is used as the macro,
 * unless an `#undef` of the module removes it (spec 2.4).
 */
void drop_macros(CDeclarations &c, CDeclarations &hidden) {
    for (const auto &entry : c.macros) {
        for (auto [from, to] : {std::pair{&c.typedefs, &hidden.typedefs}, {&c.values, &hidden.values}}) {
            if (auto found = from->extract(entry.first)) {
                to->insert(std::move(found));
            }
        }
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

    // Only a whole re-export passes a tag on: a list names no tag (spec 2.2).
    for (const auto &tag : from.tags) {
        grew = (import.passes_on(tag.first) && into.tags.insert(tag).second) || grew;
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

    // A tag is never listed, so the file's tags are all dropped.
    erase_names(c, [&](const std::string &name) { return is_reserved_c_name(name) && !listed.contains(name); });
    erase_names(file, [&](const std::string &name) { return !is_reserved_c_name(name) || !listed.contains(name); });
    merge(c, file);

    return ok;
}

/**
 * Fill `module.c_exported` with what its own headers bring (spec 2.5), read after the headers of every module it
 * imports, directly or not, which keep what they bring; a name starting with `__` only when its lines list it (spec
 * 2.4). False after reporting libclang's errors or a listed name that none of its own headers brings.
 */
bool HeaderReader::read_exports(Module &module) {
    std::string key;
    module.c_file_lines = context(module, key);
    const std::vector<CHeaderLine> &lines = module.c_file_lines;

    // With an empty C file, the module sees only what its imports export.
    if (key.empty()) {
        return true;
    }

    auto [entry, is_new] = _program.c_contexts.try_emplace(key);

    if (is_new) {
        entry->second.names.resize(lines.size() + EXTRA_ENTRIES);
        entry->second.hidden.resize(lines.size());

        if (!parse(module, lines, key.starts_with("\n"), entry->second)) {
            return false;
        }
    }

    module.c_context = &entry->second;
    const std::vector<CDeclarations> &names = entry->second.names;

    // What its own lines bring is visible in the module alone, before what anything else brings (spec 2.4).
    for (size_t own : {OWN_DEFINES, OWN_INCLUDES}) {
        CDeclarations visible = names[lines.size() + own];
        erase_names(visible, is_reserved_c_name);
        merge(module.c_visible, visible);
    }

    // An own header that a module below includes too is still the module's own.
    for (size_t i = 0; i < lines.size(); ++i) {
        auto is_own = [&](const Import &import) { return import.header == lines[i].import->header; };

        if (std::ranges::any_of(module.imports.imports, is_own)) {
            merge(module.c_exported, names[i]);
        }
    }

    CDeclarations file;

    for (size_t i = 0; i < lines.size(); ++i) {
        merge(file, names[i]);
    }

    return drop_unlisted(module, module.c_exported, std::move(file));
}

/**
 * The `import c` lines of `module`'s C file (Program::c_headers), with in `key` the text that tells that file from
 * others: its headers, then the text of its own preprocessor lines, which are named by index, never by line (spec
 * 2.4), then the command-line lines; an empty key when the file has neither a header, a preprocessor line nor a
 * command-line line.
 */
std::vector<CHeaderLine> HeaderReader::context(const Module &module, std::string &key) const {
    std::vector<CHeaderLine> lines = _program.c_headers(module.component);

    if (lines.empty() && module.directive_lines.empty() && _command_line.empty()) {
        return lines;
    }

    // Strict visibility applies to the source root's modules only, so a library reads its headers the same way in
    // every program (spec 2.4). No header name is empty, so a key starting with an empty line is a strict parse's.
    key = _program.strict_c_visibility && module.in_source_root ? "\n" : "";

    for (const CHeaderLine &line : lines) {
        key += line.import->header + "\n";
    }

    for (const Token &token : module.tokens) {
        if (token.kind == TokenKind::Directive) {
            key += std::string(token.text) + "\n";
        }
    }

    key += _command_line;

    return lines;
}

/**
 * The text libclang reads as `module`'s C file: the command-line lines, then per header of `lines` a `#line` and its
 * `#include`, then its own preprocessor lines (directive_chunks), whose starts go to `starts` when it is not null, with
 * a point marker after the headers and after each own line (read_macros).
 */
std::string HeaderReader::context_source(const Module &module, const std::vector<CHeaderLine> &lines,
                                         std::vector<unsigned> *starts) const {
    std::string source = _command_line + headers_source(lines) + point_marker(0);
    auto line = static_cast<unsigned>(_command_lines + lines.size() * LINES_PER_HEADER) + 2;  // the next chunk's
    std::vector<std::string> chunks = directive_chunks(module);

    for (size_t d = 0; d < chunks.size(); ++d) {
        if (starts != nullptr) {
            starts->push_back(line + 1);  // after the chunk's `#line`
        }

        source += chunks[d] + point_marker(d + 1);
        line += static_cast<unsigned>(std::ranges::count(chunks[d], '\n')) + 1;
    }

    return source;
}

/**
 * The text libclang reads for a question in `module`'s C file: the command-line lines, the headers of `lines`, the
 * prelude, which ends the precompiled preamble there, so that a question at another place reuses it, then each own
 * preprocessor line that `applying` marks `1`.
 */
std::string HeaderReader::question_source(const Module &module, const std::vector<CHeaderLine> &lines,
                                          const std::string &applying) const {
    std::string source = _command_line + headers_source(lines) + std::string(C_PRELUDE) + "\n";
    std::vector<std::string> chunks = directive_chunks(module);

    for (size_t d = 0; d < chunks.size() && d < applying.size(); ++d) {
        source += applying[d] == '1' ? chunks[d] : "";
    }

    return source;
}

/**
 * Name each text `--unsaved` gave a file that is no Cove source, as a C header the editor holds unsaved, as each `-I`
 * directory of `cflags` under which it lies spells it, which is the name libclang gives the saved file it finds there;
 * by its own path when none does.
 */
void HeaderReader::name_unsaved_headers(const std::vector<std::string> &cflags) {
    for (const std::string &path : unsaved_paths()) {
        size_t named = _unsaved.size();

        for (size_t i = 0; i < cflags.size() && !path.ends_with(".cove"); ++i) {
            bool joined = cflags[i].starts_with("-I") && cflags[i].size() > 2;  // `-Idir` rather than `-I dir`
            std::string dir = joined ? cflags[i].substr(2) : cflags[i] == "-I" && i + 1 < cflags.size() ? cflags[i + 1]
                                                                                                        : "";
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

/** What a parse gives libclang in place of files: `main`, the in-memory C file, then name_unsaved_headers' texts. */
std::vector<CXUnsavedFile> HeaderReader::unsaved_c_files(const CXUnsavedFile &main) const {
    std::vector<CXUnsavedFile> files = {main};

    for (const auto &[name, text] : _unsaved) {
        files.push_back({name.c_str(), text->data(), static_cast<unsigned long>(text->size())});
    }

    return files;
}

/**
 * Parse `module`'s C file, `lines` then its own preprocessor lines, each declaration into the entries of `out` its
 * file belongs to, with strict visibility if `strict`, and each macro by its places (read_macros); false after
 * reporting libclang's errors.
 */
bool HeaderReader::parse(const Module &module, const std::vector<CHeaderLine> &lines, bool strict, Context &out) {
    _headers = lines.size();
    _starts.clear();
    std::string source = context_source(module, lines, &_starts);
    CXUnsavedFile file{_path.c_str(), source.data(), source.size()};
    CXIndex index = clang_createIndex(0, 0);
    CXTranslationUnit unit = nullptr;
    // Bodies too, so that what a header's `inline` function uses counts for its line's reliance (read_reliance).
    unsigned options = CXTranslationUnit_DetailedPreprocessingRecord;
    std::vector<CXUnsavedFile> files = unsaved_c_files(file);
    CXErrorCode status =
        clang_parseTranslationUnit2(index, _path.c_str(), _args.data(), static_cast<int>(_args.size()), files.data(),
                                    static_cast<unsigned>(files.size()), options, &unit);

    if (status != CXError_Success) {
        error_general("libclang cannot read the C headers");
    }

    bool ok = status == CXError_Success;

    if (ok) {
        _own_file = clang_getFile(unit, _path.c_str());
        ok = report_header_errors(unit);
    }

    if (ok) {
        _out = &out;
        _strict = strict;
        _lines_of.clear();
        _private_lines_of.clear();
        _own_directive_of.clear();
        clang_getInclusions(unit, visit_inclusion, this);

        for (const auto &[included, first] : _lines_of) {
            note_contents(unit, included);
            out.files.insert(take(clang_getFileName(included)));
        }

        IncludeGraph includes = include_graph(unit);

        if (strict) {
            attribute_files_strictly(includes, lines);
        }

        clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_declaration, this);
        read_macros(index, unit, source, module);
        read_reliance(unit, module, lines, includes);
    }

    if (unit != nullptr) {
        clang_disposeTranslationUnit(unit);
    }

    clang_disposeIndex(index);

    return ok;
}

/**
 * The cache's key: libclang's version, the cove executable, libclang's flags without the generated C's directory and
 * each distinct context, in the order the modules read them, which `_contexts` receives; each part after its length, so
 * that different lists never give the same text. Empty, which turns the cache off, when no module has a C file to
 * read or the executable cannot be read.
 */
std::string HeaderReader::cache_key() {
    for (const auto &module : _program.modules) {
        std::string key;

        context(*module, key);

        if (!key.empty() && std::ranges::find(_contexts, key) == _contexts.end()) {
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
 * Fill `program.c_contexts`, the C tags and `program.c_macros` from the cache file, when save_cache wrote it whole and with this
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
    std::string first_line = text.substr(0, end);
    std::string word;
    size_t count = 0;

    if (first_line != text_digest(in.str()) || !(in >> word >> count) || word != _key) {
        return false;
    }

    for (size_t i = 0; i < count; ++i) {
        std::string digest;
        std::string path;
        in >> digest;
        in.get();  // the space before the path, which may contain spaces
        std::getline(in, path);

        // The text the parses read: the editor's when `--unsaved` gives one (unsaved_c_files).
        const std::string *unsaved = unsaved_text(path);

        bool changed = unsaved == nullptr ? !read_file(path, text) || text_digest(text) != digest
                                          : text_digest(*unsaved) != digest;

        if (changed) {
            return false;
        }
    }

    read_entries(in);
    _program.c_headers_digest = first_line;

    return true;
}

/**
 * Read the cache file's lines after its files (write_entries): the C tags, types, members, reliance, names, tags and
 * macros.
 */
void HeaderReader::read_entries(std::istream &in) {
    std::vector<TagInfo *> &tags = _tag_list;  // by the index save_cache gave them; 0 is none
    std::vector<const SemType *> types{nullptr};
    auto tag_at = [&](const std::string &field) { return tags.at(std::stoul(field)); };
    Context *context = nullptr;  // the context whose names follow
    std::string word;

    while (in >> word) {
        size_t index = 0;
        size_t count = 0;
        size_t type = 0;
        int must_use = 0;
        int function_like = 0;
        int names_type = 0;
        int parenthesized = 0;
        int params = 0;
        int variadic = 0;
        int system = 0;
        int c_kind = 0;
        int addressable = 0;
        int command_line = 0;
        int shape_unknown = 0;
        std::string roles;
        std::string uses;
        std::string references;
        std::string pastes;
        int internal = 0;
        int effects = 0;
        std::string lookups;
        std::string name;
        std::string doc;  // a doc comment's range (range_word)

        if (word == "tag") {
            int shared = 0;
            in >> count >> shared;
            in.get();  // the space before the name, which may contain spaces
            std::getline(in, name);
            auto kind = static_cast<TagKind>(count);
            std::string keyword = std::string(tag_keyword(kind)) + " ";
            std::string own = name.starts_with(keyword) ? name.substr(keyword.size()) : "";

            // The name messages use (TagInfo::name): `struct tm`, `struct <anonymous>`, or a typedef's, `div_t`.
            tags.push_back(own.empty() || own == "<anonymous>" ? &_types.anonymous_c_tag(kind, own.empty() ? name : "")
                           : shared == TAG_DECLARED            ? &_types.declared_c_tag(kind, own)
                           : shared == TAG_DISTINCT            ? &_types.distinct_c_tag(kind, own)
                                                               : &_types.c_tag(kind, own));
            _tag_ids.emplace(tags.back(), tags.size() - 1);
        } else if (word == "usr") {
            in >> index;
            in.get();  // the space before the USR
            std::getline(in, name);
            _tags.emplace(name, tags.at(index));
        } else if (word == "type") {
            types.push_back(read_type(in, tag_at, types));
        } else if (word == "place") {
            in >> index;
            CPlace &place = tags.at(index)->c_place;
            in >> place.line >> place.col >> doc;
            place.doc = read_range_word(doc);
            in.get();  // the space before the file, which may contain spaces
            std::getline(in, place.file);
        } else if (word == "fields") {
            in >> index;
            read_tag_fields(in, *tags.at(index), types);
        } else if (word == "cdef") {
            in >> index;
            CPlace &place = tags.at(index)->c_definitions.emplace_back();
            in >> place.line >> place.col;
            in.get();  // the space before the file, which may contain spaces
            std::getline(in, place.file);
        } else if (word == "context") {
            size_t own = 0;
            in >> count >> own;
            // Contexts come in `_contexts` order, so the next one is the first the program does not have yet.
            context = &_program.c_contexts[_contexts.at(_program.c_contexts.size())];
            context->names.resize(count);
            context->hidden.resize(count - EXTRA_ENTRIES);
            context->own_macros.resize(own);
            context->own_removed.resize(own);
            context->relies.resize(count - EXTRA_ENTRIES + 1);
        } else if (word == "crelies") {
            uint32_t relied = 0;
            in >> index >> relied;
            context->relies.at(index).push_back(relied);
        } else if (word == "cremoved") {
            in >> index >> name;
            context->own_removed.at(index).push_back(name);
        } else if (word == "cfile") {
            in.get();  // the space before the path, which may contain spaces
            std::getline(in, name);
            context->files.insert(name);
        } else if (word == "ctag") {
            uint32_t directive = 0;
            size_t tag = 0;
            in >> index >> directive >> tag;
            in.get();  // the space before the tag, which holds one
            std::getline(in, name);
            context->entry(index).tags.emplace(name, CTag{directive, tags.at(tag)});
        } else if (word == "cmacro") {
            in >> name;
            _program.c_macros.insert(name);
        } else if (word == "assert_file") {
            in.get();  // the space before the file, which may contain spaces
            std::getline(in, _program.c_assert_file);
        } else if (word == "pmacro") {
            in >> function_like >> name;
            CName &macro = _program.predefined_macros.macros[name] =
                CName{.type = _types.unknown(), .kind = CKind::Macro};
            macro.function_like = function_like != 0;
        } else {
            in >> index >> type >> must_use >> function_like >> names_type >> parenthesized >> params >>
                variadic >> system >> c_kind >> addressable >> command_line >> shape_unknown >> roles >> uses >>
                references >> pastes >> internal >> effects >> lookups;
            CDeclarations &c = context->entry(index);
            auto &names = word == "typedef" ? c.typedefs : word == "value" ? c.values : c.macros;
            CName entry{types.at(type), must_use != 0, static_cast<CKind>(c_kind), addressable != 0};
            in >> entry.directive;
            entry.constant = read_constant(in);
            in >> type >> name;
            entry.enum_type = types.at(type);
            CName &read = names[name] = std::move(entry);
            read.function_like = function_like != 0;
            read.names_type = names_type != 0;
            read.parenthesized = parenthesized != 0;
            read.params = static_cast<uint8_t>(params);
            read.variadic = variadic != 0;
            read.system = system != 0;
            read.command_line = command_line != 0;
            read.shape_unknown = shape_unknown != 0;
            read.roles = read_role_word(roles);
            read.uses = read_uses_word(uses);
            read.references = read_uses_word(references);
            read.pastes = read_pastes_word(pastes);
            read.internal = internal != 0;
            read.effects = effects != 0;
            read.lookups = read_uses_word(lookups);
            in >> read.first_line >> read.last_line >> read.type_place.line >> read.type_place.col >> read.line >>
                read.col >> doc;
            read.doc = read_range_word(doc);
            in.get();  // the space before the file, which may contain spaces
            std::getline(in, read.file);
            std::getline(in, read.type_place.file);  // a line of its own, as it may contain spaces too
            std::getline(in, read.definition);       // and one for a macro's definition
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
        size_t anonymous = 0;
        std::string doc;
        in >> type >> field.c_place.line >> field.c_place.col >> field.c_type_place.line >> field.c_type_place.col >>
            anonymous >> field.name >> doc;
        field.c_place.doc = read_range_word(doc);
        field.anonymous = _tag_list.at(anonymous);  // 0, none, is null
        in.get();  // the space before the file, which may contain spaces
        std::getline(in, field.c_place.file);
        std::getline(in, field.c_type_place.file);  // a line of its own, as it may contain spaces too
        field.type = types.at(type);
    }
}

/** Read the rest of a `type` line (write_type) and make its type from `types`, read before it, and its tag field. */
const SemType *HeaderReader::read_type(std::istream &in, const std::function<TagInfo *(const std::string &)> &tag_at,
                                       const std::vector<const SemType *> &types) {
    int kind = 0;
    int quals = 0;
    int builtin = 0;
    int variadic = 0;
    std::string tag;
    size_t base = 0;
    size_t count = 0;
    int lanes = 0;
    uint32_t bits = 0;
    in >> kind >> quals >> builtin >> variadic >> tag >> base >> count;
    std::vector<const SemType *> params(count);

    for (const SemType *&param : params) {
        size_t index = 0;
        in >> index;
        param = types.at(index);
    }

    std::string length;
    int scalar = 0;
    in >> lanes >> bits >> length >> scalar;
    std::string spelling;
    std::getline(in, spelling);  // an unknown type's, after a space, which it may contain

    auto sem = static_cast<SemKind>(kind);
    auto builtin_kind = static_cast<BuiltinKind>(builtin);
    bool bit_int = builtin_kind == BuiltinKind::BitInt || builtin_kind == BuiltinKind::UnsignedBitInt;
    const SemType *type = sem == SemKind::Builtin && bit_int
                              ? _types.bit_int(builtin_kind == BuiltinKind::UnsignedBitInt, bits)
                          : sem == SemKind::Builtin  ? _types.builtin(builtin_kind)
                          : sem == SemKind::Pointer  ? _types.pointer_to(types.at(base))
                          : sem == SemKind::Array    ? _types.array_of(types.at(base), integer_literal_value(length))
                          : sem == SemKind::Function ? _types.function(types.at(base), std::move(params), variadic != 0)
                          : sem == SemKind::Tag      ? _types.tag_type(*tag_at(tag))
                          : sem == SemKind::Nullptr  ? _types.nullptr_type()
                          : sem == SemKind::Vector   ? _types.vector(types.at(base), static_cast<uint8_t>(lanes))
                                                     : _types.unknown(spelling.empty() ? "" : spelling.substr(1),
                                                                      scalar != 0);

    return _types.with_quals(type, static_cast<uint8_t>(quals));
}

/**
 * The index of `type` in `ids`, numbered as they are written. On its first use, append to `out` the `type` lines of
 * its parts, then its own: kind, qualifiers, builtin, variadic flag, the field `tag` writes for its tag, base, the
 * number and indexes of its parameters, its lanes, its `_BitInt` width, an array's length or `-` for none, whether an
 * unknown type is a scalar, and its spelling, if any.
 */
size_t HeaderReader::write_type(const SemType *type, std::ostream &out,
                                std::unordered_map<const SemType *, size_t> &ids,
                                const std::function<std::string(const TagInfo *)> &tag) {
    if (auto found = ids.find(type); found != ids.end()) {
        return found->second;
    }

    std::vector<size_t> params;

    for (const SemType *param : type->params) {
        params.push_back(write_type(param, out, ids, tag));
    }

    size_t base = write_type(type->base, out, ids, tag);
    out << "type " << static_cast<int>(type->kind) << ' ' << static_cast<int>(type->quals) << ' '
        << static_cast<int>(type->builtin) << ' ' << static_cast<int>(type->variadic) << ' ' << tag(type->tag) << ' '
        << base << ' ' << params.size();

    for (size_t param : params) {
        out << ' ' << param;
    }

    out << ' ' << static_cast<int>(type->lanes) << ' ' << type->bits << ' '
        << (type->length ? std::to_string(*type->length) : "-") << ' ' << static_cast<int>(type->scalar)
        << (type->spelling.empty() ? "" : " ") << type->spelling << '\n';
    size_t index = ids.size();
    ids.emplace(type, index);

    return index;
}

/**
 * Write what this run read to the cache file: the digest of the rest, the key, and each file the parses read with the
 * digest of what they read, then write_entries' lines. A run that stops halfway leaves a file whose digest is wrong.
 */
bool HeaderReader::save_cache() {
    if (_key.empty()) {
        _program.c_headers_digest = _contexts.empty() ? "none" : "";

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
    if (ec) {
        return true;
    }

    _program.c_headers_digest = text_digest(text);

    return write_file(_cache_path, _program.c_headers_digest + text);
}

/**
 * Append to `head` the C tags and the types, and to `body` the tags' places, members and definitions, each context's
 * removed macros, reliance (`crelies <line> <relied line>`), names and tags by entry (Context::entry), and
 * `program.c_macros`, so that every type line comes before the lines that use it.
 */
void HeaderReader::write_entries(std::ostream &head, std::ostream &body) {
    // Each tag is written once, and each key _tags has for it, its USR and, for a definition, its place.
    std::vector<TagInfo *> &tags = _tag_list;  // in index order; _tag_ids' own order follows addresses
    auto tag_index = [this](const TagInfo *tag) { return std::to_string(_tag_ids.at(tag)); };

    for (const auto &[usr, tag] : _tags) {
        bool shared = _types.find_c_tag(tag->kind, without_keyword(tag->name)) == tag;
        int made = tag->c_declared_only ? TAG_DECLARED : shared ? TAG_SHARED : TAG_DISTINCT;

        if (_tag_ids.emplace(tag, _tag_ids.size()).second) {
            tags.push_back(tag);
            head << "tag " << static_cast<int>(tag->kind) << ' ' << made << ' ' << tag->name << '\n';
        }

        // A question's parse finds a header's tag by its USR, also after a run that read this file.
        body << "usr " << _tag_ids.at(tag) << ' ' << usr << '\n';
    }

    // A member's line ends in its file, which may contain spaces, so each member has a line of its own.
    for (const TagInfo *tag : tags | std::views::drop(1)) {
        if (!tag->c_place.file.empty()) {
            body << "place " << _tag_ids.at(tag) << ' ' << tag->c_place.line << ' ' << tag->c_place.col << ' '
                 << range_word(tag->c_place.doc) << ' ' << tag->c_place.file << '\n';
        }

        for (const CPlace &place : tag->c_definitions) {
            body << "cdef " << _tag_ids.at(tag) << ' ' << place.line << ' ' << place.col << ' ' << place.file << '\n';
        }

        if (tag->fields_state == FieldsState::Built) {
            body << "fields " << _tag_ids.at(tag) << ' ' << tag->fields.size() << '\n';

            for (const Field &field : tag->fields) {
                const CPlace &to = field.c_type_place;
                body << write_type(field.type, head, _type_ids, tag_index) << ' ' << field.c_place.line << ' '
                     << field.c_place.col << ' ' << to.line << ' ' << to.col << ' ' << _tag_ids.at(field.anonymous)
                     << ' ' << field.name << ' ' << range_word(field.c_place.doc) << ' ' << field.c_place.file << '\n'
                     << to.file << '\n';
            }
        }
    }

    for (const std::string &key : _contexts) {
        Context &context = _program.c_contexts.at(key);
        body << "context " << context.names.size() << ' ' << context.own_macros.size() << '\n';

        for (const std::string &file : context.files) {
            body << "cfile " << file << '\n';
        }

        for (size_t own = 0; own < context.own_removed.size(); ++own) {
            for (const std::string &name : context.own_removed[own]) {
                body << "cremoved " << own << ' ' << name << '\n';
            }
        }

        for (size_t line = 0; line < context.relies.size(); ++line) {
            for (uint32_t relied : context.relies[line]) {
                body << "crelies " << line << ' ' << relied << '\n';
            }
        }

        for (size_t index = 0; index < context.entries(); ++index) {
            const CDeclarations &entry = context.entry(index);

            for (const auto &[word, names] : {std::pair{"typedef", &entry.typedefs}, {"value", &entry.values},
                                              {"macro", &entry.macros}}) {
                for (const auto &[name, c] : *names) {
                    body << word << ' ' << index << ' ' << write_type(c.type, head, _type_ids, tag_index) << ' '
                         << static_cast<int>(c.must_use) << ' ' << static_cast<int>(c.function_like) << ' '
                         << static_cast<int>(c.names_type) << ' ' << static_cast<int>(c.parenthesized) << ' '
                         << static_cast<int>(c.params) << ' ' << static_cast<int>(c.variadic) << ' '
                         << static_cast<int>(c.system) << ' ' << static_cast<int>(c.kind) << ' '
                         << static_cast<int>(c.addressable) << ' ' << static_cast<int>(c.command_line) << ' '
                         << static_cast<int>(c.shape_unknown) << ' ' << role_word(c.roles) << ' ' << uses_word(c.uses)
                         << ' ' << uses_word(c.references) << ' ' << pastes_word(c.pastes) << ' '
                         << static_cast<int>(c.internal) << ' ' << static_cast<int>(c.effects) << ' '
                         << uses_word(c.lookups) << ' ' << c.directive << ' '
                         << constant_text(c.constant) << ' ' << write_type(c.enum_type, head, _type_ids, tag_index)
                         << ' ' << name << ' ' << c.first_line << ' ' << c.last_line << ' ' << c.type_place.line << ' '
                         << c.type_place.col << ' ' << c.line << ' ' << c.col << ' ' << range_word(c.doc) << ' '
                         << c.file << '\n'
                         << c.type_place.file << '\n' << c.definition << '\n';
                }
            }

            for (const auto &[tag_key, c_tag] : entry.tags) {
                body << "ctag " << index << ' ' << c_tag.directive << ' ' << _tag_ids.at(c_tag.tag) << ' ' << tag_key
                     << '\n';
            }
        }
    }

    for (const std::string &macro : _program.c_macros) {
        body << "cmacro " << macro << '\n';
    }

    if (!_program.c_assert_file.empty()) {
        body << "assert_file " << _program.c_assert_file << '\n';
    }

    for (const auto &[name, macro] : _program.predefined_macros.macros) {
        body << "pmacro " << static_cast<int>(macro.function_like) << ' ' << name << '\n';
    }
}

/** `clang_getInclusions`'s callback: append each included file to the `std::vector<CXFile>` in `files`. */
void visit_included_file(CXFile file, CXSourceLocation * /*stack*/, unsigned depth, CXClientData files) {
    if (depth > 0) {  // depth 0 is the in-memory file
        static_cast<std::vector<CXFile> *>(files)->push_back(file);
    }
}

/**
 * The file that defines the macro `assert` in effect after `#include <assert.h>` with this reader's flags, as place_of
 * names it, which, when it is a system header, is the C implementation's (spec 7.4); empty when there is none. The
 * files that parse reads join the cache's, so that an edit of them reads the headers again.
 */
std::string HeaderReader::assert_file() {
    std::string source = _command_line + "#include <assert.h>\n";
    std::vector<CXUnsavedFile> unsaved = unsaved_c_files({_path.c_str(), source.data(), source.size()});
    CXIndex index = clang_createIndex(0, 0);
    CXTranslationUnit unit = nullptr;
    std::string found;

    if (clang_parseTranslationUnit2(index, _path.c_str(), _args.data(), static_cast<int>(_args.size()), unsaved.data(),
                                    static_cast<unsigned>(unsaved.size()), CXTranslationUnit_DetailedPreprocessingRecord,
                                    &unit) == CXError_Success) {
        // The last definition, as a header may define it again.
        for (CXCursor macro : children_of(clang_getTranslationUnitCursor(unit), CXCursor_MacroDefinition)) {
            found = take(clang_getCursorSpelling(macro)) == "assert" ? place_of(macro).file : found;
        }

        std::vector<CXFile> files;
        clang_getInclusions(unit, visit_included_file, &files);

        for (CXFile included : files) {
            note_contents(unit, included);
        }

        clang_disposeTranslationUnit(unit);
    }

    clang_disposeIndex(index);

    return found;
}

/**
 * The parse of a question's C, `source`, for the C file of `key`: the last parse again when it was of that C file and
 * `warnings`, whose headers its precompiled preamble keeps, else a new one; null when libclang cannot parse it. With
 * `warnings`, RETURNS_FLAGS take the place of the `-w` the constructor appends last.
 */
CXTranslationUnit HeaderReader::question_unit(const std::string &key, const std::string &source, bool warnings) {
    std::vector<CXUnsavedFile> files = unsaved_c_files({_path.c_str(), source.data(), source.size()});
    auto count = static_cast<unsigned>(files.size());

    std::vector<const char *> args = _args;

    if (warnings) {
        args.pop_back();
        args.insert(args.end(), RETURNS_FLAGS.begin(), RETURNS_FLAGS.end());
    }

    args.insert(args.end(), ROLE_FLAGS.begin(), ROLE_FLAGS.end());

    if (_question != nullptr && key == _question_key && warnings == _question_warnings &&
        clang_reparseTranslationUnit(_question, count, files.data(), clang_defaultReparseOptions(_question)) == 0) {
        return _question;
    }

    // A reparse that failed leaves a unit only disposal may use.
    if (_question != nullptr) {
        clang_disposeTranslationUnit(_question);
        _question = nullptr;
    }

    _question_index = _question_index != nullptr ? _question_index : clang_createIndex(0, 0);
    _question_key = key;
    _question_warnings = warnings;
    unsigned options = CXTranslationUnit_PrecompiledPreamble | CXTranslationUnit_SkipFunctionBodies |
                       CXTranslationUnit_LimitSkipFunctionBodiesToPreamble |
                       CXTranslationUnit_DetailedPreprocessingRecord;  // the macros a question expands (read_answer)

    if (clang_parseTranslationUnit2(_question_index, _path.c_str(), args.data(), static_cast<int>(args.size()),
                                    files.data(), count, options, &_question) != CXError_Success) {
        _question = nullptr;
    }

    return _question;
}

/** `clang_visitChildren`'s callback: append each reference to a declaration, at any depth, to the vector in `found`. */
CXChildVisitResult visit_reference(CXCursor cursor, CXCursor /*parent*/, CXClientData found) {
    if (clang_getCursorKind(cursor) == CXCursor_DeclRefExpr) {
        static_cast<std::vector<CXCursor> *>(found)->push_back(cursor);
    }

    return CXChildVisit_Recurse;
}

/**
 * The occurrences of `name` among the identifiers of `body`, the block of a question's `__cove_stmt__` that holds a
 * macro call, from 0, that C binds to `decl`, a declaration the call makes there (MacroAnswer::Declared::uses): those
 * whose spelling a reference to `decl` has, as `n` in `sizeof n` of `DECLARE_INIT(n, sizeof n)`.
 */
std::vector<uint16_t> declared_uses(CXTranslationUnit unit, CXCursor body, CXCursor decl, const std::string &name) {
    std::vector<CXCursor> references;
    clang_visitChildren(body, visit_reference, &references);
    std::set<unsigned> spelled;  // the offsets where the references to `decl` are spelled

    for (CXCursor reference : references) {
        unsigned offset = 0;
        clang_getSpellingLocation(clang_getCursorLocation(reference), nullptr, nullptr, nullptr, &offset);

        if (clang_equalCursors(clang_getCursorReferenced(reference), decl) != 0) {
            spelled.insert(offset);
        }
    }

    CXToken *tokens = nullptr;
    unsigned count = 0;
    clang_tokenize(unit, clang_getCursorExtent(body), &tokens, &count);
    std::vector<uint16_t> uses;
    uint16_t occurrence = 0;

    for (unsigned i = 0; i < count; i++) {
        unsigned offset = 0;
        clang_getSpellingLocation(clang_getTokenLocation(unit, tokens[i]), nullptr, nullptr, nullptr, &offset);
        bool named = clang_getTokenKind(tokens[i]) == CXToken_Identifier && take(clang_getTokenSpelling(unit, tokens[i])) == name;

        if (named && spelled.contains(offset)) {
            uses.push_back(occurrence);
        }

        occurrence += named ? 1 : 0;
    }

    clang_disposeTokens(unit, tokens, count);

    return uses;
}

/** The presumed file of `cursor`'s place, which a `#line` gives a question's own C (QUESTION_FILE). */
std::string presumed_file(CXCursor cursor) {
    CXString file;
    clang_getPresumedLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr);

    return take(file);
}

/**
 * What a question's parse `unit` references (MacroAnswer::references): the key of each declaration outside the
 * question's own C that its probes `__cove_type__`, `__cove_stmt__` and `__cove_value__` reference, and the name of
 * each macro its own C expands, sorted and each once.
 */
std::vector<std::string> question_references(CXTranslationUnit unit) {
    std::set<std::string> keys;
    CXCursor root = clang_getTranslationUnitCursor(unit);
    std::vector<CXCursor> probes = children_of(root, CXCursor_TypedefDecl);
    std::ranges::copy(children_of(root, CXCursor_FunctionDecl), std::back_inserter(probes));
    auto add = [&keys](std::string key) {
        if (!key.empty()) {
            keys.insert(std::move(key));
        }
    };

    for (CXCursor probe : probes) {
        std::string name = take(clang_getCursorSpelling(probe));

        if (name != "__cove_type__" && name != "__cove_stmt__" && name != "__cove_value__") {
            continue;
        }

        visit_references(probe, [&](CXCursor declaration) {
            add(presumed_file(declaration) != QUESTION_FILE ? reference_key(declaration) : "");
        });
    }

    for (CXCursor expansion : children_of(root, CXCursor_MacroExpansion)) {
        add(presumed_file(expansion) == QUESTION_FILE ? take(clang_getCursorSpelling(expansion)) : "");
    }

    return {keys.begin(), keys.end()};
}

/** The stand-in number `n` of a cast to `__cove_arg_<n> *` (check_macros.cpp), or nullopt for another cursor. */
std::optional<size_t> stand_in_cast(CXCursor cursor) {
    std::string type = take(clang_getTypeSpelling(clang_getCursorType(cursor)));
    constexpr std::string_view STAND_IN = "__cove_arg_";
    size_t n = 0;
    bool cast = clang_getCursorKind(cursor) == CXCursor_CStyleCastExpr && type.starts_with(STAND_IN) &&
                type.ends_with(" *");
    const char *digits = type.data() + STAND_IN.size();
    auto [end, ec] = cast ? std::from_chars(digits, type.data() + type.size() - 2, n) : std::from_chars_result{};

    return cast && ec == std::errc() && end == type.data() + type.size() - 2 ? std::optional(n) : std::nullopt;
}

/**
 * How the expression above the stand-in at the end of `path`, the cursors from a probe down to the `*` over its cast,
 * uses it (MacroAnswer::accesses): walking up through parentheses, implicit conversions, each `*` and each subscript
 * of which it is the array, the callee of a call calls it; past a `*` or a subscript it is read; else the operand of
 * `&` has its address taken, the operand of `++` or `--` and the left operand of an assignment are written, and
 * anything else reads it.
 */
char stand_in_access(const std::vector<CXCursor> &path) {
    size_t at = path.size() - 1;
    bool passed = false;
    auto first_child = [](CXCursor parent, CXCursor child) {
        std::vector<CXCursor> children;
        clang_visitChildren(parent, visit_child, &children);

        return !children.empty() && clang_equalCursors(children.front(), child) != 0;
    };
    auto unary = [&](size_t i) {
        return clang_getCursorKind(path[i]) == CXCursor_UnaryOperator ? clang_getCursorUnaryOperatorKind(path[i])
                                                                        : CXUnaryOperator_Invalid;
    };

    for (; at > 0; at--) {
        CXCursorKind parent = clang_getCursorKind(path[at - 1]);
        bool subscript = parent == CXCursor_ArraySubscriptExpr && first_child(path[at - 1], path[at]);
        bool through = parent == CXCursor_ParenExpr || parent == CXCursor_UnexposedExpr ||
                       unary(at - 1) == CXUnaryOperator_Deref || subscript;

        if (!through) {
            break;
        }

        passed = passed || subscript || unary(at - 1) == CXUnaryOperator_Deref;
    }

    CXCursorKind parent = at > 0 ? clang_getCursorKind(path[at - 1]) : CXCursor_UnexposedExpr;
    CXUnaryOperatorKind op = at > 0 ? unary(at - 1) : CXUnaryOperator_Invalid;
    bool left = at > 0 && first_child(path[at - 1], path[at]);
    bool assigned = parent == CXCursor_CompoundAssignOperator ||
                    (parent == CXCursor_BinaryOperator &&
                     clang_getCursorBinaryOperatorKind(path[at - 1]) == CXBinaryOperator_Assign);
    bool stepped = op == CXUnaryOperator_PreInc || op == CXUnaryOperator_PostInc || op == CXUnaryOperator_PreDec ||
                   op == CXUnaryOperator_PostDec;

    return parent == CXCursor_CallExpr && left ? 'c'
           : passed                          ? 'r'
           : op == CXUnaryOperator_AddrOf    ? 'a'
           : stepped || (assigned && left)   ? 'w'
                                             : 'r';
}

/**
 * Fill `accesses` with how the expansion in `probe`, a question's `__cove_value__` or `__cove_stmt__`, uses each
 * stand-in (stand_in_access), the first of `w`, `c`, `a` and `r` for one it uses several times, the address and null
 * pointer probes left out (probe_only).
 */
void read_accesses(CXCursor probe, std::string &accesses) {
    std::vector<CXCursor> path{probe};
    constexpr std::string_view ORDER = "wcar?";  // the strongest first; `?` for one not met
    std::function<void()> visit = [&]() {
        std::vector<CXCursor> children;
        clang_visitChildren(path.back(), visit_child, &children);
        std::erase_if(children, probe_only);
        bool deref = clang_getCursorKind(path.back()) == CXCursor_UnaryOperator &&
                     clang_getCursorUnaryOperatorKind(path.back()) == CXUnaryOperator_Deref;
        std::optional<size_t> n = deref && !children.empty() ? stand_in_cast(children.front()) : std::nullopt;

        if (n) {
            accesses.resize(std::max(accesses.size(), *n + 1), '?');
            char access = stand_in_access(path);
            accesses[*n] = ORDER.find(access) < ORDER.find(accesses[*n]) ? access : accesses[*n];
        }

        for (CXCursor child : n ? std::vector<CXCursor>{} : children) {
            path.push_back(child);
            visit();
            path.pop_back();
        }
    };
    visit();
}

/**
 * Read the probes of a question's parse into an answer (MacroAnswer), with libclang's first error in the question, and
 * the roles of the pieces of `roles` when it is not null (read_roles). The warning FALLS_OFF, matched by its fixed text
 * as read_roles matches libclang 18's, sets `falls_off` at any severity, a `-Werror` one included, and is no error.
 */
MacroAnswer HeaderReader::read_answer(CXTranslationUnit unit, const RoleProbe *roles) {
    MacroAnswer answer;
    answer.roles = roles != nullptr ? read_roles(unit, QUESTION_FILE, {*roles}).front() : std::vector<MacroRole>{};

    for (CXCursor top : children_of(clang_getTranslationUnitCursor(unit), CXCursor_TypedefDecl)) {
        if (take(clang_getCursorSpelling(top)) == "__cove_type__" && clang_isInvalidDeclaration(top) == 0) {
            answer.type = convert(clang_getTypedefDeclUnderlyingType(top));
        }
    }

    std::set<unsigned> error_lines;  // of the question

    for (unsigned i = 0; i < clang_getNumDiagnostics(unit); ++i) {
        CXDiagnostic diagnostic = clang_getDiagnostic(unit, i);
        CXString file;
        unsigned line = 0;
        clang_getPresumedLocation(clang_getDiagnosticLocation(diagnostic), &file, &line, nullptr);

        std::string text = take(clang_getDiagnosticSpelling(diagnostic));
        bool question = take(file) == QUESTION_FILE;
        answer.falls_off = answer.falls_off || (question && text == FALLS_OFF);

        if (clang_getDiagnosticSeverity(diagnostic) >= CXDiagnostic_Error && question && text != FALLS_OFF) {
            answer.problem = answer.problem.empty() ? text : answer.problem;
            error_lines.insert(line);
        }

        clang_disposeDiagnostic(diagnostic);
    }

    for (CXCursor top : children_of(clang_getTranslationUnitCursor(unit), CXCursor_FunctionDecl)) {
        std::string probe = take(clang_getCursorSpelling(top));

        for (CXCursor body : probe == "__cove_stmt__" || probe == "__cove_value__"
                                 ? children_of(top, CXCursor_CompoundStmt)
                                 : std::vector<CXCursor>{}) {
            for (CXCursor statement : children_of(body, CXCursor_DeclStmt)) {
                std::vector<CXCursor> declared = children_of(statement, CXCursor_VarDecl);
                std::ranges::copy(children_of(statement, CXCursor_FunctionDecl), std::back_inserter(declared));

                for (CXCursor decl : declared) {
                    // A value probe's type is that of the expression on its line, so libclang's recovery from an
                    // error there, as `typeof ("x")` from `("x" name)`, is no answer; a declaration's type is written.
                    unsigned line = 0;
                    clang_getPresumedLocation(clang_getCursorLocation(decl), nullptr, &line, nullptr);
                    bool valid = clang_isInvalidDeclaration(decl) == 0 &&
                                 (probe != "__cove_value__" || !error_lines.contains(line));
                    const SemType *type = valid ? convert(clang_getCursorType(decl)) : _types.unknown();

                    std::string name = take(clang_getCursorSpelling(decl));

                    if (probe == "__cove_stmt__") {
                        CKind kind = clang_getCursorKind(decl) == CXCursor_FunctionDecl ? CKind::Function
                                                                                        : CKind::Variable;
                        answer.declares.push_back({name, type, kind, declared_uses(unit, body, decl, name)});
                    } else if (valid && name == "__cove_result__") {
                        answer.value = convert(clang_getPointeeType(clang_getCursorType(decl)));
                    } else if (valid && name == "__cove_address__") {
                        answer.addressable = true;
                    } else if (valid && name == "__cove_null__") {
                        answer.null_pointer = true;
                    }
                }
            }
        }
    }

    CXCursor root = clang_getTranslationUnitCursor(unit);
    std::vector<CXCursor> tops = children_of(root, CXCursor_VarDecl);
    std::ranges::copy(children_of(root, CXCursor_FunctionDecl), std::back_inserter(tops));

    // A declaration of the question's own C other than a probe is the call's at file scope, unless libclang made it up
    // to recover from an error on its line, as from `f(1);`, which it reads as a declaration without a type.
    for (CXCursor top : tops) {
        CXString file;
        unsigned line = 0;
        clang_getPresumedLocation(clang_getCursorLocation(top), &file, &line, nullptr);
        bool own = take(file) == QUESTION_FILE && !take(clang_getCursorSpelling(top)).starts_with("__cove_") &&
                   clang_isInvalidDeclaration(top) == 0 && !error_lines.contains(line);
        answer.declares_at_file_scope = answer.declares_at_file_scope || own;
    }

    answer.references = question_references(unit);

    // Only from a probe C accepts: a value probe with a type, as its address and null pointer lines may be errors.
    for (CXCursor top : children_of(root, CXCursor_FunctionDecl)) {
        std::string probe = take(clang_getCursorSpelling(top));

        bool accepted = probe == "__cove_stmt__" ? answer.problem.empty() : answer.value != nullptr;

        if ((probe == "__cove_stmt__" || probe == "__cove_value__") && accepted) {
            read_accesses(top, answer.accesses);
            answer.effects = answer.effects.value_or(false) || has_effects(top);
        }
    }

    return answer;
}

const MacroAnswer &HeaderReader::ask(const Module &module, const std::string &snippet,
                                     const std::vector<TagInfo *> &cove_tags, std::optional<uint32_t> line,
                                     const RoleProbe *probe, bool warnings) {
    std::string key;
    std::vector<CHeaderLine> lines = context(module, key);
    std::string applying;  // per own preprocessor line, `1` when it applies at `line` (macro_at)

    for (uint32_t d = 0; d < module.directive_lines.size(); ++d) {
        applying += line && module.directive_applies(d, *line) ? '1' : '0';
    }

    std::string digest = text_digest(key + "\n" + applying + "\n" + snippet);
    auto [answer, is_new] = _answers.try_emplace(digest);

    if (!is_new) {
        return answer->second;
    }

    if (auto cached = _cached.find(digest); cached != _cached.end()) {
        answer->second = decoded(cached->second, cove_tags);
        _encoded[digest] = cached->second;

        return answer->second;
    }

    std::string source = question_source(module, lines, applying) + "#line 1 \"" + std::string(QUESTION_FILE) +
                         "\"\n" + snippet;
    CXTranslationUnit unit = question_unit(key, source, warnings);
    _question_tags = cove_tags;
    MacroAnswer unread;
    unread.problem = "libclang cannot read the C headers";
    answer->second = unit != nullptr ? read_answer(unit, probe) : unread;
    _encoded[digest] = unit != nullptr ? encoded(answer->second, cove_tags) : "";
    _asked = true;
    _question_tags.clear();

    return answer->second;
}

/**
 * An answer as save_answers writes it: its types (write_type), their tags by the header cache's index or as `c<k>` for
 * the `k`th of `cove_tags`, then `result <type> <value> <declares_at_file_scope> <addressable> <null_pointer>
 * <falls_off>`, a `declared <type> <kind> <uses> <name>` line per name (uses_word), a `roles` line (role_word), an
 * `accesses` line, `-` for none, a `references` line (uses_word) and a `problem` line; "" for one whose types hold
 * another tag, which only this run's parses know.
 */
std::string HeaderReader::encoded(const MacroAnswer &answer, const std::vector<TagInfo *> &cove_tags) {
    std::ostringstream out;
    std::unordered_map<const SemType *, size_t> ids{{nullptr, 0}};
    bool kept = true;
    auto tag_field = [&](const TagInfo *tag) {
        auto cove = std::ranges::find(cove_tags, tag);
        auto header = _tag_ids.find(tag);
        kept = kept && (cove != cove_tags.end() || header != _tag_ids.end());

        return cove != cove_tags.end() ? "c" + std::to_string(cove - cove_tags.begin())
               : header != _tag_ids.end() ? std::to_string(header->second)
                                          : "0";
    };
    size_t type = write_type(answer.type, out, ids, tag_field);
    size_t value = write_type(answer.value, out, ids, tag_field);
    std::vector<size_t> declared;

    for (const MacroAnswer::Declared &name : answer.declares) {
        declared.push_back(write_type(name.type, out, ids, tag_field));
    }

    out << "result " << type << ' ' << value << ' ' << static_cast<int>(answer.declares_at_file_scope) << ' '
        << static_cast<int>(answer.addressable) << ' ' << static_cast<int>(answer.null_pointer) << ' '
        << static_cast<int>(answer.falls_off) << '\n';

    for (size_t i = 0; i < declared.size(); i++) {
        std::vector<std::string> uses;
        std::ranges::transform(answer.declares[i].uses, std::back_inserter(uses), [](uint16_t k) { return std::to_string(k); });
        out << "declared " << declared[i] << ' ' << static_cast<int>(answer.declares[i].kind) << ' ' << uses_word(uses)
            << ' ' << answer.declares[i].name << '\n';
    }

    out << "roles " << role_word(answer.roles) << '\n';
    out << "accesses " << (answer.accesses.empty() ? "-" : answer.accesses) << '\n';
    out << "effects " << (answer.effects ? std::to_string(static_cast<int>(*answer.effects)) : "-") << '\n';
    out << "references " << uses_word(answer.references) << '\n';
    out << "problem " << answer.problem << '\n';

    return kept ? out.str() : "";
}

/** The answer that `text`, from encoded, holds for a question whose Cove tags are `cove_tags`. */
MacroAnswer HeaderReader::decoded(const std::string &text, const std::vector<TagInfo *> &cove_tags) {
    std::istringstream in(text);
    std::vector<const SemType *> types{nullptr};
    MacroAnswer answer;
    auto tag_at = [&](const std::string &field) {
        return field.starts_with("c") ? cove_tags.at(std::stoul(field.substr(1))) : _tag_list.at(std::stoul(field));
    };

    for (std::string word; in >> word;) {
        size_t type = 0;
        size_t value = 0;

        if (word == "type") {
            types.push_back(read_type(in, tag_at, types));
        } else if (word == "result") {
            in >> type >> value >> answer.declares_at_file_scope >> answer.addressable >> answer.null_pointer >>
                answer.falls_off;
            answer.type = types.at(type);
            answer.value = types.at(value);
        } else if (word == "declared") {
            int kind = 0;
            std::string uses;
            in >> type >> kind >> uses;
            in.get();  // the space before the name
            std::string name;
            std::getline(in, name);
            answer.declares.push_back({name, types.at(type), static_cast<CKind>(kind), {}});

            for (const std::string &use : read_uses_word(uses)) {
                answer.declares.back().uses.push_back(static_cast<uint16_t>(std::stoul(use)));
            }
        } else if (word == "roles") {
            in >> word;
            answer.roles = read_role_word(word);
        } else if (word == "accesses") {
            in >> word;
            answer.accesses = word == "-" ? "" : word;
        } else if (word == "effects") {
            in >> word;
            answer.effects = word == "-" ? std::nullopt : std::optional(word == "1");
        } else if (word == "references") {
            in >> word;
            answer.references = read_uses_word(word);
        } else if (word == "problem") {
            in.get();  // the space before the problem, which holds spaces
            std::getline(in, answer.problem);
        }
    }

    return answer;
}

/**
 * Read `cove-c-macros.cache` into `_cached`, when its first line is the digest of the rest and its second line the
 * header cache's digest, which its tags' indexes and its questions' C files depend on: per answer, a line `answer
 * <digest>`, then encoded's lines.
 */
void HeaderReader::load_answers() {
    std::string text;

    if (_program.c_headers_digest.empty() || !read_file(_c_dir + "/" + ANSWERS_FILE, text)) {
        return;
    }

    size_t end = std::min(text.find('\n'), text.size());
    std::istringstream in(text.substr(std::min(end + 1, text.size())));
    std::string line;

    if (text.substr(0, end) != text_digest(text.substr(end)) || !std::getline(in, line) ||
        line != _program.c_headers_digest) {
        return;
    }

    for (std::string digest; std::getline(in, line);) {
        if (line.starts_with("answer ")) {
            digest = line.substr(std::string_view("answer ").size());
        } else {
            _cached[digest] += line + "\n";
        }
    }
}

/** Write the answers this run used to `cove-c-macros.cache` (load_answers), when it asked a new question. */
bool HeaderReader::save_answers() {
    if (!_asked || _program.c_headers_digest.empty()) {
        return true;
    }

    std::string text = "\n" + _program.c_headers_digest + "\n";

    for (const auto &[digest, lines] : _encoded) {
        text += lines.empty() ? "" : "answer " + digest + "\n" + lines;
    }

    return write_file(_c_dir + "/" + ANSWERS_FILE, text_digest(text) + text);
}

} // namespace

CFileDeclaration find_in_c_file(const Module &module, const std::string &key) {
    const Context *context = module.c_context;
    size_t headers = module.c_file_lines.size();

    if (context == nullptr) {
        return {};
    }

    for (size_t own : {OWN_DEFINES, OWN_INCLUDES}) {
        if (context->names[headers + own].has(key)) {
            return {&context->names[headers + own], nullptr};
        }
    }

    for (const std::vector<CDeclarations> *entries : {&context->names, &context->hidden}) {
        for (size_t i = 0; i < headers; ++i) {
            if ((*entries)[i].has(key)) {
                return {&(*entries)[i], &module.c_file_lines[i]};
            }
        }
    }

    // The command line's macros come before the headers, so a header's definition of the name is the one C reads.
    const CDeclarations &command_line = context->names[headers + COMMAND_LINE];

    return command_line.has(key) ? CFileDeclaration{&command_line, nullptr} : CFileDeclaration{};
}

TagInfo *c_tag_in(const Module &module, TagKind kind, const std::string &name) {
    std::string key = c_tag_key(kind, name);
    const CDeclarations *entry = find_in_c_file(module, key).entry;

    return entry != nullptr ? entry->tags.at(key).tag : nullptr;
}

MacroAt macro_at(const Program &program, const Module &module, const std::string &name, MacroScope scope,
                 uint32_t line) {
    const Context *context = module.c_context;
    size_t headers = module.c_file_lines.size();
    MacroAt at;
    auto take_first = [&](const CDeclarations &entry) {
        auto found = entry.macros.find(name);
        at.macro = at.macro == nullptr && found != entry.macros.end() ? &found->second : at.macro;
    };

    // The headers leave a macro in one entry, or with strict visibility in each that sees its file, the same.
    for (size_t i = 0; context != nullptr && i < headers; ++i) {
        take_first(context->names[i]);
        take_first(context->hidden[i]);
    }

    if (context != nullptr) {
        take_first(context->names[headers + COMMAND_LINE]);
    }

    take_first(program.predefined_macros);

    for (uint32_t d = 0; context != nullptr && scope == MacroScope::Code && d < context->own_macros.size(); ++d) {
        auto found = context->own_macros[d].macros.find(name);

        if (!module.directive_applies(d, line)) {
            continue;
        }

        if (found != context->own_macros[d].macros.end()) {
            at = {&found->second, 0};
        } else if (std::ranges::find(context->own_removed[d], name) != context->own_removed[d].end()) {
            at = {nullptr, module.directive_lines[d].first};
        }
    }

    return at;
}

const CName *replacing_macro(const Program &program, const Module &module, const Ident &name, MacroScope scope,
                             bool called) {
    const CName *macro = macro_at(program, module, name.name, scope, name.loc.line).macro;

    return macro != nullptr && (!macro->function_like || called) ? macro : nullptr;
}

namespace {

/** True for a character of an identifier or a number. */
bool word_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

/** The first token of `text`, a macro argument as written: a run of identifier characters, else one character. */
std::string first_token(std::string_view text) {
    size_t begin = text.find_first_not_of(" \t\n");
    size_t end = begin;

    while (end < text.size() && word_char(text[end])) {
        end++;
    }

    return begin == text.npos ? "" : std::string(text.substr(begin, std::max(end, begin + 1) - begin));
}

/** The last token of `text`, as first_token reads one. */
std::string last_token(std::string_view text) {
    size_t end = text.find_last_not_of(" \t\n");
    size_t begin = end;

    while (begin != text.npos && begin > 0 && word_char(text[end]) && word_char(text[begin - 1])) {
        begin--;
    }

    return end == text.npos ? "" : std::string(text.substr(begin, end - begin + 1));
}

/** The text a `##` operand of `macro` stands for in a call with `pieces`: an argument, the variadic ones joined, or itself. */
std::string operand_text(const CName &macro, const std::string &operand, const std::vector<std::string> &pieces) {
    bool parameter = operand.size() > 1 && operand[0] == '#' &&
                     std::ranges::all_of(operand.substr(1), [](char c) { return std::isdigit(c) != 0; });
    size_t index = parameter ? std::stoul(operand.substr(1)) : 0;
    std::string text;

    for (size_t i = index; parameter && i < pieces.size() && (i == index || (macro.variadic && index == macro.params)); i++) {
        text += (i > index ? "," : "") + pieces[i];
    }

    return parameter ? text : operand;
}

} // namespace

std::vector<std::string> pasted_names(const CName &macro, const std::vector<std::string> &pieces) {
    std::vector<std::string> formed;  // the token each chain of `##` forms, its last one

    for (size_t i = 0; i < macro.pastes.size(); i++) {
        const auto &[left, right] = macro.pastes[i];
        std::string before = i > 0 ? operand_text(macro, macro.pastes[i - 1].second, pieces) : "";
        bool one_token = before.find_first_not_of(" \t\n") == std::string::npos || first_token(before) == last_token(before);

        // `a ## b ## c` pastes c onto what a ## b formed, unless b's argument holds several tokens.
        if (left == "##" && one_token && !formed.empty()) {
            std::string joined = formed.back() + first_token(operand_text(macro, right, pieces));
            formed.back() = joined;
            continue;
        }

        std::string lhs = left == "##" ? last_token(before) : last_token(operand_text(macro, left, pieces));
        formed.push_back(lhs + first_token(operand_text(macro, right, pieces)));
    }

    std::erase_if(formed, [](const std::string &token) {
        return token.empty() || std::isdigit(static_cast<unsigned char>(token[0])) != 0 || !std::ranges::all_of(token, word_char);
    });

    return formed;
}

bool pastes_arguments(const CName &macro) {
    auto parameter = [](const std::string &operand) { return operand.size() > 1 && operand[0] == '#'; };

    return std::ranges::any_of(macro.pastes, [&](const auto &paste) { return parameter(paste.first) || parameter(paste.second); });
}

void close_written_names(Program &program) {
    for (const auto &module : program.modules) {
        const Context *context = module->c_context;
        std::vector<std::string> pending(module->written_names.begin(), module->written_names.end());

        while (context != nullptr && !pending.empty()) {
            std::string name = std::move(pending.back());
            pending.pop_back();

            // Every definition of the name the module's C file has, its own lines' and the hidden ones' included.
            for (size_t index = 0; index < context->entries(); ++index) {
                auto macro = context->entry(index).macros.find(name);

                const CName *found = macro != context->entry(index).macros.end() ? &macro->second : nullptr;
                std::vector<std::string> reached = found != nullptr ? found->uses : std::vector<std::string>{};

                if (found != nullptr && !pastes_arguments(*found)) {
                    std::ranges::copy(pasted_names(*found, {}), std::back_inserter(reached));
                }

                for (const std::string &use : reached) {
                    if (module->written_names.insert(use).second) {
                        pending.push_back(use);
                    }
                }
            }
        }
    }
}

bool is_reserved_c_name(const std::string &key) {
    return key.substr(key.find(' ') + 1).starts_with("__");  // `struct __x` holds one space, a plain name none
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

const MacroAnswer &CReader::ask(const Module &module, const std::string &snippet,
                                const std::vector<TagInfo *> &cove_tags, std::optional<uint32_t> line,
                                const RoleProbe *probe) {
    return _state->reader.ask(module, snippet, cove_tags, line, probe);
}

const std::vector<MacroRole> &CReader::macro_roles(const Module &module, const RoleProbe &probe,
                                                   std::optional<uint32_t> line) {
    return ask(module, marker_structs(probe.shape.size()) + role_probes(probe, 0), {}, line, &probe).roles;
}

const MacroAnswer &CReader::macro_call(const Module &module, const std::string &text, std::optional<uint32_t> line) {
    return ask(module, "typedef " + text + " __cove_type__;\nvoid __cove_stmt__(void) {\n    " + text + ";\n}\n", {},
               line);
}

const MacroAnswer &CReader::returns(const Module &module, const std::string &name, const SemType *function,
                                    std::optional<uint32_t> line) {
    std::string arguments;

    for (const SemType *param : function->params) {
        arguments += arguments.empty() ? "" : ", ";
        arguments += "(*(__typeof__(" + c_declaration(param, "") + ") *)0)";
    }

    return _state->reader.ask(module, "int __cove_returns__(void) {\n    " + name + "(" + arguments + ");\n}\n", {},
                              line, nullptr, true);
}

bool CReader::save() {
    return _state->reader.save_answers();
}

bool CReader::read() {
    Program &program = _program;
    HeaderReader &reader = _state->reader;
    bool cached = reader.load_cache();

    for (const auto &module : program.modules) {
        if (!reader.read_exports(*module)) {
            return false;
        }

        drop_macros(module->c_exported, module->c_exported_hidden);
    }

    // Every macro of every module's C file, its own lines' too (mock_refusal, the checker's member rule), and every
    // name and tag one declares, and the predefined macros (check_c_names).
    for (Context &context : program.c_contexts | std::views::values) {
        for (size_t index = 0; index < context.entries(); ++index) {
            const CDeclarations &entry = context.entry(index);

            for (const std::string &name : entry.macros | std::views::keys) {
                program.c_macros.insert(name);
            }

            for (const auto *names : {&entry.macros, &entry.typedefs, &entry.values}) {
                for (const std::string &name : *names | std::views::keys) {
                    program.c_identifiers.insert(name);
                }
            }

            for (const std::string &tag : entry.tags | std::views::keys) {
                program.c_identifiers.insert(tag.substr(tag.find(' ') + 1));
            }
        }
    }

    for (const std::string &name : program.predefined_macros.macros | std::views::keys) {
        program.c_identifiers.insert(name);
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
        drop_macros(module->c_exported, module->c_exported_hidden);
    }

    for (const auto &module : program.modules) {
        merge(module->c_visible, module->c_exported);
        merge(module->c_visible_hidden, module->c_exported_hidden);

        for (const Import &import : module->imports.imports) {
            if (import.target != nullptr) {
                merge(module->c_visible, import.target->c_exported);
                merge(module->c_visible_hidden, import.target->c_exported_hidden);
            }
        }

        // Last, as a header's definition of a name follows the command line's in the module's C file (spec 2.4).
        if (module->c_context != nullptr) {
            CDeclarations command_line = module->c_context->names[module->c_file_lines.size() + COMMAND_LINE];
            erase_names(command_line, is_reserved_c_name);
            merge(module->c_visible, command_line);
        }

        drop_macros(module->c_visible, module->c_visible_hidden);
    }

    bool saved = cached || reader.save_cache();
    reader.load_answers();

    return saved;
}

} // namespace cove
