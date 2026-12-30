// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <array>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>

#include "parse/parser_internal.h"
#include "support/diag.h"

namespace cove {

namespace {

/**
 * The weight of each builtin type-specifier keyword: a two-bit field of its own in a sum, so a sum counts how often
 * each keyword was written, up to three times (the technique chibicc uses).
 *
 * C lets the keywords appear in any order and mixed with other specifiers (`long const unsigned long int`), so they
 * are added up first and the sum is resolved to one BuiltinKind at the end.
 */
enum SpecifierWeight : uint64_t {
    VOID = 1U << 0,
    BOOL = 1U << 2,
    CHAR = 1U << 4,
    SHORT = 1U << 6,
    INT = 1U << 8,
    LONG = 1U << 10,
    FLOAT = 1U << 12,
    DOUBLE = 1U << 14,
    SIGNED = 1U << 16,
    UNSIGNED = 1U << 18,
    COMPLEX = 1U << 20,
    BITINT = 1U << 30,
    INT128 = 1ULL << 32,   // GCC's `__int128`
    INT128_T = 1ULL << 34, // Cove's built-in names (spec 7.10)
    UINT128_T = 1ULL << 36,
};

/** The largest count a weight's two-bit field holds. */
constexpr uint64_t MAX_COUNT = 3;

constexpr std::array<std::pair<std::string_view, uint64_t>, 15> SPECIFIER_WEIGHTS = {{
    {"void", VOID},         {"bool", BOOL},         {"char", CHAR},          {"short", SHORT},
    {"int", INT},           {"long", LONG},         {"float", FLOAT},        {"double", DOUBLE},
    {"signed", SIGNED},     {"unsigned", UNSIGNED}, {"complex", COMPLEX},    {"bitint", BITINT},
    {"__int128", INT128},   {"int128_t", INT128_T}, {"uint128_t", UINT128_T},
}};

/** The weight of `keyword` if it is a builtin type specifier, else 0. */
uint64_t specifier_weight(std::string_view keyword) {
    for (const auto &[spelling, weight] : SPECIFIER_WEIGHTS) {
        if (spelling == keyword) {
            return weight;
        }
    }

    return 0;
}

/** Add `weight` to `sum`, but stop counting a keyword at three so a fourth cannot carry into the next field. */
uint64_t add_specifier(uint64_t sum, uint64_t weight) {
    return weight == 0 || ((sum / weight) & MAX_COUNT) == MAX_COUNT ? sum : sum + weight;
}

/** The valid sums of specifier weights (C23 6.7.3.1 of spec 7.1, and spec 7.10), each with its type. */
constexpr std::array<std::pair<uint64_t, BuiltinKind>, 42> BUILTIN_COMBINATIONS = {{
    {VOID, BuiltinKind::Void},
    {BOOL, BuiltinKind::Bool},
    {CHAR, BuiltinKind::Char},
    {SIGNED + CHAR, BuiltinKind::SignedChar},
    {UNSIGNED + CHAR, BuiltinKind::UnsignedChar},
    {SHORT, BuiltinKind::Short},
    {SHORT + INT, BuiltinKind::Short},
    {SIGNED + SHORT, BuiltinKind::Short},
    {SIGNED + SHORT + INT, BuiltinKind::Short},
    {UNSIGNED + SHORT, BuiltinKind::UnsignedShort},
    {UNSIGNED + SHORT + INT, BuiltinKind::UnsignedShort},
    {INT, BuiltinKind::Int},
    {SIGNED, BuiltinKind::Int},
    {SIGNED + INT, BuiltinKind::Int},
    {UNSIGNED, BuiltinKind::UnsignedInt},
    {UNSIGNED + INT, BuiltinKind::UnsignedInt},
    {LONG, BuiltinKind::Long},
    {LONG + INT, BuiltinKind::Long},
    {SIGNED + LONG, BuiltinKind::Long},
    {SIGNED + LONG + INT, BuiltinKind::Long},
    {UNSIGNED + LONG, BuiltinKind::UnsignedLong},
    {UNSIGNED + LONG + INT, BuiltinKind::UnsignedLong},
    {LONG + LONG, BuiltinKind::LongLong},
    {LONG + LONG + INT, BuiltinKind::LongLong},
    {SIGNED + LONG + LONG, BuiltinKind::LongLong},
    {SIGNED + LONG + LONG + INT, BuiltinKind::LongLong},
    {UNSIGNED + LONG + LONG, BuiltinKind::UnsignedLongLong},
    {UNSIGNED + LONG + LONG + INT, BuiltinKind::UnsignedLongLong},
    {INT128, BuiltinKind::Int128},
    {SIGNED + INT128, BuiltinKind::Int128},
    {UNSIGNED + INT128, BuiltinKind::UnsignedInt128},
    {INT128_T, BuiltinKind::Int128},
    {UINT128_T, BuiltinKind::UnsignedInt128},
    {FLOAT, BuiltinKind::Float},
    {FLOAT + COMPLEX, BuiltinKind::FloatComplex},
    {DOUBLE, BuiltinKind::Double},
    {LONG + DOUBLE, BuiltinKind::LongDouble},
    {DOUBLE + COMPLEX, BuiltinKind::DoubleComplex},
    {LONG + DOUBLE + COMPLEX, BuiltinKind::LongDoubleComplex},
    {BITINT, BuiltinKind::BitInt},
    {SIGNED + BITINT, BuiltinKind::BitInt},
    {UNSIGNED + BITINT, BuiltinKind::UnsignedBitInt},
}};

/** The builtin type a sum of specifier weights spells, or nullopt for an invalid combination. */
std::optional<BuiltinKind> builtin_kind(uint64_t sum) {
    for (const auto &[valid_sum, kind] : BUILTIN_COMBINATIONS) {
        if (valid_sum == sum) {
            return kind;
        }
    }

    return std::nullopt;
}

constexpr std::array<std::pair<std::string_view, uint8_t>, 6> STORAGE_KEYWORDS = {{
    {"typedef", STORAGE_TYPEDEF},
    {"extern", STORAGE_EXTERN},
    {"static", STORAGE_STATIC},
    {"auto", STORAGE_AUTO},
    {"thread_local", STORAGE_THREAD_LOCAL},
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

    return tok.is("atomic") ? QUAL_ATOMIC : 0;
}

TagKind tag_kind_of(std::string_view keyword) {
    return keyword == "union" ? TagKind::Union : keyword == "enum" ? TagKind::Enum : TagKind::Struct;
}

void append(RareAttributes &to, Attributes from) {
    if (from.empty()) {
        return;
    }

    Attributes &all = to.edit();
    all.insert(all.end(), std::make_move_iterator(from.begin()), std::make_move_iterator(from.end()));
}

/**
 * True where a `(` in declaration specifiers starts a return type list (spec 6.2): file scope, impls and traits. At
 * block scope a declaration cannot start with `(`, which is a cast or an expression there.
 */
bool allows_return_list(DeclContext ctx) {
    return ctx == DeclContext::TopLevel || ctx == DeclContext::Impl || ctx == DeclContext::Trait;
}

/**
 * x86-64's names `[[cpu]]` takes (spec 7.18): the features whose run-time test clang 20 and GCC 13's libgcc were
 * checked to agree on, sorted, then the levels. A feature joins only once its test is checked on a processor with it.
 */
constexpr std::array<std::string_view, 40> CPU_NAMES = {
    "adx",       "aes",          "avx",         "avx2",       "avx512bf16",   "avx512bitalg", "avx512bw",
    "avx512cd",  "avx512dq",     "avx512f",     "avx512ifma", "avx512vbmi",   "avx512vbmi2",  "avx512vl",
    "avx512vnni", "avx512vpopcntdq", "bmi",     "bmi2",       "f16c",         "fma",          "gfni",
    "lzcnt",     "mmx",          "movbe",       "pclmul",     "popcnt",       "rdrnd",        "rdseed",
    "sha",       "sse",          "sse2",        "sse3",       "sse4.1",       "sse4.2",       "sse4a",
    "ssse3",     "vpclmulqdq",   "x86-64-v2",   "x86-64-v3",  "x86-64-v4"};

/** The prefix of x86-64's levels among CPU_NAMES, which follow its features. */
constexpr std::string_view CPU_LEVEL_PREFIX = "x86-64-v";

/** The error for `[[cpu]]` without arguments, or with one that is not a string (spec 7.18). */
constexpr const char *CPU_ARGS_ERROR = "'[[cpu]]' takes one string per instruction set, the widest first, as in "
                                       "'[[cpu(\"avx512f,avx512vl\", \"avx2\")]]' (spec 7.18)";

/** The error for a name `[[cpu]]` does not know, which lists those it knows (spec 7.18). */
std::string unknown_cpu_name(const std::string &name) {
    std::string features;

    for (std::string_view known : CPU_NAMES) {
        features += known.starts_with(CPU_LEVEL_PREFIX) ? "" : std::string(known) + ", ";
    }

    return "unknown instruction set '" + name + "' in '[[cpu]]': Cove knows x86-64's " + features +
           "and the levels x86-64-v2, x86-64-v3 and x86-64-v4 (spec 7.18)";
}

/**
 * Read `arg`, one argument of `[[cpu]]` as written, a quoted set such as `"bmi2,avx2"`, into `set`: its names sorted,
 * each once, joined by `,` (spec 7.18).
 *
 * @returns what is wrong with the argument, or empty.
 */
std::string read_cpu_set(std::string_view arg, std::string &set) {
    if (arg.size() < 2 || !arg.starts_with('"') || !arg.ends_with('"')) {
        return CPU_ARGS_ERROR;
    }

    std::string_view written = arg.substr(1, arg.size() - 2);
    std::vector<std::string> names;

    // std::views::split gives no part at all for an empty string.
    if (written.empty()) {
        return unknown_cpu_name("");
    }

    for (auto part : std::views::split(written, ',')) {
        names.emplace_back(part.begin(), part.end());

        if (std::ranges::find(CPU_NAMES, names.back()) == CPU_NAMES.end()) {
            return unknown_cpu_name(names.back());
        }
    }

    std::ranges::sort(names);
    names.erase(std::ranges::unique(names).begin(), names.end());

    if (std::ranges::count_if(names, [](const std::string &name) { return name.starts_with(CPU_LEVEL_PREFIX); }) > 1) {
        return "a '[[cpu]]' set names at most one level, but \"" + std::string(written) + "\" names two (spec 7.18)";
    }

    for (const std::string &name : names) {
        set += (set.empty() ? "" : ",") + name;
    }

    return "";
}

} // namespace

DeclGroup *Parser::parse_top_level_item() {
    const Nested start(_statement_start, _pos);
    mark_item(_pos);

    if (peek().kind == TokenKind::Directive) {
        return parse_directive(false);
    }

    // Stray semicolons at file scope, such as after a function body, are harmless.
    if (accept(";")) {
        return nullptr;
    }

    // A doc statement declares nothing that a later stage than collection reads (spec 2.8).
    if (at_c_doc()) {
        parse_c_doc();

        return nullptr;
    }

    if (at("impl")) {
        return parse_impl();
    }

    if (at("trait")) {
        return parse_trait();
    }

    reject_unsupported_keyword();
    DeclGroup *group = parse_declaration(DeclContext::TopLevel, true);
    read_cpu_sets(*group, DeclContext::TopLevel);

    return group;
}

/**
 * Parse one declaration, including its terminating `;` or function body.
 *
 * @param force_type_name - treat an unknown identifier where a type is required as a type name.
 */
DeclGroup *Parser::parse_declaration(DeclContext ctx, bool force_type_name) {
    if (at("static_assert")) {
        return parse_static_assert();
    }

    DeclGroup *group = _ast.make<DeclGroup>(GroupKind::Declarations, peek().loc);
    parse_decl_specifiers(*group, ctx, force_type_name);
    TagDecl *tag = group->defined_tag();

    if (tag != nullptr && tag->has_name()) {
        finish_named_tag_definition(group, tag);

        return group;
    }

    if (accept(";")) {
        if (group->base->kind != TypeKind::Tag) {
            fatal(group->loc, "declaration declares nothing");
        }

        return group;
    }

    parse_one_declarator(group, ctx);

    if (group->base->kind == TypeKind::Results) {
        check_return_list_declaration(*group);
    }

    return group;
}

/**
 * Parse a preprocessor line the lexer keeps, `#error`, `#warning` or `#pragma`, which is passed through to the
 * generated C; a `#pragma` outside a function `body` is an error (spec 7.1).
 */
DeclGroup *Parser::parse_directive(bool body) {
    const Token &tok = advance();

    if (!body && directive_name(tok.text) == "pragma") {
        error(tok.loc, "a '#pragma' outside a function body cannot be used in a Cove file, as it does not reach the "
                       "type definitions, declarations and copies Cove prints into headers: write '[[gnu::packed]]' or "
                       "'[[gnu::aligned(n)]]' for a layout, and a flag in 'cflags' for a diagnostic (spec 7.1)");
    }

    DeclGroup *group = _ast.make<DeclGroup>(GroupKind::Directive, tok.loc);
    group->directive = std::string(tok.text);

    return group;
}

DeclGroup *Parser::parse_static_assert() {
    DeclGroup *group = _ast.make<DeclGroup>(GroupKind::StaticAssert, advance().loc);
    expect("(", "after static_assert");
    parse_or_defer(")", "to close static_assert", false, [group](Parser &p) {
        group->assert_cond = p.parse_conditional();

        if (p.accept(",")) {
            group->assert_message = p.parse_string();

            if (group->assert_message->text.empty() && group->assert_message->args.empty()) {
                p.fail_here("expected a string literal as the static_assert message");
            }
        }
    });
    expect(")", "to close static_assert");
    expect(";", "after static_assert");

    return group;
}

/**
 * Whether a doc statement starts here (spec 2.8): `[[doc(`, with `;` after its attribute specifiers. Without the `;`,
 * C23 reads the attribute as one of the declaration after it, where parse_attribute reports `doc`.
 */
bool Parser::at_c_doc() const {
    return at_attribute_start() && peek(2).text == "doc" && at("(", 3) && at(";", skip_attribute_tokens(0));
}

/**
 * Parse a doc statement (spec 2.8) into Ast::c_docs: `[[doc(`, its entries, each a name, a tag with its keyword or a
 * member after `.`, then `)`, an optional `, optional`, and `]];`. Its entries are names, not an attribute's free
 * arguments, so each keeps its tokens' places.
 */
void Parser::parse_c_doc() {
    CDoc &statement = _ast.c_docs.emplace_back();
    statement.loc = advance().loc;
    _pos += 3;  // the second `[`, `doc` and `(`, which at_c_doc saw

    do {
        CDocEntry &entry = statement.entries.emplace_back();
        entry.loc = peek().loc;

        if (at("struct") || at("union") || at("enum")) {
            entry.keyword = std::string(advance().text);
        }

        entry.name = expect_identifier("a C name");

        if (accept(".")) {
            entry.member = expect_identifier("a member's name");
        }
    } while (accept(","));

    expect(")", "to close the names of a doc statement");

    statement.optional = accept(",");

    if (statement.optional && advance().text != "optional") {
        fatal(previous_loc(), "only 'optional' may follow 'doc(…)' in a doc statement (spec 2.8)");
    }

    expect("]", "to close the doc statement");
    expect("]", "to close the doc statement");

    const Token &semicolon = expect(";", "after a doc statement's ']]', as in '[[doc(memcpy)]];' (spec 2.8)");
    statement.end = loc_at(*semicolon.loc.file, semicolon.loc.offset + 1);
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
        fatal(group->loc, "a named " + keyword + " definition ends at its closing brace, so it cannot be typedef'd "
                         "in place (spec 7.2); '" + name + "' is already a type name, or write 'typedef " + keyword +
                         " " + name + " Alias;' separately");
    }

