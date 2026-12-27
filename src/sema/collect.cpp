// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/collect.h"

#include <algorithm>
#include <set>

#include "sema/collect_internal.h"
#include "sema/index.h"
#include "sema/lookup.h"
#include "support/diag.h"

namespace cove {

bool Symbol::is_type() const {
    return kind == SymbolKind::Typedef || kind == SymbolKind::Tag;
}

bool PrintedNames::claim(const std::string &c_name, bool tag, PrintedName name) {
    auto [it, inserted] = _names.try_emplace((tag ? "tag " : "") + c_name, name);
    const PrintedName &other = it->second;

    if (inserted || (other.owner == name.owner && other.args == name.args)) {
        return true;
    }

    error(name.loc, "the C symbol name '" + c_name + "' of " + name.what + " collides with " + other.what +
                        " in module '" + other.module->name + "'");

    if (other.loc.file != name.loc.file || other.loc.offset != name.loc.offset) {
        note(other.loc, "other declaration is here");
    }

    return false;
}

const std::vector<TypeParam> *Symbol::type_params() const {
    const std::vector<TypeParam> *params = kind == SymbolKind::Function && decl != nullptr ? &decl->type_params.get()
                                           : kind == SymbolKind::Tag && tag_def != nullptr ? &tag_def->type_params
                                                                                           : nullptr;

    return params != nullptr && !params->empty() ? params : nullptr;
}

const std::vector<TypeParam> *Symbol::impl_type_params() const {
    bool in_generic_impl = kind == SymbolKind::Function && impl != nullptr && !impl->decl->type_params.empty();

    return in_generic_impl ? &impl->decl->type_params : nullptr;
}

bool Symbol::is_generic() const {
    return type_params() != nullptr || impl_type_params() != nullptr;
}

bool Symbol::is_c_struct() const {
    return kind == SymbolKind::Tag && module == nullptr;
}

bool Symbol::is_exported_inline() const {
    return kind == SymbolKind::Function && !is_static && definition != nullptr && definition->group->is_inline &&
           !definition->has_va_param() && !is_generic();
}

bool Symbol::is_constexpr_object() const {
    return kind == SymbolKind::Variable && decl != nullptr && (decl->group->storage & STORAGE_CONSTEXPR) != 0;
}

bool Symbol::is_types_header_constant() const {
    return is_constexpr_object() && object_use.name.empty();
}

bool is_std(const Symbol *sym, std::string_view module, std::string_view name) {
    return sym != nullptr && sym->name == name && sym->module != nullptr && sym->module->name == module;
}

Symbol *defined_constant(const DeclGroup &group) {
    Symbol *sym = group.decl != nullptr ? group.decl->sym : nullptr;

    return sym != nullptr && sym->is_constexpr_object() ? sym : nullptr;
}

Symbol *ModuleScope::find_own(const std::string &name) const {
    auto it = symbols.find(name);

    return it == symbols.end() ? nullptr : it->second.get();
}

std::string describe_symbol(const Symbol &sym) {
    switch (sym.kind) {
    case SymbolKind::Function:
        return "function '" + (sym.impl != nullptr ? impl_function_spelling(sym) : sym.name) + "'";
    case SymbolKind::Variable:
        return "variable '" + sym.name + "'";
    case SymbolKind::Typedef:
        return "typedef '" + sym.name + "'";
    case SymbolKind::Tag:
        return std::string(tag_keyword(sym.tag_kind)) + " '" + sym.name + "'";
    case SymbolKind::EnumConstant:
        return "enumerator '" + sym.name + "'";
    case SymbolKind::Trait:
        return "trait '" + sym.name + "'";
    }

    return "'" + sym.name + "'";
}

namespace {

bool is_c_identifier(const std::string &name) {
    if (name.empty() || std::isdigit(static_cast<unsigned char>(name[0])) != 0) {
        return false;
    }

    return std::all_of(name.begin(), name.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
    });
}

} // namespace

std::string export_name(const Attributes &group_attrs, const Attributes &decl_attrs) {
    const Attribute *attr = find_attribute(decl_attrs, "export");

    if (attr == nullptr) {
        attr = find_attribute(group_attrs, "export");
    }

    if (attr == nullptr) {
        return "";
    }

    std::string args = attr->args.size() == 1 ? attr->args[0] : "";
    bool quoted = args.size() >= 2 && args.front() == '"' && args.back() == '"';
    std::string name = quoted ? args.substr(1, args.size() - 2) : "";

    if (!is_c_identifier(name)) {
        error(attr->loc, "[[export]] takes one string naming a C identifier, as in [[export(\"c_name\")]]");

        return "";
    }

    // Every generated name holds `__`, so no export can take a copy's, an instance's or a mangled symbol's (spec 3.6).
    if (name.find("__") != std::string::npos) {
        error(attr->loc, "an [[export]] name may not contain '__', which marks the names Cove generates (spec 3.6)");

        return "";
    }

    return name;
}

