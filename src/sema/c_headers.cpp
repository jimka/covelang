// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_headers.h"

#include <clang-c/Index.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <climits>
#include <concepts>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <link.h>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <string_view>
#include <sys/stat.h>
#include <tuple>
#include <unistd.h>

#include "lex/lexer.h"
#include "parse/parser.h"
#include "program.h"
#include "support/diag.h"
#include "support/source.h"

namespace cove {

namespace {

/**
 * Name of the in-memory C file that includes every header, in the generated C's directory; only libclang sees it. A
 * cache section writes it by this bare name (place_word), so that it holds nothing of that directory.
 */
constexpr const char *HEADERS_FILE = "cove-c-headers.c";

/** The ending of a cache file that keeps what a parse read from one module C file (save_cache). */
constexpr std::string_view SECTION_SUFFIX = ".section";

/** The ending of a cache file that keeps what one header file declares, by the digest of its text (seal). */
constexpr std::string_view PART_SUFFIX = ".part";

/** The ending of a cache file that keeps libclang's answers about one module C file (save_answers). */
constexpr std::string_view ANSWERS_SUFFIX = ".answers";

/** The ending of a cache file that keeps what modules declare (CReader::keep). */
constexpr std::string_view NAMES_SUFFIX = ".names";

/** The ending of a cache file being written, which a rename then puts in its place (write_cache_file). */
constexpr std::string_view TEMP_SUFFIX = ".tmp";

/** The file name `#line` gives a question's C, after its C file and the prelude, so its errors are told apart. */
constexpr std::string_view QUESTION_FILE = "cove-question";

/** The in-memory file parse_for_target parses: c_target's is empty, number_limits' declares its probes. */
constexpr const char *TARGET_FILE = "cove-target.c";

/** The running cove, which reader_identity reads where the linker wrote it no build ID. */
constexpr const char *SELF_EXE = "/proc/self/exe";

/** The name of a note that the GNU tools define, such as the build ID, with the NUL it is written with. */
constexpr std::string_view GNU_NOTE("GNU", 4);

/** Lines headers_source writes per header, `#line` and `#include`; visit_inclusion maps a line back to its header. */
constexpr size_t LINES_PER_HEADER = 2;

/** Prefix of the probe variable read_macros declares for each macro: `__cove_macro_EOF`. */
constexpr std::string_view PROBE_PREFIX = "__cove_macro_";

/** Prefix of the probe variable read_macros declares for each macro to ask whether C takes its address. */
constexpr std::string_view ADDRESS_PROBE_PREFIX = "__cove_addr_";

/** Prefix of the probe typedef read_macros declares for each macro: `__cove_type_u8`. */
constexpr std::string_view TYPE_PROBE_PREFIX = "__cove_type_";

/** Prefix of the probe typedef read_macros declares for each name of CLANG_TYPEDEFS:
 *  `__cove_clang_type___builtin_va_list`. */
constexpr std::string_view CLANG_TYPE_PROBE_PREFIX = "__cove_clang_type_";

/** Prefix of the variable read_macros declares for a macro the C file no longer defines: `__cove_gone_SIZE`. */
constexpr std::string_view GONE_PROBE_PREFIX = "__cove_gone_";

/** The marker a role probe passes as a macro's argument `i`: `__cove_arg_0__` (role_probes). */
constexpr std::string_view ARGUMENT_MARKER = "__cove_arg_";

/** The struct a role probe gives marker `k` as its type, `struct __cove_of_0`, whose members it names (role_probes). */
constexpr std::string_view MARKER_STRUCT = "__cove_of_";

/** The lines of a role probe's text before its first probe: the marker structs (role_probes). */
constexpr unsigned ROLE_PROBES_START = 2;

/** Prefix of the marker after directive `i` of a module's own: `__cove_kept_0__` (conditionals_question). */
constexpr std::string_view KEPT_MARKER = "__cove_kept_";

/** The macros of an expansions question: one stringizes the expansion of the call it is passed (macro_uses). */
constexpr std::string_view EXPANSION_MACROS = "#define __cove_x(...) __cove_s(__VA_ARGS__)\n"
                                              "#define __cove_s(...) #__VA_ARGS__\n";

/**
 * What starts the message of an expansions question's `_Static_assert`, before the call's index and a space; each call
 * stands at the C file's line of the call's end, so `__LINE__` expands as there (macro_uses).
 */
constexpr std::string_view EXPANSION_TAG = "__cove_expansion ";

/**
 * The start of the place of a leaf of an expansion call (expansion_leaf): a raw newline, which no C token holds, then
 * LEAF_END, so that no text of the call, as a string, is taken for one; the line marks start alike (c_statements.cpp).
 */
constexpr std::string_view LEAF_START = "\n\x03";

/** The end of the place of a leaf, after its index. */
constexpr char LEAF_END = '\x03';

/** libclang 20's text before the message of a `_Static_assert` that fails, an expansion's (macro_uses). */
constexpr std::string_view ASSERTION_FAILED = "static assertion failed: ";

/** The lines, one per view, of a role probe's call in each of its places (role_probes). */
constexpr unsigned ROLE_VIEWS = 3;

/**
 * What a warnings question's parse passes libclang in place of `-w`: every warning off, the null-pointer warnings its
 * stand-ins would give among them, then the ones it reads: control reaching the end of the returns question's function
 * (CReader::returns), and an enum's values exceeding every integer type (Checker::decide_enum).
 */
constexpr std::array<const char *, 3> WARNING_FLAGS = {"-Wno-everything", "-Wreturn-type", "-Wenum-too-large"};

/** The text of clang 20's warning that control reaches the end of a function that returns a value (read_answer). */
constexpr std::string_view FALLS_OFF = "non-void function does not return a value";

/**
 * What a probe parse and a question pass libclang besides the flags: every error reported, each once (read_roles), and
 * no spelling correction, which would make an invalid probe valid.
 */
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

/** Where a declaration with a type as clang spells it has its name: in `int (*)(void)` before the first `)`. */
size_t name_place(const std::string &type) {
    size_t inner = type.find("(*");  // a pointer to a function or an array, whose name goes inside the parentheses
    size_t size = type.find('[');    // an array's, which may hold a `(*` of its own
    size_t at = inner < size ? type.find_first_of(")[", inner) : size;

    return std::min(at, type.size());
}

/** The C declaration of `name` with its name at `at` of `type`: `int (*)(void)` and `f` give `int (*f)(void)`. */
std::string declare(const std::string &type, size_t at, const std::string &name) {
    return type.substr(0, at) + (type[at - 1] == '*' ? "" : " ") + name + type.substr(at);
}

/**
 * The prototype of the function `cursor` declares as `name`, from its types, for cove check --index's `cdoc` lines:
 * each parameter in braces, with `@` where its name goes, as `int f({int @}, {...})`; empty where a type may name a
 * parameter, with `typeof` or a parameter's name in an array's size, as `int a[n]`, or has `_Atomic`'s parentheses,
 * which name_place would take for a declarator's.
 */
std::string prototype_of(CXCursor cursor, const std::string &name) {
    CXType type = clang_getCursorType(cursor);
    std::string result = take(clang_getTypeSpelling(clang_getResultType(type)));
    std::string sizes;  // each parameter's type from its first `[` on
    std::set<std::string, std::less<>> names;
    std::string params;

    for (unsigned i = 0; i < static_cast<unsigned>(clang_Cursor_getNumArguments(cursor)); ++i) {
        CXCursor param = clang_Cursor_getArgument(cursor, i);
        CXType declared = clang_getCursorType(param);  // keeps an array's size, which the function's own type drops
        std::string spelling = take(clang_getTypeSpelling(declared));
        std::string returned = take(clang_getTypeSpelling(clang_getResultType(declared)));
        // `int f(int)`, of type `int (int)`, has its name where its result's declaration has it; a typedef's has not.
        bool function = !returned.empty() && spelling.find('(') != std::string::npos;
        names.insert(take(clang_getCursorSpelling(param)));
        sizes += spelling.substr(std::min(spelling.find('['), spelling.size()));
        params += (i == 0 ? "{" : ", {") + declare(spelling, name_place(function ? returned : spelling), "@") + "}";
    }

    params += clang_isFunctionTypeVariadic(type) == 0 ? "" : params.empty() ? "{...}" : ", {...}";

    if ((result + params).find("typeof") != std::string::npos ||
        (result + params).find("_Atomic(") != std::string::npos ||
        std::ranges::any_of(c_identifiers(sizes), [&](std::string_view word) { return names.contains(word); })) {
        return "";
    }

    return declare(result, name_place(result), name + '(' + (params.empty() ? "void" : params) + ')');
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
    std::vector<std::pair<std::string, std::string>> pastes;  // CName::pastes
    std::string definition;      // CName::definition
    std::string tokens;          // `(` if function-like, then its tokens, each after a space: what a definition says
};

/** What the probes of a C file say of one macro (read_macros). */
struct MacroProbes {
    const SemType *type = nullptr;       // its expansion's, when that is an expression
    std::optional<WideInt> constant;     // the expansion's value, when it is an integer constant (spec 7.13)
    bool addressable = false;            // C takes the address of its expansion (spec 3.4 step 6)
    const SemType *type_name = nullptr;  // the type its expansion names, when it is a type (spec 2.4)
    std::vector<std::string> references; // what its value or type probe references (CName::references)
    bool effects = false;                // its value probe's expansion may do more than give its value (has_effects)
};

/** A macro definition of a C file, in the order its preprocessing record lists them (read_macros). */
struct MacroDefinition {
    CXCursor cursor;
    std::string name;
    MacroShape shape;
};

/**
 * A macro the C file probes (read_macros): its definitions, and whether they have different text, so that the one in
 * effect is to be told; identical ones mean the same, and the last stands for them.
 */
struct ProbedMacro {
    std::string name;
    std::vector<size_t> all{};  // indices of the definitions, in the order the file makes them
    bool several = false;
};

/** The probe parse's text and its expansion probes. */
struct ProbeText {
    std::string text;
    std::map<unsigned, std::string> expansions;  // the macro, by the physical line that expands it
};

/** What a probe parse said, by macro: its probes, whether the C file no longer defines it, and the definition the
 *  expansion of a macro with several definitions references, by its index; and clang's own typedefs the target has. */
struct FileProbes {
    std::map<std::string, MacroProbes> probes;
    std::set<std::string> gone;
    std::map<std::string, size_t> referenced;
    std::map<std::string, const SemType *> clang_typedefs;  // each typedef clang declares itself that the target has
};

/**
 * The entries of a parse into files, in the order the preprocessor made them, the in-memory file's first: a header it
 * enters once per `#include`, as clang's `stddef.h` with its `__need_` macros, has an entry for each. `opened` lets
 * entry_of place a declaration, which the preprocessing record does not hold.
 */
struct IncludeGraph {
    std::vector<CXFile> files;                  // each entry's file
    std::vector<std::vector<size_t>> includes;  // each entry's `#include` directives: the entry each opened, or for
                                                // one a guard skipped, its file's first
    std::vector<std::pair<CXCursor, size_t>> expansions;  // each macro expansion, in order, and the entry it lies in
    std::unordered_map<CXFile, std::vector<std::pair<CXSourceLocation, size_t>>> opened;  // each file's entries, in
                                                                                          // order, by their directive

    size_t entry_of(CXCursor declaration) const;
};

/**
 * An `#include` directive, or the entry into a file it opened: the file, and the file and line of the directive; or a
 * macro expansion, at its file and line.
 */
struct Inclusion {
    CXFile file = nullptr;
    CXFile from = nullptr;
    unsigned line = 0;
    bool in_first = false;  // a directive's or an expansion's: it lies in the first entry of its file
    CXCursor expansion{};   // a macro expansion's cursor
    CXSourceLocation place{};  // the directive's or the expansion's
};

/** Each file of a parse: the indexes of the header lines its declarations belong to. */
using FileLines = std::unordered_map<CXFile, std::vector<size_t>>;

/** The lines `map` gives `file`, or none. */
const std::vector<size_t> &lines_in(const FileLines &map, CXFile file) {
    static const std::vector<size_t> NONE;
    auto found = map.find(file);

    return found != map.end() ? found->second : NONE;
}

/**
 * Each header line that tests another line's macro in a conditional (read_reliance): what it relies on that its header
 * read alone may not need, each line with the key the header must declare alone for it not to, empty for a test.
 */
using GuardedLines = std::map<size_t, std::vector<std::pair<uint32_t, std::string>>>;

/** What a header declares read alone, after the command line only (HeaderReader::read_alone). */
struct AloneRead {
    CDeclarations names;                         // what its files declare and the macros they leave defined, `__` names
                                                 // apart: kinds and places, a macro's shape, a tag's key
    std::unordered_map<std::string, std::string> tokens;  // each of the macros' MacroShape::tokens
    std::unordered_set<std::string> through_private;      // each key that a private file declares
    std::set<std::string> complete;              // each key but a tag or typedef whose type stays incomplete
    std::vector<std::string> files;              // the files it read, as libclang names them
    std::string error;                           // libclang's first error, when it does not compile alone
};

/** The characters `std::istream` skips between words in the "C" locale. */
constexpr std::string_view WHITESPACE = " \n\t\r\f\v";

/** Reads a cache file's words, integers and lines as `std::istream` does, but with std::from_chars, faster. */
class Words {
public:
    explicit Words(std::string_view text) : _text(text) {}

    /** Read the next word into each of `out`, a number or bool by its digits; false at the end or on a bad number. */
    template <typename... T>
    bool read(T &...out) {
        return (read_one(out) && ...);
    }

    /** Step over one character, the space before a word that may hold spaces, as `std::istream::get` does. */
    void skip() {
        _at = std::min(_at + 1, _text.size());
    }

    /** The rest of the line, without its newline, which it steps over, as `std::getline` does. */
    std::string line() {
        size_t end = std::min(_text.find('\n', _at), _text.size());
        std::string text(_text.substr(_at, end - _at));
        _at = std::min(end + 1, _text.size());

        return text;
    }

    /** The next `size` characters, which are stepped over unread. */
    std::string_view take(size_t size) {
        std::string_view text = _text.substr(_at, size);
        _at += text.size();

        return text;
    }

private:
    /** The next word, after the whitespace before it; empty at the end. */
    std::string_view word() {
        _at = std::min(_text.find_first_not_of(WHITESPACE, _at), _text.size());
        size_t end = std::min(_text.find_first_of(WHITESPACE, _at), _text.size());
        std::string_view text = _text.substr(_at, end - _at);
        _at = end;

        return text;
    }

    /** Read the next word into `out`; false when the text ends first. */
    bool read_one(std::string &out) {
        out = word();

        return !out.empty();
    }

    /** Read the number the next word starts with into `out`, a bool as an int; false when it starts with none. */
    template <std::integral I>
    bool read_one(I &out) {
        std::string_view text = word();
        std::conditional_t<std::same_as<I, bool>, int, I> value{};  // from_chars reads no bool
        bool read = std::from_chars(text.data(), text.data() + text.size(), value).ec == std::errc{};
        out = static_cast<I>(value);

        return read;
    }

    std::string_view _text;
    size_t _at = 0;
};

/** The directories clang searches for a system's headers after all others, for what a header installed later changes. */
constexpr auto SYSTEM_DIRS = std::to_array<std::string_view>({"/usr/local/include", "/usr/include"});

/** A lookup: the directory searched before the -I ones ("" for none) and the name asked for (found_digest). */
using Look = std::pair<std::string, std::string>;

/** The -I directories of `cflags`, in order: `-Idir`'s, and the flag after a bare `-I`. */
std::vector<std::string> include_dirs(const std::vector<std::string> &cflags) {
    std::vector<std::string> dirs;

    for (size_t i = 0; i < cflags.size(); ++i) {
        if (cflags[i] == "-I" && i + 1 < cflags.size()) {
            dirs.push_back(cflags[++i]);
        } else if (cflags[i].starts_with("-I") && cflags[i].size() > 2) {
            dirs.push_back(cflags[i].substr(2));
        }
    }

    return dirs;
}

/** The directory of `path` as libclang spells it, `"."` when it names none: where a quoted `#include` looks first. */
std::string directory_of(const std::string &path) {
    std::string parent = std::filesystem::path(path).parent_path().string();

    return parent.empty() ? "." : parent;
}

/** `text` without the line breaks a `\` joins, as clang removes them: a `\`, blanks, then `\n`, `\r` or both. */
std::string unspliced(std::string_view text) {
    std::string out;
    size_t from = 0;

    for (size_t at = text.find('\\'); at != std::string_view::npos; at = text.find('\\', at + 1)) {
        size_t end = std::min(text.find_first_not_of(" \t\f\v", at + 1), text.size());

        if (end < text.size() && (text[end] == '\n' || text[end] == '\r')) {
            out += text.substr(from, at - from);
            from = end + (text.substr(end, 2) == "\r\n" || text.substr(end, 2) == "\n\r" ? 2 : 1);
            at = from - 1;
        }
    }

    return out += text.substr(from);
}

/**
 * Add to `out` each name `text`, a file of `dir`, tests with `__has_include` or `__has_include_next`, as a lookup from
 * `dir`, where the text tells every file it makes clang look up besides its `#include` lines. Once its `\` line breaks
 * are removed, the text tells them when:
 *
 * - it spells none of the words `__has_embed`, `embed`, `dependency` and `include_alias`, which `#embed` and the
 *   pragmas that look up files need, nor `??/`, a trigraph that joins lines before C23; the words count anywhere, in
 *   comments and strings too, which only costs a parse per run;
 * - each test is a plain one on an `#if` or `#elif` line, `__has_include("name")` or `(<name>)`, after no macro call,
 *   whose arguments clang would expand (a word followed by `(` or a comment), the name holding no `'`, `"`, `\`, `?`
 *   or comment's start, whose meaning C leaves to the implementation or which starts a trigraph, nor starting with
 *   `/`; or it asks whether the test exists, on an `#ifdef` line or after `defined` on an `#if` or `#elif` line after
 *   no macro call, which is where `defined` is read;
 * - before a test on its line, no comment ends, which can continue the directive of the line before, and no `$`, `\`,
 *   control or non-ASCII byte stands, which this scan does not read as clang does.
 *
 * A test or word that `##` pastes together, or a test in a call that a macro's expansion opens, is not seen (a gap in
 * .agents/ssot/c-headers.md).
 *
 * @returns false where the text does not tell what the file looks up.
 */
bool tested_names(std::string_view text, const std::string &dir, std::set<Look> &out) {
    constexpr std::array<std::string_view, 4> UNTOLD = {"__has_embed", "embed", "dependency", "include_alias"};
    constexpr std::array<std::string_view, 4> ASKS = {"ifdef", "ifndef", "elifdef", "elifndef"};
    constexpr size_t NONE = std::string_view::npos;
    constexpr const char *BLANKS = " \t\f\v";
    auto in_word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
    auto bare = [](std::string_view s) {  // without the blanks around it
        size_t from = std::min(s.find_first_not_of(BLANKS), s.size());
        return s.substr(from, s.find_last_not_of(BLANKS) + 1 - from);
    };
    // A byte that can be part of a macro's name, or a blank, that this scan does not read as one.
    auto unread = [](unsigned char c) {
        return c == '$' || c == '\\' || c >= 0x80 || (c < ' ' && c != '\t' && c != '\f' && c != '\v');
    };
    std::string flat = unspliced(text);

    if (flat.find("?\?/") != NONE) {
        return false;
    }

    for (std::string_view rest = flat; !rest.empty();) {
        std::string_view line = rest.substr(0, std::min(rest.find_first_of("\n\r"), rest.size()));
        rest.remove_prefix(std::min(line.size() + 1, rest.size()));
        std::string_view kind;      // the directive's name, `if` of `#if`; empty on a line that is none
        std::string_view previous;  // the word before
        bool called = false;        // a word before opens a macro's arguments
        size_t last = 0;            // where the word before ends

        for (size_t at = 0; at < line.size(); ++at) {
            if (!in_word(line[at])) {
                continue;
            }

            auto end = static_cast<size_t>(std::find_if_not(line.begin() + at, line.end(), in_word) - line.begin());
            std::string_view word = line.substr(at, end - at);
            bool test = word == "__has_include" || word == "__has_include_next";
            std::string_view gap = bare(line.substr(last, at - last));
            std::string_view after = bare(line.substr(end));
            // A plain test's `("name")` or `(<name>)`.
            size_t open = after.starts_with('(') ? after.find_first_not_of(BLANKS, 1) : NONE;
            char quote = open == NONE ? '\0' : after[open];
            size_t close = quote == '"' || quote == '<' ? after.find(quote == '<' ? '>' : '"', open + 1) : NONE;
            std::string_view name = close == NONE ? "" : after.substr(open + 1, close - open - 1);
            bool plain = close != NONE && bare(after.substr(close + 1)).starts_with(')') && !name.empty() &&
                         !name.starts_with('/') && name.find_first_of("'\"\\?") == NONE && name.find("//") == NONE &&
                         name.find("/*") == NONE;
            bool conditional = kind == "if" || kind == "elif";  // where `defined` is read, and a test made
            bool asked = std::ranges::find(ASKS, kind) != ASKS.end() ||
                         (conditional && !called && previous == "defined" && (gap.empty() || gap == "("));

            // Before a test, a `*/` can end a comment that continues a directive from the line before.
            std::string_view before = line.substr(0, at);
            bool odd = before.find("*/") != NONE || std::ranges::any_of(before, unread);

            if (std::ranges::find(UNTOLD, word) != UNTOLD.end() || (test && odd)) {
                return false;
            } else if (last == 0 && gap == "#") {
                kind = word;
            } else if (test && !asked) {
                if (!conditional || called || !plain) {
                    return false;
                }

                out.emplace(dir, name);
            } else {
                called = called || (word != "defined" && !test && (after.starts_with('(') || after.starts_with('/')));
            }

            previous = word;
            last = end;
            at = end;
        }
    }

    return true;
}

/** The parts of a cache word between `separator`s; none for `-`, which stands for none. */
std::vector<std::string> word_parts(std::string_view word, char separator) {
    std::vector<std::string> parts;

    for (size_t at = 0; word != "-" && at < word.size();) {
        size_t end = std::min(word.find(separator, at), word.size());
        parts.emplace_back(word.substr(at, end - at));
        at = end + 1;
    }

    return parts;
}

/**
 * A C tag as a context's parse meets it: what register_tag makes or finds its TagInfo by, and the members and enum type
 * that parse reads, so that the context's cache section holds what its parse alone gives, whatever contexts came first.
 */
struct MetTag {
    TagKind kind = TagKind::Struct;
    bool defined = false;                 // the parse reads its definition, at `place`
    bool own_name = false;                // `struct tm`, not a typedef's name, `div_t`, nor none
    std::string question;                 // the key in `_answers` of the question that alone has it
    std::string usr;
    std::string name;                     // its own name, else its typedef's, else empty
    CPlace place;                         // the definition's, else the declaration's, with its doc comment
    std::vector<Field> fields;            // as this parse reads them; none for an enum or a tag it does not define
    const SemType *underlying = nullptr;  // an enum's integer type, as libclang gives it; null for none
    bool too_large = false;               // an enum whose values fit no integer type (-Wenum-too-large)
    bool transparent = false;             // a union definition clang keeps `transparent_union` on
    bool size_zero = false;               // a definition of size 0, as GNU C's `struct X {}`
    TagInfo *tag = nullptr;               // what register_tag gave
};

/** What a context's parse read besides its Context: its tags, macros and files, which its cache section holds. */
struct ContextRecord {
    std::vector<MetTag> tags;                  // in the order the parse first met each; a section's tag index is 1 more
    std::set<std::string> macros;              // every macro its C file defines and no part has, as one undefined later
    std::map<std::string, std::string> files;  // each file it read, `<assert.h>`'s too, by path: the digest of its text
    bool asserts = false;                      // it has a system header's `assert`, which sets Program::c_assert_file
    std::string digest;                        // context_digest's; the answers about this C file are kept under it
    std::set<Look> looks;                      // what its parses looked up: looks_of's, or its section's
    std::string found;                         // found_digest(looks)
    bool parsed = false;                       // this run parsed it, so save_cache writes its section
    bool cached = true;  // false when a file it read looks up what its text does not tell (_unknown_lookups)
};

/** A record clang declares itself in every C file, with no file, which C source names only through clang's typedef. */
struct ClangRecord {
    std::string_view name;          // its own name, `__va_list_tag`
    std::string_view typedef_name;  // the typedef clang declares for it, `__builtin_va_list`
    bool element = false;           // the typedef names an array of it, so C writes it as `typeof(**(T *)0)`
};

/** The records clang 20 declares itself in C (spec 2.4), by register_tag's lookup of their own name. */
constexpr auto CLANG_RECORDS = std::to_array<ClangRecord>({
    {"__NSConstantString_tag", "__NSConstantString", false},  // every target
    {"__va_list", "__builtin_va_list", false},                // AArch64
    {"__va_list_tag", "__builtin_va_list", true},             // x86-64: `struct __va_list_tag[1]`
});

/**
 * The typedefs clang 20 declares itself in C on some target (spec 2.4): the five its Sema declares by hand, then the
 * lists it reads, AArch64's SVE types, PowerPC's MMA types, RISC-V's vector types and WebAssembly's reference types.
 * read_macros probes which the build's target has (probe_text).
 */
#define SVE_TYPE(Name, Id, SingletonId) Name,
#define PPC_VECTOR_TYPE(Name, Id, Size) #Name,
#define RVV_TYPE(Name, Id, SingletonId) Name,
#define WASM_TYPE(Name, Id, SingletonId) Name,
constexpr auto CLANG_TYPEDEFS = std::to_array<std::string_view>({
    "__builtin_va_list", "__builtin_ms_va_list", "__NSConstantString", "__int128_t", "__uint128_t",
#include <clang/Basic/AArch64SVEACLETypes.def>
#include <clang/Basic/PPCTypes.def>
#include <clang/Basic/RISCVVTypes.def>
#include <clang/Basic/WebAssemblyReferenceTypes.def>
});

/**
 * Whether clang 20's built-in `name` has in its type `FILE` (`P`), `jmp_buf` (`J`) or `ucontext_t` (`K`), which clang
 * takes from a header: `__builtin_fprintf` is undeclared before one declares `FILE` (HeaderReader::needs_headers).
 */
bool typed_by_header(std::string_view name) {
#define BUILTIN(ID, TYPE, ATTRS)                                                   \
    if constexpr (std::string_view(TYPE).find_first_of("PJK") != std::string_view::npos) { \
        if (name == #ID) {                                                         \
            return true;                                                           \
        }                                                                          \
    }
#include <clang/Basic/Builtins.inc>
#undef BUILTIN

    return false;
}

/** Read into `text` what write_cache_file wrote to `path` after its digest; false for a file cut short or edited. */
bool read_cache_file(const std::string &path, std::string &text) {
    if (!read_file(path, text)) {
        return false;
    }

    size_t end = std::min(text.find('\n'), text.size());
    bool whole = end < text.size() && text.substr(0, end) == text_digest(std::string_view(text).substr(end));
    text.erase(0, end + 1);

    return whole;
}

/**
 * Reads each module's `import c` headers through libclang into C tags and CDeclarations, one per file (CPart, seal). A
 * declaration belongs to every header line whose header reaches its file, every `#include` counting, guarded ones too;
 * with strict visibility only through private files, and the other lines that reach it hold it as hidden. A name
 * starting with `__` belongs to the line whose `#include` first brought its file in. A line whose files rely on another
 * line's macro also gets what its header declares read alone (read_alone), which a conditional may have skipped. A
 * tag is shared by every file, and its members are read from the first file that defines it. Each context's parse also
 * records every tag it meets with the members and enum type it reads itself (ContextRecord), which its cache section
 * holds.
 * Each file is parsed a second time with a probe per object-like macro a file defines, which types those that are
 * expressions (spec 2.4).
 */
class HeaderReader {
public:
    /**
     * Pass libclang the C compiler's flags but `-g…`, macro flags and those that make warnings errors or hide them, then
     * `-w`, which the header parse replaces (parse); read the in-memory file in `c_dir`, which starts with their lines.
     */
    HeaderReader(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir)
        : _program(program), _types(program.types), _path(c_dir + "/" + HEADERS_FILE),
          _command_line(command_line_source(cflags)),
          _command_lines(static_cast<unsigned>(std::ranges::count(_command_line, '\n'))) {
        // A debug information flag changes only the object code, so it is left out, of the cache key too. A macro
        // flag is a line of the in-memory file, so its macro has a place, tokens and a type as a header's has.
        for (size_t i = 0; i < cflags.size(); ++i) {
            if (is_macro_flag(cflags[i])) {
                i += cflags[i].size() == 2 ? 1 : 0;  // a value of its own: `-D X=1`
            } else if (!cflags[i].starts_with("-g") && !cflags[i].starts_with("-Werror") && cflags[i] != "-w" &&
                       cflags[i] != "-pedantic-errors") {
                _args.push_back(cflags[i].c_str());
            }
        }

        // No warnings, and none made errors: this file is not the generated C, which uses the headers, so the C
        // compiler gives the warnings that apply. The header parse reads one, `-Wenum-too-large`, in place of `-w`.
        _args.push_back("-w");
        _include_dirs = include_dirs(cflags);

        // libclang's driver searches CPATH's directories after the -I ones, C_INCLUDE_PATH's as system ones.
        for (const char *variable : {"CPATH", "C_INCLUDE_PATH"}) {
            const char *value = std::getenv(variable);

            for (auto dir : std::views::split(std::string_view(value == nullptr ? "" : value), ':')) {
                _include_dirs.emplace_back(dir.empty() ? "." : std::string_view(dir.begin(), dir.end()));
            }
        }

        name_unsaved_headers();

        // Every program and check shares the cache; without a home for it, it goes with the generated C.
        std::string home = cache_home();
        std::string shared = home + "/cove/c-headers";
        std::error_code ec;

        if (!home.empty()) {
            std::filesystem::create_directories(shared, ec);
        }

        _cache_dir = home.empty() || ec ? c_dir : shared;

        _key = cache_key();
        _headerless.digest = context_digest(_command_line, _headerless);
    }

