// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <array>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "program.h"
#include "sema/c_headers.h"
#include "sema/libclang.h"
#include "support/source.h"

// Private to the reader of C: the reader of a run's C headers and questions (HeaderReader) and of one parse
// (UnitReader), shared by c_headers.cpp (the C file of each module, and the interface, CReader), c_unit.cpp (what one
// C file's parse gives each header line), c_declarations.cpp (declarations, types, tags and doc comments), c_macros.cpp
// (macro definitions and their probes), c_questions.cpp (a question and its answer), c_lookups.cpp (what a cached
// answer looked up), c_cache.cpp (the files of the cache), c_meaning.cpp (what a C name means in a module) and
// c_target.cpp (the target and its number types).

namespace cove {

class Words;

/**
 * Name of the in-memory C file that includes every header, in the generated C's directory; only libclang sees it. A
 * cache section writes it by this bare name (FieldWriter::file), so that it holds nothing of that directory.
 */
constexpr const char *HEADERS_FILE = "cove-c-headers.c";

/** The ending of a cache file that keeps what modules declare (CReader::keep). */
constexpr std::string_view NAMES_SUFFIX = ".names";

/** The file name `#line` gives a question's C, after its C file and the prelude, so its errors are told apart. */
constexpr std::string_view QUESTION_FILE = "cove-question";

/** Prefix of the probe variable read_macros declares for each macro: `__cove_macro_EOF`. */
constexpr std::string_view PROBE_PREFIX = "__cove_macro_";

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
 * What a probe parse and a question pass libclang besides the flags: every error reported, each once (read_roles), and
 * no spelling correction, which would make an invalid probe valid.
 */
constexpr std::array<const char *, 2> ROLE_FLAGS = {"-ferror-limit=0", "-fno-spell-checking"};

/** Prefix of the probe struct that asks read_macros' parse whether a macro names a type: `__cove_type_u8`. */
constexpr std::string_view TYPE_PROBE_PREFIX = "__cove_type_";

/** What a macro's definition says before its expansion is read. */
struct MacroShape {
    bool function_like = false;  // CName::function_like
    size_t parameters = 0;       // its variadic part counted as one
    bool variadic = false;       // CName::variadic
    bool parenthesized = false;  // CName::parenthesized
    bool balanced = true;        // each `(`, `[` and `{` of its replacement list closes, in order, and none first
    bool split = false;          // a `;` stands in it outside `{ }`, so it is no expression; false for one with a `<%`
    bool typable = false;        // it starts with neither a literal nor `(`, as no type does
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
    char hold = POSTFIX_HOLD;            // its value probe's (hold_of)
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
    bool pragma;                // it may expand to a pragma
    std::vector<size_t> all{};  // indices of the definitions, in the order the file makes them
    bool several = false;
    bool split = true;     // MacroShape::split of every one, as any may be in effect
    bool typable = false;  // MacroShape::typable of one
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

/** An entry into a file: the file, the place of the `#include` that opened it, and the line of the C file's own. */
struct Inclusion {
    CXFile file = nullptr;
    CXFile from = nullptr;
    unsigned line = 0;
    unsigned own_line = 0;
};

/** Frees a parse or an index of libclang's. */
struct ClangDeleter {
    void operator()(CXTranslationUnit unit) const { clang_disposeTranslationUnit(unit); }
    void operator()(CXIndex index) const { clang_disposeIndex(index); }
};

using Unit = std::unique_ptr<std::remove_pointer_t<CXTranslationUnit>, ClangDeleter>;
using Index = std::unique_ptr<std::remove_pointer_t<CXIndex>, ClangDeleter>;

/** The texts of a parse's files read so far (text_of). */
using FileTexts = std::unordered_map<CXFile, std::string_view>;

/** Each file of a parse: the indexes of the header lines its declarations belong to. */
using FileLines = std::unordered_map<CXFile, std::vector<size_t>>;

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
    bool asserts = false;                        // ContextRecord::asserts
};

/** A lookup: the directory searched before the -I ones ("" for none) and the name asked for (found_digest). */
using Look = std::pair<std::string, std::string>;

/**
 * A C tag as a context's parse meets it: what register_tag makes or finds its TagInfo by, and the members and enum type
 * that parse reads, so that the context's cache section holds what its parse alone gives, whatever contexts came first.
 */
struct MetTag {
    TagKind kind = TagKind::Struct;
    bool defined = false;                 // the parse reads its definition, at `place`
    bool own_name = false;                // `struct tm`, not a typedef's name, `div_t`, nor none
    std::string question;                 // the key in `_answers` of the question that alone has it
    bool of_clang = false;                // a record clang declares itself, in no file
    std::string usr;                      // with members_digest for a tag without a name
    std::string name;                     // its own name, else its typedef's, else empty
    CPlace place;                         // the definition's, else the declaration's, with its doc comment
    std::vector<Field> fields;            // as this parse reads them; none for an enum or a tag it does not define,
                                          // nor for a C file read from its cache section
    const SemType *underlying = nullptr;  // an enum's integer type, as libclang gives it; null for none
    bool too_large = false;               // an enum whose values fit no integer type (-Wenum-too-large)
    bool transparent = false;             // a union definition clang keeps `transparent_union` on
    bool size_zero = false;               // a definition of size 0, as GNU C's `struct X {}`
    std::string layout;                   // its definition's members and size (add_layout)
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

/** Every definition of each macro of a C file, by name. */
using MacrosByName = std::unordered_map<std::string, std::vector<const MacroDefinition *>>;

/** Copy a libclang string and free it; a null string is empty. */
std::string take(CXString text);

/** Where `cursor` is, by libclang's expansion location, for cove check --index; no file when it has none. */
CPlace place_of(CXCursor cursor);

/** The -I directories of `cflags`, in order: `-Idir`'s, and the flag after a bare `-I`. */
std::vector<std::string> include_dirs(const std::vector<std::string> &cflags);

/** The directory of `path` as libclang spells it, `"."` when it names none: where a quoted `#include` looks first. */
std::string directory_of(const std::string &path);

/**
 * Add to `out` each name `text`, a file of `dir`, tests with `__has_include` or `__has_include_next`, as a lookup from
 * `dir`, where the text tells every file it makes clang look up besides its `#include` lines. Once its `\` line breaks
 * are removed, the text tells them when:
 *
 * - it spells none of the words `__has_embed`, `embed`, `dependency` and `include_alias`, which `#embed` and the
 *   pragmas that look up files need, nor a part of `__has_include` or `__has_embed` that a `##` can complete in one
 *   paste, nor `??/`, a trigraph that joins lines before C23; the words count anywhere, in comments and strings too,
 *   which only costs a parse per run;
 * - each test is a plain one on an `#if` or `#elif` line, `__has_include("name")` or `(<name>)`, after no macro call,
 *   whose arguments clang would expand (a word followed by `(` or a comment), the name holding no `'`, `"`, `\`, `?`
 *   or comment's start, whose meaning C leaves to the implementation or which starts a trigraph, nor starting with
 *   `/`; or it asks whether the test exists, on an `#ifdef` line or after `defined` on an `#if` or `#elif` line after
 *   no macro call, which is where `defined` is read;
 * - before a test on its line, no comment ends, which can continue the directive of the line before, and no `$`, `\`,
 *   control or non-ASCII byte stands, which this scan does not read as clang does.
 *
 * A test that several `##` paste together of shorter words, a pragma's word that one does, or a test in a call that a macro's expansion opens, is not seen (a gap in
 * .agents/ssot/c-headers.md).
 *
 * @returns false where the text does not tell what the file looks up.
 */
bool tested_names(std::string_view text, const std::string &dir, std::set<Look> &out);

/**
 * Write `text` after its digest to `path` in the cache directory, which it makes if missing, by replace_file. The caches
 * only save time, so a file that cannot be written is skipped without a message.
 */
void write_cache_file(const std::string &path, const std::string &text);

/** The cache's directory, which every program and check shares; empty without a home for it. */
std::string cache_dir();

/**
 * The key of what libclang reads with `cflags` and `command_line`, the lines of the -D ones: what every cached answer
 * depends on besides its own C and what lookups find in the -I, CPATH and C_INCLUDE_PATH directories (found_digest). It
 * tells apart builds of cove and libclang (reader_identity), C_INCLUDE_PATH's values and the flags but the -I ones, in
 * which programs differ. Empty, which turns the cache off, when the executable or libclang cannot be found, or when the
 * flags spell what tested_names cannot tell or a test, or name a `--config` file, a VFS overlay, modules or MSVC's
 * rules.
 */
std::string flags_key(const std::vector<std::string> &cflags, const std::string &command_line);

/**
 * What `ask` asks libclang about the target of `cflags`, kept in the cache under `question`, so that a check whose every
 * answer the cache holds does not load libclang; not kept when `ask` clears its argument.
 */
std::string kept_for_target(const std::vector<std::string> &cflags, const std::string &question,
                            const std::function<std::string(bool &)> &ask);

/** Whether `cflags` bring a file into each C file, as `-include` does, which only a module's C file then lists. */
bool brings_file(const std::vector<std::string> &cflags);

/** Read into `text` what write_cache_file wrote to `path` after its digest; false for a file cut short or edited. */
bool read_cache_file(const std::string &path, std::string &text);

/** `clang_visitChildren`'s callback: append each child cursor to the `std::vector<CXCursor>` in `children`. */
CXChildVisitResult visit_child(CXCursor cursor, CXCursor /*parent*/, CXClientData children);

/** The children of `cursor`. */
std::vector<CXCursor> children_of(CXCursor cursor);

/** The top level of `unit`. */
std::vector<CXCursor> top_level(CXTranslationUnit unit);

/** The file of `cursor`'s place, where its macro expansion puts it, or null. */
CXFile file_of(CXCursor cursor);

/** The text of `file` in `unit`, from `texts`, where it is kept: libclang searches all of a parse's files for it. */
std::string_view text_of(FileTexts &texts, CXTranslationUnit unit, CXFile file);

/**
 * The shape of the macro `cursor`, from its tokens: function-like when a `(` follows its name directly, then the
 * parameters to the first `)`, each an identifier or `...` between commas, then its replacement list, whose
 * identifiers other than the parameters are its uses, and whose `##` operators paste the operands around them; its
 * definition is the file's text from its name to its last token. A macro without a file, a built-in or predefined one,
 * has no tokens, and libclang's clang_Cursor_isMacroFunctionLike answers for it. `texts` are its parse's.
 */
MacroShape macro_shape(CXCursor cursor, FileTexts &texts);

/**
 * `clang_visitChildren`'s callback: append each probe variable, address probe, type probe, a macro's struct or the
 * typedef for a name of CLANG_TYPEDEFS, and gone probe to the `std::vector<CXCursor>` in `probes`.
 */
CXChildVisitResult visit_probe(CXCursor cursor, CXCursor /*parent*/, CXClientData probes);

/**
 * The value clang's constant evaluator gives `probe`, a valid probe variable of integer type: its macro's value (spec
 * 7.13). Nullopt when the expansion is no integer constant, or wider than libclang's results, which hold 64 bits.
 */
std::optional<WideInt> probe_value(CXCursor probe);

/** Whether `kind` is an unsigned integer type's, which CXTypeKind lists together, `bool` first. */
bool is_unsigned_kind(CXTypeKind kind);

/** A referenced declaration's key: `struct tm` for a named tag, else its spelling; empty for an anonymous tag. */
std::string reference_key(CXCursor declaration);

/**
 * Call `found` with each DeclRefExpr and TypeRef under `root`, at any depth, whose declaration is
 * clang_getCursorReferenced's.
 */
void visit_references(CXCursor root, std::function<void(CXCursor)> found);

/** The entries of `unit` into files, in the order the preprocessor made them. */
std::vector<Inclusion> entries_of(CXTranslationUnit unit);

/**
 * Whether the enum `declaration` has a fixed underlying type (C23 6.7.3.3), which libclang's C API does not say: a `:`
 * token before its first `{`, or in a declaration without one.
 */
bool enum_is_fixed(CXCursor declaration);

/** The presumed file of `cursor`'s place, which a `#line` gives a question's own C (QUESTION_FILE). */
std::string presumed_file(CXCursor cursor);

/** Those of `cursors` of kind `kind`. */
std::vector<CXCursor> of_kind(std::vector<CXCursor> cursors, CXCursorKind kind);

/** The children of `cursor` of kind `kind`. */
std::vector<CXCursor> children_of(CXCursor cursor, CXCursorKind kind);

/**
 * True for a value question's probes `__cove_address__`, `__cove_null__` and `__cove_fixed__`, whose own `&`,
 * initialization and call are no use the expansion makes, so read_accesses and has_effects leave them out.
 */
bool probe_only(CXCursor cursor);

/**
 * True if evaluating the expression under `cursor` may do more than give its value, an `item` line's `effect`: a call,
 * an assignment, `++`, `--`, `va_arg`, an atomic operation or a read of a volatile object, a name's, a member's, an
 * element's or a dereference's, but where only its address is taken, past parentheses and `.`; or a jump out of a
 * statement expression: a `return`, a `goto` to no label of the expression's own, or a computed `goto`, whose label is
 * not known. A `break` or `continue` that leaves it is an error in a question, which holds no loop, so it has no
 * answer. C evaluates no operand of `alignof`, nor one of `sizeof` but a variable-length array's, which alone makes it
 * no integer constant, nor a `_Generic`'s controlling expression (C23 6.5.2.1, 6.5.4.4), which are left out, as are a
 * value question's own probes (probe_only); a `_Generic`'s associations all count, as libclang's cursors do not say
 * which it selects.
 */
bool has_effects(CXCursor cursor);

/** How tightly the operator `cursor` holds its operands, an expression that is none as a postfix operator. */
char operator_hold(CXCursor cursor);

/** How loose the expression is that `probe`, a variable's declaration, writes in its first `parens` parentheses. */
char hold_of(CXCursor probe, int parens);

/**
 * The files of the macro `definition` and of the definitions its replacement list reaches through CName::uses, at any
 * depth, of each name in `definitions`.
 */
std::vector<CXFile> macro_files(const MacroDefinition &definition, const MacrosByName &definitions);

/**
 * Whether the macro `expansion` lies on a conditional directive, `#if`, `#ifdef`, `#ifndef` or `#elif`, also on a line
 * a backslash continues, the only place where a macro can make the preprocessor skip a declaration. `texts` are its
 * parse's.
 */
bool on_conditional_line(CXCursor expansion, FileTexts &texts);

/**
 * Report each located error of libclang where `#line` places it, and add each `-Wenum-too-large` warning's location to
 * `too_large` (tag_of). An error without a location concerns flags only the C compiler knows, so it is left to it.
 * With `first`, none is reported, and the first goes there, as `<file's last path component>:<line>: <message>`.
 *
 * @returns true if there was no such error.
 */
bool report_header_errors(CXTranslationUnit unit, std::vector<CXSourceLocation> *too_large = nullptr,
                          std::string *first = nullptr);

/**
 * Add to `module.c_exposed` the keys `import` passes on from its target (spec 2.2); none for an import no export line
 * names, each with the headers it comes through. A list names no tag, so only a whole re-export passes a tag on.
 *
 * @returns true if `module.c_exposed` gained a key or a header.
 */
bool merge_reexported(Module &module, const Import &import);

/**
 * Add to `module.c_listed` the C names export lists pass on through `import`, or, when an export line passes its
 * target on whole, the names the target passes on so (warn_c_names); none for an import no export line names.
 *
 * @returns true if `module.c_listed` gained a name.
 */
bool add_listed(Module &module, const Import &import);

/** The `#ifdef` lines that ask, after its files, whether each macro `unit`'s files define is still defined. */
std::string defined_probes(CXTranslationUnit unit, CXFile own);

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
                  std::string_view name);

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
    HeaderReader(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir);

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
            keep_file(cache_path(key, NAMES_SUFFIX), "\n" + text);
        }
    }

    const MacroAnswer &ask(const Module &module, const CQuestion &question);
    void save_answers();
    void free_questions() { _questions = {}; }
    bool note_own_tests(const std::string &text);

