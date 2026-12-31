// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <algorithm>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "sema/types.h"

namespace cove {

struct Program;

/** What a C name is, by the cursor libclang declares it with. */
enum class CKind : uint8_t { Typedef, Function, Variable, Constant, Macro };

/**
 * How tightly an operator holds its operands, the loosest first. An expression is as loose as the operator at its top,
 * and one that holds together, a literal, name, postfix expression or parenthesized group, as POSTFIX_HOLD; an operator
 * around it takes it apart that holds it tighter, or as tightly below PREFIX_HOLD (Grouped).
 */
constexpr char NO_HOLD = '0';    // what encloses it, as parentheses do
constexpr char BARE_HOLD = '1';  // nothing: a macro's argument that is all of its expansion
constexpr char COMMA_HOLD = '2';
constexpr char ASSIGNMENT_HOLD = '3';
constexpr char BINARY_HOLD = '4';  // that of `?:` itself; a binary operator's precedence (operator_precedence) after it
constexpr char PREFIX_HOLD = 'p';  // or a cast; `sizeof` holds as a postfix operator, but is as loose as this
constexpr char POSTFIX_HOLD = 'q';

/** A name a C header declares or defines as a macro, as name resolution binds it (Binding::c_name). */
struct CName {
    /** The type a typedef denotes, or the type of a function, variable, enumeration constant or macro. */
    const SemType *type = nullptr;

    /** A function its header marks `[[nodiscard]]` or `__attribute__((warn_unused_result))` (spec 6.1). */
    bool must_use = false;

    /** What it is: a variable is an lvalue (spec 3.4 step 6), a macro an editor colours as one (cove check --index). */
    CKind kind = CKind::Variable;

    /** A macro whose expansion C can take the address of, an lvalue receiver (spec 3.4 step 6). */
    bool addressable = false;

    /** An object-like macro whose value probe has a type: how loose its expansion is (POSTFIX_HOLD). */
    char hold = POSTFIX_HOLD;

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

    /** A function-like macro whose replacement is empty or one parenthesized group: never a type or a declaration. */
    bool parenthesized = false;

    /**
     * A macro: the identifiers of its replacement list other than its parameters, which its expansion may look up or
     * expand in turn, so a name that spells the macro reaches them too (close_written_names).
     */
    std::vector<std::string> uses{};

    /** A name a macro call declares in a block, with linkage (C23 6.2.2): `extern`'s, the object of that name outside. */
    bool linked = false;

    /** A function or variable with internal linkage: no other translation unit's declaration meets it (C23 6.2.2). */
    bool internal = false;

    /**
     * An object-like macro: the C declarations its expansion references, as libclang reads its probe, by key, a name
     * or a tag as `struct tm` (c_meaning), defined or not; a reference to a macro it reaches through `uses` is none.
     */
    std::vector<std::string> references{};

    /**
     * An object-like macro whose value probe has a type: whether evaluating its expansion may do more than give its
     * value, as libclang reads it (has_effects), for cove check --index's `item` lines.
     */
    bool effects = false;

    /** An object-like macro's or enumeration constant's integer value, as libclang evaluates it (spec 7.13). */
    std::optional<WideInt> constant{};

    /** An enumeration constant: the type of its enum, whose [[exact]] parameters take it as it is (spec 7.13). */
    const SemType *enum_type = nullptr;

    /** How many declarations of its name the C file has before it: the last that a line reaches counts (CHolder). */
    uint32_t order = 0;

    /** The lines its declaration spans, for cove check --index's span lines; 0 when not known. */
    unsigned first_line = 0;
    unsigned last_line = 0;

    /** Its doc comment in its header, for cove check --index's doc lines (doc_comment); a 0 line for none. */
    TextRange doc{};

    /** The declaration of its type, through pointers, arrays and a function's result; no file for none. */
    CPlace type_place{};

    /**
     * A macro of a file: its definition as `#define` takes it, `SIZE 16`, `PLUS(x) ((x)+BASE)`, which the backend's
     * guards write again (spec 8.5); empty for a predefined one. A function: its prototype, as prototype_of writes it.
     */
    std::string definition{};

