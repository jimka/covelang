#include "parse/ast.h"

namespace cove {

Loc NamePath::loc() const {
    return segments.empty() ? Loc{} : segments.front().loc;
}

bool NamePath::is_qualified() const {
    return segments.size() > 1;
}

std::string NamePath::spelling() const {
    std::string out;

    for (size_t i = 0; i < segments.size(); i++) {
        out += (i > 0 ? "::" : "") + segments[i].name;
    }

    return out;
}

std::string NamePath::emitted() const {
    return c_name.empty() ? spelling() : c_name;
}

const Attribute *find_attribute(const Attributes &attrs, std::string_view name) {
    for (const Attribute &attr : attrs) {
        if (attr.prefix.empty() && attr.name == name) {
            return &attr;
        }
    }

    return nullptr;
}

bool is_cove_attribute(const Attribute &attr) {
    return attr.prefix.empty() && (attr.name == "export" || attr.name == "discardable");
}

std::string_view builtin_spelling(BuiltinKind kind) {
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
    case BuiltinKind::Float:
        return "float";
    case BuiltinKind::Double:
        return "double";
    case BuiltinKind::LongDouble:
        return "long double";
    case BuiltinKind::FloatComplex:
        return "float _Complex";
    case BuiltinKind::DoubleComplex:
        return "double _Complex";
    case BuiltinKind::LongDoubleComplex:
        return "long double _Complex";
    case BuiltinKind::Decimal32:
        return "_Decimal32";
    case BuiltinKind::Decimal64:
        return "_Decimal64";
    case BuiltinKind::Decimal128:
        return "_Decimal128";
    case BuiltinKind::BitInt:
        return "_BitInt";
    case BuiltinKind::UnsignedBitInt:
        return "unsigned _BitInt";
    }

    return "int";
}

bool is_derived(TypeKind kind) {
    return kind == TypeKind::Pointer || kind == TypeKind::Array || kind == TypeKind::Function;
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

const std::string &Decl::emitted_name() const {
    return c_name.empty() ? name.name : c_name;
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

bool is_discard(const Expr *expr) {
    return expr->kind == ExprKind::Name && !expr->name.is_qualified() && expr->name.spelling() == "_";
}

Expr *Ast::new_expr(ExprKind kind, const Loc &loc) {
    Expr &node = _exprs.emplace_back();
    node.kind = kind;
    node.loc = loc;

    return &node;
}

Stmt *Ast::new_stmt(StmtKind kind, const Loc &loc) {
    Stmt &node = _stmts.emplace_back();
    node.kind = kind;
    node.loc = loc;

    return &node;
}

Type *Ast::new_type(TypeKind kind, const Loc &loc) {
    Type &node = _types.emplace_back();
    node.kind = kind;
    node.loc = loc;

    return &node;
}

TagDecl *Ast::new_tag(TagKind kind, const Loc &loc) {
    TagDecl &node = _tags.emplace_back();
    node.kind = kind;
    node.loc = loc;

    return &node;
}

Decl *Ast::new_decl() {
    return &_decls.emplace_back();
}

DeclGroup *Ast::new_group(GroupKind kind, const Loc &loc) {
    DeclGroup &node = _groups.emplace_back();
    node.kind = kind;
    node.loc = loc;

    return &node;
}

Initializer *Ast::new_initializer(const Loc &loc) {
    Initializer &node = _initializers.emplace_back();
    node.loc = loc;

    return &node;
}

ImplDecl *Ast::new_impl(const Loc &loc) {
    ImplDecl &node = _impls.emplace_back();
    node.loc = loc;

    return &node;
}

TraitDecl *Ast::new_trait(const Loc &loc) {
    TraitDecl &node = _traits.emplace_back();
    node.loc = loc;

    return &node;
}

} // namespace cove
