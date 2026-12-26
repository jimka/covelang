// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "parse/ast.h"

// Formats AST fragments as C source. Names are printed with the spellings name resolution assigned, so the output
// refers to mangled symbols, member accesses apply the auto-deref and the composed-field path the type checker
// recorded, and calls of impl functions print the function's C name and the receiver the type checker recorded;
// everything else is reproduced as written.

namespace cove {

/**
 * A line mark: printed before text that comes from `loc`, so that the CWriter writing the text pads it with newlines
 * to `loc`'s line, or writes a `#line` for it where it goes back. Empty for a location with no file.
 */
std::string line_mark(const Loc &loc);

/**
 * `text`, a macro call from its name to its `)`, with each line mark a forward mark, which only pads forwards: C leaves
 * a `#line` in a macro's arguments undefined, and none may stand between the name and its `(`.
 */
std::string forward_marks(std::string text);

/** `text` without its line marks, for text printed away from its source: its marks would pad the wrong place. */
std::string without_marks(std::string_view text);

/** Indentation for nesting depth `indent`. */
std::string pad(int indent);

/**
 * Accumulates generated C and keeps it mapped to Cove source with `#line` directives (spec 7.4).
 *
 * The writer counts the lines it emits, so it only emits a directive when the next line would otherwise be
 * attributed to the wrong source line.
 */
class CWriter {
public:
    /** Append text. */
    void write(std::string_view text);

    /** Make the next output line map to `loc`. Must be called at the start of a line. */
    void sync(const Loc &loc);

    /** Forget the mapped line, so the next sync writes a `#line`: the preprocessor ignores those in a skipped group. */
    void forget();

    const std::string &text() const;