    ~HeaderReader() {
        for (const QuestionUnit &kept : _questions) {
            clang_disposeTranslationUnit(kept.unit);  // which takes null
        }

        if (_question_index != nullptr) {
            clang_disposeIndex(_question_index);
        }
    }

    HeaderReader(const HeaderReader &) = delete;
    HeaderReader &operator=(const HeaderReader &) = delete;

    bool read_exports(Module &module);
    void save_cache();

    std::string lookups() const;
    std::set<std::string> unknown_lookup_dirs() const;
    std::string found(const std::string &lookups);

    /** CReader::read_kept. */
    bool read_kept(const std::string &key, std::string &text) const {
        return !_key.empty() && read_cache_file(cache_path(key, NAMES_SUFFIX), text);
    }

    /** CReader::keep. */
    void keep(const std::string &key, const std::string &text) {
        if (!_key.empty()) {
            write_cache_file(cache_path(key, NAMES_SUFFIX), "\n" + text);
        }
    }

    const MacroAnswer &ask(const Module &module, const std::string &snippet, const std::vector<TagInfo *> &cove_tags,
                           const RoleProbe *probe, bool warnings = false, bool keep = true);
    void save_answers();
    bool note_own_tests(const std::string &text);

    /** Record one top-level cursor: a typedef, function, variable, tag (its nested names) or macro. */
    void read_declaration(CXCursor cursor);

    /** Note the in-memory file's `#include` on `line` that first brought in `file`, or a `-include` flag's. */
    void note_inclusion(CXFile file, unsigned line);

private:
    /** The parse of the last question about a C file; a visit of it skips the preamble's declarations. */
    struct QuestionUnit {
        CXTranslationUnit unit = nullptr;
        std::string key{};      // its context's key
        bool warnings = false;  // it was parsed with WARNING_FLAGS
    };

    bool needs_headers(const std::string &snippet, const std::vector<TagInfo *> &cove_tags);
    std::vector<CHeaderLine> context(const Module &module, std::string &key) const;
    std::string context_source(const std::vector<CHeaderLine> &lines) const;
    CXTranslationUnit question_unit(QuestionUnit &kept, const std::string &key, const std::string &source, bool warnings, bool preamble);
    void read_declares(CXCursor block, bool untyped, MacroAnswer &answer);
    MacroAnswer read_answer(CXTranslationUnit unit, const RoleProbe *probe);
    std::string encoded(const MacroAnswer &answer, const std::vector<TagInfo *> &cove_tags,
                        const std::vector<MetTag> &tags);
    MacroAnswer decoded(const std::string &text, const std::vector<TagInfo *> &cove_tags,
                        const std::vector<MetTag> &tags);
    std::string cache_key() const;
    std::string cache_path(const std::string &key, std::string_view suffix) const;
    void write_cache_file(const std::string &path, const std::string &text);
    void prune_cache() const;
    std::map<std::string, std::string> &answers_of(const std::string &digest);
    std::string place_word(const std::string &file) const;
    std::string place_file(Words &in) const;
    std::set<Look> looks_of(const std::vector<CHeaderLine> &lines, const ContextRecord &record) const;
    std::string found_digest(const std::set<Look> &looks, const std::vector<std::string> &dirs);
    bool load_context(const std::string &key, Context &out);
    std::string context_digest(const std::string &key, const ContextRecord &record) const;
    void read_entries(Words &in, Context &context, ContextRecord &record, CDeclarations &names);
    void read_tag_fields(Words &in, std::vector<Field> &out,
                         const std::function<TagInfo *(const std::string &)> &tag_at,
                         const std::vector<const SemType *> &types);
    std::string context_section(const Context &context, const ContextRecord &record) const;
    const SemType *read_type(Words &in, const std::function<TagInfo *(const std::string &)> &tag,
                             const std::vector<const SemType *> &types);
    static size_t write_type(const SemType *type, std::ostream &out, std::unordered_map<const SemType *, size_t> &ids,
                             const std::function<std::string(const TagInfo *)> &tag);
    bool parse(const std::vector<CHeaderLine> &lines, bool strict, Context &out);
    void name_unsaved_headers();
    std::vector<CXUnsavedFile> unsaved_c_files(const CXUnsavedFile &main) const;
    void read_macros(CXIndex index, CXTranslationUnit unit, const std::string &source);
    void read_probes(CXTranslationUnit unit, const ProbeText &text, const std::vector<MacroDefinition> &definitions,
                     FileProbes &out);
    void place_macros(const std::vector<MacroDefinition> &definitions, const std::vector<ProbedMacro> &batch,
                      const FileProbes &probes);
    void make_parts(const IncludeGraph &includes, const FileLines &visible);
    CDeclarations &add_draft(CPart part);
    void seal(Context &context);
    std::string tag_key(const MetTag &met) const;
    std::string part_text(const CDeclarations &names,
                          const std::unordered_map<const TagInfo *, std::string> &tag_keys) const;
    const SemType *expansion_type(CXCursor probe);
    IncludeGraph include_graph(CXTranslationUnit unit) const;
    template <typename Follows>
    void attribute_files(const IncludeGraph &graph, const std::vector<CHeaderLine> &lines, Follows follows,
                         FileLines &out, std::vector<std::vector<size_t>> *entry_lines = nullptr);
    GuardedLines read_reliance(CXTranslationUnit unit, const IncludeGraph &includes,
                               const std::vector<std::vector<size_t>> &entry_lines,
                               const std::vector<CHeaderLine> &lines);
    void rely_where_needed(size_t line, const AloneRead &alone,
                           const std::vector<std::pair<uint32_t, std::string>> &waiting);
    CXTranslationUnit alone_unit(CXIndex index, const std::string &source, std::string &error);
    const AloneRead &read_alone(const CHeaderLine &line);
    void read_alone_keys(CXTranslationUnit unit, const CHeaderLine &line, AloneRead &out);
    void give_alone_names(size_t line, const AloneRead &alone, bool strict);
    void record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out,
                const MacroProbes *probes = nullptr, const MacroShape *shape = nullptr);
    const SemType *convert(CXType type);
    const SemType *convert_unqualified(CXType type, CXType parts);
    const SemType *convert_function(CXType type);
    TagInfo &tag_of(CXCursor declaration);
    TagInfo &register_tag(const MetTag &met);
    void collect_fields(CXType record, std::vector<Field> &out);
    std::string assert_file();
    void note_contents(CXTranslationUnit unit, CXFile file);
    std::set<std::string> note_unit(CXTranslationUnit unit);
    const std::vector<Comment> &comments_of(CXCursor cursor);
    TextRange documented(CXCursor cursor, unsigned signature);

    Program &_program;
    TypeTable &_types;
    std::vector<const char *> _args;
    std::string _path;
    std::string _cache_dir;                  // the shared directory, else the generated C's (constructor)
    std::vector<std::string> _include_dirs;  // the -I directories of the flags, then CPATH's and C_INCLUDE_PATH's
    std::string _command_line;           // the lines the -D and -U flags amount to (command_line_source)
    unsigned _command_lines = 0;         // its number of lines, which come first in every in-memory file
    std::string _key;                    // the cache's key; empty when the cache is off (cache_key)
    std::set<std::string> _noted;            // every file a parse of this run read (note_contents)
    std::map<std::string, std::set<Look>> _looks{{"", {}}};  // by file: "" for none, _path for modules' directives
    std::set<std::string> _unknown_lookups;  // files, as _looks' keys, whose lookups or text note_contents cannot tell
    std::unordered_map<std::string, bool> _exists;  // found_digest's, by path, once a run
    std::unordered_map<const Context *, ContextRecord> _records;  // each context's, parsed or read from its section
    ContextRecord *_record = nullptr;               // the context being parsed; null in a question
    std::unordered_map<std::string, size_t> _met;   // its parse's tags by tag_key: their index in _record->tags
    std::deque<CDeclarations> _drafts;              // each part of `_out` until seal, at the same index
    std::unordered_map<CXFile, CDeclarations *> _names_of;  // each file's draft; null for no file
    std::map<std::string, std::string> _unwritten;  // the texts of the parts parsed by this run, by digest
    std::vector<std::string> _assert_files;         // the files assert_file's parse read
    std::vector<std::pair<std::string, const std::string *>> _unsaved;  // name_unsaved_headers: names and texts
    Context *_out = nullptr;  // the C file being read
    size_t _headers = 0;      // its number of header lines
    CXFile _own_file = nullptr;     // the in-memory file, which holds the `-D` flags' lines
    FileLines _lines_of;            // each file of the unit: the line whose `#include` first brought it
    FileLines _reaching_lines_of;   // each file: the lines whose header reaches it, every `#include` counting
    std::unordered_map<std::string, AloneRead> _alone;  // read_alone's, by header
    std::unordered_map<std::string, std::string> _tokens;  // MacroShape::tokens of each macro of `_out` C reads
    std::vector<CXSourceLocation> _too_large;  // the enums the header parse warns of (report_header_errors)
    std::unordered_map<std::string, uint32_t> _recorded;  // how often the C file being read declares each name so far
    bool _assert_read = false;  // Program::c_assert_file is set (record)
    bool _fixed_enum = false;   // the enum whose constants are being read has a fixed underlying type (record)
    bool _wrote = false;        // this run wrote, or tried to, a cache file, so save_answers prunes
    std::unordered_map<std::string, TagInfo *> _tags;  // by USR, the same in every unit, and a definition's place
    std::unordered_map<std::string, std::vector<CPlace>> _definitions;  // each USR's definitions read (tag_of)
    std::unordered_map<std::string, MacroAnswer> _answers;  // this run's, by the question's digest
    // By ContextRecord::digest, the answers about that C file: by question digest, encoded's lines (answers_of).
    std::unordered_map<std::string, std::map<std::string, std::string>> _answer_files;
    std::set<std::string> _grown_answers;  // the digests of _answer_files to which this run added an answer
    ContextRecord _headerless;                    // the C file without headers (needs_headers)
    std::unordered_map<std::string, bool> _needs_headers;  // needs_headers', by the question's digest, tags aside
    CXIndex _question_index = nullptr;
    std::array<QuestionUnit, 2> _questions;        // of the C file without headers, of the last module's
    std::vector<TagInfo *> _question_tags;         // the Cove tags of the question being read, which tag_of returns
    std::string _question_asked;                   // the last question's key in `_answers`
    bool _untold_lengths = false;                  // a question that has UNTOLD_LAYOUT is read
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
    shape.tokens = shape.function_like ? "(" : "";

    for (size_t i = 0; i < text.size(); i++) {
        shape.tokens += kinds[i] == CXToken_Comment ? "" : " " + text[i];  // C reads a comment as a space
    }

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
 * `clang_visitChildren`'s callback: append each probe variable, address probe, probe typedef, a macro's or a name's of
 * CLANG_TYPEDEFS, and gone probe to the `std::vector<CXCursor>` in `probes`.
 */
CXChildVisitResult visit_probe(CXCursor cursor, CXCursor /*parent*/, CXClientData probes) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    std::string name = take(clang_getCursorSpelling(cursor));

    bool variable = name.starts_with(PROBE_PREFIX) || name.starts_with(ADDRESS_PROBE_PREFIX) ||
                    name.starts_with(GONE_PROBE_PREFIX);

    bool type_probe = name.starts_with(TYPE_PROBE_PREFIX) || name.starts_with(CLANG_TYPE_PROBE_PREFIX);

