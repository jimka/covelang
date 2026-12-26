// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "backend/c_printer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <ranges>
#include <span>
#include <utility>

#include "backend/instances.h"
#include "modules/imports.h"
#include "program.h"
#include "sema/c_headers.h"
#include "sema/impls.h"
#include "sema/names.h"
#include "sema/tests.h"
#include "support/diag.h"

namespace cove {

std::string unconverted_text(const Expr *expr);

std::string slice_union_text(const SemType *from, const SemType *to, const std::string &object) {
    return "((union { " + active_instances().spelled_type(from) + " from; " + active_instances().spelled_type(to) +
           " to; }){ " + object + " }).to";
}

namespace {

/** Spaces per indentation level in generated C. Purely cosmetic; 4 matches the style of the Cove docs. */
constexpr int INDENT_WIDTH = 4;

std::string initializer_text(const Initializer *init);
std::string call_body_text(const Expr *expr);

/** `text`, a value Cove prints with commas of its own, in parentheses inside a macro's argument (C23 6.10.5). */
std::string one_macro_argument(const std::string &text) {
    return active_instances().in_macro_argument ? "(" + text + ")" : text;
}

/**
 * A converted value's brace list `list` of C type `type` (spec 7.7, 7.14): the braces alone as a whole initializer
 * outside a macro's argument, which a file-scope initializer needs (C23 6.6), else a compound literal of `type`.
 */
std::string literal_or_braces(const std::string &type, const std::string &list, bool whole_initializer) {
    if (whole_initializer && !active_instances().in_macro_argument) {
        return list;
    }

    return one_macro_argument("(" + type + ")" + list);
}

/**
 * A string literal converted to std::string's `Str` (spec 7.7): `{ "…", sizeof("…") - 1 }` when it is a whole
 * initializer, else that list in a compound literal of Str's C type, always the compound literal, in parentheses,
 * inside a macro's argument. `sizeof` counts the bytes as C reads the literal, and the `- 1` leaves out the terminating
 * null character, which a C string literal always has.
 */
std::string str_literal_text(const Expr *literal, bool whole_initializer) {
    std::string text = literal_text(*literal);
    std::string value = "{ " + text + ", sizeof(" + text + ") - 1 }";

    return literal_or_braces("struct " + literal->str_literal->c_name, value, whole_initializer);
}

/**
 * An array or slice, of text `object`, converted to std::slice's `Slice` (spec 7.14): an array as `{ a, 4 }`, by
 * `sizeof` where Cove does not know its length, or `x[a:b]` as `{ x + a, b - a }`, a compound literal unless a whole
 * initializer, in parentheses inside a macro's argument (C23 6.10.5), where a whole initializer is one too; a slice by
 * a union (C23 6.2.5, 6.5.3.4), a comma expression in parentheses, as the union's brace list would take two items.
 */
std::string converted_slice_text(const Expr *expr, const std::string &object, bool whole_initializer) {
    std::string slice = active_instances().spelled_type(expr->sem);

    if (expr->converted_from->kind != SemKind::Array) {
        std::string value = expr->kind == ExprKind::Comma ? "(" + object + ")" : object;

        return slice_union_text(expr->converted_from, expr->sem, value);
    }

    // A length Cove does not know is the C array's own, and 0 for elements of size 0, whose count `sizeof` cannot tell.
    std::string size = "sizeof (" + object + ")[0]";
    std::string length = expr->converted_from->length.has_value()
                             ? std::to_string(*expr->converted_from->length)
                             : "sizeof (" + object + ") / (" + size + " + !" + size + ")";
    std::string value = "{ " + object + ", " + length + " }";

    // `x[a:b]` on an array with constant bounds keeps its node and its bounds, a missing end the length (spec 7.14).
    if (expr->op == ":") {
        std::string start = "(" + expr_text(expr->rhs) + ")";
        std::string end = expr->cond != nullptr ? expr_text(expr->cond) : length;
        value = "{ (" + expr_text(expr->lhs) + ") + " + start + ", (" + end + ") - " + start + " }";
    }

    return literal_or_braces(slice, value, whole_initializer);
}

/** The twin `_m` of `method`, a method `m` of std::slice's own impls, which takes the call's file and line last. */
const Symbol *placed_twin(const Symbol *method) {
    if (method == nullptr || method->module == nullptr || method->module->name != "std::slice") {
        return nullptr;
    }

    auto twin = method->impl->defined.find("_" + method->name);

    return twin != method->impl->defined.end() ? twin->second : nullptr;
}

std::string params_text(const Type *function) {
    std::string out;

    for (const Param &param : function->params) {
        std::string attrs = attributes_text(param.attrs);
        out += out.empty() ? "" : ", ";
        out += (attrs.empty() ? "" : attrs + " ") + type_text(param.type, param.name.name);
    }

    if (function->variadic) {
        out += out.empty() ? "..." : ", ...";
    }

    // An empty list means "no parameters" in C23 but "unspecified" before it; `void` means the same in both.
    return out.empty() ? "void" : out;
}

std::string enumerators_text(const TagDecl *tag, int indent) {
    std::string out;

    for (const Enumerator &enumerator : tag->enumerators) {
        std::string attrs = attributes_text(enumerator.attrs);
        std::string name = enumerator.sym != nullptr ? enumerator.sym->c_name : enumerator.name.name;
        out += line_mark(enumerator.name.loc) + pad(indent) + name;
        out += attrs.empty() ? "" : " " + attrs;
        out += enumerator.value != nullptr ? " = " + expr_text(enumerator.value) : "";
        out += ",\n";
    }

    return out;
}

/** The name C knows a tag by: its own, else that of the typedef that declares it (TagDecl::typedef_sym, spec 7.4). */
std::string tag_name_text(const TagDecl *tag) {
    return tag->has_name() ? name_text(tag->name, false) : tag->typedef_sym != nullptr ? tag->typedef_sym->c_name : "";
}

std::string tag_text(const TagDecl *tag, int indent) {
    std::string attrs = attributes_text(tag->attrs);
    std::string name = tag_name_text(tag);
    std::string out(tag_keyword(tag->kind));
    out += attrs.empty() ? "" : " " + attrs;
    out += name.empty() ? "" : " " + name;

    if (!tag->has_body) {
        return out;
    }

    out += tag->enum_base != nullptr ? " : " + type_text(tag->enum_base, "") : "";
    out += " {\n";
    out += tag->kind == TagKind::Enum ? enumerators_text(tag, indent + 1) : members_text(tag, indent + 1);

    return out + line_mark(tag->body_end) + pad(indent) + "}";
}

/** The object of `->` after `auto_derefs` levels of auto-deref: `p`, `(*pp)`, `(**ppp)` (spec 4.1). */
std::string arrow_object(const std::string &object, int auto_derefs) {
    if (auto_derefs <= 1) {
        return object;
    }

    return "(" + std::string(static_cast<size_t>(auto_derefs - 1), '*') + object + ")";
}

/** A designator: `.name`, after a promoted name's composed fields (spec 5.5), or `[index]`, after a matrix's `.c`. */
std::string designator_text(const Designator &designator) {
    if (designator.is_field) {
        const std::string &path = designator.composed_path;

        return line_mark(designator.field.loc) + "." + (path.empty() ? "" : path + ".") + designator.field.name;
    }

    return line_mark(designator.index->loc) + (designator.composed_path.empty() ? "" : "." + designator.composed_path) +
           "[" + expr_text(designator.index) + "]";
}

std::string chain_text(const Expr *chain, const std::string &prefix, const std::string &otherwise);

/** True if `expr` has a matrix type (spec 7.17). */
bool is_matrix(const Expr *expr) {
    return expr != nullptr && expr->sem != nullptr && expr->sem->kind == SemKind::Matrix;
}

std::string matrix_text(const Expr *expr);

/** Prefix operator text, keeping `- -x` from fusing into `--x` (and likewise for `+` and `&`). */
std::string unary_text(const Expr *expr) {
    if (expr->op != "&" && is_matrix(expr->lhs)) {
        return matrix_text(expr);
    }

    if (expr->op == "&" && expr->lhs->kind == ExprKind::Chain) {
        return chain_text(expr->lhs, "&", "nullptr");
    }

    std::string operand = expr_text(expr->lhs);
    std::string first = without_marks(operand);
    bool would_fuse = !first.empty() && expr->op.size() == 1 && first[0] == expr->op[0] &&
                      (expr->op == "-" || expr->op == "+" || expr->op == "&");

    return expr->op + (would_fuse ? " " : "") + operand;
}

/**
 * The temporary holding level `level` of a null-safe access (spec 7.4): `cove_n<line>_<col>_<level>__`, at the
 * operator's line and column. Level 0 is `??`'s; levels 1 to n are the pointer levels a `?.` tests. Generated names end
 * in exactly two underscores after a digit, which no Cove identifier or mangled symbol can (spec 3.6).
 */
std::string temporary_name(const Expr *expr, int level) {
    return "cove_n" + std::to_string(expr->loc.line) + "_" + std::to_string(expr->loc.col) + "_" +
           std::to_string(level) + "__";
}

/**
 * Whether a vector or matrix operation holds a value in its temporary at `level` (spec 7.11): a spread item's level
 * says nothing of the levels below it, which its operation may or may not hold.
 */
bool holds(const Expr *expr, VectorTemporary level) {
    return level < expr->temporary_types.size() && expr->temporary_types[level] != nullptr;
}

/** What level `level` of a `?.` stores: its operand for level 1, else the previous level dereferenced (spec 7.4). */
std::string level_value(const Expr *member, int level) {
    return level == 1 ? expr_text(member->lhs) : "*" + temporary_name(member, level - 1);
}

/** One temporary's declaration, `[[maybe_unused]] typeof_unqual(<value>) <name>; `, followed by a space (spec 7.4). */
std::string temporary_declaration(const std::string &value, const std::string &name) {
    return "[[maybe_unused]] typeof_unqual(" + without_marks(value) + ") " + name + "; ";
}

/** The object `.m` applies to and the levels auto-deref removes; for `?.`, its last temporary and one level. */
std::pair<std::string, int> member_object(const Expr *member) {
    if (member->null_safe) {
        return {temporary_name(member, member->auto_derefs), 1};
    }

    return {expr_text(member->lhs), member->auto_derefs};
}

/** `object`, a vector expression, dereferenced `derefs` times: `v`, `(*p)`, `(**pp)`. */
std::string dereferenced(const std::string &object, int derefs) {
    return derefs == 0 ? object : "(" + std::string(static_cast<size_t>(derefs), '*') + object + ")";
}

/** Lane `lane` of `object` dereferenced `derefs` times: `v[1]`, `(*p)[1]`. */
std::string lane_text(const std::string &object, int derefs, size_t lane) {
    return dereferenced(object, derefs) + "[" + std::to_string(lane) + "]";
}

/** The lanes the swizzle `member` names, read from `object` dereferenced `derefs` times (spec 7.11). */
std::vector<std::string> named_lanes(const Expr *member, const std::string &object, int derefs) {
    std::vector<std::string> lanes;

    for (char letter : member->member.name) {
        lanes.push_back(lane_text(object, derefs, SWIZZLE_LETTERS.find(letter)));
    }

    return lanes;
}

/** `texts` joined by `, `. */
std::string comma_list(const std::vector<std::string> &texts) {
    std::string out;

    for (const std::string &text : texts) {
        out += (out.empty() ? "" : ", ") + text;
    }

    return out;
}

/** The bytes of a pair of columns that the prelude's `cove_x86__` and `cove_avx__` take: SSE2's and AVX's widths. */
constexpr size_t SSE_PAIR_BYTES = 16;
constexpr size_t AVX_PAIR_BYTES = 32;

/**
 * The paired form of `expr`, a product with a matrix on the left (spec 7.17), from its operands' texts `texts`, the
 * columns form's columns `columns` and the columns form `value`: two columns of the result, or for a vector two of the
 * left matrix's, share one vector twice a column's width. It goes in the prelude's `cove_x86__` or `cove_avx__` by
 * that width, beside `value` for the other builds; a pair of 64 bytes, of `double<3>` or `double<4>` columns, keeps
 * `value` alone.
 */
std::string paired_text(const Expr *expr, const std::array<std::string, 2> &texts,
                        const std::vector<std::string> &columns, const std::string &value) {
    const SemType *column = active_instances().substituted(expr->lhs->sem)->base;  // a matrix of `T` in its copy
    BuiltinKind element = column->base->builtin;
    int rows = stored_lanes(column->lanes);
    int inner = expr->lhs->sem->lanes;
    bool by_matrix = is_matrix(expr->rhs);
    size_t bytes = 2 * static_cast<size_t>(rows) * lane_bytes(column->base);

    if (bytes != SSE_PAIR_BYTES && bytes != AVX_PAIR_BYTES) {
        return value;
    }

    // `rows` lanes from `low`, then, for two halves, `rows` from `high`, each `step` apart: `0, 1, 0, 1` repeats a
    // 2-lane column in both halves, `1, 1, 3, 3` spreads lane 1 of each column of a pair over its half.
    auto shuffle = [&](const std::string &x, const std::string &y, int low, int high, int step, int halves) {
        std::vector<std::string> lanes;

        for (int half = 0; half < halves; half++) {
            for (int lane = 0; lane < rows; lane++) {
                lanes.push_back(std::to_string((half == 0 ? low : high) + lane * step));
            }
        }

        return "__builtin_shufflevector(" + x + ", " + y + ", " + comma_list(lanes) + ")";
    };
    auto left = [&](int i) { return texts[0] + ".c[" + std::to_string(i) + "]"; };
    std::string lane_type(builtin_spelling(element, Spelling::C));
    std::string paired;

    if (by_matrix) {
        // Pair j holds result columns 2j and 2j + 1: the left's column i in both halves times lane i of the right's
        // columns 2j and 2j + 1, which a union reads as one vector. An odd last column is `columns`' own, in both
        // halves of the last pair. A union of the pairs and the result's struct gives the result.
        int count = expr->rhs->sem->lanes;
        int across = stored_lanes(inner);
        std::string halves = "((union { " + matrix_spelling(element, count, inner) + " m; " +
                             vector_spelling(lane_type, 2 * across) + " h[" + std::to_string(count / 2) +
                             "]; }){ .m = " + texts[1] + " }).h[";
        std::vector<std::string> pairs;

        for (int j = 0; 2 * j < count; j++) {
            std::string half = halves + std::to_string(j) + "]";
            std::string pair;

            for (int i = 0; i < inner && 2 * j + 1 < count; i++) {
                pair += (i == 0 ? "(" : " + ") + shuffle(left(i), left(i), 0, 0, 1, 2) + " * " +
                        shuffle(half, half, i, i + across, 0, 2);
            }

            std::string last = "(" + columns.back() + ")";
            pairs.push_back(2 * j + 1 < count ? pair + ")" : shuffle(last, last, 0, 0, 1, 2));
        }

        paired = "((union { " + vector_spelling(lane_type, 2 * rows) + " h[" + std::to_string(pairs.size()) + "]; " +
                 active_instances().spelled_type(expr->sem) + " m; }){ .h = { " + comma_list(pairs) + " } }).m";
    } else {
        // The left's columns 2j and 2j + 1 in one vector times lanes 2j and 2j + 1 of the vector, summed; then the two
        // halves added, and an odd last column's term after them.
        std::string sum;

        for (int j = 0; j + 1 < inner; j += 2) {
            sum += (j == 0 ? "(" : " + ") + shuffle(left(j), left(j + 1), 0, rows, 1, 2) + " * " +
                   shuffle(texts[1], texts[1], j, j + 1, 0, 2);
        }

        std::string odd = " + " + left(inner - 1) + " * " + texts[1] + "[" + std::to_string(inner - 1) + "]";
        paired = shuffle(sum + ")", sum + ")", 0, 0, 1, 1) + " + " + shuffle(sum + ")", sum + ")", rows, 0, 1, 1) +
                 (inner % 2 == 0 ? "" : odd);
    }

    std::string gate = bytes == SSE_PAIR_BYTES ? "cove_x86__((" : "cove_avx__((";

    return forward_marks(gate + paired + "), (" + value + "))");
}

/**
 * A matrix operation (spec 7.17): the assignments to its operands' temporaries, then its value read from the operands'
 * columns. A product's column `k` sums each column `i` of the left matrix times element `i` of the right operand's
 * column `k`, or of the vector; a vector times a matrix sums each row `i` of the matrix times lane `i` of the vector;
 * any other operation joins the operands' column `k` by the operator, a scalar operand standing for every column. A
 * matrix result is a compound literal of its struct. A product marked `Expr::pairable` passes it, with its paired form,
 * to the prelude's `cove_x86__` or `cove_avx__` (`paired_text`).
 */
std::string matrix_text(const Expr *expr) {
    const std::array<const Expr *, 2> operands{expr->lhs, expr->rhs};
    std::array<std::string, 2> texts;
    std::string prefix;

    for (size_t level = 0; level < operands.size() && operands[level] != nullptr; level++) {
        bool held = holds(expr, static_cast<VectorTemporary>(level));
        texts[level] = held ? temporary_name(expr, static_cast<int>(level)) : expr_text(operands[level]);
        prefix += held ? texts[level] + " = " + expr_text(operands[level]) + ", " : "";
    }

    auto column = [&](size_t operand, size_t k) {
        return is_matrix(operands[operand]) ? texts[operand] + ".c[" + std::to_string(k) + "]" : texts[operand];
    };
    // GLSL's row vector, `v * m`: row `i` of the matrix, lane `i` of each column, in a vector of the result's type.
    auto row = [&](size_t i) {
        std::vector<std::string> lanes;

        for (size_t k = 0; k < expr->rhs->sem->lanes; k++) {
            lanes.push_back(column(1, k) + "[" + std::to_string(i) + "]");
        }

        return "(" + active_instances().spelled_type(expr->sem) + "){ " + comma_list(lanes) + " }";
    };
    bool product = expr->op == "*" && is_matrix(expr->lhs) && expr->rhs != nullptr &&
                   (is_matrix(expr->rhs) || expr->rhs->sem->kind == SemKind::Vector);
    bool by_row = expr->op == "*" && is_matrix(expr->rhs) && expr->lhs->sem->kind == SemKind::Vector;
    size_t count = is_matrix(expr) ? expr->sem->lanes : 1;
    std::vector<std::string> columns;

    for (size_t k = 0; k < count; k++) {
        std::string text;

        auto term = [&](size_t i) { return column(0, i) + " * " + column(1, k) + "[" + std::to_string(i) + "]"; };

        for (size_t i = 0; product && i < expr->lhs->sem->lanes; i++) {
            text += (i == 0 ? "" : " + ") + term(i);
        }

        // On optimized x86-64, four columns sum as two halves: as fast, and shorter in latency (spec 7.17).
        if (product && expr->lhs->sem->lanes == 4) {
            text = forward_marks("cove_x86__((((" + term(0) + " + " + term(2) + ") + (" + term(1) + " + " + term(3) +
                                 "))), (" + text + "))");
        }

        for (size_t i = 0; by_row && i < expr->lhs->sem->lanes; i++) {
            text += (i == 0 ? "" : " + ") + row(i) + " * " + texts[0] + "[" + std::to_string(i) + "]";
        }

        if (!product && !by_row) {
            text = expr->rhs == nullptr ? expr->op + column(0, k) : column(0, k) + " " + expr->op + " " + column(1, k);
        }

        columns.push_back(text);
    }

    std::string value = is_matrix(expr) ? "(" + active_instances().spelled_type(expr->sem) + "){ { " +
                                              comma_list(columns) + " } }"
                                        : columns.front();

    if (expr->pairable) {
        value = paired_text(expr, texts, columns, value);
    }

    return line_mark(expr->loc) + "(" + prefix + value + ")";
}

/** A vector expression's lanes as C element texts, and the assignment, empty if none, that must run before them. */
struct Lanes {
    std::string prefix;
    std::vector<std::string> elements{};
};

/**
 * A swizzle's named lanes, through its VALUE_TEMPORARY when it has one; a spread item's lanes, through its
 * SPREAD_TEMPORARY when it has one; else a variable's lanes `v[0]` to `v[n - 1]` (spec 7.11).
 */
Lanes vector_lanes(const Expr *expr) {
    if (expr->swizzle && expr->temporary_types.empty()) {
        return {"", named_lanes(expr, expr_text(expr->lhs), expr->auto_derefs)};
    }

    if (expr->swizzle) {
        std::string temporary = temporary_name(expr, VALUE_TEMPORARY);

        return {temporary + " = " + dereferenced(expr_text(expr->lhs), expr->auto_derefs),
                named_lanes(expr, temporary, 0)};
    }

    bool held = holds(expr, SPREAD_TEMPORARY);
    std::string object = held ? temporary_name(expr, SPREAD_TEMPORARY) : expr_text(expr);
    Lanes lanes{.prefix = held ? object + " = " + expr_text(expr) : ""};

    for (size_t lane = 0; lane < expr->sem->lanes; lane++) {
        lanes.elements.push_back(lane_text(object, 0, lane));
    }

    return lanes;
}

/** A swizzle (spec 7.11): one lane, `v[2]`, or a compound literal of lane reads, `(V2){ v[1], v[0] }`. */
std::string swizzle_text(const Expr *member) {
    if (member->member.name.size() == 1) {
        return lane_text(expr_text(member->lhs), member->auto_derefs, SWIZZLE_LETTERS.find(member->member.name[0]));
    }

    Lanes lanes = vector_lanes(member);
    std::string spelled = active_instances().spelled_type(member->sem);
    std::string literal = "(" + spelled + "){ " + comma_list(lanes.elements) + " }";

    return lanes.prefix.empty() ? one_macro_argument(literal) : "(" + lanes.prefix + ", " + literal + ")";
}

/**
 * A write into a swizzle (spec 7.11): the value in its temporary, then a store into each named lane, through the
 * object's address in a temporary unless the object names a variable, then the value unless it is thrown away:
 * `(t0 = w, v[2] = t0[0], v[0] = t0[1], t0)`. A compound assignment stores `(V2){ v[0], v[1] } + (w)`.
 */
std::string swizzle_write_text(const Expr *assign) {
    const Expr *member = strip_parens(assign->lhs);
    bool addressed = holds(assign, ADDRESS_TEMPORARY);
    std::string address = temporary_name(assign, ADDRESS_TEMPORARY);
    std::string value = temporary_name(assign, VALUE_TEMPORARY);
    std::string object = dereferenced(expr_text(member->lhs), member->auto_derefs);
    std::vector<std::string> lanes = addressed ? named_lanes(member, address, 1) : named_lanes(member, object, 0);
    std::string written = expr_text(assign->rhs);
    std::string out = addressed ? address + " = &" + object + ", " : "";

    if (assign->op != "=") {
        std::string op = assign->op.substr(0, assign->op.size() - 1);
        written = "(" + active_instances().spelled_type(member->sem) + "){ " + comma_list(lanes) + " } " + op + " (" +
                  written + ")";
    }

    out += value + " = " + written;

    for (size_t lane = 0; lane < lanes.size(); lane++) {
        out += ", " + lanes[lane] + " = " + lane_text(value, 0, lane);
    }

    return "(" + out + (assign->any_chain_value ? "" : ", " + value) + ")";
}

/**
 * The text of `leaf`, a name or member printed as `spelling`: in an expansion call, where it is not the callee and a
 * function-like macro of the call's module's C file spells it, its place, which the call's question asks about
 * (settled_text, spec 2.4); else `spelling`. Only a name printing settles, a local's and a member's are asked.
 */
std::string leaf_text(const Expr *leaf, const std::string &spelling) {
    Instances &instances = active_instances();
    Expansion *expansion = leaf != instances.printing_callee ? instances.expansion : nullptr;
    bool name = leaf->kind == ExprKind::Name;
    bool asked = expansion != nullptr && expansion->module != nullptr &&
                 (!name || leaf->name.printing_settles || leaf->name.local != LocalRef{});
    const CName *macro = asked ? macro_at(*instances.program, *expansion->module, spelling) : nullptr;

    if (macro == nullptr || !macro->function_like) {
        return spelling;
    }

    expansion->leaves.push_back({leaf, spelling});

    return expansion_leaf(expansion->leaves.size() - 1);
}

/**
 * `lhs.m`, or with auto-deref (spec 4.1) `lhs->m`, `(*lhs)->m`, `(**lhs)->m` for one, two, three levels. A promoted
 * member prints the composed fields it goes through between the operator and the member (spec 5.2).
 */
std::string member_text(const Expr *expr) {
    if (expr->swizzle) {
        return swizzle_text(expr);
    }

    auto [object, derefs] = member_object(expr);
    const std::string &path = expr->composed_path;
    std::string member = (path.empty() ? "" : path + ".") + leaf_text(expr, expr->member.name);

    if (derefs == 0) {
        return object + line_mark(expr->loc) + expr->op + member;
    }

    return arrow_object(object, derefs) + line_mark(expr->loc) + "->" + member;
}

/** The `self` argument of a method call (spec 3.4 step 6, 4.1 rule 4), or empty if the call has none. */
std::string receiver_text(const Expr *call) {
    // The type checker records a receiver only together with the method or bound it belongs to.
    if (call->receiver == ReceiverKind::None || (call->method == nullptr && call->bound_trait == nullptr)) {
        return "";
    }

    const Expr *member = call->lhs;
    auto [object, derefs] = member_object(member);
    const std::string &path = member->composed_path;
    std::string suffix = path.empty() ? "" : "." + path;

    switch (call->receiver) {
    case ReceiverKind::None:
        return "";
    case ReceiverKind::Address:
        return "&" + object + suffix;
    case ReceiverKind::Pointer:
        if (!path.empty()) {
            return "&" + arrow_object(object, derefs) + "->" + path;
        }

        return std::string(static_cast<size_t>(derefs - 1), '*') + object;
    case ReceiverKind::Temporary:
        // A one-element array compound literal copies the value and decays to a pointer to the copy, which lives
        // until the end of the enclosing block (spec 7.4). A promoted method copies only the composed field. A
        // generic impl's method or a bound's copies the receiver's type, substituted in a copy (spec 8.6, 8.7).
        const Symbol *type = call->method != nullptr ? call->method->impl->type : nullptr;
        std::string spelled = type == nullptr || call->receiver_type != nullptr
                                  ? active_instances().spelled_type(call->receiver_type)
                                  : std::string(type->is_c_struct() ? "" : "struct ") + type->c_name;

        return "(" + spelled + "[1]){ " + object + suffix + " }";
    }

    return "";
}

/** A C string literal of `text`, a source line or path, with `?` escaped so that gcc sees no trigraph in it. */
std::string c_string(std::string_view text) {
    std::string out = "\"";

    for (char c : text) {
        out += c == '"' || c == '\\' || c == '?' ? "\\" : "";
        out += c;
    }

    return out + "\"";
}

/**
 * A call whose result is std::test's Outcome, wrapped in std::test::report with the call's file, line and source line
 * (spec 7.8), whatever the callee: a check named directly or in parentheses, a pointer to one, or a helper that
 * returns one, whose own check has printed its failure already. Calls in std::test's own file and of report are left
 * alone. Outcome is a language item, recognized by module and name as std's Str is (spec 7.7).
 */
std::string check_site_text(const Expr *expr, std::string call) {
    const SemType *type = expr->sem;
    const Symbol *result = type != nullptr && type->kind == SemKind::Tag ? type->tag->sym : nullptr;
    const Module *lib = result != nullptr ? result->module : nullptr;
    const Expr *callee = strip_parens(expr->lhs);
    const Symbol *function = callee->kind == ExprKind::Name ? callee->name.sym : nullptr;
    const Loc &loc = expr->lhs->loc;
    bool is_report = function != nullptr && function->module == lib && function->name == "report";

    if (lib == nullptr || lib->name != "std::test" || result->name != "Outcome" || is_report ||
        loc.file == lib->file.get()) {
        return call;
    }

    std::string_view line = loc.file->line_text(loc.line);
    line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));