namespace {

/** Builds one module's symbol table from its top-level declarations. */
class ModuleCollector {
public:
    explicit ModuleCollector(Module &module) : _module(module), _scope(module.scope) {}

    void collect() {
        for (DeclGroup *group : _module.ast.items) {
            if (group->kind == GroupKind::Trait) {
                declare_trait(group->trait);

                continue;
            }

            // Impl blocks are collected program-wide once imports are bound (collect_impls).
            if (group->kind != GroupKind::Declarations) {
                continue;
            }

            collect_tag(group);

            if (Decl *decl = group->decl; decl != nullptr) {
                collect_decl(group, decl);
            }
        }
    }

private:
    /** Declare the tag a group defines or forward-declares, and the constants of an enum it defines. */
    void collect_tag(DeclGroup *group) {
        if (group->base->kind != TypeKind::Tag) {
            return;
        }

        TagDecl *tag = group->base->tag;
        const Attribute *lead = group->decl == nullptr ? find_attribute(group->attrs, "export") : nullptr;

        // As in C23, an attribute before `struct` in a declaration with no declarator belongs to no declaration.
        if (lead != nullptr) {
            warning(lead->loc, "[[export]] before the tag keyword belongs to no declaration and is ignored; write it "
                               "after the keyword, as in 'struct [[export(\"c_name\")]] S' (spec 3.6)");
        }

        if (tag->has_body && tag->has_name()) {
            declare_tag(tag, group, true);
        } else if (!tag->has_body && tag->has_name() && group->decl == nullptr && !tag->name.is_qualified()) {
            declare_tag(tag, group, false);
        }

        if (tag->has_body && tag->kind == TagKind::Enum) {
            declare_enumerators(tag, group);
        }
    }

    Symbol *declare_tag(TagDecl *tag, DeclGroup *group, bool is_definition) {
        const Ident &name = tag->name.segments[0];
        Symbol *sym = _scope.find_own(name.name);

        if (sym == nullptr) {
            sym = add_symbol(SymbolKind::Tag, name, c_name_for(name.name, tag->attrs, {}, false));
            sym->tag_kind = tag->kind;
        } else if (sym->kind != SymbolKind::Tag || sym->tag_kind != tag->kind) {
            report_redeclaration(name, *sym);

            return sym;
        } else if (is_definition && sym->tag_def != nullptr) {
            report_redefinition(name, *sym);

            return sym;
        } else if (std::string exported = export_name(tag->attrs, {}); !exported.empty()) {
            // A declaration before this one may lack the name, but not give another.
            if (sym->c_name != exported && sym->c_name != c_name_for(name.name, {}, {}, false)) {
                error(find_attribute(tag->attrs, "export")->loc,
                      "'" + name.name + "' is exported as '" + exported + "' here, but as '" + sym->c_name +
                          "' by a declaration before; give it one name (spec 3.6)");
            }

            sym->c_name = std::move(exported);
        }

        if (is_definition) {
            sym->tag_def = tag;
            sym->type_group = group;
            sym->loc = name.loc;
        }

        return sym;
    }

    /** Declare a trait (spec 3.3) and check its function declarations. */
    void declare_trait(TraitDecl *trait) {
        const Ident &name = trait->name;

        if (Symbol *existing = _scope.find_own(name.name)) {
            report_redeclaration(name, *existing);

            return;
        }

        Symbol *sym = add_symbol(SymbolKind::Trait, name, "");
        sym->trait_def = trait;
        trait->sym = sym;

        std::unordered_map<std::string, const Decl *> seen;

        for (const DeclGroup *item : trait->items) {
            if (const Decl *decl = item->decl; decl != nullptr) {
                if (auto [it, inserted] = seen.emplace(decl->name.name, decl); !inserted) {
                    error(decl->name.loc, "redefinition of '" + decl->name.name + "'");
                    note(it->second->name.loc, "previous definition is here");
                }

                warn_trait_discardable(*trait, *decl);
            }
        }
    }

    /**
     * Must-use is decided by each impl's own function (spec 6), so `[[discardable]]` on a trait declaration does
     * nothing; say so rather than ignore it silently.
     */
    static void warn_trait_discardable(const TraitDecl &trait, const Decl &decl) {
        const Attribute *attr = find_attribute(decl.attrs, "discardable");

        if (attr == nullptr) {
            attr = find_attribute(decl.group->attrs, "discardable");
        }

        if (attr != nullptr) {
            warning(attr->loc, "'[[discardable]]' on trait function '" + trait.name.name + "::" + decl.name.name +
                                   "' has no effect; put it on the function in each impl (spec 6)");
        }
    }

