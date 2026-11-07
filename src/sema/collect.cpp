#include "sema/collect.h"

#include <algorithm>

#include "parse/c_type_names.h"
#include "support/diag.h"

namespace cove {

bool Symbol::is_type() const {
    return kind == SymbolKind::Typedef || kind == SymbolKind::Tag;
}

Symbol *ModuleScope::find_own(const std::string &name) const {
    auto it = symbols.find(name);

    return it == symbols.end() ? nullptr : it->second.get();
}

namespace {

/** How a symbol is described in diagnostics. */
std::string describe(const Symbol &sym) {
    switch (sym.kind) {
    case SymbolKind::Function:
        return "function '" + sym.name + "'";
    case SymbolKind::Variable:
        return "variable '" + sym.name + "'";
    case SymbolKind::Typedef:
        return "typedef '" + sym.name + "'";
    case SymbolKind::Tag:
        return std::string(tag_keyword(sym.tag_kind)) + " '" + sym.name + "'";
    case SymbolKind::EnumConstant:
        return "enumerator '" + sym.name + "'";
    }

    return "'" + sym.name + "'";
}

bool is_c_identifier(const std::string &name) {
    if (name.empty() || std::isdigit(static_cast<unsigned char>(name[0])) != 0) {
        return false;
    }

    return std::all_of(name.begin(), name.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
    });
}

/** Builds one module's symbol table from its top-level declarations. */
class ModuleCollector {
public:
    explicit ModuleCollector(Module &module) : _module(module), _scope(module.scope) {}

