#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "program.h"
#include "sema/types.h"

// Private to the type checker: the Checker class shared by check.cpp (traversal, statements, must-use),
// check_expr.cpp (expression types, auto-deref), check_type.cpp (semantic types, member lookup) and check_impl.cpp
// (trait conformance, method calls).

namespace cove {

/** The outcome of looking up member `m` in a struct or union (spec 3.4 steps 2–4, 4.1 rule 3). */
struct MemberLookup {
    enum class Outcome : uint8_t {
        Field,
        /** An impl function: the method, or failing that a static function, which the caller reports. */
        Method,
        /** The type is complete, has no such field and no impl function in scope defines the name. */
        NotFound,
        /** Several trait impls in scope define the name (spec 3.4 step 4). */
        Ambiguous,
        /**
         * The members are unknown (a tag from C, a Cove tag never defined, or a tag whose fields are being built) and
         * no impl function was found.
         */
        Incomplete,
    };

    Outcome outcome = Outcome::NotFound;

    /** Field: the field. */
    const Field *field = nullptr;

    /** Method: the impl function. NotFound: an impl function of that name out of scope, for a hint (spec 3.5). */
    const Symbol *function = nullptr;

    /** Ambiguous: the trait impls' functions. Default-initialized so designated initializers may omit it. */
    std::vector<const Symbol *> candidates{};
};

/** Types every expression of the modules it is given. */
class Checker {
public:
    Checker(TypeTable &types, const ImplTable &impls);

    /** Check trait conformance and method/field clashes of every impl block (spec 3.3, 3.4). */
    void check_impls();

    /** Check every declaration and function body of `module`. */
    void check_module(Module &module);

private:
    // check.cpp: traversal, mirroring Resolver
    void check_definitions(DeclGroup *group);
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
    static const Symbol *called_function(const Expr *call);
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
    const SemType *function_result(const SemType *callee);
    const SemType *index_type(Expr *expr);
    const SemType *member_type(Expr *expr);
    const SemType *member_target(Expr *expr, const SemType *object);
    MemberLookup find_member(Expr *member);
    void report_member_lookup(const Expr *member, const SemType *target, const MemberLookup &found);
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
    MemberLookup lookup_impl_member(const Symbol &type, const std::string &name);

    // check_impl.cpp: impl blocks and method calls (spec 3.3, 3.4)
    void check_field_clashes(const ImplInfo &impl);
    void check_trait_conformance(const ImplInfo &impl);
    void check_trait_function(const ImplInfo &impl, const Decl &declared, const Decl &defined);
    const SemType *member_call_type(Expr *call);
    const SemType *method_call_type(Expr *call, const Symbol &function);
    const SemType *trait_call_type(Expr *call);
    static void report_missing_trait_impl(const Expr *call, const SemType *type, const Symbol &trait,
                                          const ImplInfo *impl);

    TypeTable &_types;
    const ImplTable &_impls;

    /** The module being checked; impl functions are looked up from it (spec 3.5). */
    const Module *_module = nullptr;

    std::unordered_map<const Decl *, const SemType *> _decl_types;
    std::unordered_set<const Decl *> _decls_in_progress;
    std::unordered_map<const Param *, const SemType *> _param_types;
};

} // namespace cove