    return "std__test__report__inline__(" + call + ", " + c_string(loc.file->path) + ", " +
           std::to_string(loc.line) + ", " + c_string(line) + ")";
}

/**
 * The condition of `call`, a call of C's `assert` in a Cove function (spec 7.4), followed by a call of cove_assert__,
 * which prints the place, the function's Cove name and the condition as written, and aborts, only when it is false.
 * C's `assert` stays around it, so NDEBUG keeps its C meaning.
 */
std::string assert_condition_text(const Expr &call) {
    const Expr &condition = *call.args[0];
    const Loc &loc = call.lhs->loc;
    active_instances().printed_assert = true;

    return "(" + expr_text(&condition) + ") || (cove_assert__(" + c_string(condition.macro_arg_text) + ", " +
           c_string(loc.file->path) + ", " + std::to_string(loc.line) + ", " + c_string(call.in_function->name.name) +
           "), false)";
}

/**
 * Whether `call`, its callee printed as `callee`, may be a macro's invocation, in whose arguments C leaves a `#line`
 * undefined: `callee` as the preprocessor reads it ends in a name a C file of the program defines as a macro, as a C
 * struct's member may (spec 2.4), or is a name resolution bound to nothing, which only the C compiler knows.
 */
bool expands_as_macro(const Expr *call, const std::string &callee) {
    std::string spelled = without_marks(callee);
    auto in_name = [](char c) {  // as the lexer reads an identifier, UTF-8 bytes included
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
               static_cast<unsigned char>(c) >= 0x80;
    };
    auto start = std::find_if_not(spelled.rbegin(), spelled.rend(), in_name).base();
    const NamePath &name = call->lhs->name;
    bool unbound = call->lhs->kind == ExprKind::Name && name.sym == nullptr && name.local == LocalRef{} &&
                   name.c_decl == nullptr;

    return unbound || active_instances().c_macros.contains(std::string(start, spelled.end()));
}

