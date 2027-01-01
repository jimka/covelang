// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/fixes.h"

#include <algorithm>
#include <map>
#include <ranges>
#include <set>

#include "modules/module_graph.h"
#include "sema/check.h"
#include "sema/extract.h"
#include "sema/index.h"
#include "sema/lookup.h"
#include "sema/module_names.h"
#include "sema/names.h"

namespace cove {

namespace {

/** The body of a function a fix writes: it compiles for every return type, and a call of it stops the program. */
constexpr const char *STUB = "__builtin_trap();";

/** The name an import of `target` binds without an alias, the last segment of `std::io` or of `import std::io`. */
std::string binding_of(const std::string &target) {
    return target.substr(target.find_last_of(": ") + 1);  // npos + 1 is 0
}

/** The name the import that `added`, an edit of import_edit's, inserts binds. */
std::string added_binding(const Edit &added) {
    return binding_of(added.text.substr(0, added.text.find(';')));
}

/**
 * The name a new import of `target` binds in `module` after `edits`: the path's last segment, or, if another import
 * has taken that, its last two joined by `_`, `std_io`; "" if that is taken too, or there is no such name.
 */
std::string free_binding(const Module &module, const std::string &target, const std::vector<Edit> &edits) {
    std::string last = binding_of(target);
    size_t parent_end = target.size() - last.size() - (last.size() < target.size() ? 2 : 0);  // before the last `::`
    std::string joined = binding_of(target.substr(0, parent_end)) + "_" + last;

    auto taken = [&](const std::string &name) {
        return std::ranges::any_of(module.imports.imports, [&](const Import &import) {
            return import.kind == ImportKind::Module && import.binding == name;
        }) || std::ranges::any_of(edits, [&](const Edit &added) { return added_binding(added) == name; });
    };

    bool joins = parent_end > 0 && joined.find("__") == std::string::npos && !taken(joined);

    return !taken(last) ? last : joins ? joined : "";
}

/** An import statement of `target` up to its list or `;`, binding `binding`. */
std::string import_head(const std::string &target, const std::string &binding) {
    return "import " + target + (binding == binding_of(target) ? "" : " as " + binding);
}

/** The offset after `name`. */
uint32_t end_of(const Ident &name) {
    return name.loc.offset + static_cast<uint32_t>(name.name.size());
}

/** `first`, the place of a declaration's first token, or that of its doc comment if the comment stands above it. */
Loc above_comment(const Module &module, const Loc &first) {
    // Line 0 for the signature's last, which no comment after code stands on.
    TextRange doc = doc_comment(module.comments, first.line(), 0);

    return doc.line == 0 ? first : loc_at(*module.file, module.file->line_starts[doc.line - 1] + doc.col - 1);
}

/** The insertion of `text`, a declaration, above the one at file scope that holds `loc`. */
Edit declaration_edit(const Module &module, const Loc &loc, const std::string &text) {
    auto offset = [](const DeclGroup *item) { return item->loc.offset; };
    auto after = std::ranges::upper_bound(module.ast.items, loc.offset, {}, offset);

    return {.at = above_comment(module, (*std::prev(after))->loc), .text = text + "\n\n"};
}

/**
 * The insertion of `statement`, an import, into `module`'s file: above its last import, else above its first token, a
 * decided `#if` line included, or the comment directly above that one, which may document it.
 */
Edit import_edit(const Module &module, const std::string &statement) {
    if (!module.imports.imports.empty()) {
        return {.at = module.imports.imports.back().loc, .text = statement + "\n"};
    }

    Loc first = module.tokens.front().loc;

    if (!module.skipped_tokens.empty() && module.skipped_tokens.front().loc.offset < first.offset) {
        first = module.skipped_tokens.front().loc;
    }

    return {.at = above_comment(module, first), .text = statement + "\n\n"};
}

} // namespace

Edit list_edit(const Module &module, const Import &import, const std::string &name) {
    bool listed = import.list_open.file != nullptr;

    if (!import.names.empty()) {
        const ImportedName &last = import.names.back();

        return {.at = loc_at(*module.file, end_of({last.binding, last.binding_loc})), .text = ", " + name};
    }

    return {.at = listed ? loc_at(*module.file, import.list_open.offset + 1) : import.end,
            .text = (listed ? " " : " { ") + name + (listed ? "" : " }")};
}

bool note_imported_declaration(const Module &module, const Ident &name, NameUse use) {
    bool noted = false;

    for (const Import &import : module.imports.imports) {
        auto fitting = [&](const Symbol *sym) { return !sym->is_static && can_stand(use, *sym); };

        if (import.target != nullptr && std::ranges::any_of(meaning_in(module, *import.target, name.name).cove, fitting)) {
            const std::string &target = import.target->name;
            note(name.loc, "'" + name.name + "' is declared in module '" + target + "': write '" + import.binding +
                               "::" + name.name + "', or list it, as in 'import " + target + " { " + name.name +
                               " };' (spec 2.5)");
            offer_declared_name(module, import, name);
            noted = true;
        }
    }

    return noted;
}

namespace {

/** Writes names, types and the declarations of a trait's functions as `module`'s file must write them (spec 3.3). */
struct DeclarationWriter {
    const Program &program;
    const Module &module;
    const Symbol *trait = nullptr;                         // the one whose functions `definitions` writes
    std::vector<std::optional<std::string>> trait_args{};  // its type arguments in the impl

    /** The imports the text written so far needs, which the file lacks. */
    std::vector<Edit> edits{};

