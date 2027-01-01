// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "parse/parser.h"
#include "support/diag.h"

// Private to the parser: the Parser class shared by parser.cpp (token cursor, scopes, type-name decisions),
// parse_decl.cpp, parse_stmt.cpp and parse_expr.cpp.

namespace cove {

/** The error for a return type list outside file scope, impls and traits (spec 6.2). */
inline constexpr std::string_view RETURN_LIST_PLACEMENT =
    "a return type list is only allowed on a function declared at file scope or in an impl or trait (spec 6.2)";

/** The error for `??` or `?.` outside a function body, which has no statement to hold their temporaries (spec 4.4). */
inline constexpr std::string_view NULL_SAFE_PLACEMENT =
    "'\?\?' and '?.' can only be used inside a function body, where their temporaries go (spec 4.4)";

/** Where a declaration appears; decides which specifiers are allowed and whether unknown names are types. */
enum class DeclContext : uint8_t {
    TopLevel,
    Block,
    /** The declaration in the first clause of a `for` (C23 6.8.6.4). */
    ForInit,
    Member,
    Param,
    TypeName,
    /** A function definition in an impl block (spec 3.2). */
    Impl,
    /** A function declaration in a trait (spec 3.3). */
    Trait,
};

/** Where `Self` and `self` may appear (spec 3.1). */
enum class SelfScope : uint8_t {
    /** Outside impls and traits: neither. */
    None,
    /** The items of an impl or trait block: `Self` only. */
    Signature,
    /** The body of a static impl function: `Self` only; `self` gets a targeted error. */
    StaticBody,
    /** The body of a method: both. */
    MethodBody,
};

/**
 * Gives a member of the parser `value` while a part of the source is parsed, and the enclosing part's back after it:
 * `_statement_start`, so that the brackets end_line_at_missing counts are always the innermost statement's, and `_depth`.
 */
class Nested {
public:
    Nested(size_t &member, size_t value) : _member(&member), _enclosing(std::exchange(member, value)) {}
    ~Nested() { *_member = _enclosing; }
    Nested(const Nested &) = delete;
    Nested(Nested &&) = delete;
    Nested &operator=(const Nested &) = delete;
    Nested &operator=(Nested &&) = delete;

private:
    size_t *_member;
    size_t _enclosing;
};

/**
 * The most levels of syntax tree around a token (Parser::_depth, spec 7.1): beyond real code, and within what each stage
 * can recurse on the stack `cove` asks for (deepen_stack).
 */
constexpr size_t NESTING_LIMIT = 10'000;

/** Whether a declarator must, must not, or may declare a name. */
enum class DeclaratorMode : uint8_t {
    Named,
    Abstract,
    Either,
};

/** Where an attribute list stands, which decides the attributes it may hold (Parser::parse_attribute). */
enum class AttributePlace : uint8_t {
    Other,
    Parameter,     // before a parameter's type, where `[[exact]]` goes (spec 7.13)
    TypedefName,   // after a typedef's name, where `[[gnu::vector_size]]` goes (spec 7.11)
    Declaration,   // a file-scope or impl declaration's specifiers, where `[[cpu]]` goes (spec 7.18)
};

/** The error for `[[cpu]]` anywhere but before a function definition at file scope or in an impl (spec 7.18). */
constexpr const char *CPU_PLACE_ERROR = "'[[cpu]]' goes before a function definition at file scope or in an impl, as "
                                        "in '[[cpu(\"avx2\")]] void scale(float *v, size_t n)' (spec 7.18)";

/** What a declarator declares: its name (if any) and the attributes written after the name. */
struct DeclaratorName {
    bool typedef_name = false;  // input: the declarator declares a typedef, so its attributes may make a vector type
    Ident name;
    Attributes attrs;

    /** The type parameters written after the name, `max<T>` (spec 8.1). */
    std::vector<TypeParam> type_params;
};

/**
 * One argument of a macro call or an attribute as the C preprocessor splits a call's (C23 6.10.5): the tokens from
 * `begin` up to `end`, its `,` or `)`, indexes into the module's tokens.
 */
struct MacroPiece {
    size_t begin = 0;
    size_t end = 0;
};

/**
 * Recursive-descent parser for the C23 core plus Cove's module syntax, chibicc style.
 *
 * Errors are fatal for the module: they are reported and FatalError is thrown.
 */
class Parser {
public:
    /**
     * @param module - module whose tokens are parsed and whose Ast receives the nodes.
     * @param oracle - file-scope type-name knowledge: before collection the C headers' names and the import qualifiers.
     */
    Parser(Module &module, const TypeOracle &oracle);