    /** A macro: the digest of its tokens (MacroShape::tokens), which `(1+1)` and `(1 + 1)` share. */
    size_t tokens = 0;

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

    /** Whether it names a type: a typedef, or a macro whose expansion is one. */
    bool is_type() const { return kind == CKind::Typedef || names_type; }
};

/** A tag with a name of its own that a C file declares: the TagInfo it means there (spec 2.4). */
struct CTag {
    /** The definition the C file reads, or the tag it only declares (TagInfo::c_declared_only). */
    TagInfo *tag = nullptr;
};

/**
 * What the frontend knows of the names one file of a C file declares (CPart), or a header read alone (spec 2.4), read
 * through libclang. A name has unknown type when its record has it: a function-like macro, an object-like one that is
 * not an expression, a C type it does not model.
 */
struct CDeclarations {
    /** Typedef names, which the parser reads as type names. */
    std::unordered_map<std::string, CName> typedefs;

    /** Functions, variables and enumeration constants. */
    std::unordered_map<std::string, CName> values;

    /**
     * Names it defines as macros, which `m::name` reaches (spec 2.5). An object-like macro whose expansion is
     * an expression has the type of that expansion (spec 2.4); any other the unknown type.
     */
    std::unordered_map<std::string, CName> macros;

    /** The tags with a name of their own it declares, by TagInfo::name, `struct tm` (spec 2.4). */
    std::unordered_map<std::string, CTag> tags;

    /**
     * What it defines, or a header read alone declares, under a name for which the C file reads something else: the
     * last such macro, untyped, or the kind and file of a declaration a conditional skips there (spec 2.4).
     */
    std::unordered_map<std::string, CName> replaced;

    /** True if it has `name`, or the tag `struct tm`, also where C reads something else under it. */
    bool has(const std::string &name) const {
        return typedefs.contains(name) || values.contains(name) || macros.contains(name) || tags.contains(name) ||
               replaced.contains(name);
    }

    /** Each name and tag it holds, by its key, to `add`; one of several kinds more than once. */
    template <typename Add> void each_key(const Add &add) const {
        auto add_from = [&](const auto &names) { std::ranges::for_each(names | std::views::keys, add); };
        std::apply([&](const auto &...names) { (add_from(names), ...); },
                   std::tie(typedefs, values, macros, replaced, tags));
    }
};

/** The lines of a context after its header lines, as offsets from their number: who reaches what no header has. */
enum ExtraEntry : uint8_t {
    COMMAND_LINE,  // the `-D` flags' macros and the `-include` flags' names, before the headers, in the module only
    CLANG_OWN,     // the typedefs clang declares itself that the build's target has (CLANG_TYPEDEFS), each starting
                   // with `__`, visible only where a list names it
    EXTRA_ENTRIES,
};

/** True for a name C reserves (C23 7.1.3): one starting with `__`, or a tag whose name does, `struct __locale_struct`. */
bool is_reserved_c_name(std::string_view key);

/** A header line that reaches a file of a C file, or an ExtraEntry after the lines. */
struct CReach {
    uint32_t line = 0;
    bool hidden = false;  // the line does not make the file visible (strict visibility only)

    auto operator<=>(const CReach &) const = default;
};

/** One file of a C file, whose names every C file that reads it alike shares (HeaderReader::seal). */
struct CPart {
    std::vector<CReach> reach;             // who reaches it, by line
    CReach first;                          // the line that first brought it, which alone has its `__` names
    const CDeclarations *names = nullptr;  // in Program::c_parts
    std::string digest{};                  // their key there, which names their cache file

    /** Who has `key` of this part: a `__` name, or the tag of one, belongs to `first` only (spec 2.4). */
    std::span<const CReach> reach_of(std::string_view key) const {
        return is_reserved_c_name(key) ? std::span(&first, 1) : std::span(reach);
    }
};

/** What one line of a C file has under a key: at most one record of each kind, null for none. */
struct CHolder {
    CReach at;
    const CName *type = nullptr;
    const CName *value = nullptr;
    const CName *macro = nullptr;
    const CName *replaced = nullptr;  // null where `macro` is not
    const CTag *tag = nullptr;

