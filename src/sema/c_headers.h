// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "sema/types.h"

namespace cove {

struct Program;

/** What a C name is, by the cursor libclang declares it with. */
enum class CKind : uint8_t { Typedef, Function, Variable, Constant, Macro };

/** A name a C header declares or defines as a macro, as name resolution binds it (NamePath::c_decl). */
struct CName {
    /** The type a typedef denotes, or the type of a function, variable, enumeration constant or macro. */
    const SemType *type = nullptr;

    /** A function its header marks `[[nodiscard]]` or `__attribute__((warn_unused_result))` (spec 6.1). */
    bool must_use = false;

    /** What it is: a variable is an lvalue (spec 3.4 step 6), a macro an editor colours as one (cove check --index). */
    CKind kind = CKind::Variable;

    /** A macro whose expansion C can take the address of, an lvalue receiver (spec 3.4 step 6). */
    bool addressable = false;

    /** A macro a `-D` flag defines, which every module's C file reads before its headers (spec 2.4). */
    bool command_line = false;

    /** Declared in a system header, as libclang tells: the C implementation's own, as `<assert.h>`'s `assert`. */
    bool system = false;

    /** Where a header declares it, for cove check --index: the file as libclang names it, line and byte column. */
    std::string file{};
    unsigned line = 0;
    unsigned col = 0;

    /** A function-like macro, whose arguments need not be expressions (spec 2.4). */
    bool function_like = false;

    /** An object-like macro whose expansion is a type, `#define u8 unsigned char`; `type` is that type (spec 2.4). */
    bool names_type = false;

    /** A function-like macro: its named parameters, and whether it ends in `...` (C23 6.10.5). */
    uint8_t params = 0;
    bool variadic = false;

    /** A function-like macro: the role of each argument of a call of the canonical shape; empty when not probed. */
    std::vector<MacroRole> roles{};

    /** A function-like macro whose replacement is empty or one parenthesized group: never a type or a declaration. */
    bool parenthesized = false;

    /**
     * A macro: the identifiers of its replacement list other than its parameters, which its expansion may look up or
     * expand in turn, so a name that spells the macro reaches them too (close_written_names).
     */
    std::vector<std::string> uses{};

    /**
     * A macro: those of `uses` that C looks up where it expands, as names, not members after `.` or `->` nor operands
     * of `##` (C23 6.10.5), which an own `#define` may not spell for a Cove declaration (spec 2.4).
     */
    std::vector<std::string> lookups{};

    /** A function or variable with internal linkage: no other translation unit's declaration meets it (C23 6.2.2). */
    bool internal = false;

    /**
     * An object-like macro: the C declarations its expansion references, as libclang reads its probe, by key, a name
     * or a tag as `struct tm` (find_in_c_file); a reference to a macro it reaches through `uses` is none.
     */
    std::vector<std::string> references{};

    /**
     * For a name the module's own preprocessor lines bring: 1 + the index into Module::directive_lines of the `#define`
     * or `#include` that brings it, which a use must follow (spec 2.4); 0 for a name of an `import c` header.
     */
    uint32_t directive = 0;

    /**
     * An object-like macro whose value probe has a type: whether evaluating its expansion may do more than give its
     * value, as libclang reads it (has_effects), for cove check --index's `item` lines.
     */
    bool effects = false;

    /** An object-like macro's or enumeration constant's integer value, as libclang evaluates it (spec 7.13). */
    std::optional<WideInt> constant{};

    /** An enumeration constant: the type of its enum, whose [[exact]] parameters take it as it is (spec 7.13). */
    const SemType *enum_type = nullptr;

    /** The lines its declaration spans, for cove check --index's span lines; 0 when not known. */
    unsigned first_line = 0;
    unsigned last_line = 0;

    /** Its doc comment in its header, for cove check --index's doc lines (doc_comment); a 0 line for none. */
    TextRange doc{};

    /** The declaration of its type, through pointers, arrays and a function's result; no file for none. */
    CPlace type_place{};

    /**
     * A macro of a file: its definition as `#define` takes it, `SIZE 16`, `PLUS(x) ((x)+BASE)`, which the backend's
     * guards write again (spec 8.5); empty for a predefined one.
     */
    std::string definition{};

    /**
     * A macro: each `##` of its replacement list, in order, by its operands: `#3` for parameter 3, `##` for the token
     * the `##` before it forms, else the token as written (C23 6.10.5.3).
     */
    std::vector<std::pair<std::string, std::string>> pastes{};