/**
 * `a.compare(&b)` of ops::Ord in a copy for a type that satisfies it as C does (spec 8.8): each value read once into its
 * temporary, the argument converted to `const T *` as a call converts it, then -1, 0 or 1 by C's `<` and `>`.
 */
std::string three_way_text(const Expr *call) {
    std::string a = temporary_name(call, VALUE_TEMPORARY);
    std::string b = temporary_name(call, ADDRESS_TEMPORARY);
    std::string type = c_type_spelling(active_instances().substituted(call->receiver_type));    // T, qualifiers kept

    return "((" + a + " = *(" + receiver_text(call) + ")), (" + b + " = *(const typeof(" + type + ") *){ " +
           expr_text(call->args.front()) + " }), " + a + " < " + b + " ? -1 : " + a + " > " + b + ")";
}

/** The call `expr` as call_text prints it, the expansion call's leaves as their places (expansion_leaf). */
std::string call_body_text(const Expr *expr) {
    if (const Symbol *mock = mock_function(*expr)) {
        return mock_text(*expr, mock->name == "mock");
    }

    const Symbol *twin = placed_twin(expr->method);
    const Symbol *method = twin != nullptr ? twin : expr->method;
    const Expr *inline_call = expr->always_inline && expr->inline_callee->is_generic() ? expr : nullptr;
    std::string receiver = receiver_text(expr);
    // The functions the arguments give the `inline` parameters of a generic function or method the call names.
    const Expr *named = strip_parens(expr->lhs);
    const Symbol *function = method != nullptr ? method : named->kind == ExprKind::Name ? named->name.sym : nullptr;
    size_t skipped = receiver.empty() ? 0 : 1;
    std::vector<std::string> functions = active_instances().called_functions(function, *expr, skipped);
    const Expr *outer_callee = std::exchange(active_instances().printing_callee, expr->lhs);
    std::string callee =
        expr->bound_trait != nullptr ? active_instances().bound_callee(expr->receiver_type, *expr->bound_trait,
                                                                       expr->lhs->member.name,
                                                                       expr->lhs->name.type_arg_types)
        : expr->va_callee != nullptr                 ? va_variant_name(*expr->va_callee)
        : method != nullptr && method->is_generic() ? active_instances().method_copy_name(
                                                        *method, expr->receiver_type, expr->lhs->name.type_arg_types,
                                                        inline_call, functions)
        : method != nullptr ? method->c_name
        : inline_call != nullptr || !functions.empty()
            ? active_instances().name_text(named->name, false, inline_call, functions)
            : expr_text(expr->lhs);
    active_instances().printing_callee = outer_callee;

    // A bound's method with no impl function: Key's key on an own key is the value, and Ord's compare, or Key's
    // compare_key on an own key, compares as C does (spec 8.8).
    if (expr->bound_trait != nullptr && callee.empty()) {
        return is_key_trait(*expr->bound_trait) && expr->lhs->member.name == "key" ? "(*(" + receiver + "))"
                                                                                  : three_way_text(expr);
    }

    // A generic callee's name above already is its copy's, so inline_copy_name is for one that is not generic.
    bool has_copy = expr->inline_callee != nullptr && inline_call == nullptr;
    std::string copy = has_copy ? inline_copy_name(*expr->inline_callee, expr->always_inline) : "";
    // In a copy of a `[[cpu]]` function, a call whose callee's choice is sure goes to that copy (spec 7.18).
    const Decl *cpu_callee = function != nullptr && expr->va_callee == nullptr && expr->bound_trait == nullptr
                                 ? function->definition
                                 : nullptr;
    std::optional<size_t> set = cpu_callee != nullptr ? cpu_direct_set(*cpu_callee) : std::nullopt;
    // A callee printed by its C name has no mark of its own, and C's debug information puts the call at the callee.
    bool by_c_name = expr->bound_trait != nullptr || expr->va_callee != nullptr || method != nullptr || has_copy ||
                     inline_call != nullptr || !functions.empty() || set.has_value();
    std::string printed = set ? cpu_copy_name(*cpu_callee, *set, has_copy)
                          : copy.empty() ? callee
                                         : copy;
    std::string out = (by_c_name ? line_mark(expr->lhs->loc) : "") + printed + line_mark(expr->loc) + "(";
    bool first = receiver.empty();
    bool macro = expands_as_macro(expr, printed);
    bool outer = std::exchange(active_instances().in_macro_argument, macro);
    out += receiver;

    size_t written = 0;
    size_t count = expr->filled.empty() ? expr->args.size() : expr->filled.size();

    for (size_t i = 0; i < count; i++) {
        const Param *filled = expr->filled.empty() ? nullptr : expr->filled[i];
        const Expr *arg = filled != nullptr ? filled->default_arg : expr->args[written++];
        std::string text = expr->in_function != nullptr ? assert_condition_text(*expr) : expr_text(arg);
        // A default prints away from its place, so it carries no line mark (spec 7.15).
        out += (first ? "" : ", ") + (filled != nullptr ? without_marks(text) : text);
        first = false;
    }

    active_instances().in_macro_argument = outer;

    out += twin != nullptr ? ", " + c_string(expr->loc.file->path) + ", " + std::to_string(expr->loc.line) + ")" : ")";

    return check_site_text(expr, macro ? forward_marks(out) : out);
}