    /** Take each kind that `names` has under `key`, but where C reads another file's later (CName::order). */
    void take(const CDeclarations &names, const std::string &key);
};

/**
 * What one parse of a module's C file gave (HeaderReader::parse). Each file it read is a part, and so is what a header
 * line has only when its header is read alone (UnitReader::give_alone_names). A macro is in its part's `macros` where
 * C reads that definition or one with the same tokens after the headers, else in `replaced`.
 */
struct Context {
    std::vector<CPart> parts;
    std::vector<std::pair<uint32_t, uint32_t>> by_key;  // sorted: a key's hash, and the index of a part with it
    std::vector<std::vector<uint32_t>> relies;  // per header line: the earlier lines of other modules whose files it
                                                // relies on (read_reliance)
    std::set<std::string> files;                // every file its parse read, as libclang names it
    std::vector<std::string> unreadable;        // per header line: libclang's first error where its header, read
                                                // alone as it relies on another line's macro, does not compile
                                                // (read_alone); else empty
    const CDeclarations *predefined = nullptr;  // Program::predefined_macros
    const Program *program = nullptr;           // whose c_reader answers questions about it

    /** Add the keys of the parts from `begin` on to `by_key`, which `holders` reads. */
    void index(size_t begin = 0);

    /** What each line has under `key`, of all files it reaches, by line, the visible before the hidden. */
    std::vector<CHolder> holders(const std::string &key) const;
};

struct Module;
struct CHeaderLine;
struct Import;

/** True if two records of a macro are one definition, as two C files read it: the same tokens, in whichever header. */
inline bool same_definition(const CName *a, const CName *b) {
    return a == b || (a != nullptr && b != nullptr && a->tokens == b->tokens);
}

/** One kind of what a module's C file has under a name (CMeaning). */
struct CFound {
    const CName *name = nullptr;        // null for none, and for a tag
    const CHeaderLine *line = nullptr;  // the header line that reaches it; null for one of no header
    bool hidden = false;                // that line brings the file but does not make it visible to the module
    bool own = false;                   // a visible line of the module's own headers holds it, or no header at all
    bool given = false;                 // `own`, or a header line that an import passes on holds it
    bool seen = false;                  // `own`, or an import's module reads the same record and sees it itself
};

/** What a name, or a tag as `struct tm`, means in a module's C file (spec 2.4). */
struct CMeaning {
    CFound macro;  // the macro in effect after the headers, else a predefined one
    CFound type;   // a typedef
    CFound value;  // a function, variable or enumeration constant
    CFound tag;    // its line; the tag is tag_info
    TagInfo *tag_info = nullptr;
    const CName *replaced = nullptr;  // CDeclarations::replaced of the last line that gives the module the name
    bool in_file = false;  // the C file has it, or clang's own typedefs do; a predefined macro alone does not count
    bool visible = false;  // the module sees something under the key
    bool untold = false;   // visible, but no line that gives it has it here: Cove says nothing
    bool settled = false;  // c_meaning has set each `seen`

    /** The macro that replaces the name where it is written, a function-like one only where it is `called`, or null. */
    const CName *expands(bool called) const {
        return macro.name != nullptr && (called || !macro.name->function_like) ? macro.name : nullptr;
    }

    /** What C reads at a use, as a type if `as_type`: the macro that `expands`, else the typedef or the value. */
    const CFound &reads(bool as_type, bool called) const {
        return expands(called) != nullptr ? macro : as_type ? type : value;
    }

    /** The name reads(as_type, called) finds, or null. */
    const CName *used(bool as_type, bool called) const { return reads(as_type, called).name; }

