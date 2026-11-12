#include <algorithm>
#include <array>
#include <initializer_list>
#include <optional>
#include <utility>

#include "parse/parser_internal.h"
#include "support/diag.h"

namespace cove {

namespace {

/**
 * Counts builtin type-specifier keywords.
 *
 * C lets them appear in any order and mixed with other specifiers (`long const unsigned long int`), so they are
 * counted first and resolved to one BuiltinKind at the end.
 */
class BuiltinSpecifiers {
public:
    bool empty() const {
        return _total == 0;
    }

    /** Count `keyword` if it is a builtin type specifier; return false otherwise. */
    bool add(std::string_view keyword) {
        for (const auto &[spelling, slot] : KEYWORD_SLOTS) {
            if (spelling == keyword) {
                _count[slot]++;
                _total++;

                return true;
            }
        }

        return false;
    }

    /** The builtin type the counted keywords spell, or nullopt for an invalid combination. */
    std::optional<BuiltinKind> resolve() const {
        if (has_duplicates() || count(SIGNED) + count(UNSIGNED) > 1 || count(IMAGINARY) > 0) {
            return std::nullopt;
        }

        if (std::optional<BuiltinKind> kind = resolve_non_integer()) {
            return kind;
        }

        return resolve_integer();
    }

private:
    enum Slot : uint8_t {
        VOID,
        BOOL,
        CHAR,
        SHORT,
        INT,
        LONG,
        FLOAT,
        DOUBLE,
        SIGNED,
        UNSIGNED,
        COMPLEX,
        IMAGINARY,
        DECIMAL32,
        DECIMAL64,
        DECIMAL128,
        BITINT,
        SLOT_COUNT,
    };

    static constexpr std::array<std::pair<std::string_view, Slot>, 17> KEYWORD_SLOTS = {{
        {"void", VOID},           {"bool", BOOL},           {"_Bool", BOOL},          {"char", CHAR},
        {"short", SHORT},         {"int", INT},             {"long", LONG},           {"float", FLOAT},
        {"double", DOUBLE},       {"signed", SIGNED},       {"unsigned", UNSIGNED},   {"_Complex", COMPLEX},
        {"_Imaginary", IMAGINARY}, {"_Decimal32", DECIMAL32}, {"_Decimal64", DECIMAL64},
        {"_Decimal128", DECIMAL128}, {"_BitInt", BITINT},
    }};

    int count(Slot slot) const {
        return _count[slot];
    }

    /** Every keyword may appear once, except `long`, which may appear twice (`long long`). */
    bool has_duplicates() const {
        for (int slot = 0; slot < SLOT_COUNT; slot++) {
            if (_count[static_cast<size_t>(slot)] > (slot == LONG ? 2 : 1)) {
                return true;
            }
        }

        return false;
    }

    /** True if only slots in `allowed` are non-zero. */
    bool only(std::initializer_list<Slot> allowed) const {
        int allowed_total = 0;

        for (Slot slot : allowed) {
            allowed_total += count(slot);
        }

        return allowed_total == _total;
    }

    bool is_unsigned() const {
        return count(UNSIGNED) > 0;
    }

    std::optional<BuiltinKind> invalid_unless(bool valid, BuiltinKind kind) const {
        return valid ? std::optional<BuiltinKind>(kind) : std::nullopt;
    }

    /** Resolve combinations whose core keyword is not an integer one; nullopt if there is none. */
    std::optional<BuiltinKind> resolve_non_integer() const {
        if (count(VOID) > 0) {
            return invalid_unless(only({VOID}), BuiltinKind::Void);
        }

        if (count(BOOL) > 0) {
            return invalid_unless(only({BOOL}), BuiltinKind::Bool);
        }

        if (count(DECIMAL32) + count(DECIMAL64) + count(DECIMAL128) > 0) {
            BuiltinKind kind = count(DECIMAL32) > 0   ? BuiltinKind::Decimal32
                               : count(DECIMAL64) > 0 ? BuiltinKind::Decimal64
                                                      : BuiltinKind::Decimal128;

            return invalid_unless(_total == 1, kind);
        }

        if (count(FLOAT) > 0) {
            return invalid_unless(only({FLOAT, COMPLEX}), count(COMPLEX) > 0 ? BuiltinKind::FloatComplex : BuiltinKind::Float);
        }

        if (count(DOUBLE) > 0) {
            return resolve_double();
        }

        return std::nullopt;
    }

    std::optional<BuiltinKind> resolve_double() const {
        bool is_long = count(LONG) > 0;
        bool is_complex = count(COMPLEX) > 0;
        BuiltinKind real = is_long ? BuiltinKind::LongDouble : BuiltinKind::Double;
        BuiltinKind complex = is_long ? BuiltinKind::LongDoubleComplex : BuiltinKind::DoubleComplex;

        return invalid_unless(only({DOUBLE, LONG, COMPLEX}) && count(LONG) <= 1, is_complex ? complex : real);
    }