    /**
     * A macro with several definitions of which no expansion tells the one in effect, as after a `#pragma pop_macro`
     * that restores an earlier one: the last definition stands in, and Cove says it cannot tell (spec 2.4).
     */
    bool shape_unknown = false;
};

/** A tag with a name of its own that a C file declares: the TagInfo it means there (spec 2.4). */
struct CTag {
    /** As CName::directive. */
    uint32_t directive = 0;

    /** The definition the C file reads, or the tag it only declares (TagInfo::c_declared_only). */
    TagInfo *tag = nullptr;
};

/**
 * What the frontend knows of the names some `import c` headers bring (spec 2.4), read through libclang. A name has
 * unknown type when it is missing here, as one starting with `__` (C23 7.1.3) that no `import c` line lists, or when
 * its entry has it: a function-like macro, an object-like one that is not an expression, a C type it does not model.
 */
struct CDeclarations {
    /** Typedef names, which the parser reads as type names. A name these headers also define as a macro is left out. */
    std::unordered_map<std::string, CName> typedefs;

    /** Functions, variables and enumeration constants. A name these headers also define as a macro is left out. */
    std::unordered_map<std::string, CName> values;

    /**
     * Names these headers define as macros, which `m::name` reaches (spec 2.5). An object-like macro whose expansion is
     * an expression has the type of that expansion (spec 2.4); any other the unknown type.
     */
    std::unordered_map<std::string, CName> macros;

    /** The tags with a name of their own these headers declare, by TagInfo::name, `struct tm` (spec 2.4). */
    std::unordered_map<std::string, CTag> tags;

    /** True if `name` is one of these typedefs, values or macros, or `struct tm` one of these tags. */
    bool has(const std::string &name) const {
        return typedefs.contains(name) || values.contains(name) || macros.contains(name) || tags.contains(name);
    }

    /** True if `name` is a type name here: a typedef, or a macro naming a type; a macro hides a typedef. */
    bool names_type(const std::string &name) const {
        auto macro = macros.find(name);

        return macro != macros.end() ? macro->second.names_type : typedefs.contains(name);
    }
};

/** The entries a context has after its header lines, as offsets from their number. */
enum ExtraEntry : uint8_t {
    OWN_DEFINES,   // the macros the module's own `#define` lines define, visible in the module only
    OWN_INCLUDES,  // the names of the files the module's own `#include` lines bring in first, in the module only
    COMMAND_LINE,  // the macros the `-D` flags define, before the headers, visible in the module only
    EXTRA_ENTRIES,
};

/**
 * What one parse of a module's C file gave (HeaderReader::parse). The header entries hold the macros the headers leave
 * defined, each by the definition in effect after the headers; each own preprocessor line, the macros whose record it
 * changes (macro_at).
 */
struct Context {
    std::vector<CDeclarations> names;                 // one per header line, then the ExtraEntry ones
    std::vector<CDeclarations> hidden;                // one per header line: what the files it brought first declare,
                                                      // which no line makes visible (strict visibility only)
    std::vector<CDeclarations> own_macros;            // per own preprocessor line: in `macros`, the records that
                                                      // change after it, each typed there
    std::vector<std::vector<std::string>> own_removed;  // per own preprocessor line: the macros it removes
    std::vector<std::vector<uint32_t>> relies;        // per header line, then one for the own `#include`s: the earlier
                                                      // lines of other modules whose files it relies on (read_reliance)
    std::set<std::string> files;                      // every file its parse read, as libclang names it

    /** The entry the cache's index names: `names`, then `hidden`, then `own_macros`. */
    CDeclarations &entry(size_t index) {
        size_t own = names.size() + hidden.size();

        return index < names.size() ? names[index] : index < own ? hidden[index - names.size()] : own_macros.at(index - own);
    }

    const CDeclarations &entry(size_t index) const {
        size_t own = names.size() + hidden.size();

        return index < names.size() ? names[index] : index < own ? hidden[index - names.size()] : own_macros.at(index - own);
    }

    /** The number of entries: `names`, `hidden` and `own_macros`. */
    size_t entries() const { return names.size() + hidden.size() + own_macros.size(); }
};

struct Module;
struct CHeaderLine;

/** Where a module's C file declares a name or a tag (find_in_c_file). */
struct CFileDeclaration {
    const CDeclarations *entry = nullptr;  // null when its C file does not declare it
    const CHeaderLine *line = nullptr;     // the header line that brought the declaring file; null for its own lines
};

/**
 * `key`, a name or a tag as `struct tm`, in `module`'s C file: its own preprocessor lines' entries, then each header
 * line's names, then each line's hidden names, then the `-D` flags' macros (spec 2.4).
 */
CFileDeclaration find_in_c_file(const Module &module, const std::string &key);

/**
 * The TagInfo `module`'s C file means by `struct name` (or union, enum), the definition it reads or the tag it only
 * declares; null when its C file declares none (spec 2.4).
 */
TagInfo *c_tag_in(const Module &module, TagKind kind, const std::string &name);

/** Where Cove prints a name, which decides the C entries it meets there (macro_at). */
enum class MacroScope : uint8_t {
    Code,   // the module's `.c`: its headers, the predefined macros, then its own preprocessor lines that apply
    Types,  // a header the `.c` includes before its own lines: its headers and the predefined macros only
};

/** The macro of a name at a place of a module's C file (macro_at). */
struct MacroAt {
    /** The definition in effect, typed there; null for none. */
    const CName *macro = nullptr;