    /** What the module sees there instead, where C reads a record it does not see; null for none (spec 2.4). */
    const CName *replaced_name(bool as_type, bool called) const;
};

/**
 * What `key`, a name or a tag as `struct tm`, means in `module`'s C file (spec 2.4). Each kind is the first found: in
 * the lines that give the module the name, its own first, its own that hide it, the others, the command line, clang's
 * own typedefs and the predefined macros. Kept, so ask only once CReader::read has ended.
 */
const CMeaning &c_meaning(const Module &module, const std::string &key);

/** What a module passes on under a name, where it is not what this module's C reads there (spec 2.4). */
struct PassedOther {
    const Module *module = nullptr;
    std::optional<CName> name{};  // none when it passes nothing on for this use; two macros' definitions are expanded
    CName read;                   // what this module's C reads
    std::string key;              // the name both stand under: the one used, or one that its macro reads
    bool untold = false;          // the macro's expansion holds `key`; libclang does not tell whether it reads it
};

/**
 * For the C name `path` that `module` uses, the import whose module reads something else under it than `module`'s C
 * does: the one of `m::name`, or, for a bare name that no own header gives, the first of those that give it and read
 * something for this use.
 */
std::optional<PassedOther> passed_other(const Module &module, const NamePath &path, bool as_type, bool called);

/** Whether `module`'s own headers bring `key`; a `__` name only when its import lines list it (spec 2.4). */
bool owns(const Module &module, const std::string &key);

/** Whether `import`'s module passes `key` on, through `line`'s header if given, any for a `__` name (spec 2.2, 2.4). */
bool gives(const Import &import, const std::string &key, const CHeaderLine *line = nullptr);

/** The keys `module` sees, or with `own` those its own headers bring, sorted, each once. */
std::vector<std::string_view> c_keys(const Module &module, bool own);

/**
 * The import of `module` whose header is `line`'s, which makes the line the module's own also where a module below
 * imports the same header and owns the C file's line; null for none (spec 2.4).
 */
const Import *own_import(const Module &module, const CHeaderLine &line);

/**
 * The TagInfo `module`'s C file means by `struct name` (or union, enum), the definition it reads or the tag it only
 * declares; null when its C file declares none (spec 2.4).
 */
TagInfo *c_tag_in(const Module &module, TagKind kind, const std::string &name);

/**
 * The place of the `i`th leaf of an expansion call as the backend prints it, until its question is answered: `i`
 * after a raw newline and a control byte, which no C token holds, so no text the call holds is taken for a leaf (spec
 * 2.4).
 */
std::string expansion_leaf(size_t i);

/** `text` with each expansion_leaf(i) spelled `names[i]`, or `alias` and `i` then `__` where `i` is `kept`. */
std::string spelled_leaves(std::string_view text, const std::vector<std::string> &names, size_t kept = SIZE_MAX,
                           std::string_view alias = "");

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

/** The lines around a piece of printed text that give its names the macros its module has (module_macros, spec 8.5). */
struct MacroGuard {
    std::string save;
    std::string restore;
};

/**
 * The lines that give each name of `piece`'s written_names that a macro of some C file defines the macro its C file
 * has (c_meaning, spec 8.5), around text it prints and `readers`, each a module whose C file reads the text: where a
 * reader's macro is another definition, `#undef` it, then `#define` it again with the piece's definition, if it has
 * one; push each first, and pop each in the result's `restore`. A name whose definition is a predefined macro, the
 * same in every translation unit, is left alone.
 */
MacroGuard module_macros(const Program &program, const Module &piece, const std::vector<const Module *> &readers);

/** Add to `names` the names that each macro among them reaches in the C file of `module`, as close_written_names does. */
void close_names(const Module &module, std::set<std::string> &names);

/** The names that the macro `name` reaches in `module`'s C file, its own included. */
std::set<std::string> names_through(const Module &module, const std::string &name);

/** The key of a C tag in CDeclarations::tags and c_meaning, as TagInfo::name spells it: `struct tm`. */
inline std::string c_tag_key(TagKind kind, const std::string &name) {
    return std::string(tag_keyword(kind)) + " " + name;
}

/**
 * A struct whose size is the array length `length`, which clang computes wherever it knows its value, as of one that
 * reads a `const` object, and rejects anywhere else: a member's length must be constant, and clang takes a `?:` on
 * `__builtin_constant_p` for a constant expression whenever it can fold it without side effects.
 */
inline std::string computed_length_type(const std::string &length) {
    return "struct { char length[__builtin_constant_p(0) ? (" + length + ") : 0]; }";
}

/** What stands before a macro's name in MacroAnswer::references, as a tag's keyword does before a tag's. */
inline constexpr std::string_view MACRO_KEY = "macro ";

/** True for a key that is a tag, `struct tm`. */
inline bool is_tag_key(std::string_view key) {
    return key.find(' ') != key.npos;
}

/** Why libclang made no unit: the error of a header parse, and the problem `CReader::ask` gives every question. */
inline constexpr const char *UNPARSED_FLAGS = "libclang cannot parse C with the build's C flags";

/** clang 20's text of `-Wenum-too-large`, which a warnings question's answer holds as its problem (CReader::ask). */
inline constexpr std::string_view ENUM_TOO_LARGE = "enumeration values exceed range of largest integer";

/** The C that declares `__cove_any__`, whose value clang takes as one of unknown type, keeping its statement. */
inline constexpr std::string_view UNTOLD_VALUE = "struct __cove_untold__ __cove_any__;";

/** clang 20's error for a builtin used without a call, the problem of the C-name question for a builtin (spec 2.4). */
inline constexpr const char *BUILTIN_NOT_CALLED = "builtin functions must be directly called";

/** The name libclang's error `text` finds undeclared; empty for another error. */
std::string undeclared_name(const std::string &text);

/** How clang 20's note on an undeclared C library function starts, before the header it records (report_names). */
inline constexpr std::string_view INCLUDE_HEADER = "include the header <";

/**
 * What any answer of libclang depends on besides its input: the library's path, size and time, which tell one libclang
 * from another without loading it, and the build of cove, by its executable's build ID, or its digest where the linker
 * wrote it none. Empty when either cannot be read.
 */
std::string reader_identity();

/**
 * The size and limits of each type from `bool` to `long double`, as hover shows them after the type's name: `4 bytes,
 * -2,147,483,648 to 2,147,483,647`, as clang has them with `cflags`; empty when libclang cannot parse with them.
 */
std::vector<std::pair<BuiltinKind, std::string>> number_limits(const std::vector<std::string> &cflags);

/** The target triple libclang parses C for with `cflags` (spec 2.7); "" with `problem` set when it cannot. */
std::string c_target(const std::vector<std::string> &cflags, std::string &problem);

/**
 * What libclang says of C written after a module's C file (CReader::ask), from the probes the C holds; each null or
 * empty when the C has no such probe or libclang finds it invalid.
 */
struct MacroAnswer {
    /** `typedef <call> __cove_type__;`: the type a macro call names; one Cove cannot tell where C rejects part of it. */
    const SemType *type = nullptr;

