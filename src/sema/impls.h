// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "sema/symbols.h"
#include "sema/types.h"

// The program's impl blocks (spec 3), collected by declaration collection and looked up by name resolution (`T::f`)
// and the type checker (`x.m()`, `Tr::m(p)`).

namespace cove {

struct ImplTable;
struct Module;
struct SemType;
struct TagInfo;
class TypeTable;

/** One impl block after collection. */
struct ImplInfo {
    ImplDecl *decl = nullptr;

    /** The module containing the impl; it decides where the functions can be called (spec 3.5). */
    Module *module = nullptr;

    /**
     * The struct T: the generic's symbol for a generic impl, the family's for a family impl, the type symbol of an impl
     * on one instance or type (spec 8.6).
     */
    Symbol *type = nullptr;

    /** Tr, or null for an inherent impl. */
    Symbol *trait = nullptr;

    /**
     * For an operator between two types (spec 8.8), `impl ops::Mul<int> for Money`, its right operand's type, `int`;
     * else null. Only an operator calls its function: TypeFunctions lists it for operators alone.
     */
    const SemType *other = nullptr;

    /** Whether its operator serves both orders: an `[[commutative]]` one, and a comparison (spec 8.8). */
    bool both_orders = false;

    /**
     * The functions this block defines, by name: what conformance and a block's own twins read. A type's functions
     * are its TypeFunctions (functions_of), never this.
     */
    std::unordered_map<std::string, Symbol *> defined;
};

/** The functions of one trait that a type has (spec 3.3, 8.6). */
struct TraitFunctions {
    /** The impl that makes the type implement the trait: its own, else its shared symbol's. */
    const ImplInfo *impl = nullptr;

    /** The trait's functions the type has, by name. */
    std::unordered_map<std::string, Symbol *> functions;

    /** The function named `name`, or null. */
    Symbol *find(const std::string &name) const;

    /** The impl whose module decides whether `name` can be called (spec 3.5): its function's, else `impl`. */
    const ImplInfo *scope_of(const std::string &name) const;

    /**
     * The type arguments with which `type` implements the trait through `impl` (spec 3.3): those its head writes, a
     * generic impl's parameters bound by impl_arguments; empty before Checker::lower_trait_arguments, none when
     * `type` does not decide the impl's parameters.
     */
    std::optional<std::vector<const SemType *>> arguments(const ImplTable &table, TypeTable &types,
                                                          const SemType *type) const;
};

/**
 * The impl functions a type has (spec 2.4, 3.4, 8.6): its own impls', then those of the same type by another C file's
 * declaration or definition of its tag, then those of an instance's generic or a vector or matrix type's family, that
 * the ones before do not hide, function by function: an inherent function of the same name and kind, or a function of
 * the same name of an impl of the same trait. Read through functions_of.
 */
struct TypeFunctions {
    /** Every impl that contributes a trait entry or a function, its own first. */
    std::vector<const ImplInfo *> impls;

    /** Inherent methods by name. */
    std::unordered_map<std::string, Symbol *> methods;

    /** Inherent static functions by name. */
    std::unordered_map<std::string, Symbol *> statics;

    /** One entry per trait implemented, its own impls' first, each holding the shared entry's unhidden functions. */
    std::vector<TraitFunctions> traits;

    /** The type's impls of operators between it and another type (ImplInfo::other). */
    std::vector<const ImplInfo *> operators;

    /** The impls of such operators on other types that take this struct as the right operand. */
    std::vector<const ImplInfo *> operators_from_right;

    /** The entry of `trait`, or null if the type does not implement it. */
    const TraitFunctions *implemented(const Symbol &trait) const;

    /** Every function: methods, static functions, then each trait's, in no fixed order. */
    std::vector<Symbol *> every_function() const;
};

/** A family of vector or matrix types: one lane count or shape, for every `float` and `double` lane (spec 8.6). */
struct Family {
    /** The lane parameter of `symbol.type`, named `T`, with no bound. */
    TypeParam lane;

    /** The family's symbol: no module, named `T<3>`, its type `T<3>` over `lane`. */
    Symbol symbol;
};

/**
 * The most questions of whether a type implements a trait that may be answered at once (spec 8.6). A chain of decided
 * types within spec 8.5's nesting may still be too long for the stack, as a type-level counter's 2^n types are; a
 * chain written by hand takes a few.
 */
constexpr size_t MAX_OPEN_QUESTIONS = 256;

/** The program's impl blocks, by the symbol they are on (spec 3). Filled by declaration collection. */
struct ImplTable {
    /** Every impl block, in collection order. A deque never relocates elements, so ImplInfo pointers stay valid. */
    std::deque<ImplInfo> all;

