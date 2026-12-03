// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_headers.h"

#include <clang-c/Index.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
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

/** Prefix of the probe variable type_macros declares for each macro: `__cove_macro_EOF`. */
constexpr std::string_view PROBE_PREFIX = "__cove_macro_";

/** Prefix of the probe variable type_macros declares for each macro to ask whether C takes its address. */
constexpr std::string_view ADDRESS_PROBE_PREFIX = "__cove_addr_";

/** Prefix of the probe typedef type_macros declares for each macro: `__cove_type_u8`. */
constexpr std::string_view TYPE_PROBE_PREFIX = "__cove_type_";

/** The marker a role probe passes as a macro's argument `i`: `__cove_arg_0__` (role_probes). */
constexpr std::string_view ARGUMENT_MARKER = "__cove_arg_";

/** The struct a role probe gives marker `k` as its type, `struct __cove_of_0`, whose members it names (role_probes). */
constexpr std::string_view MARKER_STRUCT = "__cove_of_";

/** The file name `#line` gives the header probe parse's role probes, after the value probes (type_macros). */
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
                           const RoleProbe *probe, bool warnings = false);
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
    void type_macros(CXIndex index, CXTranslationUnit unit, const std::string &headers);
    const SemType *expansion_type(CXCursor probe);
    void attribute_files_strictly(CXTranslationUnit unit, const std::vector<CHeaderLine> &lines);
    void record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out, uint32_t directive);
    const SemType *convert(CXType type);
    const SemType *convert_unqualified(CXType type);
    const SemType *convert_function(CXType type);
    TagInfo &tag_of(CXCursor declaration);
    void collect_fields(CXType record, std::vector<Field> &out);
    std::string assert_file();
    void note_contents(CXTranslationUnit unit, CXFile file);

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
    std::vector<unsigned> _starts;  // the line where each of its own preprocessor lines starts (directives_source)
    CXFile _own_file = nullptr;     // the in-memory file, which holds its own `#define`s
    FileLines _lines_of;            // each file of the unit: the entry of the line whose `#include` first brought it
    FileLines _private_lines_of;    // each file: the lines whose header reaches it through private files
    std::unordered_map<CXFile, uint32_t> _own_directive_of;  // each file an own `#include` first brought: its index
    bool _strict = false;                                    // the unit is read with strict visibility
    bool _assert_read = false;  // Program::c_assert_file is set (record)
    std::unordered_map<std::string, const SemType *> _macro_types;       // each typed macro of the file being read
    std::unordered_map<std::string, WideInt> _macro_constants;           // each of its integer constant macros' value
    std::unordered_set<std::string> _macro_addressable;                  // each of its macros C takes the address of
    std::unordered_map<std::string, const SemType *> _macro_type_names;  // each of its macros naming a type
    std::unordered_map<std::string, std::vector<MacroRole>> _macro_roles;  // each function-like macro's CName::roles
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

/** What a macro's definition says before its expansion is read. */
struct MacroShape {
    bool function_like = false;  // CName::function_like
    size_t parameters = 0;       // its variadic part counted as one
    bool variadic = false;       // CName::variadic
    bool parenthesized = false;  // CName::parenthesized
    bool balanced = true;        // each `(`, `[` and `{` of its replacement list closes, in order, and none first
    std::vector<std::string> uses;  // CName::uses
};

/**
 * The shape of the macro `cursor`, from its tokens: function-like when a `(` follows its name directly, then the
 * parameters to the first `)`, each an identifier or `...` between commas, then its replacement list, whose
 * identifiers other than the parameters are its uses. Its tokens say so where libclang's
 * clang_Cursor_isMacroFunctionLike answers for the end of the file, after an `#undef` of the module; a macro without a
 * file, a built-in or predefined one, has no tokens, and that answer.
 */