    std::optional<BuiltinKind> resolve_integer() const {
        if (count(COMPLEX) > 0) {
            return std::nullopt;
        }

        if (count(CHAR) > 0) {
            BuiltinKind kind = count(SIGNED) > 0 ? BuiltinKind::SignedChar
                               : is_unsigned()   ? BuiltinKind::UnsignedChar
                                                 : BuiltinKind::Char;

            return invalid_unless(only({CHAR, SIGNED, UNSIGNED}), kind);
        }

        if (count(BITINT) > 0) {
            return invalid_unless(only({BITINT, SIGNED, UNSIGNED}),
                                  is_unsigned() ? BuiltinKind::UnsignedBitInt : BuiltinKind::BitInt);
        }

        if (count(SHORT) > 0) {
            return invalid_unless(only({SHORT, INT, SIGNED, UNSIGNED}),
                                  is_unsigned() ? BuiltinKind::UnsignedShort : BuiltinKind::Short);
        }

        if (!only({LONG, INT, SIGNED, UNSIGNED})) {
            return std::nullopt;
        }

        if (count(LONG) == 2) {
            return is_unsigned() ? BuiltinKind::UnsignedLongLong : BuiltinKind::LongLong;
        }

        if (count(LONG) == 1) {
            return is_unsigned() ? BuiltinKind::UnsignedLong : BuiltinKind::Long;
        }

        return is_unsigned() ? BuiltinKind::UnsignedInt : BuiltinKind::Int;
    }