    /** The functions of each symbol impls are on, merged with its shared symbol's by add_shared_functions. */
    std::unordered_map<const Symbol *, TypeFunctions> by_owner;

    /** The symbol of each C struct an impl names (spec 3.7), by its tag. An unordered_map never moves its values. */
    std::unordered_map<const TagInfo *, Symbol> c_structs;

    /**
     * The symbol of each type an impl names that has no tag symbol of its own, such as the instance of `impl
     * Stack<int>`, by its unqualified type (spec 8.6). An unordered_map never moves its values.
     */
    std::unordered_map<const SemType *, Symbol> type_symbols;

    /**
     * Each type an impl names that is or holds a tag no Cove module defines, with its symbol: another C file may
     * declare or define the tag, so that C counts two such types as one (same_type, spec 2.4).
     */
    std::vector<std::pair<const SemType *, const Symbol *>> c_types;

    /** Each family an impl is on, by family_key (spec 8.6). An unordered_map never moves its values. */
    std::unordered_map<std::string, Family> families;

    /**
     * The types whose impl of a trait implemented_arguments and satisfies are answering, so that one whose answer
     * depends on itself, through the bounds of a parameter they decide, ends as not implemented (spec 8.6).
     */
    mutable std::set<std::pair<const SemType *, const Symbol *>> answering;

    /**
     * Why a question was answered no: a cut-off, a question met again or too many at once, sets it to its reason, and
     * so does every question in progress that the cut-off then fails (failing); decided_arguments sets it to the reason
     * of the parameter where deciding stopped (undecided_parameter), empty for one left open otherwise;
     * implemented_arguments and impl_applies, answered no, set it to their reason, empty for none, and answered yes
     * leave it as it was, as does anything else; so check_bounds clears it before asking and report_undecided_parameter
     * reads it right after decided_arguments (spec 8.6).
     */
    mutable std::string cut_off;

    /** A question remembered: the type, then the trait (implemented_arguments) or the impl (impl_applies). */
    using Question = std::tuple<const SemType *, const Symbol *, const ImplInfo *>;

    /** A finished answer of implemented_arguments or impl_applies (remembered in impls.cpp). */
    struct Answer {
        bool yes = false;                        // it implements the trait; the impl applies
        std::vector<const SemType *> arguments;  // implemented_arguments': the trait's arguments, for a yes
        std::vector<const ImplInfo *> rests_on;  // impl_applies': the impls its answer rests on (`used`)
        std::string cut_off;                     // a no's reason, which it leaves in cut_off
        size_t depth = 0;                        // the most questions it had in progress at once, beyond the asker's
    };

    /** Each finished answer no cut-off touched, asked once every list of trait arguments was lowered (spec 8.6). */
    mutable std::map<Question, Answer> answers;