    void collect() {
        for (DeclGroup *group : _module.ast.items) {
            if (group->kind != GroupKind::Declarations) {
                continue;
            }

            collect_tag(group);

            for (Decl *decl : group->decls) {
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

        if (tag->has_body && tag->has_name()) {
            declare_tag(tag, group, true);
        } else if (!tag->has_body && tag->has_name() && group->decls.empty() && !tag->name.is_qualified()) {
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
            sym = add_symbol(SymbolKind::Tag, name, mangle(name.name, tag->attrs));
            sym->tag_kind = tag->kind;
        } else if (sym->kind != SymbolKind::Tag || sym->tag_kind != tag->kind) {
            report_redeclaration(name, *sym);

            return sym;
        } else if (is_definition && sym->tag_def != nullptr) {
            report_redefinition(name, *sym);

            return sym;
        }

        if (is_definition) {
            sym->tag_def = tag;
            sym->type_group = group;
            sym->loc = name.loc;
        }

        return sym;
    }

    void declare_enumerators(TagDecl *tag, DeclGroup *group) {
        for (Enumerator &enumerator : tag->enumerators) {
            if (Symbol *existing = _scope.find_own(enumerator.name.name)) {
                report_redeclaration(enumerator.name, *existing);

                continue;
            }

            Symbol *sym = add_symbol(SymbolKind::EnumConstant, enumerator.name, mangle(enumerator.name.name, {}));
            sym->type_group = group;
            enumerator.c_name = sym->c_name;
        }
    }

    void collect_decl(DeclGroup *group, Decl *decl) {
        bool is_typedef = (group->storage & STORAGE_TYPEDEF) != 0;
        SymbolKind kind = is_typedef ? SymbolKind::Typedef : decl->is_function() ? SymbolKind::Function : SymbolKind::Variable;

        if (is_typedef && collect_tag_alias(group, decl)) {
            return;
        }

        Symbol *sym = _scope.find_own(decl->name.name);

        if (sym == nullptr) {
            sym = add_symbol(kind, decl->name, symbol_name_for(kind, group, decl));
            sym->decl = decl;
            sym->is_static = (group->storage & STORAGE_STATIC) != 0;

            if (kind == SymbolKind::Typedef) {
                sym->type_group = group;
            }
        } else if (sym->kind != kind) {
            report_redeclaration(decl->name, *sym);

            return;
        } else if (!merge_redeclaration(*sym, group, decl)) {
            return;
        }

        if (decl->has_body || decl->init != nullptr) {
            sym->definition = decl;
        }

        decl->sym = sym;
        decl->c_name = sym->c_name;
    }

    /**
     * Handle `typedef struct X X;`, the one typedef that may share a name with a tag (spec 7.1): both names denote
     * the same type, so the typedef becomes an alias of the tag symbol.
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

        Symbol *sym = declare_tag(tag, group, tag->has_body);
        decl->sym = sym;
        decl->c_name = sym->c_name;

        return true;
    }

    /** Merge another declaration of an existing function or variable. Returns false after reporting an error. */
    bool merge_redeclaration(Symbol &sym, const DeclGroup *group, const Decl *decl) {
        bool defines = decl->has_body || decl->init != nullptr;

        if (sym.kind == SymbolKind::Typedef || (defines && sym.definition != nullptr)) {
            report_redefinition(decl->name, sym);

            return false;
        }

        if ((group->storage & STORAGE_STATIC) != 0) {
            sym.is_static = true;
        }

        if (std::string exported = export_name(group->attrs, decl->attrs); !exported.empty() && exported != sym.c_name) {
            error(decl->name.loc, "conflicting [[export]] names for '" + sym.name + "'");

            return false;
        }

        return true;
    }

    std::string symbol_name_for(SymbolKind kind, const DeclGroup *group, const Decl *decl) {
        if (std::string exported = export_name(group->attrs, decl->attrs); !exported.empty()) {
            return exported;
        }

        // `main` is the program entry point the C runtime calls by name, so it is never mangled (spec 3.6).
        if (kind == SymbolKind::Function && decl->name.name == "main") {
            return "main";
        }

        return _module.mangle_prefix + "__" + decl->name.name;
    }

    std::string mangle(const std::string &name, const Attributes &attrs) {
        std::string exported = export_name(attrs, {});

        return exported.empty() ? _module.mangle_prefix + "__" + name : exported;
    }

    /** The C name given by `[[export("name")]]` on either attribute list, or empty. */
    std::string export_name(const Attributes &group_attrs, const Attributes &decl_attrs) {
        const Attribute *attr = find_attribute(decl_attrs, "export");

        if (attr == nullptr) {
            attr = find_attribute(group_attrs, "export");
        }

        if (attr == nullptr) {
            return "";
        }

        const std::string &args = attr->args;
        bool quoted = args.size() >= 2 && args.front() == '"' && args.back() == '"';
        std::string name = quoted ? args.substr(1, args.size() - 2) : "";

        if (!is_c_identifier(name)) {
            error(attr->loc, "[[export]] takes one string naming a C identifier, as in [[export(\"c_name\")]]");

            return "";
        }

        return name;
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
        note(previous.loc, "previous declaration is " + describe(previous));
    }

    void report_redefinition(const Ident &name, const Symbol &previous) {
        error(name.loc, "redefinition of '" + name.name + "'");
        note(previous.loc, "previous definition is here");
    }

    Module &_module;
    ModuleScope &_scope;
};

/**
 * Record a file-level binding, checking spec 2.5: module names, imported names and the module's own declarations
 * share one namespace per file, and a clash among them is an error.
 */
bool bind_name(Module &module, const std::string &name, const Loc &loc) {
    ModuleScope &scope = module.scope;

    if (auto it = scope.binding_locs.find(name); it != scope.binding_locs.end()) {
        error(loc, "'" + name + "' is already bound by another import in this file");
        note(it->second, "previous binding is here");

        return false;
    }

    if (Symbol *own = scope.find_own(name)) {
        error(loc, "imported name '" + name + "' clashes with " + describe(*own) + " declared in this module");
        note(own->loc, "declared here");

        return false;
    }

    scope.binding_locs[name] = loc;

    return true;
}

void bind_selected_names(Module &module, const Import &import, Module &target) {
    for (const ImportedName &name : import.names) {
        Symbol *sym = target.scope.find_own(name.name);

        if (sym == nullptr) {
            error(name.loc, "module '" + target.name + "' has no declaration named '" + name.name + "'");
        } else if (sym->is_static) {
            error(name.loc, "'" + name.name + "' is static in module '" + target.name + "' and cannot be imported");
        } else if (bind_name(module, name.name, name.loc)) {
            module.scope.imported[name.name] = sym;
        }
    }
}

void bind_imports(Module &module) {
    for (size_t i = 0; i < module.imports.imports.size(); i++) {
        const Import &import = module.imports.imports[i];
        Module *target = module.import_targets[i];

        if (target == nullptr) {
            continue;
        }

        if (bind_name(module, import.binding, import.binding_loc)) {
            module.scope.module_bindings[import.binding] = target;
        }

        bind_selected_names(module, import, *target);
    }
}

/**
 * Whole-program check that no two symbols mangle to the same C name (spec 3.6). Identifiers cannot contain `__`, but
 * leading or trailing underscores can still join into the same string, and [[export]] names can collide.
 */
void check_mangled_collisions(const Program &program) {
    std::vector<const Symbol *> all;

    for (const auto &module : program.modules) {
        for (const auto &[name, sym] : module->scope.symbols) {
            all.push_back(sym.get());
        }
    }

    std::sort(all.begin(), all.end(), [](const Symbol *a, const Symbol *b) {
        return a->module->index != b->module->index ? a->module->index < b->module->index : a->loc.offset < b->loc.offset;
    });

    std::unordered_map<std::string, const Symbol *> seen;

    for (const Symbol *sym : all) {
        auto [it, inserted] = seen.emplace(sym->c_name, sym);

        if (!inserted) {
            error(sym->loc, "the C symbol name '" + sym->c_name + "' of " + describe(*sym) + " collides with " +
                                describe(*it->second) + " in module '" + it->second->module->name + "'");
            note(it->second->loc, "other declaration is here");
        }
    }
}

} // namespace

bool collect_declarations(Program &program) {
    int errors_before = error_count();

    for (const auto &module : program.modules) {
        ModuleCollector(*module).collect();
    }

    for (const auto &module : program.modules) {
        bind_imports(*module);
    }

    check_mangled_collisions(program);

    return error_count() == errors_before;
}

bool ModuleTypeOracle::names_type(const std::vector<std::string_view> &path) const {
    const ModuleScope &scope = _module.scope;

    if (path.size() == 1) {
        std::string name(path[0]);

        if (const Symbol *own = scope.find_own(name)) {
            return own->is_type();
        }

        if (auto it = scope.imported.find(name); it != scope.imported.end()) {
            return it->second->is_type();
        }

        return scope.module_bindings.count(name) == 0 && is_known_c_type_name(name);
    }

    if (path.size() != 2) {
        return false;
    }

    auto binding = scope.module_bindings.find(std::string(path[0]));

    if (binding == scope.module_bindings.end()) {
        return false;
    }

    const Symbol *sym = binding->second->scope.find_own(std::string(path[1]));

    return sym != nullptr && !sym->is_static && sym->is_type();
}

} // namespace cove