/**
 * `text`, the outermost expansion call printed with `expansion`'s leaves as their places, with each spelled, once the
 * call's question has settled each leaf by how C uses it (settle_expansion, spec 2.4). The question is asked at the
 * line the C file holds the call's end at, written from `at`, its start, as the C file is (CWriter::write), where
 * clang takes `__LINE__` from in a macro call's expansion.
 */
std::string settled_text(std::string text, const Expansion &expansion, const Loc &at) {
    const Program &program = *active_instances().program;
    std::vector<std::string> names;

    for (const ExpansionLeaf &leaf : expansion.leaves) {
        names.push_back(leaf.spelling);
    }

    std::vector<uint8_t> uses;

    if (!names.empty()) {
        CWriter lines;
        lines.sync(at);
        lines.write(spelled_leaves(text, names));
        uses = program.c_reader->macro_uses(*expansion.module, lines.line(), without_marks(text), names);
    }

    for (size_t i = 0; i < uses.size(); i++) {
        // Printing settles what only the printed C tells: the leaf's binding and its diagnostics (spec 2.4).
        settle_expansion(program, *expansion.module, const_cast<Expr &>(*expansion.leaves[i].expr), uses[i]);
    }

    return spelled_leaves(text, names);
}

/**
 * A call; a call of an impl function prints its C name, or a generic one its copy's (spec 8.6), a bound's method the
 * function of the impl for the copy's type (spec 8.7), and the receiver the type checker recorded, a call of a copy
 * prints the copy's name (spec 7.5), an `[[inline]]` call of a generic its always-inline copy's, one of a generic with
 * `inline` parameters the copy for the functions they receive (spec 8.5), and a forwarding call the va_list variant's
 * (spec 7.6). A call whose result is std::test's Outcome is wrapped in its report (spec 7.8), and an assert's condition
 * prints its Cove text on failure (spec 7.4). The outermost expansion call (is_expansion_call) prints its leaves as
 * places, asks how C uses each and spells them back (settled_text, spec 2.4).
 */