MacroShape macro_shape(CXCursor cursor) {
    CXTranslationUnit unit = clang_Cursor_getTranslationUnit(cursor);
    CXToken *tokens = nullptr;
    unsigned count = 0;
    clang_tokenize(unit, clang_getCursorExtent(cursor), &tokens, &count);
    std::vector<std::string> text;
    std::vector<unsigned> offsets;

    for (unsigned i = 0; i < count; i++) {
        text.push_back(take(clang_getTokenSpelling(unit, tokens[i])));
        offsets.push_back(0);
        clang_getSpellingLocation(clang_getTokenLocation(unit, tokens[i]), nullptr, nullptr, nullptr, &offsets.back());
    }

    clang_disposeTokens(unit, tokens, count);
    MacroShape shape;
    shape.function_like = count == 0 ? clang_Cursor_isMacroFunctionLike(cursor) != 0
                                     : count > 1 && text[1] == "(" && offsets[1] == offsets[0] + text[0].size();
    auto close_at = shape.function_like ? std::ranges::find(text, ")") : text.begin();
    auto close = static_cast<size_t>(close_at - text.begin());  // the token before the replacement list
    std::vector<std::string> parameters(text.begin() + std::min<ptrdiff_t>(2, close_at - text.begin()), close_at);
    auto identifier = [](const std::string &token) {
        return std::isalpha(static_cast<unsigned char>(token[0])) != 0 || token[0] == '_';
    };

    for (size_t i = close + 1; i < text.size(); i++) {
        if (identifier(text[i]) && std::ranges::find(parameters, text[i]) == parameters.end()) {
            shape.uses.push_back(text[i]);
        }
    }

    if (!shape.function_like) {
        return shape;
    }

    bool listed = close > 2 && close < text.size();  // after the name and `(`
    shape.parameters = listed ? static_cast<size_t>(std::count(text.begin(), close_at, ",")) + 1 : 0;
    shape.variadic = listed && text[close - 1] == "...";  // `...` or GNU's `args...`
    std::string open;  // the brackets of the replacement list still open, innermost last

    for (size_t i = close + 1; i < text.size() && shape.balanced; i++) {
        size_t closes = text[i].size() == 1 ? std::string_view(")]}").find(text[i][0]) : std::string_view::npos;

        if (text[i] == "(" || text[i] == "[" || text[i] == "{") {
            open += text[i];
        } else if (closes != std::string_view::npos) {
            shape.balanced = !open.empty() && open.back() == "([{"[closes];
            open = shape.balanced ? open.substr(0, open.size() - 1) : open;
        }
    }

    shape.balanced = shape.balanced && open.empty();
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
 * `clang_visitChildren`'s callback: append each probe variable, address probe and probe typedef to the
 * `std::vector<CXCursor>` in `probes`.
 */
CXChildVisitResult visit_probe(CXCursor cursor, CXCursor /*parent*/, CXClientData probes) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    std::string name = take(clang_getCursorSpelling(cursor));

    if ((kind == CXCursor_VarDecl && (name.starts_with(PROBE_PREFIX) || name.starts_with(ADDRESS_PROBE_PREFIX))) ||
        (kind == CXCursor_TypedefDecl && name.starts_with(TYPE_PROBE_PREFIX))) {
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

/** `uses`, CName::uses, as the header cache writes it: comma-separated, `-` for none. */
std::string uses_word(const std::vector<std::string> &uses) {
    std::string word;

    for (const std::string &name : uses) {
        word += (word.empty() ? "" : ",") + name;
    }

    return word.empty() ? "-" : word;
}

/** The uses uses_word wrote as `word`. */
std::vector<std::string> read_uses_word(const std::string &word) {
    std::vector<std::string> uses;
    std::istringstream in(word == "-" ? "" : word);

    for (std::string name; std::getline(in, name, ',');) {
        uses.push_back(name);
    }

    return uses;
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

/** The index of the module's own preprocessor line that `line` of the in-memory file belongs to (directives_source). */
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

    // A name reserved for the implementation (C23 7.1.3), such as `__off_t`, is recorded for the line that first
    // brought its file, also with strict visibility: drop_unlisted leaves it out unless the module lists it, and a
    // listed name may come from any header its own headers include (spec 2.4).
    const FileLines &lines_of = _strict && !name.starts_with("__") ? _private_lines_of : _lines_of;
    auto lines = lines_of.find(file);
    auto first = _lines_of.find(file);
    auto own = _own_directive_of.find(file);
    std::vector<CDeclarations *> entries;  // where the declaration goes
    uint32_t directive = 0;               // 1 + the index of the module's own line that brings it (CName::directive)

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

    // A built-in macro: every module's C sees it.
    if (kind == CXCursor_MacroDefinition && entries.empty()) {
        _program.c_macros.insert(name);
    }

    if (kind == CXCursor_MacroDefinition && file == nullptr) {
        record(cursor, kind, name, _program.predefined_macros, 0);
    }
}

/**
 * Add the typedef, function, variable, enumeration constant or macro `cursor` declares as `name` to `out`. At the first
 * macro `assert` of a system header, set `Program::c_assert_file` too, which parses `#include <assert.h>` (assert_file).
 *
 * @param directive - 1 + the index of the module's own preprocessor line that brings it, or 0 (CName::directive).
 */
void HeaderReader::record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out,
                          uint32_t directive) {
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

        if (kind == CXCursor_EnumConstantDecl) {
            c->constant = enum_constant_value(cursor);
            c->enum_type = convert(clang_getCursorType(clang_getCursorSemanticParent(cursor)));
        }
    } else if (kind == CXCursor_MacroDefinition) {
        auto typed = _macro_types.find(name);
        auto named = _macro_type_names.find(name);
        const SemType *type = named != _macro_type_names.end() ? named->second
                              : typed != _macro_types.end()    ? typed->second
                                                               : _types.unknown();
        bool addressable = _macro_addressable.contains(name);
        c = &(out.macros[name] = CName{.type = type, .kind = CKind::Macro, .addressable = addressable});
        MacroShape shape = macro_shape(cursor);
        c->function_like = shape.function_like;
        c->params = static_cast<uint8_t>(shape.parameters - (shape.variadic ? 1 : 0));
        c->variadic = shape.variadic;
        c->parenthesized = shape.parenthesized;
        c->names_type = named != _macro_type_names.end();
        c->uses = std::move(shape.uses);
        auto constant = _macro_constants.find(name);
        c->constant = constant != _macro_constants.end() ? std::optional(constant->second) : std::nullopt;
        auto roles = _macro_roles.find(name);
        c->roles = roles != _macro_roles.end() ? roles->second : std::vector<MacroRole>{};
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
    }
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

/**
 * Give each file of `unit` the lines of `imports` whose header reaches it through private files only (strict
 * visibility, spec 2.4). Every `#include` counts, also one a guard skips, so the order of the lines does not matter.
 */
void HeaderReader::attribute_files_strictly(CXTranslationUnit unit, const std::vector<CHeaderLine> &lines) {
    IncludeGraph includes;
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_include_directive, &includes);

    using FileId = std::array<unsigned long long, 3>;
    std::map<FileId, CXFile> by_id;  // each file of the unit as its locations name it (_lines_of)
    auto id_of = [](CXFile file) {
        CXFileUniqueID id{};
        clang_getFileUniqueID(file, &id);

        return std::to_array(id.data);
    };

    for (const auto &[file, first] : _lines_of) {
        by_id.emplace(id_of(file), file);
    }

    // An include directive names its file by the include's spelling, a file `--unsaved` gives by the path read in its
    // place (unsaved_c_files): one file, which the unit's locations name as the latter.
    for (std::vector<CXFile> &files : includes | std::views::values) {
        for (CXFile &file : files) {
            auto found = by_id.find(id_of(file));
            file = found != by_id.end() ? found->second : file;
        }
    }

    // The in-memory file includes one header per line of `lines`, in order, then those of the module's own lines; a
    // copy, as the walk inserts into the map.
    std::vector<CXFile> headers = includes[clang_getFile(unit, _path.c_str())];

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

/**
 * Fill `_macro_types` with the type of each object-like macro of `unit` whose expansion is an expression,
 * `_macro_constants` with the value of each that is an integer constant (spec 7.13), `_macro_addressable` with each
 * whose expansion C can take the address of (spec 3.4 step 6), `_macro_type_names` with the type of each whose
 * expansion is a type (spec 2.4), and `_macro_roles` with the roles of the arguments of a call of each function-like
 * macro's canonical shape, one piece per parameter (read_roles). The expansions are read by parsing `headers`, the file
 * `unit` was parsed from, again with probes after it for each macro a file defines: `static __auto_type
 * __cove_macro_EOF = (EOF);`, `static __typeof__(&(EOF)) __cove_addr_EOF;`, which C's `&` makes valid exactly for a
 * function designator or an lvalue that is no bit-field (C23 6.5.3.2), and `typedef EOF __cove_type_EOF;`; and for a
 * function-like one with parameters, unless its name starts with `__` or its replacement list does not balance its
 * brackets, which would swallow the probes after it, a role probe (role_probes).
 */
void HeaderReader::type_macros(CXIndex index, CXTranslationUnit unit, const std::string &headers) {
    std::vector<CXCursor> macros;  // in definition order; a redefined macro's second probe is a redefinition error
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_macro_name, &macros);
    std::string source = headers;
    std::vector<RoleProbe> calls;  // the role probes, in order
    size_t pieces = 0;             // the largest piece count among them

    for (CXCursor macro : macros) {
        std::string name = take(clang_getCursorSpelling(macro));
        MacroShape shape = macro_shape(macro);

        if (!shape.function_like) {
            source += "static __auto_type " + std::string(PROBE_PREFIX) + name + " = (" + name + ");\n";
            source += "static __typeof__(&(" + name + ")) " + std::string(ADDRESS_PROBE_PREFIX) + name + ";\n";
            source += "typedef " + name + " " + std::string(TYPE_PROBE_PREFIX) + name + ";\n";
        } else if (shape.parameters > 0 && shape.balanced && !name.starts_with("__")) {
            calls.push_back({name, std::string(shape.parameters, 'a')});
            pieces = std::max(pieces, shape.parameters);
        }
    }

    source += "#line 1 \"" + std::string(ROLES_FILE) + "\"\n" + marker_structs(pieces);

    for (size_t i = 0; i < calls.size(); i++) {
        source += role_probes(calls[i], i);
    }

    // Many probes are errors, such as each macro that is not a constant. None is reported, and none stops the parse.
    // The role probes are function bodies, so the parse reads bodies; every error is reported, each once.
    CXUnsavedFile file{_path.c_str(), source.data(), source.size()};
    CXTranslationUnit probes_unit = nullptr;
    std::vector<const char *> args = _args;
    args.insert(args.end(), ROLE_FLAGS.begin(), ROLE_FLAGS.end());
    _macro_types.clear();
    _macro_constants.clear();
    _macro_addressable.clear();
    _macro_type_names.clear();
    _macro_roles.clear();

    std::vector<CXUnsavedFile> files = unsaved_c_files(file);

    if (clang_parseTranslationUnit2(index, _path.c_str(), args.data(), static_cast<int>(args.size()), files.data(),
                                    static_cast<unsigned>(files.size()), CXTranslationUnit_None,
                                    &probes_unit) != CXError_Success) {
        return;  // every macro keeps the unknown type
    }

    std::vector<CXCursor> probes;
    clang_visitChildren(clang_getTranslationUnitCursor(probes_unit), visit_probe, &probes);

    for (CXCursor probe : probes) {
        std::string name = take(clang_getCursorSpelling(probe));

        if (clang_getCursorKind(probe) == CXCursor_TypedefDecl && clang_isInvalidDeclaration(probe) == 0) {
            const SemType *type = convert(clang_getTypedefDeclUnderlyingType(probe));
            _macro_type_names[name.substr(TYPE_PROBE_PREFIX.size())] = type;
        } else if (name.starts_with(ADDRESS_PROBE_PREFIX)) {
            if (clang_isInvalidDeclaration(probe) == 0) {
                _macro_addressable.insert(name.substr(ADDRESS_PROBE_PREFIX.size()));
            }
        } else if (const SemType *type = expansion_type(probe)) {
            std::string macro = name.substr(PROBE_PREFIX.size());
            _macro_types[macro] = type;
            std::optional<WideInt> value = is_integer(type) ? probe_value(probe) : std::nullopt;

            if (value.has_value()) {
                _macro_constants[macro] = *value;
            }
        }
    }

    std::vector<std::vector<MacroRole>> roles = read_roles(probes_unit, ROLES_FILE, calls);

    for (size_t i = 0; i < calls.size(); i++) {
        _macro_roles[calls[i].callee] = std::move(roles[i]);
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

    std::string spelling = take(clang_getTypeSpelling(clang_getUnqualifiedType(type)));  // convert adds them

    // `double _Complex` by its element type; GNU's complex integers stay unknown.
    if (type.kind == CXType_Complex) {
        constexpr auto COMPLEX_KINDS = std::to_array<std::pair<CXTypeKind, BuiltinKind>>({
            {CXType_Float, BuiltinKind::FloatComplex}, {CXType_Double, BuiltinKind::DoubleComplex},
            {CXType_LongDouble, BuiltinKind::LongDoubleComplex},
        });
        CXTypeKind element = clang_getElementType(type).kind;
        const auto *row = std::ranges::find(COMPLEX_KINDS, element, &std::pair<CXTypeKind, BuiltinKind>::first);

        return row != COMPLEX_KINDS.end() ? _types.builtin(row->second) : _types.unknown(spelling);
    }

    // libclang 18 has no kind for a bit-precise type, which it spells `_BitInt(24)` or `unsigned _BitInt(24)`.
    constexpr std::string_view UNSIGNED = "unsigned ";
    constexpr std::string_view BIT_INT = "_BitInt(";
    bool is_unsigned = spelling.starts_with(UNSIGNED);
    std::string bits = spelling.substr(is_unsigned ? UNSIGNED.size() : 0);

    if (type.kind == CXType_Unexposed && bits.starts_with(BIT_INT) && bits.ends_with(")")) {
        long long width = decimal_count(bits.substr(BIT_INT.size(), bits.size() - BIT_INT.size() - 1));

        return width > 0 ? _types.bit_int(is_unsigned, static_cast<uint32_t>(width)) : _types.unknown(spelling);
    }

    // gcc's `vector_size` and clang's `ext_vector_type` (spec 7.11).
    if (type.kind == CXType_Vector || type.kind == CXType_ExtVector) {
        const SemType *lane = _types.without_quals(convert(clang_getElementType(type)));
        long long lanes = clang_getNumElements(type);

        return valid_vector(lane, lanes) ? _types.vector(lane, static_cast<uint8_t>(lanes)) : _types.unknown(spelling);
    }

    return _types.unknown(spelling);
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
            out.push_back(Field{std::move(name), convert(type), false, Loc{}, place_of(field),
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

std::string directives_source(const Module &module, unsigned first_line, std::vector<unsigned> *starts) {
    std::string source;
    unsigned line = first_line;  // where the next chunk's `#line` goes

    for (const std::string &chunk : directive_chunks(module)) {
        if (starts != nullptr) {
            starts->push_back(line + 1);
        }

        source += chunk;
        line += static_cast<unsigned>(std::ranges::count(chunk, '\n'));
    }

    return source;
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
 * `#include`, then its own preprocessor lines (directives_source), whose starts go to `starts` when it is not null.
 */
std::string HeaderReader::context_source(const Module &module, const std::vector<CHeaderLine> &lines,
                                         std::vector<unsigned> *starts) const {
    auto first_line = static_cast<unsigned>(_command_lines + lines.size() * LINES_PER_HEADER) + 1;

    return _command_line + headers_source(lines) + directives_source(module, first_line, starts);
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
 * file belongs to, with strict visibility if `strict`; false after reporting libclang's errors.
 * Its object-like macros are typed first.
 */
bool HeaderReader::parse(const Module &module, const std::vector<CHeaderLine> &lines, bool strict, Context &out) {
    _headers = lines.size();
    _starts.clear();
    std::string source = context_source(module, lines, &_starts);
    CXUnsavedFile file{_path.c_str(), source.data(), source.size()};
    CXIndex index = clang_createIndex(0, 0);
    CXTranslationUnit unit = nullptr;
    unsigned options = CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_DetailedPreprocessingRecord;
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

        if (strict) {
            attribute_files_strictly(unit, lines);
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

/** Read the cache file's lines after its files (write_entries): the C tags, types, members, names, tags and macros. */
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
        std::string roles;
        std::string uses;
        std::string name;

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
            in >> place.line >> place.col;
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
            in >> count;
            // Contexts come in `_contexts` order, so the next one is the first the program does not have yet.
            context = &_program.c_contexts[_contexts.at(_program.c_contexts.size())];
            context->names.resize(count);
            context->hidden.resize(count - EXTRA_ENTRIES);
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
                variadic >> system >> c_kind >> addressable >> command_line >> roles >> uses;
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
            read.roles = read_role_word(roles);
            read.uses = read_uses_word(uses);
            in >> read.first_line >> read.last_line >> read.type_place.line >> read.type_place.col >> read.line >>
                read.col;
            in.get();  // the space before the file, which may contain spaces
            std::getline(in, read.file);
            std::getline(in, read.type_place.file);  // a line of its own, as it may contain spaces too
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
        in >> type >> field.c_place.line >> field.c_place.col >> field.c_type_place.line >> field.c_type_place.col >>
            field.name;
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

    in >> lanes >> bits;
    std::string spelling;
    std::getline(in, spelling);  // an unknown type's, after a space, which it may contain

    auto sem = static_cast<SemKind>(kind);
    auto builtin_kind = static_cast<BuiltinKind>(builtin);
    bool bit_int = builtin_kind == BuiltinKind::BitInt || builtin_kind == BuiltinKind::UnsignedBitInt;
    const SemType *type = sem == SemKind::Builtin && bit_int
                              ? _types.bit_int(builtin_kind == BuiltinKind::UnsignedBitInt, bits)
                          : sem == SemKind::Builtin  ? _types.builtin(builtin_kind)
                          : sem == SemKind::Pointer  ? _types.pointer_to(types.at(base))
                          : sem == SemKind::Array    ? _types.array_of(types.at(base))
                          : sem == SemKind::Function ? _types.function(types.at(base), std::move(params), variadic != 0)
                          : sem == SemKind::Tag      ? _types.tag_type(*tag_at(tag))
                          : sem == SemKind::Nullptr  ? _types.nullptr_type()
                          : sem == SemKind::Vector   ? _types.vector(types.at(base), static_cast<uint8_t>(lanes))
                                                     : _types.unknown(spelling.empty() ? "" : spelling.substr(1));

    return _types.with_quals(type, static_cast<uint8_t>(quals));
}

/**
 * The index of `type` in `ids`, numbered as they are written. On its first use, append to `out` the `type` lines of
 * its parts, then its own: kind, qualifiers, builtin, variadic flag, the field `tag` writes for its tag, base, the
 * number and indexes of its parameters, its lanes, its `_BitInt` width and an unknown type's spelling, if any.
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

    out << ' ' << static_cast<int>(type->lanes) << ' ' << type->bits << (type->spelling.empty() ? "" : " ")
        << type->spelling << '\n';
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
 * names and tags by entry (Context::entry), and `program.c_macros`, so that every type line comes before the lines that
 * use it.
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
                 << tag->c_place.file << '\n';
        }

        for (const CPlace &place : tag->c_definitions) {
            body << "cdef " << _tag_ids.at(tag) << ' ' << place.line << ' ' << place.col << ' ' << place.file << '\n';
        }

        if (tag->fields_state == FieldsState::Built) {
            body << "fields " << _tag_ids.at(tag) << ' ' << tag->fields.size() << '\n';

            for (const Field &field : tag->fields) {
                const CPlace &to = field.c_type_place;
                body << write_type(field.type, head, _type_ids, tag_index) << ' ' << field.c_place.line << ' '
                     << field.c_place.col << ' ' << to.line << ' ' << to.col << ' ' << field.name << ' '
                     << field.c_place.file << '\n' << to.file << '\n';
            }
        }
    }

    for (const std::string &key : _contexts) {
        Context &context = _program.c_contexts.at(key);
        body << "context " << context.names.size() << '\n';

        for (const std::string &file : context.files) {
            body << "cfile " << file << '\n';
        }

        for (size_t index = 0; index < context.names.size() + context.hidden.size(); ++index) {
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
                         << role_word(c.roles) << ' ' << uses_word(c.uses) << ' ' << c.directive << ' '
                         << constant_text(c.constant) << ' ' << write_type(c.enum_type, head, _type_ids, tag_index)
                         << ' ' << name << ' ' << c.first_line << ' ' << c.last_line << ' ' << c.type_place.line << ' '
                         << c.type_place.col << ' ' << c.line << ' ' << c.col << ' ' << c.file << '\n'
                         << c.type_place.file << '\n';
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
                       CXTranslationUnit_LimitSkipFunctionBodiesToPreamble;

    if (clang_parseTranslationUnit2(_question_index, _path.c_str(), args.data(), static_cast<int>(args.size()),
                                    files.data(), count, options, &_question) != CXError_Success) {
        _question = nullptr;
    }

    return _question;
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

    for (CXCursor top : children_of(clang_getTranslationUnitCursor(unit), CXCursor_FunctionDecl)) {
        std::string probe = take(clang_getCursorSpelling(top));

        for (CXCursor body : probe == "__cove_stmt__" || probe == "__cove_value__"
                                 ? children_of(top, CXCursor_CompoundStmt)
                                 : std::vector<CXCursor>{}) {
            for (CXCursor statement : children_of(body, CXCursor_DeclStmt)) {
                std::vector<CXCursor> declared = children_of(statement, CXCursor_VarDecl);
                std::ranges::copy(children_of(statement, CXCursor_FunctionDecl), std::back_inserter(declared));

                for (CXCursor decl : declared) {
                    bool valid = clang_isInvalidDeclaration(decl) == 0;
                    const SemType *type = valid ? convert(clang_getCursorType(decl)) : _types.unknown();

                    std::string name = take(clang_getCursorSpelling(decl));

                    if (probe == "__cove_stmt__") {
                        CKind kind = clang_getCursorKind(decl) == CXCursor_FunctionDecl ? CKind::Function
                                                                                        : CKind::Variable;
                        answer.declares.push_back({name, type, kind});
                    } else if (valid && name == "__cove_result__") {
                        answer.value = convert(clang_getPointeeType(clang_getCursorType(decl)));
                    } else if (valid && name == "__cove_address__") {
                        answer.addressable = true;
                    }
                }
            }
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

    return answer;
}

const MacroAnswer &HeaderReader::ask(const Module &module, const std::string &snippet,
                                     const std::vector<TagInfo *> &cove_tags, const RoleProbe *probe, bool warnings) {
    std::string key;
    std::vector<CHeaderLine> lines = context(module, key);
    std::string digest = text_digest(key + "\n" + snippet);
    auto [answer, is_new] = _answers.try_emplace(digest);

    if (!is_new) {
        return answer->second;
    }

    if (auto cached = _cached.find(digest); cached != _cached.end()) {
        answer->second = decoded(cached->second, cove_tags);
        _encoded[digest] = cached->second;

        return answer->second;
    }

    // After the headers, so that the preamble holds them alone.
    std::string source = context_source(module, lines, nullptr) + std::string(C_PRELUDE) + "\n#line 1 \"" +
                         std::string(QUESTION_FILE) + "\"\n" + snippet;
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
 * the `k`th of `cove_tags`, then `result <type> <value> <declares_at_file_scope> <addressable> <falls_off>`, a
 * `declared <type> <kind> <name>` line per name, a `roles` line (role_word) and a `problem` line; "" for one whose
 * types hold another tag, which only this run's parses know.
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
        << static_cast<int>(answer.addressable) << ' ' << static_cast<int>(answer.falls_off) << '\n';

    for (size_t i = 0; i < declared.size(); i++) {
        out << "declared " << declared[i] << ' ' << static_cast<int>(answer.declares[i].kind) << ' '
            << answer.declares[i].name << '\n';
    }

    out << "roles " << role_word(answer.roles) << '\n';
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
            in >> type >> value >> answer.declares_at_file_scope >> answer.addressable >> answer.falls_off;
            answer.type = types.at(type);
            answer.value = types.at(value);
        } else if (word == "declared") {
            int kind = 0;
            in >> type >> kind;
            in.get();  // the space before the name
            std::string name;
            std::getline(in, name);
            answer.declares.push_back({name, types.at(type), static_cast<CKind>(kind)});
        } else if (word == "roles") {
            in >> word;
            answer.roles = read_role_word(word);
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

const CName *replacing_macro(const Program &program, const Module &module, const Ident &name, MacroScope scope,
                             bool called) {
    const Context *context = module.c_context;
    size_t headers = module.c_file_lines.size();
    const CName *macro = nullptr;

    // An own line in place reaches only the lines below it; above it, a header's macro of the name still applies.
    auto search = [&](const CDeclarations &entry) {
        auto found = entry.macros.find(name.name);
        uint32_t directive = found != entry.macros.end() ? found->second.directive : 0;
        bool reaches = directive == 0 || module.is_hoisted(directive - 1) ||
                       name.loc.line > module.directive_lines[directive - 1].first;
        macro = macro == nullptr && found != entry.macros.end() && reaches ? &found->second : macro;
    };

    // The `.c` prints the module's own lines, `#undef`s included, before its code; the types header only its headers.
    if (scope == MacroScope::Code && module.undefining_line(name.name, name.loc.line) != 0) {
        return nullptr;
    }

    if (context != nullptr && scope == MacroScope::Code) {
        search(context->names[headers + OWN_DEFINES]);
        search(context->names[headers + OWN_INCLUDES]);
    }

    for (size_t i = 0; context != nullptr && i < headers; ++i) {
        search(context->names[i]);
        search(context->hidden[i]);
    }

    if (context != nullptr) {
        search(context->names[headers + COMMAND_LINE]);
    }

    search(program.predefined_macros);

    return macro != nullptr && (!macro->function_like || called) ? macro : nullptr;
}

std::vector<std::string> foreign_macros(const Program &program, const Module &module, MacroScope scope, uint32_t line) {
    std::vector<std::string> names;

    for (const std::string &name : module.written_names) {
        Ident at{name, {}};
        at.loc.line = line;

        if (program.c_macros.contains(name) && replacing_macro(program, module, at, scope, true) == nullptr) {
            names.push_back(name);
        }
    }

    return names;
}

void close_written_names(Program &program) {
    for (const auto &module : program.modules) {
        const Context *context = module->c_context;
        std::vector<std::string> pending(module->written_names.begin(), module->written_names.end());

        while (context != nullptr && !pending.empty()) {
            std::string name = std::move(pending.back());
            pending.pop_back();

            // Every definition of the name the module's C file has, its own lines' and the hidden ones' included.
            for (size_t index = 0; index < context->names.size() + context->hidden.size(); ++index) {
                auto macro = context->entry(index).macros.find(name);

                for (const std::string &use : macro != context->entry(index).macros.end() ? macro->second.uses
                                                                                           : std::vector<std::string>{}) {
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
                                const std::vector<TagInfo *> &cove_tags, const RoleProbe *probe) {
    return _state->reader.ask(module, snippet, cove_tags, probe);
}

const std::vector<MacroRole> &CReader::macro_roles(const Module &module, const RoleProbe &probe) {
    return ask(module, marker_structs(probe.shape.size()) + role_probes(probe, 0), {}, &probe).roles;
}

const MacroAnswer &CReader::macro_call(const Module &module, const std::string &text) {
    return ask(module, "typedef " + text + " __cove_type__;\nvoid __cove_stmt__(void) {\n    " + text + ";\n}\n", {});
}

const MacroAnswer &CReader::returns(const Module &module, const std::string &name, const SemType *function) {
    std::string arguments;

    for (const SemType *param : function->params) {
        arguments += arguments.empty() ? "" : ", ";
        arguments += "(*(__typeof__(" + c_declaration(param, "") + ") *)0)";
    }

    return _state->reader.ask(module, "int __cove_returns__(void) {\n    " + name + "(" + arguments + ");\n}\n", {},
                              nullptr, true);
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

    // Every macro of every module's C file, its own lines' too (mock_refusal, the checker's member rule).
    for (Context &context : program.c_contexts | std::views::values) {
        for (size_t index = 0; index < context.names.size() + context.hidden.size(); ++index) {
            for (const auto &entry : context.entry(index).macros) {
                program.c_macros.insert(entry.first);
            }
        }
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
