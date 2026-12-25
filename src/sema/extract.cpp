// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/extract.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <initializer_list>
#include <map>
#include <span>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "support/diag.h"

// The extract query (docs/build/editor-index.md, The extract query). Expressions record one place, their operator's for
// binary forms, and no end, so a selection is matched by its first token and its last token that is not a closing
// bracket, lexed from the function body's `{`, against the smallest and largest place in each expression's subtree,
// searched from each statement's own expressions down.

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
 * macro decides, and what `sizeof` and `alignof` hold does not run.
 */
std::vector<std::pair<const Expr *, Edge>> operands(const Expr *e) {
    bool unevaluated = e->kind == ExprKind::SizeofExpr || e->kind == ExprKind::SizeofType ||
                       e->kind == ExprKind::AlignofType;
    bool right_later = (e->kind == ExprKind::Binary && (e->op == "&&" || e->op == "||")) ||
                       e->kind == ExprKind::Coalesce || e->kind == ExprKind::Comma || e->kind == ExprKind::Conditional;
    bool left_later = e->kind == ExprKind::Conditional || e->kind == ExprKind::Chain;
    // A name Cove does not declare and no header gives as a function or variable, a macro of a `.cove` file included.
    const Expr *callee = e->kind == ExprKind::Call ? e->lhs : nullptr;
    bool macro = callee != nullptr && callee->kind == ExprKind::Name && callee->name.sym == nullptr &&
                 callee->name.local == LocalRef{} &&
                 (callee->name.c_decl == nullptr || callee->name.c_decl->kind == CKind::Macro);
    auto edge = [unevaluated](bool later) {
        return unevaluated ? Edge::Unevaluated : later ? Edge::Later : Edge::Plain;
    };
    std::vector<std::pair<const Expr *, Edge>> operands = {
        {e->cond, edge(false)}, {e->lhs, edge(left_later)}, {e->rhs, edge(right_later)}};

    for (const Expr *arg : e->args) {
        operands.emplace_back(arg, macro ? Edge::Macro : edge(false));
    }

    for_initializer(e->init, [&](const Expr *item) { operands.emplace_back(item, edge(false)); });
    std::erase_if(operands, [](const auto &operand) { return operand.first == nullptr; });

    return operands;
}

/**
 * The span of `e`: its own place, a member's name or a qualified name's last segment, but for a node the checker made,
 * and its operands' spans.
 */