    mutable std::string failing;  // the reason of the cut-off failing every question in progress, until the last ends
    mutable size_t cut_offs = 0;  // the questions start_answering has refused so far
    mutable size_t highest = 0;   // the most questions in progress at once since the innermost computation began
};

/**
 * Give each entry of by_owner, after its own functions, those it does not hide of the same type by another C file's
 * declaration or definition of its tag, which C counts as one type with it (C23 6.2.7, spec 2.4), then those of an
 * instance's generic or a `float` or `double` vector or matrix type's family. Once, after every impl is collected.
 */
void add_shared_functions(ImplTable &table, TypeTable &types);

/**
 * The impl functions `type` has, qualifiers ignored: its own symbol's entry when it has impls, else that of the same
 * type by another C file's declaration or definition of its tag (C23 6.2.7), else its shared symbol's; an empty table
 * for null or a type without impls.
 */
const TypeFunctions &functions_of(const ImplTable &table, const SemType *type);

/** `type`'s function `name` of `trait`, whichever impl gives it (spec 3.3, 8.6); null if none. Scope is not checked. */
Symbol *trait_function(const ImplTable &table, const SemType *type, const Symbol &trait, const std::string &name);

/** The function `functions` has in the place of `function`: same trait, or inherent, same name and kind; or null. */
Symbol *counterpart(const TypeFunctions &functions, const Symbol &function);

/**
 * The function of its impl's generic's or family's impls that `function` hides (spec 8.6): of the same trait, or
 * inherent, of the same name and either kind, so that a wrong static-ness is reported; or null.
 */
const Symbol *hidden_function(const ImplTable &table, const Symbol &function);

/**
 * The entry of `impl`'s trait in its type's generic or family, whose functions `impl`'s hide function by function
 * (spec 8.6); or null.
 */
const TraitFunctions *replaced_trait(const ImplTable &table, const ImplInfo &impl);

/**
 * The type arguments `type` gives `impl`'s owner's type parameters (spec 8.6): an instance's for a generic struct's
 * impl, a vector's lane or a matrix's element for a family's, else none.
 */
std::vector<const SemType *> owner_arguments(const ImplInfo &impl, const SemType *type);

/** owner_arguments, then each other parameter of `impl` that its bounds decide from them, null where none does. */
std::vector<const SemType *> decided_arguments(const ImplTable &table, TypeTable &types, const ImplInfo &impl,
                                               const SemType *type);

/**
 * The type arguments `type` gives `impl`'s type parameters (spec 8.6): decided_arguments; none when one stays
 * undecided. Exact only after Checker::lower_trait_arguments.
 */
std::optional<std::vector<const SemType *>> impl_arguments(const ImplTable &table, TypeTable &types,
                                                           const ImplInfo &impl, const SemType *type);

/**
 * Fill each null entry of `args`, the arguments of `params`, that a bound of a decided one names in its arguments,
 * from the arguments the decided type implements the bound's trait with (spec 8.3, 8.6), until nothing new is decided;
 * an unknown decided type gives its unknown. A bound fills only what is open, and each decided parameter's bounds are
 * asked once. Defined in check_infer.cpp, beside spec 8.3's matching.
 *
 * @param via - when given, gets for each parameter so decided the index of the deciding parameter and the bound's
 * trait.
 * @param why - given for an impl's parameters (spec 8.6): no type too deep for a type argument is decided, which ends
 * a chain of ever larger decided types (spec 8.5), and each parameter left open by such a cut-off, or by a question
 * that one answered no (ImplTable::cut_off), gets its reason.
 */
void decide_by_bounds(const ImplTable &table, TypeTable &types, const std::vector<TypeParam> &params,
                      std::vector<const SemType *> &args, std::vector<std::pair<size_t, const Symbol *>> *via = nullptr,
                      std::vector<std::string> *why = nullptr);

/**
 * The parameter of `params` where deciding `args` stopped: the first open one that a bound of a decided one names,
 * else the first open one; `params.size()` when none is open (spec 8.6). Defined in check_infer.cpp.
 */
size_t undecided_parameter(const std::vector<TypeParam> &params, const std::vector<const SemType *> &args);

/** The type a symbol impls are on stands for: its `type`, else its tag's (a struct, a C struct, a generic's own). */
const SemType *owner_type(TypeTable &types, const Symbol &owner);

/** The key of the family of the vector or matrix `type`: its counts, `x3`, or `x4x4` (columns, then rows). */
std::string family_key(const SemType *type);

/** True if `owner` is a family's symbol: its type is a vector or matrix of a type parameter. */
bool is_family(const Symbol &owner);

/**
 * The type `owner` has with its impls' type arguments `args`: owner_type without any, a family's member, else a
 * generic struct's instance (spec 8.6).
 */
const SemType *owner_instance(TypeTable &types, const Symbol &owner, const std::vector<const SemType *> &args);

/** The type `impl`'s functions belong to, which `Self` names: owner_instance with the impl's own parameters. */
const SemType *impl_type(TypeTable &types, const ImplDecl &impl);

/** Which impl functions a lookup considers (spec 3.1, 3.4): methods for `x.m()`, static functions for `T::f`. */
enum class ImplFunctionKind : uint8_t { Method, Static };

/** The outcome of looking up an impl function by name and kind from one module (spec 3.4 steps 3–4, 3.5). */
struct ImplLookup {
    enum class Outcome : uint8_t { Found, NotFound, Ambiguous };

    Outcome outcome = Outcome::NotFound;

    /** Found: the function. */
    Symbol *function = nullptr;

    /** Ambiguous: one per trait impl in scope that defines the name. */
    std::vector<Symbol *> candidates;