std::string call_text(const Expr *expr) {
    Instances &instances = active_instances();

    if (instances.expansion != nullptr || !is_expansion_call(*expr)) {
        return call_body_text(expr);
    }

    auto owns = [&](const std::unique_ptr<Module> &module) { return module->file.get() == expr->loc.file; };
    auto owner = std::ranges::find_if(instances.program->modules, owns);
    Expansion expansion{.module = owner != instances.program->modules.end() ? owner->get() : nullptr, .leaves = {}};
    instances.expansion = &expansion;
    std::string text = call_body_text(expr);
    instances.expansion = nullptr;

    return settled_text(std::move(text), expansion, expr->loc);
}

/**
 * An operand of an operator trait's call (spec 8.8): its address when its type in the copy being printed has no
 * qualifier but `const`, else a copy of it in a one-element array.
 */
std::string operand_text(const Expr *operand, ReceiverKind kind, const SemType *type) {
    std::string text = expr_text(operand);
    bool address = kind == ReceiverKind::Address && (active_instances().substituted(operand->sem)->quals & ~QUAL_CONST) == 0;

    return address ? "&" + text : "(" + active_instances().spelled_type(type) + "[1]){ " + text + " }";
}

/**
 * `v == w` or `v != w` on vectors (spec 7.11): the lane mask in its temporary, then the lanes Cove reads, joined by `&`
 * for `==` and `|` for `!=`, so a 3-lane vector's fourth lane never decides.
 */
std::string vector_equality_text(const Expr *expr) {
    const SemType *mask = expr->temporary_types[VALUE_TEMPORARY];
    std::string temporary = temporary_name(expr, VALUE_TEMPORARY);
    std::string lanes;

    for (size_t lane = 0; lane < mask->lanes; lane++) {
        lanes += (lane == 0 ? "" : expr->op == "==" ? " & " : " | ") + lane_text(temporary, 0, lane);
    }

    return "((" + temporary + " = (" + expr_text(expr->lhs) + " " + expr->op + " " + expr_text(expr->rhs) +
           ")), (bool)((" + lanes + ") != 0))";
}

/** A binary operator: C's, or the call of the impl function of its operator trait for the operands' type (spec 8.8). */
std::string binary_text(const Expr *expr) {
    if (is_matrix(expr->lhs) || is_matrix(expr->rhs)) {
        return matrix_text(expr);
    }

    if (holds(expr, VALUE_TEMPORARY)) {
        return vector_equality_text(expr);
    }

    const OperatorTrait *entry = expr->bound_trait != nullptr ? find_operator(expr->op) : nullptr;
    std::string callee = entry != nullptr ? active_instances().bound_callee(expr->receiver_type, *expr->bound_trait,
                                                                            std::string(entry->method), {})
                                          : "";

    if (entry == nullptr || callee.empty()) {
        return expr_text(expr->lhs) + " " + line_mark(expr->loc) + expr->op + " " + expr_text(expr->rhs);
    }

    return std::string(entry->before) + callee + "(" + operand_text(expr->lhs, expr->receiver, expr->receiver_type) +
           ", " + operand_text(expr->rhs, expr->rhs_receiver, expr->receiver_type) + ")" + std::string(entry->after);
}

/**
 * The tests of a chain (spec 7.4): each level every `?.` of the chain passes, stored in its temporary, innermost
 * first, joined by `&&`. The chain's `?.` members lie on the path of objects and callees from its value down, through
 * Member, Call and Index; arguments and subscripts are not on that path.
 */
std::string chain_tests(const Expr *chain) {
    std::vector<const Expr *> tested;

    for (const Expr *e = chain->lhs;
         e->kind == ExprKind::Member || e->kind == ExprKind::Call || e->kind == ExprKind::Index; e = e->lhs) {
        if (e->null_safe) {
            tested.insert(tested.begin(), e);
        }
    }

    std::string out;

    for (const Expr *member : tested) {
        for (int level = 1; level <= member->auto_derefs; level++) {
            out += (out.empty() ? "(" : " && (") + temporary_name(member, level) + " = " + level_value(member, level) +
                   ")";
        }
    }

    return out;
}

/** A chain as an expression: `(<tests> ? <prefix><value> : <otherwise>)` (spec 7.4). */
std::string chain_text(const Expr *chain, const std::string &prefix, const std::string &otherwise) {
    return "(" + chain_tests(chain) + " ? " + prefix + expr_text(chain->lhs) + " : " + otherwise + ")";
}

/** The value `??` tests: its left operand, or the value of a chain written there (spec 7.4). */
std::string coalesce_value(const Expr *coalesce) {
    const Expr *left = coalesce->lhs;

    return expr_text(left->kind == ExprKind::Chain ? left->lhs : left);
}

/**
 * `a ?? b` (spec 7.4): `((t = a) ? t : b)`. After a chain the chain's tests come first, and a chain value that is not a
 * pointer is neither stored nor tested: `(<tests> ? <value> : b)`.
 */
std::string coalesce_text(const Expr *expr) {
    std::string right = expr_text(expr->rhs);
    bool chain = expr->lhs->kind == ExprKind::Chain;

    if (!expr->tests_value) {
        return chain_text(expr->lhs, "", right);
    }

    std::string temporary = temporary_name(expr, 0);
    std::string tests = chain ? chain_tests(expr->lhs) + " && " : "";

    return "(" + tests + "(" + temporary + " = " + coalesce_value(expr) + ") ? " + temporary + " : " + right + ")";
}