    const Token &next = peek();
    bool same_line = !on_later_line(next.loc, tag->body_end);

    if (same_line && (next.kind == TokenKind::Identifier || next.is("*"))) {
        fatal(next.loc, "a named " + keyword + " definition cannot be followed by declarators (spec 7.2); declare '" +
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
    group->decl = decl;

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

        reject_declarator_list(*decl, ctx);
    }

    expect_semicolon("after declaration");
    decl->end_loc = previous_loc();
}

/**
 * Reject the `,` at the cursor, which would start a second declarator (spec 7.3) after `decl`, also showing the
 * destructuring assignment that `int b, e = f();` may mean with a local `e`.
 *
 * @param ctx - where the declaration appears; in the first clause of a `for`, the hint says to declare the other
 * names before the loop, since the clause holds only one declaration.
 */
void Parser::reject_declarator_list(const Decl &decl, DeclContext ctx) const {
    std::string name = name_after_comma();
    bool in_for = ctx == DeclContext::ForInit;
    std::string what = !name.empty() ? "'" + name + "'" : in_for ? "the other names" : "each name";
    std::string where = in_for ? " before the loop" : " in a separate declaration";
    size_t value = declarator_name(1) + 2;  // after its `=`
    std::string_view rest = std::string_view(peek().loc.file->text).substr(peek(value).loc.offset);
    std::string call(rest.substr(0, rest.find_first_of("( ;\n[+-*/%&|^") + 1));
    bool settable = !decl.has_init && decl.type->quals == 0 && decl.type->kind != TypeKind::Array &&
                    decl.type->kind != TypeKind::Inferred && decl.group->storage == 0 && ctx == DeclContext::Block;

    if (settable && local_is_type(name) == false && at("=", value - 1) && at_identifier(value) && call.ends_with('(')) {
        where += ", or, if '" + call + "…)' returns a value for each name, declare '" + decl.name.name +
                 "' alone and then write '" + decl.name.name + ", " + name + " = " + call + "…);'";
    }

    fail_here("a declaration declares only one name in Cove (spec 7.3); declare " + what + where);
}

/** The offset of the name of the declarator that starts `ahead` tokens on; the token there may be no name. */
size_t Parser::declarator_name(size_t ahead) const {
    while (at("*", ahead) || at("(", ahead) || qualifier_bit(peek(ahead)) != 0) {
        ahead++;
    }

    return ahead;
}

/** The name declared by the declarator after the `,` at the cursor, or empty if there is none to quote. */
std::string Parser::name_after_comma() const {
    size_t name = declarator_name(1);

    return at_identifier(name) ? std::string(peek(name).text) : "";
}

Decl *Parser::parse_init_declarator(DeclGroup *group, DeclContext ctx) {
    DeclaratorName name;
    name.typedef_name = (group->storage & STORAGE_TYPEDEF) != 0;
    Decl *decl = _ast.make<Decl>();
    decl->group = group;
    // A member declares a name, except an unnamed bit-field, which has no declarator: a member's `( name` holds the
    // name, as C23 6.7.7.4's reading of a type name there holds for parameters only.
    bool unnamed = ctx == DeclContext::Member && at(":");
    decl->type = parse_declarator(group->base, unnamed ? DeclaratorMode::Either : DeclaratorMode::Named, name);
    decl->name = name.name;
    decl->attrs = name.attrs;
    decl->type_params = std::move(name.type_params);

    // `const` after a method's parameter list makes `self` a `const Self *` (spec 3.1, Parser::add_self_parameter).
    decl->const_self = (ctx == DeclContext::Impl || ctx == DeclContext::Trait) && decl->is_function() && accept("const");
    decl->signature_end = previous_end_loc();
    bool force_type_name = false;
    // An identifier list, which pass 1 reads as parameters of unknown types without names, then declarations.
    auto identifier = [](const Param &p) { return p.name.name.empty() && p.type->kind == TypeKind::Named; };
    bool identifiers = decl->is_function() && !decl->type->params.empty() &&
                       std::ranges::all_of(decl->type->params, identifier);

    if (identifiers && ctx == DeclContext::TopLevel && at_declaration_start(force_type_name)) {
        fail_here("a K&R definition, an identifier list with declarations after it, is not C23: write the types in "
                  "the parameter list, as 'int f(int a, int b)' (spec 7.1)");
    }

    if (ctx == DeclContext::Member) {
        check_generic_declaration(*decl, ctx);

        if (accept(":")) {
            mark(_pos - 1, TokenRole::Spaced);
            parse_or_defer(";", "after declaration", true,
                           [decl](Parser &p) { decl->bit_width = p.parse_conditional(); });
        }

        return decl;
    }

    // Impl and trait function names are not file-scope names: calls find them through a type (spec 3.4).
    if (ctx != DeclContext::Impl && ctx != DeclContext::Trait) {
        declare(decl->name.name, (group->storage & STORAGE_TYPEDEF) != 0);
    }

    if (decl->is_function() && at("{")) {
        record_function_body(decl, ctx);
        decl->end_loc = previous_loc();
    } else if (accept("=")) {
        decl->has_init = true;
        parse_or_defer(";", "after declaration", false, [decl, ctx](Parser &p) {
            decl->init = p.parse_initializer();

            // Pass 1 skipped to the `;`, so pass 2 finds a second declarator (spec 7.3); a body leaves its `,` to
            // parse_one_declarator, as it may go on with a destructuring (spec 6.3).
            if (!p._in_body && p.at(",")) {
                p.reject_declarator_list(*decl, ctx);
            }
        });
    }

    check_generic_declaration(*decl, ctx);

    return decl;
}

/**
 * Read the `[[cpu]]` among the specifiers of `group`, a declaration at file scope or in an impl, into its function's
 * cpu_sets, reporting a declaration it cannot mark, a second `[[cpu]]` and an argument that is not a set it knows;
 * cpu_sets stays empty after any problem (spec 7.18).
 */
void Parser::read_cpu_sets(DeclGroup &group, DeclContext ctx) {
    const Attribute *attr = find_attribute(group.attrs, "cpu");

    if (attr == nullptr) {
        return;
    }

    Decl *decl = group.decl;
    bool function = decl != nullptr && decl->is_function() && decl->has_body;
    bool twice = std::ranges::count(group.attrs, "cpu", &Attribute::spelling) > 1;
    bool in_generic_impl = ctx == DeclContext::Impl && !_impl->type_params.empty();
    bool generic = function && (!decl->type_params.empty() || in_generic_impl);
    bool unnamed = function &&
                   std::ranges::any_of(decl->type->params, [](const Param &p) { return p.name.name.empty(); });
    std::string problem =
        !function ? CPU_PLACE_ERROR
        : twice   ? "'[[cpu]]' is written more than once: list every set in one, the widest first, as in "
                    "'[[cpu(\"avx512f\", \"avx2\")]]' (spec 7.18)"
        : generic ? "'[[cpu]]' cannot mark a generic function, whose copies are made per type: mark a function that "
                    "calls it (spec 7.18)"
        : decl->type->variadic || decl->has_va_param()
            ? "'[[cpu]]' cannot mark a function with a variable number of arguments, which its chooser cannot pass on "
              "(spec 7.18)"
        : unnamed ? "'[[cpu]]' needs every parameter named, as its chooser passes each on to a copy (spec 7.18)"
        : attr->args.empty() ? CPU_ARGS_ERROR
                             : "";
    std::vector<std::string> sets;

    for (size_t i = 0; i < attr->args.size() && problem.empty(); i++) {
        problem = read_cpu_set(attr->args[i], sets.emplace_back());

        if (problem.empty() && std::ranges::find(sets.begin(), sets.end() - 1, sets.back()) != sets.end() - 1) {
            problem = "'[[cpu]]' lists the set \"" + sets.back() + "\" twice (spec 7.18)";
        }
    }

    if (!problem.empty()) {
        error(attr->loc, problem);

        return;
    }

    decl->rare.set(&DeclDetails::cpu_sets, std::move(sets));
}

/**
 * Reject a generic declaration that is not a generic function definition at file scope or in an impl, or a declaration
 * in a trait, a function of a generic impl, which is generic too, that a copy cannot be made of, and a function's own
 * type parameter named like one of its impl's or its trait's (spec 3.3, 8.1, 8.6, 8.7).
 */
void Parser::check_generic_declaration(const Decl &decl, DeclContext ctx) const {
    bool in_generic_impl = ctx == DeclContext::Impl && !_impl->type_params.empty();

    if (decl.type_params.empty() && !in_generic_impl) {
        return;
    }

    if (in_generic_impl) {
        reject_outer_param_names(decl, _impl->type_params, "impl (spec 8.6)");
    } else if (ctx == DeclContext::Trait) {
        reject_outer_param_names(decl, _trait->type_params, "trait (spec 3.3)");
    }

    if (ctx == DeclContext::Trait || (ctx == DeclContext::Impl && !_impl->trait.segments.empty())) {
        reject_type_defaults(decl.type_params);
    }

    bool allowed = ctx == DeclContext::TopLevel || ctx == DeclContext::Impl || ctx == DeclContext::Trait;

    if (!allowed || !decl.is_function() || (decl.group->storage & STORAGE_TYPEDEF) != 0) {
        fatal(decl.name.loc, "type parameters are only allowed on a function at file scope, in an impl or in a "
                             "trait, and on a struct (spec 8.1)");
    }

    if (decl.has_va_param()) {
        fatal(decl.name.loc, "a generic function cannot have a named variadic parameter yet (spec 8.1)");
    }

    if (!decl.has_body && ctx != DeclContext::Trait) {
        fatal(decl.name.loc, "generic function '" + decl.name.name + "' needs a body here (spec 8.1)");
    }
}

/**
 * Reject a default among `params`, an impl's, a trait's or those of a function declared in a trait or defined in a
 * trait impl (spec 8.2).
 */
void Parser::reject_type_defaults(const std::vector<TypeParam> &params) const {
    auto has_default = [](const TypeParam &param) { return param.default_type != nullptr; };

    if (auto it = std::ranges::find_if(params, has_default); it != params.end()) {
        fatal(innermost(it->default_type)->loc,
              "a type parameter takes a default only on a struct, or on a function declared at file scope or in an "
              "inherent impl; an impl's, a trait's, a trait's function's and a trait impl's function's take none (spec "
              "8.2)");
    }
}

/**
 * Reject a type parameter of `decl`, a function of a generic impl or of a trait, named like one of `outer`, the impl's
 * or the trait's, which `owner` names with its spec reference (spec 3.3, 8.6).
 */
void Parser::reject_outer_param_names(const Decl &decl, const std::vector<TypeParam> &outer,
                                      const std::string &owner) const {
    for (const TypeParam &param : decl.type_params) {
        auto named_alike = [&](const TypeParam &outer_param) { return outer_param.name.name == param.name.name; };

        if (std::ranges::any_of(outer, named_alike)) {
            fatal(param.name.loc, "type parameter '" + param.name.name + "' already names a type parameter of the " +
                                      owner);
        }
    }
}

/**
 * Parse `<A, B: Tr<int> = int>` after a generic function's, struct's or trait's name, or after `impl` (spec 3.3, 8.1,
 * 8.2, 8.6, 8.7); a default's or a bound's `>>` closes the list too.
 */
std::vector<TypeParam> Parser::parse_type_params(bool of_operators) {
    std::vector<TypeParam> params;
    mark(_pos, TokenRole::Angle);
    advance();

    do {
        Ident name = expect_declared_name("a type parameter name");

        if (std::ranges::any_of(params, [&](const TypeParam &other) { return other.name.name == name.name; })) {
            fatal(name.loc, "duplicate type parameter '" + name.name + "'");
        }

        bool after_default = !params.empty() && params.back().default_type != nullptr;
        params.emplace_back().name = name;

        // A bound list, `T: ops::Ord + Show<int>` (spec 8.7).
        for (bool more = accept(":"); more; more = accept("+")) {
            params.back().bounds.push_back(parse_name_path());

            if (at("<")) {
                params.back().bounds.back().type_args = parse_type_args();
            }
        }

        // A default, `I = uint32_t`, on a trailing parameter but the first (spec 8.2).
        if (at("=") && params.size() == 1 && !of_operators) {
            fatal(peek().loc, "the first type parameter takes no default: a generic is always named with at least one "
                              "type argument (spec 8.2)");
        } else if (accept("=")) {
            params.back().default_type = parse_type_name(true);
        } else if (after_default) {
            fatal(name.loc, "type parameter '" + name.name + "' needs a default, as '" +
                                params[params.size() - 2].name.name + "' before it has one (spec 8.2)");
        }
    } while (accept(","));

    close_angle("to close the type parameter list");

    return params;
}

/** Parse `<int, Vec2>` after a generic name (spec 8.3). */
std::vector<Type *> Parser::parse_type_args() {
    std::vector<Type *> args;
    mark(_pos, TokenRole::Angle);
    advance();

    do {
        args.push_back(parse_type_name(true));
    } while (accept(","));

    close_angle();

    return args;
}

/**
 * Consume the `>` that closes a type argument or parameter list, `expect`ing it `purpose`. A `>>` closes two lists: the
 * inner one consumes its first `>` by setting `_split_greater`, and the outer one then consumes the token.
 */
void Parser::close_angle(const char *purpose) {
    mark(_pos, TokenRole::Angle);

    if (!at(">>")) {
        expect(">", purpose);
    } else if (_split_greater) {
        _split_greater = false;
        advance();
    } else {
        _split_greater = true;
    }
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
    decl->body_begin = static_cast<uint32_t>(_pos);
    skip_balanced();
}

/**
 * Parse `impl T { ... }` or `impl Tr for T { ... }` (spec 3.2, 3.3), where T may be `struct X` (spec 3.7) or name a
 * generic struct with type arguments, after `impl<T>` for a generic impl (spec 8.6); the block ends at its `}` (spec
 * 7.2). The impl's type parameters are type names in the whole block.
 */
DeclGroup *Parser::parse_impl() {
    Loc loc = advance().loc;
    ImplDecl *impl = _ast.make<ImplDecl>(loc);

    if (at("<")) {
        impl->type_params = parse_type_params();
        reject_type_defaults(impl->type_params);
    }

    push_type_params(impl->type_params);
    parse_impl_type(*impl);

    if (!impl->target_is_tag && impl->type == nullptr && accept("for")) {
        impl->trait = std::move(impl->target);
        parse_impl_type(*impl);
    }

    impl->signature_end = previous_end_loc();
    mark(_pos, TokenRole::Block);
    expect("{", "to open the impl block");
    _self_scope = SelfScope::Signature;
    _impl = impl;

    parse_items_until_brace(loc, "impl block", impl->items,
                            [this] { return parse_impl_or_trait_function(DeclContext::Impl); });
    impl->end_loc = advance().loc;
    accept(";");
    _self_scope = SelfScope::None;
    _impl = nullptr;
    pop_scope();

    DeclGroup *group = _ast.make<DeclGroup>(GroupKind::Impl, loc);
    group->impl = impl;

    return group;
}

/**
 * Read an impl's type: a type name that starts with a keyword other than `struct`, or a head below followed by `*`
 * (spec 3.8); else `struct X`, or a possibly qualified name with any type arguments (spec 3.7, 8.6).
 */
void Parser::parse_impl_type(ImplDecl &impl) {
    size_t tag = at("struct") ? 1 : 0;
    size_t head = tag + path_length(tag);
    bool vector = at_lane_count(head);    // impl int32_t<4> (spec 7.11)
    head = at("<", head) ? angle_list_end(head) : head;

    if ((peek().kind == TokenKind::Keyword && tag == 0 && at_type_name_start(0)) ||
        (head > tag && (vector || at("*", head)))) {
        impl.type = parse_type_name(true);

        return;
    }

    impl.target_is_tag = accept("struct");
    impl.target = parse_name_path();

    if (at("<")) {
        impl.target.type_args = parse_type_args();
    }
}

/**
 * Parse one function in an impl block (a definition) or a trait (a declaration).
 *
 * @param ctx - DeclContext::Impl or DeclContext::Trait, which also picks the error messages.
 */
DeclGroup *Parser::parse_impl_or_trait_function(DeclContext ctx) {
    const Nested start(_statement_start, _pos);
    bool in_impl = ctx == DeclContext::Impl;
    DeclGroup *group = parse_declaration(ctx, true);

    if (in_impl) {
        read_cpu_sets(*group, ctx);
    }

    Decl *decl = group->decl;

    if (decl == nullptr || !decl->is_function() || decl->has_init) {
        fatal(group->loc, in_impl ? "an impl block can only contain function definitions (spec 3.2)"
                                  : "a trait can only contain function declarations (spec 3.3)");
    }

    if (in_impl && !decl->has_body) {
        fatal(decl->name.loc, "'" + decl->name.name + "' in an impl block needs a body (spec 3.2)");
    }

    apply_static(group);

    return group;
}

/**
 * Parse the items of an impl, trait or struct body up to the closing brace, which is left for the caller.
 *
 * @param loc - where an "is never closed" error is reported.
 * @param what - names the construct in that error.
 * @param items - receives each item.
 * @param parse_item - parses one item that is not a preprocessor line or a stray `;`.
 */
void Parser::parse_items_until_brace(const Loc &loc, const std::string &what, std::vector<DeclGroup *> &items,
                                     const std::function<DeclGroup *()> &parse_item) {
    while (!at("}")) {
        if (peek().kind == TokenKind::Eof) {
            fatal(loc, what + " is never closed");
        }

        mark_item(_pos);

        if (peek().kind == TokenKind::Directive) {
            items.push_back(parse_directive(false));
        } else if (!accept(";")) {
            items.push_back(parse_item());
        }
    }
}

/**
 * Parse `trait Tr { ... }`, or `trait Tr<T> { ... }` with type parameters, type names in the whole block (spec 3.3);
 * the block ends at its `}` (spec 7.2).
 */
DeclGroup *Parser::parse_trait() {
    Loc loc = advance().loc;
    TraitDecl *trait = _ast.make<TraitDecl>(loc);
    trait->name = expect_declared_name("a trait name");
    trait->self_param.name = Ident{"Self", trait->name.loc};

    // std::ops' operator traits alone have defaults, `Self` each (spec 8.2, 8.8).
    _self_scope = _is_std_ops ? SelfScope::Signature : SelfScope::None;
    _trait = trait;

    if (bool operators = _is_std_ops; at("<")) {
        trait->type_params = parse_type_params(operators);
        reject_type_defaults(operators ? std::vector<TypeParam>{} : trait->type_params);
    }

    _self_scope = SelfScope::Signature;
    push_type_params(trait->type_params);
    trait->signature_end = previous_end_loc();
    mark(_pos, TokenRole::Block);
    expect("{", "to open the trait");

    parse_items_until_brace(loc, "trait", trait->items,
                            [this] { return parse_impl_or_trait_function(DeclContext::Trait); });
    trait->end_loc = advance().loc;
    accept(";");
    _self_scope = SelfScope::None;
    _trait = nullptr;
    pop_scope();

    DeclGroup *group = _ast.make<DeclGroup>(GroupKind::Trait, loc);
    group->trait = trait;

    return group;
}

/**
 * Inside impls and traits `static` means only "no self" (spec 3.1): methods get the generated `self` parameter, and
 * the storage class is dropped, because impl functions are never module-private.
 */
void Parser::apply_static(DeclGroup *group) {
    bool is_static = (group->storage & STORAGE_STATIC) != 0;
    group->storage = static_cast<uint8_t>(group->storage & ~STORAGE_STATIC);
    Decl *decl = group->decl;

    if (is_static && decl->const_self) {
        fatal(decl->name.loc, "static function '" + decl->name.name + "' has no 'self' to make const (spec 3.1)");
    }

    decl->has_self = !is_static;

    if (decl->has_self) {
        add_self_parameter(decl);
    }
}

/** Insert `[[maybe_unused]] Self *self`, `const Self *self` in a const method, as the first parameter (spec 3.1). */
void Parser::add_self_parameter(Decl *method) {
    Loc loc = method->name.loc;
    Type *self_type = _ast.make<Type>(TypeKind::Named, loc);
    self_type->name.segments.push_back(Ident{"Self", loc});
    self_type->quals = method->const_self ? QUAL_CONST : 0;

    Type *pointer = _ast.make<Type>(TypeKind::Pointer, loc);
    pointer->base = self_type;

    Param self;
    self.name = Ident{"self", method->type->loc};  // at the `(`, where Cove declares it (spec 3.1)
    self.type = pointer;
    Attribute &unused = self.attrs.edit().emplace_back();    // a method need not read the receiver it never declared
    unused.name = unused.spelling = "maybe_unused";

    std::vector<Param> &params = method->type->params.edit();
    params.insert(params.begin(), std::move(self));
}

/**
 * Parse declaration specifiers: storage classes, qualifiers, attributes, alignment and exactly one type.
 *
 * @param force_type_name - accept an unknown identifier as the type name if no type has been seen yet.
 */
void Parser::parse_decl_specifiers(DeclGroup &spec, DeclContext ctx, bool force_type_name) {
    const Nested level(_depth, _depth + 1);
    spec.loc = peek().loc;
    uint64_t specifiers = 0;
    std::vector<size_t> words;  // the keywords `specifiers` adds up, for Module::type_words
    Type *explicit_type = nullptr;
    Type *bitint = nullptr;  // the type `bitint(N)` gives, made at the keyword for its width (parse_bitint_width)
    uint8_t quals = 0;

    while (true) {
        uint8_t qual = qualifier_bit(peek());

        if (at_attribute_start()) {
            // `[[exact]]` comes before a parameter's type, ahead of its other specifiers (spec 7.13), and `[[cpu]]`
            // among a file-scope or impl declaration's (spec 7.18).
            bool first = specifiers == 0 && explicit_type == nullptr && quals == 0 && spec.storage == 0;
            bool declaration = ctx == DeclContext::TopLevel || ctx == DeclContext::Impl;
            AttributePlace place = ctx == DeclContext::Param && first ? AttributePlace::Parameter
                                   : declaration                      ? AttributePlace::Declaration
                                                                      : AttributePlace::Other;
            append(spec.attrs, parse_attributes(place));
        } else if (parse_storage_or_function_specifier(spec)) {
            continue;
        } else if (qual != 0 && !(at("atomic") && at("(", 1))) {
            quals |= qual;
            advance();
        } else if (at("alignas")) {
            parse_alignment_specifier(spec, ctx);
        } else if (explicit_type == nullptr && at("bitint")) {
            bitint = _ast.make<Type>(TypeKind::Builtin, spec.loc);
            parse_bitint_width(bitint);
            specifiers = add_specifier(specifiers, BITINT);
        } else if (explicit_type == nullptr && peek().kind == TokenKind::Keyword &&
                   specifier_weight(peek().text) != 0) {
            words.push_back(_pos);
            specifiers = add_specifier(specifiers, specifier_weight(advance().text));
        } else if (explicit_type == nullptr && specifiers == 0 && at("(") && allows_return_list(ctx) &&
                   (spec.storage & STORAGE_AUTO) == 0) {
            // After `auto`, a `(` starts a declarator, whose parentheses parse_declarator reports.
            explicit_type = parse_return_list();
        } else if (Type *type = explicit_type == nullptr && specifiers == 0
                                    // After `auto`, a name is the declarator's unless it is a type (C23 inference).
                                    ? parse_explicit_type_specifier(
                                          force_type_name && (spec.storage & STORAGE_AUTO) == 0, ctx)
                                    : nullptr) {
            explicit_type = type;

            // A named definition ends at its closing brace (spec 7.2): what follows belongs to the next declaration.
            if (type->kind == TypeKind::Tag && type->tag->has_body && type->tag->has_name()) {
                break;
            }
        } else {
            break;
        }
    }

    if (explicit_type == nullptr && specifiers != 0) {
        std::optional<BuiltinKind> kind = builtin_kind(specifiers);
        bool complex = (specifiers & (COMPLEX * MAX_COUNT)) != 0;

        bool real = (specifiers & ((FLOAT + DOUBLE) * MAX_COUNT)) != 0;

        if (!kind && complex && !real && specifiers != COMPLEX) {
            error(spec.loc, "a complex integer type is GCC's, not Cove's: use 'double complex', or a struct of two "
                            "integers (spec 7.1)");
            kind = BuiltinKind::DoubleComplex;
        }

        if (!kind) {
            // Either name with another type keyword, as in a pasted `typedef unsigned __int128 uint128_t;` (spec 7.10).
            bool names_128 = (specifiers & ((INT128_T + UINT128_T) * MAX_COUNT)) != 0;
            fatal(spec.loc, std::string("invalid combination of type specifiers") +
                                (names_128 ? "; 'int128_t' and 'uint128_t' are built-in type names (spec 7.10)" : ""));
        }

        explicit_type = bitint != nullptr ? bitint : _ast.make<Type>(TypeKind::Builtin, spec.loc);
        explicit_type->builtin = *kind;
        std::ranges::transform(words, std::back_inserter(_type_words),
                               [&](size_t at) { return std::pair(at, *kind); });
    }

    if (explicit_type != nullptr && (spec.storage & STORAGE_AUTO) != 0) {
        error(spec.loc, "'auto' with a type is C's storage class, which means nothing beyond the default: delete "
                        "'auto', or the type for C23's inference (spec 7.1)");
    }

    if (explicit_type == nullptr && (spec.storage & STORAGE_AUTO) != 0) {
        explicit_type = _ast.make<Type>(TypeKind::Inferred, spec.loc);
    }

    // `extern (int, Error) f(void);` in a block: specifiers before the list make it a declaration, not a cast.
    if (explicit_type == nullptr && at("(") && !allows_return_list(ctx)) {
        fail_here(std::string(RETURN_LIST_PLACEMENT));
    }

    if (explicit_type == nullptr) {
        fail_here("expected a type, found " + std::string(peek().kind == TokenKind::Eof ? "end of file" : peek().text));
    }

    explicit_type->quals |= quals;

    // `float<4>`, `unsigned char<16>`, `Real<2>`: a vector of the built-in or named type (spec 7.11); `float<3,4>`: a
    // matrix of 3 columns of `float<4>`, whose element the checker judges: a keyword or a type parameter (7.17).
    if (at("<") && (explicit_type->kind == TypeKind::Builtin || explicit_type->kind == TypeKind::Named)) {
        auto count = [this] {
            if (peek().kind != TokenKind::Number) {
                fail_here(std::string(LANE_COUNT_RULE));
            }

            return Ident{std::string(peek().text), advance().loc};
        };

        mark(_pos, TokenRole::Angle);
        advance();
        explicit_type->rare.edit().lanes = count();

        if (accept(",")) {
            mark(_pos - 1, TokenRole::Tight);
            explicit_type->rare.edit().columns = explicit_type->rare->lanes;
            explicit_type->rare.edit().lanes = count();
        }

        close_angle();
    }

    spec.base = explicit_type;
    check_specifiers_allowed(spec, ctx);
}

/** Parse a return type list `(T1, T2, …)` in place of a type specifier (spec 6.2). */
Type *Parser::parse_return_list() {
    mark(_pos, TokenRole::Spaced);  // `[[discardable]] (K, bool)`: a `(` after `]` would read as a call's
    Type *list = _ast.make<Type>(TypeKind::Results, advance().loc);

    do {
        Type *element = parse_type_name(true);

        // An array field could not be copied out by `auto` temporaries or `T x = tmp._0;` in the lowering (spec 7.4).
        if (element->kind == TypeKind::Array) {
            fatal(element->loc, "a return type list cannot hold an array type (spec 6.2)");
        }

        list->results.push_back(element);
    } while (accept(","));

    expect(")", "to close the return type list");

    // One type in parentheses is just a parenthesized return type, which the list syntax does not allow.
    constexpr size_t MIN_RETURN_LIST_TYPES = 2;

    if (list->results.size() < MIN_RETURN_LIST_TYPES) {
        fatal(list->loc, "a return type list needs at least two types; write a single return type without parentheses "
                        "(spec 6.2)");
    }

    return list;
}

/** Reject a return type list anywhere but directly on a function: in a typedef or a pointer declarator (spec 6.2). */
void Parser::check_return_list_declaration(const DeclGroup &group) const {
    const Decl *decl = group.decl;

    if ((group.storage & STORAGE_TYPEDEF) != 0) {
        fatal(decl->name.loc, "a function with a return type list cannot be declared with typedef (spec 6.2)");
    }

    if (decl->type->kind != TypeKind::Function || decl->type->base != group.base) {
        fatal(decl->name.loc, "a return type list can only be the return type of a function, as in '(int, Error) "
                             "parse(const char *s)'; a pointer to the list or to such a function is not supported "
                             "(spec 6.2)");
    }
}

void Parser::check_specifiers_allowed(const DeclGroup &spec, DeclContext ctx) const {
    bool storage_ok = true;

    switch (ctx) {
    case DeclContext::TopLevel:
    case DeclContext::Block:
    case DeclContext::ForInit:
        break;
    case DeclContext::Param:
        storage_ok = spec.storage == 0;    // `inline` marks a parameter whose functions split copies (spec 8.1)
        break;
    case DeclContext::Member:
    case DeclContext::TypeName:
        storage_ok = spec.storage == 0 && !spec.is_inline;
        break;
    case DeclContext::Impl:
    case DeclContext::Trait:
        if ((spec.storage & ~STORAGE_STATIC) != 0) {
            fatal(spec.loc, "only 'static' is allowed on a function in an impl or trait (spec 3.1)");
        }

        break;
    }

    if (!storage_ok) {
        fatal(spec.loc, "storage-class or function specifier not allowed here");
    }

    // A parameter or a type name keeps no alignment, and C allows one only on a compound literal's type (C23 6.7.6).
    bool aligned = spec.align_type != nullptr || spec.align_expr != nullptr;

    if (aligned && ctx == DeclContext::Param) {
        fatal(spec.loc, "'alignas' cannot apply to a parameter (C23 6.7.6)");
    }

    if (aligned && ctx == DeclContext::TypeName) {
        fatal(spec.loc, "'alignas' cannot stand in a type name: C23 allows it only on a compound literal's type, which "
                        "Cove does not support (spec 7.1)");
    }
}

bool Parser::parse_storage_or_function_specifier(DeclGroup &spec) {
    for (const auto &[keyword, bit] : STORAGE_KEYWORDS) {
        if (accept(keyword)) {
            spec.storage |= bit;

            return true;
        }
    }

    if (Loc at = peek().loc; accept("inline")) {
        spec.is_inline = true;
        spec.inline_loc = at;

        return true;
    }

    return false;
}

void Parser::parse_alignment_specifier(DeclGroup &spec, DeclContext ctx) {
    advance();
    expect("(", "after alignas");
    DeclGroup *group = &spec;
    auto parse = [group](Parser &p) {
        if (p.at_type_name_start(0)) {
            group->align_type = p.parse_type_name(false);
        } else {
            group->align_expr = p.parse_conditional();
        }
    };

    // A parameter's or a type name's specifiers are a temporary that keeps no alignment, read at once.
    if (ctx == DeclContext::Param || ctx == DeclContext::TypeName) {
        parse(*this);
    } else {
        parse_or_defer(")", "to close alignas", false, parse);
    }

    expect(")", "to close alignas");
}

/** Parse `bitint(N)`'s width into `type`, the builtin type it gives. */
void Parser::parse_bitint_width(Type *type) {
    advance();
    expect("(", "after bitint");
    parse_or_defer(")", "to close bitint", false, [type](Parser &p) { type->bitint_width = p.parse_conditional(); });
    expect(")", "to close bitint");
}

/** Parse a type specifier that is not a builtin keyword, or return null if there is none at the cursor. */
Type *Parser::parse_explicit_type_specifier(bool force_type_name, DeclContext ctx) {
    if (at("struct") || at("union") || at("enum")) {
        return parse_tag_specifier(ctx);
    }

    if (at("typeof") || at("typeof_unqual")) {
        return parse_typeof_specifier();
    }

    if (at("atomic") && at("(", 1)) {
        return parse_atomic_specifier();
    }

    if (at("compose")) {
        reject_unsupported_keyword();
    }

    const MacroAnswer *macro = macro_answer(0);
    size_t name_at = macro != nullptr ? path_length(0) - 1 : 0;  // the macro's name, after a qualifier `m::`

    // A macro call that names a type is printed as written, its arguments being C tokens (spec 2.4).
    if (macro != nullptr && macro->type != nullptr) {
        Type *type = _ast.make<Type>(TypeKind::Macro, peek().loc);
        type->rare.edit().macro_text = macro_call_text(name_at);
        type->rare.edit().macro_answer = macro;
        declare_call_names(_scopes.empty() ? nullptr : macro, MacroAnswer::Scope::Block);
        type->name = parse_name_path();
        size_t open = _pos;
        skip_balanced();
        mark_verbatim(open + 1, _pos - 1);

        return type;
    }

    // Where only a type may come, the reason the call names none: libclang's, or that it declares (spec 2.4).
    if (macro != nullptr && force_type_name) {
        std::string text = macro_call_text(name_at);
        std::string_view module = name_at == 0 ? "" : peek().text;
        bool declares = std::ranges::count(macro->declares, MacroAnswer::Scope::Block, &MacroAnswer::Declared::scope) ||
                        _oracle.macro_declares_at_file_scope(module, peek(name_at).text, text);
        std::string why = declares ? "it expands to declarations, which Cove reads only in a function body; put the "
                                     "call in a header and import it with 'import c'"
                          : macro->problem.empty() ? "its expansion is an expression"
                                                   : "C reports \"" + macro->problem + "\"";
        fail_here("'" + text + "' does not name a type: " + why + " (spec 2.4)");
    }

    if (at_self_type(0) || (at_identifier() && (force_type_name || path_names_type(0)))) {
        Type *type = _ast.make<Type>(TypeKind::Named, peek().loc);
        type->name = parse_name_path();

        if (at("<") && !at_lane_count()) {
            type->name.type_args = parse_type_args();
        }

        return type;
    }

    return nullptr;
}

Type *Parser::parse_tag_specifier(DeclContext ctx) {
    const Token &keyword = advance();
    TagDecl *tag = _ast.make<TagDecl>(tag_kind_of(keyword.text), keyword.loc);
    tag->attrs = parse_attributes();

    if (at_identifier()) {
        tag->name = parse_name_path();
    }

    if (at("<")) {
        if (tag->kind != TagKind::Struct) {
            fail_here("only a struct can have type parameters (spec 8.2)");
        }

        tag->type_params = parse_type_params();

        if (!at("{")) {
            fail_here("a generic struct is declared with its body, as in 'struct List<T> { … }' (spec 8.2)");
        }
    }

    // C23 6.7.3.3: an enum with a fixed type is a definition or `enum E : T;`. A member declaration must declare a
    // member, so there a `:` with no body after it is not the type's but an unnamed bit-field's width. The shape
    // decides, so no type knowledge is needed.
    if (tag->kind == TagKind::Enum && at(":") && (ctx != DeclContext::Member || at_enum_body_after_base())) {
        mark(_pos, TokenRole::Spaced);
        advance();
        tag->enum_base = parse_type_name(true);
    }

    if (at("{")) {
        if (tag->name.is_qualified()) {
            fatal(tag->loc, "cannot define a " + std::string(keyword.text) + " with a qualified name");
        }

        tag->has_body = true;
        tag->signature_end = previous_end_loc();

        if (ctx == DeclContext::TypeName || ctx == DeclContext::Param) {
            error(tag->loc, "a struct, union or enum defined in a type name or a parameter list is not Cove: define it "
                            "before, and name it here (spec 7.1)");
        }

        if (tag->kind == TagKind::Enum) {
            parse_enum_body(tag);
        } else {
            parse_struct_body(tag);
        }
    } else if (!tag->has_name()) {
        fail_here("expected a name or '{' after '" + std::string(keyword.text) + "'");
    }

    // A tag declaration, a definition or `struct S;`, makes the tag a type name (spec 7.1); a tag only named does not.
    if (tag->has_name() && !tag->name.is_qualified() && (tag->has_body || at(";"))) {
        check_declared_name(tag->name.segments[0].name, tag->name.segments[0].loc);
        declare(tag->name.segments[0].name, true);
    }

    Type *type = _ast.make<Type>(TypeKind::Tag, keyword.loc);
    type->tag = tag;

    return type;
}

/**
 * True if the first `{`, `;`, `,` or `}` after the `:` at the cursor, outside parentheses and brackets, is a `{`, which
 * opens an enum's body after its fixed type; false at the end of the file or a bracket the `:` did not open.
 */
bool Parser::at_enum_body_after_base() const {
    int depth = 0;

    for (size_t ahead = 1; peek(ahead).kind != TokenKind::Eof && depth >= 0; ahead++) {
        if (depth == 0 && (at("{", ahead) || at(";", ahead) || at(",", ahead) || at("}", ahead))) {
            return at("{", ahead);
        }

        depth += at("(", ahead) || at("[", ahead) ? 1 : at(")", ahead) || at("]", ahead) ? -1 : 0;
    }

    return false;
}

void Parser::parse_struct_body(TagDecl *tag) {
    mark(_pos, TokenRole::Block);
    expect("{", "");

    push_type_params(tag->type_params);

    parse_items_until_brace(tag->loc, "struct body", tag->members, [this, tag] {
        return at("compose") ? parse_compose_member(*tag) : parse_declaration(DeclContext::Member, true);
    });
    pop_scope();
    tag->body_end = advance().loc;
}

/**
 * Parse `compose T name;` or `compose struct X name;` (spec 5.1): a member group whose one declarator has the type name
 * T, or a reference to the struct tag X, as its type.
 */
DeclGroup *Parser::parse_compose_member(const TagDecl &tag) {
    Loc loc = advance().loc;

    if (tag.kind == TagKind::Union) {
        fatal(loc, "'compose' is only allowed in a struct body, not in a union (spec 5.1)");
    }

    if (!at_identifier() && !at("struct")) {
        fail_here("expected a struct type name after 'compose' (spec 5.1)");
    }

    Type *type = _ast.make<Type>(TypeKind::Named, peek().loc);

    // A tag reference with no body, which declares no type name, unlike parse_tag_specifier.
    if (accept("struct")) {
        type->kind = TypeKind::Tag;
        type->tag = _ast.make<TagDecl>(TagKind::Struct, type->loc);
        type->tag->name = parse_name_path();
    } else {
        type->name = parse_name_path();

        if (at("<")) {
            type->name.type_args = parse_type_args();
        }
    }

    if (at("*")) {
        fail_here("cannot compose through a pointer; v0 composes by value only (spec 5.1, 9)");
    }

    DeclGroup *group = _ast.make<DeclGroup>(GroupKind::Declarations, loc);
    group->base = type;
    group->is_compose = true;

    Decl *decl = _ast.make<Decl>();
    decl->name = expect_declared_name("the name of the composed field");
    decl->signature_end = previous_end_loc();
    decl->type = type;
    decl->group = group;
    group->decl = decl;

    if (!accept(";")) {
        fail_here("a compose member declares one field by value, as in 'compose T name;' (spec 5.1)");
    }

    decl->end_loc = previous_loc();

    return group;
}

void Parser::parse_enum_body(TagDecl *tag) {
    mark(_pos, TokenRole::Block);
    expect("{", "");

    while (!at("}")) {
        mark_item(_pos);
        Enumerator &enumerator = tag->enumerators.emplace_back();
        enumerator.owner = tag;
        enumerator.name = expect_declared_name("an enumerator name");
        enumerator.attrs = parse_attributes();

        if (accept("=")) {
            size_t index = tag->enumerators.size() - 1;
            parse_or_defer("}", "to close the enum", true,
                           [tag, index](Parser &p) { tag->enumerators[index].value = p.parse_conditional(); });
        }

        tag->enumerators.back().end = previous_end_loc();

        // After its value, as C23 6.2.1 scopes it.
        declare(tag->enumerators.back().name.name, false);

        if (!accept(",")) {
            break;
        }
    }

    tag->body_end = expect("}", "to close the enum").loc;
}

Type *Parser::parse_typeof_specifier() {
    const Token &keyword = advance();
    Type *type = _ast.make<Type>(TypeKind::Typeof, keyword.loc);
    type->rare.edit().typeof_unqual = keyword.is("typeof_unqual");
    expect("(", "after typeof");
    parse_or_defer(")", "to close typeof", false, [type](Parser &p) {
        if (p.at_type_name_start(0)) {
            type->rare.edit().typeof_type = p.parse_type_name(false);
        } else {
            type->rare.edit().typeof_expr = p.parse_expression();
        }
    });
    expect(")", "to close typeof");

    return type;
}

Type *Parser::parse_atomic_specifier() {
    Type *type = _ast.make<Type>(TypeKind::AtomicSpecifier, advance().loc);
    expect("(", "after atomic");
    type->base = parse_type_name(true);  // `atomic(` takes only a type
    expect(")", "to close atomic");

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
    const Nested level(_depth, _depth + 1);

    for (; at("*"); _depth++) {
        mark(_pos, TokenRole::Pointer);
        Type *pointer = _ast.make<Type>(TypeKind::Pointer, advance().loc);
        pointer->base = base;
        pointer->attrs = parse_attributes();
        pointer->quals = parse_type_qualifiers();
        base = pointer;
    }

    if (at_nested_declarator(mode)) {
        // Only where the declarator must name: a parameter's `(T)` may be a function type (at_nested_declarator).
        if (mode == DeclaratorMode::Named && at_identifier(1)) {
            error(peek(1).loc, "parentheses around the name '" + std::string(peek(1).text) + "' are not Cove: delete "
                               "them (spec 7.1)");
        }

        return parse_nested_declarator(base, mode, out);
    }

    if (mode != DeclaratorMode::Abstract && at_identifier()) {
        out.name = expect_declared_name("a name");

        if (mode == DeclaratorMode::Named && at("<")) {
            out.type_params = parse_type_params();
        }

        out.attrs = parse_attributes(out.typedef_name ? AttributePlace::TypedefName : AttributePlace::Other);
    } else if (mode == DeclaratorMode::Named) {
        fail_here("expected a name, found " + std::string(peek().text));
    }

    // The type parameters are type names in the parameter list.
    push_type_params(out.type_params);
    Type *type = parse_declarator_suffix(base);
    pop_scope();

    return type;
}

/**
 * Parse `( inner ) suffix`. The suffix applies before the inner declarator, so it is parsed first and the inner
 * declarator is then re-parsed around the result (the chibicc technique).
 */
Type *Parser::parse_nested_declarator(Type *base, DeclaratorMode mode, DeclaratorName &out) {
    size_t open = _pos;
    mark(open, TokenRole::Spaced);  // `T (*f)(int)`: a call's `(` would follow a name directly
    skip_balanced();
    Type *outer = parse_declarator_suffix(base);
    size_t resume = _pos;

    _pos = open + 1;
    Type *type = parse_declarator(outer, mode, out);
    expect(")", "to close the declarator");
    _pos = resume;

    return type;
}

/**
 * True if a `(` at the cursor starts a parenthesized declarator rather than a parameter list. A declarator that must
 * declare a name reads `( name` as one without asking whether the name is a type: with a type there the declaration
 * would declare no name, which C does not allow.
 */
bool Parser::at_nested_declarator(DeclaratorMode mode) const {
    if (!at("(")) {
        return false;
    }

    if (at("*", 1) || at("(", 1) || at_attribute_start(1)) {
        return true;
    }

    bool named = mode == DeclaratorMode::Named;

    return at_identifier(1) && (named || (mode == DeclaratorMode::Either && !path_names_type(1)));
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
    const Nested level(_depth, _depth + 1);
    Type *array = _ast.make<Type>(TypeKind::Array, advance().loc);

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
        array->rare.edit().star_loc = advance().loc;
    } else if (!at("]")) {
        parse_or_defer("]", "to close the array size", false,
                       [array](Parser &p) { array->array_size = p.parse_assignment(); });
    }