    /** Where a name a call declares is visible: after the call, only in the body of the loop it heads, or neither. */
    enum class Scope : uint8_t { Block, Body, Inner };

    /** A name a call declares: a variable, function, typedef, enumeration constant or tag with a definition. */
    struct Declared {
        std::string name;               // a tag's as its key, `struct foo`
        const SemType *type = nullptr;  // told in a `__cove_stmt__`, as is `constant`
        CKind kind = CKind::Typedef;    // a tag's too
        Scope scope = Scope::Block;
        bool linked = false;            // CName::linked
        std::optional<WideInt> constant{};

        /**
         * In a `__cove_names__`, per argument of the call: `d` when each `name` there is of this declaration, `o` when
         * each is of another, `?` for both, and `-`, as past the end, when libclang tells of none.
         */
        std::string args{};
    };

    /**
     * What a call declares, at any depth, in C's order: `void __cove_names__(void) { { <call>; } { <call>; } … }`, where
     * libclang types nothing, tells the names, and `void __cove_stmt__(void) { { <call>; } }` also their types.
     */
    std::vector<Declared> declares;

    /** In a `__cove_names__`, what takes a statement after the call as body: a loop, or only an `if` or `switch`. */
    enum class Heads : uint8_t { None, Condition, Loop } heads = Heads::None;