    /** `decl`'s text up to its `;`, each name written as name_of says; none if one cannot be written. */
    std::optional<std::string> write(const Decl &decl) {
        const Ast &ast = trait->module->ast;
        const std::string &source = trait->module->file->text;
        uint32_t start = decl.group->loc.offset;
        uint32_t end = decl.signature_end.offset;
        std::string text = source.substr(start, end - start);
        std::map<uint32_t, Edit, std::greater<>> names;  // by offset, the last first, as `text` changes from its end
        bool ok = true;

        auto within = [&](const Loc &loc) { return loc.offset >= start && loc.offset < end; };
        auto add = [&](const NamePath &path) {
            // The parser places the types it adds, those of `self` and `...args`, where other text stands.
            if (!path.segments.empty() && within(path.segments[0].loc) &&
                source.compare(path.segments[0].loc.offset, path.segments[0].name.size(), path.segments[0].name) == 0) {
                std::optional<std::string> name = name_of(path);
                Loc at = path.segments[0].loc;
                ok = ok && name.has_value();
                names[at.offset] = {at, end_of(path.segments.back()) - at.offset, name.value_or("")};
            }
        };

        for (const Type &type : ast.all<Type>()) {
            bool other = type.kind == TypeKind::Tag || type.kind == TypeKind::Macro || type.kind == TypeKind::Typeof;
            ok = ok && !(other && within(type.loc));
            add(type.name);
        }

        for (const Expr &expr : ast.all<Expr>()) {
            add(expr.name);
        }

        for (const TypeParam &param : decl.type_params) {
            std::ranges::for_each(param.bounds, add);
        }

        for (const auto &[offset, name] : names) {
            text.replace(offset - start, name.length, name.text);
        }

        return ok ? std::optional(text) : std::nullopt;
    }

    /**
     * What `path`, a name in the trait's declarations, is written as in the impl's file: a type parameter of the trait
     * as its argument there, a name of the function's own as it is, a C name alone, which the file must see.
     */
    std::optional<std::string> name_of(const NamePath &path) {
        const std::string &name = path.segments.back().name;
        const std::vector<TypeParam> &params = trait->trait_def->type_params;

        for (size_t i = 0; i < params.size(); i++) {
            if (&params[i] == path.to.type_param()) {
                return i < trait_args.size() ? trait_args[i] : "Self";  // left out, its default (spec 8.2)
            }
        }

        if (path.to.sym() != nullptr && path.rare->qualifiers.empty() && name != "Self") {
            return name_of(*path.to.sym());
        }

        bool seen = name == "Self" || path.to.type_param() != nullptr || path.to.param() != nullptr;

        if (path.to.c_name() != nullptr) {
            seen = c_name(name);
        }

        return seen ? std::optional(name) : std::nullopt;
    }

    /** The trait's type argument `type` as the impl's head has it, where that can take a type parameter's place. */
    std::optional<std::string> argument(const Type &type, const SemType *sem) {
        if (type.quals != 0 || !type.name.type_args.empty()) {
            return std::nullopt;
        }

        if (type.kind == TypeKind::Named) {  // the source, `m::` included
            uint32_t start = type.loc.offset;
            return module.file->text.substr(start, end_of(type.name.segments.back()) - start);
        }

        bool word = type.kind == TypeKind::Builtin || type.kind == TypeKind::Tag;

        return word ? std::optional(describe_type(sem)) : std::nullopt;
    }

    /** Whether the file sees the C name or tag `key`, once `edits` are made. */
    bool c_name(const std::string &key) {
        const Module *exposing = exposing_module(program, module, key);

        return c_meaning(module, key).visible ||
               (exposing != nullptr && reach_module(module, exposing->name, edits).has_value());
    }

    /**
     * `type`, its own qualifiers aside, as a parameter's or result's type up to the name, an array as the pointer it
     * decays to; none for one with text on both sides of the name, a type parameter, or a type the file cannot name.
     */
    std::optional<std::string> type_text(const SemType *type) {
        if (type->kind == SemKind::Pointer || type->kind == SemKind::Array) {
            auto base = type->base->kind == SemKind::Array ? std::nullopt : type_text(type->base);
            std::string quals = qualifiers_text(type->base->quals, Spelling::Cove);

            return !base                                   ? base
                   : type->base->kind == SemKind::Pointer ? *base + quals + "*"
                                                          : quals + *base + " *";
        }

        if (type->kind != SemKind::Tag) {
            bool words = type->kind == SemKind::Builtin || type->kind == SemKind::Vector ||
                         type->kind == SemKind::Matrix;
            size_t quals = qualifiers_text(type->quals, Spelling::Cove).size();

            return words ? std::optional(describe_type(type).substr(quals)) : std::nullopt;
        }

        const TagInfo &tag = *type->tag;

        const Symbol *alias = tag.def != nullptr ? tag.def->typedef_sym : nullptr;  // `P` of `typedef struct {…} P;`
        const Symbol *sym = alias != nullptr && alias->decl->type->kind == TypeKind::Tag ? alias : tag.sym;

        // C's, whose `_` marks a name internal to its library, as `struct _IO_FILE`.
        if (sym == nullptr || sym->module == nullptr) {
            bool nameable = tag.def == nullptr && !is_block_tag(tag) && tag.name().find(" _") == std::string::npos &&
                            c_name(tag.name());

            return nameable ? std::optional(tag.name()) : std::nullopt;
        }

        std::optional<std::string> name = name_of(*sym);
        std::string args;

        for (const SemType *arg : tag.type_args) {
            std::optional<std::string> text = type_text(arg);
            name = text ? name : std::nullopt;
            args += (args.empty() ? "<" : ", ") + qualifiers_text(arg->quals, Spelling::Cove) + text.value_or("");
        }

        return name ? std::optional(*name + args + (args.empty() ? "" : ">")) : std::nullopt;
    }

    /** A Cove declaration's name: alone where the impl's file finds it so, else through its module. */
    std::optional<std::string> name_of(const Symbol &sym) {
        if (find_unqualified(module.scope, sym.name) == &sym) {
            return sym.name;
        }

        auto through = sym.is_static ? std::nullopt : reach_module(module, sym.module->name, edits);

        return through.has_value() ? std::optional(*through + "::" + sym.name) : std::nullopt;
    }

