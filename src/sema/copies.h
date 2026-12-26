// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "sema/impls.h"
#include "sema/types.h"

// The copies of generic functions and the instances of generic structs that a program needs (spec 8.5). They are listed
// once every body is checked (find_copies), and the backend prints what is listed here.

namespace cove {

struct Program;

/** What an always-inline copy's name appends to its function's or generic copy's C name (spec 7.5). */
constexpr const char *ALWAYS_INLINE_SUFFIX = "__always_inline__";

struct FunctionCopy;

/** What the argument of an `inline` parameter names: a function, a copy, or, by its name, a C function; or nothing. */
struct PassedFunction {
    const Symbol *function = nullptr;
    const FunctionCopy *copy = nullptr;
    std::string c_function;

    auto operator<=>(const PassedFunction &) const = default;

    /** Its C name; empty for nothing. */
    std::string c_name() const;
};

/** One copy of a generic function (spec 8.5). */
struct FunctionCopy {
    const Symbol *generic = nullptr;
    std::vector<const SemType *> args;  // its impl's, then its own

    /** Empty until it is listed (Copies::listed), as the name of one that is copied without end can double each time. */
    std::string c_name;

    /** Whether it is the always-inline copy that `[[inline]]` calls call (spec 7.5). */
    bool always_inline = false;

    /** What each parameter's argument names, for an `inline` one; empty when none names any: the shared copy. */
    std::vector<PassedFunction> functions;

    /** For an always-inline copy of a mocked generic or one for functions, the copy whose hook it tests (spec 7.9). */
    FunctionCopy *ordinary = nullptr;
};

/** What a call, an operator or a name with type arguments calls or names in one copy, or in ordinary code. */
struct CopyCallee {
    BoundCallee::How how = BoundCallee::How::Function;
    const Symbol *function = nullptr;  // for Function: the function
    FunctionCopy *copy = nullptr;      // for Function: its copy, when it is generic
};

/** A call or an operator of an `[[inline]]` statement (spec 7.5) in one copy, or in ordinary code, that is a site. */
struct ForcedCall {
    const Expr *call = nullptr;
    const FunctionCopy *copy = nullptr;  // null in ordinary code
    const Symbol *caller = nullptr;      // the function whose body holds it, null outside one
    CopyCallee callee;
};

/** The copies and instances of a program, filled by find_copies. */
struct Copies {
    /** A FunctionCopy, a TagInfo or null for ordinary code, and a call, operator or name in it: an Expr or NamePath. */
    using Site = std::pair<const void *, const void *>;

    struct SiteHash {
        size_t operator()(const Site &site) const {
            return std::hash<const void *>()(site.first) * 31 + std::hash<const void *>()(site.second);
        }
    };

    /** Every copy found, in a deque, which never moves its elements. */
    std::deque<FunctionCopy> found;

    /** The copies the program's C holds, in the order found: those that ordinary code leads to. */
    std::vector<const FunctionCopy *> listed;

    /** What each site calls: under no copy where the same in every one, as no type parameter decides it. */
    std::unordered_map<Site, CopyCallee, SiteHash> callees;

    /** The instances the program's C defines, in the order found, and as a set. */
    std::vector<TagInfo *> instances;
    std::unordered_set<const TagInfo *> defined;

    /** The forced calls of ordinary code and of the listed copies. */
    std::vector<ForcedCall> forced;

    /** The outermost expansion calls (is_expansion_call) by the generic whose definition holds them, null for none. */
    std::unordered_map<const Symbol *, std::vector<const Expr *>> expansions;

    /** What the site `at` calls in `in`, a copy, an instance or null for ordinary code; null when it is not listed. */
    const CopyCallee *callee(const void *in, const void *at) const;
};

/** What the arguments of a copy lack that its body needs (spec 8.4). */
struct BrokenNeed {
    Loc loc;           // where the body needs it
    std::string why;   // the clause after "it", with its spec reference
    std::string does;  // what the body does there: "assigns"
};

/** The first need of `function`'s body that `args`, the arguments of a copy, break; none when they break none. */
using JudgeNeeds = std::function<std::optional<BrokenNeed>(const Symbol &function, const Substitution &args)>;

/** The instances of generic structs a program needs, each registered once (Copies::instances). */
class InstanceList {
public:
    explicit InstanceList(Program &program);

    /**
     * Register `instance`, claiming its C name (spec 3.6), unless its arguments nest too deeply, its own or those of an
     * instance its fields lead to, which is reported once (spec 8.5).
     *
     * @returns true if it is registered, so that C defines it.
     */
    bool add(TagInfo &instance);

    /** Register every instance `type` contains, behind a pointer or not. */
    void add_all(const SemType *type);

private:
    std::vector<const SemType *> followed_types(const SemType *type);
    const Symbol *endless_generic(const SemType *type, size_t index);
    const Symbol *endless_named();

    Program &_program;
    TypeTable &_types;

    /** Each instance met, and whether it was registered. */
    std::unordered_map<const TagInfo *, bool> _met;

    /** The types endless_generic found to end, as their instances nest little enough; others are walked again. */
    std::unordered_set<const SemType *> _ends;

    /** The types the walk from the instance endless_generic was asked about has met; met again, each ends there. */
    std::unordered_set<const SemType *> _walked;

    /** The types endless_generic is in, from the instance it was asked about, each with its followed_types index. */
    std::vector<std::pair<const SemType *, size_t>> _path;
};

/**
 * The copy as messages name it: `std::sort::swap<const int>` for a function, `List<const int>::push` for a generic
 * impl's function, with its own arguments after, and impl_function_spelling's form for any other impl function.
 */
std::string copy_spelling(TypeTable &types, const FunctionCopy &copy);

/** The function `call` calls that is no bound's, a method's twin in its place (placed_twin); null when it calls none. */
const Symbol *called_function(const Expr &call);

/** The twin `_m` of `method`, a method `m` of std::slice's own impls, which takes the call's file and line last. */
const Symbol *placed_twin(const Callee &callee);

/**
 * List every copy and instance the program needs in Program::copies, claiming their C names (spec 3.6), once every body
 * is checked. Report a generic that would be copied without end (spec 8.5), and at each use with concrete type arguments
 * the nearest copy whose body needs what they lack, as `judge` tells (spec 8.4).
 */
void find_copies(Program &program, const JudgeNeeds &judge);

/** True if no part of `type` is an unknown type that an error left, so that a copy can take it as an argument. */
bool is_known(const SemType *type);

/** `args` as a type argument list, `<const int, long>`, or empty when there are none. */
std::string spelled_args(const std::vector<const SemType *> &args);

} // namespace cove