    expect("]", "to close the array size");
    array->base = parse_declarator_suffix(base);

    return array;
}

Type *Parser::parse_function_suffix(Type *base) {
    Type *function = _ast.make<Type>(TypeKind::Function, advance().loc);
    function->base = base;
    push_scope();

    if (at("void") && at(")", 1)) {
        advance();
    } else if (!at(")")) {
        parse_parameter_list(function);
    }

    function->end_loc = expect(")", "to close the parameter list").loc;
    pop_scope();

    return function;
}

void Parser::parse_parameter_list(Type *function) {
    while (true) {
        if (accept("...")) {
            function->variadic = true;

            if (at_identifier()) {
                parse_va_param(function);
            }

            break;
        }

        DeclGroup spec;
        parse_decl_specifiers(spec, DeclContext::Param, true);
        DeclaratorName name;
        Param param;
        param.loc = spec.loc;
        param.type = parse_declarator(spec.base, DeclaratorMode::Either, name);
        param.name = name.name;
        param.attrs = spec.attrs;
        param.is_inline = spec.is_inline;
        param.inline_loc = spec.inline_loc;
        append(param.attrs, name.attrs);

        if (!name.name.name.empty()) {
            declare(name.name.name, false);
        }

        function->params.push_back(std::move(param));

        // A default (spec 7.15), in an Initializer, which stays put as parameters and a method's `self` are added.
        if (accept("=")) {
            Initializer *value = _ast.make<Initializer>(peek().loc);
            function->params.edit().back().default_value = value;
            parse_or_defer(")", "to close the parameter list", true,
                           [value](Parser &p) { value->expr = p.parse_assignment(); });
        }

        if (!at(",")) {
            break;
        }

        function->commas.push_back(advance().loc);
    }
}

/**
 * The name after `...` in a parameter list: a named variadic parameter, a va_list in the body (spec 7.6). Its type is
 * `va_list` as written, which name resolution leaves alone, so it prints as C's name. The wrapper passes the
 * parameters before it on by name, so they must all have one.
 */
void Parser::parse_va_param(Type *function) {
    Param &param = function->rare.edit().va_param;
    param.name = expect_declared_name("a parameter name");
    param.type = _ast.make<Type>(TypeKind::Named, param.name.loc);
    param.type->name.segments.push_back(Ident{"va_list", param.name.loc});

    for (const Param &fixed : function->params) {
        if (fixed.name.name.empty()) {
            fatal(param.name.loc, "a function with a named variadic parameter names every parameter before it, which "
                                  "it passes on (spec 7.6)");
        }
    }
}

/** Parse a type name, as in casts and sizeof: specifiers plus an abstract declarator. */
Type *Parser::parse_type_name(bool force_type_name) {
    DeclGroup spec;
    parse_decl_specifiers(spec, DeclContext::TypeName, force_type_name);
    DeclaratorName unused;

    return parse_declarator(spec.base, DeclaratorMode::Abstract, unused);
}

Initializer *Parser::parse_initializer() {
    if (at("{")) {
        return parse_initializer_list();
    }

    Initializer *init = _ast.make<Initializer>(peek().loc);
    init->expr = parse_assignment();
    init->end = previous_end();

    return init;
}

Initializer *Parser::parse_initializer_list() {
    const Nested level(_depth, _depth + 1);
    Initializer *init = _ast.make<Initializer>(expect("{", "").loc);
    init->is_list = true;

    while (!at("}")) {
        InitItem item;

        if (at_identifier() && at(":", 1)) {
            fail_here("'" + std::string(peek().text) + ": value' is GCC's old designator: write '." +
                      std::string(peek().text) + " = value' (spec 7.1)");
        }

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
    init->end = previous_end();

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

            if (at("...")) {
                fail_here("a range designator is GCC's, not Cove's: write each index, or fill the array in a loop "
                          "(spec 7.1)");
            }

            expect("]", "to close the designator");
        } else {
            return designators;
        }

        designators.push_back(std::move(designator));
    }
}

} // namespace cove