    /** The line of the source the next output maps to. */
    uint32_t line() const { return _line; }

private:
    std::string _out;
    uint32_t _line = 1;
    const SourceFile *_file = nullptr;
};

/** The name a declaration is emitted under: its symbol's C name, else the name as written. */
std::string decl_name(const Decl &decl);

/** The declarator of `decl` under its C name, followed by its C attributes. */
std::string named_declarator_text(const Decl &decl);

/** The declarator part of a declaration of `inner` with type `type`, stopping at the base type. */
std::string declarator_text(const Type *type, const std::string &inner);

/** A complete declaration of `name` (empty for a type name) with type `type`, without storage class. */
std::string type_text(const Type *type, const std::string &name);

/**
 * The C type a function with a return type list returns, `struct <C name>__ret`, or `struct <copy name>__ret` while a
 * copy of a generic function prints (spec 7.4, 8.5).
 */
std::string results_struct_type(const Decl &function);

/**
 * The definition of a function's results struct, `struct f__ret { int _0; struct Error _1; };` (spec 7.4); empty for a
 * function without a return type list.
 */
std::string results_struct_definition(const Decl &function);

/**
 * A function's return type as declaration specifiers: its results struct, or its group's base type, in a generic copy
 * `typeof_unqual(…)` of a result `T` whose argument is qualified (spec 8.5).
 */
std::string function_base_text(const Decl &function);

/**
 * What an always-inline copy's name appends to its function's or generic copy's C name (spec 7.5), as `__inline__` an
 * inline copy's. Generated names end in two underscores after a letter, which no Cove name or mangled symbol can (spec
 * 7.4).
 */
constexpr const char *ALWAYS_INLINE_SUFFIX = "__always_inline__";

/** The name of `function`'s inline copy, `<C name>__inline__`, or its always-inline copy, `<C name>__always_inline__`. */
std::string inline_copy_name(const Symbol &function, bool always);

/**
 * `[[attrs]] <specifiers><result> <name>(<params>)`: a function's head under `name`, with its group's and
 * declarator's C attributes and the specifiers after the attributes.
 */
std::string function_head(const Decl &function, std::string_view specifiers, const std::string &name);

/** The head of a copy: `[[maybe_unused]]`, or `[[gnu::always_inline, maybe_unused]]`, then `static inline` (spec 7.5). */
std::string inline_copy_head(const Decl &function, bool always);

/**
 * The head of one copy of a generic function under its C name `name` (spec 8.5): `[[maybe_unused]] static …`,
 * `static inline` for a generic written `inline`, or, when `always`, an always-inline copy's attributes and
 * `static inline` (spec 7.5).
 */
std::string generic_copy_head(const Decl &function, const std::string &name, bool always);

/** The members of a struct or union body, one declaration per line, indented `indent` levels. */
std::string members_text(const TagDecl *tag, int indent);

/** The name of a function's va_list variant, `<C name>__va__` (spec 7.6). */
std::string va_variant_name(const Symbol &function);

/**
 * The head of `function`'s va_list variant (spec 7.6): its head under va_variant_name, with
 * `[[maybe_unused]] va_list <name>` in place of `...` and the attributes adjusted for a va_list.
 */
std::string va_variant_head(const Decl &function, std::string_view specifiers);

/**
 * Storage class, function specifiers, alignment and attributes of a group, each followed by a space; `inline` only if
 * `with_inline`.
 */
std::string storage_text(const DeclGroup &group, bool with_inline = true);

/** storage_text without the attributes, for function_head, which prints them itself. */
std::string storage_specifiers(const DeclGroup &group, bool with_inline);

/** The attributes of a copy: `[[maybe_unused]]`, or `[[gnu::always_inline, maybe_unused]]` when `always` (spec 7.5). */
std::string copy_attributes(bool always);

/** What the generated C says of one `[[cpu]]` set, as `avx2,bmi2` (spec 7.18). */
struct CpuSetText {
    std::string target;     // gnu::target("avx2,bmi2"), a level as arch=x86-64-v3
    std::string test;       // __builtin_cpu_supports("avx2") && __builtin_cpu_supports("bmi2")
    std::string condition;  // when its copy is compiled: on x86-64, run-time choice on, the flags lacking the set
};

/** The texts of `set`, one of a Decl's cpu_sets. */
CpuSetText cpu_set_text(const std::string &set);

/**
 * The C name of `function`'s copy for its set `set`, `<C name>__cpu_avx2_bmi2__`, or for the build's flags,
 * `<C name>__cpu__`, when `set` is the set count; its header copy's, `<C name>__cpu_avx2_bmi2__inline__`, when
 * `header_copy` (spec 7.18).
 */
std::string cpu_copy_name(const Decl &function, size_t set, bool header_copy);

/**
 * The set of `callee`, a function, whose copy a call in the copy being printed goes straight to: where that copy
 * already proves the choice the callee's chooser would make (spec 7.18); none for any other call.
 */
std::optional<size_t> cpu_direct_set(const Decl &callee);

/**
 * The C name a call of `function`, not generic, calls: in a copy of a `[[cpu]]` function the copy that cpu_direct_set
 * gives (spec 7.18), else its always-inline copy when `always_inline`, or its inline copy when it has one (spec 7.5).
 */
std::string function_name(const Symbol &function, bool always_inline);

/** The C of `expr`, lowered; `__func__` and gcc's names of the function give its Cove name (spec 7.4). */
std::string expr_text(const Expr *expr);

/**
 * `object`, a slice of type `from`, read as the slice `to` of its element type with qualifiers added, through a union
 * of the two (spec 7.14; C23 6.2.5, 6.5.3.4).
 */
std::string slice_union_text(const SemType *from, const SemType *to, const std::string &object);

/**
 * The C spelling of a resolved name: a module-level symbol's mangled name, except for a trait, which has none and
 * prints as written; a C struct an impl names prints as its C spelling (spec 3.7); anything else prints as written.
 *
 * @param as_type - the name is used as a type name, so a struct, union or enum, module-level or block-scope, gets its
 * keyword in front.
 */
std::string name_text(const NamePath &path, bool as_type);

/**
 * The call of `callee` with `function`'s parameters, returned as `function` returns: the result struct of a function
 * with several results rebuilt as `function`'s (spec 7.4), and `return;` after the call for a `void` function.
 */
std::string forwarded_return_text(const Decl &function, const std::string &callee);

/** A name as an expression: name_text, or through its hook when it names a mocked C function or binding (spec 7.9). */
std::string use_text(const NamePath &path);

/** The test of the hook that starts a mocked Cove function's definition `function`, or "" (spec 7.9). */
std::string hook_prologue(const Decl &function);

/**
 * A call of std::test's mock (`mocks`) or unmock: the hook set or cleared, or where mocks have no hooks, the fake
 * checked and the test skipped (spec 7.9).
 */
std::string mock_text(const Expr &call, bool mocks);

/** The declarations of the temporaries `exprs` need (spec 7.4), each `[[maybe_unused]] typeof_unqual(<value>) <name>; `. */
std::string temporary_declarations(const std::vector<const Expr *> &exprs);

/** A non-function declaration group (or static assertion / directive) as C, ending in `;`. */
std::string group_text(const DeclGroup &group, int indent);

/**
 * The declaration of `group`, a typedef its types header declares ahead (spec 7.4), without its tag's body:
 * `typedef struct main__Me main__Me;`, `typedef struct main__Item *main__ItemPtr;`, `typedef main__Me main__Me2;`.
 */
std::string typedef_ahead_text(const DeclGroup &group);

/**
 * Emit a function definition under `head`, everything before its body, with `#line` mapping for its body, and list it
 * in the names file under `c_name`, the C name `head` prints.
 */
void emit_function_definition(CWriter &out, const Decl &function, const std::string &head, const std::string &c_name);

/** List the definition of `function` printed as `c_name` in the names file, with its Cove name and definition line. */
void note_function_name(const Decl &function, const std::string &c_name);

} // namespace cove