    /** NotFound: a function of that name and kind the module cannot see, for a hint. */
    Symbol *out_of_scope = nullptr;

    /** Found: the function; Ambiguous: the first candidate; NotFound: null. */
    Symbol *any() const;
};

/** True if an import of `target` puts the impls of `impl_module` in scope (spec 3.5): it is that, or re-exports it. */
bool brings_impls(const Module &target, const Module &impl_module);

/**
 * True if functions of an impl in `impl_module` can be called from `from` (spec 3.5): the current module, one it
 * imports directly, or one such a module re-exports.
 */
bool impl_in_scope(const Module &from, const Module &impl_module);

/**
 * Look up the function of kind `kind` named `name` in `functions` visible from `from`: inherent first, then exactly
 * one trait's (spec 3.4). Functions of the other kind are ignored: they neither hide nor clash.
 */
ImplLookup lookup_impl_function(const TypeFunctions &functions, const std::string &name, const Module &from,
                                ImplFunctionKind kind);

/**
 * A key of `type`'s function `name`, the same in every program and no other type's, for each owner whose impls give
 * `type` functions (functions_of), loaded or not, the type itself first; none for a type Cove cannot tell.
 */
std::vector<std::string> function_keys(const SemType *type, const std::string &name, ImplFunctionKind kind);

/** The function a use copies, and its type arguments: its impl's, then its own (spec 8.6). */
struct CopiedFunction {
    const Symbol *function = nullptr;
    std::vector<const SemType *> args;
};

/** The function a use of `generic` with `args` copies: the function that hides it, if any (spec 8.6), else itself. */
CopiedFunction copied_function(const ImplTable &table, TypeTable &types, const Symbol &generic,
                               std::vector<const SemType *> args);

/** An operator an operator trait provides (spec 8.8). Its call prints as `before + function(lhs, rhs) + after`. */
struct OperatorTrait {
    std::string_view op;
    std::string_view turned;  // the operator that gives `b op a` for `a op b`; empty for `-` and `/`, which have none
    std::string_view trait;
    std::string_view method;
    std::string_view before;
    std::string_view after;
    bool compares;  // the result is `int`; else it has the operands' type, or the impl's `Result`

    /** True if `[[commutative]]` may mark the trait's impl for two types: for `+` and `*`. */
    constexpr bool may_commute() const { return !compares && !turned.empty(); }
};

/** The operator trait row of operator `op`, or null for an operator no operator trait provides (spec 8.8). */
const OperatorTrait *find_operator(std::string_view op);

/** The first operator trait row of `trait`, null unless it is one of std::ops's operator traits (spec 8.8). */
const OperatorTrait *find_operator_trait(const Symbol &trait);

/**
 * True if a generic body may call the methods of trait `trait` on a type parameter it bounds: any trait's but an
 * operator trait's, whose operators say what its function does, apart from Ord's three-way compare (spec 8.7, 8.8).
 */
bool callable_on_bound(const Symbol &trait);

/**
 * The function named `name` that bound `bound` of a type parameter declares, which `x.name` on a value of the
 * parameter looks up (spec 8.7): its trait's function of the name, a static function's or that of an operator trait
 * other than `Ord` (`callable_on_bound`) included, which a call then rejects; null if the trait declares none.
 */
const Decl *bound_function(const NamePath &bound, const std::string &name);

/**
 * The end of an error that finds no impl of `trait`, or no function named `function`, where `functions` has one for two
 * types (spec 8.8): it serves the operator only. Empty where it has none.
 */
std::string operator_only(const TypeFunctions &functions, const Symbol *trait, const std::string &function = "");

/** Why no impl can give `type` the trait `trait`, null for none, as the end of an error; empty for no reason. */
std::string why_lacking(const ImplTable &table, const SemType *type, const Symbol *trait);

/** True if `trait` is std::ops' `Float` (spec 8.8). */
bool is_float_trait(const Symbol &trait);

/** True if `trait` is std::ops' `Key`, which a type with no impl of it satisfies as its own key (spec 8.8). */
bool is_key_trait(const Symbol &trait);

/** What a copy calls for a bound's method or an operator on a type parameter (spec 8.7, 8.8). */
struct BoundCallee {
    /** An impl's function; none, the value itself, for `key` on an own key; or none, C's operators, as for an `int`. */
    enum class How : uint8_t { Function, OwnKey, AsC };