private:
    friend class UnitReader;  // reads one parse of this run

    /** The parse of the last question about a C file; a visit of it skips the preamble's declarations. */
    struct QuestionUnit {
        Unit unit{};
        std::string key{};      // its context's key
        CWarnings warnings{};   // it was parsed for
    };

    bool needs_headers(const CQuestion &question, const std::string &digest);
    std::vector<CHeaderLine> context(const Module &module, std::string &key) const;
    std::string context_source(const std::vector<CHeaderLine> &lines) const;
    CXTranslationUnit question_unit(QuestionUnit &kept, const std::string &key, const std::string &source,
                                    CWarnings warnings, bool preamble);
    std::string encoded(const MacroAnswer &answer, const std::vector<TagInfo *> &cove_tags,
                        const std::vector<MetTag> &tags);
    MacroAnswer decoded(const std::string &text, const std::vector<TagInfo *> &cove_tags,
                        const std::vector<MetTag> &tags);
    std::string cache_path(const std::string &key, std::string_view suffix) const;
    void keep_file(const std::string &path, const std::string &text) { write_cache_file(path, text), _wrote = true; }
    void prune_cache() const;
    std::map<std::string, std::string> &answers_of(const std::string &digest);
    std::set<Look> looks_of(const std::vector<CHeaderLine> &lines, const ContextRecord &record) const;
    std::string found_digest(const std::set<Look> &looks, const std::vector<std::string> &dirs);
    bool load_context(const std::string &key, Context &out);
    std::string context_digest(const std::string &key, const ContextRecord &record) const;
    void read_entries(Words &in, Context &context, ContextRecord &record, CDeclarations &names);
    std::string context_section(const Context &context, const ContextRecord &record) const;
    const SemType *read_type(Words &in, const std::function<TagInfo *(const std::string &)> &tag,
                             const std::vector<const SemType *> &types);
    static size_t write_type(const SemType *type, std::ostream &out, std::unordered_map<const SemType *, size_t> &ids,
                             const std::function<std::string(const TagInfo *)> &tag);
    bool parse(const std::vector<CHeaderLine> &lines, bool strict, Context &out);
    void name_unsaved_headers();
    std::vector<CXUnsavedFile> unsaved_c_files(const std::string &source) const;
    Unit parse_unit(const Index &index, const std::string &source, const std::vector<const char *> &args,
                    unsigned options) const;
    void seal(Context &context, ContextRecord &record, std::deque<CDeclarations> &drafts);
    std::string tag_key(const MetTag &met) const;
    std::string part_text(const CDeclarations &names,
                          const std::unordered_map<const TagInfo *, std::string> &tag_keys) const;
    Unit alone_unit(const Index &index, const std::string &source, std::string &error) const;
    const AloneRead &read_alone(const CHeaderLine &line);
    TagInfo &register_tag(const MetTag &met);
    void find_assert_file();
    void note_contents(CXTranslationUnit unit, CXFile file);
    std::set<std::string> note_unit(CXTranslationUnit unit, const std::vector<CXCursor> &tops,
                                    const std::vector<Inclusion> &entries);
    const std::vector<Comment> &comments_of(CXCursor cursor);
    TextRange documented(CXCursor cursor, unsigned signature);
    CPlace declared_at(CXCursor cursor) const;
    CPlace type_place(CXType type) const;

    Program &_program;
    TypeTable &_types;
    std::vector<const char *> _args;
    std::string _path;
    std::string _cache_dir;                  // the shared directory, else the generated C's (constructor)
    std::vector<std::string> _include_dirs;  // the -I directories of the flags, then CPATH's and C_INCLUDE_PATH's
    std::string _command_line;           // the lines the -D and -U flags amount to (command_line_source)
    unsigned _command_lines = 0;         // its number of lines, which come first in every in-memory file
    std::string _key;                    // the cache's key; empty when the cache is off (flags_key)
    std::set<std::string> _noted;            // every file a parse of this run read (note_contents)
    std::map<std::string, std::set<Look>> _looks{{"", {}}};  // by file: "" for none, _path for modules' directives
    std::set<std::string> _unknown_lookups;  // files, as _looks' keys, whose lookups or text note_contents cannot tell
    std::unordered_map<std::string, bool> _exists;  // found_digest's, by path, once a run
    std::unordered_map<const Context *, ContextRecord> _records;  // each context's, parsed or read from its section
    std::map<std::string, std::string> _unwritten;  // the texts of the parts parsed by this run, by digest
    std::vector<std::string> _assert_files;         // the files find_assert_file's parse read
    std::vector<std::pair<std::string, const std::string *>> _unsaved;  // name_unsaved_headers: names and texts
    std::unordered_map<std::string, AloneRead> _alone;  // read_alone's, by header
    bool _assert_read = false;  // Program::c_assert_file is set (find_assert_file)
    bool _wrote = false;        // this run wrote, or tried to, a cache file, so save_answers prunes
    std::unordered_map<std::string, TagInfo *> _tags;  // by USR, the same in every unit, and a definition's place
    std::unordered_map<std::string, std::vector<CPlace>> _definitions;  // each USR's definitions read (tag_of)
    std::unordered_map<std::string, std::string> _defined;  // by MetTag::name, the first definition's layout
    std::unordered_map<std::string, MacroAnswer> _answers;  // this run's, by the question's digest
    // By ContextRecord::digest, the answers about that C file: by question digest, encoded's lines (answers_of).
    std::unordered_map<std::string, std::map<std::string, std::string>> _answer_files;
    std::set<std::string> _grown_answers;  // the digests of _answer_files to which this run added an answer
    ContextRecord _headerless;                    // the C file without headers (needs_headers)
    std::unordered_map<std::string, bool> _needs_headers;  // needs_headers', by question_digest
    std::optional<bool> _brings_file;             // brings_file(_args), once needs_headers asks
    Index _question_index;
    std::array<QuestionUnit, 2> _questions;        // of the C file without headers, of the last module's
    std::unordered_map<std::string, std::vector<Comment>> _comments;  // each file's by name, once a run (comments_of)
};