    void declare_enumerators(TagDecl *tag, DeclGroup *group) {
        for (Enumerator &enumerator : tag->enumerators) {
            if (Symbol *existing = _scope.find_own(enumerator.name.name)) {
                report_redeclaration(enumerator.name, *existing);

                continue;
            }

            Symbol *sym = add_symbol(SymbolKind::EnumConstant, enumerator.name, c_name_for(enumerator.name.name, {}, {}, false));
            sym->type_group = group;
            enumerator.sym = sym;
            sym->enumerator = &enumerator;
        }
    }

    void collect_decl(DeclGroup *group, Decl *decl) {
        bool is_typedef = (group->storage & STORAGE_TYPEDEF) != 0;
        SymbolKind kind = is_typedef ? SymbolKind::Typedef : decl->is_function() ? SymbolKind::Function : SymbolKind::Variable;

        if (is_typedef && collect_tag_alias(group, decl)) {
            return;
        }

        Symbol *sym = _scope.find_own(decl->name.name);

        // One declaration per name, as a name may be used before its declaration (spec 2.3, 7.1).
        if (sym != nullptr) {
            if (sym->kind != kind) {
                report_redeclaration(decl->name, *sym);
            } else if (kind == SymbolKind::Typedef ||
                       (sym->definition != nullptr && (decl->has_body || decl->has_init))) {
                report_redefinition(decl->name, *sym);
            } else {
                error(decl->name.loc, "'" + sym->name + "' is declared again here; it is declared on line " +
                                          std::to_string(sym->loc.line()) + ", and a name may be used before its "
                                          "declaration (spec 2.3), so Cove takes one declaration of it: keep the "
                                          "definition (spec 7.1)");
                note(sym->loc, "the first declaration is here");
            }

            return;
        }

        sym = add_symbol(kind, decl->name,
                         c_name_for(decl->name.name, group->attrs, decl->attrs, kind == SymbolKind::Function));
        sym->decl = decl;
        sym->is_static = (group->storage & STORAGE_STATIC) != 0 || sym->is_constexpr_object();

        if (kind == SymbolKind::Typedef || sym->is_constexpr_object()) {
            sym->type_group = group;
        }

        // A typedef that declares a tag without a name, as itself or through pointers, gives it its C name as its tag
        // (TagDecl::typedef_sym, spec 7.4).
        if (TagDecl *tag = group->defined_tag(); kind == SymbolKind::Typedef && tag != nullptr && !tag->has_name() &&
                                                 under_pointers(decl->type) == group->base) {
            tag->typedef_sym = sym;
        }

        if (decl->has_body || decl->has_init) {
            sym->definition = decl;
        }

        decl->sym = sym;
    }

    /**
     * Handle `typedef struct X X;`, the one typedef that may share a name with a tag (spec 7.1): both names denote
     * the same type, so the typedef becomes an alias of the tag symbol, and can add nothing to the type.
     */
    bool collect_tag_alias(DeclGroup *group, Decl *decl) {
        bool plain_tag = decl->type == group->base && group->base->kind == TypeKind::Tag;

        if (!plain_tag) {
            return false;
        }

        TagDecl *tag = group->base->tag;

        if (!tag->has_name() || tag->name.is_qualified() || tag->name.segments[0].name != decl->name.name) {
            return false;
        }

        std::string type = "'" + std::string(tag_keyword(tag->kind)) + " " + decl->name.name + "'";
        std::string quals = qualifiers_text(group->base->quals, Spelling::Cove);
        std::string lost;

        if (!quals.empty()) {
            lost = "'" + quals.substr(0, quals.size() - 1) + "'; give the typedef another name";
        } else if (!group->attrs.empty() || !decl->attrs.empty() || !tag->attrs.empty()) {
            lost = "an attribute; write it on the definition of " + type;
        }

        if (!lost.empty()) {
            error(decl->name.loc, "'" + decl->name.name + "' names " + type +
                                      " itself, so this typedef cannot give it " + lost + " (spec 7.1)");
        }

        decl->sym = declare_tag(tag, group, tag->has_body);

        return true;
    }

    /**
     * The C name of a module-level symbol (spec 3.6): the `[[export]]` name, else `main` for a function named `main`
     * (the entry point the C runtime calls by name, never mangled), else the module prefix and the name.
     */
    std::string c_name_for(const std::string &name, const Attributes &group_attrs, const Attributes &decl_attrs,
                           bool is_function) {
        if (std::string exported = export_name(group_attrs, decl_attrs); !exported.empty()) {
            return exported;
        }

        if (is_function && name == "main") {
            return "main";
        }

        return _module.mangle_prefix + "__" + name;
    }

    Symbol *add_symbol(SymbolKind kind, const Ident &name, std::string c_name) {
        auto sym = std::make_unique<Symbol>();
        sym->kind = kind;
        sym->name = name.name;
        sym->module = &_module;
        sym->loc = name.loc;
        sym->c_name = std::move(c_name);

        Symbol *raw = sym.get();
        _scope.symbols[name.name] = std::move(sym);

        return raw;
    }

