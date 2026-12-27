// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>

#include "sema/check_internal.h"
#include "sema/lookup.h"
#include "sema/names.h"
#include "support/diag.h"

// Deferred statements: the scopes jumps leave, and the `defer`s each exit runs (spec 7.12).

namespace cove {

namespace {

/** True for `while`, `do` and `for`, the statements `continue` goes back to. */
bool is_loop(StmtKind kind) {
    return kind == StmtKind::While || kind == StmtKind::DoWhile || kind == StmtKind::For;
}

/** True for `break`, `continue`, `goto` and `return`, after which a block's `}` cannot be reached. */
bool is_jump(StmtKind kind) {
    return kind == StmtKind::Break || kind == StmtKind::Continue || kind == StmtKind::Goto || kind == StmtKind::Return;
}

/** Report `what` when `deferred` says a deferred statement holds it; true if it did. */
bool report_in_deferred(bool deferred, const Stmt *stmt, const std::string &what) {
    if (deferred) {
        error(stmt->loc, what + " (spec 7.12)");
    }

    return deferred;
}

/** The line and column a block declares `local` at; 0 and 0 for a parameter or a module's symbol, of no block. */
std::pair<uint32_t, uint32_t> declared_at(const Binding &local) {
    auto place = [](const Loc &loc) { return std::pair(loc.line(), loc.col()); };
    bool own = local.decl() != nullptr && local.decl()->sym == nullptr;

    return own                             ? place(local.decl()->name.loc)
           : local.tag() != nullptr        ? place(local.tag()->loc)
           : local.enumerator() != nullptr ? place(local.enumerator()->name.loc)
           : local.c_name() != nullptr     ? std::pair<uint32_t, uint32_t>(local.c_name()->line, local.c_name()->col)
                                           : std::pair<uint32_t, uint32_t>(0, 0);
}

/**
 * The key of the Cove declaration that libclang's error `text` is about, which no question declares (spec 3.6): an
 * exported function, variable or typedef it finds undeclared, or an exported tag it finds incomplete; "" for none.
 */
std::string exported_key(const Module &module, const std::string &text) {
    std::string name = undeclared_name(text);

    if (!name.empty()) {
        return exported_c_symbol(module, name, true) != nullptr ? name : "";
    }

    for (TagKind kind : {TagKind::Struct, TagKind::Union, TagKind::Enum}) {
        std::string head = "type '" + c_tag_key(kind, "");  // `… to an incomplete type 'struct shape'`
        size_t at = text.rfind(head);
        std::string tag = at != text.npos ? text.substr(at + head.size()) : "";
        name = tag.substr(0, tag.find('\''));

        if (text.find("incomplete") != text.npos && printed_c_tag(module, kind, name) != nullptr) {
            return c_tag_key(kind, name);
        }
    }

    return "";
}

/**
 * The declarations outside the call that the expansion of `macro` names, by key, as libclang reads it: in `answer`, its
 * question about the use, or for none where the headers' parse typed the macro (CName::references). None where the
 * call has an error other than Cove's own names, which may hide a declaration of the expansion's own.
 */
std::optional<std::vector<std::string>> expansion_keys(const Module &module, const CName &macro, const MacroAnswer *answer) {
    if (answer == nullptr) {
        return macro.function_like ? std::vector<std::string>{} : macro.references;
    }

    std::vector<std::string> keys = answer->references;
    keys.insert(keys.end(), answer->stand_ins.begin(), answer->stand_ins.end());

    if (answer->value != nullptr || (answer->type != nullptr && !is_unknown(answer->type)) || answer->problem.empty()) {
        return keys;
    }

    bool told = !answer->errors.empty();

    for (const MacroAnswer::Error &error : answer->errors) {
        std::string exported = exported_key(module, error.text);
        keys.insert(keys.end(), exported.empty() ? 0 : 1, exported);

        // The first line with an error is the call's, before the other probes'; a local without a stand-in is
        // declared unavailable (declare_expansion_local).
        told = told && (!exported.empty() || error.line != answer->errors.front().line ||
                        error.text.ends_with("is unavailable"));
    }

    return told ? std::optional(keys) : std::nullopt;
}

} // namespace

bool Checker::enter_jump_scope(Stmt *stmt) {
    bool opens = stmt->kind == StmtKind::Compound || is_loop(stmt->kind) || stmt->kind == StmtKind::Switch ||
                 stmt->kind == StmtKind::Defer;

    if (opens) {
        _jump_scopes.push_back({stmt, {}});
    }

    return opens;
}

void Checker::leave_jump_scope(Stmt *stmt) {
    JumpScope scope = std::move(_jump_scopes.back());
    _jump_scopes.pop_back();

    if (stmt->kind == StmtKind::Compound && (stmt->items.empty() || !is_jump(stmt->items.back()->kind))) {
        stmt->defers = std::vector(scope.defers.rbegin(), scope.defers.rend());
    } else if (stmt->kind == StmtKind::Defer) {
        _jump_scopes.back().defers.push_back(stmt);  // the parser puts every `defer` directly in a block
    }
}

/** Record what a jump runs, and report a jump or declaration that a deferred statement may not hold. */
void Checker::note_jump(Stmt *stmt) {
    StmtKind kind = stmt->kind;
    bool deferred = in_deferred_statement();

    if (kind == StmtKind::Break || kind == StmtKind::Continue) {
        note_loop_exit(stmt);
    } else if (kind == StmtKind::Return &&
               !report_in_deferred(deferred, stmt, "'return' cannot leave a deferred statement")) {
        stmt->defers = defers_leaving(_jump_scopes, 0);
        stmt->rare.set(&StmtDetails::function, stmt->defers.empty() ? nullptr : _at.function);
    } else if (kind == StmtKind::Goto &&
               !report_in_deferred(deferred, stmt, "'goto' cannot leave a deferred statement, which has no labels")) {
        _goto_scopes.emplace_back(stmt, _jump_scopes);
    } else if (kind == StmtKind::Label &&
               !report_in_deferred(deferred, stmt, "a deferred statement has no labels, since each exit runs a copy of "
                                                   "it")) {
        _label_scopes[stmt->rare->label.name] = _jump_scopes;
    } else if (kind == StmtKind::Case || kind == StmtKind::Default) {
        check_case_label(stmt);
    } else if (kind == StmtKind::Decl && (stmt->decl->storage & (STORAGE_STATIC | STORAGE_THREAD_LOCAL)) != 0) {
        report_in_deferred(deferred, stmt, "a deferred statement cannot declare a 'static' or 'thread_local' variable, "
                                      "since each exit runs a copy of it");
    }
}

/** Record the defers a `break` or `continue` runs: those of the scopes inside the loop or switch it leaves. */
void Checker::note_loop_exit(Stmt *stmt) {
    bool is_break = stmt->kind == StmtKind::Break;

    for (size_t i = _jump_scopes.size(); i > 0; i--) {
        StmtKind kind = _jump_scopes[i - 1].stmt->kind;

        if (kind == StmtKind::Defer) {
            error(stmt->loc, std::string("'") + (is_break ? "break" : "continue") +
                                 "' cannot leave a deferred statement (spec 7.12)");

            return;
        }

        if (is_loop(kind) || (is_break && kind == StmtKind::Switch)) {
            stmt->defers = defers_leaving(_jump_scopes, i);

            return;
        }
    }
}  // no loop or switch: the C compiler reports the jump

/** Report a `case` or `default` that jumps into a deferred statement or past a `defer` into its scope. */
void Checker::check_case_label(const Stmt *stmt) {
    std::string label = stmt->kind == StmtKind::Case ? "case" : "default";

    for (size_t i = _jump_scopes.size(); i > 0; i--) {
        const JumpScope &scope = _jump_scopes[i - 1];

        if (scope.stmt->kind == StmtKind::Switch) {
            return;
        }

        if (scope.stmt->kind == StmtKind::Defer) {
            error(stmt->loc, "a '" + label + "' label cannot jump into a deferred statement (spec 7.12)");

            return;
        }

        if (!scope.defers.empty()) {
            error(stmt->loc, "this '" + label + "' label jumps past the defer on line " +
                                 std::to_string(scope.defers.back()->loc.line()) + " into its scope (spec 7.12)");

            return;
        }
    }
}

/** Resolve each `goto` of the function just checked against its label's scopes, then forget both. */
void Checker::check_gotos() {
    for (auto &[jump, from] : _goto_scopes) {
        auto label = _label_scopes.find(jump->rare->label.name);

        if (label != _label_scopes.end()) {  // an unknown label is the C compiler's to report
            check_goto(jump, from, label->second);
        }
    }

    _goto_scopes.clear();
    _label_scopes.clear();
}

void Checker::check_goto(Stmt *jump, const std::vector<JumpScope> &from, const std::vector<JumpScope> &to) {
    size_t shared = 0;

    while (shared < from.size() && shared < to.size() && from[shared].stmt == to[shared].stmt) {
        shared++;
    }

    if (shared == 0) {  // no common block: not both in one function body
        return;
    }

    // In the innermost shared block, each saw a prefix of the same `defer`s: a label that saw more is past a `defer`
    // the `goto` has not reached.
    const std::vector<const Stmt *> &passed = from[shared - 1].defers;
    const std::vector<const Stmt *> &at_label = to[shared - 1].defers;
    const Stmt *skipped = at_label.size() > passed.size() ? at_label[passed.size()] : nullptr;

    for (size_t i = shared; i < to.size() && skipped == nullptr; i++) {
        skipped = to[i].defers.empty() ? nullptr : to[i].defers.front();
    }

    if (skipped != nullptr) {
        error(jump->loc, "'goto " + jump->rare->label.name + "' jumps past the defer on line " +
                             std::to_string(skipped->loc.line()) + " into its scope (spec 7.12)");

        return;
    }

    // Deeper blocks first; then, for a jump back to before a `defer` of the shared block, that block's later ones.
    std::vector<const Stmt *> defers = defers_leaving(from, shared);
    defers.insert(defers.end(), passed.rbegin(), passed.rend() - static_cast<ptrdiff_t>(at_label.size()));
    jump->defers = std::move(defers);
}

/** The defers of `scopes[first]` and every scope inside it, innermost scope first and each scope's latest first. */
std::vector<const Stmt *> Checker::defers_leaving(const std::vector<JumpScope> &scopes, size_t first) {
    std::vector<const Stmt *> out;

    for (size_t i = scopes.size(); i > first; i--) {
        out.insert(out.end(), scopes[i - 1].defers.rbegin(), scopes[i - 1].defers.rend());
    }

    return out;
}

/** True if a use of a macro, the name `path` or the `call` of it, binds `key` to a local declared past `defer`. */
static bool binds_own(const NamePath &path, const Expr *call, const std::string &key, const Loc &defer) {
    std::vector<std::pair<std::string, Binding>> locals = path.rare->expansion_locals;

    for (const Expr *arg : call != nullptr ? call->args : std::vector<Expr *>{}) {
        std::ranges::copy(arg->name.rare->expansion_locals, std::back_inserter(locals));

        if (arg->kind == ExprKind::Name && arg->name.to.is_local()) {
            locals.emplace_back(arg->name.segments.back().name, arg->name.to);
        }
    }

    return std::ranges::any_of(locals, [&](const auto &local) {
        return local.first == key.substr(key.find(' ') + 1) && (local.second.tag() != nullptr) == is_tag_key(key) &&
               declared_at(local.second) > std::pair(defer.line(), defer.col());
    });
}

/**
 * Report each declaration after a `defer` of a name that a macro in its deferred statement names outside itself, whose
 * copies would see it (spec 7.12), by what libclang told of the macro's use; warn where it told nothing and the macro
 * spells the name.
 */
void Checker::check_captures() {
    for (const auto &module : _program.modules) {
        std::set<uint32_t> reported;  // the offsets of the declarations

        for (const MacroDefer &defer : module->macro_defers) {
            std::map<std::pair<std::string, bool>, std::string> named;  // a name or tag, and the macro that names it
            std::map<std::string, std::string> perhaps;  // a name that a macro spells whose expansion is untold

            for (const auto &[expr, type] : defer.later.empty() ? std::vector<ExpandedUse>{} : defer.uses) {
                const NamePath &path = type != nullptr                  ? type->name
                                       : expr->kind == ExprKind::Call ? expr->lhs->name
                                                                      : expr->name;
                const MacroAnswer *answer = type != nullptr ? type->rare->macro_answer : expr->rare->macro_answer;

                const std::string &macro = path.segments.back().name;
                auto keys = expansion_keys(*module, *path.to.c_name(), answer);

                for (const std::string &key : keys.value_or(std::vector<std::string>{})) {
                    if (!key.starts_with(MACRO_KEY) && !binds_own(path, expr, key, defer.stmt->loc)) {
                        named.try_emplace({key.substr(key.find(' ') + 1), is_tag_key(key)}, macro);
                    }
                }

                for (const std::string &name : keys ? std::set<std::string>{} : names_through(*module, macro)) {
                    perhaps.try_emplace(name, macro);
                }
            }

            for (const auto &[name, tag] : defer.later) {
                auto found = named.find({name.name, tag});

                if (found != named.end() && reported.insert(name.loc.offset).second) {  // by the first defer
                    std::string through = " through '" + found->second + "'";
                    error(name.loc, capture_message(name.name, defer.stmt->loc.line(), through));
                } else if (auto may = perhaps.find(name.name);
                           found == named.end() && may != perhaps.end() && reported.insert(name.loc.offset).second) {
                    warning(name.loc, "Cove cannot tell whether the defer on line " +
                                          std::to_string(defer.stmt->loc.line()) + " uses the name '" + name.name +
                                          "' through '" + may->second + "', and its copies at later exits would then " +
                                          "refer to this declaration: rename it (spec 7.12)");
                }
            }
        }
    }
}

bool Checker::in_deferred_statement() const {
    return std::ranges::any_of(_jump_scopes,
                               [](const JumpScope &scope) { return scope.stmt->kind == StmtKind::Defer; });
}

} // namespace cove
