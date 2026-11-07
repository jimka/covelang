#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "program.h"
#include "sema/types.h"

// Private to the type checker: the Checker class shared by check.cpp (traversal, statements, must-use),
// check_expr.cpp (expression types, auto-deref) and check_type.cpp (semantic types, member lookup).

namespace cove {

/** The outcome of looking up member `m` in a struct or union (spec 4.1 rule 3). */
struct MemberLookup {
    enum class Outcome : uint8_t {
        Found,
        /** The type is complete and has no such member. */
        NotFound,
        /** The members are unknown: a tag from C, a Cove tag never defined, or a tag whose fields are being built. */
        Incomplete,
    };

    Outcome outcome = Outcome::NotFound;
    const Field *field = nullptr;
};

/** Types every expression of the modules it is given. */
class Checker {
public:
    explicit Checker(TypeTable &types);

    /** Check every declaration and function body of `module`. */
    void check_module(Module &module);

private:
    // check.cpp: traversal, mirroring Resolver
    void check_group(DeclGroup *group);
    void check_type_exprs(Type *type);     // mirrors Resolver::resolve_type
    void check_derived_exprs(Type *type);  // mirrors Resolver::resolve_derived (array sizes, parameter types)
    void check_base_exprs(Type *type);     // mirrors Resolver::resolve_base
    void check_tag(TagDecl *tag);          // member groups and enumerator values
    void check_initializer(Initializer *init);
    void check_stmt(Stmt *stmt);

    // check.cpp: must-use (spec 6)
    void warn_if_discarded(const Expr *expr);
    void warn_unused_result(const Expr *call);
    static bool is_discardable(const Symbol &function);

    // check_expr.cpp
    const SemType *check_expr(Expr *expr);    // memoized in expr->sem; null in, null out
    const SemType *compute_type(Expr *expr);  // one switch over ExprKind, one helper call per case
    const SemType *name_type(const NamePath &path);
    const SemType *literal_type(const Expr *expr);
    const SemType *unary_type(Expr *expr);
    const SemType *binary_type(Expr *expr);
    const SemType *additive_type(const std::string &op, const SemType *lhs, const SemType *rhs);
    const SemType *conditional_type(Expr *expr);
    const SemType *pointer_branch_type(const SemType *a, const SemType *b);
    const SemType *comma_type(Expr *expr);
    const SemType *call_type(Expr *expr);
    const SemType *index_type(Expr *expr);
    const SemType *member_type(Expr *expr);
    const SemType *member_target(Expr *expr, const SemType *object);
    const SemType *member_of_record(const Expr *expr, const SemType *target);
    const SemType *assign_type(Expr *expr);
    const SemType *sizeof_type(Expr *expr);
    const SemType *cast_type(Expr *expr);
    const SemType *operand_type(Expr *expr);
    const SemType *generic_type(Expr *expr);
    const SemType *integer_literal_type(const std::string &text);
    const SemType *float_literal_type(const std::string &text);

    // check_type.cpp
    const SemType *lower_type(const Type *type);
    const SemType *lower_base(const Type *base);
    const SemType *lower_named(const NamePath &path);
    const SemType *lower_tag(const TagDecl *tag);
    const SemType *decl_type(const Decl *decl);
    const SemType *param_type(const Param &param);
    const std::vector<Field> *fields_of(TagInfo &tag);
    void collect_fields(const TagDecl &def, std::vector<Field> &out);
    MemberLookup lookup_member(TagInfo &tag, const std::string &name);

    TypeTable &_types;
    std::unordered_map<const Decl *, const SemType *> _decl_types;
    std::unordered_set<const Decl *> _decls_in_progress;
    std::unordered_map<const Param *, const SemType *> _param_types;
};

} // namespace cove