/**
 * Reads one parse: a module's C file (read_headers), a header alone (read_alone_keys) or a question (read_answer).
 * What only that parse tells is its own; what the run's parses share, as each tag's TagInfo, is the HeaderReader's.
 */
class UnitReader {
public:
    UnitReader(HeaderReader &run, CXTranslationUnit unit)
        : _run(run), _program(run._program), _types(run._types), _path(run._path), _unit(unit), _tops(top_level(unit)),
          _own_file(clang_getFile(unit, _path.c_str())) {}

    bool read_headers(const std::vector<CHeaderLine> &lines, bool strict, const Index &index, const std::string &source,
                      Context &out, ContextRecord &record);
    std::deque<CDeclarations> &drafts() { return _drafts; }
    void read_alone_keys(const CHeaderLine &line, AloneRead &out);
    MacroAnswer read_answer(const CQuestion &question, const std::string &asked);

private:
    void read_errors(MacroAnswer &answer);
    void read_value(CXCursor function, MacroAnswer &answer);
    void read_call(CXCursor function, MacroAnswer &answer);
    void read_file_scope(MacroAnswer &answer) const;
    void read_declaration(CXCursor cursor);
    void note_inclusions(const std::vector<Inclusion> &entries);
    void read_declares(CXCursor block, bool untyped, MacroAnswer &answer);
    std::vector<MacroDefinition> read_macros(const Index &index, const std::string &source);
    void read_probes(CXTranslationUnit unit, const ProbeText &text, const std::vector<MacroDefinition> &definitions,
                     FileProbes &out);
    void place_macros(const std::vector<MacroDefinition> &definitions, const std::vector<ProbedMacro> &batch,
                      const FileProbes &probes);
    void make_parts(const IncludeGraph &includes, const FileLines &visible);
    CDeclarations &add_draft(CPart part);
    const SemType *expansion_type(CXCursor probe);
    IncludeGraph include_graph(const std::vector<Inclusion> &entries) const;
    GuardedLines read_reliance(const std::vector<MacroDefinition> &definitions, const IncludeGraph &includes,
                               const std::vector<std::vector<size_t>> &entry_lines,
                               const std::vector<CHeaderLine> &lines);
    void rely_where_needed(size_t line, const AloneRead &alone,
                           const std::vector<std::pair<uint32_t, std::string>> &waiting);
    void give_alone_names(size_t line, const AloneRead &alone, bool strict);
    void record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out,
                const MacroProbes *probes = nullptr, const MacroShape *shape = nullptr);
    const SemType *convert(CXType type);
    const SemType *convert_unqualified(CXType type, CXType parts);
    const SemType *convert_function(CXType type);
    TagInfo &tag_of(CXCursor declaration);
    void collect_fields(CXType record, std::vector<Field> &out);

    HeaderReader &_run;
    Program &_program;
    TypeTable &_types;
    const std::string &_path;
    CXTranslationUnit _unit;
    std::vector<CXCursor> _tops;    // its top level
    CXFile _own_file;               // the in-memory file, which holds the `-D` flags' lines
    std::unordered_map<std::string, uint32_t> _recorded;  // how often the parse declares each name so far
    bool _fixed_enum = false;       // the enum whose constants are being read has a fixed underlying type (record)
    bool _asserts = false;          // ContextRecord::asserts

    // Of a module's C file, but `_headers` and `_lines_of` of a header read alone too.
    ContextRecord *_record = nullptr;  // null in a question and for a header alone
    Context *_out = nullptr;
    size_t _headers = 0;               // its number of header lines
    std::unordered_map<std::string, size_t> _met;  // its tags by tag_key: their index in _record->tags
    std::deque<CDeclarations> _drafts;             // each part of `_out` until seal, at the same index
    std::unordered_map<CXFile, CDeclarations *> _names_of;  // each file's draft; null for no file
    FileLines _lines_of;               // each file of the unit: the line whose `#include` first brought it
    FileLines _reaching_lines_of;      // each file: the lines whose header reaches it, every `#include` counting
    std::unordered_map<std::string, std::string> _tokens;  // MacroShape::tokens of each macro of `_out` C reads
    std::vector<CXSourceLocation> _too_large;  // the enums the parse warns of (report_header_errors)

    // Of a question.
    CQuestion _question;
    std::string _asked;             // its key in HeaderReader::_answers
    std::set<unsigned> _error_lines;  // the lines of its own C with an error
    bool _untold_lengths = false;   // CQuestion::untold_lengths, but in a definition that is a header's
};

} // namespace cove
