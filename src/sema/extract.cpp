// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/extract.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <initializer_list>
#include <string_view>
#include <utility>
#include <vector>

#include "support/diag.h"

// The extract query (docs/build.md, The extract query). Expressions record one place, their operator's for binary
// forms, and no end, so a selection is matched by its first token and its last token that is not a closing bracket,
// lexed from the function body's `{`, against the smallest and largest place in each expression's subtree, searched
// from each statement's own expressions down.

namespace cove {

namespace {

/** The offset of no token. */
constexpr uint32_t NONE = UINT32_MAX;

/**
 * How an operand is evaluated relative to its expression, from the least to the most restrictive: as part of it, later
 * or not at all, as a C macro's argument, which the macro may evaluate any number of times, or not at all.
 */
enum class Edge : uint8_t { Plain, Later, Macro, Unevaluated };

/** The offsets of the first token of an expression and of its last name, literal, operator or member token. */
struct Span {
    uint32_t first;
    uint32_t last;

    bool operator==(const Span &) const = default;
};

/**
 * Where find_selected found the selection: the node, the most restrictive edge on the way, and whether it is used in
 * place (used_in_place).
 */
struct Found {
    const Expr *expr = nullptr;
    Edge edge = Edge::Plain;
    bool in_place = false;
};

/** Call f with each expression of an initializer, through its brace lists; designators are left out. */
template <typename F> void for_initializer(const Initializer *init, F &&f) {
    if (init == nullptr) {
        return;
    }

    if (init->expr != nullptr) {
        f(init->expr);
    }

    for (const InitItem &item : init->items) {
        for_initializer(item.value, f);
    }
}

/**
 * The operands of `e`, initializer items included, each with how it is evaluated: the right of `&&`, `||`, `??` and
 * `,`, the branches of `?:` and a chain's postfix expression run later or not at all, a C macro's arguments as the
 * macro decides, and what `sizeof`, `alignof` and `_Generic` hold does not run.
 */
std::vector<std::pair<const Expr *, Edge>> operands(const Expr *e) {
    bool unevaluated = e->kind == ExprKind::SizeofExpr || e->kind == ExprKind::SizeofType ||
                       e->kind == ExprKind::AlignofType || e->kind == ExprKind::Generic;
    bool right_later = (e->kind == ExprKind::Binary && (e->op == "&&" || e->op == "||")) ||
                       e->kind == ExprKind::Coalesce || e->kind == ExprKind::Comma || e->kind == ExprKind::Conditional;
    bool left_later = e->kind == ExprKind::Conditional || e->kind == ExprKind::Chain;
    // A name Cove does not declare and no header gives as a function or variable, a macro of a `.cove` file included.
    const Expr *callee = e->kind == ExprKind::Call ? e->lhs : nullptr;
    bool macro = callee != nullptr && callee->kind == ExprKind::Name && callee->name.sym == nullptr &&
                 callee->name.local == LocalRef{} && (callee->name.c_decl == nullptr || callee->name.c_decl->is_macro);
    auto edge = [unevaluated](bool later) {
        return unevaluated ? Edge::Unevaluated : later ? Edge::Later : Edge::Plain;
    };
    std::vector<std::pair<const Expr *, Edge>> operands = {
        {e->cond, edge(false)}, {e->lhs, edge(left_later)}, {e->rhs, edge(right_later)}};

    for (const Expr *arg : e->args) {
        operands.emplace_back(arg, macro ? Edge::Macro : edge(false));
    }

    for (const GenericAssoc &assoc : e->assocs) {
        operands.emplace_back(assoc.expr, edge(false));
    }

    for_initializer(e->init, [&](const Expr *item) { operands.emplace_back(item, edge(false)); });
    std::erase_if(operands, [](const auto &operand) { return operand.first == nullptr; });

    return operands;
}

/** The span of `e`: its own place, a member's name or a qualified name's last segment, and its operands' spans. */
Span span(const Expr *e) {
    bool named = e->kind == ExprKind::Name && !e->name.segments.empty();
    uint32_t own = e->kind == ExprKind::Member ? e->member.loc.offset
                   : named                     ? e->name.segments.back().loc.offset
                                               : e->loc.offset;
    Span s{std::min(e->loc.offset, own), own};

    for (auto [operand, to] : operands(e)) {
        Span inner = span(operand);
        s = {std::min(s.first, inner.first), std::max(s.last, inner.last)};
    }

    return s;
}

/**
 * Whether `operand` of `e` is used in place, so that a variable would hold a copy: assigned, incremented, addressed,
 * the object of a `.` that does not auto-deref, or, when `e` is used in place, parenthesized, a destructuring's target
 * (a comma's operand) or an array or vector subscripted.
 */
bool used_in_place(const Expr *e, const Expr *operand, bool in_place) {
    bool changed = e->kind == ExprKind::Assign || e->kind == ExprKind::PostIncDec ||
                   (e->kind == ExprKind::Unary && (e->op == "&" || e->op == "++" || e->op == "--")) ||
                   (e->kind == ExprKind::Member && e->op == "." && e->auto_derefs == 0);
    bool subscripted = e->kind == ExprKind::Index && e->lhs->sem != nullptr && e->lhs->sem->kind != SemKind::Pointer;
    bool through = e->kind == ExprKind::Paren || e->kind == ExprKind::Comma || subscripted;

    return (changed && operand == e->lhs) || (in_place && through && (operand == e->lhs || e->kind == ExprKind::Comma));
}

/** Find the expression under `e`, outermost first, whose span is `want`, keeping the first found. */
void find_selected(const Expr *e, Span want, Edge edge, bool in_place, Found &found) {
    Span s = span(e);

    if (found.expr != nullptr || want.first < s.first || s.last < want.last) {
        return;
    }

    if (s == want) {
        found = {e, edge, in_place};

        return;
    }

    for (auto [operand, to] : operands(e)) {
        find_selected(operand, want, std::max(edge, to), used_in_place(e, operand, in_place), found);
    }
}

/**
 * The offset of the selection's last token that is not a closing bracket, when its tokens start at `begin`, end at
 * `end` and balance their brackets; else NONE. Lexing starts at the function body's `{`, a token's start, which
 * `begin` may not be.
 */
uint32_t last_operand(const SourceFile &file, uint32_t body_open, uint32_t begin, uint32_t end) {
    Lexer lexer(file, body_open);
    Token token = lexer.next();

    while (token.kind != TokenKind::Eof && token.loc.offset < begin) {
        token = lexer.next();
    }

    int depth = 0;
    uint32_t last = NONE;
    size_t reached = token.loc.offset == begin ? begin : NONE;

    for (; reached != NONE && token.kind != TokenKind::Eof && token.loc.offset < end; token = lexer.next()) {
        bool closing = token.is(")") || token.is("]") || token.is("}");
        depth += token.is("(") || token.is("[") || token.is("{") ? 1 : closing ? -1 : 0;
        reached = depth < 0 ? NONE : token.loc.offset + token.text.size();
        last = closing ? last : token.loc.offset;
    }

    return depth == 0 && reached == end ? last : NONE;
}

/**
 * Call f(stmt, path) for `stmt` and each statement in it, outer ones first, `path` holding the statements around it,
 * innermost last.
 */
template <typename F> void walk(const Stmt *stmt, std::vector<const Stmt *> &path, F &&f) {
    if (stmt == nullptr) {
        return;
    }

    f(stmt, path);
    path.push_back(stmt);

    for (const Stmt *item : stmt->items) {
        walk(item, path, f);
    }

    for (const Stmt *child : {stmt->init, stmt->body, stmt->else_body}) {
        walk(child, path, f);
    }

    path.pop_back();
}

/** Call f with each expression a statement holds itself: its expression, a `for`'s third clause, its initializer's. */
template <typename F> void for_roots(const Stmt *stmt, F &&f) {
    for (const Expr *root : {stmt->expr, stmt->inc}) {
        if (root != nullptr) {
            f(root);
        }
    }

    if (stmt->decl != nullptr && !stmt->decl->decls.empty()) {
        for_initializer(stmt->decl->decls.front()->init, f);
    }
}

/**
 * The function definition, at file scope or in an impl, whose body holds bytes `begin` to `end`, with its impl, null
 * at file scope; nulls when there is none, or its body did not parse.
 */
std::pair<const Decl *, const ImplDecl *> enclosing_function(const Module &module, uint32_t begin, uint32_t end) {
    for (DeclGroup *group : module.ast.items) {
        const ImplDecl *impl = group->kind == GroupKind::Impl ? group->impl : nullptr;
        std::vector<DeclGroup *> items = impl != nullptr ? impl->items : std::vector<DeclGroup *>{group};

        for (const DeclGroup *item : items) {
            for (const Decl *decl : item->decls) {
                if (decl->body != nullptr && decl->body->loc.offset < begin && end <= decl->body->end_loc.offset) {
                    return {decl, impl};
                }
            }
        }
    }

    return {};
}

/** Print the refusal line. */
void refuse(std::ostream &out, std::string_view message) {
    out << "refuse\t" << message << '\n';
}

/**
 * Why the expression `found` names cannot become a variable before `before`, the statement it is in or the `for` of
 * whose first clause it is, in the order of docs/editors.md's list; empty when it can.
 *
 * @param holder - the statement one of whose own expressions holds the selection.
 * @param path - the statements around `before`, innermost last.
 */
std::string_view variable_refusal(const Found &found, const Stmt *holder, const std::vector<const Stmt *> &path) {
    const Expr *e = found.expr;
    SemKind kind = e->sem != nullptr ? e->sem->kind : SemKind::Unknown;
    bool loop = holder->kind == StmtKind::While || holder->kind == StmtKind::DoWhile || holder->kind == StmtKind::For;
    uint8_t storage = holder->decl != nullptr ? holder->decl->storage : 0;
    auto enclosing = std::find_if(path.rbegin(), path.rend(), [](const Stmt *s) {
        return s->kind != StmtKind::Label && s->kind != StmtKind::Case && s->kind != StmtKind::Default;
    });
    bool braced = enclosing != path.rend() && (*enclosing)->kind == StmtKind::Compound;

    for (auto [holds, message] : std::initializer_list<std::pair<bool, std::string_view>>{
             {e->sem != nullptr && is_void(e->sem), "The expression has no value."},
             {kind == SemKind::Results, "A call that returns several values can only be destructured (spec 6.4)."},
             {kind == SemKind::Array, "An array would become a pointer in a variable."},
             {kind == SemKind::Function, "A function would become a function pointer in a variable."},
             {e->str_literal != nullptr, "This string literal becomes a Str only where it is written (spec 7.7)."},
             {found.edge == Edge::Later, "The expression runs only in some cases, or after another part of its "
                                         "statement, so it cannot run first."},
             {found.edge == Edge::Unevaluated, "The expression is not evaluated here (sizeof, alignof, _Generic)."},
             {found.edge == Edge::Macro, "The expression is an argument of a C macro, which may evaluate it once, "
                                         "several times or not at all."},
             {found.in_place, "The expression is changed or its address taken here; a variable would hold a copy."},
             {loop, "The expression runs on every iteration of its loop."},
             {holder->kind == StmtKind::Case, "A case value must stay a constant."},
             {(storage & (STORAGE_STATIC | STORAGE_THREAD_LOCAL | STORAGE_CONSTEXPR)) != 0,
              "The initializer of a static, thread_local or constexpr object must stay a constant."},
             {std::any_of(path.begin(), path.end(), [](const Stmt *s) { return s->kind == StmtKind::Defer; }),
              "The expression is in a deferred statement, which runs later (spec 7.12)."},
             {find_attribute(holder->attrs, "inline") != nullptr,
              "The statement is marked '[[inline]]': extracting from it could change which calls are inlined "
              "(spec 7.5)."},
             {!braced, "Put the statement in braces first."},
         }) {
        if (holds) {
            return message;
        }
    }

    return {};
}

/** Answer a `variable` request: the offset of the statement the declaration goes before, or why it cannot be made. */
void write_variable(const Module &module, uint32_t begin, uint32_t end, std::ostream &out) {
    const Decl *function = enclosing_function(module, begin, end).first;

    if (function == nullptr) {
        refuse(out, "Select code inside a function body that parses.");

        return;
    }

    uint32_t last = last_operand(*module.file, function->body->loc.offset, begin, end);
    Found found;
    const Stmt *holder = nullptr;
    std::vector<const Stmt *> path;
    std::vector<const Stmt *> held;  // the statements around `holder`

    walk(function->body, path, [&](const Stmt *stmt, const std::vector<const Stmt *> &around) {
        for_roots(stmt, [&](const Expr *root) {
            if (found.expr == nullptr && last != NONE) {
                find_selected(root, {begin, last}, Edge::Plain, stmt->destructures, found);
                holder = found.expr != nullptr ? stmt : nullptr;
                held = around;
            }
        });
    });

    // An expression of a `for`'s first clause goes before the `for`.
    bool first_clause = holder != nullptr && held.back()->kind == StmtKind::For && held.back()->init == holder;
    const Stmt *before = first_clause ? held.back() : holder;
    held.resize(held.size() - (first_clause ? 1 : 0));
    std::string_view refusal = found.expr == nullptr ? "Select a whole expression of a statement."
                                                     : variable_refusal(found, holder, held);

    if (!refusal.empty()) {
        refuse(out, refusal);
    } else {
        out << "variable\t" << before->loc.offset << '\n';
    }
}

/** Read `request[from, to)` as an offset; false when it is not a decimal number that fits. */
bool read_offset(const std::string &request, size_t from, size_t to, uint32_t &offset) {
    auto [stop, error] = std::from_chars(request.data() + from, request.data() + to, offset);

    return error == std::errc() && stop == request.data() + to;
}

} // namespace

bool write_extract(const Program &program, const std::string &request, std::ostream &out) {
    size_t kind_end = request.find(':');
    size_t begin_end = kind_end == std::string::npos ? kind_end : request.find(':', kind_end + 1);
    size_t end_end = begin_end == std::string::npos ? begin_end : request.find(':', begin_end + 1);
    uint32_t begin = 0;
    uint32_t end = 0;

    if (end_end == std::string::npos || request.compare(0, kind_end, "variable") != 0 ||
        !read_offset(request, kind_end + 1, begin_end, begin) || !read_offset(request, begin_end + 1, end_end, end)) {
        error_general("'--extract' needs 'variable:<begin>:<end>:<file>'");

        return false;
    }

    std::string file = request.substr(end_end + 1);
    std::error_code error;
    auto loaded = std::find_if(program.modules.begin(), program.modules.end(), [&](const auto &module) {
        return std::filesystem::equivalent(module->file->path, file, error);
    });

    if (loaded == program.modules.end()) {
        refuse(out, "cove does not load " + file + " in this build.");
    } else if (end < begin || end > (*loaded)->file->text.size()) {
        refuse(out, "Select code inside a function body that parses.");
    } else {
        write_variable(**loaded, begin, end, out);
    }

    return true;
}

} // namespace cove