    /** A question that is `<call>;` alone: whether the call declares a variable or function at file scope. */
    bool declares_at_file_scope = false;

    /**
     * `void __cove_value__(void) { __typeof__((<call>)) *__cove_result__; }`: the type of the call's value; or, in an
     * initializer question, `T __cove_object__ = <call>;`, the type `T` of the object C lets the call alone initialize.
     */
    const SemType *value = nullptr;

    /** `__typeof__(&(<call>)) *__cove_address__;` in `__cove_value__` is valid: C takes the call's address. */
    bool addressable = false;

    /** How loose the expansion that gives `value` is, each argument taken as one that holds together (POSTFIX_HOLD). */
    char hold = POSTFIX_HOLD;

    /**
     * `__typeof__(char[(<call>) ? 1 : 1]) *__cove_constant__;` in `__cove_value__`: whether the array's length is
     * constant, so that the call is an integer constant expression to C; nullopt where C rejects it.
     */
    std::optional<bool> constant;

    /**
     * `<computed_length_type of !~(<call>)> *__cove_fixed__;` in `__cove_value__` is valid: clang knows the call's
     * value, an integer, and the call has no side effects, so an array of that length has a fixed one so written. For
     * an enumerator's value, `constexpr __auto_type __cove_fixed__ = <value>;`, which C also refuses on overflow.
     */
    bool fixed = false;

    /**
     * `__typeof__((<call>)) __cove_integer__ = (<call>);`: the value libclang computes, within 64 bits, of a `constant`
     * call, or of one that is none but reads only `const` objects with constant initializers and has no `effects`;
     * none where the call's value depends on where it stands, or on more of a Cove object than its type
     * (Checker::constant_answer).
     */
    std::optional<WideInt> integer;

    /** `__typeof__(nullptr) __cove_null__ = (<call>);` in `__cove_value__` is valid: a null pointer constant. */
    bool null_pointer = false;

    /**
     * libclang's first error in the C written after the C file, the returns question's warning aside (falls_off), or
     * a fatal error in any file, after which clang reads no more; read where `value` is null, as a value question's
     * address line has an error whenever the call is no lvalue.
     */
    std::string problem;

    /**
     * The first note libclang attaches to `problem` (clang_getChildDiagnostics), as clang 20's `include the header
     * <string.h> or explicitly provide a declaration for 'memcpy'`; empty for none.
     */
    std::string note;

    /** An error of the question's own C, at its place there, in a macro's argument where that has it. */
    struct Error {
        unsigned line = 0;
        unsigned column = 0;
        std::string text;
        bool warning = false;             // clang's, an error in Cove (CWarnings)
        std::vector<TextRange> ranges{};  // clang's, of a format's finding (Checker::format_findings); else none
    };

    /** Every error of the question's own C, in order. */
    std::vector<Error> errors;

    /** The conditionals question (CReader::decide_lines): `1` at `i` when marker `i` exists, else `0`; else empty. */
    std::string kept;

    /** A role probe's answer (CReader::macro_roles): one role per argument. */
    std::vector<MacroRole> roles;

    /** An expansions question's answer (CReader::macro_uses): each call's expansion, empty for none. */
    std::vector<std::string> expansions;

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

    /**
     * Numbered as `accesses`: how tightly the expansion holds an argument, the tightest of its uses, as PREFIX_HOLD in
     * `(char)x` and NO_HOLD in `(x)` (stand_in_hold).
     */
    std::string holds;

    /** The returns question (CReader::returns): clang warns that control reaches the end of `__cove_returns__`. */
    bool falls_off = false;

    /**
     * The C declarations the call references outside the question's own C, by key (CName::references), and the macros
     * the question's own text expands, each after MACRO_KEY, sorted, which unused imports reads.
     */
    std::vector<std::string> references;

    /** The question's own declarations before the call that it references, by key: the stand-ins of Cove's names. */
    std::vector<std::string> stand_ins;
};

/** A call of `callee` with, for each argument, MARKED, a marker in its place, the name of a macro, or "" for none. */
struct RoleProbe {
    static constexpr const char *MARKED = "@";

