// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <array>
#include <limits>
#include <set>
#include <tuple>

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

/** The place after every own preprocessor line of a module's `.c`: a declaration meets C's wherever either stands. */
constexpr uint32_t AFTER_OWN_LINES = std::numeric_limits<uint32_t>::max();

/**
 * True if `sym` has external linkage in the generated C: a function, or a variable that is not `constexpr`, that is
 * not static or that a test file names (spec 7.9).
 */
bool external(const Symbol &sym) {
    bool constant = (sym.decl != nullptr && (sym.decl->group->storage & STORAGE_CONSTEXPR) != 0);
    bool object = sym.kind == SymbolKind::Function || (sym.kind == SymbolKind::Variable && !constant);

    return object && (!sym.is_static || sym.is_reached);
}

/**
 * True if `module`'s generated C holds a declaration of `sym`: its own module, the modules whose `.c` includes its
 * module's header for a function or variable that one declares, and those whose types header includes its module's for
 * a type or enumerator (spec 2.4).
 */
bool prints(const Program &program, const Module &module, const Symbol &sym) {
    if (&module == sym.module) {
        return true;
    }

    if (sym.kind != SymbolKind::Function && sym.kind != SymbolKind::Variable) {
        return program.includes_types_of(module.component, sym.module->component);
    }

    std::vector<const Module *> included;
    add_imports(included, module);

    return external(sym) && std::ranges::find(included, sym.module) != included.end();
}

/** True if `entry` declares `name` as a function or a variable with external linkage, which the linker joins. */
bool declares_function_or_variable(const CDeclarations &entry, const std::string &name) {
    auto found = entry.values.find(name);
    bool object = found != entry.values.end() &&
                  (found->second.kind == CKind::Function || found->second.kind == CKind::Variable);

    return object && !found->second.internal;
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
 * of each module, then each module's own `#define`s against its Cove names (spec 2.4, 3.6).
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

    for (const auto &module : _program.modules) {
        check_own_macro_spellings(*module);
    }
}

/**
 * Report each own `#define` of `module` that spells a name the module sees unqualified as a Cove declaration whose C
 * name is another spelling: its expansion is C, which looks the spelling up where it expands, and the generated C has
 * no declaration of it there (spec 2.4).
 */
void Checker::check_own_macro_spellings(const Module &module) {
    const Context *context = module.c_context;
    std::set<std::tuple<std::string, uint32_t, std::string>> reported;  // each macro definition and name once

    for (size_t d = 0; context != nullptr && d < context->own_macros.size(); ++d) {
        for (const auto &[name, macro] : context->own_macros[d].macros) {
            for (const std::string &use : macro.directive != 0 ? macro.lookups : std::vector<std::string>{}) {
                const Symbol *sym = find_unqualified(module.scope, use);
                bool other = sym != nullptr && !sym->c_name.empty() && sym->c_name != use;

                if (other && reported.emplace(name, macro.directive, use).second) {
                    uint32_t line = module.directive_lines[macro.directive - 1].first;
                    Loc at{.file = module.file.get(), .line = line, .col = 1};
                    error(at, "'#define " + name + "' spells '" + use + "', but the generated C names the Cove " +
                                  "declaration '" + use + "' '" + sym->c_name + "', so the expansion does not reach " +
                                  "it; pass it as an argument of a function-like macro (spec 2.4)");
                }
            }
        }
    }
}

/**
 * Check `sym`'s C name in `module`'s C file: where the module's generated C holds the declaration (`printed`), no macro
 * may replace the name and no C declaration may conflict with it; elsewhere a function or variable with external
 * linkage may not conflict with a C function or variable of the name, as the linker joins them (C23 6.2.7). libclang
 * decides the conflict, reading a declaration that stands for Cove's after the C file.
 */
void Checker::check_c_name(const Module &module, Symbol &sym, bool printed) {
    const std::string &c_name = sym.c_name;
    std::string subject =
        describe_symbol(sym) + " cannot have the C name '" + c_name + "' in module '" + module.name + "'";
    bool object = sym.kind == SymbolKind::Function || sym.kind == SymbolKind::Variable;
    const SemType *type = object ? decl_type(sym.decl) : nullptr;
    bool called = sym.kind == SymbolKind::Function || (type != nullptr && type->kind == SemKind::Pointer &&
                                                       type->base->kind == SemKind::Function);

    for (auto [scope, line] : {std::pair{MacroScope::Types, 0U}, std::pair{MacroScope::Code, AFTER_OWN_LINES}}) {
        const CName *macro = printed ? macro_at(_program, module, c_name, scope, line).macro : nullptr;

        if (macro != nullptr && (!macro->function_like || called)) {
            error(sym.loc, macro_collision_message(module, subject, *macro, false));

            return;
        }
    }

    CFileDeclaration found = find_in_c_file(module, c_name);
    const CDeclarations *entry = found.entry;
    bool internal = entry != nullptr && entry->values.contains(c_name) && entry->values.at(c_name).internal;

    // A static C declaration gives the generated C's declaration after it internal linkage too (C23 6.2.2).
    if (printed && external(sym) && internal) {
        error(sym.loc, subject + ": the module's C file declares it 'static', which gives the generated C's "
                                 "declaration of it there internal linkage (C23 6.2.2, spec 3.6)");

        return;
    }

    bool declares_object = entry != nullptr && declares_function_or_variable(*entry, c_name);
    auto declares_tag = [&](TagKind kind) { return find_in_c_file(module, c_tag_key(kind, c_name)).entry != nullptr; };
    bool declared = sym.kind == SymbolKind::Tag ? printed && std::ranges::any_of(TAG_KINDS, declares_tag)
                    : printed                   ? entry != nullptr
                                                : external(sym) && declares_object;

    if (!declared || _program.c_reader == nullptr) {
        return;
    }

    MacroQuestion question;
    std::string text = standing_declaration(sym, question);

    if (text.empty()) {
        return;
    }

    std::string snippet = question.declarations + "#undef " + c_name + "\n" + text;
    const MacroAnswer &answer = _program.c_reader->ask(module, snippet, question.tags, AFTER_OWN_LINES);

    if (!answer.problem.empty()) {
        error(sym.loc, "the C name '" + c_name + "' of " + describe_symbol(sym) + " clashes with the C of module '" +
                           module.name + "': libclang reports \"" + answer.problem + "\" (spec 3.6)");
    } else if (&module == sym.module && declares_object && external(sym) && found.line != nullptr) {
        // Its header would declare it again, which `-Wredundant-decls` reports; an `import c` header's declaration
        // reaches its importers too, an own line's only the module (spec 2.4). A prototype with attributes, which C's
        // may lack, stays; a variable's declaration has none.
        const Decl *printed_decl = sym.definition != nullptr ? sym.definition : sym.decl;  // as emit_declarations
        const DeclGroup &group = *printed_decl->group;
        sym.c_declared = sym.kind == SymbolKind::Variable ||
                         (!group.is_noreturn && std::ranges::all_of(group.attrs, is_cove_attribute) &&
                          std::ranges::all_of(printed_decl->attrs, is_cove_attribute));
    }
}

/**
 * The declaration a question about `sym`'s C name writes, standing for the one the generated C prints, after the Cove
 * tags its type names, which `question` gains; empty when Cove cannot spell it (spellable). A tag with a body defines
 * one member of its own, as only its definition, not its members, can conflict.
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
