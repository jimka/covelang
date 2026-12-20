// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <unordered_map>
#include <unordered_set>

#include "sema/check_internal.h"
#include "support/diag.h"

// Inlining: `[[inline]]` statements, the bodies copies are made of, and the calls that call copies (spec 7.5).

namespace cove {

namespace {

/** True if a `static` local of this type is a constant: an object, or the elements of an array, qualified `const`. */
bool is_const_object(const SemType *type) {
    while (type->kind == SemKind::Array) {
        type = type->base;
    }

    return (type->quals & QUAL_CONST) != 0;
}

/** What keeps a body out of other translation units: the name that does, null if none, and why. */
struct CopyBlocker {
    const Ident *at = nullptr;
    std::string reason;
};

/**
 * What keeps `function`'s body out of other translation units: a non-const static local, then, for an `exported`
 * function, a use of a static name of its module.
 */
CopyBlocker copy_blocker(const Decl &function, bool exported) {
    if (!function.static_local.name.empty()) {
        return {&function.static_local, "it defines the static local '" + function.static_local.name + "'"};
    }

    if (exported && !function.static_name.name.empty()) {
        return {&function.static_name, "it uses '" + function.static_name.name + "', which is static in its module"};
    }

    return {};
}

/** Why `call` cannot call its callee's always-inline copy for a reason other than a copy_blocker, or empty. */
std::string inline_refusal(const InlineCall &call) {
    const Decl *body = call.callee->definition;

    if (body == nullptr || body->body == nullptr) {
        return "Cove sees no body for it";
    }

    if (!body->cpu_sets.empty()) {
        return "it has a copy per instruction set, chosen when the call runs ('[[cpu]]', spec 7.18); give the caller "
               "the same '[[cpu]]', and its copies call those copies directly";
    }

    return body->type->variadic ? "it takes a variable number of arguments" : "";
}

/** True if `target` is `from` or a function that the forced calls of `forced`, caller to callee, lead to from it. */
bool leads_back(const std::unordered_multimap<const Symbol *, const Symbol *> &forced, const Symbol *from,
                const Symbol *target) {
    std::vector<const Symbol *> pending{from};
    std::unordered_set<const Symbol *> seen;

    while (!pending.empty()) {
        const Symbol *next = pending.back();
        pending.pop_back();

        if (next == target) {
            return true;
        }

        if (!seen.insert(next).second) {
            continue;
        }

        for (auto [it, end] = forced.equal_range(next); it != end; ++it) {
            pending.push_back(it->second);
        }
    }

    return false;
}

/**
 * Why each of `calls` cannot call its callee's always-inline copy, or empty, with the name that blocks its copy in
 * `blockers`: its callee's own reasons, else a cycle of the calls with none, whose callee leads back to the caller,
 * itself included, as each copy would hold the next (spec 7.5). A refused call makes no copy, so it is no step of one.
 */
std::vector<std::string> inline_refusals(const std::vector<InlineCall> &calls, std::vector<CopyBlocker> &blockers) {
    std::vector<std::string> reasons;
    std::unordered_multimap<const Symbol *, const Symbol *> forced;

    for (const InlineCall &call : calls) {
        std::string reason = inline_refusal(call);
        bool exported = !call.callee->is_static;
        blockers.push_back(reason.empty() ? copy_blocker(*call.callee->definition, exported) : CopyBlocker{});
        reasons.push_back(reason + blockers.back().reason);  // at most one of the two is set

        if (reasons.back().empty()) {
            forced.emplace(call.caller->sym, call.callee);
        }
    }

    for (size_t i = 0; i < calls.size(); i++) {
        const Symbol *caller = calls[i].caller->sym;

        if (reasons[i].empty() && leads_back(forced, calls[i].callee, caller)) {
            reasons[i] = calls[i].callee == caller ? "a function cannot inline a call to itself"
                                                   : "its '[[inline]]' calls lead back to '" + caller->name +
                                                         "', so the inlining would never end";
        }
    }

    return reasons;
}

} // namespace

/**
 * The `[[inline]]` attribute of `stmt` when it marks a statement spec 7.5 allows: an expression statement, a `return`,
 * a declaration or a destructuring declaration. On any other statement, report it and return null.
 */
const Attribute *Checker::inline_statement(const Stmt *stmt) {
    const Attribute *attr = find_attribute(stmt->attrs, "inline");
    bool is_declaration = stmt->kind == StmtKind::Decl && stmt->decl->kind != GroupKind::Directive;
    bool is_leaf = stmt->kind == StmtKind::Expr || stmt->kind == StmtKind::Return ||
                   stmt->kind == StmtKind::Destructure || is_declaration;

    if (attr == nullptr || is_leaf) {
        return attr;
    }

    error(attr->loc, "'[[inline]]' applies to an expression statement, a declaration or a 'return' (spec 7.5)");

    return nullptr;
}

/** Report `[[inline]]` on a file-scope declaration or an impl function: it marks statements, `inline` marks functions. */
void Checker::reject_inline_attribute(const DeclGroup &group) {
    if (const Attribute *attr = find_attribute(group.attrs, "inline")) {
        error(attr->loc, "'[[inline]]' marks a statement; mark the function 'inline' to let other modules inline its "
                         "calls (spec 7.5)");
    }
}

/** Record a checked call: of a Cove function in an `[[inline]]` statement, and of an exported `inline` function. */
void Checker::note_call(Expr *call) {
    const Symbol *callee = called_function(call);

    if (callee == nullptr) {
        return;  // a C function, a macro or a function pointer: left alone
    }

    if (_in_inline_statement) {
        _inline_calls.push_back({call, callee, _function});
    }

    if (callee->is_exported_inline()) {
        call->inline_callee = callee;  // check_inline_calls may upgrade it to the always-inline copy
    }
}

/**
 * Remember the first `static` function or variable of its module, but a constant its types header defines for every
 * file that reads the module's header (spec 7.4), that the function being checked uses; report one that no test file
 * names in a declaration its module's header prints, which declares no such static (spec 7.4).
 */
void Checker::note_static_use(const NamePath &path) {
    bool object = path.sym != nullptr && path.sym->is_static &&
                  (path.sym->kind == SymbolKind::Function || path.sym->kind == SymbolKind::Variable);
    bool is_static_object = object && !path.sym->is_types_header_constant();
    bool waits = object && _constant != nullptr && path.sym->is_constexpr_object();  // placed after (place_constants)

    if (_function != nullptr && is_static_object && _function->static_name.name.empty()) {
        _function->static_name = Ident{path.spelling(), path.loc()};
    }

    if (_in_header != nullptr && (is_static_object || waits) && !path.sym->is_reached) {
        std::string text = "'" + path.spelling() + "' is static in its module, but the module's header prints it in " +
                           "the declaration of '" + _in_header->name.name + "' (spec 7.4)";

        if (waits) {
            _program.placed_diagnostics.emplace_back(path.sym, path.loc(), text, true);
        } else {
            error(path.loc(), text);
        }
    }
}

/** Remember the first `static` local that is not constant in the function being checked. */
void Checker::note_static_local(const Stmt *stmt) {
    const DeclGroup *group = stmt->decl;
    bool is_static = _function != nullptr && group != nullptr && !group->decls.empty() &&
                     (group->storage & STORAGE_STATIC) != 0 && (group->storage & STORAGE_CONSTEXPR) == 0;

    if (is_static && _function->static_local.name.empty() && !is_const_object(decl_type(group->decls.front()))) {
        _function->static_local = group->decls.front()->name;
    }
}

/** Report an exported `inline` function whose body cannot be copied into other modules (spec 7.5). */
void Checker::check_inline_function(const Decl &function) {
    if (CopyBlocker blocker = copy_blocker(function, true); blocker.at != nullptr) {
        error(blocker.at->loc, "'inline' function '" + function.name.name + "' is copied into the modules that call " +
                                   "it, but " + blocker.reason + " (spec 7.5)");
    }
}

/**
 * Report what a `[[cpu]]` function's copies cannot share (spec 7.18): a static local that is not const, which each
 * copy would have its own of, and a parameter or result that is a vector of 32 bytes or more, which a copy with AVX
 * passes in a register where its chooser passes it in memory, as clang reports for such a call between the two.
 */
void Checker::check_cpu_function(const Decl &function, const SemType *type) {
    if (!function.static_local.name.empty()) {
        error(function.static_local.loc, "'" + function.name.name + "' has a copy per instruction set ('[[cpu]]'), so "
                                         "each copy would have a static local '" + function.static_local.name +
                                         "' of its own (spec 7.18)");
    }

    // The bytes of `t` if it is a vector of 32 bytes or more, an AVX register's width, else 0.
    auto wide = [](const SemType *t) {
        size_t lanes = t->kind == SemKind::Vector ? static_cast<size_t>(stored_lanes(t->lanes)) : 0;
        size_t bytes = lanes == 0 ? 0 : lanes * lane_size(t->base->builtin);

        return bytes >= 32 ? std::to_string(bytes) : "";
    };

    for (size_t i = 0; i < type->params.size(); i++) {
        if (std::string bytes = wide(type->params[i]); !bytes.empty()) {
            const Ident &name = function.type->params[i].name;
            error(name.loc, "parameter '" + name.name + "' of '[[cpu]]' function '" + function.name.name + "' is a "
                            "vector of " + bytes + " bytes, which a copy with AVX takes in a register where its "
                            "chooser passes it in memory: pass a pointer to it (spec 7.18)");
        }
    }

    if (std::string bytes = wide(type->base); !bytes.empty()) {
        error(function.name.loc, "'" + function.name.name + "' returns a vector of " + bytes + " bytes, which a copy "
                                 "with AVX returns in a register where its chooser expects it in memory: return it "
                                 "through a pointer parameter (spec 7.18)");
    }
}

/** Report a generic function whose body cannot be copied into the modules that use it (spec 8.1). */
void Checker::check_generic_function(const Decl &function) {
    if (CopyBlocker blocker = copy_blocker(function, !function.sym->is_static); blocker.at != nullptr) {
        error(blocker.at->loc, "generic function '" + function.name.name + "' is copied into each module that uses it, "
                                   "but " + blocker.reason + " (spec 8.4)");
    }
}

/** Check every call of an `[[inline]]` statement once every body is checked, and mark the copies they call. */
void Checker::check_inline_calls() {
    std::vector<CopyBlocker> blockers;
    std::vector<std::string> reasons = inline_refusals(_inline_calls, blockers);

    for (size_t i = 0; i < _inline_calls.size(); i++) {
        const InlineCall &inline_call = _inline_calls[i];
        Decl *body = inline_call.callee->definition;
        const std::string &reason = reasons[i];
        const CopyBlocker &blocker = blockers[i];

        if (reason.empty()) {
            inline_call.call->inline_callee = inline_call.callee;
            inline_call.call->always_inline = true;
            body->forced_copy = !inline_call.callee->is_generic();  // a generic's copies are found while printing

            continue;
        }

        Ident callee = callee_ident(inline_call.call);
        error(callee.loc, "cannot inline '" + callee.name + "()': " + reason + " (spec 7.5)");

        if (blocker.at != nullptr) {
            note(blocker.at->loc, "'" + blocker.at->name + "' is here");
        }
    }
}

} // namespace cove