std::string static_assert_text(const DeclGroup &group) {
    std::string message = group.assert_message != nullptr ? ", " + expr_text(group.assert_message) : "";

    return "static_assert(" + expr_text(group.assert_cond) + message + ");";
}

std::string declarator_entry_text(const Decl *decl) {
    std::string out = named_declarator_text(*decl);

    if (decl->bit_width != nullptr) {
        out += (out.empty() ? ": " : " : ") + expr_text(decl->bit_width);
    }

    if (decl->init != nullptr) {
        // A file-scope, static or constexpr object's value is fixed before a test runs (spec 7.9).
        active_instances().in_static_initializer =
            decl->sym != nullptr || (decl->group->storage & (STORAGE_STATIC | STORAGE_CONSTEXPR)) != 0;

        // An `auto` object's value prints with its type: C infers none from a brace list (C23 6.7.10).
        bool inferred = decl->type->kind == TypeKind::Inferred && !decl->init->is_list;
        out += " = " + (inferred ? expr_text(decl->init->expr) : initializer_text(decl->init));
        active_instances().in_static_initializer = false;
    }

    return out;
}

/**
 * A function's C attributes as its va_list variant gets them (spec 7.6), however spelled: `format(printf, 2, 3)`
 * becomes `format(printf, 2, 0)`, the form for a function that takes a va_list, and `deprecated` and `sentinel` are
 * dropped, since the wrapper calls the variant and the variant has no `...`.
 */
Attributes va_variant_attributes(Attributes attrs) {
    std::erase_if(attrs, [](const Attribute &attr) { return attr.name == "deprecated" || attr.name == "sentinel"; });

    for (Attribute &attr : attrs) {
        if (attr.name == "format" && attr.args.size() == 3) {
            attr.args.back() = "0";
        }
    }

    return attrs;
}

} // namespace

std::string name_text(const NamePath &path, bool as_type) {
    if (path.local.type_param != nullptr) {
        return active_instances().type_parameter_text(*path.local.type_param);
    }

    if (!path.type_arg_types.empty() || !path.head_type_arg_types.empty()) {
        return active_instances().name_text(path, as_type);
    }

    const Symbol *sym = path.sym;
    bool has_c_name = sym != nullptr && sym->kind != SymbolKind::Trait;

    // `Self` of an impl on a type with no tag symbol, a family's member in a copy (spec 3.8, 8.6), registering an
    // instance it points to, which the types header must define.
    if (path.self_impl != nullptr && sym != nullptr && sym->type != nullptr) {
        return active_instances().spelled_type(active_instances().copy_impl_type(*path.self_impl));
    }

    std::string name = has_c_name ? sym->c_name : path.spelling();

    if (as_type && has_c_name && sym->kind == SymbolKind::Tag && !sym->is_c_struct()) {
        return std::string(tag_keyword(sym->tag_kind)) + " " + name;
    }

    if (as_type && sym == nullptr && path.local.tag != nullptr) {
        return std::string(tag_keyword(path.local.tag->kind)) + " " + name;
    }

    return name;
}

std::string decl_name(const Decl &decl) {
    return decl.sym != nullptr ? decl.sym->c_name : decl.name.name;
}

std::string named_declarator_text(const Decl &decl) {
    std::string attrs = attributes_text(decl.attrs);

    return declarator_text(decl.type, decl_name(decl) + (attrs.empty() ? "" : " " + attrs) +
                                          (decl.used_by_type ? " [[maybe_unused]]" : ""));
}

std::string pad(int indent) {
    return std::string(static_cast<size_t>(indent * INDENT_WIDTH), ' ');
}

std::string attributes_text(const Attributes &attrs) {
    std::string out;

    for (const Attribute &attr : attrs) {
        if (is_cove_attribute(attr)) {
            continue;
        }

        out += out.empty() ? "" : ", ";
        out += attr.spelling + (attr.has_args ? "(" + join_path(attr.args, ", ") + ")" : "");
    }

    return out.empty() ? "" : "[[" + out + "]]";
}

std::string members_text(const TagDecl *tag, int indent) {
    std::string out;

    for (const DeclGroup *member : tag->members) {
        bool directive = member->kind == GroupKind::Directive;
        out += line_mark(member->loc) + (directive ? "" : pad(indent)) + group_text(*member, indent) + "\n";
    }

    return out;
}

std::string copy_attributes(bool always) {
    return always ? "[[gnu::always_inline, maybe_unused]] " : "[[maybe_unused]] ";
}

namespace {

/** A base type's specifiers without its qualifiers, including a struct/union/enum body if it has one. */
std::string unqualified_base_text(const Type *base, int indent) {
    switch (base->kind) {
    case TypeKind::Builtin: {
        std::string width = base->bitint_width != nullptr ? "(" + expr_text(base->bitint_width) + ")" : "";

        return std::string(builtin_spelling(base->builtin, Spelling::C)) + width;
    }
    case TypeKind::Named:
        return name_text(base->name, true);
    case TypeKind::Tag:
        return tag_text(base->tag, indent);
    case TypeKind::Typeof: {
        std::string operand = base->typeof_type != nullptr ? type_text(base->typeof_type, "") : expr_text(base->typeof_expr);

        return (base->typeof_unqual ? "typeof_unqual(" : "typeof(") + operand + ")";
    }
    case TypeKind::Macro:
        return base->macro_text;  // as written, its arguments being C tokens (spec 2.4)
    case TypeKind::AtomicSpecifier:
        return "_Atomic(" + type_text(base->base, "") + ")";
    case TypeKind::Inferred:
    case TypeKind::Results:  // printed by function_base_text, which needs the function
    case TypeKind::Pointer:
    case TypeKind::Array:
    case TypeKind::Function:
        break;
    }

    return "";
}

/**
 * A base type as declaration specifiers; `float<4>` as C's vector type, `float<4,4>` as the prelude's struct, its
 * qualifiers outside (spec 7.11, 7.17).
 */
std::string base_type_text(const Type *base, int indent) {
    std::string quals = qualifiers_text(base->quals, Spelling::C);
    std::string text = unqualified_base_text(base, indent);

    if (base->kind == TypeKind::Inferred) {
        return quals.empty() ? "" : quals.substr(0, quals.size() - 1);
    }

    if (!base->columns.name.empty()) {
        // A matrix of `T` elements takes its element from the copy's argument (spec 7.17, 8.4).
        const TypeParam *param = base->kind == TypeKind::Named ? base->name.local.type_param : nullptr;
        BuiltinKind element = param != nullptr ? active_instances().type_argument(*param)->builtin : base->builtin;

        return quals + matrix_spelling(element, decimal_count(base->columns.name), decimal_count(base->lanes.name));
    }

    return quals + (base->lanes.name.empty() ? text : vector_spelling(text, decimal_count(base->lanes.name)));
}

} // namespace

/**
 * Build a declarator inside-out. Each derived layer wraps the text built so far: pointers prepend `*`, arrays and
 * functions append a suffix, and a pointer to an array or function needs parentheses to bind first.
 */
std::string declarator_text(const Type *type, const std::string &inner) {
    switch (type->kind) {
    case TypeKind::Pointer: {
        std::string attrs = attributes_text(type->attrs);
        std::string text = "*" + (attrs.empty() ? "" : attrs + " ") + qualifiers_text(type->quals, Spelling::C) + inner;
        bool needs_parens = type->base->kind == TypeKind::Array || type->base->kind == TypeKind::Function;

        return declarator_text(type->base, needs_parens ? "(" + text + ")" : text);
    }
    case TypeKind::Array: {
        std::string length = type->array_size != nullptr ? expr_text(type->array_size) : "";
        std::string size = type->computed_length ? "sizeof(" + computed_length_type(length) + ")" : length;
        std::string prefix = (type->array_static ? "static " : "") + qualifiers_text(type->array_quals, Spelling::C);

        return declarator_text(type->base, inner + "[" + prefix + size + "]");
    }
    case TypeKind::Function:
        return declarator_text(type->base, inner + "(" + params_text(type) + ")");
    case TypeKind::Builtin:
    case TypeKind::Named:
    case TypeKind::Tag:
    case TypeKind::Typeof:
    case TypeKind::Macro:
    case TypeKind::AtomicSpecifier:
    case TypeKind::Inferred:
    case TypeKind::Results:
        break;
    }

    return inner;
}

std::string type_text(const Type *type, const std::string &name) {
    std::string base = base_type_text(innermost(type), 0);
    std::string declarator = declarator_text(type, name);

    if (base.empty() || declarator.empty()) {
        return base + declarator;
    }

    return base + " " + declarator;
}