    void report_redeclaration(const Ident &name, const Symbol &previous) {
        error(name.loc, "'" + name.name + "' redeclared as a different kind of symbol");
        note(previous.loc, "previous declaration is " + describe_symbol(previous));
    }

    void report_redefinition(const Ident &name, const Symbol &previous) {
        error(name.loc, "redefinition of '" + name.name + "'");
        note(previous.loc, "previous definition is here");
    }

    Module &_module;
    ModuleScope &_scope;
};

/** Record a file-level binding in `bindings`, where each was introduced; binding a name twice is an error. */
bool bind_name(std::unordered_map<std::string, Loc> &bindings, const std::string &name, const Loc &loc) {
    if (auto it = bindings.find(name); it != bindings.end()) {
        error_stopping(loc, "'" + name + "' is already bound by another import in this file");
        note(it->second, "previous binding is here");

        return false;
    }

    bindings[name] = loc;

    return true;
}

/**
 * Bind the names a selective import lists (spec 2.5), each under its `as` alias if it has one. They share the file's
 * namespace with the module's own declarations, so a clash with one of those is an error; module names are a
 * namespace of their own. A listed C name or macro the module exposes is checked but not bound, since the file already
 * sees it, and cannot be renamed.
 */
void bind_selected_names(Module &module, std::unordered_map<std::string, Loc> &bindings, const Import &import,
                         Module &target) {
    for (const ImportedName &name : import.names) {
        // A C name the module exposes is visible here already (spec 2.5).
        if (meaning_in(module, target, name.name).c != nullptr) {
            if (name.binding != name.name) {
                error(name.binding_loc, "'" + name.name + "' is a C name, which cannot be renamed with 'as' (spec 2.5)");
            }

            continue;
        }

        Symbol *sym = lookup_exported(module, target, name.name, name.loc, NameUse::Any);

        if (sym == nullptr) {
            continue;
        }

        Symbol *own = module.scope.find_own(name.binding);

        if (own != nullptr) {
            error(name.binding_loc, "imported name '" + name.binding + "' clashes with " + describe_symbol(*own) +
                                        " declared in this module");
            note(own->loc, "declared here");
        } else if (bind_name(bindings, name.binding, name.binding_loc)) {
            module.scope.imported[name.binding] = {sym, &name, {&import}};
        }
    }
}

/** A declaration a `*` import brings (spec 2.5), with the import. */
struct WildcardName {
    Symbol *sym = nullptr;
    const Import *import = nullptr;
};

/**
 * Add to `names` what `import { * };` of `import.target` brings (spec 2.5): for each name declared in the module or a
 * module it re-exports, the non-static declarations whose name does not start with `_` that `target::name` names, each
 * with the import, or an empty entry when there are none.
 */
void add_wildcard_names(const Import &import, std::unordered_map<std::string, std::vector<WildcardName>> &names) {
    const Module &target = *import.target;
    std::vector<const Module *> modules{&target};
    modules.insert(modules.end(), target.reexports.begin(), target.reexports.end());

    for (const Module *module : modules) {
        for (const auto &[name, declared] : module->scope.symbols) {
            std::vector<WildcardName> &candidates = names[name];

            for (Symbol *found : meaning_in(target, target, name).cove) {
                bool seen = std::ranges::count_if(candidates, [&](const WildcardName &c) {
                    return c.sym == found && c.import == &import;
                }) > 0;

                if (!found->is_static && !name.starts_with('_') && !seen) {
                    candidates.push_back({found, &import});
                }
            }
        }
    }
}

/**
 * Bind what the file's `*` imports bring, after every list: a declaration of the module or a listed name, Cove or C,
 * hides one; a name whose candidates hold one declaration is bound with each import that brings it, and one two
 * declarations give goes to `ambiguous_imports`, reported where used (spec 2.5).
 */
void bind_wildcard_names(Module &module, const std::unordered_map<std::string, std::vector<WildcardName>> &names) {
    ModuleScope &scope = module.scope;

    for (const auto &[name, found] : names) {
        auto lists = [&](const auto &line) { return std::ranges::count(line.names, name, &ImportedName::binding) > 0; };

        if (found.empty() || scope.find_own(name) != nullptr || std::ranges::any_of(module.imports.imports, lists)) {
            continue;
        }

        std::vector<Symbol *> symbols;
        ImportBinding binding{found[0].sym, nullptr, {}};

        for (const WildcardName &each : found) {
            binding.imports.push_back(each.import);

            if (std::ranges::find(symbols, each.sym) == symbols.end()) {
                symbols.push_back(each.sym);
            }
        }

        if (symbols.size() == 1) {
            scope.imported[name] = std::move(binding);
        } else {
            scope.ambiguous_imports[name] = std::move(symbols);
        }
    }
}

/**
 * Report an export list entry that no import line gives and that is no C name of the file's own headers (spec 2.2):
 * a declaration of the module itself, a name an import gives other than by its list, with the `m::n` to write, or
 * nothing the file sees.
 */
void report_unexported_entry(const Module &module, const ExportedName &entry) {
    const std::string &name = entry.name;

    if (module.scope.find_own(name) != nullptr) {
        error(entry.loc, "'" + name + "' is declared in this module, which exports it unless it is static; an export "
                                      "list names what comes from imports and C headers (spec 2.2)");

        return;
    }

    for (const Import &import : module.imports.imports) {
        NameMeaning found = import.target != nullptr ? meaning_in(module, *import.target, name) : NameMeaning{};

        if (found.c != nullptr || !found.cove.empty()) {
            error(entry.loc, "'" + name + "' is bound by no import list of this file; write 'export { " +
                                 import.binding + "::" + name + " };' (spec 2.2)");

            return;
        }
    }

    error(entry.loc, "no import or C header of this file gives '" + name + "' (spec 2.2)");
}

/**
 * Check each export list entry once every module's declarations are known (spec 2.2): `m::n` names what `m::n` names,
 * a Cove declaration or a C name `m` passes on; a bare entry an import list binds is checked by that list; any other
 * names a C name of the file's own headers.
 */
void check_exported_names(Module &module) {
    for (const Export &line : module.imports.exports) {
        for (const ExportedName &entry : line.names) {
            const Module *target = entry.import != nullptr ? entry.import->target : nullptr;

            if (entry.import == nullptr && !owns(module, entry.name)) {
                report_unexported_entry(module, entry);
            } else if (target != nullptr && !entry.qualifier.empty() &&
                       meaning_in(module, *target, entry.name).c == nullptr) {
                lookup_exported(module, *target, entry.name, entry.loc, NameUse::Any);
            }
        }
    }
}

/**
 * Check a doc statement's entry and record what it documents in Program::documented_c (spec 2.8): it names a C name,
 * tag or member of the module's own headers, once in the program, a member once whatever names its struct or union;
 * in an `optional` statement, one the module's C file does not declare, or a member its struct or union lacks,
 * documents nothing.
 */
void check_c_doc_entry(Program &program, const Module &module, const CDoc &statement, CDocEntry &entry) {
    bool member = !entry.member.name.empty();
    std::string base = entry.base();
    const CMeaning &c = c_meaning(module, base);
    auto declared = c_declared(owns(module, base) ? c : CMeaning{});
    find_c_doc_entry(declared ? declared->second : nullptr, owns(module, base) ? c.tag_info : nullptr, entry);
    bool owner = entry.keyword.empty() ? entry.c_name != nullptr : entry.tag != nullptr;

    if (member ? entry.field != nullptr : owner) {
        // A member by its declaration's place and key, which a tag and each typedef of it name alike.
        const CPlace *field = entry.field != nullptr ? &entry.field->c_place : nullptr;
        std::string documented = field == nullptr ? entry.key()
                                                  : field->file + ':' + std::to_string(field->line) + ':' +
                                                        std::to_string(field->col) + '.' + c_doc_key(entry);
        auto [first, added] = program.documented_c.try_emplace(documented, DocumentedC{&module, &statement, &entry});

        if (!added) {
            error(entry.loc, "'" + entry.key() + "' is documented already, in module '" + first->second.module->name +
                                 "' (spec 2.8)");
            note(first->second.entry->loc, "documented here");
        }
    } else if (statement.optional && (owner || !c.in_file)) {
        return;
    } else if (member && owner) {
        error(entry.loc, "'" + base + "' has no member '" + entry.member.name + "' (spec 2.8)");
    } else {
        error(entry.loc, "'" + base + "' is not a C name of this module's own headers: a doc statement documents what "
                         "its module's 'import c' lines bring (spec 2.8)");
    }
}

/** Check each doc statement of `module` (spec 2.8): its doc comment, then each entry (check_c_doc_entry). */
void check_c_docs(Program &program, Module &module) {
    for (CDoc &statement : module.ast.c_docs) {
        statement.doc = doc_comment(module.comments, statement.loc.line(), statement.end.line());

        if (statement.doc.line == 0) {
            error(statement.loc, "this doc statement has no doc comment: write one directly above it, or at the end of "
                                 "its line (spec 2.8)");

            continue;
        }

        for (CDocEntry &entry : statement.entries) {
            check_c_doc_entry(program, module, statement, entry);
        }
    }
}

/** Bind the names the file's imports give, once every module's declarations are collected (bind_import_modules). */
void bind_imports(Module &module) {
    std::unordered_map<std::string, Loc> imported_names; // where each selectively imported name was bound
    std::unordered_map<std::string, std::vector<WildcardName>> wildcard_names; // what `*` imports bring, by name

    for (const Import &import : module.imports.imports) {
        if (import.target == nullptr) {
            continue;
        }

        bind_selected_names(module, imported_names, import, *import.target);

        if (import.is_wildcard) {
            add_wildcard_names(import, wildcard_names);
        }
    }

    bind_wildcard_names(module, wildcard_names);
    check_exported_names(module);
}

/**
 * Whole-program check that no two symbols print the same C name (spec 3.6), tags apart from other names, a function's
 * results struct (spec 7.4) a tag of its own, and so is a typedef's C name where the generated C gives it to a tag
 * without a name: identifiers cannot contain `__`, but leading or trailing underscores can still join into the same
 * string, and [[export]] names can collide. Those of copies and instances are claimed by find_copies.
 */
void claim_symbol_names(Program &program) {
    for (const Symbol *sym : printed_symbols(program)) {
        PrintedName name{sym, {}, describe_symbol(*sym), sym->module, sym->loc};
        program.printed_names.claim(sym->c_name, sym->kind == SymbolKind::Tag, name);
        const TagDecl *tag = sym->kind == SymbolKind::Typedef ? sym->decl->group->defined_tag() : nullptr;

        // The generated C gives a tag without a name the C name of the typedef that declares it (TagDecl::typedef_sym).
        if (tag != nullptr && tag->typedef_sym == sym) {
            name.what = "the tag of " + name.what;
            program.printed_names.claim(sym->c_name, true, name);
        }

        bool results = sym->kind == SymbolKind::Function && sym->decl->group->base->kind == TypeKind::Results;

        if (results && !sym->is_generic()) {
            name.what = "the results struct of " + name.what;
            program.printed_names.claim(sym->c_name + "__ret", true, name);
        }
    }
}

} // namespace

