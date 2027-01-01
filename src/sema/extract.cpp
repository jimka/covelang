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
#include <ranges>
#include <regex>
#include <set>
#include <span>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "sema/index.h"
#include "support/diag.h"

// The extract query (docs/build/editor-index.md, The extract query).

namespace cove {

namespace {

/** The offset of no token. */
constexpr uint32_t NONE = UINT32_MAX;

/**
 * How an operand is evaluated relative to its expression, from the least to the most restrictive: as part of it, later
 * or not at all, as a C macro's argument, which the macro may evaluate any number of times, or not at all.
 */
enum class Edge : uint8_t { Plain, Later, Macro, Unevaluated };

/**
 * Where find_selected found the selection: the node, the most restrictive edge on the way, and whether it is used in
 * place (used_in_place).
 */
struct Found {
    const Expr *expr = nullptr;
    Edge edge = Edge::Plain;
    bool in_place = false;
};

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
    bool macro = called_macro(*e) != nullptr;
    std::vector<std::pair<const Expr *, Edge>> operands;

    for_children(*e, [&](const Expr *child) {
        bool later = (left_later && child == e->lhs) || (right_later && child == e->rhs);
        operands.emplace_back(child, unevaluated                   ? Edge::Unevaluated
                                     : macro && child != e->lhs ? Edge::Macro
                                     : later                       ? Edge::Later
                                                                   : Edge::Plain);
    });

