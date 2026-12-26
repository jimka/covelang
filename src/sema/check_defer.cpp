// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>

#include "sema/check_internal.h"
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
        stmt->defers.assign(scope.defers.rbegin(), scope.defers.rend());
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
        stmt->function = stmt->defers.empty() ? nullptr : _at.function;
    } else if (kind == StmtKind::Goto &&
               !report_in_deferred(deferred, stmt, "'goto' cannot leave a deferred statement, which has no labels")) {
        _goto_scopes.emplace_back(stmt, _jump_scopes);
    } else if (kind == StmtKind::Label &&
               !report_in_deferred(deferred, stmt, "a deferred statement has no labels, since each exit runs a copy of "
                                                   "it")) {
        _label_scopes[stmt->label.name] = _jump_scopes;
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
                                 std::to_string(scope.defers.back()->loc.line) + " into its scope (spec 7.12)");

            return;
        }
    }
}

/** Resolve each `goto` of the function just checked against its label's scopes, then forget both. */
void Checker::check_gotos() {
    for (auto &[jump, from] : _goto_scopes) {
        auto label = _label_scopes.find(jump->label.name);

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
        error(jump->loc, "'goto " + jump->label.name + "' jumps past the defer on line " +
                             std::to_string(skipped->loc.line) + " into its scope (spec 7.12)");

        return;
    }

    // Deeper blocks first; then, for a jump back to before a `defer` of the shared block, that block's later ones.
    jump->defers = defers_leaving(from, shared);
    jump->defers.insert(jump->defers.end(), passed.rbegin(), passed.rend() - static_cast<ptrdiff_t>(at_label.size()));
}

/** The defers of `scopes[first]` and every scope inside it, innermost scope first and each scope's latest first. */
std::vector<const Stmt *> Checker::defers_leaving(const std::vector<JumpScope> &scopes, size_t first) {
    std::vector<const Stmt *> out;

    for (size_t i = scopes.size(); i > first; i--) {
        out.insert(out.end(), scopes[i - 1].defers.rbegin(), scopes[i - 1].defers.rend());
    }

    return out;
}

bool Checker::in_deferred_statement() const {
    return std::ranges::any_of(_jump_scopes,
                               [](const JumpScope &scope) { return scope.stmt->kind == StmtKind::Defer; });
}

} // namespace cove