    std::string callee;
    std::vector<std::string> pieces;
};

/** The warnings a question wants: none; FALLS_OFF, ENUM_TOO_LARGE and FORMAT_FLAGS; or STRICTER, errors in Cove alone. */
enum class CWarnings : uint8_t { None, Some, Stricter };

/**
 * A question to libclang: C that stands after a module's C file, with all that its answer depends on besides that file,
 * which the caches keep the answer by (question_digest).
 */
struct CQuestion {
    /** What the C asks, which says where its probes stand and what of its MacroAnswer is read. */
    enum class Kind : uint8_t {
        Check,         // whether C takes it: `problem` and `note`, which every kind reads
        Value,         // of a value: the probes in `__cove_value__`
        Statement,     // of a call as a statement in a block of `__cove_stmt__`
        Names,         // what a call declares (ModuleTypeOracle::macro_call)
        FileScope,     // `<call>;`: declares_at_file_scope
        Roles,         // `roles`, of a call of `call`
        Expansions,    // `expansions`
        Returns,       // `falls_off`
        Conditionals,  // `kept`
    };

    Kind kind = Kind::Check;
    std::string text{};
    std::string macros{};           // directives before it, which no line of the answer counts (module_macros)
    std::vector<TagInfo *> tags{};  // the Cove structs, unions and enums the text defines or declares, in its order,
                                    // which the answer's types use in place of a C tag of their C name
    RoleProbe call{};
    bool untold_lengths = false;    // it writes something otherwise than the program has it, as a layout
    CWarnings warnings{};           // clang's that are wanted
    bool lasting = true;            // later runs may read its answer, which rests on no file but the C file's
};

/** The probe that gives a Value or Statement question's `value`, the type `type` spells. */
inline std::string result_probe(const std::string &type) {
    return "{ __typeof__(" + type + ") *__cove_result__; }";
}

/** The question of kind `kind`, Value or Statement, whose probes are `body`, in a function taking `parameters`. */
CQuestion probe_question(CQuestion::Kind kind, const std::string &body, const std::string &parameters = "void",
                         const std::string &head = "");

/**
 * libclang's view of every module's C file for one check: the headers (read), then the questions the parser and the
 * checker ask about macro calls (ask), whose answers the header cache keeps beside what it read (spec 2.4).
 */
class CReader {
public:
    /**
     * @param cflags - the C compiler's flags, so libclang sees the same include directories and macros; flags
     * starting with `-g`, which change only the debug information, are left out, also of the cache keys.
     * @param c_dir - the directory of `cove_types.h`, where a quoted header is searched first, as the C compiler does;
     * the header cache goes there only when `<cache home>/cove/c-headers` (cache_home), which every program and check
     * shares, cannot be made.
     */
    CReader(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir);
    ~CReader();
    CReader(const CReader &) = delete;
    CReader &operator=(const CReader &) = delete;

    /**
     * Read each module's C file through libclang, its `import c` headers and those of the modules it imports, into
     * `program.c_contexts`, `Module::c_context`, `c_file_lines` and `c_exposed` (spec 2.2, 2.4, 2.5), which c_meaning
     * reads, `program.c_macros`, and the tags of `program.types`. What was read is kept in the shared header cache, a
     * section file per C file, which any later run reads instead of the C file while its files have the same text and
     * each name its headers look up finds the same files. With `program.strict_c_visibility`, a source-root module's
     * headers make visible only their own declarations and those of their private files (spec 2.4).
     *
     * @returns false after reporting the libclang errors of the first file that has any.
     */
    bool read();

    /**
     * Parse `module`'s C file, the command line, the headers and the prelude, with `question` after it, once per
     * distinct C file and question in this run and in the cache, and read its probes.
     */
    const MacroAnswer &ask(const Module &module, const CQuestion &question);

