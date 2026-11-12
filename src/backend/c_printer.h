#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "parse/ast.h"

// Formats AST fragments as C source. Names are printed with the spellings name resolution assigned, so the output
// refers to mangled symbols, member accesses apply the auto-deref and the composed-field path the type checker
// recorded, and calls of impl functions print the function's C name and the receiver the type checker recorded;
// everything else is reproduced as written.

namespace cove {

/** Spaces per indentation level in generated C. Purely cosmetic; 4 matches the style of the Cove docs. */
inline constexpr int INDENT_WIDTH = 4;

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

    const std::string &text() const;

private:
    std::string _out;
    uint32_t _line = 1;
    const SourceFile *_file = nullptr;
};

/** `[[a, b(1)]]` for the attributes C should see, or empty. Cove's own attributes are dropped. */
std::string attributes_text(const Attributes &attrs);

/** The name a declaration is emitted under: its symbol's C name, else the name as written. */
std::string decl_name(const Decl &decl);

/** Qualifier keywords, each followed by a space. */
std::string qualifiers_text(uint8_t quals);

/** A base type as declaration specifiers, including a struct/union/enum body if it has one. */
std::string base_type_text(const Type *base, int indent);

/** The declarator part of a declaration of `inner` with type `type`, stopping at the base type. */
std::string declarator_text(const Type *type, const std::string &inner);

/** A complete declaration of `name` (empty for a type name) with type `type`, without storage class. */
std::string type_text(const Type *type, const std::string &name);

/** The C type a function with a return type list returns, `struct <C name>__ret` (spec 7.4). */
std::string results_struct_type(const Decl &function);

/**
 * The definition of a function's results struct, `struct f__ret { int _0; struct Error _1; };` (spec 7.4); empty for a
 * function without a return type list.
 */
std::string results_struct_definition(const Decl &function);

/** A function's return type as declaration specifiers: its results struct, or its group's base type. */
std::string function_base_text(const Decl &function);

/** Storage class, function specifiers, alignment and attributes of a group, each followed by a space. */
std::string storage_text(const DeclGroup &group);

std::string expr_text(const Expr *expr);
std::string initializer_text(const Initializer *init);

/** A non-function declaration group (or static assertion / directive) as C, ending in `;`. */
std::string group_text(const DeclGroup &group, int indent);

/** Emit a function definition, with `#line` mapping for its body. */
void emit_function_definition(CWriter &out, const DeclGroup &group, const Decl &decl);

/** Emit one statement, starting at the beginning of a line. */
void emit_statement(CWriter &out, const Stmt *stmt, int indent);

} // namespace cove