    /** Pass 1: parse all top-level declarations, skipping function bodies. */
    void parse_translation_unit();

    /** Pass 2: parse one function body recorded by pass 1; `impl` is the impl that defines it, else null. */
    void parse_function_body(Decl *function, const ImplDecl *impl);

private:
    // parser.cpp: token cursor
    const Token &peek(size_t ahead = 0) const;
    const Token &advance();
    bool at(std::string_view spelling, size_t ahead = 0) const;
    bool at_identifier(size_t ahead = 0) const;
    bool accept(std::string_view spelling);
    const Token &expect(std::string_view spelling, std::string_view context);
    void expect_semicolon(std::string_view context);
    const Loc &previous_loc() const;
    uint32_t previous_end() const;
    Loc previous_end_loc() const;
    void report_missing(const std::string &what);
    void report_unfinished(const std::string &what);
    void end_line_at_missing();
    Ident expect_identifier(std::string_view what);
    Ident expect_declared_name(std::string_view what);
    [[noreturn]] void fail_here(const std::string &message) const;
    void skip_balanced();
    void parse_or_defer(std::string_view closer, std::string_view context, bool comma_ends,
                        const std::function<void(Parser &)> &parse);
    size_t expression_end(std::string_view closer, bool comma_ends) const;
    bool at_declaration_shape(size_t ahead) const;
    bool starts_after_operand(size_t i, bool call_closed) const;
    void reject_unsupported_keyword() const;
    std::string tokens_text(size_t begin, size_t end) const;
    std::optional<std::vector<MacroPiece>> comma_pieces(size_t ahead = 0) const;
    std::vector<std::string> piece_texts() const;
    std::optional<std::vector<MacroPiece>> macro_pieces(const CName &macro) const;
    void parse_macro_arguments(Expr *call, const CName &macro, const std::vector<MacroPiece> &pieces);
    Expr *parse_macro_argument(const MacroPiece &piece, MacroRole role);
    bool parses_as(const std::vector<MacroPiece> &pieces, size_t j, MacroRole role) const;

    // parser.cpp: marks for cove fmt (Module::token_marks)
    void mark(size_t at, TokenRole role);
    void mark_item(size_t at);
    Loc end_signature(bool documented = true);
    void mark_verbatim(size_t begin, size_t end);

    // parser.cpp: scopes and type-name decisions
    void push_scope();
    void pop_scope();
    void declare(const std::string &name, bool is_type);
    void push_type_params(const std::vector<TypeParam> &params);
    size_t path_length(size_t ahead) const;
    bool path_names_type(size_t ahead) const;
    void note_answer(const Loc &loc, std::string_view module, std::string_view name, bool macro, bool called,
                     bool answer) const;
    bool at_type_name_start(size_t ahead) const;
    std::string macro_call_text(size_t ahead) const;
    std::optional<bool> local_is_type(const std::string &name) const;
    const MacroAnswer *macro_answer(size_t ahead) const;
    void declare_call_names(const MacroAnswer *call, std::optional<MacroAnswer::Scope> scope);
    bool at_macro_type(size_t ahead) const;
    bool at_parenthesized_type() const;
    bool at_declaration_start(bool &force_type_name, size_t ahead = 0) const;
    bool starts_statement(size_t first, size_t ahead) const;
    bool at_pointer_declarator(size_t ahead) const;
    bool at_self_type(size_t ahead) const;
    bool at_generic_name(size_t ahead) const;
    size_t angle_list_end(size_t ahead) const;
    bool is_undeclared(size_t ahead) const;
    size_t unknown_generic_end(size_t ahead) const;
    bool at_call_type_args(bool as_value = false) const;
    bool at_generic_head(size_t ahead) const;
    bool at_args_then_scope(size_t ahead) const;
    bool at_lane_count(size_t ahead = 0) const;
    NamePath parse_name_path();
    void continue_name_path(NamePath &path);

