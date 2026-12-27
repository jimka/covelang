// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <array>

#include "sema/check_internal.h"
#include "sema/collect.h"
#include "sema/lookup.h"
#include "sema/names.h"
#include "support/diag.h"

// The C names of Cove declarations against the C files whose translation units hold them (spec 2.4, 3.6).

namespace cove {

namespace {

/** The kinds of C tags, which share one name space (C23 6.2.3). */
constexpr std::array<TagKind, 3> TAG_KINDS = {TagKind::Struct, TagKind::Union, TagKind::Enum};

/**
 * True if `sym` has external linkage in the generated C: a function, or a variable that is not `constexpr`, that is
 * not static or that a test file names (spec 7.9).
 */
bool external(const Symbol &sym) {
    bool constant = sym.is_constexpr_object();
    bool object = sym.kind == SymbolKind::Function || (sym.kind == SymbolKind::Variable && !constant);

    return object && (!sym.is_static || sym.is_reached);
}

/**
 * True if `module`'s generated C holds a declaration of `sym`: its own module, the modules whose `.c` includes its
 * module's header for a function or variable that one declares, and those whose types header includes its module's for
 * a type or enumerator or a types-header constant (spec 2.4, 7.4).
 */
bool prints(const Program &program, const Module &module, const Symbol &sym) {
    if (&module == sym.module) {
        return true;
    }

    if ((sym.kind != SymbolKind::Function && sym.kind != SymbolKind::Variable) || sym.is_types_header_constant()) {
        return program.includes_types_of(module.component, sym.module->component);
    }

    std::vector<const Module *> included;
    add_imports(included, module);

    return external(sym) && std::ranges::find(included, sym.module) != included.end();
}

/** True if a question can spell `type` as the generated C does: not a return type list or an unknown without one. */
bool spellable(const SemType *type) {
    if (type == nullptr || type->kind == SemKind::Results || (is_unknown(type) && type->spelling.empty())) {
        return false;
    }

    return type->kind == SemKind::Tag || std::ranges::all_of(type_parts(type), spellable);
}

} // namespace

/**
 * Check each Cove declaration whose C name some C file of the program declares or defines as a macro against the C
 * of each module (spec 2.4, 3.6).
 */
void Checker::check_c_names() {
    for (Symbol *sym : printed_symbols(_program)) {
        if (sym->is_generic() || sym->c_name.empty() || !_program.c_identifiers.contains(sym->c_name)) {
            continue;
        }

        for (const auto &module : _program.modules) {
            check_c_name(*module, *sym, prints(_program, *module, *sym));
        }
    }
}

/**
 * Check `sym`'s C name in `module`'s C file: where the module's generated C holds the declaration (`printed`), no macro
 * may replace the name and no C declaration may conflict with it; elsewhere a function or variable with external
 * linkage may not conflict with a C function or variable of the name, as the linker joins them (C23 6.2.7). libclang
 * decides the conflict, reading a declaration that stands for Cove's after the C file. A declaration that reaches an
 * enum whose type Cove cannot tell is left to the C compiler.
 */
void Checker::check_c_name(const Module &module, Symbol &sym, bool printed) {
    const std::string &c_name = sym.c_name;
    std::string subject =
        describe_symbol(sym) + " cannot have the C name '" + c_name + "' in module '" + module.name + "'";
    bool object = sym.kind == SymbolKind::Function || sym.kind == SymbolKind::Variable;
    const SemType *type = object ? decl_type(sym.decl) : nullptr;
    bool called = sym.kind == SymbolKind::Function || (type != nullptr && type->kind == SemKind::Pointer &&
                                                       type->base->kind == SemKind::Function);

    const CMeaning &found = c_meaning(module, c_name);
    const CName *macro = printed ? found.macro.name : nullptr;

    if (macro != nullptr && (!macro->function_like || called)) {
        error(sym.loc, macro_collision_message(subject, *macro, false));

        return;
    }

    const CName *value = found.value.name;
    bool internal = value != nullptr && value->internal;

    // A static C declaration gives the generated C's declaration after it internal linkage too (C23 6.2.2).
    if (printed && external(sym) && internal) {
        error(sym.loc, subject + ": the module's C file declares it 'static', which gives the generated C's "
                                 "declaration of it there internal linkage (C23 6.2.2, spec 3.6)");

        return;
    }

    bool declares_object =
        value != nullptr && !internal && (value->kind == CKind::Function || value->kind == CKind::Variable);
    auto declares_tag = [&](TagKind kind) { return c_tag_in(module, kind, c_name) != nullptr; };
    bool declared = sym.kind == SymbolKind::Tag ? printed && std::ranges::any_of(TAG_KINDS, declares_tag)
                    : printed                   ? found.in_file
                                                : external(sym) && declares_object;

    if (!declared) {
        return;
    }

    MacroQuestion question;
    std::string text = standing_declaration(sym, question);

    if (text.empty() || question.blocking != nullptr) {
        return;
    }

    std::string c = question.declarations + "#undef " + c_name + "\n" + question.definitions + text;
    const MacroAnswer &answer = _program.c_reader->ask(module, {.text = c, .tags = question.tags});

    if (!answer.problem.empty()) {
        error(sym.loc, "the C name '" + c_name + "' of " + describe_symbol(sym) + " clashes with the C of module '" +
                           module.name + "': libclang reports \"" + answer.problem + "\" (spec 3.6)");
    } else if (&module == sym.module && declares_object && external(sym) && found.value.line != nullptr) {
        // Its header would declare it again, which `-Wredundant-decls` reports; an `import c` header's declaration
        // reaches its importers too, an own line's only the module (spec 2.4). A prototype with attributes, which C's
        // may lack, stays; a variable's declaration has none.
        const Decl *printed_decl = sym.definition != nullptr ? sym.definition : sym.decl;  // as emit_declarations
        const DeclGroup &group = *printed_decl->group;
        sym.c_declared = sym.kind == SymbolKind::Variable ||
                         (std::ranges::all_of(group.attrs, is_cove_attribute) &&
                          std::ranges::all_of(printed_decl->attrs, is_cove_attribute));
    }
}

namespace {

/** How `module`'s C reads the definition of the C tag `tag` (TagInfo::c_layout). */
const std::string &layout_in(const Module &module, const TagInfo &tag) {
    auto other = tag.c_other_layouts.find(module.c_context);

    return other != tag.c_other_layouts.end() ? other->second : tag.c_layout;
}

/** The definition `module`'s C reads under the name of the C tag `tag`, its own or a typedef's; null for none. */
const TagInfo *definition_in(const Module &module, const TagInfo &tag) {
    const CMeaning &meaning = c_meaning(module, tag.name());
    const SemType *type = meaning.type.name != nullptr ? meaning.type.name->type : nullptr;
    const TagInfo *found = type != nullptr && type->kind == SemKind::Tag ? type->tag : meaning.tag_info;

    return found != nullptr && !found->c_declared_only && found->def == nullptr ? found : nullptr;
}

/**
 * The first parts (add_layout) that `there` and `here`, two layouts of one name, have apart: one name read otherwise, or
 * the parts at one index where only one has the name; empty for none. In `one` definition, another name for the same
 * member is no difference, nor is an enumerator that only one reads.
 */
std::pair<std::string, std::string> layout_difference(const std::string &there, const std::string &here, bool one) {
    std::array<std::vector<std::string>, 2> layouts;

    for (size_t i : {0U, 1U}) {
        for (auto part : std::views::split(i == 0 ? there : here, ';')) {
            layouts[i].emplace_back(part.begin(), part.end());
        }
    }

    for (size_t from : {0U, 1U}) {
        const std::vector<std::string> &others = layouts[1 - from];

        for (size_t i = 0; i < layouts[from].size(); i++) {
            const std::string &part = layouts[from][i];
            size_t name = part.find(" as ");
            auto same = std::ranges::find_if(
                others, [&](const std::string &other) { return other.starts_with(part.substr(0, name + 1)); });
            bool renamed = same == others.end();
            const std::string &other = renamed ? others[std::min(i, others.size() - 1)] : *same;
            bool enumerator = part.find(" at bit ") == part.npos;
            bool alike = renamed ? one && (enumerator || other.ends_with(part.substr(name))) : other == part;

            if (!alike) {
                return from == 0 ? std::pair{part, other} : std::pair{other, part};
            }
        }
    }

    return {};
}

} // namespace

void Checker::check_other_tags() {
    struct Mentioned {
        std::vector<std::pair<const TagInfo *, Loc>> tags{};  // each with its first mention
        std::unordered_set<const void *> seen{};              // the types, tags, inline functions and copies met
    };
    using Exprs = std::vector<const Expr *>;
    std::unordered_map<const Module *, Exprs> exprs;
    std::unordered_map<const Decl *, Exprs> bodies;
    std::unordered_map<const Module *, Mentioned> declared;  // by what one module uses of each

    // The tags `type` has, through pointers too, and those a struct it has holds by value.
    std::function<void(const SemType *, const Loc &, Mentioned &)> add_type = [&](const SemType *type, const Loc &loc,
                                                                                  Mentioned &out) {
        if (nests_too_deep(type) || !out.seen.insert(type).second) {
            return;
        }

        std::ranges::for_each(type_parts(type), [&](const SemType *part) { add_type(part, loc, out); });

        if (type->kind == SemKind::Tag && out.seen.insert(type->tag).second) {
            out.tags.emplace_back(type->tag, loc);
            const std::vector<Field> *fields = fields_of(*type->tag);

            for (const Field &field : fields != nullptr ? *fields : std::vector<Field>{}) {
                if (type->tag->def != nullptr && type->tag->sym != nullptr && type->tag->type_args.empty()) {
                    add_type(field.type, loc, declared[type->tag->sym->module]);
                }

                if (field.type->kind != SemKind::Pointer) {
                    add_type(field.type, loc, out);
                }
            }
        }
    };

    // The body of an inline or generic function, a `copy` of it, is compiled in the C of each module that uses it.
    std::function<void(const Expr &, const FunctionCopy *, const Loc &, Mentioned &)> add =
        [&](const Expr &expr, const FunctionCopy *copy, const Loc &loc, Mentioned &out) {
            const CopyCallee *call = _program.copies.callee(copy, &expr);
            const CopyCallee *callee = call != nullptr ? call : _program.copies.callee(copy, &expr.name);
            const Symbol *function = callee != nullptr ? callee->function : expr.called->callee.function();
            const Symbol *sym = function != nullptr ? function : expr.name.to.sym();
            const Decl *decl = sym == nullptr ? nullptr : sym->definition != nullptr ? sym->definition : sym->decl;
            const FunctionCopy *called = callee != nullptr ? callee->copy : nullptr;
            const void *body = called != nullptr ? static_cast<const void *>(called) : decl;
            add_type(expr.sem, loc, out);

            if (decl != nullptr) {
                add_type(decl_type(decl), loc, declared[sym->module]);
                bool copied = decl->is_function() && (sym->is_generic() || decl->group->is_inline);

                for (const Expr *inner : copied && out.seen.insert(body).second ? bodies[decl] : Exprs{}) {
                    add_type(inner->sem, loc, declared[sym->module]);
                    add(*inner, called, loc, out);
                }
            }
        };

    auto place = [](const CPlace &c) {
        return "'" + c.file.substr(c.file.rfind('/') + 1) + ":" + std::to_string(c.line) + "'";
    };

    for (const auto &[expr, module, function] : _mentions) {
        exprs[module].push_back(expr);
        bodies[function].push_back(expr);
    }

    for (const auto &module : _program.modules) {
        Mentioned mentioned;
        declared.clear();

        for (const Expr *expr : exprs[module.get()]) {
            add(*expr, nullptr, expr->loc, mentioned);
        }

        for (const auto &[tag, loc] : mentioned.tags) {
            bool several = _program.c_tags_read_otherwise.contains(without_keyword(tag->name()));
            const TagInfo *mine = several && tag->def == nullptr ? definition_in(*module, *tag) : nullptr;

            for (const Module *from : mine != nullptr ? reached_modules(*module) : std::vector<const Module *>{}) {
                if (!declared[from].seen.contains(tag) || definition_in(*from, *tag) != tag) {
                    continue;
                }

                const std::string &own = layout_in(*module, *mine);
                auto [there, here] = layout_difference(layout_in(*from, *tag), own, mine == tag);

                if (!there.empty()) {
                    warning(loc, "module '" + from->name + "' reads the '" + tag->name() + "' of " + place(tag->c_place) +
                                     " with " + there + ", but this module's C reads " +
                                     (mine == tag ? "it" : "the one of " + place(mine->c_place) + " in its place,") +
                                     " with " + here + ", so a value passed between the two is read wrong: import the "
                                     "same headers in both, in one order (spec 2.4)");
                    break;
                }
            }
        }
    }
}

void Checker::check_method_names() {
    std::set<uint32_t> captured;  // the offsets of the declarations a deferred call's error names

    for (const auto &[call, module, defers] : _method_calls) {
        std::set<const Symbol *> functions;  // what it calls, in each copy for a bound's

        if (call->called->callee.kind == Callee::Kind::Method) {
            functions.insert(called_function(*call));
        } else {
            for (const FunctionCopy &copy : _program.copies.found) {
                const CopyCallee *callee = _program.copies.callee(&copy, call);
                functions.insert(callee != nullptr ? callee->function : nullptr);
            }
        }

        const Loc &loc = call->kind == ExprKind::Call ? callee_ident(call).loc : call->loc;

        for (const Symbol *function : functions) {
            // A call of an `inline` method, or in an `[[inline]]` statement, calls a copy, whose name holds `__`.
            bool copy = call->always_inline || function == nullptr || function->is_exported_inline();
            auto named = [&](const Ident &name) { return !copy && name.name == function->c_name; };

            for (const auto &[name, end] : module->hiding_locals) {
                if (named(name) && name.loc.offset < loc.offset && loc.offset < end) {
                    error(loc, hidden_c_name_message(function->name, name.name, name.loc.line()));
                }
            }

            for (const MacroDefer &defer : module->macro_defers) {
                for (const auto &[name, tag] : defer.later) {
                    if (named(name) && !tag && std::ranges::count(defers, defer.stmt) != 0 &&
                        captured.insert(name.loc.offset).second) {
                        error(name.loc, capture_message(name.name, defer.stmt->loc.line(),
                                                        " through '" + function->name + "'"));
                    }
                }
            }
        }
    }
}

/**
 * The declaration a question about `sym`'s C name writes, standing for the one the generated C prints, after the Cove
 * tags its type names, which `question` gains, a tag without a name defined under its C spelling; empty when Cove
 * cannot spell it (spellable). A tag with a body defines one member of its own, as only its definition, not its
 * members, can conflict.
 */
std::string Checker::standing_declaration(const Symbol &sym, MacroQuestion &question) {
    if (sym.kind == SymbolKind::Tag) {
        std::string head = c_tag_key(sym.tag_kind, sym.c_name);
        std::string member = sym.tag_kind == TagKind::Enum ? " { cove_probe__ }" : " { char cove_probe__; }";

        return head + (sym.tag_def != nullptr && sym.tag_def->has_body ? member : "") + ";\n";
    }

    if (sym.kind == SymbolKind::EnumConstant) {
        return "enum { " + sym.c_name + " };\n";
    }

    const SemType *type = decl_type(sym.decl);

    if (!spellable(type)) {
        return "";
    }

    add_cove_tags(type, false, question);
    bool thread_local_group = (sym.decl->group->storage & STORAGE_THREAD_LOCAL) != 0;
    std::string storage = sym.kind == SymbolKind::Typedef   ? "typedef "
                          : !external(sym)                  ? "static "
                          : sym.kind == SymbolKind::Variable ? "extern "
                                                             : "";

    return storage + (thread_local_group ? "thread_local " : "") + c_declaration(type, sym.c_name, true) + ";\n";
}

} // namespace cove
