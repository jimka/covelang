// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <charconv>

#include "backend/c_printer.h"
#include "backend/instances.h"
#include "program.h"
#include "sema/impls.h"
#include "sema/symbols.h"

namespace cove {

namespace {

/** The start of a line mark: a raw newline, which no C token holds, then a byte no C source holds. */
constexpr std::string_view MARK_START = "\n\x01";

/**
 * The start of a forward mark, a line mark inside a macro call (forward_marks): padded forwards like a line mark, but
 * never written as a `#line`, which C leaves undefined in a macro's arguments (C23 6.10.5p11).
 */
constexpr std::string_view FORWARD_MARK_START = "\n\x02";

/** The end of a line mark or forward mark, after the mark's line number. */
constexpr char MARK_END = '\x01';

/** Where the next line mark or forward mark of `text` starts, or npos; both kinds have the same length. */
size_t next_mark(std::string_view text) {
    for (size_t at = text.find('\n'); at != std::string_view::npos; at = text.find('\n', at + 1)) {
        if (text.substr(at).starts_with(MARK_START) || text.substr(at).starts_with(FORWARD_MARK_START)) {
            return at;
        }
    }

    return std::string_view::npos;
}

/** Escape a path for use inside a `#line` string. */
std::string escape_path(const std::string &path) {
    std::string out;

    for (char c : path) {
        if (c == '\\' || c == '"') {
            out += '\\';
        }

        out += c;
    }

    return out;
}

/**
 * The temporary holding a call's results in a lowered `return` (spec 7.4). Generated names end in exactly two
 * underscores after a letter or digit, which no Cove identifier or mangled symbol can (spec 3.6).
 */
constexpr const char *RESULTS_TEMPORARY = "cove_r__";

/** The temporary for value `i` of a lowered `return a, b;` (spec 7.4). */
std::string value_temporary(size_t i) {
    return "cove_v" + std::to_string(i) + "__";
}

/** The temporary of a destructuring, named after its line and column so two in one block differ. */
std::string destructuring_temporary(const Stmt *stmt) {
    return "cove_r" + std::to_string(stmt->loc.line()) + "_" + std::to_string(stmt->loc.col()) + "__";
}

/**
 * The variable of typed discard `i` of a destructuring, `cove_r<line>_<col>_<i>__`, which the C compiler checks and
 * drops (spec 7.4). Like every generated name it ends in two underscores after a digit.
 */
std::string discard_variable(const Stmt *stmt, size_t i) {
    return "cove_r" + std::to_string(stmt->loc.line()) + "_" + std::to_string(stmt->loc.col()) + "_" +
           std::to_string(i) + "__";
}

/** `return (struct f__ret){ cove_r__._0, … };`: the results temporary's values in `function`'s struct (spec 7.4). */
std::string returned_results(const Decl &function) {
    std::string fields;

    for (size_t i = 0; i < function.group->base->results.size(); i++) {
        fields += (i > 0 ? ", " : "") + std::string(RESULTS_TEMPORARY) + "._" + std::to_string(i);
    }

    return "return (" + results_struct_type(function) + "){ " + fields + " };";
}

/**
 * The two parts of a `return` in a function with a return type list (spec 7.4): the declarations of its temporaries,
 * `T0 v0 = a; …` or `auto t = f(); `, and `return (struct f__ret){ v0, … };`.
 *
 * Each value initializes a temporary of its element type, which converts it as if by assignment (C23 6.7.11), as
 * `return` converts to a function's return type (C23 6.8.7.5); the declarations run in order, so the values are
 * evaluated left to right. A forwarded call has the callee's struct type, which `auto` keeps without conversion.
 */
std::pair<std::string, std::string> results_return_parts(const Stmt *stmt) {
    std::string out;
    std::string fields;
    const std::vector<Type *> &types = stmt->rare->results_function->group->base->results;

    if (stmt->expr->kind != ExprKind::Comma) {
        out = std::string("auto ") + RESULTS_TEMPORARY + " = " + expr_text(stmt->expr) + "; ";

        return {out, returned_results(*stmt->rare->results_function)};
    }

    std::vector<Expr *> values = comma_operands(stmt->expr);

    for (size_t i = 0; i < values.size(); i++) {
        out += type_text(types[i], value_temporary(i)) + " = " + expr_text(values[i]) + "; ";
        fields += (i > 0 ? ", " : "") + value_temporary(i);
    }

    return {out, "return (" + results_struct_type(*stmt->rare->results_function) + "){ " + fields + " };"};
}

/**
 * Value `i` of the call's results in `temporary`, read through slice_union_text where `target`, its target's type, is
 * another slice type, one with qualifiers added (spec 7.14).
 */
std::string destructured_text(const Expr *call, size_t i, const SemType *target, const std::string &temporary) {
    const SemType *value = call->sem->results[i];
    std::string text = temporary + "._" + std::to_string(i);
    // The checker's rule for a destructured slice (Checker::convert_destructured): an element with qualifiers added.
    bool other_slice = adds_qualifiers(slice_element(value), slice_element(target)) && !same_type(value, target);

    return other_slice ? slice_union_text(value, target, text) : text;
}

/**
 * `auto t = f(); int n = t._0; …` for a destructuring declaration, unbraced so its names stay in scope, a typed discard
 * as a `[[maybe_unused]]` variable of a generated name (spec 7.4).
 */
std::string destructuring_declaration_text(const Stmt *stmt) {
    std::string temporary = destructuring_temporary(stmt);
    std::string out = "auto " + temporary + " = " + expr_text(stmt->expr) + ";";

    for (size_t i = 0; i < stmt->elements.size(); i++) {
        if (stmt->elements[i] == nullptr) {
            continue;
        }

        const Decl *decl = stmt->elements[i]->decl;
        bool discards = is_typed_discard(*stmt->elements[i]);
        std::string name = discards ? discard_variable(stmt, i) : decl_name(*decl);
        std::string value = destructured_text(stmt->expr, i, decl->sem, temporary);
        out += std::string(discards ? " [[maybe_unused]] " : " ") + type_text(decl->type, name) + " = " + value + ";";
    }

    return out;
}

/**
 * `auto t = f(); a = t._0; …` for a destructuring assignment, or `(void)f();` if every target is `_` (spec 7.4);
 * `emit_statement` adds braces where the statement is not a block item.
 */
std::string destructuring_assignment_text(const Stmt *stmt) {
    std::vector<Expr *> targets = comma_operands(stmt->expr);
    const Expr *call = targets.back()->rhs;
    targets.back() = targets.back()->lhs;
    std::string temporary = destructuring_temporary(stmt);
    std::string assignments;

    for (size_t i = 0; i < targets.size(); i++) {
        if (is_discard(targets[i])) {
            continue;
        }

        // `a = b, c = f();` has the target `a = b`, which C must reject rather than read as `a = (b = …)`.
        std::string target = expr_text(targets[i]);
        target = targets[i]->kind == ExprKind::Assign ? "(" + target + ")" : target;
        assignments += " " + target + " = " + destructured_text(call, i, targets[i]->sem, temporary) + ";";
    }

    if (assignments.empty()) {
        return "(void)" + expr_text(call) + ";";
    }

    return "auto " + temporary + " = " + expr_text(call) + ";" + assignments;
}

void emit_statement_body(CWriter &out, const Stmt *stmt, int indent);
void emit_statement(CWriter &out, const Stmt *stmt, int indent, bool block_item = false);
std::string for_init_text(const Stmt *init);

/**
 * True for a `for` whose first clause declares, as a macro call may, while its condition or increment needs temporaries:
 * the declaration moves before them, so their `typeof` sees its name (spec 7.4).
 */
bool moves_for_declaration(const Stmt *stmt) {
    return stmt->kind == StmtKind::For && stmt->init != nullptr && !stmt->temporaries.empty() &&
           (stmt->init->kind == StmtKind::Decl || !stmt->init->rare->declared.empty());
}

/**
 * The declarations a statement needs before it (spec 7.4): a `for` declaration's temporaries, the declaration when it
 * moves, then the statement's own temporaries.
 */
std::string statement_temporaries(const Stmt *stmt) {
    std::string out = stmt->init != nullptr ? temporary_declarations(stmt->init->temporaries) : "";
    out += moves_for_declaration(stmt) ? for_init_text(stmt->init) + " " : "";

    return out + temporary_declarations(stmt->temporaries);
}

/**
 * True for a statement that declares something before itself (spec 7.4): temporaries of `??` and `?.`, or a
 * destructuring assignment's call result; and for a macro's loop, whose expansion may (spec 2.4).
 */
bool declares_first(const Stmt *stmt) {
    return stmt->destructures || stmt->heads_loop || !statement_temporaries(stmt).empty();
}

/**
 * The two parts of a lowered jump (spec 7.4, 7.12): what holds its value before deferred statements run, and the jump
 * itself.
 */
std::pair<std::string, std::string> exit_parts(const Stmt *stmt) {
    if (stmt->kind == StmtKind::Break || stmt->kind == StmtKind::Continue) {
        return {"", stmt->kind == StmtKind::Break ? "break;" : "continue;"};
    }

    if (stmt->kind == StmtKind::Goto) {
        return {"", "goto " + stmt->rare->label.name + ";"};
    }

    if (stmt->rare->results_function != nullptr) {
        return results_return_parts(stmt);
    }

    if (stmt->expr == nullptr || stmt->defers.empty()) {
        return {"", stmt->expr == nullptr ? "return;" : "return " + expr_text(stmt->expr) + ";"};
    }

    const Decl &function = *stmt->rare->function;

    if (function.returns_void) {
        return {expr_text(stmt->expr) + ";", "return;"};
    }

    // Initialization converts as `return` does (C23 6.7.11, 6.8.7.5), before the deferred statements run.
    std::string temporary = function_base_text(function) + " " + declarator_text(function.type->base, RESULTS_TEMPORARY);

    return {temporary + " = " + expr_text(stmt->expr) + ";", std::string("return ") + RESULTS_TEMPORARY + ";"};
}

/** Emit a jump; with deferred statements to run, its value first, then a copy of each, then the jump (spec 7.12). */
void emit_exit(CWriter &out, const Stmt *stmt, int indent) {
    auto [value, jump] = exit_parts(stmt);

    if (stmt->defers.empty()) {
        // A multi-value return keeps its braces when nothing runs before it (spec 7.4).
        out.write((stmt->rare->results_function != nullptr ? "{ " + value + jump + " }" : value + jump) + "\n");

        return;
    }

    out.write(value + "\n");

    for (const Stmt *deferred : stmt->defers) {
        emit_statement(out, deferred->body, indent + 1);
    }

    out.sync(stmt->loc);
    out.write(pad(indent + 1) + jump + "\n");
}

/**
 * Emit a compound statement whose `{` continues the current line, followed on that line by `first`, and preceded on the
 * line of its `}` by `last`.
 */
void emit_compound(CWriter &out, const Stmt *stmt, int indent, const std::string &first = "",
                   const std::string &last = "") {
    out.write("{" + first + "\n");

    for (const Stmt *item : stmt->items) {
        emit_statement(out, item, indent + 1, true);
    }

    for (const Stmt *deferred : stmt->defers) {
        emit_statement(out, deferred->body, indent + 1);
    }

    out.sync(stmt->end_loc);
    out.write(pad(indent) + last + "}\n");
}

/** Emit the body of a control statement: inline if it is a block, otherwise indented on the next line. */
void emit_statement_body(CWriter &out, const Stmt *stmt, int indent) {
    if (stmt->kind == StmtKind::Compound && stmt->attrs.empty()) {
        emit_compound(out, stmt, indent);

        return;
    }

    out.write("\n");
    emit_statement(out, stmt, indent + 1);
}

/**
 * Emit a label (`case`, `default` or a named label) and what follows it.
 *
 * A label directly before a declaration or a closing brace is C23 only, so those get a null statement after the
 * label to stay valid for older C compilers, and so does a block item's label before a statement that declares
 * something first; elsewhere the label's statement is the braced one, so a control statement keeps it as its body.
 */
void emit_labeled(CWriter &out, const std::string &label, const Stmt *body, int indent, bool block_item) {
    if (body == nullptr || body->kind == StmtKind::Decl || body->kind == StmtKind::Destructure ||
        (block_item && declares_first(body))) {
        out.write(label + " ;\n");

        if (body != nullptr) {
            emit_statement(out, body, indent, true);
        }

        return;
    }

    out.write(label + "\n");
    emit_statement(out, body, indent + 1, block_item);
}

std::string for_init_text(const Stmt *init) {
    if (init == nullptr) {
        return ";";
    }

    if (init->kind == StmtKind::Decl) {
        return group_text(*init->decl, 0);
    }

    return expr_text(init->expr) + ";";
}

void emit_if(CWriter &out, const Stmt *stmt, int indent) {
    out.write("if (" + expr_text(stmt->expr) + ") ");
    emit_statement_body(out, stmt->body, indent);

    if (stmt->else_body == nullptr) {
        return;
    }

    out.sync(stmt->else_body->loc);
    out.write(pad(indent) + "else ");

    if (stmt->else_body->kind == StmtKind::If && stmt->else_body->attrs.empty() &&
        stmt->else_body->temporaries.empty()) {
        emit_if(out, stmt->else_body, indent);
    } else {
        emit_statement_body(out, stmt->else_body, indent);
    }
}

void emit_loop(CWriter &out, const Stmt *stmt, int indent) {
    if (stmt->kind == StmtKind::While) {
        out.write("while (" + expr_text(stmt->expr) + ") ");
        emit_statement_body(out, stmt->body, indent);
    } else if (stmt->kind == StmtKind::DoWhile) {
        out.write("do ");
        emit_statement_body(out, stmt->body, indent);
        out.sync(stmt->end_loc);
        out.write(pad(indent) + "while (" + expr_text(stmt->expr) + ");\n");
    } else {
        std::string cond = stmt->expr != nullptr ? " " + expr_text(stmt->expr) : "";
        std::string inc = stmt->inc != nullptr ? " " + expr_text(stmt->inc) : "";
        std::string init = moves_for_declaration(stmt) ? ";" : for_init_text(stmt->init);
        out.write(stmt->heads_loop ? expr_text(stmt->init->expr) + " " : "for (" + init + cond + ";" + inc + ") ");
        emit_statement_body(out, stmt->body, indent);
    }
}

/**
 * Emit one statement, starting at the beginning of a line. A `block_item` is a statement of a block, which may be
 * preceded by declarations.
 */
void emit_statement(CWriter &out, const Stmt *stmt, int indent, bool block_item) {
    if (stmt->kind == StmtKind::Decl && stmt->decl->kind == GroupKind::Directive) {
        out.sync(stmt->loc);
        out.write(stmt->decl->directive + "\n");
        out.forget();

        return;
    }

    if (stmt->kind == StmtKind::Defer) {
        return;  // a deferred statement prints at each exit of its scope (spec 7.12)
    }

    std::string attrs = attributes_text(stmt->attrs);
    std::string temporaries = statement_temporaries(stmt);

    // A declaration's names stay in scope, and so does a compound literal in an expression statement, which lives to
    // the end of its block (C23 6.5.3.6), so a block item declares its temporaries and a destructuring assignment's
    // result unbraced, as is a loop macro, which may declare names. Other statements are wrapped in braces with them.
    bool braced = (declares_first(stmt) && stmt->kind != StmtKind::Decl && stmt->kind != StmtKind::Destructure &&
                   !(block_item && (stmt->kind == StmtKind::Expr || stmt->heads_loop))) ||
                  (stmt->kind != StmtKind::Compound && !stmt->defers.empty());  // a jump runs deferred statements first
    out.sync(stmt->loc);
    out.write(pad(indent) + (braced ? "{ " : "") + temporaries + (attrs.empty() ? "" : attrs + " "));

    switch (stmt->kind) {
    case StmtKind::Compound:
        emit_compound(out, stmt, indent);
        break;
    case StmtKind::If:
        emit_if(out, stmt, indent);
        break;
    case StmtKind::While:
    case StmtKind::DoWhile:
    case StmtKind::For:
        emit_loop(out, stmt, indent);
        break;
    case StmtKind::Switch:
        out.write("switch (" + expr_text(stmt->expr) + ") ");
        emit_statement_body(out, stmt->body, indent);
        break;
    case StmtKind::Case:
        emit_labeled(out, "case " + expr_text(stmt->expr) + ":", stmt->body, indent, block_item);
        break;
    case StmtKind::Default:
        emit_labeled(out, "default:", stmt->body, indent, block_item);
        break;
    case StmtKind::Label:
        emit_labeled(out, stmt->rare->label.name + ":", stmt->body, indent, block_item);
        break;
    case StmtKind::Expr:
        out.write((stmt->destructures ? destructuring_assignment_text(stmt) : expr_text(stmt->expr) + ";") + "\n");
        break;
    case StmtKind::Decl:
        out.write(group_text(*stmt->decl, indent) + "\n");
        break;
    case StmtKind::Destructure:
        out.write(destructuring_declaration_text(stmt) + "\n");
        break;
    case StmtKind::Break:
    case StmtKind::Continue:
    case StmtKind::Goto:
    case StmtKind::Return:
        emit_exit(out, stmt, indent);
        break;
    case StmtKind::Defer:
        break;
    case StmtKind::Null:
        out.write(";\n");
        break;
    }

    if (braced) {
        out.write(pad(indent) + "}\n");
    }
}

} // namespace

std::string line_mark(const Loc &loc) {
    return loc.file == nullptr ? "" : std::string(MARK_START) + std::to_string(loc.line()) + MARK_END;
}

std::string forward_marks(std::string text) {
    for (size_t mark = text.find(MARK_START); mark != std::string::npos; mark = text.find(MARK_START, mark)) {
        text.replace(mark, MARK_START.size(), FORWARD_MARK_START);
    }

    return text;
}

std::string without_marks(std::string_view text) {
    std::string out;

    for (size_t mark = next_mark(text); mark != std::string_view::npos; mark = next_mark(text)) {
        out += text.substr(0, mark);
        text.remove_prefix(text.find(MARK_END, mark + MARK_START.size()) + 1);
    }

    return out + std::string(text);
}

void CWriter::write(std::string_view text) {
    while (true) {
        size_t mark = next_mark(text);
        std::string_view plain = text.substr(0, mark);
        _line += static_cast<uint32_t>(std::ranges::count(plain, '\n'));
        _out += plain;

        if (mark == std::string_view::npos) {
            return;
        }

        bool forward_only = text.substr(mark).starts_with(FORWARD_MARK_START);
        text.remove_prefix(mark + MARK_START.size());
        uint32_t line = 0;
        const char *digits_end = std::from_chars(text.data(), text.data() + text.size(), line).ptr;
        text.remove_prefix(static_cast<size_t>(digits_end - text.data()) + 1);  // the line number and MARK_END

        // Forwards by newlines, which may stand between any two tokens; backwards by a `#line`, except inside a macro
        // call, where C leaves a directive undefined, so a forward mark only moves forwards.
        if (_file != nullptr && line > _line) {
            _out.append(line - _line, '\n');
            _line = line;
        } else if (_file != nullptr && line < _line && !forward_only) {
            _out += (_out.ends_with('\n') ? "#line " : "\n#line ") + std::to_string(line) + " \"" +
                    escape_path(_file->path) + "\"\n";
            _line = line;
        }
    }
}

void CWriter::sync(const Loc &loc) {
    if (loc.file == nullptr || (loc.file == _file && loc.line() == _line)) {
        return;
    }

    _out += "#line " + std::to_string(loc.line()) + " \"" + escape_path(loc.file->path) + "\"\n";
    _file = loc.file;
    _line = loc.line();
}

void CWriter::forget() {
    _file = nullptr;
}

const std::string &CWriter::text() const {
    return _out;
}

std::string forwarded_return_text(const Decl &function, const std::string &callee) {
    std::string arguments;

    for (const Param &param : function.type->params) {
        arguments += (arguments.empty() ? "" : ", ") + param.name.name;
    }

    std::string call = callee + "(" + arguments + ")";

    if (function.group->base->kind == TypeKind::Results) {
        return std::string("auto ") + RESULTS_TEMPORARY + " = " + call + "; " + returned_results(function);
    }

    return function.returns_void ? call + "; return;" : "return " + call + ";";
}

namespace {

/** `<int, double>`: the arguments the copy being printed binds to `params`; empty for none. */
std::string arguments_text(const std::vector<TypeParam> *params) {
    std::string text;

    for (size_t i = 0; params != nullptr && i < params->size(); i++) {
        text += (i == 0 ? "<" : ", ") + describe_type(active_instances().type_argument((*params)[i]));
    }

    return text.empty() ? "" : text + ">";
}

/**
 * The Cove name of `function` with the arguments of the copy being printed: its module, its impl's type with the
 * impl's arguments and its trait, its name, its own arguments (`std::list::List<int>::push`, `geo::Point::Area::area`).
 */
std::string cove_function_name(const Symbol &function) {
    const ImplInfo *impl = function.impl;
    std::string scope = function.module->name + "::";

    if (impl != nullptr) {
        std::string type = function.impl_type_params() != nullptr
                               ? describe_type(active_instances().copy_impl_type(*impl->decl))
                               : impl->type->name;
        scope += without_keyword(type) + "::" + (impl->trait != nullptr ? impl->trait->name + "::" : "");
    }

    return scope + function.name + arguments_text(function.type_params());
}

} // namespace

void note_function_name(const Decl &function, const std::string &c_name) {
    if (function.sym != nullptr) {
        active_instances().debug_names.push_back({"function", c_name, cove_function_name(*function.sym),
                                                  std::to_string(function.group->loc.line())});
    }
}

void emit_function_definition(CWriter &out, const Decl &function, const std::string &head, const std::string &c_name) {
    note_function_name(function, c_name);
    out.sync(function.group->loc);
    out.write(head + " ");

    // Reaching the `}` of main returns 0, which its renamed copy in a test build and its `[[cpu]]` copies keep (C23
    // 5.1.2.3.4, spec 7.9, 7.18).
    bool main_copy = function.sym != nullptr &&
                     (function.sym->was_main || (function.sym->c_name == "main" && c_name != "main"));
    std::string last = main_copy ? "return 0; " : "";
    emit_compound(out, function.body, 0, hook_prologue(function), last);
}

} // namespace cove