    /** The definitions of `functions`, the trait's, indented as in an impl; none if one cannot be written. */
    std::optional<std::string> definitions(const std::vector<const Decl *> &functions) {
        std::string text;

        for (const Decl *decl : functions) {
            std::optional<std::string> declaration = write(*decl);

            if (!declaration.has_value()) {
                return std::nullopt;
            }

            text += (text.empty() ? "    " : "\n    ") + *declaration + " {\n        " + STUB + "\n    }\n";
        }

        return text;
    }
};

/** The insertion of `functions`, whole lines, at the end of `impl`. */
Edit impl_edit(const ImplDecl &impl, const std::string &functions) {
    bool open = impl.items.empty() && impl.end_loc.line() != impl.signature_end.line();

    return {.at = impl.end_loc, .text = (open ? "" : "\n") + functions};
}

/** Whether `e` points into a string literal, whose characters C does not make const, though no code may write them. */
bool points_to_literal(const Expr *e) {
    e = strip_parens(e);

    return e->kind == ExprKind::StringLiteral || ((e->kind == ExprKind::Binary || e->kind == ExprKind::Conditional) &&
                                                  (points_to_literal(e->lhs) || points_to_literal(e->rhs)));
}

/** Whether `type` holds a type parameter, or a type declared in a function. */
bool is_local(const SemType *type) {
    const TagDecl *def = type->kind == SemKind::Tag && type->tag->sym == nullptr ? type->tag->def : nullptr;

    return type->kind == SemKind::Param || (def != nullptr && def->typedef_sym == nullptr) ||
           std::ranges::any_of(type_parts(type), is_local);
}

/** The type of the parameter that argument `written` of `call` goes to; null where Cove does not know it. */
const SemType *parameter_type(const Expr &call, size_t written) {
    const SemType *callee = call.lhs->sem;
    const SemType *type = callee != nullptr && callee->kind == SemKind::Pointer ? callee->base : callee;
    size_t at = call.argument_position(written) + (call.receiver != ReceiverKind::None ? 1 : 0);

    return type != nullptr && type->kind == SemKind::Function && at < type->params.size() ? type->params[at] : nullptr;
}

/** Writes the function that `call` calls, from its arguments and what the code around it does with its result. */
struct FunctionWriter : DeclarationWriter {
    const Expr *call = nullptr;
    Decl *function = nullptr;  // the one around the call

    /** `type` around a tab for a name, as the declaration `ref` names writes it, if it names one. */
    std::optional<std::string> text_around(const Binding &ref, const SemType *type) {
        bool told = !is_unknown(type) && !is_local(type);
        std::optional<std::string> declared = told ? declared_around(*module.file, ref) : std::nullopt;

        return told && !declared ? tabbed(type_text(type)) : declared;
    }

    /** `text`, a type, with a tab in its name's place. */
    static std::optional<std::string> tabbed(const std::optional<std::string> &text) {
        return text ? std::optional(*text + (text->ends_with('*') ? "\t" : " \t")) : text;
    }

    /** The return type, around a tab for the name, of a function whose result `targets` take; none for an array. */
    std::optional<std::string> stored_in(const std::vector<std::pair<Binding, const SemType *>> &targets) {
        std::string list;

        for (const auto &[ref, type] : targets) {
            auto text = !is_unknown(type) && type->kind == SemKind::Array ? std::nullopt : text_around(ref, type);
            text = text && text->ends_with('\t') ? text : std::nullopt;  // no function pointer's `(*name)(int)`

            if (!text || targets.size() == 1) {
                return text;
            }

            list += (list.empty() ? "(" : ", ") + text->substr(0, text->find_last_not_of(" \t") + 1);
        }

        return list + ") \t";
    }

    /** Whether `e` is the call, parentheses aside. */
    bool is_call(const Expr *e) const {
        return e != nullptr && strip_parens(e) == call;
    }

    /** What the statement `stmt` stores the call's result in, the variables it declares. */
    std::vector<std::pair<Binding, const SemType *>> stores(const Stmt &stmt) const {
        std::vector<std::pair<Binding, const SemType *>> targets;
        // The initializer of a static, thread_local or constexpr object can call nothing.
        bool single = stmt.decl != nullptr && (stmt.decl->storage & ~STORAGE_AUTO) == 0 &&
                      stmt.decl->decl != nullptr && stmt.decl->decl->init != nullptr &&
                      is_call(stmt.decl->decl->init->expr);

        for (const DeclGroup *group : single ? std::vector{stmt.decl} : stmt.elements) {
            Decl *decl = group != nullptr ? group->decl : nullptr;  // null for `_`
            targets.emplace_back(Binding(decl), decl != nullptr ? decl->sem : nullptr);
        }

        return targets;
    }

    /** The return type, around a tab for the name; none where the code around the call does not tell it. */
    std::optional<std::string> result() {
        for (const Stmt &stmt : module.ast.all<Stmt>()) {
            bool here = is_call(stmt.expr);

            if (auto targets = stores(stmt); !targets.empty() && (here || stmt.elements.empty())) {
                return stored_in(targets);
            }

            // `a, b = f();`, whose function returns a list, is not told.
            if (here || (stmt.kind == StmtKind::Expr && stmt.expr->kind == ExprKind::Comma &&
                         is_call(stmt.expr->rhs->rhs))) {
                return stmt.kind == StmtKind::Return ? text_around(function, function->sem->base)
                       : stmt.kind >= StmtKind::If && stmt.kind <= StmtKind::For ? std::optional("bool \t")
                       : here && stmt.kind == StmtKind::Expr                     ? std::optional("void \t")
                                                                                 : std::nullopt;
            }
        }

        for (const Expr &e : module.ast.all<Expr>()) {
            auto arg = std::ranges::find_if(e.args, [&](const Expr *each) { return is_call(each); });

            if (e.op == "=" && is_call(e.rhs)) {
                return stored_in({{strip_parens(e.lhs)->name.to, e.lhs->sem}});
            }

            if ((e.op == "!" || e.op == "&&" || e.op == "||") && (is_call(e.lhs) || is_call(e.rhs))) {
                return "bool \t";
            }

            if (e.kind == ExprKind::Call && arg != e.args.end()) {
                return text_around({}, parameter_type(e, static_cast<size_t>(arg - e.args.begin())));
            }
        }

        return std::nullopt;
    }