    // parser.cpp: attributes
    bool at_attribute_start(size_t ahead = 0) const;
    size_t skip_attribute_tokens(size_t ahead) const;
    Attributes parse_attributes(AttributePlace place = AttributePlace::Other);
    Attribute parse_attribute(AttributePlace place);

    // parse_decl.cpp: declarations
    DeclGroup *parse_top_level_item();
    DeclGroup *parse_declaration(DeclContext ctx, bool force_type_name);
    DeclGroup *parse_directive(bool body);
    DeclGroup *parse_static_assert();
    bool at_c_doc() const;
    void parse_c_doc();
    void finish_named_tag_definition(const DeclGroup *group, const TagDecl *tag);
    void parse_one_declarator(DeclGroup *group, DeclContext ctx);
    [[noreturn]] void reject_declarator_list(const Decl &decl, DeclContext ctx) const;
    size_t declarator_name(size_t ahead) const;
    std::string name_after_comma() const;
    Decl *parse_init_declarator(DeclGroup *group, DeclContext ctx);
    void record_function_body(Decl *decl, DeclContext ctx);

    // parse_decl.cpp: return type lists (spec 6.2)
    Type *parse_return_list();
    void check_return_list_declaration(const DeclGroup &group) const;

    // parse_decl.cpp: impl and trait blocks (spec 3)
    DeclGroup *parse_impl();
    void parse_impl_type(ImplDecl &impl);
    DeclGroup *parse_impl_or_trait_function(DeclContext ctx);
    void parse_items_until_brace(const Loc &loc, const std::string &what, std::vector<DeclGroup *> &items,
                                 const std::function<DeclGroup *()> &parse_item);
    DeclGroup *parse_trait();
    void apply_static(DeclGroup *group);
    void add_self_parameter(Decl *method);

    // parse_decl.cpp: specifiers
    void parse_decl_specifiers(DeclGroup &spec, DeclContext ctx, bool force_type_name);
    void check_specifiers_allowed(const DeclGroup &spec, DeclContext ctx) const;
    bool parse_storage_or_function_specifier(DeclGroup &spec);
    void parse_alignment_specifier(DeclGroup &spec, DeclContext ctx);
    void parse_bitint_width(Type *type);
    Type *parse_explicit_type_specifier(bool force_type_name, DeclContext ctx);
    Type *parse_tag_specifier(DeclContext ctx);
    bool at_enum_body_after_base() const;
    void parse_struct_body(TagDecl *tag);
    DeclGroup *parse_compose_member(const TagDecl &tag);
    void parse_enum_body(TagDecl *tag);
    Type *parse_typeof_specifier();
    Type *parse_atomic_specifier();
    uint8_t parse_type_qualifiers();

    // parse_decl.cpp: declarators, type names, initializers
    Type *parse_declarator(Type *base, DeclaratorMode mode, DeclaratorName &out);
    Type *parse_nested_declarator(Type *base, DeclaratorMode mode, DeclaratorName &out);
    bool at_nested_declarator(DeclaratorMode mode) const;
    Type *parse_declarator_suffix(Type *base);
    Type *parse_array_suffix(Type *base);
    Type *parse_function_suffix(Type *base);
    void parse_parameter_list(Type *function);
    void parse_va_param(Type *function);
    Type *parse_type_name(bool force_type_name);

    // parse_decl.cpp: generics (spec 8)
    std::vector<TypeParam> parse_type_params(bool of_operators = false);
    std::vector<Type *> parse_type_args();
    void close_angle(const char *purpose = "to close the type argument list");
    void check_generic_declaration(const Decl &decl, DeclContext ctx) const;
    void read_cpu_sets(DeclGroup &group, DeclContext ctx);
    void reject_outer_param_names(const Decl &decl, const std::vector<TypeParam> &outer,
                                  const std::string &owner) const;
    void reject_type_defaults(const std::vector<TypeParam> &params) const;
    Initializer *parse_initializer();
    Initializer *parse_initializer_list();
    std::vector<Designator> parse_designators();

    // parse_stmt.cpp
    Stmt *parse_block_item();
    Stmt *parse_statement();
    Stmt *parse_body();
    Stmt *parse_unlabeled_statement();
    Stmt *parse_compound();
    Stmt *parse_defer();
    Stmt *parse_if();
    Stmt *parse_while_or_switch(StmtKind kind);
    Stmt *parse_do_while();
    Stmt *parse_for();
    Stmt *parse_case();
    Stmt *parse_default();
    Stmt *parse_jump();
    Stmt *parse_label();
    Stmt *parse_labeled_body();
    Stmt *parse_expression_statement(bool first_clause = false);
    Expr *parse_parenthesized_condition();

