// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "parse/ast.h"

#include "lex/words.h"

namespace cove {

Loc NamePath::loc() const {
    return segments.empty() ? Loc{} : from_c ? segments.back().loc : segments.front().loc;
}

bool NamePath::is_qualified() const {
    return segments.size() > 1;
}

std::string NamePath::spelling() const {
    std::string out;

    for (size_t i = from_c ? segments.size() - 1 : 0; i < segments.size(); i++) {
        out += (out.empty() ? "" : "::") + segments[i].name;
    }

    return out;
}

const Attribute *find_attribute(const Attributes &attrs, std::string_view name) {
    for (const Attribute &attr : attrs) {
        if (attr.spelling == name) {
            return &attr;
        }
    }

    return nullptr;
}

std::string CDocEntry::base() const {
    return keyword.empty() ? name.name : keyword + " " + name.name;
}

std::string CDocEntry::key() const {
    return member.name.empty() ? base() : base() + "." + member.name;
}

bool is_cove_attribute(const Attribute &attr) {
    return find_word(WordKind::CoveAttribute, attr.spelling) != nullptr;
}

std::string canonical_attribute_name(std::string_view name) {
    // `__name__` has two underscores on each side
    bool wrapped = name.size() > 4 && name.starts_with("__") && name.ends_with("__");

    return std::string(wrapped ? name.substr(2, name.size() - 4) : name);
}

std::string_view builtin_spelling(BuiltinKind kind, Spelling spelling) {
    switch (kind) {
    case BuiltinKind::Void:
        return "void";
    case BuiltinKind::Bool:
        return "bool";
    case BuiltinKind::Char:
        return "char";
    case BuiltinKind::SignedChar:
        return "signed char";
    case BuiltinKind::UnsignedChar:
        return "unsigned char";
    case BuiltinKind::Short:
        return "short";
    case BuiltinKind::UnsignedShort:
        return "unsigned short";
    case BuiltinKind::Int:
        return "int";
    case BuiltinKind::UnsignedInt:
        return "unsigned int";
    case BuiltinKind::Long:
        return "long";
    case BuiltinKind::UnsignedLong:
        return "unsigned long";
    case BuiltinKind::LongLong:
        return "long long";
    case BuiltinKind::UnsignedLongLong:
        return "unsigned long long";
    case BuiltinKind::Int128:
        return "int128_t";
    case BuiltinKind::UnsignedInt128:
        return "uint128_t";
    case BuiltinKind::Float:
        return "float";
    case BuiltinKind::Double:
        return "double";
    case BuiltinKind::LongDouble:
        return "long double";
    case BuiltinKind::FloatComplex:
        return spelling == Spelling::C ? "float _Complex" : "float complex";
    case BuiltinKind::DoubleComplex:
        return spelling == Spelling::C ? "double _Complex" : "double complex";
    case BuiltinKind::LongDoubleComplex:
        return spelling == Spelling::C ? "long double _Complex" : "long double complex";
    case BuiltinKind::BitInt:
        return spelling == Spelling::C ? "_BitInt" : "bitint";
    case BuiltinKind::UnsignedBitInt:
        return spelling == Spelling::C ? "unsigned _BitInt" : "unsigned bitint";
    }

    return "int";
}

bool is_derived(TypeKind kind) {
    return kind == TypeKind::Pointer || kind == TypeKind::Array || kind == TypeKind::Function;
}

const Type *under_pointers(const Type *type) {
    while (type->kind == TypeKind::Pointer) {
        type = type->base;
    }

    return type;
}

std::string_view tag_keyword(TagKind kind) {
    switch (kind) {
    case TagKind::Struct:
        return "struct";
    case TagKind::Union:
        return "union";
    case TagKind::Enum:
        return "enum";
    }

    return "struct";
}

bool TagDecl::has_name() const {
    return !name.segments.empty();
}

bool Decl::is_function() const {
    return type != nullptr && type->kind == TypeKind::Function;
}

bool Decl::has_va_param() const {
    return is_function() && !type->rare->va_param.name.name.empty();
}

size_t Expr::argument_position(size_t written) const {
    for (size_t i = 0, seen = 0; i < called->filled.size(); i++) {
        if (called->filled[i] == nullptr && seen++ == written) {
            return i;
        }
    }

    return written;
}

bool ImplDecl::is_trait_impl() const {
    return !trait.segments.empty();
}

TagDecl *DeclGroup::defined_tag() const {
    if (base == nullptr || base->kind != TypeKind::Tag || !base->tag->has_body) {
        return nullptr;
    }

    return base->tag;
}

std::vector<Expr *> comma_operands(Expr *expr) {
    if (expr->kind != ExprKind::Comma) {
        return {expr};
    }

    std::vector<Expr *> operands = comma_operands(expr->lhs);
    operands.push_back(expr->rhs);

    return operands;
}

std::string qualifiers_text(uint8_t quals, Spelling spelling) {
    std::string out;
    out += (quals & QUAL_CONST) != 0 ? "const " : "";
    out += (quals & QUAL_VOLATILE) != 0 ? "volatile " : "";
    out += (quals & QUAL_RESTRICT) != 0 ? "restrict " : "";
    out += (quals & QUAL_ATOMIC) != 0 ? (spelling == Spelling::C ? "_Atomic " : "atomic ") : "";

    return out;
}

bool is_discard(const Expr *expr) {
    return expr->kind == ExprKind::Name && !expr->name.is_qualified() && expr->name.spelling() == "_";
}

bool is_typed_discard(const DeclGroup &element) {
    return element.decl->name.name == "_";
}

std::string literal_text(const Expr &literal) {
    std::string text(literal.text);

    for (const Expr *piece : literal.args) {
        text += (text.empty() ? "" : " ") + (piece->kind == ExprKind::Name ? piece->name.spelling()
                                                                             : std::string(piece->text));
    }

    return text;
}

const Type *Binding::written_type() const {
    return decl() != nullptr ? decl()->type : param() != nullptr ? param()->type : nullptr;
}

const Expr *lane_group_of(const Expr *expr) {
    expr = strip_parens(expr);

    if (expr->swizzle && expr->access->member.name.size() > 1) {
        return expr;
    }

    // A subscript reaches a group only through a swizzle, whose result is a vector.
    return expr->swizzle || expr->kind == ExprKind::Index ? lane_group_of(expr->lhs) : nullptr;
}

const Expr *written_operand(const Expr &e) {
    bool stores = e.kind == ExprKind::Assign || e.kind == ExprKind::PostIncDec ||
                  (e.kind == ExprKind::Unary && (e.op == "++" || e.op == "--"));

    return stores ? e.lhs : nullptr;
}

} // namespace cove