void find_c_doc_entry(const CName *c_name, TagInfo *tag, CDocEntry &entry) {
    const SemType *type = c_name != nullptr && c_name->kind == CKind::Typedef ? c_name->type : nullptr;
    entry.c_name = c_name;
    entry.tag = type != nullptr && type->kind == SemKind::Tag ? type->tag : tag;
    entry.field = nullptr;

    if (entry.tag != nullptr && !entry.member.name.empty()) {
        auto field = std::ranges::find(entry.tag->fields, entry.member.name, &Field::name);
        entry.field = field != entry.tag->fields.end() ? &*field : nullptr;
    }
}

std::string c_doc_key(const CDocEntry &entry) {
    if (entry.field != nullptr) {
        return entry.tag->name() + '.' + entry.member.name;
    }

    return entry.base();
}

std::vector<Symbol *> printed_symbols(const Program &program) {
    std::vector<Symbol *> all;

    for (const auto &module : program.modules) {
        for (const auto &[name, sym] : module->scope.symbols) {
            // Traits have no C symbol.
            if (sym->kind != SymbolKind::Trait) {
                all.push_back(sym.get());
            }
        }

        for (const auto &sym : module->scope.impl_functions) {
            all.push_back(sym.get());
        }
    }

    std::sort(all.begin(), all.end(), [](const Symbol *a, const Symbol *b) {
        return a->module->index != b->module->index ? a->module->index < b->module->index : a->loc.offset < b->loc.offset;
    });

    return all;
}