    std::array<int, SLOT_COUNT> _count{};
    int _total = 0;
};

constexpr std::array<std::pair<std::string_view, uint8_t>, 8> STORAGE_KEYWORDS = {{
    {"typedef", STORAGE_TYPEDEF},
    {"extern", STORAGE_EXTERN},
    {"static", STORAGE_STATIC},
    {"auto", STORAGE_AUTO},
    {"register", STORAGE_REGISTER},
    {"thread_local", STORAGE_THREAD_LOCAL},
    {"_Thread_local", STORAGE_THREAD_LOCAL},
    {"constexpr", STORAGE_CONSTEXPR},
}};

/** The qualifier bit a keyword sets, or 0. */
uint8_t qualifier_bit(const Token &tok) {
    if (tok.is("const")) {
        return QUAL_CONST;
    }

    if (tok.is("volatile")) {
        return QUAL_VOLATILE;
    }

    if (tok.is("restrict")) {
        return QUAL_RESTRICT;
    }

    return tok.is("_Atomic") ? QUAL_ATOMIC : 0;
}

TagKind tag_kind_of(std::string_view keyword) {
    return keyword == "union" ? TagKind::Union : keyword == "enum" ? TagKind::Enum : TagKind::Struct;
}

void append(Attributes &to, Attributes from) {
    to.insert(to.end(), std::make_move_iterator(from.begin()), std::make_move_iterator(from.end()));
}

/**
 * True where a `(` in declaration specifiers starts a return type list (spec 6.2): file scope, impls and traits. At
 * block scope a declaration cannot start with `(`, which is a cast or an expression there.
 */
bool allows_return_list(DeclContext ctx) {
    return ctx == DeclContext::TopLevel || ctx == DeclContext::Impl || ctx == DeclContext::Trait;
}

} // namespace

DeclGroup *Parser::parse_top_level_item() {
    if (peek().kind == TokenKind::Directive) {
        return parse_directive();
    }

    // Stray semicolons at file scope, such as after a function body, are harmless.
    if (accept(";")) {
        return nullptr;
    }

    if (at("impl")) {
        return parse_impl();
    }

    if (at("trait")) {
        return parse_trait();
    }

    reject_unsupported_keyword();

    return parse_declaration(DeclContext::TopLevel, true);
}

/**
 * Parse one declaration, including its terminating `;` or function body.
 *
 * @param force_type_name - treat an unknown identifier where a type is required as a type name.
 */
DeclGroup *Parser::parse_declaration(DeclContext ctx, bool force_type_name) {
    if (at("static_assert") || at("_Static_assert")) {
        return parse_static_assert();
    }

    DeclSpec spec = parse_decl_specifiers(ctx, force_type_name);
    DeclGroup *group = make_group(spec);
    TagDecl *tag = group->defined_tag();

    if (tag != nullptr && tag->has_name()) {
        finish_named_tag_definition(group, tag);

        return group;
    }

    if (accept(";")) {
        if (group->base->kind != TypeKind::Tag) {
            fail(group->loc, "declaration declares nothing");
        }

        return group;
    }

    parse_one_declarator(group, ctx);

    if (group->base->kind == TypeKind::Results) {
        check_return_list_declaration(*group);
    }

    return group;
}

/** Parse a preprocessor line. Directives are passed through to the generated C, except `#include` of Cove files. */
DeclGroup *Parser::parse_directive() {
    const Token &tok = advance();
    std::string_view text = tok.text;
    size_t name_begin = text.find_first_not_of(" \t", 1);
    bool is_include = name_begin != std::string_view::npos && text.substr(name_begin, 7) == "include";

    if (is_include && (text.find(".cove\"") != std::string_view::npos || text.find(".cove>") != std::string_view::npos)) {
        fail(tok.loc, "#include of a .cove file is not allowed; use import (spec 2.4)");
    }

    DeclGroup *group = _ast.new_group(GroupKind::Directive, tok.loc);
    group->directive = std::string(text);

    return group;
}

DeclGroup *Parser::parse_static_assert() {
    DeclGroup *group = _ast.new_group(GroupKind::StaticAssert, advance().loc);
    expect("(", "after static_assert");
    group->assert_cond = parse_conditional();

    if (accept(",")) {
        if (peek().kind != TokenKind::StringLiteral) {
            fail_here("expected a string literal as the static_assert message");
        }

        group->assert_message = parse_string();
    }

    expect(")", "to close static_assert");
    expect(";", "after static_assert");

    return group;
}

DeclGroup *Parser::make_group(const DeclSpec &spec) {
    DeclGroup *group = _ast.new_group(GroupKind::Declarations, spec.loc);
    group->attrs = spec.attrs;
    group->storage = spec.storage;
    group->is_inline = spec.is_inline;
    group->is_noreturn = spec.is_noreturn;
    group->align_type = spec.align_type;
    group->align_expr = spec.align_expr;
    group->base = spec.base;

    return group;
}

/**
 * Finish a declaration whose specifiers define a named struct, union or enum.
 *
 * The definition ends at its closing brace (spec 7.2). A trailing `;` is accepted; declarators are not. Declarators on
 * the same line as the brace are the C habit `struct A { ... } a;`, so they get a targeted error. Anything on a later
 * line starts the next declaration or statement.
 */
void Parser::finish_named_tag_definition(const DeclGroup *group, const TagDecl *tag) {
    std::string keyword(tag_keyword(tag->kind));
    std::string name = tag->name.spelling();

    if ((group->storage & STORAGE_TYPEDEF) != 0) {
        fail(group->loc, "a named " + keyword + " definition ends at its closing brace, so it cannot be typedef'd "
                         "in place (spec 7.2); '" + name + "' is already a type name, or write 'typedef " + keyword +
                         " " + name + " Alias;' separately");
    }

    const Token &next = peek();
    bool same_line = next.loc.line == tag->body_end.line;

    if (same_line && (next.kind == TokenKind::Identifier || next.is("*"))) {
        fail(next.loc, "a named " + keyword + " definition cannot be followed by declarators (spec 7.2); declare '" +
                           std::string(next.text) + "' in a separate declaration");
    }

    accept(";");
}

/**
 * Parse the one declarator of a declaration and its terminating `;`, or its function body.
 *
 * Cove has no declaration lists (spec 7.3), so a `,` after the declarator is an error, except at block scope before
 * another element of a destructuring declaration (spec 6.3): there the `,` is left for Parser::parse_block_item.
 */
void Parser::parse_one_declarator(DeclGroup *group, DeclContext ctx) {
    Decl *decl = parse_init_declarator(group, ctx);
    group->decls.push_back(decl);

    if (decl->has_body) {
        return;
    }

    if (at(",")) {
        // At block scope a `,` before another element starts a destructuring declaration, which
        // Parser::parse_block_item finishes (spec 6.3).
        // `int a, T;` with a typedef `T` is a declaration list, not an element that declares nothing.
        if (ctx == DeclContext::Block && at_destructuring_element(1) && !at(";", 2)) {
            return;
        }

        reject_declarator_list(ctx);
    }

    expect(";", "after declaration");
}

/**
 * Reject the `,` at the cursor, which would start a second declarator (spec 7.3).
 *
 * @param ctx - where the declaration appears; in the first clause of a `for`, the hint says to declare the other
 * names before the loop, since the clause holds only one declaration.
 */
void Parser::reject_declarator_list(DeclContext ctx) const {
    std::string name = name_after_comma();
    bool in_for = ctx == DeclContext::ForInit;
    std::string what = !name.empty() ? "'" + name + "'" : in_for ? "the other names" : "each name";
    std::string where = in_for ? " before the loop" : " in a separate declaration";

    fail_here("a declaration declares only one name in Cove (spec 7.3); declare " + what + where);
}

/** The name declared by the declarator after the `,` at the cursor, or empty if there is none to quote. */
std::string Parser::name_after_comma() const {
    size_t ahead = 1;

    while (at("*", ahead) || at("(", ahead) || qualifier_bit(peek(ahead)) != 0) {
        ahead++;
    }

    return at_identifier(ahead) ? std::string(peek(ahead).text) : "";
}

Decl *Parser::parse_init_declarator(DeclGroup *group, DeclContext ctx) {
    DeclaratorName name;
    Decl *decl = _ast.new_decl();
    decl->group = group;
    decl->type = parse_declarator(group->base, ctx == DeclContext::Member ? DeclaratorMode::Either : DeclaratorMode::Named, name);
    decl->name = name.name;
    decl->attrs = name.attrs;

    if (ctx == DeclContext::Member) {
        if (accept(":")) {
            decl->bit_width = parse_conditional();
        } else if (!name.present) {
            fail_here("expected a member name, found " + std::string(peek().text));
        }

        return decl;
    }

    // Impl and trait function names are not file-scope names: calls find them through a type (spec 3.4).
    if (ctx != DeclContext::Impl && ctx != DeclContext::Trait) {
        declare(decl->name.name, (group->storage & STORAGE_TYPEDEF) != 0);
    }

    if (decl->is_function() && at("{")) {
        record_function_body(decl, ctx);
    } else if (accept("=")) {
        decl->init = parse_initializer();
    }

    return decl;
}

/** Record a function body's token range for pass 2 and skip over it. */
void Parser::record_function_body(Decl *decl, DeclContext ctx) {
    if (ctx == DeclContext::Trait) {
        fail_here("trait functions cannot have a body; v0 has no default method bodies (spec 3.3)");
    }

    if (ctx != DeclContext::TopLevel && ctx != DeclContext::Impl) {
        fail_here("function definitions are only allowed at file scope");
    }

    if ((decl->group->storage & STORAGE_TYPEDEF) != 0) {
        fail_here("unexpected function body");
    }

    decl->has_body = true;
    decl->body_begin = _pos;
    skip_balanced();
    decl->body_end = _pos;
}

/** Parse `impl T { ... }` or `impl Tr for T { ... }` (spec 3.2, 3.3); the block ends at its `}` (spec 7.2). */
DeclGroup *Parser::parse_impl() {
    Loc loc = advance().loc;
    ImplDecl *impl = _ast.new_impl(loc);
    NamePath first = parse_name_path();

    if (accept("for")) {
        impl->trait = std::move(first);
        impl->target = parse_name_path();
    } else {
        impl->target = std::move(first);
    }

    expect("{", "to open the impl block");
    _self_scope = SelfScope::Signature;

    while (!at("}")) {
        if (peek().kind == TokenKind::Eof) {
            fail(loc, "impl block is never closed");
        }

        if (peek().kind == TokenKind::Directive) {
            impl->items.push_back(parse_directive());
        } else if (!accept(";")) {
            impl->items.push_back(parse_impl_function(impl));
        }
    }

    advance();
    accept(";");
    _self_scope = SelfScope::None;

    DeclGroup *group = _ast.new_group(GroupKind::Impl, loc);
    group->impl = impl;

    return group;
}

/** Parse one function definition inside an impl block. */
DeclGroup *Parser::parse_impl_function(ImplDecl *impl) {
    DeclGroup *group = parse_declaration(DeclContext::Impl, true);
    bool one_function = group->kind == GroupKind::Declarations && group->decls.size() == 1 &&
                        group->decls[0]->is_function() && group->decls[0]->init == nullptr;

    if (!one_function) {
        fail(group->loc, "an impl block can only contain function definitions (spec 3.2)");
    }

    Decl *decl = group->decls[0];

    if (!decl->has_body) {
        fail(decl->name.loc, "'" + decl->name.name + "' in an impl block needs a body (spec 3.2)");
    }

    decl->impl = impl;
    apply_static(group);

    return group;
}

/** Parse `trait Tr { ... }` (spec 3.3); the block ends at its `}` (spec 7.2). */
DeclGroup *Parser::parse_trait() {
    Loc loc = advance().loc;
    TraitDecl *trait = _ast.new_trait(loc);
    trait->name = expect_identifier("a trait name");
    expect("{", "to open the trait");
    _self_scope = SelfScope::Signature;

    while (!at("}")) {
        if (peek().kind == TokenKind::Eof) {
            fail(loc, "trait is never closed");
        }

        if (peek().kind == TokenKind::Directive) {
            trait->items.push_back(parse_directive());
        } else if (!accept(";")) {
            trait->items.push_back(parse_trait_function());
        }
    }

    advance();
    accept(";");
    _self_scope = SelfScope::None;

    DeclGroup *group = _ast.new_group(GroupKind::Trait, loc);
    group->trait = trait;

    return group;
}

/** Parse one group of function declarations inside a trait. */
DeclGroup *Parser::parse_trait_function() {
    DeclGroup *group = parse_declaration(DeclContext::Trait, true);
    bool only_functions = group->kind == GroupKind::Declarations && !group->decls.empty() &&
                          std::all_of(group->decls.begin(), group->decls.end(),
                                      [](const Decl *decl) { return decl->is_function() && decl->init == nullptr; });

    if (!only_functions) {
        fail(group->loc, "a trait can only contain function declarations (spec 3.3)");
    }

    apply_static(group);

    return group;
}

/**
 * Inside impls and traits `static` means only "no self" (spec 3.1): methods get the generated `self` parameter, and
 * the storage class is dropped, because impl functions are never module-private.
 */
void Parser::apply_static(DeclGroup *group) {
    bool is_static = (group->storage & STORAGE_STATIC) != 0;
    group->storage = static_cast<uint8_t>(group->storage & ~STORAGE_STATIC);

    for (Decl *decl : group->decls) {
        decl->has_self = !is_static;

        if (decl->has_self) {
            add_self_parameter(decl);
        }
    }
}

/** Insert `Self *self` as the method's first parameter (spec 3.1). */
void Parser::add_self_parameter(Decl *method) {
    Loc loc = method->name.loc;
    Type *self_type = _ast.new_type(TypeKind::Named, loc);
    self_type->name.segments.push_back(Ident{"Self", loc});

    Type *pointer = _ast.new_type(TypeKind::Pointer, loc);
    pointer->base = self_type;

    Param self;
    self.name = Ident{"self", loc};
    self.type = pointer;

    std::vector<Param> &params = method->type->params;
    params.insert(params.begin(), std::move(self));
}

/**
 * Parse declaration specifiers: storage classes, qualifiers, attributes, alignment and exactly one type.
 *
 * @param force_type_name - accept an unknown identifier as the type name if no type has been seen yet.
 */
DeclSpec Parser::parse_decl_specifiers(DeclContext ctx, bool force_type_name) {
    DeclSpec spec;
    spec.loc = peek().loc;
    BuiltinSpecifiers builtins;
    Type *explicit_type = nullptr;
    Expr *bitint_width = nullptr;
    uint8_t quals = 0;

    while (true) {
        uint8_t qual = qualifier_bit(peek());

        if (at_attribute_start()) {
            append(spec.attrs, parse_attributes());
        } else if (parse_storage_or_function_specifier(spec)) {
            continue;
        } else if (qual != 0 && !(at("_Atomic") && at("(", 1))) {
            quals |= qual;
            advance();
        } else if (at("alignas") || at("_Alignas")) {
            parse_alignment_specifier(spec);
        } else if (explicit_type == nullptr && at("_BitInt")) {
            bitint_width = parse_bitint_width();
            builtins.add("_BitInt");
        } else if (explicit_type == nullptr && peek().kind == TokenKind::Keyword && builtins.add(peek().text)) {
            advance();
        } else if (explicit_type == nullptr && builtins.empty() && at("(") && allows_return_list(ctx) &&
                   (spec.storage & STORAGE_AUTO) == 0) {
            // With `auto`, a `(` is a parenthesized declarator with an inferred type, as in `auto (x) = 1;`.
            explicit_type = parse_return_list();
        } else if (Type *type = explicit_type == nullptr && builtins.empty() ? parse_explicit_type_specifier(force_type_name) : nullptr) {
            explicit_type = type;

            // A named definition ends at its closing brace (spec 7.2): what follows belongs to the next declaration.
            if (type->kind == TypeKind::Tag && type->tag->has_body && type->tag->has_name()) {
                break;
            }
        } else {
            break;
        }
    }

    if (explicit_type == nullptr && !builtins.empty()) {
        std::optional<BuiltinKind> kind = builtins.resolve();

        if (!kind) {
            fail(spec.loc, "invalid combination of type specifiers");
        }

        explicit_type = _ast.new_type(TypeKind::Builtin, spec.loc);
        explicit_type->builtin = *kind;
        explicit_type->bitint_width = bitint_width;
    }

    if (explicit_type == nullptr && (spec.storage & STORAGE_AUTO) != 0) {
        explicit_type = _ast.new_type(TypeKind::Inferred, spec.loc);
    }

    // `extern (int, Error) f(void);` in a block: specifiers before the list make it a declaration, not a cast.
    if (explicit_type == nullptr && at("(") && !allows_return_list(ctx)) {
        fail_here(std::string(RETURN_LIST_PLACEMENT));
    }

    if (explicit_type == nullptr) {
        fail_here("expected a type, found " + std::string(peek().kind == TokenKind::Eof ? "end of file" : peek().text));
    }

    explicit_type->quals |= quals;
    spec.base = explicit_type;
    check_specifiers_allowed(spec, ctx);

    return spec;
}

/** Parse a return type list `(T1, T2, …)` in place of a type specifier (spec 6.2). */
Type *Parser::parse_return_list() {
    Type *list = _ast.new_type(TypeKind::Results, advance().loc);

    do {
        Type *element = parse_type_name(true);

        // An array field could not be copied out by `auto` temporaries or `T x = tmp._0;` in the lowering (spec 7.4).
        if (element->kind == TypeKind::Array) {
            fail(element->loc, "a return type list cannot hold an array type (spec 6.2)");
        }

        list->results.push_back(element);
    } while (accept(","));

    expect(")", "to close the return type list");

    // One type in parentheses is just a parenthesized return type, which the list syntax does not allow.
    constexpr size_t MIN_RETURN_LIST_TYPES = 2;

    if (list->results.size() < MIN_RETURN_LIST_TYPES) {
        fail(list->loc, "a return type list needs at least two types; write a single return type without parentheses "
                        "(spec 6.2)");
    }

    return list;
}

/** Reject a return type list anywhere but directly on a function: in a typedef or a pointer declarator (spec 6.2). */
void Parser::check_return_list_declaration(const DeclGroup &group) const {
    const Decl *decl = group.decls.front();

    if ((group.storage & STORAGE_TYPEDEF) != 0) {
        fail(decl->name.loc, "a function with a return type list cannot be declared with typedef (spec 6.2)");
    }

    if (decl->type->kind != TypeKind::Function || decl->type->base != group.base) {
        fail(decl->name.loc, "a return type list can only be the return type of a function, as in '(int, Error) "
                             "parse(const char *s)'; a pointer to the list or to such a function is not supported "
                             "(spec 6.2)");
    }
}

void Parser::check_specifiers_allowed(const DeclSpec &spec, DeclContext ctx) const {
    bool storage_ok = true;

    switch (ctx) {
    case DeclContext::TopLevel:
    case DeclContext::Block:
    case DeclContext::ForInit:
        break;
    case DeclContext::Param:
        storage_ok = (spec.storage & ~STORAGE_REGISTER) == 0 && !spec.is_inline && !spec.is_noreturn;
        break;
    case DeclContext::Member:
    case DeclContext::TypeName:
        storage_ok = spec.storage == 0 && !spec.is_inline && !spec.is_noreturn;
        break;
    case DeclContext::Impl:
    case DeclContext::Trait:
        if ((spec.storage & ~STORAGE_STATIC) != 0) {
            fail(spec.loc, "only 'static' is allowed on a function in an impl or trait (spec 3.1)");
        }

        break;
    }

    if (!storage_ok) {
        fail(spec.loc, "storage-class or function specifier not allowed here");
    }
}

bool Parser::parse_storage_or_function_specifier(DeclSpec &spec) {
    for (const auto &[keyword, bit] : STORAGE_KEYWORDS) {
        if (accept(keyword)) {
            spec.storage |= bit;

            return true;
        }
    }

    if (accept("inline")) {
        spec.is_inline = true;

        return true;
    }

    if (accept("_Noreturn")) {
        spec.is_noreturn = true;

        return true;
    }

    return false;
}

void Parser::parse_alignment_specifier(DeclSpec &spec) {
    advance();
    expect("(", "after alignas");

    if (at_type_name_start(0)) {
        spec.align_type = parse_type_name(false);
    } else {
        spec.align_expr = parse_conditional();
    }

    expect(")", "to close alignas");
}

Expr *Parser::parse_bitint_width() {
    advance();
    expect("(", "after _BitInt");
    Expr *width = parse_conditional();
    expect(")", "to close _BitInt");

    return width;
}

/** Parse a type specifier that is not a builtin keyword, or return null if there is none at the cursor. */
Type *Parser::parse_explicit_type_specifier(bool force_type_name) {
    if (at("struct") || at("union") || at("enum")) {
        return parse_tag_specifier();
    }

    if (at("typeof") || at("typeof_unqual")) {
        return parse_typeof_specifier();
    }

    if (at("_Atomic") && at("(", 1)) {
        return parse_atomic_specifier();
    }

    if (at("compose")) {
        reject_unsupported_keyword();
    }

    if (at_self_type(0)) {
        Type *type = _ast.new_type(TypeKind::Named, peek().loc);
        type->name = parse_name_path();

        return type;
    }

    if (at_identifier() && (force_type_name || path_names_type(0))) {
        Type *type = _ast.new_type(TypeKind::Named, peek().loc);
        type->name = parse_name_path();

        return type;
    }

    return nullptr;
}

Type *Parser::parse_tag_specifier() {
    const Token &keyword = advance();
    TagDecl *tag = _ast.new_tag(tag_kind_of(keyword.text), keyword.loc);
    tag->attrs = parse_attributes();

    if (at_identifier()) {
        tag->name = parse_name_path();
    }

    if (tag->kind == TagKind::Enum && at(":") && at_type_name_start(1)) {
        advance();
        tag->enum_base = parse_type_name(false);
    }

    if (at("{")) {
        if (tag->name.is_qualified()) {
            fail(tag->loc, "cannot define a " + std::string(keyword.text) + " with a qualified name");
        }

        tag->has_body = true;

        if (tag->kind == TagKind::Enum) {
            parse_enum_body(tag);
        } else {
            parse_struct_body(tag);
        }
    } else if (!tag->has_name()) {
        fail_here("expected a name or '{' after '" + std::string(keyword.text) + "'");
    }

    // Struct tags are type names in Cove (spec 7.1), so mentioning one makes it usable without the keyword.
    if (tag->has_name() && !tag->name.is_qualified()) {
        declare(tag->name.segments[0].name, true);
    }

    Type *type = _ast.new_type(TypeKind::Tag, keyword.loc);
    type->tag = tag;

    return type;
}

void Parser::parse_struct_body(TagDecl *tag) {
    expect("{", "");

    while (!at("}")) {
        if (peek().kind == TokenKind::Eof) {
            fail(tag->loc, "struct body is never closed");
        }

        if (peek().kind == TokenKind::Directive) {
            tag->members.push_back(parse_directive());
        } else if (at("compose")) {
            tag->members.push_back(parse_compose_member(*tag));
        } else if (!accept(";")) {
            tag->members.push_back(parse_declaration(DeclContext::Member, true));
        }
    }

    tag->body_end = advance().loc;
}

/** Parse `compose T name;` (spec 5.1): a member group whose one declarator has the type name T as its type. */
DeclGroup *Parser::parse_compose_member(const TagDecl &tag) {
    Loc loc = advance().loc;

    if (tag.kind == TagKind::Union) {
        fail(loc, "'compose' is only allowed in a struct body, not in a union (spec 5.1)");
    }

    if (!at_identifier()) {
        fail_here("expected a struct type name after 'compose' (spec 5.1)");
    }

    Type *type = _ast.new_type(TypeKind::Named, peek().loc);
    type->name = parse_name_path();

    if (at("*")) {
        fail_here("cannot compose through a pointer; v0 composes by value only (spec 5.1, 8)");
    }

    DeclGroup *group = _ast.new_group(GroupKind::Declarations, loc);
    group->base = type;
    group->is_compose = true;

    Decl *decl = _ast.new_decl();
    decl->name = expect_identifier("the name of the composed field");
    decl->type = type;
    decl->group = group;
    group->decls.push_back(decl);

    if (!accept(";")) {
        fail_here("a compose member declares one field by value, as in 'compose T name;' (spec 5.1)");
    }

    return group;
}

void Parser::parse_enum_body(TagDecl *tag) {
    expect("{", "");

    while (!at("}")) {
        Enumerator enumerator;
        enumerator.name = expect_identifier("an enumerator name");
        enumerator.attrs = parse_attributes();

        if (accept("=")) {
            enumerator.value = parse_conditional();
        }

        declare(enumerator.name.name, false);
        tag->enumerators.push_back(std::move(enumerator));

        if (!accept(",")) {
            break;
        }
    }

    tag->body_end = expect("}", "to close the enum").loc;
}

Type *Parser::parse_typeof_specifier() {
    const Token &keyword = advance();
    Type *type = _ast.new_type(TypeKind::Typeof, keyword.loc);
    type->typeof_unqual = keyword.is("typeof_unqual");
    expect("(", "after typeof");

    if (at_type_name_start(0)) {
        type->typeof_type = parse_type_name(false);
    } else {
        type->typeof_expr = parse_expression();
    }

    expect(")", "to close typeof");

    return type;
}

Type *Parser::parse_atomic_specifier() {
    Type *type = _ast.new_type(TypeKind::AtomicSpecifier, advance().loc);
    expect("(", "after _Atomic");
    type->base = parse_type_name(false);
    expect(")", "to close _Atomic");

    return type;
}

uint8_t Parser::parse_type_qualifiers() {
    uint8_t quals = 0;

    while (uint8_t qual = qualifier_bit(peek())) {
        quals |= qual;
        advance();
    }

    return quals;
}

/**
 * Parse a declarator and build its type around `base`.
 *
 * Pointers bind looser than suffixes, so `*a[3]` is an array of pointers, while a parenthesized inner declarator
 * binds tighter: `(*a)[3]` is a pointer to an array.
 */
Type *Parser::parse_declarator(Type *base, DeclaratorMode mode, DeclaratorName &out) {
    while (at("*")) {
        Type *pointer = _ast.new_type(TypeKind::Pointer, advance().loc);
        pointer->base = base;
        pointer->attrs = parse_attributes();
        pointer->quals = parse_type_qualifiers();
        base = pointer;
    }

    if (at_nested_declarator(mode)) {
        return parse_nested_declarator(base, mode, out);
    }

    if (mode != DeclaratorMode::Abstract && at_identifier()) {
        out.name = expect_identifier("a name");
        out.present = true;
        out.attrs = parse_attributes();
    } else if (mode == DeclaratorMode::Named) {
        fail_here("expected a name, found " + std::string(peek().text));
    }

    return parse_declarator_suffix(base);
}

/**
 * Parse `( inner ) suffix`. The suffix applies before the inner declarator, so it is parsed first and the inner
 * declarator is then re-parsed around the result (the chibicc technique).
 */
Type *Parser::parse_nested_declarator(Type *base, DeclaratorMode mode, DeclaratorName &out) {
    size_t open = _pos;
    skip_balanced();
    Type *outer = parse_declarator_suffix(base);
    size_t resume = _pos;

    _pos = open + 1;
    Type *type = parse_declarator(outer, mode, out);
    expect(")", "to close the declarator");
    _pos = resume;

    return type;
}

/** True if a `(` at the cursor starts a parenthesized declarator rather than a parameter list. */
bool Parser::at_nested_declarator(DeclaratorMode mode) const {
    if (!at("(")) {
        return false;
    }

    if (at("*", 1) || at("(", 1) || at_attribute_start(1)) {
        return true;
    }

    return mode != DeclaratorMode::Abstract && at_identifier(1) && !path_names_type(1);
}

Type *Parser::parse_declarator_suffix(Type *base) {
    if (at("[") && !at_attribute_start()) {
        return parse_array_suffix(base);
    }

    if (at("(")) {
        return parse_function_suffix(base);
    }

    return base;
}

Type *Parser::parse_array_suffix(Type *base) {
    Type *array = _ast.new_type(TypeKind::Array, advance().loc);

    while (true) {
        if (accept("static")) {
            array->array_static = true;
        } else if (uint8_t qual = qualifier_bit(peek())) {
            array->array_quals |= qual;
            advance();
        } else {
            break;
        }
    }

    if (at("*") && at("]", 1)) {
        advance();
        array->array_star = true;
    } else if (!at("]")) {
        array->array_size = parse_assignment();
    }

    expect("]", "to close the array size");
    array->base = parse_declarator_suffix(base);

    return array;
}

Type *Parser::parse_function_suffix(Type *base) {
    Type *function = _ast.new_type(TypeKind::Function, advance().loc);
    function->base = base;
    push_scope();

    if (at("void") && at(")", 1)) {
        advance();
    } else if (!at(")")) {
        parse_parameter_list(function);
    }

    expect(")", "to close the parameter list");
    pop_scope();

    return function;
}

void Parser::parse_parameter_list(Type *function) {
    while (true) {
        if (accept("...")) {
            function->variadic = true;

            break;
        }

        DeclSpec spec = parse_decl_specifiers(DeclContext::Param, true);
        DeclaratorName name;
        Param param;
        param.type = parse_declarator(spec.base, DeclaratorMode::Either, name);
        param.name = name.name;
        param.attrs = spec.attrs;
        append(param.attrs, name.attrs);
        param.is_register = (spec.storage & STORAGE_REGISTER) != 0;

        if (name.present) {
            declare(name.name.name, false);
        }

        function->params.push_back(std::move(param));

        if (!accept(",")) {
            break;
        }
    }
}

/** Parse a type name, as in casts and sizeof: specifiers plus an abstract declarator. */
Type *Parser::parse_type_name(bool force_type_name) {
    DeclSpec spec = parse_decl_specifiers(DeclContext::TypeName, force_type_name);
    DeclaratorName unused;

    return parse_declarator(spec.base, DeclaratorMode::Abstract, unused);
}

Initializer *Parser::parse_initializer() {
    if (at("{")) {
        return parse_initializer_list();
    }

    Initializer *init = _ast.new_initializer(peek().loc);
    init->expr = parse_assignment();

    return init;
}

Initializer *Parser::parse_initializer_list() {
    Initializer *init = _ast.new_initializer(expect("{", "").loc);
    init->is_list = true;

    while (!at("}")) {
        InitItem item;
        item.designators = parse_designators();

        if (!item.designators.empty()) {
            expect("=", "after designator");
        }

        item.value = parse_initializer();
        init->items.push_back(std::move(item));

        if (!accept(",")) {
            break;
        }
    }

    expect("}", "to close the initializer list");

    return init;
}

std::vector<Designator> Parser::parse_designators() {
    std::vector<Designator> designators;

    while (true) {
        Designator designator;

        if (at(".") && at_identifier(1)) {
            advance();
            designator.is_field = true;
            designator.field = expect_identifier("a member name");
        } else if (accept("[")) {
            designator.index = parse_conditional();
            expect("]", "to close the designator");
        } else {
            return designators;
        }

        designators.push_back(std::move(designator));
    }
}

} // namespace cove