Span span(const Expr *e) {
    bool named = e->kind == ExprKind::Name && !e->name.segments.empty();
    uint32_t own = e->kind == ExprKind::Member ? e->member.loc.offset
                   : named                     ? e->name.segments.back().loc.offset
                                               : e->loc.offset;
    Span s = e->made ? Span{NONE, 0} : Span{std::min(e->loc.offset, own), own};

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

/** Find the written expression under `e`, outermost first, whose span is `want`, keeping the first found. */
void find_selected(const Expr *e, Span want, Edge edge, bool in_place, Found &found) {
    Span s = span(e);

    if (found.expr != nullptr || want.first < s.first || s.last < want.last) {
        return;
    }

    if (s == want && !e->made) {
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

} // namespace

std::pair<Decl *, const ImplDecl *> enclosing_function(const Module &module, uint32_t begin, uint32_t end) {
    for (DeclGroup *group : module.ast.items) {
        const ImplDecl *impl = group->kind == GroupKind::Impl ? group->impl : nullptr;
        std::vector<DeclGroup *> items = impl != nullptr ? impl->items : std::vector<DeclGroup *>{group};

        for (const DeclGroup *item : items) {
            for (Decl *decl : item->decls) {
                if (decl->body != nullptr && decl->body->loc.offset < begin && end <= decl->body->end_loc.offset) {
                    return {decl, impl};
                }
            }
        }
    }

    return {};
}

namespace {

/** The first name under `e` that names a variable `group` declares, as `n` in `int n = f(n);`; else empty. */
std::string_view own_declared_name(const Expr *e, const DeclGroup &group) {
    const Decl *named = e->kind == ExprKind::Name ? e->name.local.decl : nullptr;

    if (named != nullptr && std::ranges::find(group.decls, named) != group.decls.end()) {
        return e->name.segments.back().name;
    }

    for (auto [operand, edge] : operands(e)) {
        if (std::string_view name = own_declared_name(operand, group); !name.empty()) {
            return name;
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
 * whose first clause it is, in the order of the list in docs/editors/refactoring.md, Extracting a variable; empty when
 * it can.
 *
 * @param holder - the statement one of whose own expressions holds the selection.
 * @param path - the statements around `before`, innermost last.
 */
std::string variable_refusal(const Found &found, const Stmt *holder, const std::vector<const Stmt *> &path) {
    const Expr *e = found.expr;
    std::string_view own = holder->decl != nullptr ? own_declared_name(e, *holder->decl) : "";
    std::string own_message = "The expression names '" + std::string(own) + "', which its own declaration declares: "
                              "before the declaration, the name would mean another.";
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
             {found.edge == Edge::Unevaluated, "The expression is not evaluated here (sizeof, alignof)."},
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
             {!own.empty(), own_message},
             {!braced, "Put the statement in braces first."},
         }) {
        if (holds) {
            return std::string(message);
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
    std::string refusal = found.expr == nullptr ? "Select a whole expression of a statement."
                                                : variable_refusal(found, holder, held);

    if (!refusal.empty()) {
        refuse(out, refusal);
    } else {
        out << "variable\t" << before->loc.offset << '\n';
    }
}

/** The storage-class keywords that a parameter's declaration leaves out; for `constexpr` it has `const`. */
constexpr std::array<std::string_view, 5> STORAGE_WORDS = {"static", "extern", "auto", "thread_local", "inline"};

/** The qualifiers that a variable's return type leaves out where they are the variable's own. */
constexpr std::array<std::string_view, 4> QUALIFIER_WORDS = {"const", "volatile", "restrict", "atomic"};

/** The storage classes that give an object a lifetime other than its block's. */
constexpr uint8_t LASTING_STORAGE = STORAGE_STATIC | STORAGE_EXTERN | STORAGE_THREAD_LOCAL;

/** A name of the enclosing function: declared outside the selection, a parameter; in it and used after it, a result. */
struct Local {
    LocalRef ref;  // its `decl` or `param`
    std::string_view name;
    uint32_t first = 0;  // the offset of its declaration's first token
    uint32_t at = 0;     // the offset of its name there
    bool array = false;
    bool adjusted = false;  // a parameter declared as an array, so a pointer to its element type (C23 6.7.7.4)
    bool pointer = false;
    std::vector<uint32_t> uses;  // the offsets of its names in the selection
    std::map<uint32_t, uint64_t> lengths{};  // the array lengths written as numbers (OwnNames), by their `[`
};

/** What extract function moves: the enclosing function, the statements selected and the locals they name or declare. */
struct Moved {
    const Decl *function = nullptr;
    std::vector<const Stmt *> statements;
    uint32_t next = NONE;  // the offset of the item after the last statement, or of the block's `}`
    uint32_t selected = NONE;      // the offset of the first statement selected, which may stay before the call
    const Stmt *blamed = nullptr;  // the statement whose declaration or compound literal causes the refusal
    std::vector<Local> locals;
    std::vector<Local> results;       // the variables they declare and later code names, in declaration order
    std::vector<std::string> passed;  // the objects of theirs whose address a call gets, as a message names them
};

/** Take the items of the innermost block around bytes `begin` to `end` that start in them, and where the next does. */
void select_statements(Moved &moved, uint32_t begin, uint32_t end) {
    const Stmt *block = nullptr;
    std::vector<const Stmt *> path;

    walk(moved.function->body, path, [&](const Stmt *stmt, const std::vector<const Stmt *> &) {
        if (stmt->kind == StmtKind::Compound && stmt->loc.offset < begin && end <= stmt->end_loc.offset) {
            block = stmt;
        }
    });

    for (const Stmt *item : block->items) {
        if (begin <= item->loc.offset && item->loc.offset < end) {
            moved.statements.push_back(item);
        } else if (end <= item->loc.offset && moved.next == NONE) {
            moved.next = item->loc.offset;
        }
    }

    moved.next = moved.next == NONE ? block->end_loc.offset : moved.next;
    moved.selected = moved.statements.empty() ? NONE : moved.statements.front()->loc.offset;
}

/**
 * Why the statements cannot run in another function: a jump out of them or a defer of their own, the first statement
 * that has one deciding; empty when they can.
 */
std::string_view jump_refusal(const std::vector<const Stmt *> &statements) {
    std::string_view refusal;
    std::vector<const Stmt *> path;
    auto check = [&refusal](const Stmt *stmt, const std::vector<const Stmt *> &around) {
        auto inside = [&around](std::initializer_list<StmtKind> kinds) {
            return std::any_of(around.begin(), around.end(), [&kinds](const Stmt *s) {
                return std::find(kinds.begin(), kinds.end(), s->kind) != kinds.end();
            });
        };
        bool loop = inside({StmtKind::While, StmtKind::DoWhile, StmtKind::For});
        bool label = stmt->kind == StmtKind::Case || stmt->kind == StmtKind::Default;
        bool outer = (stmt->kind == StmtKind::Break && !loop && !inside({StmtKind::Switch})) ||
                     (stmt->kind == StmtKind::Continue && !loop) || (label && !inside({StmtKind::Switch}));

        std::string_view message =
            stmt->kind == StmtKind::Return ? "The selection holds a return."
            : stmt->kind == StmtKind::Goto || stmt->kind == StmtKind::Label ? "The selection holds a goto or a label."
            : outer ? "The selection holds a break, continue, case or default of a statement around it."
            : stmt->kind == StmtKind::Defer && around.empty()
                ? "A defer at the selection's own level would run at the end of the new function (spec 7.12)."
                : "";
        refusal = refusal.empty() ? message : refusal;
    };

    for (const Stmt *statement : statements) {
        walk(statement, path, check);
    }

    return refusal;
}

/** True if the header `file`, as libclang names it, is under the directory `root`. */
bool under(const std::string &file, const std::string &root) {
    std::error_code error;
    std::filesystem::path relative =
        std::filesystem::weakly_canonical(file, error).lexically_relative(std::filesystem::weakly_canonical(root, error));

    return !file.empty() && !relative.empty() && *relative.begin() != "..";
}

/**
 * The first name in bytes `begin` to `end` that is a macro of the project, whose body may return, jump or store into a
 * local where no query looks: one of a C header under the source root `root`, by the place the header reader
 * recorded; empty when there is none.
 */
std::string_view project_macro(const Module &module, const std::string &root, uint32_t begin, uint32_t end) {
    std::unordered_set<std::string_view> defined;

    for (const Expr &e : module.ast.all<Expr>()) {
        const CName *macro = e.kind == ExprKind::Name ? e.name.c_decl : nullptr;

        if (macro != nullptr && macro->kind == CKind::Macro && under(macro->file, root)) {
            defined.insert(e.name.segments.back().name);
        }
    }

    for (const Token &token : module.tokens) {
        if (token.kind == TokenKind::Identifier && begin <= token.loc.offset && token.loc.offset < end &&
            defined.contains(token.text)) {
            return token.text;
        }
    }

    return {};
}

/**
 * The declaration of the parameter `local` becomes: its own tokens, from its first one to the end of its declarator,
 * one space wherever the source has blanks or a comment between two, with `*name` for a pointer, `(*name)` for an
 * array, `(**name)` for an adjusted array parameter in place of its name and the first `[…]` after it, which is what
 * the adjustment makes a pointer, `const` for `constexpr`, and no other storage-class keyword, `alignas(…)` or
 * `[[inline]]`, which no parameter takes; an array length of `local.lengths` as its number.
 *
 * @param returned - give the type of `local`, or what it returns, instead: a tab in place of its name, no attribute,
 * and none of its own qualifiers, those directly before the name and, but in a pointer's declarator, those before any
 * other word.
 * @param qualified - keep those qualifiers.
 */
std::string parameter_text(const SourceFile &file, const Local &local, bool returned = false, bool qualified = false) {
    Lexer lexer(file, local.first);
    int depth = 0;
    int angles = 0;       // the type argument lists open outside brackets, of which a `>>` ends two
    int name_depth = -1;  // an adjusted array parameter's name's depth, until the first `[` after it not deeper
    int dropping = -1;    // the depth of that `[`, or of what `alignas` or `[[inline]]` opens, until its end
    bool alignment = false;  // whether the token before is `alignas`
    std::string_view attribute = returned ? "[[" : "[[inline]]";  // the start of an attribute left out
    const Type *type = local.ref.decl != nullptr ? local.ref.decl->type : local.ref.param->type;
    // The first qualifiers' owner.
    bool pointee = returned && (type->kind == TypeKind::Function ? type->base : type)->kind == TypeKind::Pointer;
    std::string name(local.name);
    std::string text;
    size_t unqualified = 0;     // the length of `text` after its last word that is no qualifier
    size_t last = local.first;  // the end of the token before

    for (Token token = lexer.next(); token.kind != TokenKind::Eof; token = lexer.next()) {
        bool closing = token.is(")") || token.is("]") || token.is("}");

        if (depth == 0 && (token.is("=") || token.is(";") || (token.is(",") && angles == 0) || closing)) {
            break;
        }

        bool adjusted = name_depth >= 0 && token.is("[") && depth <= name_depth;
        auto length = adjusted || dropping >= 0 ? local.lengths.end() : local.lengths.find(token.loc.offset);
        bool numbered = length != local.lengths.end();
        bool opens = adjusted || numbered || (alignment && token.is("(")) ||
                     (depth == 0 && std::string_view(file.text).substr(token.loc.offset).starts_with(attribute));
        alignment = token.is("alignas");
        bool qualifier = returned && !qualified && contains(QUALIFIER_WORDS, token.text);
        bool dropped = opens || alignment || dropping >= 0 || (qualifier && text.empty() && !pointee) ||
                       (returned && token.is("constexpr")) ||
                       (token.kind == TokenKind::Keyword && contains(STORAGE_WORDS, token.text));
        dropping = opens ? depth : (dropping >= 0 && closing && depth == dropping + 1 ? -1 : dropping);
        name_depth = opens ? -1 : name_depth;
        angles += depth > 0 ? 0 : token.is("<") ? 1 : token.is(">") ? -1 : token.is(">>") ? -2 : 0;
        depth += token.is("(") || token.is("[") || token.is("{") ? 1 : closing ? -1 : 0;
        bool named = token.loc.offset == local.at;
        bool pointer = local.pointer && named;
        name_depth = pointer && local.adjusted ? depth : name_depth;
        std::string word = returned && named       ? "\t"
                           : token.is("constexpr") ? "const"
                           : !pointer              ? std::string(token.text)
                           : local.array           ? "(*" + name + ")"
                           : local.adjusted        ? "(**" + name + ")"
                                                   : "*" + name;

        if (returned && named) {
            text.resize(unqualified);
            text += text.ends_with('*') ? word : " " + word;

            if (type->kind == TypeKind::Function) {
                break;  // its parameters and body, which the type it returns has no part in
            }
        } else if (numbered) {
            text += "[" + std::to_string(length->second) + "]";
        } else if (!dropped) {
            text += (text.empty() || token.loc.offset == last ? "" : " ") + word;
        }

        unqualified = qualifier ? unqualified : text.size();
        last = token.loc.offset + token.text.size();
    }

    return text;
}

/** The statement that declares `group`, itself or as a destructuring's element; null when none does or it is null. */
const Stmt *declaring(const std::vector<const Stmt *> &statements, const DeclGroup *group) {
    auto declares = [group](const Stmt *s) {
        return s->decl == group || std::ranges::find(s->elements, group) != s->elements.end();
    };
    auto found = std::ranges::find_if(statements, declares);

    return group == nullptr || found == statements.end() ? nullptr : *found;
}

/**
 * Why the new function cannot return `local`, a name the statements declare and later code names, in the order of the
 * list in docs/editors/refactoring.md, Extracting a function; empty when it can.
 */
std::string result_refusal(const SourceFile &file, const Moved &moved, const Local &local) {
    const Decl *decl = local.ref.decl;
    const DeclGroup *group = decl != nullptr ? decl->group : nullptr;
    uint8_t storage = group != nullptr ? group->storage : 0;
    // A destructuring's element has no initializer of its own, and gets its value from the call.
    const Stmt *statement = declaring(moved.statements, group);
    bool declared = statement != nullptr && statement->decl == group;
    std::string_view reason =
        group == nullptr || (storage & STORAGE_TYPEDEF) != 0 || decl->is_function() ? "is no variable"
        : (storage & (LASTING_STORAGE | STORAGE_CONSTEXPR)) != 0 ? "is static, extern, thread_local or constexpr"
        : decl->sem != nullptr && decl->sem->kind == SemKind::Array ? "is an array, which no function returns"
        : declared && !decl->has_init
            ? "has no initializer, so the new function might return it without a value"
        : group->defined_tag() != nullptr ? "defines its type"
        : group->align_type != nullptr || group->align_expr != nullptr ||
                parameter_text(file, local).find("[[") != std::string::npos
            ? "has an attribute or alignment, which its declaration at the call could not keep"
            : "";

    return reason.empty() ? ""
                          : "'" + std::string(local.name) + "' is declared in the selection and used after it, but " +
                                std::string(reason) + "; declare it before the selection.";
}

/**
 * Collect into `moved`, in declaration order, the locals that bytes `begin` to `end` of its function name and do not
 * declare, with their uses, and those they declare that later code names. Why they cannot become a function, when they
 * cannot: a local that cannot be passed or returned, or an enum constant declared in the function.
 */
std::string collect_locals(const Module &module, uint32_t begin, uint32_t end, Moved &moved) {
    auto inside = [begin, end](const Loc &loc) { return begin <= loc.offset && loc.offset < end; };
    std::vector<Local> &locals = moved.locals;
    std::string result_message;

    for (const Expr &e : module.ast.all<Expr>()) {
        const LocalRef &ref = e.name.local;
        const Decl *decl = ref.decl;
        uint8_t storage = decl != nullptr ? decl->group->storage : 0;
        bool after = end <= e.loc.offset && e.loc.offset < moved.function->body->end_loc.offset;
        const Ident *declared = decl != nullptr              ? &decl->name
                                : ref.enumerator != nullptr ? &ref.enumerator->name
                                                            : nullptr;
        bool own = declared != nullptr && inside(declared->loc);

        if (e.kind != ExprKind::Name || (own ? !after : !inside(e.loc))) {
            continue;
        }

        if (decl != nullptr && innermost(decl->type)->kind == TypeKind::Inferred) {
            moved.blamed = declaring(moved.statements, decl->group);

            return "'" + decl->name.name + "' is declared with auto; write its type first.";
        }

        auto same = [&ref](const Local &l) { return l.ref == ref; };

        if (own) {
            if (std::ranges::none_of(moved.results, same)) {
                uint32_t first = decl != nullptr ? decl->group->loc.offset : 0;
                moved.results.push_back({ref, declared->name, first, declared->loc.offset, false, false, false, {}});

                if (result_message.empty()) {
                    result_message = result_refusal(*module.file, moved, moved.results.back());
                    moved.blamed = declaring(moved.statements, decl != nullptr ? decl->group : nullptr);
                }
            }

            continue;
        }

        if (ref.enumerator != nullptr) {
            return "The selection names '" + ref.enumerator->name.name +
                   "', an enum constant declared in the function.";
        }

        if (ref.param == nullptr && (decl == nullptr || (storage & STORAGE_TYPEDEF) != 0 || decl->is_function())) {
            continue;
        }

        const Ident &name = decl != nullptr ? decl->name : ref.param->name;

        if (decl != nullptr && decl->type->kind == TypeKind::Array && decl->type->array_size == nullptr) {
            return "'" + name.name + "' is an array sized by its initializer; write its size first.";
        }

        if (decl == nullptr && ref.param->loc.file == nullptr) {
            return "'" + name.name + "' cannot be passed to another function.";
        }

        auto local = std::find_if(locals.begin(), locals.end(), same);

        if (local == locals.end()) {
            uint32_t first = decl != nullptr ? decl->group->loc.offset : ref.param->loc.offset;
            bool array = decl != nullptr && decl->type->kind == TypeKind::Array;
            bool adjusted = decl == nullptr && ref.param->type->kind == TypeKind::Array;
            // Only an automatic scalar may go by value: a copy of anything else could miss a change.
            bool scalar = e.sem != nullptr && (e.sem->quals & QUAL_VOLATILE) == 0 &&
                          (e.sem->kind == SemKind::Builtin || e.sem->kind == SemKind::Pointer);
            bool automatic = (storage & LASTING_STORAGE) == 0;
            locals.push_back({ref, name.name, first, name.loc.offset, array, adjusted, !scalar || !automatic, {}});
            local = locals.end() - 1;
        }

        local->uses.push_back(e.loc.offset);
    }

    std::ranges::sort(locals, {}, &Local::at);
    std::ranges::sort(moved.results, {}, &Local::at);

    return result_message;
}

/** The object `e` is or is a part of: what its members, an array's elements by `*` or `->` too, and `(…)` start with. */
const Expr *whole_object(const Expr *e) {
    auto array = [](const Expr *of) { return of->sem != nullptr && of->sem->kind == SemKind::Array; };

    while (e->kind == ExprKind::Paren || (e->kind == ExprKind::Unary && e->op == "*" && array(e->lhs)) ||
           (e->kind == ExprKind::Member && (e->op == "." ? e->auto_derefs == 0 : array(e->lhs))) ||
           (e->kind == ExprKind::Index && (e->lhs->sem == nullptr || e->lhs->sem->kind != SemKind::Pointer))) {
        e = e->lhs;
    }

    return e;
}

/**
 * Call f(object, passed) for each place under `e` that takes an object's address: `&`, a receiver or operand passed by
 * address, an array that decays or becomes a slice, and an argument whose address a C macro takes, or may take.
 *
 * @param passed - whether `e` is in an argument of a call, which then gets the address; else the address is kept.
 * @param in_place - whether the expression around `e` uses it as an object, so that an array does not decay.
 */
template <typename F> void for_addresses(const Expr *e, bool passed, bool in_place, F &&f) {
    const SemType *type = e->converted_from != nullptr ? e->converted_from : e->sem;  // an array's, made a slice
    bool array = type != nullptr && type->kind == SemKind::Array;
    bool call = e->kind == ExprKind::Call;
    const Expr *receiver = call && e->receiver != ReceiverKind::None ? e->lhs->lhs : e->lhs;
    // The call that a slice's `s[i]` or `s[a:b]` is made into, whose `self` std::slice does not keep.
    bool subscript = call && e->lhs->made && slice_element(receiver->sem) != nullptr;
    bool part = e->kind == ExprKind::Member || e->kind == ExprKind::Assign || e->kind == ExprKind::Unary ||
                (e->kind == ExprKind::Index && e->op != ":");
    std::vector<std::pair<const Expr *, Edge>> parts = operands(e);
    size_t macro_args = call && parts.back().second == Edge::Macro ? e->args.size() : 0;

    if (array && (!in_place || e->converted_from != nullptr)) {
        f(whole_object(e), passed);
    }

    if (e->kind == ExprKind::Unary && e->op == "&") {
        f(whole_object(e->lhs), passed);
    }

    if (e->receiver == ReceiverKind::Address && !subscript) {
        f(whole_object(receiver), true);
    }

    if (e->rhs_receiver == ReceiverKind::Address) {
        f(whole_object(e->rhs), true);
    }

    for (size_t i = 0; i < macro_args; i++) {
        std::string_view accesses = e->macro_answer != nullptr ? e->macro_answer->accesses : std::string_view();

        if (i >= accesses.size() || accesses[i] == 'a' || accesses[i] == '?') {
            f(whole_object(e->args[i]), true);
        }
    }

    for (auto [operand, edge] : parts) {
        if (edge != Edge::Unevaluated) {
            bool left = operand == e->lhs;
            for_addresses(operand, (passed && e->kind != ExprKind::Assign) || (call && !left),
                          left && (e->kind == ExprKind::Paren ? in_place : part), f);
        }
    }
}

/**
 * Why a result may dangle: the statements keep the address of a result, or of any object of theirs when a result's type
 * can hold one; empty when they do not. Objects whose address only calls get go in `moved.passed`; those of an
 * inner block, which end with it, extracted or not, do not count.
 */
std::string address_refusal(Moved &moved) {
    auto holds_address = [](const SemType *type) {
        return is_unknown(type) ||
               (!is_arithmetic(type) && type->kind != SemKind::Vector && type->kind != SemKind::Matrix);
    };
    bool carried = std::ranges::any_of(moved.results, holds_address, [](const Local &l) { return l.ref.decl->sem; });
    std::string refusal;
    std::vector<const Stmt *> path;
    const Stmt *walked = nullptr;
    auto check = [&](const Expr *object, bool passed) {
        const LocalRef ref = object->kind == ExprKind::Name ? object->name.local : LocalRef{};
        const DeclGroup *group = ref.decl != nullptr ? ref.decl->group : nullptr;
        const Stmt *holder = declaring(moved.statements, group);
        bool own = group != nullptr && holder != nullptr && (group->storage & LASTING_STORAGE) == 0 &&
                   !ref.decl->is_function();
        bool result = own && std::ranges::find(moved.results, ref, &Local::ref) != moved.results.end();

        if (!result && !(carried && (own || (object->kind == ExprKind::CompoundLiteral && path.empty())))) {
            return;
        }

        std::string name = own ? "'" + ref.decl->name.name + "'" : "a compound literal";

        if (!passed && refusal.empty()) {
            refusal = "The selection keeps the address of " + name +
                      ", which would end when the new function returns; declare it before the selection.";
            moved.blamed = own ? holder : walked;
        } else if (std::ranges::find(moved.passed, name) == moved.passed.end()) {
            moved.passed.push_back(name);
        }
    };

    for (const Stmt *statement : moved.statements) {
        walked = statement;
        walk(statement, path, [&check](const Stmt *stmt, const std::vector<const Stmt *> &) {
            for_roots(stmt, [&check](const Expr *root) { for_addresses(root, false, false, check); });
        });
    }

    return refusal;
}

/**
 * Leave the statements up to the one blamed for the refusal before the call, where the rest can use what they declare,
 * and clear what was collected; false, changing nothing, unless each of them declares only variables and no type, and
 * a statement is left to move, without an attribute before its place, which would stay and mark the call.
 */
bool keep_declarations(Moved &moved) {
    auto variables = [](const DeclGroup *group) {
        return group == nullptr ||  // a destructuring's `_`
               (!group->decls.empty() && (group->storage & STORAGE_TYPEDEF) == 0 && group->defined_tag() == nullptr &&
                !group->decls.front()->is_function());
    };
    auto declares = [&variables](const Stmt *s) {
        return (s->kind == StmtKind::Decl && variables(s->decl)) ||
               (s->kind == StmtKind::Destructure && std::ranges::all_of(s->elements, variables));
    };
    auto blamed = std::ranges::find(moved.statements, moved.blamed);
    auto rest = blamed == moved.statements.end() ? blamed : blamed + 1;

    if (rest == moved.statements.end() || !std::all_of(moved.statements.begin(), rest, declares) ||
        (!(*rest)->attrs.empty() && (*rest)->kind != StmtKind::Decl && (*rest)->kind != StmtKind::Destructure)) {
        return false;
    }

    moved.statements.erase(moved.statements.begin(), rest);
    moved.locals.clear();
    moved.results.clear();
    moved.passed.clear();
    moved.blamed = nullptr;

    return true;
}

/**
 * Why bytes `begin` to `end` cannot become a function, in the order of the list in docs/editors/refactoring.md,
 * Extracting a function; empty when they can, with what moves in `moved`.
 */
std::string function_refusal(const Module &module, const std::string &root, uint32_t begin, uint32_t end,
                             Moved &moved) {
    auto [function, impl] = enclosing_function(module, begin, end);

    if (function == nullptr || impl != nullptr || !function->type_params.empty()) {
        return function == nullptr ? "Select code inside a function body that parses."
               : impl != nullptr   ? "Extracting a function from an impl is not supported yet: Cove has no private "
                                     "impl members (spec 9)."
                                   : "Extracting from a generic body is not supported yet (spec 8).";
    }

    moved.function = function;
    select_statements(moved, begin, end);
    // A preprocessor line, the conditionals the C compiler decided and those on lines it skips included (spec 2.4).
    auto directive = [&](const Token &token) {
        return token.kind == TokenKind::Directive && begin <= token.loc.offset && token.loc.offset < end;
    };
    bool directives =
        std::ranges::any_of(module.tokens, directive) || std::ranges::any_of(module.skipped_tokens, directive);
    std::string refusal = directives                ? "The selection holds a preprocessor line."
                          : moved.statements.empty() ? "Select whole statements of one block."
                                                     : std::string(jump_refusal(moved.statements));
    std::string_view macro = refusal.empty() ? project_macro(module, root, begin, end) : "";

    if (!macro.empty()) {
        refusal = "'" + std::string(macro) + "' is a macro of this project; its body is not looked into.";
    }

    if (!refusal.empty()) {
        return refusal;
    }

    // Each round leaves fewer statements to move, so this ends.
    do {
        refusal = collect_locals(module, moved.statements.front()->loc.offset, end, moved);
        refusal = refusal.empty() ? address_refusal(moved) : refusal;
    } while (!refusal.empty() && keep_declarations(moved));

    return refusal;
}

/**
 * Mark the scalar locals that go by pointer too: those the selection stores into, and those the function takes the
 * address of anywhere, through `&` or a method's `self`, or passes to a C macro, which may do either. A local of any
 * other type already goes by pointer, so a store into its member or element needs no rule.
 */
void mark_pointers(const Module &module, uint32_t begin, uint32_t end, Moved &moved) {
    auto mark = [&moved](const Expr *e) {
        const Expr *named = strip_parens(e);
        LocalRef ref = named->kind == ExprKind::Name ? named->name.local : LocalRef{};

        for (Local &local : moved.locals) {
            local.pointer = local.pointer || (ref != LocalRef{} && local.ref == ref);
        }
    };
    auto selected = [begin, end](const Loc &loc) { return begin <= loc.offset && loc.offset < end; };
    const Stmt *body = moved.function->body;

    for (const Expr &e : module.ast.all<Expr>()) {
        bool in_body = body->loc.offset < e.loc.offset && e.loc.offset < body->end_loc.offset;

        if (selected(e.loc) && written_operand(e) != nullptr) {
            mark(written_operand(e));
        } else if (in_body && e.kind == ExprKind::Unary && e.op == "&") {
            mark(e.lhs);
        } else if (in_body && e.kind == ExprKind::Call && e.receiver == ReceiverKind::Address) {
            mark(e.lhs->lhs);
        }

        for (auto [operand, edge] : in_body ? operands(&e) : std::vector<std::pair<const Expr *, Edge>>{}) {
            if (edge == Edge::Macro) {
                mark(operand);
            }
        }
    }

    // A destructuring `a, b = f();` stores into the operands of its commas, of which only the last is an assignment's.
    for (const Stmt &stmt : module.ast.all<Stmt>()) {
        bool destructures = stmt.destructures && selected(stmt.loc);

        for (const Expr *target : destructures ? comma_operands(stmt.expr) : std::vector<Expr *>{}) {
            mark(target);
        }
    }
}

/** Looks for names in a declaration that mean nothing, or something else, in the new function's parameter list. */
struct OwnNames {
    std::span<const Local> passed;  // the parameters before it
    std::map<uint32_t, uint64_t> &lengths;

    /** `path`'s name if the function declares it and no parameter in `passed` has its value, else its arguments'. */
    std::string_view in(const NamePath &path) const {
        auto same = [&path](const Local &local) { return local.ref == path.local && !local.pointer; };
        bool usable = path.local == LocalRef{} || std::ranges::any_of(passed, same);
        std::string_view name = usable ? std::string_view() : path.segments.back().name;

        for (const Type *arg : path.type_args) {
            name = name.empty() ? in(arg, nullptr) : name;
        }

        return name;
    }

    /** The first such name in `e`. */
    std::string_view in(const Expr *e) const {
        std::string_view name = in(e->name).empty() ? in(e->type, nullptr) : in(e->name);

        for (auto [operand, edge] : operands(e)) {
            name = name.empty() ? in(operand) : name;
        }

        return name;
    }

    /**
     * The first such name in `type`, as written, whose meaning is `sem`, or null. An array length with a name of the
     * function goes in `lengths` where Cove computes it, also for a passed `N`, which is no constant as a parameter.
     */
    std::string_view in(const Type *type, const SemType *sem) const {
        if (type == nullptr) {
            return {};
        }

        const NamePath &path = type->kind == TypeKind::Tag ? type->tag->name : type->name;
        const Expr *held = type->kind == TypeKind::Array ? type->array_size : type->typeof_expr;
        bool computed = type->kind == TypeKind::Array && held != nullptr && sem != nullptr && sem->length;
        const SemType *base = sem == nullptr || type->kind == TypeKind::AtomicSpecifier ? sem : sem->base;
        std::string_view name = in(path);

        if (computed && !OwnNames{{}, lengths}.in(held).empty()) {
            lengths[type->loc.offset] = *sem->length;
        } else if (held != nullptr) {
            name = in(held);
        }

        for (const Param &param : type->params) {
            name = name.empty() ? in(param.type, param.sem) : name;
        }

        name = name.empty() ? in(type->typeof_type, sem) : name;

        return name.empty() ? in(type->base, base) : name;
    }
};

/**
 * Why the type of a parameter or result cannot be written in the new function's declaration: it names what the
 * enclosing function declares; empty when each can. A result's type stands before the parameters.
 */
std::string own_name_refusal(Moved &moved) {
    auto refusal = [](Local &local, std::span<const Local> passed) {
        const auto [decl, param] = std::pair(local.ref.decl, local.ref.param);
        std::string_view name = OwnNames{passed, local.lengths}.in(decl != nullptr ? decl->type : param->type,
                                                                   decl != nullptr ? decl->sem : param->sem);

        return name.empty() ? "" : "The type of '" + std::string(local.name) + "' names '" + std::string(name) +
                                       "', a name of this function that the new one's declaration cannot use.";
    };
    std::string message;

    for (size_t i = 0; i < moved.locals.size() && message.empty(); i++) {
        message = refusal(moved.locals[i], std::span(moved.locals).first(i));
    }

    for (size_t i = 0; i < moved.results.size() && message.empty(); i++) {
        message = refusal(moved.results[i], {});
    }

    return message;
}

/**
 * Answer a `function` request: where the enclosing function and the statements are, each parameter with how it is
 * passed and its declaration, each result with its declaration and its type around the name, the objects whose address
 * a call gets, and the uses of the pointer parameters; or why the statements cannot become a function.
 *
 * @param root - the source root, whose C headers' macros are the project's.
 */
void write_function(const Module &module, const std::string &root, uint32_t begin, uint32_t end, std::ostream &out) {
    Moved moved;
    std::string refusal = function_refusal(module, root, begin, end, moved);

    if (refusal.empty()) {
        mark_pointers(module, moved.statements.front()->loc.offset, end, moved);
        refusal = own_name_refusal(moved);
    }

    if (!refusal.empty()) {
        refuse(out, refusal);

        return;
    }

    uint32_t first = moved.statements.front()->loc.offset;

    out << "function\t" << moved.function->group->loc.offset << '\t' << moved.function->body->end_loc.offset << '\t'
        << moved.selected << '\t' << moved.next << '\n'
        << (first == moved.selected ? "" : "kept\t" + std::to_string(first) + "\n");
    std::vector<std::pair<uint32_t, std::string_view>> uses;

    for (const Local &local : moved.locals) {
        out << "param\t" << local.name << '\t' << (local.pointer ? "pointer" : "value") << '\t'
            << parameter_text(*module.file, local) << '\n';

        for (uint32_t use : local.pointer ? local.uses : std::vector<uint32_t>{}) {
            uses.emplace_back(use, local.name);
        }
    }

    for (const Local &result : moved.results) {
        out << "result\t" << result.name << '\t' << parameter_text(*module.file, result) << '\t'
            << parameter_text(*module.file, result, true) << '\n';
    }

    for (const std::string &name : moved.passed) {
        out << "passed\t" << name << '\n';
    }

    std::sort(uses.begin(), uses.end());

    for (auto [at, name] : uses) {
        out << "use\t" << at << '\t' << name << '\n';
    }
}

/** Read `request[from, to)` as an offset; false when it is not a decimal number that fits. */
bool read_offset(const std::string &request, size_t from, size_t to, uint32_t &offset) {
    auto [stop, error] = std::from_chars(request.data() + from, request.data() + to, offset);

    return error == std::errc() && stop == request.data() + to;
}

/** Whether `type`, as written, is the same type outside its function and impl; no for an array, as one decays. */
bool means_same_outside(const Type *type) {
    const NamePath &name = type->name;

    if (type->kind > TypeKind::Tag) {  // `auto` and `typeof` mean nothing there
        return (type->kind == TypeKind::Pointer || type->kind == TypeKind::Function) &&
               means_same_outside(type->base) && std::ranges::all_of(type->params, means_same_outside, &Param::type);
    }

    return name.local == LocalRef{} && (name.segments.empty() || name.segments.front().name != "Self") &&
           std::ranges::all_of(name.type_args, means_same_outside);
}

} // namespace

std::optional<std::string> declared_around(const SourceFile &file, const LocalRef &ref) {
    const Decl *decl = ref.decl;
    const Type *type = decl != nullptr ? decl->type : ref.param != nullptr ? ref.param->type : nullptr;
    const Loc *first = decl != nullptr ? &decl->group->loc : type != nullptr ? &ref.param->loc : nullptr;
    const Type *own = type != nullptr && type->kind == TypeKind::Function ? type->base : type;

    // The type that a function returning a function pointer returns goes on after its parameters.
    if (own == nullptr || first->file == nullptr || !means_same_outside(own) ||
        (own != type && is_derived(under_pointers(own)->kind))) {
        return std::nullopt;
    }

    const Ident &name = decl != nullptr ? decl->name : ref.param->name;

    return parameter_text(file, {ref, name.name, first->offset, name.loc.offset, {}, {}, {}, {}}, true);
}

std::string returned_text(const SourceFile &file, const Decl &function) {
    Local local{{.decl = const_cast<Decl *>(&function)}, function.name.name, function.group->loc.offset,
                function.name.loc.offset, {}, {}, {}, {}};
    std::string text = parameter_text(file, local, true, true);

    return text.substr(0, text.find_last_not_of(" \t") + 1);
}

bool write_extract(const Program &program, const std::string &request, std::ostream &out) {
    size_t kind_end = request.find(':');
    size_t begin_end = kind_end == std::string::npos ? kind_end : request.find(':', kind_end + 1);
    size_t end_end = begin_end == std::string::npos ? begin_end : request.find(':', begin_end + 1);
    uint32_t begin = 0;
    uint32_t end = 0;
    std::string kind = request.substr(0, kind_end);

    if (end_end == std::string::npos || (kind != "variable" && kind != "function") ||
        !read_offset(request, kind_end + 1, begin_end, begin) || !read_offset(request, begin_end + 1, end_end, end)) {
        error_general("'--extract' needs '<variable or function>:<begin>:<end>:<file>'");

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
    } else if (kind == "variable") {
        write_variable(**loaded, begin, end, out);
    } else {
        write_function(**loaded, program.module_dirs.front(), begin, end, out);
    }

    return true;
}

} // namespace cove