    return operands;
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

/** Find the written expression under `e`, outermost first, from `begin` to `end`, keeping the first found. */
void find_selected(const Expr *e, uint32_t begin, uint32_t end, Edge edge, bool in_place, Found &found) {
    if (found.expr != nullptr || (!e->made && (begin < e->begin || e->end < end))) {
        return;
    }

    // A type, as an argument of a macro or builtin, is no expression.
    if (begin == e->begin && end == e->end && !e->made && e->kind != ExprKind::TypeArg) {
        found = {e, edge, in_place};

        return;
    }

    for (auto [operand, to] : operands(e)) {
        find_selected(operand, begin, end, std::max(edge, to), used_in_place(e, operand, in_place), found);
    }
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

    if (stmt->decl != nullptr && stmt->decl->decl != nullptr) {
        for_initializer(stmt->decl->decl->init, f);
    }
}

} // namespace

std::pair<Decl *, const ImplDecl *> enclosing_function(const Module &module, uint32_t begin, uint32_t end) {
    for (DeclGroup *group : module.ast.items) {
        const ImplDecl *impl = group->kind == GroupKind::Impl ? group->impl : nullptr;
        std::vector<DeclGroup *> items = impl != nullptr ? impl->items : std::vector<DeclGroup *>{group};

        for (const DeclGroup *item : items) {
            const Stmt *body = item->decl != nullptr ? item->decl->body : nullptr;

            if (body != nullptr && body->loc.offset < begin && end <= body->end_loc.offset) {
                return {item->decl, impl};
            }
        }
    }

    return {};
}

namespace {

/** The first name under `e` that names a variable `group` declares, as `n` in `int n = f(n);`; else empty. */
std::string_view own_declared_name(const Expr *e, const DeclGroup &group) {
    const Decl *named = e->kind == ExprKind::Name ? e->name.to.decl() : nullptr;

    if (named != nullptr && named == group.decl) {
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

/** The blanks that the line of byte `at` of `text` starts with. */
std::string indentation(std::string_view text, uint32_t at) {
    size_t line = at == 0 ? 0 : text.rfind('\n', at - 1) + 1;  // npos + 1 is 0

    return std::string(text.substr(line, text.find_first_not_of(" \t", line) - line));
}

/** `base`, else `base2`, `base3`…: the first that is no word of `text`, so that nothing there names it. */
std::string fresh_name(std::string_view text, const std::string &base) {
    auto part = [&text](size_t at) { return at < text.size() && is_ident_char(text[at]); };
    auto holds = [&](const std::string &name) {
        size_t at = text.find(name);

        while (at != std::string_view::npos && ((at > 0 && part(at - 1)) || part(at + name.size()))) {
            at = text.find(name, at + 1);
        }

        return at != std::string_view::npos;
    };
    std::string name = base;

    for (int n = 2; holds(name); n++) {
        name = base + std::to_string(n);
    }

    return name;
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
             {e->rare->str_literal != nullptr,
              "This string literal becomes a Str only where it is written (spec 7.7)."},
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

/**
 * Answer a `variable` request: the declaration before the selection's statement and the name in its place, or why it
 * cannot be made.
 */
void write_variable(const Module &module, uint32_t begin, uint32_t end, std::ostream &out) {
    const Decl *function = enclosing_function(module, begin, end).first;

    if (function == nullptr) {
        refuse(out, "Select code inside a function body that parses.");

        return;
    }

    Found found;
    const Stmt *holder = nullptr;
    std::vector<const Stmt *> path;
    std::vector<const Stmt *> held;  // the statements around `holder`

    walk(function->body, path, [&](const Stmt *stmt, const std::vector<const Stmt *> &around) {
        for_roots(stmt, [&](const Expr *root) {
            if (found.expr == nullptr && begin < end) {  // an empty argument has an empty extent
                find_selected(root, begin, end, Edge::Plain, stmt->destructures, found);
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

        return;
    }

    const std::string &text = module.file->text;
    uint32_t at = before->loc.offset;
    std::string name = fresh_name(text, "value");
    // C's `auto` takes no bit-field; `+` gives its value the type it has in an expression (C23 6.3.1.1).
    bool bits = is_bit_field(found.expr);
    bool truth = bits && describe_type(found.expr->sem->unqualified) == "bool";
    std::string declaration =
        (truth ? "bool " : "auto ") + name + (bits && !truth ? " = +" : " = ") + text.substr(begin, end - begin) + ";\n" + indentation(text, at);

    // One edit, as the declaration goes where the selection starts when that is the statement's start.
    out << "fix\t"
        << fix_fields("Extract variable",
                      {{.at = before->loc, .length = end - at,
                        .text = declaration + text.substr(at, begin - at) + name}})
        << "\nrename\t" << begin + declaration.size() << '\n';
}

/** The storage-class keywords that a parameter's declaration leaves out; for `constexpr` it has `const`. */
constexpr std::array<std::string_view, 5> STORAGE_WORDS = {"static", "extern", "auto", "thread_local", "inline"};

/** The qualifiers that a variable's return type leaves out where they are the variable's own. */
constexpr std::array<std::string_view, 4> QUALIFIER_WORDS = {"const", "volatile", "restrict", "atomic"};

/** The storage classes that give an object a lifetime other than its block's. */
constexpr uint8_t LASTING_STORAGE = STORAGE_STATIC | STORAGE_EXTERN | STORAGE_THREAD_LOCAL;

/** A name of the enclosing function: declared outside the selection, a parameter; in it and used after it, a result. */
struct Local {
    Binding ref;  // its `decl` or `param`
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

/** Why a selection that is no whole statements cannot become a function. */
constexpr const char *PARTIAL_STATEMENTS = "Select whole statements of one block.";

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
        const CName *macro = e.kind == ExprKind::Name ? e.name.to.c_name() : nullptr;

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
    bool own_atomic = false;  // … an `atomic` left out
    int wrapped = -1;        // the depth of the `(` of an own `atomic(…)` left out, until its `)`
    std::string_view attribute = returned ? "[[" : "[[inline]]";  // the start of an attribute left out
    const Type *type = local.ref.written_type();
    bool function = type != nullptr && type->kind == TypeKind::Function;
    const Type *own = function ? type->base : type;
    bool pointee = returned && own != nullptr && own->kind == TypeKind::Pointer;  // the first qualifiers' owner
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
        bool opens_own = own_atomic && token.is("(");
        bool closes_own = closing && wrapped >= 0 && depth == wrapped + 1;
        wrapped = opens_own ? depth : closes_own ? -1 : wrapped;
        dropped |= opens_own || closes_own;
        own_atomic = dropped && token.is("atomic");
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

            if (function) {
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
    const Decl *decl = local.ref.decl();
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
        const Binding &ref = e.name.to;
        const Decl *decl = ref.decl();
        uint8_t storage = decl != nullptr ? decl->group->storage : 0;
        bool after = end <= e.loc.offset && e.loc.offset < moved.function->body->end_loc.offset;
        const Ident *declared = decl != nullptr               ? &decl->name
                                : ref.enumerator() != nullptr ? &ref.enumerator()->name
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

        if (ref.enumerator() != nullptr || (ref.c_name() != nullptr && ref.c_name()->file == module.file->path)) {
            return "The selection names '" + e.name.spelling() + "', " +
                   (ref.enumerator() != nullptr ? "an enum constant declared in the function."
                                                : "declared by a macro.");
        }

        if (ref.param() == nullptr && (decl == nullptr || (storage & STORAGE_TYPEDEF) != 0 || decl->is_function())) {
            continue;
        }

        const Ident &name = decl != nullptr ? decl->name : ref.param()->name;

        if (decl != nullptr && decl->type->kind == TypeKind::Array && decl->type->array_size == nullptr) {
            return "'" + name.name + "' is an array sized by its initializer; write its size first.";
        }

        if (decl == nullptr && ref.param()->loc.file == nullptr) {
            return "'" + name.name + "' cannot be passed to another function.";
        }

        auto local = std::find_if(locals.begin(), locals.end(), same);

        if (local == locals.end()) {
            uint32_t first = decl != nullptr ? decl->group->loc.offset : ref.param()->loc.offset;
            bool array = decl != nullptr && decl->type->kind == TypeKind::Array;
            bool adjusted = decl == nullptr && ref.param()->type->kind == TypeKind::Array;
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

/**
 * The row of the type whose `s[i]` or `s[a:b]`, or whose value passed for a slice parameter (spec 7.14), Cove made the
 * call `e` of, with its address; null for another `e`, and for a type without a row, whose `s[a:b]` Cove makes too.
 */
const StdSubscripts *made_subscript(const Expr *e) {
    bool made = e->kind == ExprKind::Call && e->receiver == ReceiverKind::Address && e->lhs->made;

    return made ? std_subscripts(e->lhs->lhs->sem) : nullptr;
}

/**
 * The object `e` is or is a part of: what its members, an array's elements by `*` or `->` too, the elements of a type of
 * std that may hold them itself, and `(…)` start with.
 */
const Expr *whole_object(const Expr *e) {
    auto array = [](const Expr *of) { return of->sem != nullptr && of->sem->kind == SemKind::Array; };
    auto inside = [](const Expr *of) { return made_subscript(of) != nullptr && made_subscript(of)->inside; };

    while (e->kind == ExprKind::Paren || (e->kind == ExprKind::Unary && e->op == "*" && array(e->lhs)) ||
           (e->kind == ExprKind::Member && (e->op == "." ? e->auto_derefs == 0 : array(e->lhs))) ||
           (e->kind == ExprKind::Index &&
            (e->lhs->sem == nullptr || e->lhs->sem->kind != SemKind::Pointer || inside(e->lhs)))) {
        e = inside(e->lhs) ? e->lhs->lhs->lhs : e->lhs;  // `few.at_mut(i)[0]`, which `few[i]` is made into, is in `few`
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
    const SemType *before = e->rare->converted_from;  // an array's, made a slice
    const SemType *type = before != nullptr ? before : e->sem;
    bool array = type != nullptr && type->kind == SemKind::Array;
    bool call = e->kind == ExprKind::Call;
    const Expr *receiver = call && e->receiver != ReceiverKind::None ? e->lhs->lhs : e->lhs;
    bool part = e->kind == ExprKind::Member || e->kind == ExprKind::Assign || e->kind == ExprKind::Unary ||
                (e->kind == ExprKind::Index && e->op != ":");
    std::vector<std::pair<const Expr *, Edge>> parts = operands(e);
    size_t macro_args = call && parts.back().second == Edge::Macro ? e->args.size() : 0;

    if (array && (!in_place || before != nullptr)) {
        f(whole_object(e), passed);
    }

    if (e->kind == ExprKind::Unary && e->op == "&") {
        f(whole_object(e->lhs), passed);
    }

    // The call made of `s[i]` or `s[a:b]` keeps nothing. A part may point into the object, as one of an array does; an
    // element does so only where its own address is taken.
    if (const StdSubscripts *own = made_subscript(e)) {
        if (own->inside && (type == nullptr || type->kind != SemKind::Pointer)) {
            f(whole_object(receiver), passed);
        }
    } else if (e->receiver == ReceiverKind::Address) {
        f(whole_object(receiver), true);
    }

    if (e->rhs_receiver == ReceiverKind::Address) {
        f(whole_object(e->rhs), true);
    }

    for (size_t i = 0; i < macro_args; i++) {
        const MacroAnswer *answer = e->rare->macro_answer;
        std::string_view accesses = answer != nullptr ? answer->accesses : std::string_view();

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
    bool carried = std::ranges::any_of(moved.results, holds_address, [](const Local &l) { return l.ref.decl()->sem; });
    std::string refusal;
    std::vector<const Stmt *> path;
    const Stmt *walked = nullptr;
    auto check = [&](const Expr *object, bool passed) {
        const Binding ref = object->kind == ExprKind::Name ? object->name.to : Binding{};
        const DeclGroup *group = ref.decl() != nullptr ? ref.decl()->group : nullptr;
        const Stmt *holder = declaring(moved.statements, group);
        bool own = group != nullptr && holder != nullptr && (group->storage & LASTING_STORAGE) == 0 &&
                   !ref.decl()->is_function();
        bool result = own && std::ranges::find(moved.results, ref, &Local::ref) != moved.results.end();

        if (!result && !(carried && (own || (object->kind == ExprKind::CompoundLiteral && path.empty())))) {
            return;
        }

        std::string name = own ? "'" + ref.decl()->name.name + "'" : "a compound literal";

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
               (group->decl != nullptr && (group->storage & STORAGE_TYPEDEF) == 0 && group->defined_tag() == nullptr &&
                !group->decl->is_function());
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
                          : moved.statements.empty() ? PARTIAL_STATEMENTS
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
        Binding ref = named->kind == ExprKind::Name ? named->name.to : Binding{};

        for (Local &local : moved.locals) {
            local.pointer = local.pointer || (ref != Binding{} && local.ref == ref);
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
        auto same = [&path](const Local &local) { return local.ref == path.to && !local.pointer; };
        bool usable = !path.to.is_local() || std::ranges::any_of(passed, same);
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
        const Expr *held = type->kind == TypeKind::Array ? type->array_size : type->rare->typeof_expr;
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

        name = name.empty() ? in(type->rare->typeof_type, sem) : name;

        return name.empty() ? in(type->base, base) : name;
    }
};

/**
 * Why the type of a parameter or result cannot be written in the new function's declaration: it names what the
 * enclosing function declares; empty when each can. A result's type stands before the parameters.
 */
std::string own_name_refusal(Moved &moved) {
    auto refusal = [](Local &local, std::span<const Local> passed) {
        const auto [decl, param] = std::pair(local.ref.decl(), local.ref.param());
        const SemType *sem = decl != nullptr ? decl->sem : param != nullptr ? param->sem : nullptr;
        std::string_view name = OwnNames{passed, local.lengths}.in(local.ref.written_type(), sem);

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

/** Whether only blanks and whole comments stand in bytes `from` to `to` of the module's file. */
bool only_comments(const Module &module, uint32_t from, uint32_t to) {
    auto between = [from, to](const Token &token) { return from <= token.loc.offset && token.loc.offset < to; };
    Loc at = loc_at(*module.file, from);
    std::pair place(at.line(), at.col());
    auto cut = [&place](const Comment &comment) {
        const TextRange &range = comment.range;

        return std::pair(range.line, range.col) < place && place < std::pair(range.end_line, range.end_col);
    };

    return std::ranges::none_of(module.tokens, between) && std::ranges::none_of(module.skipped_tokens, between) &&
           std::ranges::none_of(module.comments, cut);
}

/**
 * `code` at the indentation `indent`: its first line gets `indent`, every other one that is not blank loses the
 * indentation common to them, and to `before` when that is blank, and gets `indent`; a blank line becomes empty.
 *
 * @param before - the text before `code` on its first line.
 */
std::string reindent(const std::string &code, std::string_view before, const std::string &indent) {
    std::vector<std::string> lines;

    for (auto line : std::views::split(code, '\n')) {
        lines.emplace_back(line.begin(), line.end());
    }

    size_t common = before.find_first_not_of(" \t") == std::string_view::npos ? before.size() : std::string::npos;

    for (size_t i = 1; i < lines.size(); i++) {
        common = std::min(common, lines[i].find_first_not_of(" \t"));  // npos for a blank line
    }

    std::string text = indent + lines[0];

    for (size_t i = 1; i < lines.size(); i++) {
        bool blank = lines[i].find_first_not_of(" \t") == std::string::npos;
        text += '\n' + (blank ? "" : indent + lines[i].substr(common));
    }

    return text;
}

/** The statements' text from byte `from` to `end`, `(*name)` for each use of a parameter that goes by pointer. */
std::string moved_text(const std::string &text, const Moved &moved, uint32_t from, uint32_t end) {
    std::map<uint32_t, std::string_view> uses;  // by offset

    for (const Local &local : moved.locals) {
        for (uint32_t use : local.pointer ? local.uses : std::vector<uint32_t>{}) {
            uses.emplace(use, local.name);
        }
    }

    std::string code;

    for (auto [at, name] : uses) {
        code += text.substr(from, at - from) + "(*" + std::string(name) + ")";
        from = at + static_cast<uint32_t>(name.size());
    }

    return code + text.substr(from, end - from);
}

/**
 * Answer a `function` request: the call in place of the statements, with the results' declarations, and the `static`
 * function after the enclosing one that holds them; or why they cannot become a function.
 *
 * @param root - the source root, whose C headers' macros are the project's.
 * @param step - one step of indentation.
 */
void write_function(const Module &module, const std::string &root, uint32_t begin, uint32_t end,
                    const std::string &step, std::ostream &out) {
    Moved moved;
    std::string refusal = function_refusal(module, root, begin, end, moved);

    if (refusal.empty()) {
        mark_pointers(module, moved.statements.front()->loc.offset, end, moved);
        refusal = own_name_refusal(moved);
    }

    if (refusal.empty() &&
        (!only_comments(module, begin, moved.selected) || !only_comments(module, end, moved.next))) {
        refusal = PARTIAL_STATEMENTS;
    }

    if (!refusal.empty()) {
        refuse(out, refusal);

        return;
    }

    const SourceFile &file = *module.file;
    const std::string &text = file.text;
    uint32_t first = moved.statements.front()->loc.offset;
    uint32_t from = first == moved.selected ? begin : first;  // the comments before the first statement move with it
    std::string name = fresh_name(text, "helper");
    std::vector<std::string> params;
    std::vector<std::string> args;
    std::vector<std::string> targets;  // the results' declarations at the call
    std::vector<std::string> types;
    std::vector<std::string> values;

    for (const Local &local : moved.locals) {
        params.push_back(parameter_text(file, local));
        args.push_back((local.pointer ? "&" : "") + std::string(local.name));
    }

    for (const Local &result : moved.results) {
        targets.push_back(parameter_text(file, result));
        types.push_back(parameter_text(file, result, true));
        values.emplace_back(result.name);
    }

    // The name goes where the tab of a single result's type is, which a function pointer's type stands around.
    std::string head = types.empty() ? "void \t" : types.size() == 1 ? types[0] : "";

    if (types.size() > 1) {
        for (std::string &type : types) {
            type.erase(type.find('\t'), 1);
            type.erase(type.find_last_not_of(' ') + 1);
        }

        head = "(" + join_path(types, ", ") + ") \t";
    }

    std::string outer = indentation(text, moved.function->group->loc.offset);
    std::string_view line = std::string_view(text).substr(0, from);
    std::string body = reindent(moved_text(text, moved, from, end), line.substr(line.rfind('\n') + 1), outer + step);
    std::string returned = values.empty() ? "" : "\n" + outer + step + "return " + join_path(values, ", ") + ";";
    std::string target = targets.empty() ? "" : join_path(targets, ", ") + " = ";
    head.replace(head.find('\t'), 1, name + "(" + join_path(params, ", ") + ")");
    auto after = static_cast<uint32_t>(std::min(text.find('\n', moved.function->body->end_loc.offset), text.size()));

    out << "fix\t"
        << fix_fields("Extract function",
                      {{.at = loc_at(file, from), .length = end - from,
                        .text = target + name + "(" + join_path(args, ", ") + ");"},
                       {.at = loc_at(file, after),
                        .text = "\n\n" + outer + "static " + head + " {\n" + body + returned + "\n" + outer + "}"}})
        << "\nrename\t" << from + target.size() << '\n';

    if (!moved.passed.empty()) {
        out << "message\tThe new function returns copies. If a call in it keeps the address of "
            << join_path(moved.passed, ", ") << ", that address is invalid once the function returns.\n";
    }
}

/**
 * What evaluating an expression depends on and does: `FIXED`, the same value and no effect wherever it stands; `READS`,
 * memory that something else may change; `ACTS`, an effect. Two evaluations may change places when these add up to at
 * most ACTS: a read passes a read, an effect passes only what is fixed.
 */
constexpr int FIXED = 0;
constexpr int READS = 1;
constexpr int ACTS = 2;
constexpr int LABELED = 3;  // a label, from which a goto may run what follows without what comes before

/**
 * The variables and parameters a function changes after their declaration, by declaration, each with how, as a refusal
 * says it: "is assigned again on line 12". Left out, so that they count as fixed, are the locals that only stores to
 * their own names change, unless the inlined variable or its initializer names one that is stored to while it lives.
 */
using Changed = std::map<const void *, std::string>;

/** The declaration of the variable or parameter `ref` names; null for anything else. */
const void *declaration_of(const Binding &ref) {
    return ref.decl() != nullptr ? static_cast<const void *>(ref.decl()) : ref.param();
}

/** How the expression around one uses it: its value, only its place, as `&` does, or a part of the object it names. */
enum class Access : uint8_t { Value, Place, Part };

/** What evaluating the name `e`, whose type is `type`, depends on, FIXED or READS; `place` for its address alone. */
int name_evaluation(const Expr &e, const SemType *type, const Changed &changed, bool place) {
    const Binding &ref = e.name.to;
    const CName *c = ref.c_name();
    const Symbol *sym = ref.sym();
    bool macro = c != nullptr && c->kind == CKind::Macro;
    // Other functions change it.
    bool shared = ref.decl() != nullptr && (ref.decl()->group->storage & STORAGE_EXTERN) != 0;
    bool unchanged = declaration_of(ref) != nullptr && !shared && !changed.contains(declaration_of(ref));
    bool constant = ref.enumerator() != nullptr || (sym != nullptr && sym->kind != SymbolKind::Variable) ||
                    (c != nullptr && (macro ? c->constant.has_value() : c->kind != CKind::Variable)) ||
                    (type != nullptr && (type->quals & QUAL_CONST) != 0);

    return constant || unchanged || (place && !macro) ? FIXED : READS;
}

/** What evaluating `e` depends on and does: FIXED, READS or ACTS. */
int evaluation(const Expr *e, const Changed &changed, Access access = Access::Value) {
    const SemType *type = e->rare->converted_from != nullptr ? e->rare->converted_from : e->sem;
    // An array's or function's value is its address.
    bool place = access == Access::Place || (access == Access::Value && type != nullptr &&
                                             (type->kind == SemKind::Array || type->kind == SemKind::Function));
    bool pointer = e->kind == ExprKind::Member  ? e->op != "." || e->auto_derefs > 0
                   : e->kind == ExprKind::Index ? is_unknown(e->lhs->sem) || e->lhs->sem->kind == SemKind::Pointer
                                                : e->kind == ExprKind::Unary && e->op == "*";
    bool part = (e->kind == ExprKind::Member || e->kind == ExprKind::Index) && !pointer;
    const Expr *written = written_operand(*e);
    const void *stored = written != nullptr ? declaration_of(whole_object(written)->name.to) : nullptr;

    if ((e->kind >= ExprKind::SizeofExpr && e->kind <= ExprKind::AlignofType) || e->kind == ExprKind::StringLiteral) {
        return FIXED;
    }

    // Every call acts, a macro's too, whatever it calls.
    if (e->kind == ExprKind::Call || own_effect(*e, place) != Effect::None ||
        (written != nullptr && (stored == nullptr || changed.contains(stored))) ||
        (!place && type != nullptr && (type->quals & QUAL_ATOMIC) != 0)) {
        return ACTS;
    }

    if (e->kind == ExprKind::Name) {
        return name_evaluation(*e, type, changed, place);
    }

    Access object = part                                         ? (place ? Access::Place : Access::Part)
                    : e->kind == ExprKind::Paren                 ? access
                    : e->kind == ExprKind::Unary && e->op == "&" ? Access::Place
                                                                 : Access::Value;
    int most = pointer && !place ? READS : FIXED;

    for (auto [operand, edge] : operands(e)) {
        most = std::max(most, evaluation(operand, changed, operand == e->lhs ? object : Access::Value));
    }

    return most;
}

/** The most that evaluating the expressions of `stmt` does; a jump past what follows is READS, a label LABELED. */
int evaluation(const Stmt *stmt, const Changed &changed) {
    int most = FIXED;
    std::vector<const Stmt *> path;

    walk(stmt, path, [&](const Stmt *s, const std::vector<const Stmt *> &) {
        bool jump = s->kind >= StmtKind::Break && s->kind <= StmtKind::Return;
        most = std::max(most, s->kind == StmtKind::Label ? LABELED : jump ? READS : FIXED);
        for_roots(s, [&](const Expr *root) { most = std::max(most, evaluation(root, changed)); });
    });

    return most;
}

/** Call f with `e` and each expression in it. */
template <typename F> void for_parts(const Expr *e, F &&f) {
    f(e);

    for (auto [operand, edge] : operands(e)) {
        for_parts(operand, f);
    }
}

} // namespace

void for_changes(const Decl &function, const std::function<void(const BodyChange &)> &f) {
    std::vector<const Stmt *> path;
    auto add = [&f](const Expr *part, const char *how, char access) {
        f({whole_object(part)->name.to, whole_object(part), how, access});
    };

    walk(function.body, path, [&](const Stmt *stmt, const std::vector<const Stmt *> &) {
        for_roots(stmt, [&](const Expr *root) {
            for_parts(root, [&](const Expr *e) {
                const MacroAnswer *answer = e->rare->macro_answer;

                if (written_operand(*e) != nullptr) {
                    add(written_operand(*e), "is assigned again", 's');
                }

                for (const auto &[name, ref] : e->name.rare->expansion_locals) {
                    // C looks nothing up in tokens.
                    f({ref, e, "is named by a macro", e->kind == ExprKind::MacroTokens ? 'r' : 'w'});
                }

                for (size_t i = 0; called_macro(*e) != nullptr && i < e->args.size(); i++) {
                    bool told = answer != nullptr && i < answer->accesses.size();
                    add(e->args[i], "is an argument of a C macro", told ? answer->accesses[i] : '?');
                }
            });
            for_addresses(root, false, false,
                          [&](const Expr *e, bool) { add(e, "has its address taken, as by a method call,", 'w'); });
        });

        for (const Expr *target : stmt->destructures ? comma_operands(stmt->expr) : std::vector<Expr *>{}) {
            add(target, "is assigned again", 's');
        }
    });
}

namespace {

/** A use of the variable to inline, and what is evaluated between its declaration and the use. */
struct Use {
    const Expr *name;
    const Stmt *holder;                  // the statement one of whose own expressions it is in
    std::vector<const Expr *> around{};  // the expressions around it, innermost first
    int between = FIXED;                 // the most of what may be evaluated after the declaration and before it
    bool once = true;                    // evaluated exactly once whenever the declaration is
    bool macro = false;                  // in an argument of a C macro
    bool inlined = false;                // in a statement marked `[[inline]]`
};

/** The variable to inline, with what inline_refusal finds out about it, one after another. */
struct Inlined {
    const Decl *function;
    const Decl *decl;
    const Stmt *statement = nullptr;  // that declares it
    const Stmt *block = nullptr;      // around `statement`
    Changed changed{};
    std::vector<Use> uses{};          // in the order of the text
    int needs = FIXED;                // the evaluation of the initializer
    std::string cast{};               // `(T)` when the initializer has another type
};

/** What the function changes (Changed), for the variable whose `decl`, `statement` and `block` are in `inlined`. */
Changed changed_in(const Inlined &inlined) {
    Changed changed;
    std::unordered_set<const void *> named = {inlined.decl};
    auto add = [&](const BodyChange &made) {
        const Binding &ref = made.of;
        bool automatic = ref.decl() == nullptr || (ref.decl()->group->storage & LASTING_STORAGE) == 0;
        bool meets = named.contains(declaration_of(ref)) && inlined.statement->loc.offset <= made.at->loc.offset &&
                     made.at->loc.offset < inlined.block->end_loc.offset;
        // `q[0]` counts as a part of `q` where Cove does not know the type of `q`, which may be a pointer's.
        if (made.access != 's' || !automatic || is_unknown(made.at->sem) || meets) {
            changed.try_emplace(declaration_of(ref), made.how + (" on line " + std::to_string(made.at->loc.line())));
        }
    };
    auto collect = [&named](const Expr *e) { named.insert(declaration_of(e->name.to)); };
    for_initializer(inlined.decl->init, [&collect](const Expr *init) { for_parts(init, collect); });

    for_changes(*inlined.function, add);

    return changed;
}

/** Find `use` under `e`: what is around it, and what `e` may evaluate before it, an unordered operand included. */
bool find_use(const Expr *e, Use &use, const Changed &changed) {
    std::vector<std::pair<const Expr *, Edge>> all = operands(e);
    auto found = std::ranges::find_if(all, [&](const auto &operand) { return find_use(operand.first, use, changed); });

    if (e == use.name || found == all.end()) {
        return e == use.name;
    }

    use.around.push_back(e);
    use.once = use.once && (found->second == Edge::Plain || e->kind == ExprKind::Comma);
    use.macro = use.macro || found->second == Edge::Macro;

    for (const auto &[other, edge] : all) {
        // What runs later runs after it or not with it, but for a returned list's values, which a comma joins.
        if (other != found->first && (edge != Edge::Later || e->kind == ExprKind::Comma)) {
            bool stored = e->kind == ExprKind::Assign && e->op == "=" && other == e->lhs;
            use.between = std::max(use.between, evaluation(other, changed, stored ? Access::Place : Access::Value));
        }
    }

    return true;
}

/** Add to `use`, in the expression `root` of its statement, what the statements since the declaration evaluate. */
void follow_use(Use &use, const Expr *root, std::vector<const Stmt *> path, const Inlined &inlined) {
    path.push_back(use.holder);
    auto pass = [&use](int evaluated) { use.between = std::max(use.between, evaluated); };

    for (auto at = std::ranges::find(path, inlined.block); at != path.end(); ++at) {
        const Stmt *stmt = *at;
        const Stmt *next = at + 1 != path.end() ? *(at + 1) : nullptr;
        bool head = next != nullptr && next == stmt->init;
        bool repeats = !head && stmt->kind >= StmtKind::While && stmt->kind <= StmtKind::For;
        bool outermost = stmt == inlined.block;
        use.inlined = use.inlined || (!outermost && find_attribute(stmt->attrs, "inline") != nullptr);
        use.once = use.once && !repeats && (next == nullptr || stmt->kind == StmtKind::Compound);

        if (stmt->kind == StmtKind::Label || stmt->kind == StmtKind::Defer) {
            pass(stmt->kind == StmtKind::Label ? LABELED : ACTS);
        } else if (repeats) {
            pass(evaluation(stmt, inlined.changed));
        } else if (stmt->kind == StmtKind::Compound) {
            auto item = outermost ? std::ranges::find(stmt->items, inlined.statement) + 1 : stmt->items.begin();

            for (; *item != next; ++item) {  // a deferred statement runs only once the block is left
                pass((*item)->kind == StmtKind::Defer ? FIXED : evaluation(*item, inlined.changed));
            }
        } else if (!head) {  // a declaration has an expression per item of its brace list
            for_roots(stmt, [&](const Expr *own) { pass(own != root ? evaluation(own, inlined.changed) : FIXED); });
        }
    }
}

/** Collect the uses of the variable in the statements of its function, but for its own declaration. */
void collect_uses(Inlined &inlined) {
    std::vector<const Stmt *> path;

    walk(inlined.function->body, path, [&](const Stmt *stmt, const std::vector<const Stmt *> &around) {
        for_roots(stmt, [&](const Expr *root) {
            for_parts(root, [&](const Expr *e) {
                if (e->name.to.decl() == inlined.decl && stmt != inlined.statement) {
                    Use &use = inlined.uses.emplace_back(Use{.name = e, .holder = stmt});
                    find_use(root, use, inlined.changed);
                    follow_use(use, root, around, inlined);
                }
            });
        });
    });

    std::ranges::sort(inlined.uses, {}, [](const Use &use) { return use.name->loc.offset; });
}

/** `e` without the parentheses, casts and signs around it, and what a comma drops. */
const Expr *bare(const Expr *e) {
    while (e->kind == ExprKind::Paren || e->kind == ExprKind::Cast || e->kind == ExprKind::Comma ||
           (e->kind == ExprKind::Unary && (e->op == "-" || e->op == "+"))) {
        e = e->kind == ExprKind::Comma ? e->rhs : e->lhs;
    }

    return e;
}

/** Whether a product may round otherwise at `use`: C may fuse it with a sum, and a matrix's depends on its place. */
bool may_round(const Decl &decl, const Use &use) {
    const Expr *product = bare(decl.init->expr);
    auto outer = std::ranges::find_if(use.around, [](const Expr *e) { return bare(e) == e; });
    std::string_view op = outer != use.around.end() ? std::string_view((*outer)->op) : "";
    bool adds = op == "+" || op == "-" || op == "+=" || op == "-=";
    auto matrix = [](const Expr *e) { return !is_unknown(e->sem) && e->sem->kind == SemKind::Matrix; };
    auto rounds = [](const SemType *type) {
        return is_unknown(type) || !is_integer(type->kind == SemKind::Vector ? type->base : type);
    };

    return product->kind == ExprKind::Binary && product->op == "*" && rounds(product->sem) && rounds(decl.sem) &&
           (adds || matrix(product->lhs) || matrix(product->rhs));
}

/** Whether `e`, or a literal or array that gives its value, is converted to a Str or a slice where it stands. */
bool converted_here(const Expr *e) {
    bool chooses = e->kind == ExprKind::Paren || e->kind == ExprKind::Conditional || e->kind == ExprKind::Coalesce;

    return e->rare->str_literal != nullptr || e->rare->converted_from != nullptr ||
           (chooses && (converted_here(e->lhs) || (e->rhs != nullptr && converted_here(e->rhs))));
}

/** The message of the first pair whose condition holds; empty when none does. */
std::string first_refusal(std::initializer_list<std::pair<bool, std::string>> refusals) {
    auto holds = std::ranges::find_if(refusals, [](const auto &refusal) { return refusal.first; });

    return holds != refusals.end() ? holds->second : "";
}

/** Why the variable's declaration cannot go, whatever its uses are; empty when it can. */
std::string declaration_refusal(const Inlined &inlined) {
    const Decl *decl = inlined.decl;
    const DeclGroup *group = decl->group;
    std::string name = "'" + decl->name.name + "' ";
    auto change = inlined.changed.find(decl);
    std::string how = change != inlined.changed.end() ? change->second : "";

    return first_refusal({
        {inlined.statement->decl != group, name + "is declared by a call that returns several values."},
        {inlined.block->kind != StmtKind::Compound, name + "is declared in the head of a statement or after a label."},
        {!decl->has_init, name + "has no initializer."},
        {decl->init != nullptr && decl->init->expr == nullptr, name + "is initialized with a brace list."},
        {(group->storage & LASTING_STORAGE) != 0, name + "is static, extern or thread_local."},
        {!inlined.statement->attrs.empty() || !group->attrs.empty() || !decl->attrs.empty() ||
             group->align_type != nullptr || group->align_expr != nullptr,
         name + "has an attribute or alignment."},
        {group->defined_tag() != nullptr, "The declaration of " + name + "defines its type."},
        {decl->sem != nullptr && (decl->sem->quals & (QUAL_VOLATILE | QUAL_ATOMIC)) != 0,
         name + "is volatile or atomic."},
        {!how.empty(), name + how + "."},
    });
}

/** Why the names the declaration holds, or the variable's own, would change their meaning or cannot all be seen. */
std::string name_refusal(const Module &module, const Inlined &inlined) {
    uint32_t start = inlined.statement->loc.offset;
    uint32_t from = inlined.decl->end_loc.offset;
    uint32_t last = inlined.uses.back().name->loc.offset;
    uint32_t end = inlined.block->end_loc.offset;
    std::string_view own = inlined.decl->name.name;
    std::regex own_word("\\b" + inlined.decl->name.name + "\\b");
    std::set<std::string> words;  // the names of the declaration, and those its macros reach
    std::string_view before;
    auto use = inlined.uses.begin();
    auto inside = [](uint32_t low, const Loc &loc, uint32_t high) { return low <= loc.offset && loc.offset < high; };

    for (const Expr &e : module.ast.all<Expr>()) {
        const CName *c = e.name.to.c_name();

        if (c != nullptr && c->kind == CKind::Macro && inside(inlined.function->body->loc.offset, e.loc, end) &&
            names_through(module, e.name.segments.back().name).contains(inlined.decl->name.name)) {
            return "The macro '" + e.name.segments.back().name + "' names '" + std::string(own) + "'.";
        }
    }

    for (const auto *tokens : {&module.tokens, &module.skipped_tokens}) {
        for (const Token &token : *tokens) {
            if (token.kind == TokenKind::Directive && inside(start, token.loc, end) &&
                (inlined.needs > FIXED || token.loc.offset < from ||
                 std::regex_search(std::string(token.text), own_word))) {
                return "Cove does not read the preprocessor line on line " + std::to_string(token.loc.line()) +
                       ", which may name '" + std::string(own) + "' or change what runs, here or in another build.";
            }
        }
    }

    for (const Token &token : module.tokens) {
        bool name = token.kind == TokenKind::Identifier && before != "." && before != "->" && before != "?." &&
                    before != "::";
        before = token.text;

        if (name && inside(start, token.loc, from)) {
            words.emplace(token.text);
        }

        if (name && token.text == own && inside(from, token.loc, end) &&
            (use == inlined.uses.end() || (use++)->name->loc.offset != token.loc.offset)) {
            return "'" + std::string(own) + "' on line " + std::to_string(token.loc.line()) +
                   " is no use that can be replaced.";
        }
    }

    close_names(module, words);

    for (const Token &token : module.skipped_tokens) {
        if (inside(start, token.loc, end) && words.contains(std::string(token.text))) {
            return "Line " + std::to_string(token.loc.line()) + ", which this build skips, names '" +
                   std::string(token.text) + "'.";
        }
    }

    if (words.contains("__LINE__") || words.contains("__COUNTER__")) {
        return "The initializer names '__LINE__' or '__COUNTER__', which differ by place.";
    }

    for (const TagDecl &tag : module.ast.all<TagDecl>()) {  // whose name and constants may hide one
        if (tag.has_body && inside(from, tag.loc, last)) {
            return "A type is defined between the declaration and a use.";
        }
    }

    for (const Decl &decl : module.ast.all<Decl>()) {
        if (inside(from, decl.name.loc, last) && words.contains(decl.name.name)) {
            return "'" + decl.name.name + "' is declared again between the declaration and a use.";
        }
    }

    return {};
}

/** Why the initializer cannot have the variable's type at a use; empty when it can, with the cast it needs. */
std::string type_refusal(const Module &module, Inlined &inlined) {
    const Decl *decl = inlined.decl;
    const Expr *init = decl->init->expr;
    bool bits = false;  // C computes with a bit-field in the type its width promotes to, which Cove does not record
    for_parts(init, [&bits](const Expr *e) { bits |= is_bit_field(e); });
    SemType value = *init->sem;
    value.quals = decl->sem->quals;  // the variable's own, which its value has not
    bool generic = is_float_param(decl->sem);
    bool number = !is_unknown(decl->sem) && (is_arithmetic(decl->sem) || decl->sem->kind == SemKind::Pointer || generic);
    // A literal is a `T` only where one is wanted (Checker::adopt_literal), an `int` or a `double` elsewhere.
    const Expr *plain = init->kind != ExprKind::Cast ? bare(init) : init;
    bool adopted = generic && (plain->kind == ExprKind::IntLiteral || plain->kind == ExprKind::FloatLiteral ||
                               plain->kind == ExprKind::Conditional || plain->kind == ExprKind::Coalesce);

    if (converted_here(init)) {
        return "The initializer becomes a Str or a slice only where it is written.";
    }

    // C may compute a type Cove does not know, as `_Float16`, with more precision until it is stored.
    if (!is_unknown(decl->sem) && same_c_type(decl->sem, &value) == Compatibility::Yes && !(bits && number) &&
        !adopted) {
        return {};
    }

    if (!number || innermost(decl->type)->kind == TypeKind::Inferred) {
        return "Cove cannot tell that the initializer has the type of '" + decl->name.name +
               "', and only a number or a pointer can be cast.";
    }

    Local local{const_cast<Decl *>(decl), decl->name.name, decl->group->loc.offset, decl->name.loc.offset,
                {}, {}, {}, {}};
    std::string type = parameter_text(*module.file, local, true);
    type.erase(type.find('\t'), 1);
    inlined.cast = "(" + type.substr(0, type.find_last_not_of(' ') + 1) + ")";

    return {};
}

/** Why the initializer cannot be evaluated at `use` instead of at the declaration; empty when it can. */
std::string use_refusal(const Inlined &inlined, const Use &use) {
    const Expr *init = inlined.decl->init->expr;
    std::string line = " on line " + std::to_string(use.name->loc.line());
    std::string acting = "The initializer calls a function or has another effect, and ";
    bool acts = inlined.needs == ACTS;
    bool literal = false;
    bool constant = std::ranges::any_of(use.around, [](const Expr *e) {
        return e->kind == ExprKind::Call && e->lhs->kind == ExprKind::Name &&
               e->lhs->name.segments.back().name == "__builtin_constant_p";
    });
    for_addresses(init, false, false,
                  [&literal](const Expr *object, bool) { literal |= object->kind == ExprKind::CompoundLiteral; });

    return first_refusal({
        {use.macro, "The use" + line + " is in an argument of a C macro, which may use its text or evaluate it "
                                       "any number of times."},
        {constant, "'__builtin_constant_p' may answer otherwise for the initializer" + line + "."},
        {literal, "The initializer creates an object, whose lifetime would change."},
        {acts && inlined.uses.size() > 1, acting + "'" + inlined.decl->name.name + "' is used " +
                                              std::to_string(inlined.uses.size()) + " times."},
        {acts && !use.once, acting + "the use" + line + " may run more than once or not at all."},
        {acts && use.inlined, "The use" + line + " is in a statement marked '[[inline]]'."},
        {use.between == LABELED, "A goto to the label before the use" + line + " may skip the declaration."},
        {acts && use.between > FIXED, acting + "what is evaluated before the use" + line + " may depend on it."},
        {inlined.needs + use.between > ACTS, "What the initializer reads may change before the use" + line + "."},
        {may_round(*inlined.decl, use), "The C compiler may round the product otherwise where it is used" + line + "."},
    });
}

/** Why nothing is inlined where the cursor is on no variable of a function. */
constexpr const char *NO_VARIABLE = "Put the cursor on the name of a local variable.";

/** Why the variable cannot be inlined; empty when it can, with its uses and the cast in `inlined`. */
std::string inline_refusal(const Module &module, Inlined &inlined) {
    const Decl *decl = inlined.decl;
    std::vector<const Stmt *> path;

    if (inlined.function == nullptr || decl == nullptr) {
        return NO_VARIABLE;
    }

    walk(inlined.function->body, path, [&](const Stmt *stmt, auto &around) {
        if (declaring({stmt}, decl->group) != nullptr) {
            inlined.statement = stmt;
            inlined.block = around.back();
        }
    });

    if (inlined.statement == nullptr || (decl->group->storage & STORAGE_TYPEDEF) != 0 || decl->is_function()) {
        return NO_VARIABLE;
    }

    inlined.changed = changed_in(inlined);

    if (std::string refusal = declaration_refusal(inlined); !refusal.empty()) {
        return refusal;
    }

    inlined.needs = evaluation(decl->init->expr, inlined.changed);
    collect_uses(inlined);
    auto named = std::ranges::count(module.ast.all<Expr>(), decl, [](const Expr &e) { return e.name.to.decl(); });

    if (named == 0 || std::ssize(inlined.uses) != named) {  // typeof(x), an array's length, or its own initializer
        return named == 0 ? "Nothing uses '" + decl->name.name + "'."
                          : "'" + decl->name.name + "' is used in a type, a static_assert or its own initializer.";
    }

    std::string refusal = name_refusal(module, inlined);
    refusal = refusal.empty() ? type_refusal(module, inlined) : refusal;

    for (const Use &use : inlined.uses) {
        refusal = refusal.empty() ? use_refusal(inlined, use) : refusal;
    }

    return refusal;
}

/** Whether `use` only tests its value against zero. */
bool only_tested(const Use &use) {
    auto outer = std::ranges::find_if(use.around, [](const Expr *e) { return e->kind != ExprKind::Paren; });
    const Expr *tested = outer == use.around.begin() ? use.name : *(outer - 1);

    return outer == use.around.end()
               ? tested == use.holder->expr && use.holder->kind >= StmtKind::If && use.holder->kind <= StmtKind::For
               : (*outer)->op == "!" || (*outer)->op == "&&" || (*outer)->op == "||" || (*outer)->cond == tested;
}

/** The text to put before and after the initializer `init` where it replaces `use`, given a cast to `cast` or "". */
std::pair<std::string, std::string> wrapping(const Use &use, const Expr *init, const std::string &cast) {
    const Expr *parent = use.around.empty() ? nullptr : use.around.front();
    const CName *c = init->name.to.c_name();
    bool primary = init->kind == ExprKind::Paren || init->kind == ExprKind::Member || init->kind == ExprKind::Index ||
                   (init->kind == ExprKind::Name && (c == nullptr || c->kind != CKind::Macro)) ||
                   (init->kind == ExprKind::Call && called_macro(*init) == nullptr) ||
                   (init->kind >= ExprKind::IntLiteral && init->kind <= ExprKind::NullptrLiteral);
    // Whether the use has a place of its own, which any initializer fits.
    bool closed = parent == nullptr || parent->kind == ExprKind::Paren || parent->kind == ExprKind::CompoundLiteral ||
                  parent->kind == ExprKind::Comma || (parent->kind == ExprKind::Assign && parent->rhs == use.name) ||
                  (parent->kind == ExprKind::Call && parent->lhs != use.name) ||
                  (parent->kind == ExprKind::Index && parent->op != ":" && parent->lhs != use.name);
    bool outer = !closed && (cast.empty() ? !primary : parent->kind != ExprKind::Binary);
    bool inner = !cast.empty() && !primary;

    return {(outer ? "(" : "") + cast + (inner ? "(" : ""), std::string(inner ? ")" : "") + (outer ? ")" : "")};
}

/** The local variable whose name, at its declaration or a use, holds or ends at `at`; null when there is none. */
const Decl *variable_at(const Module &module, uint32_t at) {
    auto holds = [at](const Ident &name) { return name.loc.offset <= at && at <= name.loc.offset + name.name.size(); };

    for (const Expr &e : module.ast.all<Expr>()) {
        if (e.name.to.decl() != nullptr && holds(e.name.segments.back())) {
            return e.name.to.decl();
        }
    }

    for (const Decl &decl : module.ast.all<Decl>()) {
        if (!decl.name.name.empty() && holds(decl.name)) {
            return &decl;
        }
    }

    return nullptr;
}

/**
 * Answer an `inline` request: the declaration removed, with its line when nothing else is on it, and the initializer in
 * place of each use.
 */
void write_inline(const Module &module, uint32_t at, std::ostream &out) {
    Inlined inlined{.function = enclosing_function(module, at, at).first, .decl = variable_at(module, at)};
    const Decl *decl = inlined.decl;

    if (std::string refusal = inline_refusal(module, inlined); !refusal.empty()) {
        refuse(out, refusal);

        return;
    }

    bool boolean = decl->sem->kind == SemKind::Builtin && decl->sem->builtin == BuiltinKind::Bool;
    const std::string &text = module.file->text;
    uint32_t start = inlined.statement->loc.offset;
    size_t end = std::min(text.find_first_not_of(" \t", decl->end_loc.offset + 1), text.size());
    size_t line = start == 0 ? 0 : text.rfind('\n', start - 1) + 1;  // npos + 1 is 0
    size_t code = line + std::string_view(text).substr(line, start - line).find_last_not_of(" \t") + 1;
    bool last = text[end] == '\n';  // on its line; the end of the text reads as '\0'

    // Nothing else on the line: the line. Code only before it: from that code's end. Code after it: up to that code.
    size_t from = last ? code : start;
    size_t to = last && code == line ? end + 1 : last ? decl->end_loc.offset + 1 : end;
    std::string initializer = text.substr(decl->init->loc.offset, decl->init->end - decl->init->loc.offset);
    std::vector<Edit> edits = {{.at = loc_at(*module.file, static_cast<uint32_t>(from)),
                                .length = static_cast<uint32_t>(to - from), .text = ""}};

    for (const Use &use : inlined.uses) {
        auto [before, after] = wrapping(use, decl->init->expr, boolean && only_tested(use) ? "" : inlined.cast);
        edits.push_back({.at = use.name->loc,
                         .length = static_cast<uint32_t>(decl->name.name.size()),
                         .text = before + initializer + after});
    }

    out << "fix\t" << fix_fields("Inline variable", edits) << '\n';
}

/** Take the text up to the next `:` off `request`, a number, into `offset`; false when it is none or does not fit. */
bool take_offset(std::string_view &request, uint32_t &offset) {
    size_t colon = std::min(request.find(':'), request.size());
    auto [stop, error] = std::from_chars(request.data(), request.data() + colon, offset);
    bool whole = error == std::errc() && stop == request.data() + colon && colon < request.size();
    request.remove_prefix(std::min(colon + 1, request.size()));

    return whole;
}

/** Whether `type`, as written, is the same type outside its function and impl; no for an array, as one decays. */
bool means_same_outside(const Type *type) {
    const NamePath &name = type->name;

    if (type->kind > TypeKind::Tag) {  // `auto` and `typeof` mean nothing there
        return (type->kind == TypeKind::Pointer || type->kind == TypeKind::Function) &&
               means_same_outside(type->base) && std::ranges::all_of(type->params, means_same_outside, &Param::type);
    }

    return !name.to.is_local() && (name.segments.empty() || name.segments.front().name != "Self") &&
           std::ranges::all_of(name.type_args, means_same_outside);
}

} // namespace

std::optional<std::string> declared_around(const SourceFile &file, const Binding &ref) {
    const Decl *decl = ref.decl();
    const Type *type = ref.written_type();
    const Loc *first = decl != nullptr ? &decl->group->loc : type != nullptr ? &ref.param()->loc : nullptr;
    const Type *own = type != nullptr && type->kind == TypeKind::Function ? type->base : type;

    // The type that a function returning a function pointer returns goes on after its parameters.
    if (own == nullptr || first->file == nullptr || !means_same_outside(own) ||
        (own != type && is_derived(under_pointers(own)->kind))) {
        return std::nullopt;
    }

    const Ident &name = decl != nullptr ? decl->name : ref.param()->name;

    return parameter_text(file, {ref, name.name, first->offset, name.loc.offset, {}, {}, {}, {}}, true);
}

std::string returned_text(const SourceFile &file, const Decl &function) {
    Local local{const_cast<Decl *>(&function), function.name.name, function.group->loc.offset,
                function.name.loc.offset, {}, {}, {}, {}};
    std::string text = parameter_text(file, local, true, true);

    return text.substr(0, text.find_last_not_of(" \t") + 1);
}

bool write_extract(const Program &program, const std::string &request, const std::string &step, std::ostream &out) {
    std::string_view rest = request;
    std::string_view kind = rest.substr(0, rest.find(':'));
    uint32_t begin = 0;
    uint32_t end = 0;
    rest.remove_prefix(std::min(kind.size() + 1, rest.size()));

    if ((kind != "variable" && kind != "function" && kind != "inline") || !take_offset(rest, begin) ||
        !take_offset(rest, end)) {
        error_general("'--extract' needs '<variable, function or inline>:<begin>:<end>:<file>'");

        return false;
    }

    std::string file(rest);
    std::error_code error;
    auto loaded = std::find_if(program.modules.begin(), program.modules.end(), [&](const auto &module) {
        return std::filesystem::equivalent(module->file->path, file, error);
    });

    if (loaded == program.modules.end()) {
        refuse(out, "cove does not load " + file + " in this build.");
    } else if (end < begin || end > (*loaded)->file->text.size()) {
        refuse(out, "Select code inside a function body that parses.");
    } else if (kind == "inline") {
        write_inline(**loaded, begin, out);
    } else {
        const std::string &text = (*loaded)->file->text;
        constexpr const char *BLANKS = " \t\n\v\f\r";
        begin = std::min(static_cast<uint32_t>(text.find_first_not_of(BLANKS, begin)), end);
        end = std::max(begin, static_cast<uint32_t>(text.find_last_not_of(BLANKS, end - 1)) + 1);

        if (kind == "variable") {
            write_variable(**loaded, begin, end, out);
        } else {
            write_function(**loaded, program.module_dirs.front(), begin, end, step, out);
        }
    }

    return true;
}

} // namespace cove