    How how = How::AsC;
    CopiedFunction copied;  // for Function
};

/**
 * What a copy calls for `method` of the trait `trait` on `receiver`, a bounded type parameter or an operator's struct,
 * with the method's own `args`, once `substitution` is put in: that trait's function, but for `compare_key` on an own
 * key `Ord`'s `compare`.
 */
BoundCallee bound_callee(const ImplTable &table, TypeTable &types, const SemType *receiver, const Symbol &trait,
                         const std::string &method, const std::vector<const SemType *> &args,
                         const Substitution &substitution);

/** The callee as diagnostics show it: `m` of `x.m()`, the name of `f()` as written, `Add::add` for `+`, or no name. */
Ident callee_ident(const Expr *call);

/**
 * True if `type` satisfies the std::ops trait `trait` with no impl (spec 8.8): `Eq`, `Ord`, `Add`, `Sub`, `Mul` and
 * `Div` as C defines their operators, `Float` for unqualified `float`, `double` and a type parameter bounded by it.
 */
bool satisfies_intrinsically(const SemType *type, const Symbol &trait);

/**
 * The type arguments with which `type` implements `trait` (spec 3.3, 8.7): a type parameter's are those of its one
 * bound naming the trait, any other type's those of the impl that applies to it; none if it does not implement it,
 * but for std::ops' `Key`, which a type no impl of it applies to and a type parameter with no `Key` bound implement
 * with themselves, qualifiers aside, as their own key (spec 8.8). A finished answer is remembered (ImplTable::answers).
 * A cut-off fails it, and every question in progress, for the cut-off's reason (spec 8.6).
 */
std::optional<std::vector<const SemType *>> implemented_arguments(const ImplTable &table, TypeTable &types,
                                                                  const SemType *type, const Symbol &trait);

/** True if two lists of type arguments are the same: each pair the same type, or either unknown, an earlier error's. */
bool same_arguments(const std::vector<const SemType *> &a, const std::vector<const SemType *> &b);

/**
 * True if `type` satisfies the bound `trait` with the arguments `args` (spec 8.7): a std::ops trait with no impl, as
 * satisfies_intrinsically says, which alone decides `Float`; else when it implements `trait` with `args`, a type
 * parameter by its bound, any other type by the impl that applies to it, a generic trait impl only when the instance's
 * arguments satisfy its bounds, an own key of `Key` with no impl that applies (implemented_arguments). `used`, when
 * given, gets each impl the answer rests on, which Program::bound_impls keeps for unused imports.
 */
bool satisfies(const ImplTable &table, TypeTable &types, const SemType *type, const Symbol &trait,
               const std::vector<const SemType *> &args, std::unordered_set<const ImplInfo *> *used = nullptr);

/**
 * True if `impl` applies to `type`: the arguments `type` gives a generic or family impl's parameters satisfy their
 * bounds (spec 8.6, 8.7); an impl without type parameters always applies. `used` as for satisfies. A finished answer
 * is remembered (ImplTable::answers).
 */
bool impl_applies(const ImplTable &table, TypeTable &types, const ImplInfo &impl, const SemType *type,
                  std::unordered_set<const ImplInfo *> *used = nullptr);

/** The entry of `functions` for the std::ops trait named `trait` (spec 8.8), or null. */
const TraitFunctions *find_operator_functions(const TypeFunctions &functions, std::string_view trait);

/** The entry of `functions` for the trait `name` of std's module `home`, such as std::string's `AsStr`, or null. */
const TraitFunctions *find_std_functions(const TypeFunctions &functions, std::string_view home, std::string_view name);

/** The trait's declaration of function `name`, or null. */
const Decl *find_trait_function(const TraitDecl &trait, const std::string &name);

/** How an impl function is named in diagnostics: `Vec2::new`, `Circle::Measure::area`. */
std::string impl_function_spelling(const Symbol &function);

/** How diagnostics name an impl's struct: `struct Vec2`, `struct tm`, or `div_t` for a C struct named by a typedef. */
std::string impl_type_spelling(const Symbol &type);

/**
 * The hint appended to a "not found" error when `name` exists in an impl in each of `impl_modules`, which the
 * current file does not import (spec 3.5).
 */
std::string out_of_scope_hint(const std::string &name, const std::vector<std::string> &impl_modules);

} // namespace cove