std::string typedef_ahead_text(const DeclGroup &group) {
    const TagDecl *tag = group.defined_tag();  // has no name, as Cove takes no typedef of a named definition (7.2)
    std::string type = tag != nullptr ? qualifiers_text(group.base->quals, Spelling::C) +
                                            std::string(tag_keyword(tag->kind)) + " " + tag_name_text(tag)
                                      : base_type_text(group.base, 0);

    return storage_text(group, false) + type + " " + named_declarator_text(*group.decls.front()) + ";";
}

std::string results_struct_type(const Decl &function) {
    // A copy of a generic function returns a struct of its own, named after the copy (spec 8.5).
    bool copy = function.sym != nullptr && function.sym->is_generic();

    return "struct " + (copy ? active_instances().printed_copy().c_name : decl_name(function)) + "__ret";
}

std::string results_struct_definition(const Decl &function) {
    const Type *base = function.group->base;

    if (base->kind != TypeKind::Results) {
        return "";
    }

    std::string out = results_struct_type(function) + " {";

    for (size_t i = 0; i < base->results.size(); i++) {
        out += " " + type_text(base->results[i], "_" + std::to_string(i)) + ";";
    }

    return out + " };";
}

std::string inline_copy_name(const Symbol &function, bool always) {
    return function.c_name + (always ? ALWAYS_INLINE_SUFFIX : "__inline__");
}

std::string function_head(const Decl &function, std::string_view specifiers, const std::string &name) {
    const DeclGroup &group = *function.group;
    std::string attrs = attributes_text(group.attrs);
    std::string declarator_attrs = attributes_text(function.attrs);

    return (attrs.empty() ? "" : attrs + " ") + std::string(specifiers) + function_base_text(function) + " " +
           declarator_text(function.type, name + (declarator_attrs.empty() ? "" : " " + declarator_attrs));
}

std::string inline_copy_head(const Decl &function, bool always) {
    return copy_attributes(always) + function_head(function, "static inline ", inline_copy_name(*function.sym, always));
}

std::string generic_copy_head(const Decl &function, const std::string &name, bool always) {
    std::string specifiers = always || function.group->is_inline ? "static inline " : "static ";

    return copy_attributes(always) + function_head(function, specifiers, name);
}

std::string va_variant_name(const Symbol &function) {
    // Generated names end in two underscores after a letter, which no Cove name or mangled symbol can (spec 7.4).
    return function.c_name + "__va__";
}

std::string va_variant_head(const Decl &function, std::string_view specifiers) {
    // function_head reads the group's attributes and the function's own parameter list, so it gets changed copies.
    DeclGroup group = *function.group;
    group.attrs = va_variant_attributes(group.attrs);
    Type type = *function.type;
    type.variadic = false;
    type.params.push_back(type.va_param);
    Attribute &unused = type.params.back().attrs.emplace_back();    // a body may never read it
    unused.name = unused.spelling = "maybe_unused";
    Decl variant = function;
    variant.group = &group;
    variant.type = &type;
    variant.attrs = va_variant_attributes(function.attrs);

    return function_head(variant, specifiers, va_variant_name(*function.sym));
}

std::string function_base_text(const Decl &function) {
    const Type *base = function.group->base;

    if (base->kind == TypeKind::Results) {
        return qualifiers_text(base->quals, Spelling::C) + results_struct_type(function);
    }

    // In a copy, a result `T` whose argument is qualified (`const Point`) would have a qualified return type, which C
    // ignores and warns about (C23 6.7.7.4); typeof_unqual drops the qualifiers.
    const TypeParam *param = base->kind == TypeKind::Named ? base->name.local.type_param : nullptr;
    const SemType *argument = param != nullptr ? active_instances().type_argument(*param) : nullptr;

    if (function.type->base == base && argument != nullptr && argument->quals != 0) {
        return "typeof_unqual(" + base_type_text(base, 0) + ")";
    }

    return base_type_text(base, 0);
}

std::string storage_text(const DeclGroup &group, bool with_inline) {
    std::string attrs = attributes_text(group.attrs);

    return (attrs.empty() ? "" : attrs + " ") + storage_specifiers(group, with_inline);
}

std::string storage_specifiers(const DeclGroup &group, bool with_inline) {
    std::string out;

    // A static that a test file reaches has external linkage, and as in an exported function no `inline` (spec 7.9).
    const Symbol *sym = group.decls.empty() ? nullptr : group.decls.front()->sym;
    bool reached = sym != nullptr && sym->is_reached;
    out += (group.storage & STORAGE_TYPEDEF) != 0 ? "typedef " : "";
    out += (group.storage & STORAGE_EXTERN) != 0 ? "extern " : "";
    out += (group.storage & STORAGE_STATIC) != 0 && !reached ? "static " : "";
    out += (group.storage & STORAGE_THREAD_LOCAL) != 0 ? "thread_local " : "";
    out += (group.storage & STORAGE_AUTO) != 0 ? "auto " : "";
    out += (group.storage & STORAGE_CONSTEXPR) != 0 ? "constexpr " : "";
    out += group.is_inline && with_inline && !reached ? "inline " : "";

    if (group.align_type != nullptr || group.align_expr != nullptr) {
        std::string operand = group.align_type != nullptr ? type_text(group.align_type, "") : expr_text(group.align_expr);
        out += "alignas(" + operand + ") ";
    }

    return out;
}

namespace {

/**
 * The macros each x86-64 level adds to the level below it, as `clang-20 -march=x86-64-vN -dM -E` adds them to
 * `-march=x86-64`; the build's flags enable a level when they define its macros and those of the levels before it.
 */
constexpr std::array<std::pair<std::string_view, std::string_view>, 3> LEVEL_MACROS = {{
    {"x86-64-v2", "__CRC32__ __GCC_HAVE_SYNC_COMPARE_AND_SWAP_16 __LAHF_SAHF__ __POPCNT__ __SSE3__ __SSE4_1__ "
                  "__SSE4_2__ __SSSE3__"},
    {"x86-64-v3", "__AVX__ __AVX2__ __BMI__ __BMI2__ __F16C__ __FMA__ __LZCNT__ __MOVBE__ __XSAVE__"},
    {"x86-64-v4", "__AVX512BW__ __AVX512CD__ __AVX512DQ__ __AVX512F__ __AVX512VL__"},
}};

/** The macros, separated by spaces, the build's flags define when they enable `name`, a feature or a level. */
std::string cpu_name_macros(const std::string &name) {
    std::string macros;

    for (auto [level, added] : LEVEL_MACROS) {
        macros += std::string(macros.empty() ? "" : " ") + std::string(added);

        if (level == name) {
            return macros;
        }
    }

    // A feature's macro is its name in capitals, `.` written `_`: `sse4.1` gives `__SSE4_1__`.
    std::string macro = "__";

    for (char c : name) {
        macro += c == '.' ? '_' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }

    return macro + "__";
}

} // namespace

CpuSetText cpu_set_text(const std::string &set) {
    std::string target;
    std::string test;
    std::string enabled;

    for (auto part : std::views::split(set, ',')) {
        std::string name(part.begin(), part.end());
        // `gnu::target` takes a level as an `arch=`.
        bool level = std::ranges::any_of(LEVEL_MACROS, [&](const auto &row) { return row.first == name; });
        target += (target.empty() ? "" : ",") + (level ? "arch=" + name : name);
        test += std::string(test.empty() ? "" : " && ") + "__builtin_cpu_supports(\"" + name + "\")";

        for (auto macro : std::views::split(cpu_name_macros(name), ' ')) {
            enabled += (enabled.empty() ? "" : " && ") + ("defined(" + std::string(macro.begin(), macro.end()) + ")");
        }
    }

    return {"gnu::target(\"" + target + "\")", test,
            "defined(__x86_64__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(" + enabled + ")"};
}

std::string cpu_copy_name(const Decl &function, size_t set, bool header_copy) {
    std::string part = set < function.cpu_sets.size() ? "_" + function.cpu_sets[set] : "";
    std::ranges::replace_if(part, [](char c) { return c == ',' || c == '.' || c == '-'; }, '_');

    // Generated names end in two underscores after a letter or digit, which no Cove name or mangled symbol can (spec
    // 7.4).
    return decl_name(function) + "__cpu" + part + (header_copy ? "__inline__" : "__");
}