    /** The line of the module's own `#undef`, `#include` or `#pragma` that removed it, when that is why it has none. */
    uint32_t removed_on = 0;
};

/**
 * The macro `name` of `module`'s C file where `module` prints text in `scope`, on `line` of its `.c` (spec 2.4): the
 * one the headers leave, after the `-D` flags, else a predefined one; in `Code`, then changed by each own preprocessor
 * line, in order, that is hoisted or stands above `line`. Line 0 is the top of the `.c` after its hoisted lines.
 */
MacroAt macro_at(const Program &program, const Module &module, const std::string &name, MacroScope scope,
                 uint32_t line);

/**
 * The macro of `module`'s C file that replaces `name`, a name Cove prints as written, where `module` prints it in
 * `scope` (macro_at), or null: an object-like one anywhere, a function-like one only where the name is `called`.
 */
const CName *replacing_macro(const Program &program, const Module &module, const Ident &name, MacroScope scope,
                             bool called);

/**
 * The identifiers the `##` operators of `macro` form in a call whose arguments are `pieces`, as the generated C spells
 * them (C23 6.10.5.3): per chain of `##`, the last token of its left operand joined to the first of its right one, an
 * empty argument giving the other side alone.
 */
std::vector<std::string> pasted_names(const CName &macro, const std::vector<std::string> &pieces);

/** True if a `##` of `macro` has a parameter as an operand, whose tokens only its call gives. */
bool pastes_arguments(const CName &macro);

/**
 * Add to each module's written_names the names a macro of its C file among them uses (CName::uses), those its `##`
 * operators form from its own tokens (pasted_names), and theirs in turn, as the C preprocessor rescans an expansion:
 * the names the generated C reaches through a macro it spells, which the backend's guards then cover too (spec 2.4).
 */
void close_written_names(Program &program);

/** The key of a C tag in CDeclarations::tags and find_in_c_file, as TagInfo::name spells it: `struct tm`. */
inline std::string c_tag_key(TagKind kind, const std::string &name) {
    return std::string(tag_keyword(kind)) + " " + name;
}

/** True for a name C reserves (C23 7.1.3): one starting with `__`, or a tag whose name does, `struct __locale_struct`. */
bool is_reserved_c_name(const std::string &key);

/** The headers of a module's C file as C: per line of `lines`, a `#line` naming its `import c`, then the `#include`. */
std::string headers_source(const std::vector<CHeaderLine> &lines);

/**
 * The module's own preprocessor lines as C, one chunk per line (spec 2.4): a `#line` naming its place, then its text,
 * or an empty line for an `#include` of a `.cove` file, which the parser reports.
 */
std::vector<std::string> directive_chunks(const Module &module);

/**
 * What libclang says of C written after a module's C file (CReader::ask), from the probes the C holds; each null or
 * empty when the C has no such probe or libclang finds it invalid.
 */
struct MacroAnswer {
    /** `typedef <call> __cove_type__;`: the type a macro call names. */
    const SemType *type = nullptr;

    /** A variable or function a call declares, typed. */
    struct Declared {
        std::string name;
        const SemType *type = nullptr;
        CKind kind = CKind::Variable;  // a variable or a function

        /** The occurrences of `name` among the call text's identifiers of that spelling that C binds to it, from 0. */
        std::vector<uint16_t> uses{};
    };

    /** `void __cove_stmt__(void) { <call>; }`: each variable or function the call declares in that block. */
    std::vector<Declared> declares;

    /** A question that is `<call>;` alone: whether the call declares a variable or function at file scope. */
    bool declares_at_file_scope = false;

    /** `void __cove_value__(void) { __typeof__((<call>)) *__cove_result__; }`: the type of the call's value. */
    const SemType *value = nullptr;

    /** `__typeof__(&(<call>)) *__cove_address__;` in `__cove_value__` is valid: C takes the call's address. */
    bool addressable = false;

    /** `__typeof__(nullptr) __cove_null__ = (<call>);` in `__cove_value__` is valid: a null pointer constant. */
    bool null_pointer = false;