    if ((kind == CXCursor_VarDecl && variable) || (kind == CXCursor_TypedefDecl && type_probe)) {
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

/** Whether `kind` is an unsigned integer type's, which CXTypeKind lists together, `bool` first. */
bool is_unsigned_kind(CXTypeKind kind) {
    return kind >= CXType_Bool && kind <= CXType_UInt128;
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

    return is_unsigned_kind(integer) ? WideInt{clang_getEnumConstantDeclUnsignedValue(constant)}
                                     : WideInt{clang_getEnumConstantDeclValue(constant)};
}

/** A CName::constant as the header cache writes it: its value in decimal, or `-` for none (read_constant). */
std::string constant_text(std::optional<WideInt> constant) {
    return constant.has_value() ? decimal_text(*constant) : "-";
}

/** Read a CName::constant that constant_text wrote. */
std::optional<WideInt> read_constant(Words &in) {
    std::string word;
    in.read(word);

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

/**
 * `roles` as the caches write them: a word per role, `v`, `t`, `o`, `?` or `m<base>`, in upper case for one that is
 * MacroRole::perhaps, joined by `,`; `-` for none.
 */
std::string role_word(const std::vector<MacroRole> &roles) {
    std::string word;

    for (const MacroRole &role : roles) {
        word += (word.empty() ? "" : ",") + std::string(1, "vtmo?VTMO"[role.kind + (role.perhaps ? 5 : 0)]) +
                (role.kind == MacroRole::Member ? std::to_string(role.base) : "");
    }

    return word.empty() ? "-" : word;
}

/** The roles role_word wrote as `word`. */
std::vector<MacroRole> read_role_word(const std::string &word) {
    std::vector<MacroRole> roles;

    for (const std::string &part : word_parts(word, ',')) {
        size_t at = std::string_view("vtmo?VTMO").find(part[0]);
        auto kind = static_cast<MacroRole::Kind>(at % 5);
        auto base = static_cast<uint8_t>(kind == MacroRole::Member ? std::stoul(part.substr(1)) : 0);
        roles.push_back({kind, base, at > 4});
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
    std::vector<std::string> uses = word_parts(word, ',');

    for (std::string &name : uses) {
        std::ranges::replace(name, ':', ' ');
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
    std::vector<std::string> parts = word_parts(word, ':');
    auto part = [&](size_t i) { return static_cast<unsigned>(std::stoul(parts[i])); };

    return parts.size() != 4 ? TextRange{} : TextRange{part(0), part(1), part(2), part(3)};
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
 * The role probes of a call of `probe.callee` (spec 2.4): three functions, one per line, that call it as a statement
 * with a marker per piece that has tokens, and none for an empty piece, the markers being undeclared in the first,
 * values of their marker structs in the second and those structs' typedefs in the third, then three that initialize
 * with the call, as only there C reads a brace list with designators (read_roles).
 */
std::string role_probes(const RoleProbe &probe) {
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

    std::string text;

    for (const std::string &use : {call + ");", "int __cove_object__ = " + call + ");"}) {
        for (const std::string &declared : {std::string(), values, types}) {
            text += "void __cove_roles_" + std::to_string(text.size()) + "(void) { " + declared + "{ " + use + " } }\n";
        }
    }

    return text;
}

/**
 * The role of each piece of `probe`, whose text role_probes wrote after a `#line 1` naming `file` and the marker
 * structs, read from the errors libclang reports on its lines (spec 2.4). libclang gives no other record of how
 * an expansion looks a name up: a reference to a declared marker is lost where the expansion is invalid with it, so
 * the errors at undeclared or mismatched markers, which C reports whatever follows, are read, each by the fixed text
 * of its diagnostic in libclang 20, the version Cove links. A marker that is undeclared where C looks it up as an
 * ordinary identifier is a type (`unknown type name`) or a value (`use of undeclared identifier`, `call to undeclared
 * function`, or as a typedef `unexpected type name`); one that a marker struct lacks as a member is a member of that
 * argument; any other is not looked up. A call with a syntax error in each view as a statement may hide a marker, so
 * there a piece not looked up has its role in the call as an initializer, perhaps (MacroRole::perhaps). A callee
 * libclang does not know gives Unknown roles.
 */
std::vector<MacroRole> read_roles(CXTranslationUnit unit, std::string_view file, const RoleProbe &probe) {
    std::vector<MacroRole> none(probe.shape.size(), MacroRole{MacroRole::Other});
    std::array<std::vector<MacroRole>, 2> roles{none, none};  // as a statement, as an initializer
    std::set<unsigned> rejected;                              // the statement's views with a syntax error
    bool unknown = false;

    // clang_getNumDiagnostics builds the diagnostics again on each call when they hold notes, so it is called once.
    for (unsigned d = 0, count = clang_getNumDiagnostics(unit); d < count; ++d) {
        CXDiagnostic diagnostic = clang_getDiagnostic(unit, d);
        CXString name;
        unsigned line = 0;
        clang_getPresumedLocation(clang_getDiagnosticLocation(diagnostic), &name, &line, nullptr);
        std::string text = take(clang_getDiagnosticSpelling(diagnostic));
        bool error = clang_getDiagnosticSeverity(diagnostic) >= CXDiagnostic_Error;
        clang_disposeDiagnostic(diagnostic);
        size_t form = (line - ROLE_PROBES_START) / ROLE_VIEWS;
        unsigned view = (line - ROLE_PROBES_START) % ROLE_VIEWS;
        size_t open = text.find('\'');
        size_t close = open != std::string::npos ? text.find('\'', open + 1) : std::string::npos;

        if (!error || take(name) != file || line < ROLE_PROBES_START || form >= roles.size()) {
            continue;
        }

        if (form == 0 && text.starts_with("expected ")) {
            rejected.insert(view);
        }

        std::string kind = text.substr(0, open);
        std::string quoted = close != std::string::npos ? text.substr(open + 1, close - open - 1) : "";
        bool undeclared =
            view == 0 && (kind == "use of undeclared identifier " || kind == "call to undeclared function ");
        unknown = unknown || (undeclared && quoted == probe.callee);

        for (size_t i = 0; i < probe.shape.size(); i++) {
            size_t base = text.find(MARKER_STRUCT, close);
            MacroRole &role = roles.at(form)[i];

            if (quoted != argument_marker(i)) {
                continue;
            }

            if (view == 0 && kind == "unknown type name ") {
                role = {MacroRole::Type, 0, form == 1};
            } else if ((undeclared || (view == 2 && kind == "unexpected type name ")) && role.kind != MacroRole::Type) {
                role = {MacroRole::Value, 0, form == 1};
            } else if (view > 0 && kind == "no member named " && base != std::string::npos &&
                       role.kind == MacroRole::Other) {
                role = {MacroRole::Member, static_cast<uint8_t>(std::stoul(text.substr(base + MARKER_STRUCT.size()))),
                        form == 1};
            }
        }
    }

    for (size_t i = 0; i < probe.shape.size(); i++) {
        bool hidden = rejected.size() == ROLE_VIEWS && roles[0][i].kind == MacroRole::Other;
        roles[0][i] = unknown ? MacroRole{MacroRole::Unknown} : roles[hidden ? 1 : 0][i];
    }

    return roles[0];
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
 * True for a union definition clang keeps `transparent_union` on (spec 7.1). libclang exposes that attribute only as an
 * unexposed one with no name, so this reads its printing of the definition without the members, which spells each
 * attribute by its canonical name, whatever spelling or macro the header used; clang drops the attribute, with a
 * warning, where it does not hold, so such a definition never prints it.
 */
bool is_transparent_union(CXCursor definition) {
    if (clang_Cursor_hasAttrs(definition) == 0) {
        return false;
    }

    CXPrintingPolicy policy = clang_getCursorPrintingPolicy(definition);
    clang_PrintingPolicy_setProperty(policy, CXPrintingPolicy_TerseOutput, 1);
    std::string printed = take(clang_getCursorPrettyPrinted(definition, policy));
    clang_PrintingPolicy_dispose(policy);

    return printed.find("__attribute__((transparent_union))") != std::string::npos ||
           printed.find("[[gnu::transparent_union]]") != std::string::npos;
}

/** `clang_getInclusions`' callback: hand each file and the in-memory file's line that included it to `reader`. */
void visit_inclusion(CXFile file, CXSourceLocation *stack, unsigned depth, CXClientData reader);

/**
 * `clang_visitChildren`'s callback: add each `#include` directive and macro expansion to the Inclusion vector
 * `directives`, in the order the preprocessor read them, once each time it read one.
 */
CXChildVisitResult visit_include_directive(CXCursor cursor, CXCursor /*parent*/, CXClientData directives) {
    CXCursorKind kind = clang_getCursorKind(cursor);

    if (kind == CXCursor_InclusionDirective || kind == CXCursor_MacroExpansion) {
        Inclusion directive{kind == CXCursor_InclusionDirective ? clang_getIncludedFile(cursor) : nullptr};
        directive.expansion = kind == CXCursor_MacroExpansion ? cursor : clang_getNullCursor();
        CXSourceLocation place = clang_getCursorLocation(cursor);
        directive.place = place;
        unsigned column = 0;
        clang_getExpansionLocation(place, &directive.from, &directive.line, &column, nullptr);
        // libclang gives a file's line and column in the file's first entry, so the two are equal only there.
        CXTranslationUnit unit = clang_Cursor_getTranslationUnit(cursor);
        CXSourceLocation in_first = clang_getLocation(unit, directive.from, directive.line, column);
        directive.in_first = clang_equalLocations(place, in_first) != 0;
        static_cast<std::vector<Inclusion> *>(directives)->push_back(directive);
    }

    return CXChildVisit_Continue;
}

/** `clang_getInclusions`' callback: add each entry into a file but the in-memory file's to the vector `entries`. */
void visit_entry(CXFile file, CXSourceLocation *stack, unsigned depth, CXClientData entries) {
    if (depth > 0) {
        Inclusion entry{file};
        clang_getFileLocation(stack[0], &entry.from, &entry.line, nullptr, nullptr);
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

void visit_inclusion(CXFile file, CXSourceLocation *stack, unsigned depth, CXClientData reader) {
    if (depth > 0) {  // depth 0 is the in-memory file; the bottom of the stack is one of its `#include` lines
        unsigned line = 0;
        clang_getFileLocation(stack[depth - 1], nullptr, &line, nullptr, nullptr);
        static_cast<HeaderReader *>(reader)->note_inclusion(file, line);
    }
}

void HeaderReader::note_inclusion(CXFile file, unsigned line) {
    // A file a `-include` flag brings, whose `#include` is no header line, belongs with the command line's macros.
    bool header = line > _command_lines && line - _command_lines <= _headers * LINES_PER_HEADER;
    _lines_of.try_emplace(file, std::vector<size_t>{header ? (line - _command_lines) / LINES_PER_HEADER - 1
                                                           : _headers + COMMAND_LINE});
}

/**
 * Whether the enum `declaration` has a fixed underlying type (C23 6.7.3.3), which libclang's C API does not say: a `:`
 * token before its first `{`, or in a declaration without one.
 */
bool enum_is_fixed(CXCursor declaration) {
    CXTranslationUnit unit = clang_Cursor_getTranslationUnit(declaration);
    CXToken *tokens = nullptr;
    unsigned count = 0;
    bool fixed = false;
    clang_tokenize(unit, clang_getCursorExtent(declaration), &tokens, &count);

    for (unsigned i = 0; i < count && !fixed; i++) {
        std::string token = take(clang_getTokenSpelling(unit, tokens[i]));

        if (token == "{") {
            break;
        }

        fixed = token == ":";
    }

    clang_disposeTokens(unit, tokens, count);

    return fixed;
}

void HeaderReader::read_declaration(CXCursor cursor) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    std::string name = take(clang_getCursorSpelling(cursor));
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr, nullptr);

    // A macro of a file is recorded by the places it takes effect from (read_macros); a built-in or predefined one,
    // which every module's C sees, here, unless a -U flag removes it (command_line_source).
    if (kind == CXCursor_MacroDefinition) {
        if (file == nullptr && _command_line.find("\n#undef " + name + "\n") == std::string::npos) {
            _program.c_macros.insert(name);
            record(cursor, kind, name, _program.predefined_macros);
        }

        return;
    }

    CDeclarations *names = _names_of[file];

    if (kind == CXCursor_StructDecl || kind == CXCursor_UnionDecl || kind == CXCursor_EnumDecl) {
        // A struct that nothing else names, such as `struct tm` before any function uses it, still gets its members.
        // C gives the constants of an enum and the tags nested in a struct file scope.
        TagInfo &tag = tag_of(cursor);

        if (names != nullptr && tag.name() == c_tag_key(tag.kind, name)) {
            names->tags.emplace(tag.name(), CTag{&tag});
        }

        // An enum's constants are its children, and no enum holds another (record).
        _fixed_enum = kind == CXCursor_EnumDecl && enum_is_fixed(cursor);
        clang_visitChildren(cursor, visit_declaration, this);
    } else if (names != nullptr) {
        record(cursor, kind, name, *names);
    }
}

/**
 * Give each file of the C file being read a part with an empty draft, and clang's own typedefs the last one. The `-D`
 * and `-include` flags' files are COMMAND_LINE's; `visible` has the lines that make each other file visible.
 */
void HeaderReader::make_parts(const IncludeGraph &includes, const FileLines &visible) {
    _drafts.clear();
    _names_of.clear();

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
CDeclarations &HeaderReader::add_draft(CPart part) {
    part.names = &_drafts.emplace_back();
    _out->parts.push_back(std::move(part));

    return _drafts.back();
}

/**
 * Add the typedef, function, variable, enumeration constant or macro `cursor` declares as `name` to `out`. At the first
 * macro `assert` of a system header, set `Program::c_assert_file` too, which parses `#include <assert.h>` (assert_file).
 *
 * @param probes - a macro's: what the probes at the place it is recorded for say of it; none for a predefined one.
 * @param known - a macro's shape, when read already (macro_shape).
 */
void HeaderReader::record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out,
                          const MacroProbes *probes, const MacroShape *known) {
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
        c->definition = function ? prototype_of(cursor, name) : "";
        c->internal = kind != CXCursor_EnumConstantDecl && clang_getCursorLinkage(cursor) == CXLinkage_Internal;

        // C23 6.7.3.3: a constant has its enum's type when the enum has a fixed one or a value outside `int`, for
        // which libclang gives it the underlying type, else `int`.
        if (kind == CXCursor_EnumConstantDecl) {
            c->constant = enum_constant_value(cursor);
            c->enum_type = convert(clang_getCursorType(clang_getCursorSemanticParent(cursor)));
            bool as_int = !_fixed_enum && clang_getCanonicalType(type).kind == CXType_Int;
            c->type = as_int ? _types.builtin(BuiltinKind::Int) : c->enum_type;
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
        c->constant = found.constant;
        c->references = found.references;
        c->effects = found.effects;
        c->definition = std::move(shape.definition);
        c->tokens = std::hash<std::string>{}(shape.tokens);
        c->pastes = std::move(shape.pastes);
    }

    if (c == nullptr) {
        return;
    }

    c->system = clang_Location_isInSystemHeader(clang_getCursorLocation(cursor)) != 0;
    c->order = _recorded[name]++;
    CPlace place = place_of(cursor);
    c->command_line = place.file == _path && place.line <= _command_lines;

    // Whether a system header's `assert` is the C implementation's needs the file of `<assert.h>`'s (spec 7.4), which
    // a run asks once; each context that has one lists that parse's files.
    if (c->kind == CKind::Macro && c->system && name == "assert") {
        if (!_assert_read) {
            _assert_read = true;
            _program.c_assert_file = assert_file();
        }

        _record->asserts = true;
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

/** `clang_getInclusions`'s callback: append each included file to the `std::vector<CXFile>` in `files`. */
void visit_included_file(CXFile file, CXSourceLocation * /*stack*/, unsigned depth, CXClientData files) {
    if (depth > 0) {  // depth 0 is the in-memory file
        static_cast<std::vector<CXFile> *>(files)->push_back(file);
    }
}

/**
 * Note the text libclang read of `file`, which `unit` read, not the file as it is now, which may have been edited since
 * (note_read), and add the names it tests with `__has_include` to its lookups; once a run per file.
 */
void HeaderReader::note_contents(CXTranslationUnit unit, CXFile file) {
    std::string name = take(clang_getFileName(file));

    if (!_noted.insert(name).second) {
        return;
    }

    size_t size = 0;
    const char *text = clang_getFileContents(unit, file, &size);
    std::string_view contents = text == nullptr ? "" : std::string_view(text, size);
    bool first = text != nullptr && note_read(name, contents);

    // A file edited since the run first read it would give the cache one text's names under the other's digest.
    if (!tested_names(contents, directory_of(name), _looks[name]) || !first) {
        _unknown_lookups.insert(name);
    }
}

/** `clang_visitChildren`'s callback: append each child cursor to the `std::vector<CXCursor>` in `children`. */
CXChildVisitResult visit_child(CXCursor cursor, CXCursor /*parent*/, CXClientData children) {
    static_cast<std::vector<CXCursor> *>(children)->push_back(cursor);

    return CXChildVisit_Continue;
}

/** The presumed file of `cursor`'s place, which a `#line` gives a question's own C (QUESTION_FILE). */
std::string presumed_file(CXCursor cursor) {
    CXString file;
    clang_getPresumedLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr);

    return take(file);
}

/** The children of `cursor` of kind `kind`. */
std::vector<CXCursor> children_of(CXCursor cursor, CXCursorKind kind) {
    std::vector<CXCursor> children;
    clang_visitChildren(cursor, visit_child, &children);
    std::erase_if(children, [kind](CXCursor child) { return clang_getCursorKind(child) != kind; });

    return children;
}

/**
 * The lookups of a C file, `lines`, whose parse read `record.files`: the `#include` and `__has_include` lookups of each
 * of its files and of the `-include` flags, a lookup from no directory per header line, and `assert.h`'s when it has a
 * system `assert`.
 */
std::set<Look> HeaderReader::looks_of(const std::vector<CHeaderLine> &lines, const ContextRecord &record) const {
    std::set<Look> looks = _looks.at("");  // the `-include` flags', which note_unit makes

    for (const std::string &file : record.files | std::views::keys) {
        if (auto found = _looks.find(file); found != _looks.end()) {
            looks.insert(found->second.begin(), found->second.end());
        }
    }

    for (const CHeaderLine &line : lines) {
        looks.emplace("", line.import->header);
    }

    if (record.asserts) {
        looks.emplace("", "assert.h");
    }

    return looks;
}

/** CReader::lookups. */
std::string HeaderReader::lookups() const {
    std::set<Look> looks;
    std::string text = std::to_string(_include_dirs.size() + SYSTEM_DIRS.size());

    for (const std::set<Look> &noted : _looks | std::views::values) {
        looks.insert(noted.begin(), noted.end());
    }

    for (const ContextRecord &record : _records | std::views::values) {
        looks.insert(record.looks.begin(), record.looks.end());
    }

    for (const auto &module : _program.modules) {
        for (const Import &import : module->imports.imports) {
            looks.emplace("", import.header);
        }
    }

    looks.erase({"", ""});  // an import of a module's

    for (const std::string &dir : _include_dirs) {
        text += "\t" + dir;
    }

    for (std::string_view dir : SYSTEM_DIRS) {
        text += "\t" + std::string(dir);
    }

    for (const auto &[dir, name] : looks) {
        text += "\t" + dir + "\t" + name;
    }

    return text;
}

/** CReader::unknown_lookup_dirs. */
std::set<std::string> HeaderReader::unknown_lookup_dirs() const {
    if (_unknown_lookups.empty()) {
        return {};
    }

    std::set<std::string> dirs(SYSTEM_DIRS.begin(), SYSTEM_DIRS.end());
    dirs.insert(_include_dirs.begin(), _include_dirs.end());

    for (const std::string &file : _unknown_lookups) {
        dirs.insert(directory_of(file));
    }

    return dirs;
}

/** CReader::found. */
std::string HeaderReader::found(const std::string &lookups) {
    std::vector<std::string> parts;

    for (const auto &part : std::views::split(lookups, '\t')) {
        parts.emplace_back(part.begin(), part.end());
    }

    auto looks_at = parts.begin() + 1 + std::atoi(parts[0].c_str());
    std::set<Look> looks;

    for (auto at = looks_at; at != parts.end(); at += 2) {
        looks.emplace(at[0], at[1]);
    }

    return found_digest(looks, {parts.begin() + 1, looks_at});
}

/**
 * The digest of what each of `looks` finds: the paths that exist, in the lookup's directory and then in each of `dirs`,
 * the -I, CPATH and C_INCLUDE_PATH directories, in order, a text `--unsaved` gave counting as a file. Two runs that
 * get the same digest find each name where the other did, and as system headers when the other did, as the cache's key
 * holds the other flags and C_INCLUDE_PATH's value.
 */
std::string HeaderReader::found_digest(const std::set<Look> &looks, const std::vector<std::string> &dirs) {
    std::string text;
    auto add = [&](const std::string &dir, const std::string &name) {
        std::string path = dir + "/" + name;
        auto [exists, fresh] = _exists.try_emplace(path);
        exists->second = fresh ? source_exists(path) : exists->second;
        text += exists->second ? path + "\n" : "";
    };

    for (const auto &[dir, name] : looks) {
        if (!dir.empty()) {
            add(dir, name);
        }

        for (const std::string &include : dirs) {
            add(include, name);
        }

        text += "\n";
    }

    return text_digest(text);
}

/**
 * True for a value question's probes `__cove_address__`, `__cove_null__` and `__cove_fixed__`, whose own `&`,
 * initialization and call are no use the expansion makes, so read_accesses and has_effects leave them out.
 */
bool probe_only(CXCursor cursor) {
    std::string name = take(clang_getCursorSpelling(cursor));

    return clang_getCursorKind(cursor) == CXCursor_VarDecl &&
           (name == "__cove_address__" || name == "__cove_null__" || name == "__cove_fixed__");
}

/**
 * True if the expression at `cursor` is `va_arg` or one of clang's atomic operations, for which libclang has no cursor
 * kind of its own: the token it starts at names it, through macros and `##` too. An implicit conversion, which starts
 * at `operand`, its operand, is none.
 */
bool is_unexposed_operation(CXCursor cursor, CXCursor operand) {
    CXSourceLocation at = clang_getCursorLocation(cursor);

    if (clang_getCursorKind(cursor) != CXCursor_UnexposedExpr ||
        clang_equalLocations(at, clang_getCursorLocation(operand)) != 0) {
        return false;
    }

    CXTranslationUnit unit = clang_Cursor_getTranslationUnit(cursor);
    CXToken *token = clang_getToken(unit, at);
    std::string name = token != nullptr ? take(clang_getTokenSpelling(unit, *token)) : "";
    clang_disposeTokens(unit, token, token != nullptr ? 1 : 0);

    return name == "__builtin_va_arg" || name.starts_with("__c11_atomic_") || name.starts_with("__atomic_") ||
           name.starts_with("__scoped_atomic_");
}

/**
 * True if evaluating the expression under `cursor` may do more than give its value, an `item` line's `effect`: a call,
 * an assignment, `++`, `--`, `va_arg`, an atomic operation or a read of a volatile object, a name's, a member's, an
 * element's or a dereference's, not `addressed`, past parentheses and `.`. C evaluates no operand of `alignof`,
 * nor one of `sizeof` but a variable-length array's, which alone makes it no integer constant, nor a `_Generic`'s
 * controlling expression (C23 6.5.2.1, 6.5.4.4), which are left out, as are a value question's own probes (probe_only);
 * a `_Generic`'s associations all count, as libclang's cursors do not say which it selects.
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

    if (probe_only(cursor) || kind == CXCursor_StructDecl) {  // a struct's member lengths are constant
        return false;
    }

    if (kind == CXCursor_CallExpr || stores ||
        (lvalue && !addressed && clang_isVolatileQualifiedType(clang_getCursorType(cursor)) != 0)) {
        return true;
    }

    std::vector<CXCursor> children;
    clang_visitChildren(cursor, visit_child, &children);

    if (!children.empty() && is_unexposed_operation(cursor, children.front())) {
        return true;
    }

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
 * The entries of `unit` (clang_getInclusions) and the `#include` directives and macro expansions each holds
 * (visit_include_directive), both in the order the preprocessor met them: a directive opens the next entry when it
 * names that entry's file from its place, and is otherwise one a guard skipped; a directive or an expansion belongs to
 * its file's first entry when it lies there, else to the latest entry of its file, so a guarded header that re-enters
 * itself while open keeps the #include lines after that.
 * Each file is named as the unit's locations name it (_lines_of): an include directive names its file by the include's
 * spelling, a file `--unsaved` gives by the path read in its place (unsaved_c_files), one file, which the unit's
 * locations name as the latter.
 */
IncludeGraph HeaderReader::include_graph(CXTranslationUnit unit) const {
    std::vector<Inclusion> directives;
    std::vector<Inclusion> entries;
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_include_directive, &directives);
    clang_getInclusions(unit, visit_entry, &entries);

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

    for (const Inclusion &directive : directives) {
        const std::unordered_map<CXFile, size_t> &placed = directive.in_first ? first : latest;
        auto in = placed.find(directive.from);
        std::optional<size_t> owner = in != placed.end() ? std::optional{in->second} : std::nullopt;

        if (clang_getCursorKind(directive.expansion) == CXCursor_MacroExpansion) {
            graph.expansions.emplace_back(directive.expansion, owner.value_or(0));
            continue;
        }

        auto found = by_id.find(id_of(directive.file));
        CXFile file = found != by_id.end() ? found->second : directive.file;
        bool opens = next < entries.size() && entries[next].file == file && entries[next].from == directive.from &&
                     entries[next].line == directive.line;
        auto [known, is_new] = first.try_emplace(file, graph.files.size());
        size_t to = opens || is_new ? graph.files.size() : known->second;

        if (to == graph.files.size()) {
            graph.files.push_back(file);
            graph.includes.emplace_back();
            graph.opened[file].emplace_back(directive.place, to);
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
 * Give each file of the parse, in `out`, and each entry of `graph`, in `entry_lines` if given, the lines of `lines`
 * whose header reaches it through the includes `follows` accepts, `follows(file, header)`. Every `#include` counts,
 * also one a guard skips, so the order of the lines does not matter (spec 2.4).
 */
template <typename Follows>
void HeaderReader::attribute_files(const IncludeGraph &graph, const std::vector<CHeaderLine> &lines, Follows follows,
                                   FileLines &out, std::vector<std::vector<size_t>> *entry_lines) {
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

/** The file of `cursor`'s place, where its macro expansion puts it, or null. */
CXFile file_of(CXCursor cursor) {
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr, nullptr);

    return file;
}

/**
 * Note what `unit`, parsed with the preprocessing record, read: each file it includes (note_contents), and each name an
 * `#include` asks for as a lookup of its including file, from that file's directory. The in-memory file's header lines
 * differ per C file, so looks_of gives them; a `-include` flag's file is included from no file, and clang searches the
 * current directory first for it.
 *
 * @returns the names of the files it includes.
 */
std::set<std::string> HeaderReader::note_unit(CXTranslationUnit unit) {
    std::set<std::string> names;
    std::vector<CXFile> files;
    clang_getInclusions(unit, visit_included_file, &files);

    for (CXFile file : files) {
        note_contents(unit, file);
        names.insert(take(clang_getFileName(file)));
    }

    for (CXCursor directive : children_of(clang_getTranslationUnitCursor(unit), CXCursor_InclusionDirective)) {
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
 * Whether the macro `expansion` lies on a conditional directive, `#if`, `#ifdef`, `#ifndef` or `#elif`, also on a line
 * a backslash continues, the only place where a macro can make the preprocessor skip a declaration.
 */
bool on_conditional_line(CXTranslationUnit unit, CXCursor expansion) {
    CXFile file = nullptr;
    unsigned offset = 0;
    clang_getExpansionLocation(clang_getCursorLocation(expansion), &file, nullptr, nullptr, &offset);
    size_t size = 0;
    const char *text = file != nullptr ? clang_getFileContents(unit, file, &size) : nullptr;
    std::string_view before(text != nullptr ? text : "", text != nullptr ? std::min<size_t>(offset, size) : 0);
    size_t start = before.rfind('\n');

    while (start != std::string_view::npos && start > 0 && before[start - 1] == '\\') {
        start = start > 1 ? before.rfind('\n', start - 2) : std::string_view::npos;
    }

    std::string_view line = before.substr(start == std::string_view::npos ? 0 : start + 1);
    line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
    bool directive = line.starts_with('#');
    line.remove_prefix(std::min(line.find_first_not_of(" \t#"), line.size()));

    return directive && (line.starts_with("if") || line.starts_with("elif"));
}

/**
 * Fill Context::relies for the header lines of `lines` whose module is in the source root: the other lines whose files
 * the files its headers reach rely on. A line's reach is every file its headers include, at any depth, every `#include`
 * counting, also one an include guard skips (_reaching_lines_of). A declaration that an entry the line reaches holds
 * references (IncludeGraph::entry_of), or a macro an entry of `includes` the line reaches expands (`entry_lines`),
 * `#if` and `#ifdef` included, and each macro that macro reaches through CName::uses, whose file lies outside the reach
 * is relied on through the line that first brought its file (_lines_of), since removing that line's import drops it
 * from the C file.
 *
 * @returns every header line, of any module, whose reach tests a macro of a file outside it in a conditional
 * (on_conditional_line), which may have skipped what its header declares alone (read_alone), with what it relies on
 * that the alone reading may make unneeded, for a line of a source-root module: those tests, and its references of
 * declarations outside its reach, by key.
 */
GuardedLines HeaderReader::read_reliance(CXTranslationUnit unit, const IncludeGraph &includes,
                                         const std::vector<std::vector<size_t>> &entry_lines,
                                         const std::vector<CHeaderLine> &lines) {
    auto judged = [&](size_t l) { return lines[l].module->in_source_root; };
    GuardedLines guarded;

    std::vector<CXCursor> tops;
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_child, &tops);
    std::unordered_map<std::string, std::vector<CXCursor>> definitions;  // each macro's, by name
    std::map<std::pair<CXFile, unsigned>, std::vector<CXFile>> macro_files_at;  // by the definition's file and offset

    for (CXCursor top : tops) {
        if (clang_getCursorKind(top) == CXCursor_MacroDefinition) {
            definitions[take(clang_getCursorSpelling(top))].push_back(top);
        }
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
        CXCursor definition = clang_getCursorReferenced(expansion);
        CXFile file = nullptr;
        unsigned offset = 0;
        clang_getFileLocation(clang_getCursorLocation(definition), &file, nullptr, nullptr, &offset);
        auto [files, is_new] = macro_files_at.try_emplace({file, offset});
        files->second = is_new ? macro_files(definition, definitions) : files->second;
        rely(entry_lines[entry], files->second, on_conditional_line(unit, expansion) ? &test : nullptr);
    }

    for (CXCursor top : tops) {
        if (clang_isPreprocessing(clang_getCursorKind(top)) != 0) {
            continue;
        }

        const std::vector<size_t> &reaching = entry_lines.at(includes.entry_of(top));

        if (std::ranges::any_of(reaching, judged)) {
            visit_references(top, [&](CXCursor declaration) {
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
void HeaderReader::rely_where_needed(size_t line, const AloneRead &alone,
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

/** Every macro of the C file with its definitions (spec 2.4), and whether they have different text. */
std::vector<ProbedMacro> probed_macros(const std::vector<MacroDefinition> &definitions) {
    std::map<std::string, ProbedMacro> seen;
    std::vector<ProbedMacro> batch;

    for (size_t next = 0; next < definitions.size(); ++next) {
        const MacroDefinition &definition = definitions[next];
        ProbedMacro &macro = seen.try_emplace(definition.name, ProbedMacro{definition.name}).first->second;
        macro.several = macro.several || (!macro.all.empty() && definitions[macro.all.back()].shape.definition !=
                                                                    definition.shape.definition);
        macro.all.push_back(next);
    }

    std::ranges::move(seen | std::views::values, std::back_inserter(batch));

    return batch;
}

/**
 * The C file `source` with a batch of probes after it, for each macro of `batch`, under `#ifdef`: for an object-like
 * one, `static __auto_type __cove_macro_EOF = (EOF);`, `static __typeof__(&(EOF)) __cove_addr_EOF;`, which C's `&`
 * makes valid exactly for a function designator or an lvalue that is no bit-field (C23 6.5.4.2), and `typedef EOF
 * __cove_type_EOF;`, unless its replacement list does not balance its brackets, as it would swallow the probes
 * after it. Under `#else`, a gone probe, `static int __cove_gone_EOF;`. A macro with several definitions is expanded
 * in the last one's form, by its value probe or, for a function-like one, a call with empty arguments in a function
 * after the batch, whose expansion tells the definition in effect (read_probes). Last, `typedef __builtin_va_list
 * __cove_clang_type___builtin_va_list;` for each name of CLANG_TYPEDEFS, valid where the target has it.
 */
ProbeText probe_text(const std::string &source, const std::vector<MacroDefinition> &definitions,
                     const std::vector<ProbedMacro> &batch) {
    ProbeText probe;
    unsigned lines = 1;  // the physical line after the text counted so far
    size_t counted = 0;  // the size of that text
    auto append = [&](const std::string &text) { probe.text += text; };
    auto next_line = [&] {  // the physical line the text appended next starts on
        lines += static_cast<unsigned>(std::count(probe.text.begin() + static_cast<ptrdiff_t>(counted), probe.text.end(), '\n'));
        counted = probe.text.size();

        return lines;
    };

    append(source);
    std::vector<const ProbedMacro *> calls;  // the function-like macros with several definitions, after the batch

    for (const ProbedMacro &macro : batch) {
        const MacroShape &shape = definitions[macro.all.back()].shape;
        append("#ifdef " + macro.name + "\n");

        if (!shape.function_like && shape.balanced) {
            if (macro.several) {
                probe.expansions.emplace(next_line(), macro.name);
            }

            append("static __auto_type " + std::string(PROBE_PREFIX) + macro.name + " = (" + macro.name + ");\n");
            append("static __typeof__(&(" + macro.name + ")) " + std::string(ADDRESS_PROBE_PREFIX) + macro.name +
                   ";\n");
            append("typedef " + macro.name + " " + std::string(TYPE_PROBE_PREFIX) + macro.name + ";\n");
        }

        append("#else\nstatic int " + std::string(GONE_PROBE_PREFIX) + macro.name + ";\n#endif\n");

        if (macro.several && shape.function_like && shape.balanced) {
            calls.push_back(&macro);
        }
    }

    for (const ProbedMacro *macro : calls) {
        size_t parameters = definitions[macro->all.back()].shape.parameters;
        probe.expansions.emplace(next_line() + 1, macro->name);  // after its `#ifdef`
        append("#ifdef " + macro->name + "\nvoid __cove_call_" + macro->name + "(void) { " + macro->name + "(" +
               std::string(parameters > 0 ? parameters - 1 : 0, ',') + "); }\n#endif\n");
    }

    // Which typedefs clang declares itself the target has: a probe is valid exactly for those (CLANG_TYPEDEFS).
    for (std::string_view name : CLANG_TYPEDEFS) {
        append("typedef " + std::string(name) + " " + std::string(CLANG_TYPE_PROBE_PREFIX) + std::string(name) + ";\n");
    }

    return probe;
}

/**
 * Read the probe parse `unit` of `text` (probe_text) into `out`: the types, constants, addresses and type names of
 * the value probes, the gone probes, and for each expansion probe the
 * definition its expansion references, by its index in `definitions`, the parse's own definitions in the same order;
 * and the type of each valid CLANG_TYPEDEFS probe, into `clang_typedefs`.
 */
void HeaderReader::read_probes(CXTranslationUnit unit, const ProbeText &text,
                               const std::vector<MacroDefinition> &definitions, FileProbes &out) {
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
            out.gone.insert(name.substr(GONE_PROBE_PREFIX.size()));
        } else if (name.starts_with(CLANG_TYPE_PROBE_PREFIX) && valid) {
            std::string typedef_name = name.substr(CLANG_TYPE_PROBE_PREFIX.size());
            out.clang_typedefs[typedef_name] = convert(clang_getTypedefDeclUnderlyingType(probe));
        } else if (clang_getCursorKind(probe) == CXCursor_TypedefDecl && valid) {
            MacroProbes &found = out.probes[name.substr(TYPE_PROBE_PREFIX.size())];
            found.type_name = convert(clang_getTypedefDeclUnderlyingType(probe));
            found.references = references_of(probe);
        } else if (name.starts_with(ADDRESS_PROBE_PREFIX) && valid) {
            out.probes[name.substr(ADDRESS_PROBE_PREFIX.size())].addressable = true;
        } else if (const SemType *type = name.starts_with(PROBE_PREFIX) ? expansion_type(probe) : nullptr) {
            MacroProbes &found = out.probes[name.substr(PROBE_PREFIX.size())];
            found.type = type;
            found.constant = is_integer(type) ? probe_value(probe) : std::nullopt;
            found.references = references_of(probe);
            found.effects = has_effects(probe);
        }
    }

    std::vector<CXCursor> made;  // the parse's own definitions, which `definitions` lists in its order
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_macro_name, &made);

    for (CXCursor expansion : text.expansions.empty() || made.size() != definitions.size()
                                  ? std::vector<CXCursor>{}
                                  : children_of(clang_getTranslationUnitCursor(unit), CXCursor_MacroExpansion)) {
        CXFile file = nullptr;
        unsigned line = 0;
        clang_getFileLocation(clang_getCursorLocation(expansion), &file, &line, nullptr, nullptr);
        auto probe = file == own ? text.expansions.find(line) : text.expansions.end();

        if (probe == text.expansions.end() || take(clang_getCursorSpelling(expansion)) != probe->second) {
            continue;
        }

        CXCursor definition = clang_getCursorReferenced(expansion);
        auto found = std::ranges::find_if(made, [&](CXCursor macro) { return clang_equalCursors(macro, definition) != 0; });

        if (found != made.end()) {
            out.referenced[probe->second] = static_cast<size_t>(found - made.begin());
        }
    }
}

/**
 * Record each macro definition of the file being read in its file's part (_names_of, spec 2.4): one with the
 * tokens of the definition C reads after the headers in `macros`, typed by the probes there; any other but a `__` name's
 * in `replaced`, where the part has none C reads and C reads something under the name. The definition C reads is the
 * only one, or the one the expansion of a macro with several references; where none does, as after a header's `#pragma
 * pop_macro` that restores one of another form or parameter count, the last stands in for all, `shape_unknown`.
 */
void HeaderReader::place_macros(const std::vector<MacroDefinition> &definitions, const std::vector<ProbedMacro> &batch,
                                const FileProbes &probes) {
    _tokens.clear();

    for (const ProbedMacro &macro : batch) {
        const std::string &name = macro.name;
        auto referenced = probes.referenced.find(name);
        auto found = probes.probes.find(name);
        bool told = !macro.several ||
                    (referenced != probes.referenced.end() && definitions[referenced->second].name == name);
        size_t in_effect = macro.several && told ? referenced->second : macro.all.back();
        const MacroShape &read = definitions[in_effect].shape;
        bool gone = probes.gone.contains(name);
        bool reserved = name.starts_with("__");

        if (gone && (reserved || std::ranges::none_of(_drafts, [&](auto &names) { return names.has(name); }))) {
            continue;
        }

        // The one in effect last, so that a file that has several alike has its place.
        std::vector<size_t> order = reserved ? std::vector<size_t>{} : macro.all;
        std::erase(order, in_effect);
        order.push_back(in_effect);

        for (size_t i : order) {
            const auto &[cursor, _, shape] = definitions[i];
            bool alike = !gone && (!told || shape.tokens == read.tokens);

            CDeclarations *names = _names_of[file_of(cursor)];

            if (names == nullptr || (!alike && names->macros.contains(name))) {
                continue;
            }

            record(cursor, CXCursor_MacroDefinition, name, *names,
                   alike && found != probes.probes.end() ? &found->second : nullptr, alike ? &read : &shape);
            names->replaced.erase(name);

            if (alike) {
                names->macros.at(name).shape_unknown = !told;
                _tokens[name] = told ? read.tokens : "";
            } else {
                names->replaced.insert(names->macros.extract(name));
            }
        }
    }
}

/**
 * Record the macros of `unit`, the parse of a module's C file `source` (context_source), as they stand after its
 * headers (spec 2.4). `source` is parsed again with a batch of probes after it (probe_text), which types their
 * expansions: each record holds what the probes say (place_macros), and puts the typedefs clang declares itself that
 * the target has in the part of CLANG_OWN, the last make_parts made.
 */
void HeaderReader::read_macros(CXIndex index, CXTranslationUnit unit, const std::string &source) {
    std::vector<CXCursor> cursors;  // the definitions, in the order the file makes them
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_macro_name, &cursors);
    std::vector<MacroDefinition> definitions;

    for (CXCursor cursor : cursors) {
        std::string name = take(clang_getCursorSpelling(cursor));
        _program.c_macros.insert(name);
        _record->macros.insert(name);
        definitions.push_back({cursor, name, macro_shape(cursor)});
    }

    std::vector<ProbedMacro> batch = probed_macros(definitions);
    ProbeText text = probe_text(source, definitions, batch);

    // Many probes are errors, such as each macro that is not a constant. None is reported, and none stops the parse.
    // No probe reads a header's function bodies. Only an expansion probe needs the preprocessing record.
    CXUnsavedFile file{_path.c_str(), text.text.data(), text.text.size()};
    CXTranslationUnit probes_unit = nullptr;
    std::vector<const char *> args = _args;
    args.insert(args.end(), ROLE_FLAGS.begin(), ROLE_FLAGS.end());
    std::vector<CXUnsavedFile> files = unsaved_c_files(file);
    unsigned options = CXTranslationUnit_SkipFunctionBodies;
    options |= text.expansions.empty() ? CXTranslationUnit_None : CXTranslationUnit_DetailedPreprocessingRecord;
    FileProbes probes;

    if (clang_parseTranslationUnit2(index, _path.c_str(), args.data(), static_cast<int>(args.size()), files.data(),
                                    static_cast<unsigned>(files.size()), options, &probes_unit) == CXError_Success) {
        read_probes(probes_unit, text, definitions, probes);
        clang_disposeTranslationUnit(probes_unit);
    }

    place_macros(definitions, batch, probes);

    // The typedefs clang declares itself that the target has, in every C file, visible where a list names them.
    for (const auto &[name, type] : probes.clang_typedefs) {
        _drafts.back().typedefs[name] = CName{.type = type, .kind = CKind::Typedef};
    }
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

/**
 * The semantic type of a C type: its canonical type (typedefs resolved), with its qualifiers. Its parts are read as
 * written, so their typedefs stay; a record clang declares itself is named and written by register_tag
 * (CLANG_RECORDS).
 */
const SemType *HeaderReader::convert(CXType type) {
    CXType canonical = clang_getCanonicalType(type);
    unsigned quals = (clang_isConstQualifiedType(canonical) != 0 ? QUAL_CONST : 0U) |
                     (clang_isVolatileQualifiedType(canonical) != 0 ? QUAL_VOLATILE : 0U) |
                     (clang_isRestrictQualifiedType(canonical) != 0 ? QUAL_RESTRICT : 0U);
    CXType written = type;

    while (written.kind == CXType_Elaborated || written.kind == CXType_Typedef) {
        if (written.kind == CXType_Elaborated) {
            written = clang_Type_getNamedType(written);
            continue;
        }

        written = clang_getTypedefDeclUnderlyingType(clang_getTypeDeclaration(written));
    }

    // The written type where it has the canonical type's form, so its pointee, elements and parameters keep their
    // typedefs.
    CXType parts = written.kind == canonical.kind ? written : canonical;

    return _types.with_quals(convert_unqualified(canonical, parts), static_cast<uint8_t>(quals));
}

/**
 * The semantic type of a canonical C type, ignoring its qualifiers, whose pointee, elements and parameters are those of
 * `parts`, a type of the same form; for a type Cove does not model, the unknown type of its spelling.
 */
const SemType *HeaderReader::convert_unqualified(CXType type, CXType parts) {
    auto builtin = std::ranges::find(BUILTIN_KINDS, type.kind, &std::pair<CXTypeKind, BuiltinKind>::first);

    if (builtin != BUILTIN_KINDS.end()) {
        return _types.builtin(builtin->second);
    }

    if (type.kind == CXType_Pointer) {
        return _types.pointer_to(convert(clang_getPointeeType(parts)));
    }

    if (type.kind == CXType_ConstantArray || type.kind == CXType_IncompleteArray ||
        type.kind == CXType_VariableArray) {
        long long size = _untold_lengths ? -1 : clang_getArraySize(type);  // -1 for `[]` and a variable length
        std::optional<uint64_t> length = size >= 0 ? std::optional(static_cast<uint64_t>(size)) : std::nullopt;

        return _types.array_of(convert(clang_getArrayElementType(parts)), length, _untold_lengths);
    }

    if (type.kind == CXType_FunctionProto || type.kind == CXType_FunctionNoProto) {
        return convert_function(parts);
    }

    if (type.kind == CXType_Atomic) {
        return _types.with_quals(convert(clang_Type_getValueType(parts)), QUAL_ATOMIC);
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

    // libclang 20 has no kind for a bit-precise type, which it spells `_BitInt(24)` or `unsigned _BitInt(24)`.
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
        const SemType *lane = _types.without_quals(convert(clang_getElementType(parts)));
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

    // A Cove tag a question defines or declares is never a C tag (CReader::ask), and a block's only the one the
    // question's own C declares, as a header may have another tag of its name.
    bool own = !_question_tags.empty() && presumed_file(declaration) == QUESTION_FILE;

    for (TagInfo *tag : _question_tags) {
        if (c_tag_spelling(*tag) == spelling && (own || !is_block_tag(*tag))) {
            return *tag;
        }
    }

    CXCursor definition = clang_getCursorDefinition(declaration);
    MetTag met;
    met.defined = clang_Cursor_isNull(definition) == 0;
    CXCursor shown = met.defined ? definition : declaration;
    CXCursorKind cursor_kind = clang_getCursorKind(declaration);
    met.kind = cursor_kind == CXCursor_UnionDecl  ? TagKind::Union
               : cursor_kind == CXCursor_EnumDecl ? TagKind::Enum
                                                  : TagKind::Struct;
    met.usr = take(clang_getCursorUSR(declaration));
    met.place = place_of(shown);
    std::string name = take(clang_getCursorSpelling(declaration));

    // libclang spells an own-named tag `struct tm`, a typedef-named one `div_t`, others `struct (unnamed at …)`.
    met.own_name = spelling == std::string(tag_keyword(met.kind)) + " " + name;
    // libclang gives the tag without a name, or of a function, of each question one USR and place.
    bool alone = !met.own_name || clang_getCursorKind(clang_getCursorSemanticParent(shown)) == CXCursor_FunctionDecl;
    met.question = alone && _record == nullptr && met.place.file == _path ? _question_asked : "";
    met.name = met.own_name ? name : met.question.empty() && spelling.find(' ') == std::string::npos ? spelling : "";

    std::string key = tag_key(met);

    // A context's parse records each tag once, so a struct that points to itself stops here.
    if (auto known = _met.find(key); _record != nullptr && known != _met.end()) {
        return *_record->tags[known->second].tag;
    }

    met.place.doc = documented(shown, met.place.line);

    // An enum declared but not defined without a fixed type has none, as C reports its use (spec 7.4); one whose
    // values exceed every integer type gets clang's, which truncates them, with a warning.
    CXType integer = clang_getEnumDeclIntegerType(shown);
    const SemType *underlying = integer.kind != CXType_Invalid ? convert(integer) : nullptr;
    auto warned = [&](auto at) { return clang_equalLocations(at, clang_getCursorLocation(definition)) != 0; };
    met.too_large = met.defined && std::ranges::any_of(_too_large, warned);
    met.transparent = met.kind == TagKind::Union && met.defined && is_transparent_union(definition);
    met.size_zero = met.defined && clang_Type_getSizeOf(clang_getCursorType(definition)) == 0;
    met.underlying = underlying != nullptr && underlying->kind == SemKind::Builtin && is_integer(underlying)
                         ? underlying
                         : nullptr;
    TagInfo &tag = register_tag(met);
    bool build = tag.kind != TagKind::Enum && tag.fields_state != FieldsState::Built && met.defined;

    if (build) {
        tag.fields_state = FieldsState::Built;  // before the fields, so a struct that points to itself stops here
    }

    if (_record == nullptr) {
        if (build) {
            bool outer = std::exchange(_untold_lengths, _untold_lengths && !met.question.empty());
            collect_fields(clang_getCursorType(definition), tag.fields);
            _untold_lengths = outer;
        }

        return tag;
    }

    // Every tag a context defines gets the members its own parse reads, also one an earlier context built, so its
    // section holds what its parse alone gives (ContextRecord); the program's tag keeps the first context's.
    size_t index = _record->tags.size();
    _met.emplace(key, index);
    met.tag = &tag;
    _record->tags.push_back(std::move(met));

    if (tag.kind != TagKind::Enum && _record->tags[index].defined) {
        std::vector<Field> fields;  // collect_fields may meet more tags, which grow _record->tags
        collect_fields(clang_getCursorType(definition), fields);
        _record->tags[index].fields = std::move(fields);
    }

    if (build) {
        tag.fields = _record->tags[index].fields;
    }

    return tag;
}

/** The key `_tags` and a part's text have of a tag: its USR, and a definition's place and question, each a TagInfo. */
std::string HeaderReader::tag_key(const MetTag &met) const {
    std::string at = std::to_string(met.place.line) + ":" + std::to_string(met.place.col);

    return met.defined ? met.usr + " " + place_word(met.place.file) + ":" + at + met.question : met.usr;
}

/**
 * The TagInfo of `met`, made the first time its key is met (tag_key): the first definition of a USR is the tag Cove
 * source shares, a later one distinct, and a tag only declared lists the definitions read before it and after it; a
 * record clang declares itself is never shared.
 */
TagInfo &HeaderReader::register_tag(const MetTag &met) {
    auto [entry, is_new] = _tags.try_emplace(tag_key(met), nullptr);

    if (is_new) {
        // A record clang declares itself has no file, and `struct <name>` in C source would declare another tag. It is
        // named and written through the typedef clang declares for it (CLANG_RECORDS), and one the table lacks is a
        // type Cove cannot tell. The cached `tag` line holds `own_name`, the name and the file, so a context read from
        // the header cache gets the same.
        bool of_call = met.own_name && !met.question.empty();  // one that a macro call declares in a block
        bool own_record = met.own_name && (met.place.file.empty() || of_call);
        bool named = met.own_name && !own_record;  // a tag Cove source and other parses share by name
        const auto *row = std::ranges::find(CLANG_RECORDS, met.name, &ClangRecord::name);
        bool listed = own_record && row != CLANG_RECORDS.end();
        std::string record_name = listed && !row->element ? std::string(row->typedef_name)
                                                          : std::string(tag_keyword(met.kind)) + " " + met.name;
        std::vector<CPlace> &definitions = _definitions[met.usr];
        std::string digest = met.question.substr(0, met.question.find(' '));
        entry->second = own_record            ? &_types.anonymous_c_tag(met.kind, record_name)
                        : !named              ? &_types.anonymous_c_tag(met.kind, met.name)
                        : !met.defined        ? &_types.declared_c_tag(met.kind, met.name)
                        : !definitions.empty() || !met.question.empty() ? &_types.distinct_c_tag(met.kind, met.name)
                                                                        : &_types.c_tag(met.kind, met.name);
        entry->second->c_place = met.place;
        entry->second->c_spelling =
            listed && row->element ? "typeof(**(" + std::string(row->typedef_name) + " *)0)"
            : of_call ? record_name
            : !named && !met.question.empty() ? "__cove_" + text_digest(digest + met.usr)
                                              : "";

        if (own_record && !listed && !of_call) {
            entry->second->type = _types.untold("'" + record_name + "' is a record clang declares itself, which Cove "
                                                "cannot write in C");
        }

        entry->second->c_definitions = met.own_name && !met.defined ? definitions : std::vector<CPlace>{};
        entry->second->transparent = met.transparent;
        entry->second->size_zero = met.size_zero;
        entry->second->underlying = met.too_large              ? _types.too_large_enum(entry->second->name())
                                    : met.underlying != nullptr ? met.underlying
                                                                : entry->second->underlying;

        // A definition goes to the tag of the parses that only declare its kind and name, whichever is read first.
        if (auto declared = _tags.find(met.usr); named && met.defined && declared != _tags.end()) {
            declared->second->c_definitions.push_back(met.place);
        }

        if (named && met.defined) {
            definitions.push_back(met.place);
        }
    }

    return *entry->second;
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
            const std::vector<Field> &members =
                _record == nullptr ? inner.fields : std::ranges::find(_record->tags, &inner, &MetTag::tag)->fields;

            for (Field member : members) {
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
            out.back().bit_field = clang_Cursor_isBitField(field) != 0;
        }
    }
}

/** The headers of a module's C file as C: per line of `lines`, a `#line` naming its `import c`, then the `#include`. */
std::string headers_source(const std::vector<CHeaderLine> &lines) {
    std::string source;

    for (const CHeaderLine &line : lines) {  // LINES_PER_HEADER lines each
        const Import &import = *line.import;
        source += "#line " + std::to_string(import.loc.line) + " \"" + import.loc.file->path + "\"\n";
        source += "#include \"" + import.header + "\"\n";
    }

    return source;
}

/**
 * Report each located error of libclang where `#line` places it, and add each `-Wenum-too-large` warning's location to
 * `too_large` (tag_of). An error without a location concerns flags only the C compiler knows, so it is left to it.
 * With `first`, none is reported, and the first goes there, as `<file's last path component>:<line>: <message>`.
 *
 * @returns true if there was no such error.
 */
bool report_header_errors(CXTranslationUnit unit, std::vector<CXSourceLocation> *too_large = nullptr,
                          std::string *first = nullptr) {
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

/** Each key that header line or ExtraEntry `line` makes visible, with the `__` ones it alone has, to `add`. */
template <typename Add> void each_line_key(const Context &context, size_t line, const Add &add) {
    CReach at{static_cast<uint32_t>(line)};

    for (const CPart &part : context.parts) {
        bool reached = part.first == at || std::ranges::count(part.reach, at) != 0;
        part.names->each_key([&](std::string_view key) {
            if (reached && std::ranges::count(part.reach_of(key), at) != 0) {
                add(key);
            }
        });
    }
}

/** Each key that `module`'s own headers bring (owns), with the import line of the header, to `add`. */
template <typename Add> void each_own_key(const Module &module, const Add &add) {
    for (size_t i = 0; i < module.c_file_lines.size(); ++i) {
        // An own header that a module below includes too is still the module's own.
        if (const Import *own = own_import(module, module.c_file_lines[i])) {
            each_line_key(*module.c_context, i, [&](std::string_view key) {
                if (!is_reserved_c_name(key)) {
                    add(key, *own);
                }
            });
            std::ranges::for_each(own->names, [&](const ImportedName &listed) { add(listed.name, *own); });
        }
    }
}

/**
 * Add to `module.c_exposed` the keys `import` passes on from its target (spec 2.2); none for an import no export line
 * names, each with the headers it comes through. A list names no tag, so only a whole re-export passes a tag on.
 *
 * @returns true if `module.c_exposed` gained a key or a header.
 */
bool merge_reexported(Module &module, const Import &import) {
    // An import no export line names passes nothing on; checking here skips its target's keys, which passes_on would
    // each reject.
    if (!import.passes_any() || import.target == nullptr) {
        return false;
    }

    bool grew = false;

    for (const auto &[key, headers] : import.target->c_exposed) {
        if (import.passes_on(key)) {
            std::set<std::string_view> &into = module.c_exposed[key];
            size_t before = into.size();
            into.insert(headers.begin(), headers.end());
            grew = grew || into.size() != before;
        }
    }

    return grew;
}

/**
 * Add to `module.c_listed` the C names export lists pass on through `import`, or, when an export line passes its
 * target on whole, the names the target passes on so (warn_c_names); none for an import no export line names.
 *
 * @returns true if `module.c_listed` gained a name.
 */
bool add_listed(Module &module, const Import &import) {
    if (!import.passes_any() || import.target == nullptr) {
        return false;
    }

    size_t before = module.c_listed.size();

    if (import.passes_whole) {
        module.c_listed.insert(import.target->c_listed.begin(), import.target->c_listed.end());
    }

    for (const std::string &name : import.passed_names) {
        if (import.target->c_exposed.contains(name)) {
            module.c_listed.insert(name);
        }
    }

    return module.c_listed.size() != before;
}

/** Report each name `module`'s `import c` lines list that its C file lacks (spec 2.4); false if there is one. */
bool check_listed(const Module &module) {
    const Context &context = *module.c_context;
    bool ok = true;

    for (const Import &line : module.imports.imports) {
        if (line.kind != ImportKind::CHeader) {
            continue;  // a module import's list holds no name starting with `__`
        }

        for (const ImportedName &name : line.names) {
            if (context.holders(name.name).empty() && !context.predefined->has(name.name)) {
                bool clang = std::ranges::find(CLANG_TYPEDEFS, name.name) != CLANG_TYPEDEFS.end();
                error(name.loc, "C header '" + line.header + "' has no declaration named '" + name.name + "'" +
                                    (clang ? ", and clang does not declare it for this build's target and flags" : ""));
                ok = false;
            }
        }
    }

    return ok;
}

/**
 * Give header line `line` of the C file being read, as a part, what its header has read alone and the line lacks,
 * with `strict` visibility through private files only: a declaration as another line has it; a macro with the tokens of
 * the one C reads as that one; else, where C reads something under the name, what the header has alone, in `replaced`.
 * When its header does not compile alone, libclang's error (Context::unreadable). Its hidden names stay those of the
 * files it reaches, for the warning that it includes a name's file but does not make it visible.
 */
void HeaderReader::give_alone_names(size_t line, const AloneRead &alone, bool strict) {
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

/**
 * Put in `module.c_exposed` what its export lines pass on of its own headers (spec 2.2), each key with the header it
 * comes from: the keys of each header they name, with the `__` names its `import c` line lists, and each export list
 * entry no import line gives, a C name of its own headers, also in `c_listed`.
 */
void expose_own_names(Module &module) {
    for (const Export &line : module.imports.exports) {
        for (const ExportedName &entry : line.names) {
            if (entry.import == nullptr && owns(module, entry.name)) {
                module.c_listed.insert(entry.name);
            }
        }
    }

    each_own_key(module, [&](std::string_view key, const Import &own) {
        if (own.passes_whole || module.c_listed.contains(std::string(key))) {
            module.c_exposed[key].insert(own.header);
        }
    });
}

} // namespace

const Import *own_import(const Module &module, const CHeaderLine &line) {
    auto is_own = [&](const Import &import) { return import.header == line.import->header; };
    auto own = std::ranges::find_if(module.imports.imports, is_own);

    return own != module.imports.imports.end() ? &*own : nullptr;
}

namespace {

/**
 * Read the C file of `module`, its own headers after those of every module it imports, directly or not, and expose what
 * its export lines pass on of its own (expose_own_names). False after reporting libclang's errors or a listed name that
 * the C file lacks.
 */
bool HeaderReader::read_exports(Module &module) {
    std::string key;
    module.c_file_lines = context(module, key);
    const std::vector<CHeaderLine> &lines = module.c_file_lines;
    auto [entry, is_new] = _program.c_contexts.try_emplace(key);

    if (is_new) {
        entry->second.relies.resize(lines.size());
        entry->second.unreadable.resize(lines.size());
        entry->second.predefined = &_program.predefined_macros;
        entry->second.program = &_program;

        // A C file whose cache section still holds is read from it, so a change reads again only what it reaches.
        if (!load_context(key, entry->second) && !parse(lines, key.starts_with("\n"), entry->second)) {
            return false;
        }

        ContextRecord &record = _records.at(&entry->second);
        record.digest = context_digest(key, record);
    }

    module.c_context = &entry->second;
    bool ok = check_listed(module);
    expose_own_names(module);

    return ok;
}

/**
 * The `import c` lines of `module`'s C file (Program::c_headers), with in `key` the text that tells that file from
 * others: its headers, then the command-line lines, which Cove's `-D_DEFAULT_SOURCE` gives every file. A
 * module's own preprocessor lines are no part of it (spec 2.4).
 */
std::vector<CHeaderLine> HeaderReader::context(const Module &module, std::string &key) const {
    std::vector<CHeaderLine> lines = _program.c_headers(module.component);

    // Strict visibility applies to the source root's modules only, so a library reads its headers the same way in
    // every program (spec 2.4). No header name is empty, so a key starting with an empty line is a strict parse's.
    key = _program.strict_c_visibility && module.in_source_root ? "\n" : "";

    for (const CHeaderLine &line : lines) {
        key += line.import->header + "\n";
    }

    key += _command_line;

    return lines;
}

/** The text libclang reads as a module's C file: the command-line lines, then per header of `lines` a `#line` and its
 * `#include`. */
std::string HeaderReader::context_source(const std::vector<CHeaderLine> &lines) const {
    return _command_line + headers_source(lines);
}

/**
 * Name each text `--unsaved` gave a file that is no Cove source, as a C header the editor holds unsaved, as each `-I`,
 * `CPATH` or `C_INCLUDE_PATH` directory under which it lies spells it, which is the name libclang gives the saved file
 * it finds there; by its own path when none does.
 */
void HeaderReader::name_unsaved_headers() {
    for (const std::string &path : unsaved_paths()) {
        size_t named = _unsaved.size();

        for (const std::string &dir : path.ends_with(".cove") ? std::vector<std::string>{} : _include_dirs) {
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
 * Parse `source`, the C file of one header line, as read_alone reads it: with the build's flags, the preprocessing
 * record and no function bodies, in `index`; null when it does not compile, with libclang's first error in `error`.
 */
CXTranslationUnit HeaderReader::alone_unit(CXIndex index, const std::string &source, std::string &error) {
    CXUnsavedFile file{_path.c_str(), source.data(), source.size()};
    std::vector<CXUnsavedFile> files = unsaved_c_files(file);
    CXTranslationUnit unit = nullptr;
    unsigned options = CXTranslationUnit_DetailedPreprocessingRecord | CXTranslationUnit_SkipFunctionBodies;
    clang_parseTranslationUnit2(index, _path.c_str(), _args.data(), static_cast<int>(_args.size()), files.data(),
                                static_cast<unsigned>(files.size()), options, &unit);
    error = unit == nullptr ? UNPARSED_FLAGS : "";

    if (unit != nullptr && !report_header_errors(unit, nullptr, &error)) {
        clang_disposeTranslationUnit(unit);
        unit = nullptr;
    }

    return unit;
}

/** The `#ifdef` lines that ask, after its files, whether each macro `unit`'s files define is still defined. */
std::string defined_probes(CXTranslationUnit unit, CXFile own) {
    std::set<std::string> names;

    for (CXCursor macro : children_of(clang_getTranslationUnitCursor(unit), CXCursor_MacroDefinition)) {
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
 * Each name and tag that `parent`'s children declare, at any depth of a tag, by its key, with its cursor and whether it
 * is complete, a tag or typedef only where its type has a size by the end of the parse, to `found`.
 */
template <typename Found> void declared_keys(CXCursor parent, Found found) {
    std::vector<CXCursor> children;
    clang_visitChildren(parent, visit_child, &children);

    for (CXCursor child : children) {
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

/**
 * What `line`'s header declares read alone, after the command line only, once a run per header (_alone): libclang's
 * first error when it does not compile so, else each name and tag its files declare, with whether one it reaches
 * through private files declares it, and each macro they leave defined. A first parse lists the macros its files
 * define; a second with an `#ifdef` per macro after the header tells which are still defined, and where (spec 2.4).
 */
const AloneRead &HeaderReader::read_alone(const CHeaderLine &line) {
    auto [found, is_new] = _alone.try_emplace(line.import->header);
    AloneRead &out = found->second;

    if (!is_new) {
        return out;
    }

    CXIndex index = clang_createIndex(0, 0);
    std::string source = context_source({line});
    CXTranslationUnit unit = alone_unit(index, source, out.error);

    if (unit != nullptr) {
        source += defined_probes(unit, clang_getFile(unit, _path.c_str()));
        clang_disposeTranslationUnit(unit);
        unit = alone_unit(index, source, out.error);
    }

    if (unit != nullptr) {
        read_alone_keys(unit, line, out);
        clang_disposeTranslationUnit(unit);
    }

    clang_disposeIndex(index);

    return out;
}

/**
 * Fill `out` from `unit`, the parse of `line`'s header alone with read_alone's `#ifdef` lines after it: its keys and
 * the files it read. It overwrites the unit state of the C file being read (_own_file, _headers, _recorded, _lines_of),
 * which nothing reads after read_reliance.
 */
void HeaderReader::read_alone_keys(CXTranslationUnit unit, const CHeaderLine &line, AloneRead &out) {
    _own_file = clang_getFile(unit, _path.c_str());
    _headers = 1;
    _recorded.clear();
    _lines_of.clear();
    clang_getInclusions(unit, visit_inclusion, this);
    IncludeGraph includes = include_graph(unit);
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
            MacroShape shape = macro_shape(cursor);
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

    declared_keys(clang_getTranslationUnitCursor(unit), add);

    // An `#ifdef` of a defined macro references the definition in effect.
    for (CXCursor probe : children_of(clang_getTranslationUnitCursor(unit), CXCursor_MacroExpansion)) {
        if (file_of(probe) == _own_file) {
            add(take(clang_getCursorSpelling(probe)), clang_getCursorReferenced(probe), true);
        }
    }

    note_unit(unit);

    for (const auto &[read, first] : _lines_of) {
        out.files.push_back(take(clang_getFileName(read)));
    }
}

/**
 * Parse a module's C file, `lines`, each declaration into the part of `out` of its file, with strict visibility if
 * `strict`, and each macro as the headers leave it (read_macros); false after reporting libclang's errors.
 */
bool HeaderReader::parse(const std::vector<CHeaderLine> &lines, bool strict, Context &out) {
    _headers = lines.size();
    std::string source = context_source(lines);
    CXUnsavedFile file{_path.c_str(), source.data(), source.size()};
    CXIndex index = clang_createIndex(0, 0);
    CXTranslationUnit unit = nullptr;
    // Bodies too, so that what a header's `inline` function uses counts for its line's reliance (read_reliance).
    unsigned options = CXTranslationUnit_DetailedPreprocessingRecord;
    std::vector<CXUnsavedFile> files = unsaved_c_files(file);
    std::vector<const char *> args = _args;
    args.back() = "-Wsystem-headers";  // in place of `-w`, so that -Wenum-too-large tells its enums (tag_of)
    args.push_back("-Wenum-too-large");
    CXErrorCode status =
        clang_parseTranslationUnit2(index, _path.c_str(), args.data(), static_cast<int>(args.size()), files.data(),
                                    static_cast<unsigned>(files.size()), options, &unit);

    if (status != CXError_Success) {
        error_general(UNPARSED_FLAGS);
    }

    bool ok = status == CXError_Success;

    if (ok) {
        _own_file = clang_getFile(unit, _path.c_str());
        ok = report_header_errors(unit, &_too_large);
    }

    // Also of a C file that does not compile, which a change of these files or of what their names find may repair.
    if (status == CXError_Success) {
        out.files = note_unit(unit);
    }

    if (ok) {
        _record = &_records[&out];
        _met.clear();
        _recorded.clear();
        _out = &out;
        _lines_of.clear();
        _reaching_lines_of.clear();
        clang_getInclusions(unit, visit_inclusion, this);
        IncludeGraph includes = include_graph(unit);
        FileLines visible;
        std::vector<std::vector<size_t>> entry_lines;  // each entry of `includes`: the lines whose header reaches it

        attribute_files(includes, lines, [](CXFile, const std::string &) { return true; }, _reaching_lines_of,
                        &entry_lines);

        if (strict) {
            attribute_files(includes, lines, is_private, visible);
        }

        make_parts(includes, strict ? visible : _reaching_lines_of);
        clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_declaration, this);
        read_macros(index, unit, source);
        out.index();

        for (const auto &[line, waiting] : read_reliance(unit, includes, entry_lines, lines)) {
            const AloneRead &alone = read_alone(lines[line]);
            give_alone_names(line, alone, strict);
            rely_where_needed(line, alone, waiting);
        }

        // Its section lists the files its parse read, and `<assert.h>`'s when it has a system header's assert.
        for (const std::string &read : out.files) {
            _record->files.emplace(read, file_digest(read));
        }

        for (const std::string &read : _record->asserts ? _assert_files : std::vector<std::string>{}) {
            _record->files.emplace(read, file_digest(read));
        }

        // A file whose lookups its text does not tell keeps the C file out of the cache (_unknown_lookups).
        _record->looks = looks_of(lines, *_record);
        _record->found = found_digest(_record->looks, _include_dirs);
        _record->parsed = true;
        _record->cached = std::ranges::none_of(_record->files | std::views::keys,
                                               [&](const auto &read) { return _unknown_lookups.contains(read); });
        seal(out);
        _record = nullptr;
    }

    if (unit != nullptr) {
        _too_large.clear();  // locations in the unit
        clang_disposeTranslationUnit(unit);
    }

    clang_disposeIndex(index);

    return ok;
}

/** Give `context`, just parsed, its parts as Program::c_parts holds them, once for all C files that read one alike. */
void HeaderReader::seal(Context &context) {
    std::unordered_map<const TagInfo *, std::string> tag_keys;

    for (const MetTag &met : _record->tags) {
        tag_keys.emplace(met.tag, tag_key(met));
    }

    for (size_t i = 0; i < _drafts.size(); ++i) {
        CPart &part = context.parts[i];
        std::ranges::for_each(_drafts[i].macros | std::views::keys, [&](auto &name) { _record->macros.erase(name); });
        std::string text = part_text(_drafts[i], tag_keys);
        part.digest = text_digest(text);
        part.names = &_program.c_parts.try_emplace(part.digest, std::move(_drafts[i])).first->second;

        if (_record->cached) {
            _unwritten.emplace(part.digest, std::move(text));
        }
    }
}

/**
 * The cache's key: reader_identity, libclang's flags without the -I ones and C_INCLUDE_PATH's value, each part after
 * its length, so that different lists never give the same text: what every section depends on besides its own C file
 * and what its lookups find in the -I, CPATH and C_INCLUDE_PATH directories (found_digest). Empty, which turns the
 * cache off, when the executable cannot be read, or when the flags, the -D lines included, spell what tested_names
 * cannot tell or a test, or name a `--config` file, a VFS overlay, modules or MSVC's rules.
 */
std::string HeaderReader::cache_key() const {
    std::string identity = reader_identity();
    std::vector<std::string> parts{identity};

    // Two programs differ in their -I directories, so found_digest checks those per section instead, with CPATH's.
    for (size_t i = 0; i < _args.size(); ++i) {
        std::string_view arg = _args[i];
        i += arg == "-I" ? 1 : 0;  // its directory too

        if (!arg.starts_with("-I")) {
            parts.emplace_back(arg);
        }
    }

    // C_INCLUDE_PATH's directories, as -isystem's, make their headers system ones, whose errors clang drops.
    const char *system = std::getenv("C_INCLUDE_PATH");
    parts.emplace_back(system == nullptr ? "" : system);

    std::string key;
    std::string flags = _command_line;  // a line per part, for tested_names

    for (const std::string &part : parts) {
        key += std::to_string(part.size()) + "\n" + part;
        flags += part + "\n";
    }

    // Every C file reads the flags, so one whose macro makes clang look up a file turns the cache off, as do a
    // configuration file or VFS overlay, which the key does not hold, modules, whose maps clang looks up, and MSVC's
    // rules, under which a quoted name is looked up from every file of the include stack.
    constexpr std::array<std::string_view, 8> UNTOLD_FLAGS = {
        "--config", "-fmodule", "module-map", "vfsoverlay", "ms-compat", "msvc", "windows", "win32"};
    std::set<Look> tests;
    auto spells = [&flags](std::string_view flag) { return flags.find(flag) != std::string::npos; };
    bool told = tested_names(flags, "", tests) && tests.empty() && std::ranges::none_of(UNTOLD_FLAGS, spells);

    return identity.empty() || !told ? "" : std::to_string(std::hash<std::string>{}(key));
}

/** The cache file of `key` under this run's key: a C file's section (save_cache), or what modules declare (keep). */
std::string HeaderReader::cache_path(const std::string &key, std::string_view suffix) const {
    return _cache_dir + "/" + text_digest(_key + "\n" + key) + std::string(suffix);
}

/**
 * Fill `out`, the C file of `key`, from its section file, registering its tags as its parse would, when the file is
 * whole and was written with this run's key, each of its lookups finds what it found for its writer, every file it
 * lists still has the digest its parse read, and the file of each part this run has not read yet is whole. The
 * predefined macros come from the first section read, when no parse gave them, as they depend on the key alone.
 *
 * @returns true if the section was read; false leaves `out` and the tags as they were.
 */
bool HeaderReader::load_context(const std::string &key, Context &out) {
    std::string text;

    if (_key.empty() || !read_cache_file(cache_path(key, SECTION_SUFFIX), text)) {
        return false;
    }

    Words in(text);
    std::string word;

    if (!in.read(word) || word != _key) {
        return false;
    }

    bool predefined = _program.predefined_macros.macros.empty();
    std::string name;
    size_t count = 0;

    for (int function_like = 0; in.read(word) && word == "pmacro" && in.read(function_like, name);) {
        if (predefined) {
            CName &macro = _program.predefined_macros.macros[name] =
                CName{.type = _types.unknown(), .kind = CKind::Macro};
            macro.function_like = function_like != 0;
            _program.c_macros.insert(name);
        }
    }

    // `looks <count> <found digest>`, then a line for each lookup's directory and one for its name.
    std::string found;
    std::set<Look> looks;
    in.read(count, found);
    in.skip();

    for (size_t i = 0; i < count; ++i) {
        std::string dir = in.line();
        looks.emplace(std::move(dir), in.line());
    }

    if (found_digest(looks, _include_dirs) != found) {
        return false;
    }

    std::map<std::string, std::string> files;
    in.read(word, count);

    for (size_t i = 0; i < count; ++i) {
        std::string digest;
        in.read(digest);
        in.skip();  // the space before the path, which may contain spaces
        std::string path = in.line();

        if (file_digest(path) != digest) {
            return false;
        }

        files.emplace(std::move(path), std::move(digest));
    }

    std::map<std::string, std::string> texts;  // of the parts that no C file of this run has read, by digest
    in.read(word, count);
    std::vector<CPart> parts(count);

    for (CPart &part : parts) {
        in.read(part.digest, part.first.line, count);
        part.reach.resize(count);

        for (CReach &at : part.reach) {
            in.read(at.line, at.hidden);
        }

        if (!_program.c_parts.contains(part.digest) &&
            !read_cache_file(_cache_dir + "/" + part.digest + std::string(PART_SUFFIX), texts[part.digest])) {
            return false;
        }
    }

    ContextRecord &record = _records[&out];
    record.files = std::move(files);
    record.looks = std::move(looks);
    record.found = std::move(found);
    CDeclarations none;  // a section has no names
    read_entries(in, out, record, none);

    for (CPart &part : parts) {
        auto [shared, is_new] = _program.c_parts.try_emplace(part.digest);
        part.names = &shared->second;

        if (is_new) {
            Words names(texts.at(part.digest));
            names.line();  // the cache's key, as in this section
            read_entries(names, out, record, shared->second);
        }
    }

    out.parts = std::move(parts);
    out.index();

    return true;
}

/**
 * The digest of what the parse of the C file of `key` depends on, `record`'s files with their digests and what its
 * lookups found among them, under which the answers cache keeps the answers about that C file; empty when the cache
 * is off or the C file is not cached.
 */
std::string HeaderReader::context_digest(const std::string &key, const ContextRecord &record) const {
    std::string text = _key + "\n" + std::to_string(key.size()) + "\n" + key;

    for (const auto &[file, digest] : record.files) {
        text += "\n" + digest + " " + file;
    }

    text += "\n" + record.found;

    return _key.empty() || !record.cached ? "" : text_digest(text);
}

/**
 * Read a context's section after its parts (context_section) into `context` and `record`: its tags, which it registers,
 * its types, members, reliance and macros; or, once those tags are registered, a part's text (part_text) into `names`.
 */
void HeaderReader::read_entries(Words &in, Context &context, ContextRecord &record, CDeclarations &names) {
    std::vector<const SemType *> types{nullptr};
    std::vector<TagInfo *> tags{nullptr};  // by the number a type or a member names each by
    auto tag_at = [&](const std::string &field) { return tags.at(std::stoul(field)); };
    std::string word;

    while (in.read(word)) {
        size_t index = 0;
        size_t type = 0;
        std::string name;
        std::string doc;  // a doc comment's range (range_word)

        if (word == "tag") {
            MetTag &met = record.tags.emplace_back();
            int kind = 0;
            in.read(kind, met.defined, met.own_name, type, met.too_large, met.transparent, met.size_zero,
                    met.place.line, met.place.col, doc);
            in.skip();  // the space before the USR, which may contain spaces
            met.kind = static_cast<TagKind>(kind);
            met.underlying = types.at(type);
            met.place.doc = read_range_word(doc);
            met.usr = in.line();
            met.name = in.line();  // lines of their own, as they may contain spaces too
            met.place.file = place_file(in);
            met.tag = &register_tag(met);
            tags.push_back(met.tag);
        } else if (word == "key") {
            in.skip();  // the space before the key, which may contain spaces
            tags.push_back(_tags.at(in.line()));
        } else if (word == "type") {
            types.push_back(read_type(in, tag_at, types));
        } else if (word == "fields") {
            in.read(index);
            MetTag &met = record.tags.at(index - 1);
            read_tag_fields(in, met.fields, tag_at, types);

            // The program's tag keeps the members of the first C file that defines it, as when parsing.
            if (met.tag->fields_state != FieldsState::Built) {
                met.tag->fields_state = FieldsState::Built;
                met.tag->fields = met.fields;
            }
        } else if (word == "cunreadable") {
            in.read(index);
            in.skip();
            context.unreadable.at(index) = in.line();
        } else if (word == "crelies") {
            uint32_t relied = 0;
            in.read(index, relied);
            context.relies.at(index).push_back(relied);
        } else if (word == "cfile") {
            in.skip();  // the space before the path, which may contain spaces
            name = in.line();
            context.files.insert(name);
        } else if (word == "ctag") {
            size_t tag = 0;
            in.read(tag);
            in.skip();  // the space before the tag, which holds one
            name = in.line();
            names.tags.emplace(name, CTag{tags.at(tag)});
        } else if (word == "cmacro") {
            in.read(name);
            _program.c_macros.insert(name);
            record.macros.insert(name);
        } else if (word == "assert_file") {
            in.skip();  // the space before the file, which may contain spaces
            _program.c_assert_file = in.line();
            record.asserts = true;
        } else {
            CName read;
            int kind = 0;
            std::string uses;
            std::string references;
            std::string pastes;
            in.read(type, read.must_use, read.function_like, read.names_type, read.parenthesized, read.params,
                    read.variadic, read.system, kind, read.addressable, read.command_line, read.shape_unknown, uses,
                    references, pastes, read.internal, read.effects, read.order, read.tokens);
            read.type = types.at(type);
            read.kind = static_cast<CKind>(kind);
            read.uses = read_uses_word(uses);
            read.references = read_uses_word(references);
            read.pastes = read_pastes_word(pastes);
            read.constant = read_constant(in);
            in.read(type, name);
            read.enum_type = types.at(type);
            in.read(read.first_line, read.last_line, read.type_place.line, read.type_place.col, read.line, read.col,
                    doc);
            read.doc = read_range_word(doc);
            in.skip();  // the space before the file, which may contain spaces
            read.file = place_file(in);
            read.type_place.file = place_file(in);  // a line of its own, as it may contain spaces too
            read.definition = in.line();       // and one for a macro's definition
            auto &records = word == "typedef"    ? names.typedefs
                            : word == "value"    ? names.values
                            : word == "replaced" ? names.replaced
                                                 : names.macros;
            records.emplace(std::move(name), std::move(read));
        }
    }
}

/**
 * Read the rest of a `fields` line, its member count, and a line per member after it (context_section) into `out`, with
 * each anonymous member's tag by `tag_at`.
 */
void HeaderReader::read_tag_fields(Words &in, std::vector<Field> &out,
                                   const std::function<TagInfo *(const std::string &)> &tag_at,
                                   const std::vector<const SemType *> &types) {
    size_t count = 0;
    in.read(count);
    out.resize(count);

    for (Field &field : out) {
        size_t type = 0;
        std::string anonymous;
        std::string doc;
        in.read(type, field.c_place.line, field.c_place.col, field.c_type_place.line, field.c_type_place.col, anonymous,
                field.bit_field, field.name, doc);
        field.c_place.doc = read_range_word(doc);
        field.anonymous = tag_at(anonymous);  // 0, none, is null
        in.skip();  // the space before the file, which may contain spaces
        field.c_place.file = place_file(in);
        field.c_type_place.file = place_file(in);  // a line of its own, as it may contain spaces too
        field.type = types.at(type);
    }
}

/** Read the rest of a `type` line (write_type) and make its type from `types`, read before it, and its tag field. */
const SemType *HeaderReader::read_type(Words &in, const std::function<TagInfo *(const std::string &)> &tag_at,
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
    in.read(kind, quals, builtin, variadic, tag, base, count);
    std::vector<const SemType *> params(count);

    for (const SemType *&param : params) {
        size_t index = 0;
        in.read(index);
        param = types.at(index);
    }

    std::string length;
    int scalar = 0;
    in.read(lanes, bits, length, scalar);
    std::string spelling;
    spelling = in.line();  // an unknown type's, after a space, which it may contain

    auto sem = static_cast<SemKind>(kind);
    auto builtin_kind = static_cast<BuiltinKind>(builtin);
    bool bit_int = builtin_kind == BuiltinKind::BitInt || builtin_kind == BuiltinKind::UnsignedBitInt;
    const SemType *type = sem == SemKind::Builtin && bit_int
                              ? _types.bit_int(builtin_kind == BuiltinKind::UnsignedBitInt, bits)
                          : sem == SemKind::Builtin  ? _types.builtin(builtin_kind)
                          : sem == SemKind::Pointer  ? _types.pointer_to(types.at(base))
                          : sem == SemKind::Array    ? _types.array_of(types.at(base), integer_literal_value(length), length == "?")
                          : sem == SemKind::Function ? _types.function(types.at(base), std::move(params), variadic != 0)
                          : sem == SemKind::Tag      ? _types.tag_type(*tag_at(tag))
                          : sem == SemKind::Nullptr  ? _types.nullptr_type()
                          : sem == SemKind::Vector   ? _types.vector(types.at(base), static_cast<uint8_t>(lanes))
                          : scalar == 2              ? _types.untold(spelling.substr(1))
                                                     : _types.unknown(spelling.empty() ? "" : spelling.substr(1),
                                                                      scalar != 0);

    return _types.with_quals(type, static_cast<uint8_t>(quals));
}

/**
 * The index of `type` in `ids`, numbered as they are written. On its first use, append to `out` the `type` lines of
 * its parts, then its own: kind, qualifiers, builtin, variadic flag, the field `tag` writes for its tag, base, the
 * number and indexes of its parameters, its lanes, its `_BitInt` width, an array's length, `-` for none or `?` for
 * one Cove cannot tell, whether an unknown type is a scalar, or 2 for one Cove cannot tell, and its spelling or that
 * reason, if any.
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
    std::string tag_field = tag(type->tag);  // first, as it may write a line of its own
    out << "type " << static_cast<int>(type->kind) << ' ' << static_cast<int>(type->quals) << ' '
        << static_cast<int>(type->builtin) << ' ' << static_cast<int>(type->variadic) << ' ' << tag_field << ' '
        << base << ' ' << params.size();

    for (size_t param : params) {
        out << ' ' << param;
    }

    bool untold = type->kind == SemKind::Unknown && type->spelling.empty() && !type->reason.empty();
    const std::string &text = untold ? type->reason : type->spelling;
    out << ' ' << static_cast<int>(type->lanes) << ' ' << type->bits << ' '
        << (type->length ? std::to_string(*type->length) : type->untold_length ? "?" : "-") << ' ' << (untold ? 2 : static_cast<int>(type->scalar))
        << (text.empty() ? "" : " ") << text << '\n';
    size_t index = ids.size();
    ids.emplace(type, index);

    return index;
}

/**
 * Write a section file (cache_path) for each C file this run parsed whose lookups are all known: the digest of the
 * rest, the key, the predefined macros, `looks <count> <found digest>` with a line for each lookup's directory and one
 * for its name, then its section (context_section). A C file read from its section is not written again. Its parts come
 * first, so that a reader finds them, and those already there again, so that pruning finds none much older than it.
 */
void HeaderReader::save_cache() {
    if (_key.empty()) {
        return;
    }

    for (const auto &[digest, text] : _unwritten) {
        write_cache_file(_cache_dir + "/" + digest + std::string(PART_SUFFIX), text);
    }

    std::ostringstream head;
    head << '\n' << _key << '\n';

    // By name, as a run that read them from a section first holds them in another order.
    const auto &predefined = _program.predefined_macros.macros;
    auto names = predefined | std::views::keys;

    for (const std::string &name : std::set<std::string>(names.begin(), names.end())) {
        head << "pmacro " << static_cast<int>(predefined.at(name).function_like) << ' ' << name << '\n';
    }

    for (const auto &[key, context] : _program.c_contexts) {
        const ContextRecord &record = _records.at(&context);

        if (!record.parsed || !record.cached) {
            continue;
        }

        std::ostringstream out;
        out << head.str() << "looks " << record.looks.size() << ' ' << record.found << '\n';

        for (const auto &[dir, name] : record.looks) {
            out << dir << '\n' << name << '\n';
        }

        write_cache_file(cache_path(key, SECTION_SUFFIX), out.str() + context_section(context, record));
    }
}

/**
 * Write `text` after its digest to `path` in the cache directory, which it makes if missing, through a file of this
 * process's own that a rename puts in its place, so that a reader never sees half a file being written; one a full
 * disk cut short takes its place too, and its digest line makes readers skip it. The caches only save time, so a file
 * that cannot be written is skipped without a message.
 */
void HeaderReader::write_cache_file(const std::string &path, const std::string &text) {
    std::string temporary = path + "." + std::to_string(getpid()) + std::string(TEMP_SUFFIX);
    std::error_code ec;
    std::filesystem::create_directories(_cache_dir, ec);
    std::ofstream out(temporary, std::ios::binary);
    out << text_digest(text) << text;
    out.close();
    std::filesystem::rename(temporary, path, ec);  // a file cut short fails its digest line, so no reader takes it
    _wrote = true;

    if (ec) {
        std::filesystem::remove(temporary, ec);
    }
}

/**
 * Remove the oldest written section, part, answers and temporary files of the cache when their sizes sum to more
 * than CACHE_LIMIT, until they sum to at most CACHE_KEEP. Reading a file does not touch it, so the files no run wrote
 * for longest go first. Other processes add and remove files meanwhile, so a file that cannot be read is left out, and
 * an error listing the directory ends the listing.
 */
void HeaderReader::prune_cache() const {
    std::vector<std::tuple<time_t, off_t, std::string>> files;  // by modification time, oldest first once sorted
    std::uintmax_t total = 0;
    std::error_code ec;

    for (std::filesystem::directory_iterator at(_cache_dir, ec), end; !ec && at != end; at.increment(ec)) {
        std::string extension = at->path().extension().string();
        struct stat info{};

        if ((extension == SECTION_SUFFIX || extension == PART_SUFFIX || extension == ANSWERS_SUFFIX ||
             extension == NAMES_SUFFIX || extension == TEMP_SUFFIX) &&
            stat(at->path().c_str(), &info) == 0) {
            files.emplace_back(info.st_mtime, info.st_size, at->path().string());
            total += static_cast<std::uintmax_t>(info.st_size);
        }
    }

    std::uintmax_t keep = total > CACHE_LIMIT ? CACHE_KEEP : total;
    std::ranges::sort(files);

    for (size_t i = 0; i < files.size() && total > keep; ++i) {
        std::filesystem::remove(std::get<2>(files[i]), ec);
        total -= static_cast<std::uintmax_t>(std::get<1>(files[i]));
    }
}

/** `file` as a section writes a place's file: the in-memory file by its bare name, which place_file reads back. */
std::string HeaderReader::place_word(const std::string &file) const {
    return file == _path ? HEADERS_FILE : file;
}

/** Read a line that place_word wrote: the in-memory file's bare name gives this run's. */
std::string HeaderReader::place_file(Words &in) const {
    std::string file = in.line();

    return file == HEADERS_FILE ? _path : file;
}

/**
 * The text of a part, whose digest tells it from any other (seal): the cache's key, a `key` line per tag that its names
 * name, by its key in `tag_keys`, their types, and the names in order. Every line comes before those that use it.
 */
std::string HeaderReader::part_text(const CDeclarations &names,
                                    const std::unordered_map<const TagInfo *, std::string> &tag_keys) const {
    std::ostringstream head;  // the keys and the types that the body adds
    std::ostringstream body;
    std::unordered_map<const SemType *, size_t> type_ids{{nullptr, 0}};
    std::unordered_map<const TagInfo *, size_t> tag_ids{{nullptr, 0}};
    auto tag_number = [&](const TagInfo *tag) {
        auto [id, is_new] = tag_ids.try_emplace(tag, tag_ids.size());
        head << (is_new ? "key " + tag_keys.at(tag) + "\n" : "");

        return std::to_string(id->second);
    };

    for (const auto &[word, records] : {std::pair{"typedef", &names.typedefs}, {"value", &names.values},
                                      {"macro", &names.macros}, {"replaced", &names.replaced}}) {
        std::map<std::string_view, std::reference_wrapper<const CName>> sorted(records->begin(), records->end());

        for (const auto &[name, record] : sorted) {
            const CName &c = record;
            body << word << ' ' << write_type(c.type, head, type_ids, tag_number) << ' ' << c.must_use << ' '
                 << c.function_like << ' ' << c.names_type << ' ' << c.parenthesized << ' '
                 << static_cast<int>(c.params) << ' ' << c.variadic << ' ' << c.system << ' '
                 << static_cast<int>(c.kind) << ' ' << c.addressable << ' ' << c.command_line << ' '
                 << c.shape_unknown << ' ' << uses_word(c.uses) << ' ' << uses_word(c.references) << ' '
                 << pastes_word(c.pastes) << ' ' << c.internal << ' ' << c.effects << ' ' << c.order << ' '
                 << c.tokens << ' ' << constant_text(c.constant) << ' '
                 << write_type(c.enum_type, head, type_ids, tag_number) << ' '
                 << name << ' ' << c.first_line << ' ' << c.last_line << ' ' << c.type_place.line << ' '
                 << c.type_place.col << ' ' << c.line << ' ' << c.col << ' ' << range_word(c.doc) << ' '
                 << place_word(c.file) << '\n'
                 << place_word(c.type_place.file) << '\n' << c.definition << '\n';
        }
    }

    for (const auto &[name, c_tag] : std::map(names.tags.begin(), names.tags.end())) {
        body << "ctag " << tag_number(c_tag.tag) << ' ' << name << '\n';
    }

    return "\n" + _key + "\n" + head.str() + body.str();
}

/**
 * The section of the cache file that holds the C file `context`: its files with their digests, its parts, each with the
 * digest that names its file, the line that first brought it and those that reach it (CReach), its tags in the order
 * its parse met them, the types the rest uses, each defined tag's members, its files, reliance, the macros no part
 * holds, and whether it has a system header's assert. Every type line comes before the lines that use it.
 */
std::string HeaderReader::context_section(const Context &context, const ContextRecord &record) const {
    std::ostringstream head;  // the files and the tags, then the types write_type adds
    std::ostringstream body;
    std::unordered_map<const SemType *, size_t> type_ids{{nullptr, 0}};
    std::unordered_map<const TagInfo *, size_t> tag_ids{{nullptr, 0}};  // each tag's first index
    auto tag_index = [&](const TagInfo *tag) { return std::to_string(tag_ids.at(tag)); };
    head << "files " << record.files.size() << '\n';

    for (const auto &[file, digest] : record.files) {
        head << digest << ' ' << file << '\n';
    }

    head << "parts " << context.parts.size() << '\n';

    for (const CPart &part : context.parts) {
        head << part.digest << ' ' << part.first.line << ' ' << part.reach.size();

        for (const CReach &at : part.reach) {
            head << ' ' << at.line << ' ' << at.hidden;
        }

        head << '\n';
    }

    // An enum's integer type names no tag, so its type lines come before its tag line, which a reader registers.
    for (size_t i = 0; i < record.tags.size(); ++i) {
        const MetTag &met = record.tags[i];
        size_t underlying = write_type(met.underlying, head, type_ids, tag_index);
        tag_ids.emplace(met.tag, i + 1);
        head << "tag " << static_cast<int>(met.kind) << ' ' << static_cast<int>(met.defined) << ' '
             << static_cast<int>(met.own_name) << ' ' << underlying << ' ' << static_cast<int>(met.too_large) << ' '
             << static_cast<int>(met.transparent) << ' ' << static_cast<int>(met.size_zero) << ' '
             << met.place.line << ' ' << met.place.col << ' ' << range_word(met.place.doc) << ' ' << met.usr << '\n'
             << met.name << '\n' << place_word(met.place.file) << '\n';
    }

    // A member's line ends in its file, which may contain spaces, so each member has a line of its own.
    for (size_t i = 0; i < record.tags.size(); ++i) {
        const MetTag &met = record.tags[i];

        if (!met.defined || met.kind == TagKind::Enum) {
            continue;
        }

        body << "fields " << i + 1 << ' ' << met.fields.size() << '\n';

        for (const Field &field : met.fields) {
            const CPlace &to = field.c_type_place;
            body << write_type(field.type, head, type_ids, tag_index) << ' ' << field.c_place.line << ' '
                 << field.c_place.col << ' ' << to.line << ' ' << to.col << ' ' << tag_ids.at(field.anonymous) << ' '
                 << field.bit_field << ' '
                 << field.name << ' ' << range_word(field.c_place.doc) << ' ' << place_word(field.c_place.file)
                 << '\n'
                 << place_word(to.file) << '\n';
        }
    }

    for (const std::string &file : context.files) {
        body << "cfile " << file << '\n';
    }

    for (size_t line = 0; line < context.relies.size(); ++line) {
        for (uint32_t relied : context.relies[line]) {
            body << "crelies " << line << ' ' << relied << '\n';
        }
    }

    for (size_t line = 0; line < context.unreadable.size(); ++line) {
        if (!context.unreadable[line].empty()) {
            body << "cunreadable " << line << ' ' << context.unreadable[line] << '\n';
        }
    }

    for (const std::string &macro : record.macros) {
        body << "cmacro " << macro << '\n';
    }

    if (record.asserts) {
        body << "assert_file " << _program.c_assert_file << '\n';
    }

    return head.str() + body.str();
}

/**
 * The file that defines the macro `assert` in effect after `#include <assert.h>` with this reader's flags, as place_of
 * names it, which, when it is a system header, is the C implementation's (spec 7.4); empty when there is none. The
 * files that parse reads join the files of each cache section whose C file has a system `assert` (parse), so that an
 * edit of them reads that C file again.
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

        const std::set<std::string> files = note_unit(unit);
        _assert_files.assign(files.begin(), files.end());

        clang_disposeTranslationUnit(unit);
    }

    clang_disposeIndex(index);

    return found;
}

/**
 * The parse of a question's C, `source`, for the C file of `key`: that in `kept` again when it was of that C file and
 * `warnings`, else a new one, which takes its place; null when libclang cannot parse it. With `preamble`, the first parse builds a precompiled
 * preamble of its headers, which memory keeps for the next, while the in-memory C file exists on disk (ask). With
 * `warnings`, WARNING_FLAGS take the place of the `-w` the constructor appends last.
 */
CXTranslationUnit HeaderReader::question_unit(QuestionUnit &kept, const std::string &key, const std::string &source,
                                              bool warnings, bool preamble) {
    std::vector<CXUnsavedFile> files = unsaved_c_files({_path.c_str(), source.data(), source.size()});
    auto count = static_cast<unsigned>(files.size());

    std::vector<const char *> args = _args;

    if (warnings) {
        args.pop_back();
        args.insert(args.end(), WARNING_FLAGS.begin(), WARNING_FLAGS.end());
    }

    args.insert(args.end(), ROLE_FLAGS.begin(), ROLE_FLAGS.end());

    if (kept.unit != nullptr && key == kept.key && warnings == kept.warnings &&
        clang_reparseTranslationUnit(kept.unit, count, files.data(), clang_defaultReparseOptions(kept.unit)) == 0) {
        return kept.unit;
    }

    clang_disposeTranslationUnit(kept.unit);  // a reparse that failed leaves a unit only disposal may use
    kept = {.key = key, .warnings = warnings};

    if (_question_index == nullptr) {
        CXIndexOptions in_memory{};
        in_memory.Size = sizeof in_memory;
        in_memory.ExcludeDeclarationsFromPCH = 1;  // a question reads only what follows the preamble (read_answer)
        in_memory.StorePreamblesInMemory = 1;      // no temporary file per preamble
        _question_index = clang_createIndexWithOptions(&in_memory);
    }

    unsigned options = (preamble ? CXTranslationUnit_PrecompiledPreamble | CXTranslationUnit_CreatePreambleOnFirstParse
                                 : CXTranslationUnit_None) |
                       CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_LimitSkipFunctionBodiesToPreamble |
                       CXTranslationUnit_DetailedPreprocessingRecord;  // the macros a question expands (read_answer)

    if (clang_parseTranslationUnit2(_question_index, _path.c_str(), args.data(), static_cast<int>(args.size()),
                                    files.data(), count, options, &kept.unit) != CXError_Success) {
        kept.unit = nullptr;
    }

    return kept.unit;
}

/** What a block of a question holds: its declarations, each with the scopes around it, and its references. */
struct BlockNames {
    std::vector<std::pair<CXCursor, std::vector<CXCursor>>> declared;
    std::vector<CXCursor> references;
    std::vector<CXCursor> around;  // the scopes around the `;` that ends the call, the block first
};

/** The line of `cursor` in the question itself, for a token of an expansion that of the macro's name. */
unsigned written_line(CXCursor cursor) {
    unsigned line = 0;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), nullptr, &line, nullptr, nullptr);

    return line;
}

/** Add to `names` what is under `parent`; `scopes` are the block, inner blocks and loops around it (C23 6.2.1). */
void read_block(CXCursor parent, const std::vector<CXCursor> &scopes, BlockNames &names) {
    std::vector<CXCursor> children;
    clang_visitChildren(parent, visit_child, &children);

    for (CXCursor child : children) {
        CXCursorKind kind = clang_getCursorKind(child);
        bool tag = clang_isCursorDefinition(child) != 0 && is_tag_key(reference_key(child));
        bool scope = kind == CXCursor_CompoundStmt || kind == CXCursor_IfStmt || kind == CXCursor_SwitchStmt ||
                     kind == CXCursor_ForStmt || kind == CXCursor_WhileStmt || kind == CXCursor_DoStmt;
        bool declares = tag || kind == CXCursor_VarDecl || kind == CXCursor_FunctionDecl ||
                        kind == CXCursor_TypedefDecl || kind == CXCursor_EnumConstantDecl;
        auto met = [&](const auto &name) { return clang_equalCursors(name.first, child) != 0; };  // a tag comes twice

        if (declares && std::ranges::none_of(names.declared, met)) {
            names.declared.emplace_back(child, scopes);
        } else if (kind == CXCursor_DeclRefExpr || kind == CXCursor_TypeRef) {
            names.references.push_back(child);
        } else if (kind == CXCursor_NullStmt && written_line(child) > written_line(scopes.front())) {
            names.around = scopes;
        }

        std::vector<CXCursor> inner = scopes;
        inner.insert(inner.end(), scope ? 1 : 0, child);
        read_block(child, inner, names);
    }
}

/**
 * MacroAnswer::Declared::args of `declared`, by `references` in a block of a `__cove_names__`,
 * which starts on line `first`: each argument of the call stands on a line of its own, two lines after the last.
 */
std::string argument_uses(CXCursor declared, std::vector<CXCursor> references, unsigned first) {
    std::string args;
    references.push_back(declared);  // libclang has it reference itself, as `n` in `DEF(n, 1)` does

    for (CXCursor reference : references) {
        CXCursor referenced = clang_getCursorReferenced(reference);
        unsigned line = 0;  // the call's own, `first`, for a token of the macro's
        clang_getSpellingLocation(clang_getCursorLocation(reference), nullptr, &line, nullptr, nullptr);

        if (line > first && reference_key(referenced) == reference_key(declared)) {
            size_t arg = (line - first - 1) / 2;
            args.resize(std::max(args.size(), arg + 1), '-');
            char use = clang_equalCursors(referenced, declared) != 0 ? 'd' : 'o';
            args[arg] = args[arg] == '-' || args[arg] == use ? use : '?';
        }
    }

    return args;
}

/**
 * What a question's parse `unit` references (MacroAnswer::references): the key of each declaration outside the
 * question's own C that its probes `__cove_type__`, `__cove_stmt__` and `__cove_value__` reference, and `macro T` for
 * each macro `T` its own C expands, sorted and each once.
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
        bool own = presumed_file(expansion) == QUESTION_FILE;
        add(own ? std::string(MACRO_KEY) + take(clang_getCursorSpelling(expansion)) : "");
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
 * Read into `answer` what the call in `block` declares (MacroAnswer::declares), typed, and the `__cove_result__` there;
 * in a `__cove_names__`, `untyped`, with how the arguments use each name, beside what its earlier blocks told.
 */
void HeaderReader::read_declares(CXCursor block, bool untyped, MacroAnswer &answer) {
    BlockNames names;
    read_block(block, {block}, names);
    auto next = answer.declares.begin();  // each way to write the call declares its names in one order
    auto loops = std::ranges::count(names.around, CXCursor_ForStmt, clang_getCursorKind) +
                 std::ranges::count(names.around, CXCursor_WhileStmt, clang_getCursorKind);
    answer.heads = std::max(answer.heads, loops > 0                 ? MacroAnswer::Heads::Loop
                                          : names.around.size() > 1 ? MacroAnswer::Heads::Condition
                                                                    : MacroAnswer::Heads::None);

    for (const auto &[cursor, in] : names.declared) {
        CXCursorKind kind = clang_getCursorKind(cursor);
        MacroAnswer::Declared name{.name = reference_key(cursor), .type = _types.unknown()};
        bool body = in.size() <= names.around.size() && clang_equalCursors(names.around[in.size() - 1], in.back()) != 0;
        name.scope = in.size() == 1 ? MacroAnswer::Scope::Block
                     : body         ? MacroAnswer::Scope::Body
                                    : MacroAnswer::Scope::Inner;
        bool typed = !untyped && clang_isInvalidDeclaration(cursor) == 0;

        if (is_tag_key(name.name)) {
            name.type = typed ? convert(clang_getCursorType(cursor)) : name.type;
        } else {
            CDeclarations read;
            _fixed_enum = kind == CXCursor_EnumConstantDecl && enum_is_fixed(clang_getCursorSemanticParent(cursor));
            record(cursor, kind, name.name, read);
            const CName &c = kind == CXCursor_TypedefDecl ? read.typedefs.at(name.name) : read.values.at(name.name);
            name.type = typed ? c.type : name.type;
            name.kind = c.kind;
            name.constant = c.constant;
        }

        if (name.name == "__cove_result__") {
            answer.value = name.type->base;
            continue;
        }

        name.args = untyped ? argument_uses(cursor, names.references, written_line(block)) : "";
        auto known = std::find_if(next, answer.declares.end(), [&](const auto &told) { return told.name == name.name; });
        known = known == answer.declares.end() ? answer.declares.insert(next, name) : known;
        known->args.resize(std::max(known->args.size(), name.args.size()), '-');
        std::ranges::transform(name.args, known->args, known->args.begin(),
                               [](char use, char earlier) { return earlier == '-' ? use : earlier; });
        next = known + 1;
    }
}

/**
 * Read the probes of a question's parse into an answer (MacroAnswer), with libclang's first error in the question, or a
 * fatal error in any file, after which clang reads no more, as in a header the question includes
 * (CReader::name_question), and the first note libclang attaches to that error (MacroAnswer::note), and the roles of
 * the pieces of `roles` when it is not null (read_roles). The warning FALLS_OFF, matched by its fixed text as
 * read_roles matches libclang 20's, sets `falls_off` at any severity and is no error; ENUM_TOO_LARGE, matched alike, is
 * a problem as an error is.
 */
MacroAnswer HeaderReader::read_answer(CXTranslationUnit unit, const RoleProbe *roles) {
    MacroAnswer answer;
    answer.roles = roles != nullptr ? read_roles(unit, QUESTION_FILE, *roles) : std::vector<MacroRole>{};

    for (CXCursor top : children_of(clang_getTranslationUnitCursor(unit), CXCursor_TypedefDecl)) {
        if (take(clang_getCursorSpelling(top)) == "__cove_type__" && clang_isInvalidDeclaration(top) == 0) {
            answer.type = convert(clang_getTypedefDeclUnderlyingType(top));
        }
    }

    std::set<unsigned> error_lines;  // of the question's own C

    for (unsigned i = 0; i < clang_getNumDiagnostics(unit); ++i) {
        CXDiagnostic diagnostic = clang_getDiagnostic(unit, i);
        CXString file;
        unsigned line = 0;
        unsigned column = 0;
        clang_getPresumedLocation(clang_getDiagnosticLocation(diagnostic), &file, &line, &column);

        std::string text = take(clang_getDiagnosticSpelling(diagnostic));
        bool question = take(file) == QUESTION_FILE && text.find("__cove_untold__") == std::string::npos;
        answer.falls_off = answer.falls_off || (question && text == FALLS_OFF);
        CXDiagnosticSeverity severity = clang_getDiagnosticSeverity(diagnostic);
        bool fatal = severity == CXDiagnostic_Fatal;  // clang reads no more, also in a header the question includes

        if ((question || fatal) && ((severity >= CXDiagnostic_Error && text != FALLS_OFF) || text == ENUM_TOO_LARGE)) {
            CXDiagnosticSet notes = clang_getChildDiagnostics(diagnostic);  // clang's notes on the error
            CXDiagnostic note = answer.problem.empty() ? clang_getDiagnosticInSet(notes, 0) : nullptr;  // null for none
            answer.note = note != nullptr ? take(clang_getDiagnosticSpelling(note)) : answer.note;
            clang_disposeDiagnostic(note);
            answer.problem = answer.problem.empty() ? text : answer.problem;

            if (question) {
                error_lines.insert(line);
                answer.errors.push_back({line, column, text});
            }

            std::string tag = std::string(ASSERTION_FAILED) + std::string(EXPANSION_TAG);
            size_t index = 0;
            auto [end, failed] = question && text.starts_with(tag)
                                     ? std::from_chars(text.data() + tag.size(), text.data() + text.size(), index)
                                     : std::from_chars_result{nullptr, std::errc::invalid_argument};

            if (failed == std::errc{} && *end == ' ') {  // `text` ends in a null character
                answer.expansions.resize(std::max(answer.expansions.size(), index + 1));
                answer.expansions[index] = text.substr(static_cast<size_t>(end + 1 - text.data()));
            }
        }

        clang_disposeDiagnostic(diagnostic);
    }

    bool rejected = answer.type != nullptr && error_lines.contains(1);  // the typedef's line in CReader::macro_call
    answer.type = rejected ? _types.untold("libclang rejects a part of the macro type") : answer.type;

    for (CXCursor top : children_of(clang_getTranslationUnitCursor(unit), CXCursor_FunctionDecl)) {
        std::string probe = take(clang_getCursorSpelling(top));

        bool value = probe == "__cove_value__";
        bool names = probe == "__cove_names__";
        bool call = names || probe == "__cove_stmt__";
        std::vector<CXCursor> bodies = value || call ? children_of(top, CXCursor_CompoundStmt)
                                                     : std::vector<CXCursor>{};

        // The call stands in a block of its own, in a `__cove_names__` in one per way to write it, then as a typedef.
        if (auto blocks = call && !bodies.empty() ? children_of(bodies.front(), CXCursor_CompoundStmt) : bodies;
            call && !blocks.empty()) {
            for (size_t i = 0; i == 0 || i + 1 < blocks.size(); i++) {
                read_declares(blocks[i], names, answer);
            }

            BlockNames last;
            read_block(blocks.back(), {blocks.back()}, last);
            bool named = std::ranges::any_of(last.declared, [](const auto &name) {
                return reference_key(name.first) == "__cove_type__" && clang_isInvalidDeclaration(name.first) == 0;
            });
            answer.type = named && answer.type == nullptr ? _types.untold("C alone cannot tell it") : answer.type;
            bodies.clear();
        }

        // Each probe of a constant question has a block of its own.
        std::ranges::copy(value && !bodies.empty() ? children_of(bodies.front(), CXCursor_CompoundStmt)
                                                   : std::vector<CXCursor>{}, std::back_inserter(bodies));

        for (CXCursor body : bodies) {
            for (CXCursor statement : children_of(body, CXCursor_DeclStmt)) {
                std::vector<CXCursor> declared = children_of(statement, CXCursor_VarDecl);

                for (CXCursor decl : declared) {
                    // A value probe's type is that of the expression on its line, so libclang's recovery from an
                    // error there, as `typeof ("x")` from `("x" name)`, is no answer; a declaration's type is written.
                    unsigned line = 0;
                    clang_getPresumedLocation(clang_getCursorLocation(decl), nullptr, &line, nullptr);
                    bool valid = clang_isInvalidDeclaration(decl) == 0 && !error_lines.contains(line);
                    const SemType *type = valid ? convert(clang_getCursorType(decl)) : _types.unknown();

                    std::string name = take(clang_getCursorSpelling(decl));

                    if (valid && name == "__cove_result__") {
                        answer.value = convert(clang_getPointeeType(clang_getCursorType(decl)));
                    } else if (valid && name == "__cove_address__") {
                        answer.addressable = true;
                    } else if (valid && name == "__cove_null__") {
                        answer.null_pointer = true;
                    } else if (valid && name == "__cove_constant__") {
                        CXType array = clang_getCanonicalType(clang_getPointeeType(clang_getCursorType(decl)));
                        answer.constant = array.kind == CXType_ConstantArray;
                    } else if (valid && name == "__cove_fixed__") {
                        answer.fixed = true;
                    } else if (valid && name == "__cove_integer__" && is_integer(type)) {
                        answer.integer = probe_value(decl);
                    } else if (valid && name == "__cove_object__" && declared.size() == 1) {
                        answer.value = type;  // `T x = {1}, y;` declares a second object, so its text is no initializer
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
        std::string name = take(clang_getCursorSpelling(top));
        bool own = take(file) == QUESTION_FILE && !name.starts_with("__cove_") &&
                   clang_isInvalidDeclaration(top) == 0 && !error_lines.contains(line);

        if (name.starts_with(KEPT_MARKER)) {
            size_t marker = std::stoul(name.substr(KEPT_MARKER.size()));
            answer.kept.resize(std::max(answer.kept.size(), marker + 1), '0');
            answer.kept[marker] = '1';
        }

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

    // clang's evaluator drops the effects of `(f(), 5)`, whose value is then not all it means.
    answer.integer = answer.constant == true || answer.effects == false ? answer.integer : std::nullopt;

    return answer;
}

/**
 * Whether the answer to `snippet`, whose Cove tags are `cove_tags`, may depend on the headers of the module that asks:
 * it has a Cove tag, includes a header, or names what a C file of the program declares or defines as a macro, the
 * command line's and predefined ones too, or a built-in that rests on a header's type (typed_by_header). A module's
 * conditionals always may, as a poisoned name or `__COUNTER__` decides them too, and the C compiler never sees them.
 * Every answer may under a flag that brings a file into each C file, as only a module's C file lists the files it
 * read. Any other question is asked once, of a C file without headers.
 */
bool HeaderReader::needs_headers(const std::string &snippet, const std::vector<TagInfo *> &cove_tags) {
    auto brings_file = [](std::string_view arg) {
        arg.remove_prefix(arg.starts_with("--") ? 1 : 0);

        return arg.starts_with("-include") || arg.starts_with("-imacros");
    };
    auto from_header = [&](std::string_view name) {
        return name == "include" || _program.c_identifiers.contains(name) || typed_by_header(name);
    };

    // One text is asked about many times, as each call of a macro asks for its roles.
    auto [needs, is_new] = _needs_headers.try_emplace(text_digest(snippet));

    if (is_new) {
        needs->second = snippet.find(KEPT_MARKER) != std::string::npos || std::ranges::any_of(_args, brings_file) ||
                        std::ranges::any_of(c_identifiers(snippet), from_header);
    }

    return needs->second || !cove_tags.empty();
}

const MacroAnswer &HeaderReader::ask(const Module &module, const std::string &snippet,
                                     const std::vector<TagInfo *> &cove_tags, const RoleProbe *probe, bool warnings,
                                     bool keep) {
    std::string key;
    bool headers = needs_headers(snippet, cove_tags);
    std::vector<CHeaderLine> lines = headers ? context(module, key) : std::vector<CHeaderLine>{};
    const ContextRecord &record = headers ? _records.at(module.c_context) : _headerless;

    // The answer holds while the C file reads the same files (ContextRecord::digest); the key tells C files apart also
    // when the cache is off and every digest is empty.
    std::string digest = text_digest(key + "\n" + record.digest + "\n" + snippet);
    std::string asked = digest;  // two blocks' tags may have one C text
    std::ranges::for_each(cove_tags, [&](auto *tag) { asked += " " + std::to_string(reinterpret_cast<uintptr_t>(tag)); });
    auto [answer, is_new] = _answers.try_emplace(asked);

    if (!is_new) {
        return answer->second;
    }

    std::map<std::string, std::string> &file = answers_of(record.digest);

    if (auto cached = file.find(digest); cached != file.end()) {
        answer->second = decoded(cached->second, cove_tags, record.tags);

        return answer->second;
    }

    // The prelude ends the precompiled preamble, when there is one, which every question of the context reuses.
    std::string source = context_source(lines) + c_prelude() + "\n#line 1 \"" +
                         std::string(QUESTION_FILE) + "\"\n" + snippet;

    // A preamble names the files it read by their absolute paths without `.` parts or repeated `/` (clang 20's
    // ASTWriter), so it is kept only where the C file's parse names each file so; else a question would name others.
    bool preamble = std::ranges::all_of(record.files, [](const auto &read) {
        std::filesystem::path path(read.first);

        return path.is_absolute() && path.lexically_normal().native() == read.first;
    });

    // libclang keeps a preamble only of a main file it finds on disk; one that cannot be made only costs the preamble.
    std::error_code error;
    bool made = false;

    if (preamble && !std::filesystem::exists(_path, error)) {
        std::filesystem::create_directories(directory_of(_path), error);
        made = std::ofstream(_path).is_open();
    }

    CXTranslationUnit unit = question_unit(_questions.at(headers ? 1 : 0), key, source, warnings, preamble);
    _question_tags = cove_tags;
    _untold_lengths = snippet.find(UNTOLD_LAYOUT) != std::string::npos;
    _question_asked = asked;
    MacroAnswer unread;
    unread.problem = UNPARSED_FLAGS;
    answer->second = unit != nullptr ? read_answer(unit, probe) : unread;
    std::string encoded_lines = unit != nullptr && keep ? encoded(answer->second, cove_tags, record.tags) : "";

    if (!encoded_lines.empty()) {
        file[digest] = std::move(encoded_lines);
        _grown_answers.insert(record.digest);
    }

    // An answer kept for the run only reads files no C file's parse lists, which --watch watches all the same
    // (write_watch_list): those its `#include` directives name, as clang_getInclusions leaves out every file included
    // after a precompiled preamble.
    if (unit != nullptr && !keep) {
        for (CXCursor directive : children_of(clang_getTranslationUnitCursor(unit), CXCursor_InclusionDirective)) {
            CXFile included = clang_getIncludedFile(directive);  // null for a file not found

            if (included != nullptr) {
                _program.preprocessed_files.insert(take(clang_getFileName(included)));
            }
        }
    }

    _question_tags.clear();
    _untold_lengths = false;

    if (made) {
        std::filesystem::remove(_path, error);
    }

    return answer->second;
}

/**
 * Note the files that `text`, a module's own directives, tests for among the lookups, under the key `_path`, which no
 * C file's record reads.
 *
 * @returns whether the directives' answer depends on no such file, as far as the text tells (tested_names).
 */
bool HeaderReader::note_own_tests(const std::string &text) {
    std::set<Look> tests;
    bool told = tested_names(text, directory_of(_path), tests);
    bool none = tests.empty();
    _looks[_path].merge(tests);

    if (!told) {
        _unknown_lookups.insert(_path);
    }

    return told && none;
}

/**
 * An answer as save_answers writes it: its types (write_type), their tags by their index in the asking module's C
 * file's section (ContextRecord::tags), `tags`, or as `c<k>` for the `k`th of `cove_tags`, then `result <type> <value>
 * <declares_at_file_scope> <addressable> <null_pointer> <falls_off>`, a `declared <type> <kind> <inner> <constant or ->
 * <args or -> <name>` lines, a `roles` line (role_word), `expansion <index> <text>` lines, an `accesses` and a
 * `kept` line, `-` for none, a `constant <0, 1 or -> <value or -> <fixed>` line, a `references` line (uses_word), a
 * `problem` line, an `error <line> <column> <text>` line per error and a `note` line; "" for one whose types hold
 * another tag, which only this run's parses know.
 */
std::string HeaderReader::encoded(const MacroAnswer &answer, const std::vector<TagInfo *> &cove_tags,
                                  const std::vector<MetTag> &tags) {
    std::ostringstream out;
    std::unordered_map<const SemType *, size_t> ids{{nullptr, 0}};
    bool kept = true;
    auto tag_field = [&](const TagInfo *tag) {
        auto cove = std::ranges::find(cove_tags, tag);
        auto header = std::ranges::find(tags, tag, &MetTag::tag);
        kept = kept && (tag == nullptr || cove != cove_tags.end() || header != tags.end());

        return cove != cove_tags.end() ? "c" + std::to_string(cove - cove_tags.begin())
               : header != tags.end()  ? std::to_string(header - tags.begin() + 1)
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
        << static_cast<int>(answer.falls_off) << ' ' << static_cast<int>(answer.heads) << '\n';

    for (size_t i = 0; i < declared.size(); i++) {
        const MacroAnswer::Declared &name = answer.declares[i];
        out << "declared " << declared[i] << ' ' << static_cast<int>(name.kind) << ' '
            << static_cast<int>(name.scope) << ' ' << constant_text(name.constant) << ' '
            << (name.args.empty() ? "-" : name.args) << ' ' << name.name << '\n';
    }

    out << "roles " << role_word(answer.roles) << '\n';

    for (size_t i = 0; i < answer.expansions.size(); i++) {
        out << "expansion " << i << ' ' << answer.expansions[i] << '\n';
    }

    out << "accesses " << (answer.accesses.empty() ? "-" : answer.accesses) << '\n';
    out << "kept " << (answer.kept.empty() ? "-" : answer.kept) << '\n';
    out << "effects " << (answer.effects ? std::to_string(static_cast<int>(*answer.effects)) : "-") << '\n';
    out << "constant " << constant_text(answer.constant) << ' ' << constant_text(answer.integer) << ' ' << answer.fixed << '\n';
    out << "references " << uses_word(answer.references) << '\n';
    out << "problem " << answer.problem << '\n';

    for (const MacroAnswer::Error &each : answer.errors) {
        out << "error " << each.line << ' ' << each.column << ' ' << each.text << '\n';
    }

    out << "note " << answer.note << '\n';

    return kept ? out.str() : "";
}

/**
 * The answer that `text`, from encoded, holds for a question whose Cove tags are `cove_tags`, asked about a C file
 * whose section's tags are `tags`.
 */
MacroAnswer HeaderReader::decoded(const std::string &text, const std::vector<TagInfo *> &cove_tags,
                                  const std::vector<MetTag> &tags) {
    Words in(text);
    std::vector<const SemType *> types{nullptr};
    MacroAnswer answer;
    auto tag_at = [&](const std::string &field) -> TagInfo * {
        size_t index = std::stoul(field.substr(field.starts_with("c") ? 1 : 0));

        return field.starts_with("c") ? cove_tags.at(index) : index == 0 ? nullptr : tags.at(index - 1).tag;
    };

    for (std::string word; in.read(word);) {
        size_t type = 0;
        size_t value = 0;
        int heads = 0;

        if (word == "type") {
            types.push_back(read_type(in, tag_at, types));
        } else if (word == "result") {
            in.read(type, value, answer.declares_at_file_scope, answer.addressable, answer.null_pointer,
                    answer.falls_off, heads);
            answer.heads = static_cast<MacroAnswer::Heads>(heads);
            answer.type = types.at(type);
            answer.value = types.at(value);
        } else if (word == "declared") {
            MacroAnswer::Declared &name = answer.declares.emplace_back();
            int kind = 0;
            int scope = 0;
            in.read(type, kind, scope);
            name.scope = static_cast<MacroAnswer::Scope>(scope);
            name.type = types.at(type);
            name.kind = static_cast<CKind>(kind);
            name.constant = read_constant(in);
            in.read(name.args);
            in.skip();  // the space before the name
            name.name = in.line();
        } else if (word == "roles") {
            in.read(word);
            answer.roles = read_role_word(word);
        } else if (word == "expansion") {
            size_t index = 0;
            in.read(index);
            in.skip();  // the space before the expansion, which holds spaces
            answer.expansions.resize(std::max(answer.expansions.size(), index + 1));
            answer.expansions[index] = in.line();
        } else if (word == "accesses") {
            in.read(word);
            answer.accesses = word == "-" ? "" : word;
        } else if (word == "kept") {
            in.read(word);
            answer.kept = word == "-" ? "" : word;
        } else if (word == "effects") {
            in.read(word);
            answer.effects = word == "-" ? std::nullopt : std::optional(word == "1");
        } else if (word == "constant") {
            in.read(word);
            answer.constant = word == "-" ? std::nullopt : std::optional(word == "1");
            answer.integer = read_constant(in);
            in.read(answer.fixed);
        } else if (word == "references") {
            in.read(word);
            answer.references = read_uses_word(word);
        } else if (word == "problem") {
            in.skip();  // the space before the problem, which holds spaces
            answer.problem = in.line();
        } else if (word == "error") {
            MacroAnswer::Error &each = answer.errors.emplace_back();
            in.read(each.line, each.column);
            in.skip();  // the space before the text, which holds spaces
            each.text = in.line();
        } else if (word == "note") {
            in.skip();  // the space before the note, which holds spaces
            answer.note = in.line();
        }
    }

    return answer;
}

/**
 * The answers about the C file whose ContextRecord::digest is `digest`, read on first use from its answers file when
 * its first line is the digest of the rest and its second `digest`: per answer, a line `answer <question digest>`,
 * then encoded's lines, with header tags by their index in that C file's section (ContextRecord::tags). An empty
 * digest, of a C file the cache does not keep, reads none.
 */
std::map<std::string, std::string> &HeaderReader::answers_of(const std::string &digest) {
    auto [file, fresh] = _answer_files.try_emplace(digest);
    std::string text;

    if (!fresh || digest.empty() || !read_cache_file(_cache_dir + "/" + digest + std::string(ANSWERS_SUFFIX), text)) {
        return file->second;
    }

    std::istringstream in(text);
    std::string line;

    if (!std::getline(in, line) || line != digest) {
        return file->second;
    }

    for (std::string question; std::getline(in, line);) {
        if (line.starts_with("answer ")) {
            question = line.substr(std::string_view("answer ").size());
        } else {
            file->second[question] += line + "\n";
        }
    }

    return file->second;
}

/**
 * Write each answers file to which this run added an answer (answers_of), with every answer it read and every new one,
 * then prune the cache directory when this run wrote a cache file. Two runs that add to one file at once keep one's
 * new answers, which a later run asks again.
 */
void HeaderReader::save_answers() {
    for (const std::string &digest : _grown_answers) {
        if (digest.empty()) {  // a C file the cache does not keep
            continue;
        }

        std::string text = "\n" + digest + "\n";

        for (const auto &[question, lines] : _answer_files.at(digest)) {
            text += "answer " + question + "\n" + lines;
        }

        write_cache_file(_cache_dir + "/" + digest + std::string(ANSWERS_SUFFIX), text);
    }

    if (_wrote) {
        prune_cache();
    }
}

/** Whether `c` is a macro that expands to its own name, `limit limit`, `twice(x) twice(x)`, which C then leaves. */
bool names_itself(const CName *c) {
    std::string_view text = c != nullptr && c->kind == CKind::Macro ? std::string_view(c->definition) : "";
    size_t half = text.size() / 2;

    return text.size() % 2 == 1 && text[half] == ' ' && text.substr(0, half) == text.substr(half + 1);
}

} // namespace

void CHolder::take(const CDeclarations &names, const std::string &key) {
    auto over = [&](const CName *&kind, const std::unordered_map<std::string, CName> &records) {
        auto found = records.find(key);
        bool later = found != records.end() && (kind == nullptr || kind->order < found->second.order);
        kind = later ? &found->second : kind;
    };
    over(type, names.typedefs);
    over(value, names.values);
    over(macro, names.macros);
    over(replaced, names.replaced);
    auto declared = names.tags.find(key);
    tag = declared != names.tags.end() ? &declared->second : tag;
    replaced = macro != nullptr ? nullptr : replaced;
}

void Context::index(size_t begin) {
    for (const CPart &part : parts | std::views::drop(begin)) {
        part.names->each_key([&](std::string_view key) {
            by_key.emplace_back(std::hash<std::string_view>{}(key), &part - parts.data());
        });
    }

    std::ranges::sort(by_key);  // a key of two kinds, as a typedef and a macro, comes twice
    by_key.erase(std::unique(by_key.begin(), by_key.end()), by_key.end());
}

std::vector<CHolder> Context::holders(const std::string &key) const {
    std::vector<CHolder> held;
    auto hash = static_cast<uint32_t>(std::hash<std::string>{}(key));

    for (const auto &[_, index] : std::ranges::equal_range(by_key, hash, {}, [](auto &each) { return each.first; })) {
        const CPart &part = parts[index];

        for (const CReach &at : part.names->has(key) ? part.reach_of(key) : std::span<const CReach>()) {
            auto holder = std::ranges::lower_bound(held, at, {}, &CHolder::at);

            if (holder == held.end() || holder->at != at) {
                holder = held.insert(holder, CHolder{at});
            }

            holder->take(*part.names, key);
        }
    }

    return held;
}

namespace {

/** c_meaning but for `CFound::seen`: what `module`'s C file alone tells, so it asks no other module. */
CMeaning &c_reading(const Module &module, const std::string &key) {
    auto [kept, is_new] = module.c_meanings.try_emplace(key);
    CMeaning &meaning = kept->second;

    if (!is_new) {
        return meaning;
    }

    struct Holder {
        CHolder has;
        CFound at;  // without the name
        int rank;   // the lowest wins, the first of equal ones
    };

    const size_t headers = module.c_file_lines.size();
    std::vector<Holder> holders;  // the lines that have the key
    auto add = [&](const CHolder &has) {
        const CHeaderLine *line = has.at.line < headers ? &module.c_file_lines[has.at.line] : nullptr;
        bool own = line != nullptr && own_import(module, *line) != nullptr;
        bool given = line == nullptr || (own && !has.at.hidden) ||
                     std::ranges::any_of(module.imports.imports, [&](const Import &i) { return gives(i, key, line); });
        int rank = line == nullptr ? 5 : given ? (own ? 0 : 1) : own ? 2 : has.at.hidden ? 4 : 3;
        holders.push_back({has, {nullptr, line, has.at.hidden, line == nullptr || rank == 0, given}, rank});

        if (given && has.replaced != nullptr && (line != nullptr || meaning.replaced == nullptr)) {
            meaning.replaced = has.replaced;
        }
    };

    // The command line comes before the headers, so a header's definition of a macro is the one C reads.
    std::ranges::for_each(module.c_context->holders(key), add);
    bool by_flag = std::ranges::count(holders, headers + COMMAND_LINE, [](auto &at) { return at.has.at.line; }) != 0;
    meaning.in_file = !holders.empty();
    meaning.visible = std::ranges::any_of(module.imports.imports, [&](const Import &i) { return gives(i, key); }) ||
                      (by_flag && !is_reserved_c_name(key)) || owns(module, key);

    // A listed `__` name, or one that a header passed on does not have in this C file: Cove says nothing.
    meaning.untold = meaning.visible && std::ranges::none_of(holders, [](const Holder &each) { return each.at.given; });
    CHolder predefined{{static_cast<uint32_t>(headers + EXTRA_ENTRIES)}};
    predefined.take(*module.c_context->predefined, key);
    add(predefined);  // none of its kinds where no macro is predefined under the key
    std::ranges::stable_sort(holders, {}, &Holder::rank);

    for (Holder &holder : holders) {
        auto take = [&](CFound &kind, const auto *found) {
            if (found != nullptr && kind.name == nullptr && meaning.tag_info == nullptr) {
                kind = holder.at;

                if constexpr (std::is_same_v<decltype(found), const CTag *>) {
                    meaning.tag_info = found->tag;
                } else {
                    kind.name = found;
                }
            }
        };

        take(meaning.macro, holder.has.macro);
        take(meaning.type, holder.has.type);
        take(meaning.value, holder.has.value);
        take(meaning.tag, holder.has.tag);
    }

    return meaning;
}

/** What `module`'s C reads at a use of `key` (CMeaning::used), past a macro that expands to its own name, or null. */
const CName *read_under(const Module &module, const std::string &key, bool as_type, bool called) {
    const CMeaning &c = c_reading(module, key);

    return names_itself(c.used(as_type, called)) ? (as_type ? c.type : c.value).name : c.used(as_type, called);
}

/** Whether two records surely read the same: none, one constant or type, by whatever tokens, or one declaration. */
bool same_reading(const CName *a, const CName *b) {
    bool told = a != nullptr && b != nullptr && ((a->constant && b->constant) || (a->is_type() && b->is_type()) ||
                                                 (a->kind == b->kind && a->kind != CKind::Macro));

    return told ? a->constant == b->constant && (describe_type(a->type) == describe_type(b->type) ||
                                                 compatible(a->type, b->type) != Compatibility::No)
                : a == b;
}

/** The macro `name` with its expansion in `module`'s C file, as clang makes it, as its definition: `F(_0) (_0 + 8)`. */
std::string expanded(const Module &module, const std::string &name, const CName &macro) {
    std::string call = name + (macro.function_like ? "(" : "");

    for (int i = 0; i < macro.params + (macro.variadic ? 1 : 0); i++) {
        call += (i > 0 ? ", _" : "_") + std::to_string(i);
    }

    call += macro.function_like ? ")" : "";
    std::string question = std::string(EXPANSION_MACROS) + "#define __COUNTER__ 0\n#define __LINE__ __LINE__\n" +
                           "_Static_assert(0, \"" + std::string(EXPANSION_TAG) + "0 \" __cove_x(" + call + "));\n";
    CReader *reader = module.c_context->program->c_reader;  // null for the modules --names lists, once they are read
    auto made = reader != nullptr ? reader->ask(module, question, {}).expansions : std::vector<std::string>{};

    return made.empty() ? macro.definition : call + " " + made[0];
}

/**
 * What `module`'s C reads otherwise under `key`, `read`, than `other`'s, `there`; none for the same. Where a name that
 * a macro reaches differs, clang's expansion in each C file decides, then the declarations it names.
 */
const std::optional<PassedOther> &difference(const Module &module, const CName *read, const Module &other,
                                             const CName *there, const std::string &key) {
    auto [kept, is_new] = module.c_differing.try_emplace({&other, read, there});
    std::optional<PassedOther> &answer = kept->second;

    if (!is_new || same_reading(read, there)) {
        return answer;
    }

    answer = {&other, there != nullptr ? std::optional(*there) : std::nullopt, read != nullptr ? *read : CName{}, key};

    if (read == nullptr || there == nullptr || read->kind != CKind::Macro || there->kind != CKind::Macro) {
        return answer;
    }

    auto record = [](const Module &reader, const std::string &name, bool macros) {
        const CMeaning &c = c_reading(reader, name);

        return macros && c.macro.name != nullptr ? c.macro.name : (c.value.name != nullptr ? c.value : c.type).name;
    };
    const std::set<std::string> names = names_through(module, key);
    bool constants = read->constant && there->constant && !names.contains("__LINE__");  // two that differ
    // Whether the name's declarations differ, or with `macros`, what C expands, a macro that one C file lacks too.
    auto differs = [&](const std::string &name, bool macros) {
        const CName *a = record(module, name, macros);
        const CName *b = record(other, name, macros);

        return a != nullptr && b != nullptr ? !(macros ? same_definition(a, b) : same_reading(a, b))
                                            : a != b && macros && (a != nullptr ? a : b)->kind == CKind::Macro;
    };
    bool may_differ = std::ranges::any_of(names, [&](const std::string &name) {
        const CName *macro = c_reading(module, name).macro.name;

        return differs(name, false) || differs(name, true) ||
               (macro != nullptr && name != key && pastes_arguments(*macro));  // of an argument names_through lacks
    });

    if (!constants && !may_differ) {
        return answer = std::nullopt;
    }

    answer->read.definition = expanded(module, key, *read);
    const std::string_view text = answer->name->definition = expanded(other, key, *there);
    bool same = c_tokens(text) == c_tokens(answer->read.definition);
    bool told = read->names_type || read->type->kind != SemKind::Unknown;  // its probe holds, so `references` does too

    for (std::string_view word : c_identifiers(text.substr(std::min(text.find(' '), text.size())))) {  // past `key`
        const std::string name(word);

        if (same && differs(name, false) && (!told || std::ranges::count(read->references, name) != 0)) {
            return answer = {&other, *record(other, name, false), *record(module, name, false), name, !told};
        }

        if (!constants && c_reading(module, name).macro.name != nullptr && record(other, name, true) == nullptr) {
            return answer = std::nullopt;  // `other`'s C lacks the macro, so its use does not compile there
        }
    }

    return same && !constants ? answer = std::nullopt : answer;
}

/** Whether `module` sees the record of `kind` its C reads: it has it, or an import passes that very record on. */
bool sees(const Module &module, const std::string &key, CFound CMeaning::*kind, std::vector<const Module *> &visited) {
    const CMeaning &here = c_reading(module, key);
    visited.push_back(&module);

    return (here.*kind).own || std::ranges::any_of(module.imports.imports, [&](const Import &import) {
        if (!gives(import, key) || std::ranges::count(visited, import.target) != 0) {
            return false;
        }

        const CMeaning &there = c_reading(*import.target, key);
        const auto &differs = difference(module, (here.*kind).name, *import.target, (there.*kind).name, key);
        bool replaced = kind != &CMeaning::macro && there.expands(false) != nullptr && !names_itself(there.macro.name);

        return !replaced && (!differs || differs->untold) &&
               (there.tag_info != nullptr) == (here.tag_info != nullptr) && sees(*import.target, key, kind, visited);
    });
}

} // namespace

const CMeaning &c_meaning(const Module &module, const std::string &key) {
    CMeaning &meaning = c_reading(module, key);

    if (std::exchange(meaning.settled, true)) {
        return meaning;
    }

    for (CFound CMeaning::*kind : {&CMeaning::macro, &CMeaning::type, &CMeaning::value, &CMeaning::tag}) {
        std::vector<const Module *> visited;
        CFound &found = meaning.*kind;
        found.seen = found.own || (found.line != nullptr && (meaning.untold || sees(module, key, kind, visited)));
    }

    // C leaves a macro that expands to its own name to the declaration.
    bool itself = names_itself(meaning.macro.name) && meaning.replaced == nullptr;
    meaning.macro.seen = meaning.macro.seen || (itself && (meaning.type.seen || meaning.value.seen));

    return meaning;
}

std::optional<PassedOther> passed_other(const Module &module, const NamePath &path, bool as_type, bool called) {
    const std::string &key = path.segments.back().name;
    const Import *through = path.is_qualified() ? path.import->imports.front() : nullptr;
    const CFound &found = c_meaning(module, key).reads(as_type, called);
    const CName *read = read_under(module, key, as_type, called);
    bool judged = read != nullptr && !is_reserved_c_name(key) && (found.given || found.seen);

    for (const Import &import : module.imports.imports) {
        if (judged && (through != nullptr ? &import == through : !found.own && gives(import, key))) {
            const CName *there = read_under(*import.target, key, as_type, called);
            const auto &differs = difference(module, read, *import.target, there, key);

            if (differs && (there != nullptr || through != nullptr)) {
                return differs;
            }
        }
    }

    return std::nullopt;
}

const CName *CMeaning::replaced_name(bool as_type, bool called) const {
    const CFound &read = reads(as_type, called);

    if (read.name == nullptr || read.seen) {
        return nullptr;
    }

    if (replaced != nullptr && (called || !replaced->function_like)) {
        return replaced;
    }

    const CFound &wanted = as_type ? type : value;
    const CFound &other = as_type ? value : type;

    return wanted.given || wanted.seen ? wanted.name : other.given || other.seen ? other.name : nullptr;
}

bool gives(const Import &import, const std::string &key, const CHeaderLine *line) {
    return import.target != nullptr && import.target->c_exposed.contains(key) &&
           (line == nullptr || is_reserved_c_name(key) ||
            import.target->c_exposed.at(key).contains(line->import->header));
}

bool owns(const Module &module, const std::string &key) {
    auto brings = [&](const CHolder &holder) {
        return holder.at.line < module.c_file_lines.size() && !holder.at.hidden &&
               own_import(module, module.c_file_lines[holder.at.line]) != nullptr;
    };

    auto lists = [&](const Import &import) {
        return import.kind == ImportKind::CHeader && std::ranges::count(import.names, key, &ImportedName::name) > 0;
    };

    return is_reserved_c_name(key) ? std::ranges::any_of(module.imports.imports, lists)
                                   : std::ranges::any_of(module.c_context->holders(key), brings);
}

std::vector<std::string_view> c_keys(const Module &module, bool own) {
    std::vector<std::string_view> keys;
    auto add = [&](std::string_view key, const Import & /*own*/ = {}) { keys.push_back(key); };
    each_own_key(module, add);

    for (const Import &import : module.imports.imports) {
        if (!own && import.target != nullptr) {
            std::ranges::copy(import.target->c_exposed | std::views::keys, std::back_inserter(keys));
        }
    }

    if (!own) {
        each_line_key(*module.c_context, module.c_file_lines.size() + COMMAND_LINE, add);
    }

    return keys;
}

TagInfo *c_tag_in(const Module &module, TagKind kind, const std::string &name) {
    return c_meaning(module, c_tag_key(kind, name)).tag_info;
}

std::string expansion_leaf(size_t i) {
    return std::string(LEAF_START) + std::to_string(i) + LEAF_END;
}

std::string spelled_leaves(std::string_view text, const std::vector<std::string> &names, size_t kept,
                           std::string_view alias) {
    std::string out;
    size_t done = 0;

    for (size_t at = text.find(LEAF_START); at != text.npos; at = text.find(LEAF_START, done)) {
        size_t i = std::stoul(std::string(text.substr(at + LEAF_START.size())));  // up to LEAF_END
        out += text.substr(done, at - done);
        out += i == kept ? std::string(alias) + std::to_string(i) + "__" : names[i];
        done = text.find(LEAF_END, at + LEAF_START.size()) + 1;
    }

    return out + std::string(text.substr(done));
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

/**
 * The MacroUse set of the copies of `name` in `marked`, the expansion of a macro call with one token `name` replaced by
 * `alias`, a function-like macro whose call expands to `called` and the call of `name`, so a copy C does not call stays
 * `alias` (spec 2.4); `real` holds neither name, so each one `marked` holds is the question's. Bare for an `alias`,
 * Called for a `called`, none for a copy `##` pastes into another name. Untold where libclang gives no expansion and
 * where the alias changed the expansion, which then is not `real` once the `called` go and `alias` spells `name`.
 * Where `name` and `(` follow a `called`, C calls the name, Bare, but whether as a call it leaves as it is inside the
 * macro's own expansion or as one the macro's expansion starts with is Untold.
 */
uint8_t copy_uses(std::string_view real, const std::string &marked, std::string_view alias, std::string_view called,
                  std::string_view name) {
    auto plain = [](std::string text, std::string_view from, std::string_view to) {
        for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
            text.replace(at, from.size(), to);
        }

        std::erase(text, ' ');

        return text;
    };

    std::string flat = plain(marked, " ", "");

    if (real.empty() || marked.empty() ||
        plain(plain(flat, called, ""), alias, name) != plain(std::string(real), " ", "")) {
        return Untold;
    }

    std::vector<std::string_view> names = c_identifiers(marked);
    uint8_t uses = std::ranges::find(names, alias) != names.end() ? Bare : 0;

    for (size_t at = flat.find(called); at != std::string::npos; at = flat.find(called, at + 1)) {
        bool kept = flat.compare(at + called.size(), name.size() + 1, std::string(name) + "(") == 0;
        uses |= kept ? Bare | Untold : Called;
    }

    return uses;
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

void close_names(const Module &module, std::set<std::string> &names) {
    const Context *context = module.c_context;
    std::vector<std::string> pending(names.begin(), names.end());

    while (!pending.empty()) {
        std::string name = std::move(pending.back());
        pending.pop_back();

        // Every definition of the name the module's C file has, the hidden ones' included.
        for (const auto &found : context->holders(name)) {
            std::vector<std::string> reached = found.macro != nullptr ? found.macro->uses : std::vector<std::string>{};

            if (found.macro != nullptr && !pastes_arguments(*found.macro)) {
                std::ranges::copy(pasted_names(*found.macro, {}), std::back_inserter(reached));
            }

            for (const std::string &use : reached) {
                if (names.insert(use).second) {
                    pending.push_back(use);
                }
            }
        }
    }
}

std::set<std::string> names_through(const Module &module, const std::string &name) {
    std::set<std::string> names = {name};
    close_names(module, names);

    return names;
}

void close_written_names(Program &program) {
    for (const auto &module : program.modules) {
        close_names(*module, module->written_names);
    }
}

bool is_reserved_c_name(std::string_view key) {
    return key.substr(key.find(' ') + 1).starts_with("__");  // `struct __x` holds one space, a plain name none
}

namespace {

/**
 * The build ID of the running executable, a hash of all it holds that the linker writes in a note (`--build-id`), as
 * its bytes; empty without one. It is in memory already; a digest of a sanitized cove's 75 MB takes half a second.
 */
std::string build_id() {
    std::string id;
    auto read_notes = [](dl_phdr_info *info, size_t, void *result) {
        for (const ElfW(Phdr) &segment : std::span(info->dlpi_phdr, info->dlpi_phnum)) {
            const char *at = reinterpret_cast<const char *>(info->dlpi_addr + segment.p_vaddr);
            const char *end = segment.p_type == PT_NOTE ? at + segment.p_memsz : at;

            while (at < end) {
                const auto *note = reinterpret_cast<const ElfW(Nhdr) *>(at);
                const char *name = at + sizeof *note;
                const char *value = name + ((note->n_namesz + 3) & ~3U);  // padded to 4 bytes, as the value is

                if (note->n_type == NT_GNU_BUILD_ID && std::string_view(name, note->n_namesz) == GNU_NOTE) {
                    static_cast<std::string *>(result)->assign(value, note->n_descsz);
                }

                at = value + ((note->n_descsz + 3) & ~3U);
            }
        }

        return 1;  // the first object is the executable, the others its libraries
    };
    dl_iterate_phdr(read_notes, &id);

    return id;
}

} // namespace

std::string reader_identity() {
    std::string id = build_id();
    std::string exe = id.empty() ? files_digest({SELF_EXE}) : text_digest(id);

    return exe.empty() ? "" : take(clang_getClangVersion()) + "\n" + exe;
}

namespace {

/** Parse the C `text` with `cflags` and give `read` the unit; not called for flags libclang rejects. */
void parse_for_target(const std::vector<std::string> &cflags, const std::string &text,
                      const std::function<void(CXTranslationUnit)> &read) {
    std::vector<const char *> args;
    std::ranges::transform(cflags, std::back_inserter(args), [](const std::string &flag) { return flag.c_str(); });
    CXUnsavedFile file{TARGET_FILE, text.data(), text.size()};
    CXIndex index = clang_createIndex(0, 0);
    CXTranslationUnit unit = nullptr;

    if (clang_parseTranslationUnit2(index, TARGET_FILE, args.data(), static_cast<int>(args.size()), &file, 1, 0,
                                    &unit) == CXError_Success) {
        read(unit);
        clang_disposeTranslationUnit(unit);
    }

    clang_disposeIndex(index);
}

/** The number types, in BuiltinKind's order; the last ones are the floating types. */
constexpr size_t FIRST_NUMBER = static_cast<size_t>(BuiltinKind::Bool);
constexpr size_t NUMBERS = static_cast<size_t>(BuiltinKind::LongDouble) - FIRST_NUMBER + 1;
constexpr std::array<const char *, 3> FLOATING_PREFIXES = {"FLT", "DBL", "LDBL"};  // of clang's macros for them

/** The C number_limits parses: a variable of each number type, then a string of each floating type's limits. */
std::string number_probes() {
    std::string text = "#define bool _Bool\ntypedef __int128 int128_t;\ntypedef unsigned __int128 uint128_t;\n"
                       "#define __cove_written(x) #x\n#define __cove_text(x) __cove_written(x)\n";
    std::string prefix(PROBE_PREFIX);

    for (size_t i = 0; i < NUMBERS; i++) {
        std::string type(builtin_spelling(static_cast<BuiltinKind>(FIRST_NUMBER + i), Spelling::C));
        text += "extern " + type + " " + prefix + std::to_string(i) + ";\n";
    }

    for (const std::string floating : FLOATING_PREFIXES) {
        text += "const char *const " + prefix + floating + " = \", largest value \" __cove_text(__" + floating +
                "_MAX__) \", smallest normal value \" __cove_text(__" + floating + "_MIN__) \", \" __cove_text(__" +
                floating + "_DIG__) \" reliable decimal digits\";\n";
    }

    return text;
}

/** `value` in decimal with a `,` between groups of three digits. */
std::string grouped_digits(WideMagnitude value) {
    constexpr int GROUP = 1000;  // three digits
    std::string last = std::to_string(static_cast<int>(value % GROUP));

    return value < GROUP ? last : grouped_digits(value / GROUP) + "," + std::string(3 - last.size(), '0') + last;
}

/** The limits of the integer type `type` of `bytes` bytes, `, 0 to 255`: two's complement, as C23 requires. */
std::string integer_limits(CXType type, long long bytes) {
    constexpr int WIDE_BITS = 128;  // of WideMagnitude, the widest number type
    bool is_unsigned = is_unsigned_kind(type.kind);
    int value_bits = type.kind == CXType_Bool ? 1 : static_cast<int>(bytes) * CHAR_BIT - (is_unsigned ? 0 : 1);
    WideMagnitude max = ~WideMagnitude{0} >> (WIDE_BITS - value_bits);

    return ", " + (is_unsigned ? "0" : "-" + grouped_digits(max + 1)) + " to " + grouped_digits(max);
}

/** The limits that a string of number_probes holds; "" where libclang does not evaluate it. */
std::string floating_limits(CXCursor probe) {
    CXEvalResult result = clang_Cursor_Evaluate(probe);
    bool text = result != nullptr && clang_EvalResult_getKind(result) == CXEval_StrLiteral;
    std::string value = text ? clang_EvalResult_getAsStr(result) : "";

    if (result != nullptr) {
        clang_EvalResult_dispose(result);
    }

    // The suffixes of the constants of `float` and `long double`; the text around them has no capitals.
    std::erase_if(value, [](char c) { return c == 'F' || c == 'L'; });

    return value;
}

} // namespace

std::vector<std::pair<BuiltinKind, std::string>> number_limits(const std::vector<std::string> &cflags) {
    constexpr size_t FLOATING = FLOATING_PREFIXES.size();
    std::vector<std::pair<BuiltinKind, std::string>> limits;

    parse_for_target(cflags, number_probes(), [&limits](CXTranslationUnit unit) {
        std::vector<CXCursor> probes;
        clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_probe, &probes);

        for (size_t i = 0; probes.size() == NUMBERS + FLOATING && i < NUMBERS; i++) {
            CXType type = clang_getCanonicalType(clang_getCursorType(probes[i]));
            long long bytes = clang_isInvalidDeclaration(probes[i]) == 0 ? clang_Type_getSizeOf(type) : 0;
            std::string range = i >= NUMBERS - FLOATING ? floating_limits(probes[i + FLOATING])
                                : bytes > 0             ? integer_limits(type, bytes)
                                                        : "";

            if (bytes > 0 && !range.empty()) {
                limits.emplace_back(static_cast<BuiltinKind>(FIRST_NUMBER + i),
                                    std::to_string(bytes) + (bytes == 1 ? " byte" : " bytes") + range);
            }
        }
    });

    return limits;
}

std::string c_target(const std::vector<std::string> &cflags, std::string &problem) {
    std::string triple;

    parse_for_target(cflags, "", [&triple](CXTranslationUnit unit) {
        CXTargetInfo target = clang_getTranslationUnitTargetInfo(unit);
        triple = take(clang_TargetInfo_getTriple(target));
        clang_TargetInfo_dispose(target);
    });

    problem = triple.empty() ? UNPARSED_FLAGS : "";

    return triple;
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
                                const std::vector<TagInfo *> &cove_tags, const RoleProbe *probe, bool warnings) {
    return _state->reader.ask(module, snippet, cove_tags, probe, warnings);
}

const std::vector<MacroRole> &CReader::macro_roles(const Module &module, const RoleProbe &probe) {
    return ask(module, marker_structs(probe.shape.size()) + role_probes(probe), {}, &probe).roles;
}

std::vector<uint8_t> CReader::macro_uses(const Module &module, uint32_t line, const std::string &call,
                                         const std::vector<std::string> &names) {
    std::string at = "#line " + std::to_string(line) + "\n";
    std::vector<std::string> expansions;
    // The question's names start with the first of `__cove_`, `__cove__`, … that the call's expansion with every name
    // spelled does not hold, as in a string of the call or of a macro, so that each one an expansion holds is the
    // question's; a call whose expansion holds `__cove_`, as Cove's own names, is asked once more.
    std::string fresh = "__cove";

    while (expansions.empty() || expansions[0].find(fresh) != std::string::npos) {
        fresh += '_';
        std::string question(EXPANSION_MACROS);

        for (size_t i = 0; i < names.size(); i++) {
            question += "#define " + fresh + "name_" + std::to_string(i) + "__(...) " + fresh + "called__ " + names[i];
            question += "(__VA_ARGS__)\n";
        }

        // The call as printed, then once per name with only its alias kept (`i - 1` is SIZE_MAX for the first).
        for (size_t i = 0; i <= names.size(); i++) {
            question += at + "_Static_assert(0, \"" + std::string(EXPANSION_TAG) + std::to_string(i);
            question += " \" __cove_x((" + spelled_leaves(call, names, i - 1, fresh + "name_") + ")));\n";
        }

        expansions = ask(module, question, {}).expansions;
        expansions.resize(names.size() + 1);
    }

    std::vector<uint8_t> uses;

    for (size_t i = 0; i < names.size(); i++) {
        std::string alias = fresh + "name_" + std::to_string(i) + "__";
        uses.push_back(copy_uses(expansions[0], expansions[i + 1], alias, fresh + "called__", names[i]));
    }

    return uses;
}

const MacroAnswer &CReader::name_question(const Module &module, const std::string &name, const std::string &header) {
    std::string unnamed = "!defined(" + name + ")";
    std::string include = header.empty() ? "" : "#include \"" + header + "\"\n";
    std::string question = include + "#if " + unnamed + " && __is_identifier(" + name + ")\n" +
                           "void __cove_name__(void) { __typeof__(" + name + ") *__cove_use__; }\n" + "#elif " +
                           unnamed + " && __has_builtin(" + name + ")\n#error " + BUILTIN_NOT_CALLED + "\n#endif\n";

    return _state->reader.ask(module, question, {}, nullptr, false, header.empty());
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

namespace {

/** Whether `token` is a preprocessor line that libclang decides: a conditional or an `#error` (spec 2.4). */
bool is_decided(const Token &token) {
    return token.kind == TokenKind::Directive &&
           (is_conditional_directive(token.text) || directive_name(token.text) == "error");
}

/**
 * The question which lines `module`'s conditionals keep: each of its decided directives, at its column, then a marker,
 * the declaration of KEPT_MARKER with the directive's index in Module::directive_lines, which exists where the lines
 * after the directive are kept. A `#pragma`, which only a function body takes, and a `#warning` decide nothing and are
 * left out.
 *
 * @param placed - put each directive on its own line of the file, so that errors have their places and `__LINE__` its
 * value, by empty lines, as a `#line` among skipped lines does nothing. A directive on the line after another leaves
 * no line for a marker, nor any between them to keep.
 */
std::string conditionals_question(const Module &module, bool placed) {
    std::string text;
    std::string marker;  // of the directive before
    uint32_t line = 1;   // where the text goes on, if placed
    size_t index = 0;

    for (const Token &token : module.tokens) {
        if (is_decided(token)) {
            if (!placed || line < token.loc.line) {
                text += marker;
                line += marker.empty() ? 0 : 1;
            }

            text.append(placed ? token.loc.line - line : 0, '\n');
            text += std::string(token.loc.col - 1, ' ') + std::string(token.text) + "\n";
            line = module.directive_lines[index].second + 1;
            marker = "extern int " + std::string(KEPT_MARKER) + std::to_string(index) + "__;\n";
        }

        index += token.kind == TokenKind::Directive ? 1 : 0;
    }

    return text + marker;
}

} // namespace

bool CReader::decide_lines(Module &module) {
    auto first = std::ranges::find_if(module.tokens, is_decided);

    if (first == module.tokens.end()) {
        return true;
    }

    HeaderReader &reader = _state->reader;
    std::string plain = conditionals_question(module, false);
    bool keep = reader.note_own_tests(plain);
    bool reads_line = std::ranges::any_of(c_identifiers(plain), [&](std::string_view name) {
        return names_through(module, std::string(name)).contains("__LINE__");
    });
    const MacroAnswer *answer = reads_line ? nullptr : &reader.ask(module, plain, {}, nullptr, false, keep);

    if (answer == nullptr || !answer->problem.empty()) {
        answer = &reader.ask(module, conditionals_question(module, true), {}, nullptr, false, false);
    }

    if (!answer->problem.empty()) {
        int errors_before = error_count();

        for (const MacroAnswer::Error &each : answer->errors) {
            error(module.file->path, each.line, each.column, each.text);
        }

        if (answer->errors.empty()) {
            error(first->loc, "Cove needs libclang to tell which lines '#if' keeps, and libclang reports: " +
                                  answer->problem + " (spec 2.4)");
        }

        stop_since(errors_before);

        return false;
    }

    std::vector<bool> kept;

    for (const Token &token : module.tokens) {
        if (is_decided(token)) {
            kept.push_back(kept.size() < answer->kept.size() && answer->kept[kept.size()] == '1');
        } else if (token.kind == TokenKind::Directive) {
            kept.push_back(kept.empty() || kept.back());  // the lines after a `#pragma` are as those before it
        }
    }

    drop_skipped_lines(module, kept);

    return true;
}

std::string CReader::lookups() const {
    return _state->reader.lookups();
}

std::set<std::string> CReader::unknown_lookup_dirs() const {
    return _state->reader.unknown_lookup_dirs();
}

std::string CReader::found(const std::string &lookups) {
    return _state->reader.found(lookups);
}

bool CReader::read_kept(const std::string &key, std::string &text) const {
    return _state->reader.read_kept(key, text);
}

void CReader::keep(const std::string &key, const std::string &text) {
    _state->reader.keep(key, text);
}

void CReader::save() {
    _state->reader.save_answers();
}

bool CReader::read() {
    Program &program = _program;
    HeaderReader &reader = _state->reader;

    for (const auto &module : program.modules) {
        if (!reader.read_exports(*module)) {
            return false;
        }
    }

    // Every macro of every module's C file (mock_refusal, the checker's member rule), and every
    // name and tag one declares, and the predefined macros (check_c_names).
    auto identify = [&](std::string_view key) { program.c_identifiers.insert(key.substr(key.find(' ') + 1)); };

    for (const CDeclarations &part : program.c_parts | std::views::values) {
        for (const std::string &name : part.macros | std::views::keys) {
            program.c_macros.insert(name);
        }

        part.each_key(identify);
    }

    program.predefined_macros.each_key(identify);

    // A module also passes on what the import lines its export lines name pass on: all of a module's, or the names a
    // list gives (spec 2.2). A module passed on may still gain names from its own export lines, so repeat until no
    // module gains any. `c_listed` gathers, the same way, what each module passes on by a list.
    for (bool grew = true; grew;) {
        grew = false;

        for (const auto &module : program.modules) {
            for (const Import &import : module->imports.imports) {
                grew = merge_reexported(*module, import) || grew;
                grew = add_listed(*module, import) || grew;
            }
        }
    }

    reader.save_cache();

    return true;
}

} // namespace cove