std::optional<size_t> cpu_direct_set(const Decl &callee) {
    const Instances &instances = active_instances();

    if (instances.cpu_function == nullptr || callee.cpu_sets.empty()) {
        return std::nullopt;
    }

    const std::vector<std::string> &mine = instances.cpu_function->cpu_sets;
    const std::vector<std::string> &theirs = callee.cpu_sets;
    size_t k = instances.cpu_set;
    auto found = k == mine.size() ? theirs.end() : std::ranges::find(theirs, mine[k]);

    if (k < mine.size() && found == theirs.end()) {
        return std::nullopt;    // the callee has no copy for the caller's set
    }

    // Each set the callee's chooser tests before set j, the caller's chooser tested before set k and found missing.
    auto j = static_cast<size_t>(found - theirs.begin());
    auto before = std::span(mine).first(k);
    bool sure = std::ranges::all_of(std::span(theirs).first(j), [&](const std::string &set) {
        return std::ranges::find(before, set) != before.end();
    });

    return sure ? std::optional(j) : std::nullopt;
}

std::string expr_text(const Expr *expr) {
    return expr->converted_from != nullptr ? converted_slice_text(expr, unconverted_text(expr), false)
                                           : unconverted_text(expr);
}

namespace {

/**
 * True if `literal`, a floating literal without the suffix `f`, has become a `T` whose argument in the copy being
 * printed is `float`, so that it computes in `float`, as a `float` function's `0.5f` does (spec 8.4).
 */
bool float_copy_literal(const Expr *literal) {
    const SemType *type = literal->sem->kind == SemKind::Param ? active_instances().substituted(literal->sem) : nullptr;
    bool narrow = type != nullptr && type->kind == SemKind::Builtin && type->builtin == BuiltinKind::Float;

    // A hexadecimal floating literal ends in its decimal exponent, so a last `f` is a suffix in either base.
    return narrow && !literal->text.ends_with('f') && !literal->text.ends_with('F');
}

/**
 * `text`, the C of the operator `expr`, converted to `expr`'s type where that is a type parameter whose argument in the
 * copy being printed C promotes, such as `uint8_t` or an enum, so that the result is a `T` as Cove types it (spec 8.8).
 */
std::string operator_result_text(const Expr *expr, const std::string &text) {
    if (expr->sem == nullptr || expr->sem->kind != SemKind::Param) {
        return text;
    }

    Instances &instances = active_instances();

    return instances.promotes(expr->sem) ? "(" + instances.spelled_type(expr->sem) + ")(" + text + ")" : text;
}

} // namespace

/** An expression as written, before any conversion to std::slice's `Slice` (expr_text, spec 7.14). */
std::string unconverted_text(const Expr *expr) {
    std::string mark = line_mark(expr->loc);  // before a leaf or prefix form, else before the operator

    switch (expr->kind) {
    case ExprKind::Name:
        // `__func__` and gcc's names give the Cove function's name (spec 7.4).
        return mark + (expr->in_function != nullptr ? c_string(expr->in_function->name.name)
                                                    : leaf_text(expr, use_text(expr->name)));
    case ExprKind::FloatLiteral:
        return mark + expr->text + (float_copy_literal(expr) ? "f" : "");
    case ExprKind::IntLiteral:
    case ExprKind::CharLiteral:
    case ExprKind::BoolLiteral:
    case ExprKind::NullptrLiteral:
        return mark + expr->text;
    case ExprKind::StringLiteral:
        return mark + (expr->str_literal != nullptr ? str_literal_text(expr, false) : literal_text(*expr));
    case ExprKind::Paren:
        return mark + "(" + expr_text(expr->lhs) + ")";
    case ExprKind::Unary:
        return mark + unary_text(expr);
    case ExprKind::PostIncDec:
        return expr_text(expr->lhs) + expr->op;
    case ExprKind::Binary:
        return operator_result_text(expr, binary_text(expr));
    case ExprKind::Assign:
        return holds(expr, VALUE_TEMPORARY)
                   ? swizzle_write_text(expr)
                   : expr_text(expr->lhs) + " " + mark + expr->op + " " + expr_text(expr->rhs);
    case ExprKind::Conditional:
        return operator_result_text(expr, expr_text(expr->cond) + " " + mark + "? " + expr_text(expr->lhs) + " : " +
                                              expr_text(expr->rhs));
    case ExprKind::Comma:
        return expr_text(expr->lhs) + ", " + expr_text(expr->rhs);
    case ExprKind::Call:
        return call_text(expr);
    case ExprKind::Index:  // a matrix's column is in its struct's array `c` (spec 7.17)
        return expr_text(expr->lhs) + (is_matrix(expr->lhs) ? ".c" : "") + mark + "[" + expr_text(expr->rhs) + "]";
    case ExprKind::Member:
        return member_text(expr);
    case ExprKind::Cast:
        return mark + "(" + type_text(expr->type, "") + ")" + expr_text(expr->lhs);
    case ExprKind::CompoundLiteral:
        return mark + "(" + type_text(expr->type, "") + ")" + initializer_text(expr->init);
    case ExprKind::SizeofExpr:
        return mark + "sizeof " + expr_text(expr->lhs);
    case ExprKind::SizeofType:
        return mark + "sizeof(" + type_text(expr->type, "") + ")";
    case ExprKind::AlignofType:
        return mark + "alignof(" + type_text(expr->type, "") + ")";
    case ExprKind::TypeArg:
        return mark + type_text(expr->type, "");
    case ExprKind::MacroTokens:
        return expr->macro_arg_text;
    case ExprKind::Coalesce:
        return operator_result_text(expr, coalesce_text(expr));
    case ExprKind::Chain:
        // A chain under `??` or `&` never gets here, because its parent prints it.
        return expr->any_chain_value ? chain_text(expr, "(void)", "(void)0") : chain_text(expr, "", "nullptr");
    }

    return "";
}

std::string temporary_declarations(const std::vector<const Expr *> &exprs) {
    std::string out;

    for (const Expr *expr : exprs) {
        // A vector operation's, each declared with its type spelled (spec 7.11).
        for (size_t level = 0; level < expr->temporary_types.size(); level++) {
            const SemType *type = expr->temporary_types[level];

            if (type != nullptr) {
                std::string name = temporary_name(expr, static_cast<int>(level));
                out += "[[maybe_unused]] " + active_instances().spelled_type(type) + " " + name + "; ";
            }
        }

        if (!expr->temporary_types.empty()) {
            continue;
        }

        if (expr->kind == ExprKind::Coalesce) {
            out += temporary_declaration(coalesce_value(expr), temporary_name(expr, 0));

            continue;
        }

        for (int level = 1; level <= expr->auto_derefs; level++) {
            out += temporary_declaration(level_value(expr, level), temporary_name(expr, level));
        }
    }

    return out;
}

namespace {

std::string initializer_text(const Initializer *init) {
    if (!init->is_list) {
        const Expr *value = init->expr;

        return value->str_literal != nullptr      ? str_literal_text(value, true)
               : value->converted_from != nullptr ? converted_slice_text(value, unconverted_text(value), true)
                                                  : expr_text(value);
    }

    std::string out = init->columns ? "{{" : "{";    // a matrix's columns are in its struct's array (spec 7.17)
    std::string prefixes;    // the assignments to spread items' temporaries, before the list (spec 7.11)
    bool spread = false;

    for (size_t i = 0; i < init->items.size(); i++) {
        const InitItem &item = init->items[i];
        out += i > 0 ? ", " : "";

        for (const Designator &designator : item.designators) {
            out += designator_text(designator);
        }

        out += item.designators.empty() ? "" : " = ";
        bool positional = !item.value->is_list && item.designators.empty();

        if (init->spread_type != nullptr && positional && item.value->expr->sem->kind == SemKind::Vector) {
            Lanes lanes = vector_lanes(item.value->expr);
            prefixes += lanes.prefix.empty() ? "" : lanes.prefix + ", ";
            out += comma_list(lanes.elements);
            spread = true;
        } else {
            out += initializer_text(item.value);
        }
    }

    // C leaves the order of a list's items unspecified (C23 6.7.11), so temporaries are assigned before it, and a
    // spread list inside a macro's argument is one expression in parentheses (C23 6.10.5).
    if (prefixes.empty() && !(spread && active_instances().in_macro_argument)) {
        return out + (init->columns ? "}}" : "}");
    }

    return "(" + prefixes + "(" + active_instances().spelled_type(init->spread_type) + ")" + out + "})";
}

} // namespace

std::string group_text(const DeclGroup &group, int indent) {
    if (group.kind == GroupKind::Directive) {
        return group.directive;
    }

    if (group.kind == GroupKind::StaticAssert) {
        return static_assert_text(group);
    }

    std::string out = storage_text(group) + base_type_text(group.base, indent);

    for (size_t i = 0; i < group.decls.size(); i++) {
        std::string entry = declarator_entry_text(group.decls[i]);
        out += (i > 0 ? ", " : (out.empty() || entry.empty() ? "" : " ")) + entry;
    }

    return out + ";";
}

} // namespace cove