bool bind_import_modules(Module &module) {
    std::unordered_map<std::string, Loc> module_names;  // where each module name was bound
    bool ok = true;

    for (const Import &import : module.imports.imports) {
        if (import.target == nullptr) {
            continue;
        }

        if (bind_name(module_names, import.binding, import.binding_loc)) {
            module.scope.module_bindings[import.binding].imports = {&import};
        } else {
            ok = false;
        }
    }

    return ok;
}

namespace {

/**
 * The first name in `type`, through pointers and type arguments, that spells `Self` or a type parameter of `generic`,
 * or of the impl `impl` (null for none) that declares it; null if there is none.
 */
const NamePath *named_type_param(const Type &type, std::span<const TypeParam> generic, const ImplDecl *impl) {
    if (type.kind == TypeKind::Pointer) {
        return named_type_param(*type.base, generic, impl);
    }

    if (type.kind != TypeKind::Named) {
        return nullptr;
    }

    const std::string &name = type.name.segments[0].name;
    auto spells = [&](const TypeParam &param) { return param.name.name == name; };
    bool in_impl = impl != nullptr && std::ranges::any_of(impl->type_params, spells);

    if (!type.name.is_qualified() && (name == "Self" || std::ranges::any_of(generic, spells) || in_impl)) {
        return &type.name;
    }

    for (const Type *arg : type.name.type_args) {
        if (const NamePath *found = named_type_param(*arg, generic, impl)) {
            return found;
        }
    }

    return nullptr;
}

/**
 * Lower the type-parameter defaults of every generic struct and function once, before impl heads, which take them,
 * are collected (spec 8.2): first each that names `Self` or a type parameter is reported, and counts as read, then
 * type_default reads the others, reporting each that cannot be read.
 *
 * @returns true if every default could be lowered.
 */
bool lower_type_defaults(Program &program) {
    int errors_before = error_count();

    for (bool reading : {false, true}) {
        for (const auto &module : program.modules) {
            auto lower = [&](std::span<TypeParam> params, const ImplDecl *impl, const std::string &generic) {
                for (TypeParam &param : params) {
                    const NamePath *named = param.default_type != nullptr && !reading
                                                ? named_type_param(*param.default_type, params, impl)
                                                : nullptr;

                    if (named != nullptr) {
                        error(named->loc(), "a type parameter's default cannot name " +
                                                std::string(named->spelling() == "Self" ? "" : "type parameter ") +
                                                "'" + named->spelling() + "' (spec 8.2)");
                        param.default_read = true;
                    } else if (param.default_type != nullptr && reading) {
                        type_default(*module, param, generic, program.types);
                    }
                }
            };

            for (TagDecl &tag : module->ast.all<TagDecl>()) {
                lower(tag.type_params, nullptr, tag.name.spelling());
            }

            // Generic functions are declared at file scope or in an impl (spec 8.1).
            for (DeclGroup *group : module->ast.items) {
                const ImplDecl *impl = group->impl;
                std::span<DeclGroup *const> items = impl != nullptr ? std::span(impl->items) : std::span(&group, 1);

                for (DeclGroup *item : items) {
                    if (Decl *decl = item->decl; decl != nullptr) {
                        std::string in = impl != nullptr ? impl->target.spelling() + "::" : "";
                        lower(decl->type_params, impl, in + decl->name.name);
                    }
                }
            }
        }
    }

    return error_count() == errors_before;
}

}

