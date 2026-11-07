#include "backend/c_printer.h"

namespace cove {

namespace {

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

void emit_statement_body(CWriter &out, const Stmt *stmt, int indent);

/** Emit a compound statement whose `{` continues the current line. */
void emit_compound(CWriter &out, const Stmt *stmt, int indent) {
    out.write("{\n");

    for (const Stmt *item : stmt->items) {
        emit_statement(out, item, indent + 1);
    }

    out.sync(stmt->end_loc);
    out.write(pad(indent) + "}\n");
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
 * label to stay valid for older C compilers.
 */
void emit_labeled(CWriter &out, const std::string &label, const Stmt *body, int indent) {
    if (body == nullptr || body->kind == StmtKind::Decl) {
        out.write(label + " ;\n");

        if (body != nullptr) {
            emit_statement(out, body, indent);
        }

        return;
    }

    out.write(label + "\n");
    emit_statement(out, body, indent + 1);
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

    out.write(pad(indent) + "else ");

    if (stmt->else_body->kind == StmtKind::If && stmt->else_body->attrs.empty()) {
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
        out.write(pad(indent) + "while (" + expr_text(stmt->expr) + ");\n");
    } else {
        std::string cond = stmt->expr != nullptr ? " " + expr_text(stmt->expr) : "";
        std::string inc = stmt->inc != nullptr ? " " + expr_text(stmt->inc) : "";
        out.write("for (" + for_init_text(stmt->init) + cond + ";" + inc + ") ");
        emit_statement_body(out, stmt->body, indent);
    }
}

/** Emit statements that fit on one line. */
void emit_simple(CWriter &out, const Stmt *stmt, int indent) {
    switch (stmt->kind) {
    case StmtKind::Expr:
        out.write(expr_text(stmt->expr) + ";\n");
        break;
    case StmtKind::Decl:
        out.write(group_text(*stmt->decl, indent) + "\n");
        break;
    case StmtKind::Break:
        out.write("break;\n");
        break;
    case StmtKind::Continue:
        out.write("continue;\n");
        break;
    case StmtKind::Goto:
        out.write("goto " + stmt->label.name + ";\n");
        break;
    case StmtKind::Return:
        out.write(stmt->expr != nullptr ? "return " + expr_text(stmt->expr) + ";\n" : "return;\n");
        break;
    case StmtKind::Null:
        out.write(";\n");
        break;
    case StmtKind::Compound:
    case StmtKind::If:
    case StmtKind::While:
    case StmtKind::DoWhile:
    case StmtKind::For:
    case StmtKind::Switch:
    case StmtKind::Case:
    case StmtKind::Default:
    case StmtKind::Label:
        break;
    }
}

} // namespace

void CWriter::write(std::string_view text) {
    for (char c : text) {
        _line += c == '\n' ? 1 : 0;
    }

    _out += text;
}

void CWriter::sync(const Loc &loc) {
    if (loc.file == nullptr || (loc.file == _file && loc.line == _line)) {
        return;
    }

    _out += "#line " + std::to_string(loc.line) + " \"" + escape_path(loc.file->path) + "\"\n";
    _file = loc.file;
    _line = loc.line;
}

const std::string &CWriter::text() const {
    return _out;
}

void emit_function_definition(CWriter &out, const DeclGroup &group, const Decl &decl) {
    std::string attrs = attributes_text(decl.attrs);
    std::string name = decl.emitted_name() + (attrs.empty() ? "" : " " + attrs);

    out.sync(group.loc);
    out.write(storage_text(group) + base_type_text(group.base, 0) + " " + declarator_text(decl.type, name) + " ");
    emit_compound(out, decl.body, 0);
}

void emit_statement(CWriter &out, const Stmt *stmt, int indent) {
    if (stmt->kind == StmtKind::Decl && stmt->decl->kind == GroupKind::Directive) {
        out.write(stmt->decl->directive + "\n");

        return;
    }

    std::string attrs = attributes_text(stmt->attrs);
    out.sync(stmt->loc);
    out.write(pad(indent) + (attrs.empty() ? "" : attrs + " "));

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
        emit_labeled(out, "case " + expr_text(stmt->expr) + ":", stmt->body, indent);
        break;
    case StmtKind::Default:
        emit_labeled(out, "default:", stmt->body, indent);
        break;
    case StmtKind::Label:
        emit_labeled(out, stmt->label.name + ":", stmt->body, indent);
        break;
    case StmtKind::Expr:
    case StmtKind::Decl:
    case StmtKind::Break:
    case StmtKind::Continue:
    case StmtKind::Goto:
    case StmtKind::Return:
    case StmtKind::Null:
        emit_simple(out, stmt, indent);
        break;
    }
}

} // namespace cove