    /**
     * libclang's answer whether `module`'s C file knows `name` (spec 2.4): an identifier that no macro names is used in
     * `__typeof__`, which takes a value or a type. clang rejects a builtin there with BUILTIN_NOT_CALLED, and a library
     * function no header declares, as `memcpy`, as an undeclared call. A keyword clang knows as a builtin, as
     * `__builtin_offsetof`, gets the same problem from an `#error`; a macro or another keyword asks nothing.
     *
     * @param header - when not empty, the question comes after `#include "<header>"`, as a new header line would
     * include it; that answer reads files the C file need not read, which the answers cache would not see change, so it
     * is kept for the run only, and the files it includes join `Program::preprocessed_files`, which --watch watches.
     */
    const MacroAnswer &name_question(const Module &module, const std::string &name, const std::string &header = "");

    /** The role of each argument of a call of `probe.callee`, written as is, in `module`'s C file (spec 2.4). */
    const std::vector<MacroRole> &macro_roles(const Module &module, const RoleProbe &probe);

    /**
     * The MacroUse set of each of `names` in `call`, a macro call as the backend prints it, in `module`'s C file (spec
     * 2.4), where expansion_leaf(i) stands for `names[i]`: one question defines an alias of each, a function-like
     * macro whose call expands to a marker and the call of its name, then asks for the expansion of the call with every
     * name spelled and once per name with only its alias kept, each stringized after its arguments' prescan expands
     * it, in the message of a `_Static_assert` that fails, after EXPANSION_TAG and the call's index, which read_answer
     * reads; each call stands at `line`, the line of the C file that holds the call's end, so `__LINE__` expands in
     * each as in the C file, while `__FILE__`, a string, which decides no use, stays the question's. The aliases and
     * the marker are named by a prefix the expansion with every name spelled does not hold, else asked again with a
     * longer one. copy_uses reads each name's copies.
     */
    std::vector<uint8_t> macro_uses(const Module &module, uint32_t line, const std::string &call,
                                    const std::vector<std::string> &names);

    /**
     * Whether the C function `name` of type `function` can return, asked in `module`'s C file (spec 7.9): a call of it
     * with a stand-in per parameter ends a function that returns `int`, and clang warns that control reaches the end
     * exactly when the call can return (MacroAnswer::falls_off), whatever attribute or macro says it does not.
     */
    const MacroAnswer &returns(const Module &module, const std::string &name, const SemType *function);

    /**
     * Ask which lines the conditionals of `module` keep, after its C file, and drop the others (drop_skipped_lines,
     * spec 2.4). Asks nothing for a module without a conditional or an `#error`, and in every run for one that tests
     * for a file or reads `__LINE__` in them, which no cache key holds. Needs `read` first.
     *
     * @returns false after reporting libclang's errors at their places.
     */
    bool decide_lines(Module &module);

    /**
     * What the program's C files looked up, also those that do not compile, for `found`: the number of directories
     * searched, the directories, and the including file's directory and the name of each lookup, separated by tabs.
     */
    std::string lookups() const;

    /**
     * The directories where a file made later may change what the program's C files read although `lookups` does not
     * tell it: those searched, and the files' own, if a file looks up what its text does not tell; else none.
     */
    std::set<std::string> unknown_lookup_dirs() const;

    /** The digest of what `lookups` finds now: the same while each name is found where it was. */
    std::string found(const std::string &lookups);

    /**
     * Read into `text` what an earlier run kept under `key` (keep) for this cove and these C flags; false if it kept
     * nothing, or the header cache is off.
     */
    bool read_kept(const std::string &key, std::string &text) const;

    /** Keep `text` under `key` beside the shared header cache's sections, for read_kept; nothing if that is off. */
    void keep(const std::string &key, const std::string &text);

    /** Free the parses kept for the next question, once few or none come: one asked after this parses its C file anew. */
    void free_parses();

    /**
     * Write the answers file of each C file about which this run asked a new question, beside the shared header cache's
     * sections, and prune that directory when this run wrote to it. The cache only saves time, so a file that cannot be
     * written is skipped without a message.
     */
    void save();

private:
    struct State;
    std::unique_ptr<State> _state;
    Program &_program;
};

} // namespace cove