bool collect_declarations(Program &program) {
    int errors_before = error_count();

    for (const auto &module : program.modules) {
        ModuleCollector(*module).collect();
    }

    for (const auto &module : program.modules) {
        bind_imports(*module);
    }

    program.names_bound = true;

    for (const auto &module : program.modules) {
        check_c_docs(program, *module);
    }

    // An impl head that takes a default which failed would be reported again, as a type it cannot name.
    if (lower_type_defaults(program)) {
        collect_impls(program);
    }

    claim_symbol_names(program);
    stop_since(errors_before);  // any error stops collection

    return error_count() == errors_before;
}

bool ModuleTypeOracle::names_type(std::string_view module, std::string_view name, bool called) const {
    NameMeaning found = meaning(_module, module, std::string(name));

    if (found.c != nullptr) {
        const CName *c = found.c->used(true, called);

        return c != nullptr && c->is_type();
    }

    // An ambiguous name that may be a type parses as one, so name resolution reports the ambiguity (spec 2.5).
    return std::ranges::any_of(found.cove, [&](const Symbol *sym) {
        return sym->is_type() && (module.empty() || !sym->is_static);
    });
}

bool ModuleTypeOracle::declares(std::string_view module, std::string_view name) const {
    std::string text(name);
    NameMeaning found = meaning(_module, module, text);

    if (!module.empty() && found.import == nullptr) {
        return declares("", module);  // `S::make` of a struct `S`
    }

    if (found.c == nullptr || !module.empty()) {
        return found.c != nullptr || !found.cove.empty();
    }

    return text.starts_with("__") ||  // the C compiler's own, as `__LINE__`, are in no list
           found.c->visible || found.c->in_file || found.c->macro.name != nullptr ||
           exported_c_symbol(_module, text) != nullptr;
}

const CName *ModuleTypeOracle::function_macro(std::string_view module, std::string_view name) const {
    const CMeaning *c = meaning(_module, module, std::string(name)).c;
    const CName *macro = c != nullptr ? c->macro.name : nullptr;

    return macro != nullptr && macro->function_like ? macro : nullptr;
}

std::vector<MacroRole> ModuleTypeOracle::macro_roles(std::string_view name,
                                                     const std::vector<std::string> &pieces) const {
    if (pieces.empty()) {  // a call of a macro without parameters
        return {};
    }

    RoleProbe marked{std::string(name), {}};
    RoleProbe passing = marked;  // with each macro the call passes on

    for (const std::string &piece : pieces) {
        const CName *macro = passed_macro(_module, piece);
        marked.pieces.emplace_back(piece.empty() ? "" : RoleProbe::MARKED);
        passing.pieces.push_back(macro != nullptr ? piece.substr(piece.find_last_of(": ") + 1) : marked.pieces.back());
    }

    std::vector<MacroRole> roles = _reader.macro_roles(_module, marked);
    const auto &decided = passing.pieces != marked.pieces ? _reader.macro_roles(_module, passing) : roles;

    // A question libclang could not parse gives no roles: Cove cannot tell how the call uses its arguments.
    if (roles.size() != pieces.size() || decided.size() != pieces.size()) {
        return std::vector<MacroRole>(pieces.size(), MacroRole{MacroRole::Unknown});
    }

    for (size_t i = 0; i < pieces.size(); i++) {
        // Where a syntax error may hide the marker behind the passed macro, as `b` in `(t)a + (b)`, the first answer.
        bool hidden = decided[i].kind == MacroRole::Other && decided[i].perhaps;
        roles[i] = passing.pieces[i] == RoleProbe::MARKED && !hidden ? decided[i] : roles[i];
        roles[i].perhaps = roles[i].perhaps && roles[i].kind != MacroRole::Other;
    }

    return roles;
}