    /**
     * libclang's first error in the C written after the C file, the returns question's warning aside (falls_off); read
     * where `value` is null, as a value question's address line has an error whenever the call is no lvalue.
     */
    std::string problem;

    /** A role probe's answer (CReader::macro_roles): one role per argument. */
    std::vector<MacroRole> roles;

    /**
     * Read with `accesses`: whether evaluating the call's expansion may do more than give its value (has_effects), a
     * volatile stand-in's read too; nullopt where C reports an error for the call.
     */
    std::optional<bool> effects;

    /**
     * Per argument of a macro call's question, by its stand-in `__cove_arg_<n>`, how the expansion uses it: `w` (it
     * writes it), `c` (calls it), `a` (takes its address) or `r` (reads it); `?` for an argument it cannot tell, as one
     * without a stand-in; none where C reports an error for the call (read_accesses).
     */
    std::string accesses;

    /** The returns question (CReader::returns): clang warns that control reaches the end of `__cove_returns__`. */
    bool falls_off = false;

    /**
     * The C declarations the probes reference outside the question's own C, and the macros its own text expands, by
     * key (CName::references), sorted, which unused imports reads.
     */
    std::vector<std::string> references;
};

/** A call of `callee` with marker arguments whose pieces `shape` gives, `a` for one with tokens, `e` an empty one. */
struct RoleProbe {
    std::string callee;
    std::string shape;
};

/**
 * libclang's view of every module's C file for one check: the headers (read), then the questions the parser and the
 * checker ask about macro calls (ask), whose answers `cove-c-macros.cache` keeps (spec 2.4).
 */
class CReader {
public:
    /**
     * @param cflags - the C compiler's flags, so libclang sees the same include directories and macros; flags
     * starting with `-g`, which change only the debug information, are left out, also of the cache keys.
     * @param c_dir - the directory of `cove_types.h`, where a quoted header is searched first, as the C compiler does,
     * and the caches are kept.
     */
    CReader(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir);
    ~CReader();
    CReader(const CReader &) = delete;
    CReader &operator=(const CReader &) = delete;

    /**
     * Read each module's C file through libclang, its `import c` headers and those of the modules it imports, then its
     * own preprocessor lines, into `program.c_contexts`, `Module::c_context`, `c_file_lines`, `c_exported` and
     * `c_visible` (spec 2.2, 2.4, 2.5), `program.c_macros` and `c_headers_digest`, and the tags of `program.types`. A
     * module's `c_exported` also holds what the modules it re-exports pass on. What was read is kept in
     * `cove-c-headers.cache`, which the next run reads instead of the headers when nothing it depends on changed. A
     * program with no `import c` and no preprocessor line never calls libclang. With `program.strict_c_visibility`, a
     * source-root module's headers make visible only their own declarations and those of their private files (spec
     * 2.4).
     *
     * @returns false after reporting the libclang errors of the first file that has any, or that the cache cannot be
     * written.
     */
    bool read();

    /**
     * Parse `module`'s C file as it stands at `line` of its `.c`, the command line, the headers, the prelude and the
     * own preprocessor lines that apply there (none for nullopt, text a header prints), with `snippet` after it, once
     * per distinct C file, place and snippet in this run and in the cache, and read its probes.
     *
     * @param cove_tags - the Cove structs, unions and enums the snippet defines or declares, in its order, which the
     * answer's types use in place of a C tag of their C name.
     */
    const MacroAnswer &ask(const Module &module, const std::string &snippet, const std::vector<TagInfo *> &cove_tags,
                           std::optional<uint32_t> line, const RoleProbe *probe = nullptr);

    /** The type and the declarations of the macro call written as `text`, `VEC(int)`, at `line` (spec 2.4). */
    const MacroAnswer &macro_call(const Module &module, const std::string &text, std::optional<uint32_t> line);

    /** The role of each argument of a call of `probe.callee`, written as is, at `line` of `module`'s C file (spec 2.4). */
    const std::vector<MacroRole> &macro_roles(const Module &module, const RoleProbe &probe,
                                              std::optional<uint32_t> line);

    /**
     * Whether the C function `name` of type `function` can return, asked in `module`'s C file (spec 7.9): a call of it
     * with a stand-in per parameter ends a function that returns `int`, and clang warns that control reaches the end
     * exactly when the call can return (MacroAnswer::falls_off), whatever attribute or macro says it does not.
     */
    const MacroAnswer &returns(const Module &module, const std::string &name, const SemType *function,
                               std::optional<uint32_t> line);

    /** Write `cove-c-macros.cache` when this run asked a question it did not answer; false after reporting. */
    bool save();

private:
    struct State;
    std::unique_ptr<State> _state;
    Program &_program;
};

} // namespace cove