    // parse_stmt.cpp: destructuring declarations (spec 6.3)
    bool at_discard(size_t ahead) const;
    bool at_destructuring_element(size_t ahead) const;
    bool at_discard_before_declaration() const;
    Stmt *parse_destructuring_declaration(const Loc &loc, DeclGroup *first);
    void parse_destructuring_element(Stmt *stmt);
    void add_destructuring_element(Stmt *stmt, DeclGroup *element);
    void check_destructuring_element(const DeclGroup &element) const;

    // parse_expr.cpp
    Expr *finish(Expr *expr) const;
    Expr *parse_expression();
    Expr *parse_assignment();
    Expr *parse_conditional();
    Expr *parse_coalesce();
    Expr *parse_binary(int min_precedence);
    Expr *parse_cast();
    Expr *parse_unary();
    Expr *parse_sizeof();
    Expr *parse_alignof();
    Expr *parse_postfix_tail(Expr *expr, bool call_only = false);
    Expr *end_chain(Expr *expr, Expr *&first_test);
    void throw_away(Expr *expr);
    Expr *parse_call_argument(MacroRole role = {});
    bool parse_argument_name(Expr *call);
    Expr *parse_primary();
    Expr *parse_number();
    Expr *parse_string();
    Expr *parse_compound_literal(Type *type, const Loc &loc);
    Expr *parse_self();

    Ast &_ast;
    const std::vector<Token> &_tokens;
    const std::vector<Token> &_skipped;  // Module::skipped_tokens
    const TypeOracle &_oracle;

    /** The module's token_marks, which the parser fills for cove fmt. */
    std::vector<TokenMark> &_marks;

    /** The module's type_words, which parse_decl_specifiers fills for cove check --index. */
    std::vector<std::pair<size_t, BuiltinKind>> &_type_words;

    /** The module's attribute_arguments, which parse_attribute fills for the unused imports. */
    std::vector<std::pair<size_t, size_t>> &_attribute_arguments;

    /** A test file of a test build, where a qualified name with type arguments may be a value (spec 7.9). */
    const bool _in_test_file;

    /** The module std::ops, whose traits alone may give their type parameters defaults (spec 8.8). */
    const bool _is_std_ops;

    size_t _pos = 0;

    /** The levels of the syntax tree around the cursor, a link of a chain, as `a + b + c`, counting as one. */
    size_t _depth = 0;

    /** The cursor at the last error the parser reported and went on past (report_missing); none before the first. */
    size_t _missing_at = SIZE_MAX;

    /** How many calls' written arguments hold the cursor, where a missing operand does not stop the parser. */
    int _open_calls = 0;

    /** The first token of the statement or declaration being parsed, innermost (Nested). */
    size_t _statement_start = 0;

    /** Where a line ends a statement whose name is not typed yet (end_line_at_missing); none when SIZE_MAX. */
    size_t _line_end = SIZE_MAX;

    /** The `;` peek gives at `_line_end`, placed at the token there, which the parser reads after it. */
    Token _line_end_token;

    /** Innermost last. Maps each declared name to whether it is a type name. */
    std::vector<std::unordered_map<std::string, bool>> _scopes;

    /** Where `Self` and `self` are allowed at the cursor (spec 3.1). */
    SelfScope _self_scope = SelfScope::None;

    /** The impl whose items are being parsed, or null. */
    const ImplDecl *_impl = nullptr;

    /** The trait whose items are being parsed, or null. */
    const TraitDecl *_trait = nullptr;

    /** True between the two halves of a `>>` that closes two type argument lists: the first `>` is consumed. */
    bool _split_greater = false;

    /** True in the pass-2 parser of a function body, where `??` and `?.` are allowed (spec 4.4). */
    bool _in_body = false;

    /** This is parses_as's copy, in which no argument is tried again, so that nested calls are not tried 2^n times. */
    bool _trial = false;

    /** True in a parser that knows every module's type names: pass 2's, for a body or a deferred expression. */
    bool _types_known = false;
};

} // namespace cove
