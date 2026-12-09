// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "sema/symbols.h"

// The program's impl blocks (spec 3), collected by declaration collection and looked up by name resolution (`T::f`)
// and the type checker (`x.m()`, `Tr::m(p)`).

namespace cove {

struct Module;
struct SemType;
struct TagInfo;
class TypeTable;

/** One impl block after collection. */
struct ImplInfo {
    ImplDecl *decl = nullptr;

    /** The module containing the impl; it decides where the functions can be called (spec 3.5). */
    Module *module = nullptr;

    /** The struct T: the generic's symbol for a generic impl, the type symbol of an impl on one instance (spec 8.6). */
    Symbol *type = nullptr;

    /** Tr, or null for an inherent impl. */
    Symbol *trait = nullptr;

    /** The impl's functions by name. */
    std::unordered_map<std::string, Symbol *> functions;
};

/** Every impl of one struct type. */
struct TypeImpls {
    /** Functions of inherent impls, unique program-wide (spec 3.2). */
    std::unordered_map<std::string, Symbol *> inherent_functions;

    /** Trait impls, at most one per trait (spec 3.3), in collection order. */
    std::vector<ImplInfo *> trait_impls;
};

/** The program's impl blocks, by struct type (spec 3). Filled by declaration collection. */
struct ImplTable {
    /** Every impl block, in collection order. A deque never relocates elements, so ImplInfo pointers stay valid. */
    std::deque<ImplInfo> all;

    /** The impls of each struct type that has any. */
    std::unordered_map<const Symbol *, TypeImpls> by_type;

    /** The symbol of each C struct an impl names (spec 3.7), by its tag. An unordered_map never moves its values. */
    std::unordered_map<const TagInfo *, Symbol> c_structs;

    /**
     * The symbol of each type an impl names that has no tag symbol of its own, such as the instance of `impl
     * Stack<int>`, by its mangled_type (spec 8.6). An unordered_map never moves its values.
     */
    std::unordered_map<std::string, Symbol> type_symbols;

    /** The symbol of each C struct an impl names that a C file only declares, by TagInfo::name (c_struct_symbol). */
    std::unordered_map<std::string, const Symbol *> declared_c_structs;
};

/**
 * The symbol of `type`'s own impls: a struct's tag symbol, else its entry in type_symbols; null if none, as for a
 * type impls are not for. Qualifiers are ignored.
 */
const Symbol *impl_type_symbol(const ImplTable &table, const SemType *type);

/**
 * The symbol whose impls also apply to `type`, after its own (spec 3.4, 8.6): an instance's generic, or, for a C
 * struct a C file defines, that of the struct of its kind and name another C file only declares, which C counts as
 * one type with it across translation units (C23 6.2.7); null for none.
 */
const Symbol *shared_impl_symbol(const ImplTable &table, const SemType *type);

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

/**
 * True if functions of an impl in `impl_module` can be called from `from` (spec 3.5): the current module, one it
 * imports directly, or one such a module re-exports.
 */
bool impl_in_scope(const Module &from, const Module &impl_module);

/**
 * Look up the function of kind `kind` named `name` among the impls of `type` visible from `from`: inherent first,
 * then exactly one trait impl (spec 3.4). Functions of the other kind are ignored: they neither hide nor clash. For an
 * instance, `generic` is its generic's symbol, whose inherent functions count where `type`'s own do not hide them, and
 * whose trait impls count for the traits `type` has no impl of itself (spec 8.6).
 */
ImplLookup lookup_impl_function(const ImplTable &table, const Symbol &type, const std::string &name, const Module &from,
                                ImplFunctionKind kind, const Symbol *generic = nullptr);

/**
 * The function of `type`'s impls named like `function`, inherent, or of its impl of the same trait for a trait
 * function, else null; scope is not checked. For an instance's symbol and a generic impl's function, the function that
 * hides it; for a generic's symbol and an instance's function, the function it hides (spec 8.6).
 */
const Symbol *hiding_function(const ImplTable &table, const Symbol &type, const Symbol &function);

/** The function a use copies, and its type arguments: its impl's, then its own (spec 8.6). */
struct CopiedFunction {
    const Symbol *function = nullptr;
    std::vector<const SemType *> args;
};

/** The function a use of `generic` with `args` copies: the function that hides it, if any (spec 8.6), else itself. */
CopiedFunction copied_function(const ImplTable &table, TypeTable &types, const Symbol &generic,
                               std::vector<const SemType *> args);

/** The impl of `trait` for `type`, or null. Scope is not checked. */
const ImplInfo *find_trait_impl(const ImplTable &table, const Symbol &type, const Symbol &trait);

/**
 * The impl of `trait` that applies to `type`: the type's own, else for an instance its generic's (spec 8.6); null if
 * none. Scope is not checked, and qualifiers are ignored.
 */
const ImplInfo *find_type_trait_impl(const ImplTable &table, const SemType *type, const Symbol &trait);

/** An operator an operator trait provides (spec 8.8). Its call prints as `before + function(lhs, rhs) + after`. */
struct OperatorTrait {
    std::string_view op;
    std::string_view trait;
    std::string_view method;
    std::string_view before;
    std::string_view after;
    bool compares;  // the result is `int`; else it has the operands' type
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

/** True if `type` satisfies operator trait `trait` with no impl, as C defines its operators (spec 8.8). */
bool satisfies_intrinsically(const SemType *type, std::string_view trait);

/** The impl of the operator trait named `trait` that applies to `type`, as find_type_trait_impl finds one; or null. */
const ImplInfo *find_operator_impl(const ImplTable &table, const SemType *type, std::string_view trait);

/** The trait's declaration of function `name`, or null. */
const Decl *find_trait_function(const TraitDecl &trait, const std::string &name);

/** How an impl function is named in diagnostics: `Vec2::new`, `Circle::Measure::area`. */
std::string impl_function_spelling(const Symbol &function);

/** How diagnostics name an impl's struct: `struct Vec2`, `struct tm`, or `div_t` for a C struct named by a typedef. */
std::string impl_type_spelling(const Symbol &type);

/**
 * The hint appended to a "not found" error when `name` exists in an impl in `impl_module`, which the current file
 * does not import (spec 3.5).
 */
std::string out_of_scope_hint(const std::string &name, const Module &impl_module);

} // namespace cove