    /** The parameters, one per argument, named after the variable, the member or the method called there. */
    std::optional<std::string> parameters() {
        std::string list;
        std::set<std::string> names;

        for (const Expr *arg : call->args) {
            const Expr *value = strip_parens(arg);
            const Expr *named = value->kind == ExprKind::Call ? strip_parens(value->lhs) : value;
            const Binding &local = named->name.to;
            bool variable = (local.decl() != nullptr || local.param() != nullptr) &&
                            named->name.segments[0].name != "self";
            const std::string &field = named->access->member.name;
            bool member = named->kind == ExprKind::Member && c_meaning(module, field).expands(false) == nullptr;
            std::string base = member ? field : variable ? named->name.segments[0].name : "value";
            std::string name = base;

            // Not a name of the file's either, as `node` in `node *node, node *next` would hide the type.
            for (int n = 2; find_unqualified(module.scope, name) != nullptr || !names.insert(name).second; n++) {
                name = base + std::to_string(n);
            }

            // An enum's constant, whose type is `int` (C23 6.7.3.3), is passed as the enum.
            const Enumerator *constant = value->name.to.sym() != nullptr ? value->name.to.sym()->enumerator : nullptr;
            const Symbol *owner = constant != nullptr ? constant->owner->name.to.sym() : nullptr;
            std::optional<std::string> text = owner != nullptr ? tabbed(name_of(*owner))
                                                               : text_around(value->name.to, value->sem);

            bool adds_const = points_to_literal(value) && value->sem->base != nullptr &&
                              (value->sem->base->quals & QUAL_CONST) == 0;

            if (!text || is_void(value->sem) || (adds_const && value->sem->base->kind == SemKind::Pointer)) {
                return std::nullopt;
            }

            list += (list.empty() ? "" : ", ") + std::string(adds_const ? "const " : "") +
                    text->replace(text->find('\t'), 1, name);
        }

        return list;
    }
};

/** Collect into `values` those of a switch's own cases under `stmt`; false for a `default` or another value. */
bool collect_cases(const Program &program, const Stmt *stmt, std::set<WideInt> &values) {
    if (stmt == nullptr || stmt->kind == StmtKind::Switch) {
        return true;
    }

    if (stmt->kind == StmtKind::Case) {
        const Binding &name = strip_parens(stmt->expr)->name.to;
        auto found = program.enumerator_values.find(name.sym() != nullptr ? name.sym()->enumerator : name.enumerator());

        bool kept = found != program.enumerator_values.end();
        const WideInt *value = kept ? std::get_if<WideInt>(&found->second) : nullptr;

        if (value == nullptr) {
            return false;
        }

        values.insert(*value);
    }

    return stmt->kind != StmtKind::Default && collect_cases(program, stmt->body, values) &&
           collect_cases(program, stmt->else_body, values) &&
           std::ranges::all_of(stmt->items, [&](const Stmt *item) { return collect_cases(program, item, values); });
}

/** The edits that add the cases `stmt`, a switch, lacks; none if it is not over a Cove enum or lacks none. */
std::vector<Edit> missing_cases(const Program &program, const Module &module, const Stmt &stmt,
                                const std::set<std::string_view> &locals) {
    const SemType *type = stmt.expr->sem;
    bool over_enum = type != nullptr && type->kind == SemKind::Tag && type->tag->kind == TagKind::Enum;
    std::set<WideInt> values;
    // A skipped line may hold a case that another build has.
    auto skipped = std::ranges::upper_bound(module.skipped, std::pair(stmt.loc.line(), UINT32_MAX));
    bool skips = skipped != module.skipped.end() && skipped->first < stmt.body->end_loc.line();
    // No case may jump past a `defer` of its block (spec 7.12).
    bool defers = std::ranges::find(stmt.body->items, StmtKind::Defer, &Stmt::kind) != stmt.body->items.end();

    if (!over_enum || type->tag->def == nullptr || stmt.body->kind != StmtKind::Compound || skips || defers ||
        !collect_cases(program, stmt.body, values)) {
        return {};
    }

    DeclarationWriter writer{.program = program, .module = module};
    const std::string &source = module.file->text;
    uint32_t line = module.file->line_starts[stmt.loc.line() - 1];
    std::string indent = source.substr(line, source.find_first_not_of(" \t", line) - line);
    std::string text;

    for (const Enumerator &enumerator : type->tag->def->enumerators) {
        const auto *value = std::get_if<WideInt>(&program.enumerator_values.at(&enumerator));

        if (value != nullptr && !values.insert(*value).second) {
            continue;
        }

        auto name = enumerator.sym == nullptr ? enumerator.name.name : writer.name_of(*enumerator.sym);

        // A function's enum hides the file scope's names from its block.
        bool hidden = std::ranges::any_of(module.ast.all<TagDecl>(), [&](const TagDecl &tag) {
            return name && tag.in_body && &tag != type->tag->def &&
                   std::ranges::count(tag.enumerators, *name, [](const Enumerator &e) { return e.name.name; }) > 0;
        });

        if (value == nullptr || !name || hidden || locals.contains(*name)) {
            return {};  // a value Cove cannot tell, or a name that is not the enumerator's here
        }

        text += indent + "case " + *name + ":\n" + indent + "    break;\n";
    }

    uint32_t close = stmt.body->end_loc.offset;
    auto before = static_cast<uint32_t>(source.find_last_not_of(" \t", close - 1)) + 1;
    bool alone = source[before - 1] == '\n';  // the `}` on its line

    writer.edits.push_back({.at = loc_at(*module.file, before), .length = alone ? 0 : close - before,
                            .text = alone ? text : "\n" + text + indent});

    return text.empty() ? std::vector<Edit>{} : writer.edits;
}

/** Write a `rewrite` line, offered from byte `begin` to `end`. */
void write_rewrite(uint32_t begin, uint32_t end, const std::string &title, const std::vector<Edit> &edits,
                   std::ostream &out) {
    out << "rewrite\t" << begin << '\t' << end << '\t' << escaped_field(fix_fields(title, edits)) << '\n';
}

/**
 * The labels of `Returns:` for `type`, a function's returned_text: each type of a list (spec 6.2), none for `void`.
 * Nothing where the type goes on after the parameters, as a pointer to a function or an array does.
 */
std::optional<std::vector<std::string>> return_labels(const std::string &type) {
    if (std::ranges::count(type, '(') != std::ranges::count(type, ')')) {
        return std::nullopt;
    }

    if (!type.starts_with('(')) {
        return type == "void" ? std::vector<std::string>{} : std::vector{type};
    }

    std::vector<std::string> labels{""};
    int depth = 0;

    for (char c : type.substr(1, type.size() - 2)) {
        depth += c == '(' || c == '[' || c == '<' ? 1 : c == ')' || c == ']' || c == '>' ? -1 : 0;

        if (depth == 0 && c == ',') {
            labels.emplace_back();
        } else if (c != ' ' || !labels.back().empty()) {
            labels.back() += c;
        }
    }

    return labels;
}

/** The labels of `Parameters:` for a function of type `type`, `self` left out; nothing if a parameter has no name. */
std::optional<std::vector<std::string>> parameter_labels(const Type &type) {
    std::vector<std::string> labels;

    for (const Param &param : type.params) {
        if (param.name.name.empty()) {
            return std::nullopt;
        }

        if (param.name.name != "self") {
            labels.push_back(param.name.name);
        }
    }

    if (type.variadic) {
        labels.push_back("..." + type.rare->va_param.name.name);
    }

    return labels;
}

/** Whether a function's type is in `type`, a declarator's, under its pointers and arrays. */
bool holds_function(const Type *type) {
    return is_derived(type->kind) && (type->kind == TypeKind::Function || holds_function(type->base));
}

/**
 * The doc comment of `decl`, or of a type or trait for null, with `type_params`, without its texts, each line after
 * `indent`; "" for no layout.
 */
std::string doc_comment_layout(const Module &module, const Decl *decl, const std::vector<TypeParam> &type_params,
                               const std::string &indent) {
    std::vector<std::string> type_names;
    std::ranges::transform(type_params, std::back_inserter(type_names), [](const TypeParam &p) { return p.name.name; });
    std::vector sections{std::pair(" * Type parameters:", type_names)};

    if (decl != nullptr && holds_function(decl->type)) {
        auto names = parameter_labels(*decl->type);
        bool function = decl->is_function() && (decl->group->storage & STORAGE_TYPEDEF) == 0;
        auto types = function ? return_labels(returned_text(*module.file, *decl)) : std::nullopt;

        if (!names || !types) {
            return {};
        }

        sections.emplace_back(" * Parameters:", *names);
        sections.emplace_back(" * Returns:", *types);
    }

    std::string text = indent + "/**\n" + indent + " *\n";

    for (const auto &[label, items] : sections) {
        if (!items.empty()) {
            text += indent + " *\n" + indent + label + "\n";
        }

        for (const std::string &item : items) {
            text += indent + " * - `" + item + "`:\n";
        }
    }

    return text + indent + " */\n";
}

/** A declaration without a doc comment (missing_doc). */
struct MissingDoc {
    const Ident *name;
    bool warned;              // a function, a method or a trait's function, but the program's `main`
    std::vector<Edit> edits;  // add the comment without its texts; none where it has no layout or no line of its own
};

/** The title of the edits that add a doc comment, as a fix and as a rewrite. */
constexpr const char *ADD_DOC_COMMENT = "Add a doc comment";

/** What `group` declares, if it has a name, no doc comment and no mark of a test, whose name says what it tests. */
std::optional<MissingDoc> missing_doc(const Module &module, const DeclGroup &group) {
    const Decl *decl = group.decl;
    const TagDecl *tag = group.defined_tag();
    const Ident *name = decl != nullptr                        ? &decl->name
                        : group.trait != nullptr               ? &group.trait->name
                        : tag != nullptr && tag->has_name()    ? &tag->name.segments.back()
                                                               : nullptr;

    if (name == nullptr || find_attribute(group.attrs, "test") || find_attribute(group.attrs, "bench")) {
        return std::nullopt;
    }

    const Loc &signature_end = decl != nullptr          ? decl->signature_end
                               : group.trait != nullptr ? group.trait->signature_end
                                                        : tag->signature_end;

    if (doc_comment(module.comments, group.loc.line(), signature_end.line()).line != 0) {
        return std::nullopt;
    }

    bool function = decl != nullptr && decl->is_function() && (group.storage & STORAGE_TYPEDEF) == 0;
    MissingDoc missing{.name = name, .warned = function, .edits = {}};
    uint32_t start = module.file->line_starts[group.loc.line() - 1];
    std::string indent = module.file->text.substr(start, group.loc.offset - start);

    if (indent.find_first_not_of(" \t") == std::string::npos) {
        const std::vector<TypeParam> &type_params = decl != nullptr          ? decl->type_params
                                                    : group.trait != nullptr ? group.trait->type_params
                                                                             : tag->type_params;
        std::string text = doc_comment_layout(module, decl, type_params, indent);

        if (!text.empty()) {
            missing.edits.push_back({.at = loc_at(*module.file, start), .text = text});
        }
    }

    return missing;
}

/** The items of `module` and the functions of its traits and inherent impls that lack a doc comment, in file order. */
std::vector<MissingDoc> missing_docs(const Module &module) {
    std::vector<MissingDoc> found;
    auto add = [&](const DeclGroup *group, bool is_item) {
        if (std::optional<MissingDoc> missing = missing_doc(module, *group)) {
            // `main` does what the program does; a method of that name is like any other.
            missing->warned = missing->warned && !(is_item && missing->name->name == "main");
            found.push_back(std::move(*missing));
        }
    };

    for (const DeclGroup *item : module.ast.items) {
        add(item, true);
        // A trait impl's function has the trait's doc comment.
        bool inherent = item->impl != nullptr && !item->impl->is_trait_impl();

        for (const DeclGroup *function : inherent                 ? item->impl->items
                                         : item->trait != nullptr ? item->trait->items
                                                                  : std::vector<DeclGroup *>{}) {
            add(function, false);
        }
    }

    return found;
}

} // namespace

std::optional<std::string> source_type(const Program &program, const Module &module, const SemType *type) {
    DeclarationWriter writer{.program = program, .module = module};
    std::optional<std::string> text = writer.type_text(type);

    return writer.edits.empty() ? text : std::nullopt;
}

bool is_misspelling(std::string_view written, std::string_view meant) {
    // In a shorter name, one letter is half of it or more: `j` for `i`, `id` for `fd`.
    constexpr size_t MIN_MISSPELLED = 3;

    auto [left, right] = std::ranges::mismatch(written, meant);
    std::string_view extra(left, written.end());
    std::string_view missing(right, meant.end());

    while (!extra.empty() && !missing.empty() && extra.back() == missing.back()) {
        extra.remove_suffix(1);
        missing.remove_suffix(1);
    }

    bool swapped = extra.size() == 2 && missing.size() == 2 && extra[0] == missing[1] && extra[1] == missing[0];
    bool one_letter = extra.size() <= 1 && missing.size() <= 1 && written != meant &&
                      (std::string(extra) += missing).find_first_of("0123456789") == std::string::npos;

    // `cap` is no misspelling of `_cap`, as the `_` marks a name internal to its library (spec 2.2).
    return written.size() >= MIN_MISSPELLED && written.starts_with('_') == meant.starts_with('_') &&
           (swapped || one_letter);
}

void suggest_spelling(const Module &module, const Ident &name, const std::vector<std::string> &more,
                      const std::function<bool(const std::string &)> &fits) {
    // More names near one say little of which was meant, and fill the editor's list of fixes.
    constexpr size_t MAX_SUGGESTIONS = 3;

    std::set<std::string> meant;  // sorted, as the order must not follow the hash tables'
    auto add = [&](std::string_view near) {
        if (is_misspelling(name.name, near)) {
            meant.emplace(near);
        }
    };

    std::ranges::for_each(reached_modules(module) | std::views::transform(&Module::tokens) | std::views::join, add,
                          &Token::text);
    std::ranges::for_each(more, add);
    std::ranges::for_each(module.scope.module_bindings | std::views::keys, add);
    std::ranges::for_each(module.scope.imported | std::views::keys, add);

    std::ranges::for_each(c_keys(module, false) | std::views::filter(std::not_fn(is_tag_key)), add);

    std::erase_if(meant, [&](const std::string &near) { return !fits(near); });

    if (meant.empty() || meant.size() > MAX_SUGGESTIONS) {
        return;
    }

    note(name.loc, "did you mean '" + join_path({meant.begin(), meant.end()}, "' or '") + "'?");

    for (const std::string &each : meant) {
        offer(module, "Change to '" + each + "'",
              {{.at = name.loc, .length = static_cast<uint32_t>(name.name.size()), .text = each}});
    }
}

void offer(const Module &module, const std::string &title, const std::vector<Edit> &edits) {
    if (module.in_source_root) {
        fix(title, edits);
    }
}

std::optional<std::string> reach_module(const Module &module, const std::string &target, std::vector<Edit> &edits) {
    for (const Import &import : module.imports.imports) {
        if (import.kind == ImportKind::Module && import.module_name() == target) {
            return import.binding;
        }
    }

    for (const Edit &added : edits) {
        if (added.text.starts_with(import_head(target, added_binding(added)) + ";")) {
            return added_binding(added);
        }
    }

    std::string binding = module.name == target ? "" : free_binding(module, target, edits);

    if (binding.empty()) {
        return std::nullopt;
    }

    edits.push_back(import_edit(module, import_head(target, binding) + ";"));

    return binding;
}

std::optional<NameReach> reach_name(const Module &module, const std::string &target, const std::string &name) {
    for (const Import &import : module.imports.imports) {
        if (import.kind == ImportKind::Module && import.module_name() == target) {
            bool lists = import.list_open.file != nullptr;
            NameReach reach{.qualifier = lists ? "" : import.binding + "::", .edits = {}};

            if (lists) {
                reach.edits.push_back(list_edit(module, import, name));
            }

            return import.is_wildcard ? std::nullopt : std::optional(reach);
        }
    }

    std::string binding = module.name == target ? "" : free_binding(module, target, {});

    if (binding.empty()) {
        return std::nullopt;
    }

    return NameReach{.qualifier = "", .edits = {import_edit(module, import_head(target, binding) + " { " + name + " };")}};
}

void note_declaring_modules(const Program &program, const Module &module, const Ident &name, NameUse use) {
    bool noted = note_imported_declaration(module, name, use);

    if (program.module_names == nullptr) {  // the program of a ModuleNames has no list of its own
        return;
    }

    std::vector<std::string> modules = program.module_names->declaring(name.name, use, module.is_test_module);
    std::erase_if(modules, [&](const std::string &target) {
        return target == module.name || std::ranges::any_of(module.imports.imports, [&](const Import &import) {
            return import.kind == ImportKind::Module && import.module_name() == target;
        });
    });

    if (!modules.empty()) {
        note(name.loc, "'" + name.name + "' is declared in module" + (modules.size() == 1 ? "" : "s") + " '" +
                           join_path(modules, "', '") + "', which this file does not import (spec 2.5)");
    } else if (!noted) {
        std::string unread = program.module_names->unread_note(name.name, module.is_test_module);

        if (!unread.empty()) {
            note(name.loc, unread);
        }
    }

    // No import lists a name with `__` (spec 3.6).
    bool listable = name.name.find("__") == std::string::npos;

    for (const std::string &target : fixes_enabled() && listable ? modules : std::vector<std::string>{}) {
        if (std::optional<NameReach> reach = reach_name(module, target, name.name)) {
            offer(module, "Import '" + name.name + "' from '" + target + "'", reach->edits);
        }
    }
}

void error_unknown_module(const Program &program, const Module &module, const NamePath &path) {
    error(path.loc(), "unknown module '" + path.segments[0].name + "' in '" + path.spelling() + "'; is it imported?");
    offer_matching_modules(program, module, path);
    note_declaring_modules(program, module, path.segments[0], NameUse::Head);
    suggest_spelling(module, path.segments[0], {}, [&](const std::string &meant) {
        auto bound = module.scope.module_bindings.find(meant);

        return bound != module.scope.module_bindings.end()
                   ? exports_use(module, *bound->second.module(), path.segments[1].name, NameUse::Any)
                   : names_use(module, meant, NameUse::Head);
    });
}

void offer_import(const Module &module, const std::string &target) {
    std::vector<Edit> edits;
    reach_module(module, target, edits);
    offer(module, "Import '" + target + "'", edits);
}

void offer_matching_modules(const Program &program, const Module &module, const NamePath &path) {
    if (!fixes_enabled()) {
        return;
    }

    // Listed once, as that walks the search directories: `cove check --index`, which alone prints fixes, checks one
    // program per process.
    static const std::map<std::string, Importable> MODULES = importable_modules(program);
    std::string written = "::" + path.spelling();
    bool matched = false;

    for (size_t count = path.segments.size() - 1; count > 0 && !matched; count--) {
        written.resize(written.rfind("::"));  // the first `count` segments

        for (const auto &[target, importable] : MODULES) {
            bool matches = ("::" + target).ends_with(written) && (!importable.test_file || module.is_test_module);
            matched = matched || (matches && target != module.name);
            std::vector<Edit> edits;

            if (auto name = matches ? reach_module(module, target, edits) : std::nullopt) {
                std::string title = edits.empty() ? "Write '" + *name + "::'" : "Import '" + target + "'";

                if ("::" + *name != written) {
                    uint32_t length = end_of(path.segments[count - 1]) - path.loc().offset;
                    edits.push_back({.at = path.loc(), .length = length, .text = *name});
                }

                offer(module, title, edits);
            }
        }
    }
}

void offer_declared_name(const Module &module, const Import &import, const Ident &name) {
    if (meaning_in(module, *import.target, name.name).sym() == nullptr) {
        return;  // ambiguous
    }

    // A `*` lists all it can already.
    if (!import.is_wildcard) {
        offer(module, "Add '" + name.name + "' to the import of '" + import.module_name() + "'",
              {list_edit(module, import, name.name)});
    }

    offer(module, "Write '" + import.binding + "::" + name.name + "'",
          {{.at = name.loc, .text = import.binding + "::"}});
}

void error_out_of_scope(const Module &module, const Loc &loc, const std::string &message, const std::string &name,
                        const std::vector<std::string> &impl_modules) {
    error(loc, message + (impl_modules.empty() ? "" : out_of_scope_hint(name, impl_modules)));

    for (const std::string &target : impl_modules) {
        offer_import(module, target);
    }
}

std::vector<std::string> missing_impl_modules(const Program &program, const Module &module,
                                              const std::vector<SearchedOwner> &owners, const std::string &name) {
    for (const auto &[type, kind] : owners) {
        if (auto *hidden = lookup_impl_function(functions_of(program.impls, type), name, module, kind).out_of_scope) {
            return {hidden->impl->module->name};
        }
    }

    std::set<std::string> modules;

    for (const auto &[type, kind] : owners) {
        for (const std::string &key : function_keys(type, name, kind)) {
            std::ranges::copy(program.module_names->declaring(key, NameUse::Any, module.is_test_module),
                              std::inserter(modules, modules.end()));
        }
    }

    return {modules.begin(), modules.end()};
}

void offer_missing_functions(const Program &program, const ImplInfo &impl, const std::vector<const Decl *> &missing) {
    if (missing.empty() || !fixes_enabled()) {
        return;
    }

    const ImplDecl &block = *impl.decl;
    DeclarationWriter writer{.program = program, .module = *impl.module, .trait = impl.trait};

    for (size_t i = 0; i < block.trait.type_args.size(); i++) {
        writer.trait_args.push_back(writer.argument(*block.trait.type_args[i], block.trait.type_arg_types[i]));
    }

    if (std::optional<std::string> text = writer.definitions(missing)) {
        writer.edits.push_back(impl_edit(block, *text));
        offer(*impl.module, "Add the missing functions of '" + impl.trait->name + "'", writer.edits);
    }
}

void offer_function(const Program &program, const Module &module, const Ident &callee, const SemType *owner) {
    const TagInfo *tag = owner != nullptr && owner->kind == SemKind::Tag ? owner->tag : nullptr;
    bool own = tag != nullptr && tag->kind == TagKind::Struct && tag->sym != nullptr && tag->sym->module == &module &&
               tag->type_args.empty() && (owner->quals & QUAL_VOLATILE) == 0;  // no method is volatile

    // No Cove name has `__` (spec 3.6).
    if (!fixes_enabled() || (owner != nullptr && !own) || callee.name.find("__") != std::string::npos) {
        return;
    }

    auto calls = [&](const Expr &e) {
        const Expr *called = e.kind == ExprKind::Call ? strip_parens(e.lhs) : &e;
        const Loc &name = owner != nullptr ? called->access->member.loc : called->loc;

        return called != &e && name.offset == callee.loc.offset && e.called->arg_names.empty() && !e.forwards_va &&
               called->op != "->" && !called->null_safe && called->name.type_args.empty();
    };
    auto call = std::ranges::find_if(module.ast.all<Expr>(), calls);
    Decl *function = enclosing_function(module, callee.loc.offset, end_of(callee)).first;

    if (call == module.ast.all<Expr>().end() || function == nullptr) {
        return;
    }

    FunctionWriter writer{{.program = program, .module = module}, &*call, function};
    std::optional<std::string> result = writer.result();
    std::optional<std::string> parameters = writer.parameters();

    if (!result || !parameters) {
        return;
    }

    result->replace(result->find('\t'), 1, callee.name + "(" + *parameters + ")");

    if (owner == nullptr) {
        // An exported function that other modules copy names no static one (spec 7.5, 8.4).
        bool copied = function->sym != nullptr && !function->sym->is_static &&
                      (function->sym->is_generic() || function->group->is_inline);
        *result = (copied ? "" : "static ") + *result + " {\n    " + STUB + "\n}";
        writer.edits.push_back(declaration_edit(module, callee.loc, *result));
    } else {
        std::string quals = (owner->quals & QUAL_CONST) != 0 ? " const" : "";
        *result = "    " + *result + quals + " {\n        " + STUB + "\n    }\n";
        auto block = std::ranges::find_if(module.ast.items, [&](const DeclGroup *item) {
            return item->impl != nullptr && !item->impl->is_trait_impl() && item->impl->type_sym == tag->sym;
        });
        std::string added = "impl " + tag->sym->name + " {\n" + *result + "}";
        writer.edits.push_back(block != module.ast.items.end() ? impl_edit(*(*block)->impl, *result)
                                                               : declaration_edit(module, callee.loc, added));
    }

    offer(module, (owner == nullptr ? "Create the function '" : "Create the method '") + callee.name + "'",
          writer.edits);
}

void offer_impl(const Program &program, const Module &module, const Loc &loc, const SemType *type, const Symbol &trait,
                const std::vector<const SemType *> &trait_args) {
    const Symbol *declared = type->kind == SemKind::Tag ? type->tag->sym : nullptr;

    // An impl stands in its trait's module or its struct's, or anywhere for a C struct (spec 3.5).
    if (!fixes_enabled() || type->kind != SemKind::Tag || type->tag->kind != TagKind::Struct || is_float_trait(trait) ||
        !(declared == nullptr || declared->is_c_struct() || declared->module == &module || trait.module == &module)) {
        return;
    }

    DeclarationWriter writer{.program = program, .module = module, .trait = &trait};
    std::string args;

    for (const SemType *arg : trait_args) {
        bool word = arg->quals == 0 && arg->kind != SemKind::Pointer;  // else `const T` would mean another type
        writer.trait_args.push_back(word ? writer.type_text(arg) : std::nullopt);
        args += (args.empty() ? "<" : ", ") + writer.trait_args.back().value_or("");
    }

    std::vector<const Decl *> functions;

    for (const DeclGroup *item : trait.trait_def->items) {
        if (item->decl != nullptr) {
            functions.push_back(item->decl);
        }
    }

    // A method cannot have the name of a field (spec 3.4). A Cove struct's fields may not be read yet, a C one's are.
    bool clashes = std::ranges::any_of(functions, [&](const Decl *each) {
        auto holds = [&](const DeclGroup *member) {
            return member->decl != nullptr && member->decl->name.name == each->name.name;
        };
        bool own = type->tag->def != nullptr && std::ranges::any_of(type->tag->def->members, holds);

        return each->has_self && (own || reads_field(type, each->name.name));
    });
    std::optional<std::string> name = writer.name_of(trait);
    std::optional<std::string> target = writer.type_text(type);
    std::optional<std::string> text = writer.definitions(functions);

    if (name && target && text && !clashes &&
        std::ranges::all_of(writer.trait_args, &std::optional<std::string>::has_value)) {
        std::string head = "impl " + *name + args + (args.empty() ? "" : ">") + " for " + *target;
        writer.edits.push_back(declaration_edit(module, loc, head + (text->empty() ? " {}" : " {\n" + *text + "}")));
        offer(module, "Implement '" + trait.name + "' for '" + *target + "'", writer.edits);
    }
}

void warn_missing_docs(const Program &program) {
    for (const auto &module : program.modules) {
        for (const MissingDoc &missing : module->in_source_root ? missing_docs(*module) : std::vector<MissingDoc>{}) {
            if (!missing.warned) {
                continue;
            }

            warning(missing.name->loc, "'" + missing.name->name + "' has no doc comment (warn_missing_docs)");

            if (!missing.edits.empty()) {
                offer(*module, ADD_DOC_COMMENT, missing.edits);
            }
        }
    }
}

void write_rewrites(const Program &program, const Module &module, std::ostream &out) {
    if (!module.in_source_root) {
        return;
    }

    for (const MissingDoc &missing : missing_docs(module)) {
        // A warning offers the edits itself (warn_missing_docs).
        if (!missing.edits.empty() && !(missing.warned && program.warn_missing_docs)) {
            write_rewrite(missing.name->loc.offset, end_of(*missing.name), ADD_DOC_COMMENT, missing.edits, out);
        }
    }

    // The names a function may declare, any of which hides the file scope's.
    std::set<std::string_view> locals;

    for (const Decl &decl : module.ast.all<Decl>()) {
        locals.insert(decl.name.name);

        for (const Param &param : decl.type->params) {
            locals.insert(param.name.name);
        }
    }

    for (const Stmt &stmt : module.ast.all<Stmt>()) {
        bool over = stmt.kind == StmtKind::Switch;
        std::vector<Edit> edits = over ? missing_cases(program, module, stmt, locals) : std::vector<Edit>{};

        if (!edits.empty()) {
            write_rewrite(stmt.loc.offset, stmt.body->loc.offset, "Add the missing cases", edits, out);
        }
    }
}

} // namespace cove