/**
 * Asks for the type `text` names, and in `__cove_names__` what the call declares and which declaration each name in its
 * arguments means: once with each argument as its names and a value or type of no known form, as Cove has checked none
 * yet, and once as written, which `##` may need, but for a type in Cove's own syntax. What C does not know as written is declared first, a value as `int *`.
 */
const MacroAnswer *ModuleTypeOracle::macro_call(std::string_view module, std::string_view name, const std::string &text,
                                                const MacroPieces &pieces, const LocalIsType &local_is_type) const {
    static const MacroAnswer EXPRESSION;  // no type and no declaration
    const CName *macro = function_macro(module, name);

    if (macro == nullptr || macro->parenthesized) {
        return macro == nullptr ? nullptr : &EXPRESSION;
    }

    std::set<std::string> stand_ins;
    auto stand_in = [&](const std::string &used, bool argument) {
        std::optional<bool> local = local_is_type(used);

        if (local || (argument && !c_meaning(_module, used).in_file)) {
            bool type = local.value_or(names_type("", used, false));
            stand_ins.insert((is_tag_key(used) ? "" : type ? "typedef int " : argument ? "int *" : "int ") + used + ";");
        }
    };

    std::vector<std::string> texts;
    std::ranges::transform(pieces, std::back_inserter(texts), [](const auto &piece) { return piece.first; });
    std::vector<MacroRole> roles = macro_roles(name, texts);
    std::string call = std::string(name) + "(";
    std::string written = call;

    for (size_t i = 0; i < pieces.size(); i++) {
        std::string uses;
        std::string tag;  // the keyword before a tag's name

        for (std::string_view word : c_identifiers(pieces[i].first)) {
            // A macro's name reaches what its expansion names; a reserved name is a builtin's or C's own.
            for (const std::string &used : names_through(_module, tag + std::string(word))) {
                bool replaced = !local_is_type(used) && c_meaning(_module, used).macro.name != nullptr;

                if (!replaced && !is_keyword(used) && !used.starts_with("__")) {
                    stand_in(used, true);
                    uses += "(void)_Generic(" + used + ", default: 0), ";
                }
            }

            tag = word == "struct" || word == "union" || word == "enum" ? std::string(word) + " " : "";
        }

        bool known = roles[i].kind == MacroRole::Value && !texts[i].empty();
        bool type = roles[i].kind == MacroRole::Type || (known && pieces[i].second);
        std::string unknown_type = "__typeof__((" + uses + "__cove_struct__))";
        bool cove = pieces[i].second && pieces[i].first.find_first_of("<:") != std::string::npos;  // `List<int>`
        written += (i == 0 ? "\n" : "\n,\n") + (cove ? unknown_type : pieces[i].first);
        call += (i == 0 ? "\n" : "\n,\n") + (type    ? unknown_type
                                              : known ? "(" + uses + "__cove_any__)"
                                                      : pieces[i].first);
    }

    for (const std::string &used : names_through(_module, std::string(name))) {
        stand_in(used, false);
    }

    std::string question = "typedef " + text + " __cove_type__;\n#line 1 \"cove-names\"\nvoid __cove_names__(void) { " +
                           "struct { char c; } __cove_struct__; " + std::string(UNTOLD_VALUE) + " ";
    std::ranges::for_each(stand_ins, [&](const std::string &line) { question += line; });

    question += "{ " + call + "\n); } { " + written + "\n); } { int __cove_any__; typedef " + call;

    return &_reader.ask(_module, {CQuestion::Kind::Names, question + "\n) __cove_type__; } }\n"});
}

bool ModuleTypeOracle::macro_declares_at_file_scope(std::string_view module, std::string_view name,
                                                    const std::string &text) const {
    return function_macro(module, name) != nullptr &&
           _reader.ask(_module, {CQuestion::Kind::FileScope, text + ";\n"}).declares_at_file_scope;
}

bool ModuleTypeOracle::names_generic(std::string_view module, std::string_view name) const {
    // A trait's arguments, which resolution counts, may come before the `::` of its function (spec 3.4). A name `*`
    // imports make ambiguous that may be a generic function takes type arguments, so resolution reports it (spec 2.5).
    return std::ranges::any_of(meaning(_module, module, std::string(name)).cove, [&](const Symbol *sym) {
        bool usable = module.empty() || !sym->is_static || _module.is_test_file;
        bool generic = (sym->kind == SymbolKind::Function && sym->is_generic()) || sym->kind == SymbolKind::Trait;

        return usable && generic;
    });
}

} // namespace cove
