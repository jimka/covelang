// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/index.h"

#include <map>
#include <sstream>

#include "sema/impls.h"
#include "sema/lookup.h"

// The editor index of `cove check --index` (docs/build.md, The editor index): one line per name in a module's file,
// with what the name is and where it is declared. Each module's nodes are read from its arenas, one node kind at a
// time, so no walk of the syntax tree is needed.

namespace cove {

namespace {

/** The index kind of a module-level symbol or impl function, one of VS Code's semantic token types. */
const char *symbol_kind(const Symbol &sym) {
    switch (sym.kind) {
    case SymbolKind::Function:
        return sym.decl != nullptr && sym.decl->has_self ? "method" : "function";
    case SymbolKind::Variable:
        return "variable";
    case SymbolKind::Typedef:
        return "type";
    case SymbolKind::Tag:
        return sym.tag_kind == TagKind::Enum ? "enum" : "struct";
    case SymbolKind::EnumConstant:
        return "enumMember";
    case SymbolKind::Trait:
        return "interface";
    }

    return "variable";
}

/**
 * Where `sym` is declared in Cove; nowhere for the symbol an impl makes for a C struct, a built-in type or one instance
 * of a generic struct, so that no wrong place is given.
 */
Loc declared_at(const Symbol &sym) {
    return sym.module != nullptr ? sym.loc : Loc{};
}

/** A record's target: the file as the index prints it, the line and the byte column; "", 0 and 0 for none. */
std::string target_of(const std::string &file, uint32_t line, uint32_t col) {
    return file + '\t' + std::to_string(line) + '\t' + std::to_string(col);
}

std::string target_of(const Loc &loc) {
    return loc.file == nullptr ? target_of("", 0, 0) : target_of(loc.file->path, loc.line, loc.col);
}

class Indexer {
public:
    explicit Indexer(std::ostream &out) : _out(out) {}

    /** Write the records of `module`'s file, in the order of their places. */
    void module(const Module &module) {
        _module = &module;
        imports();
        declarations();
        uses();

        for (const auto &[offset, line] : _lines) {
            _out << line;
        }

        _lines.clear();
    }

private:
    /** Each imported module's name, to the module's file, and each listed name, to what it names. */
    void imports() {
        for (const Import &import : _module->imports.imports) {
            if (import.target == nullptr) {
                continue;
            }

            std::string file = target_of(import.target->file->path, 1, 1);
            record("use", Ident{import.binding, import.binding_loc}, "namespace", file);

            for (const ImportedName &listed : import.names) {
                auto bound = _module->scope.imported.find(listed.binding);

                if (bound != _module->scope.imported.end()) {
                    std::string to = target_of(declared_at(*bound->second));
                    record("use", Ident{listed.name, listed.loc}, symbol_kind(*bound->second), to);
                    record("use", Ident{listed.binding, listed.binding_loc}, symbol_kind(*bound->second), to);
                }
            }
        }
    }

    /** Every declaration: of tags, fields, enumerators, traits, functions, variables, typedefs and parameters. */
    void declarations() {
        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            if (tag.has_body && tag.has_name()) {
                declare(tag.name.segments.back(), tag.kind == TagKind::Enum ? "enum" : "struct", tag.name.sym);
            }

            for (const DeclGroup *group : tag.members) {
                for (const Decl *decl : group->decls) {
                    declare(decl->name, "property", nullptr);
                }
            }

            for (const Enumerator &value : tag.enumerators) {
                declare(value.name, "enumMember", value.sym);
            }

            type_params(tag.type_params);
        }

        for (const TraitDecl &trait : _module->ast.all<TraitDecl>()) {
            declare(trait.name, "interface", trait.sym);
        }

        for (const Decl &decl : _module->ast.all<Decl>()) {
            bool is_typedef = decl.group != nullptr && (decl.group->storage & STORAGE_TYPEDEF) != 0;
            const char *kind =
                is_typedef ? "type" : decl.has_self ? "method" : decl.is_function() ? "function" : "variable";
            declare(decl.name, kind, decl.sym);
            type_params(decl.type_params);
        }

        for (const ImplDecl &impl : _module->ast.all<ImplDecl>()) {
            type_params(impl.type_params);
            path(impl.target, nullptr, true);
            path(impl.trait, nullptr, true);
        }

        for (const Type &type : _module->ast.all<Type>()) {
            for (const Param &param : type.params) {
                declare(param.name, "parameter", nullptr);
            }

            declare(type.va_param.name, "parameter", nullptr);
        }
    }

    /** Type parameters, and the traits their bounds name. */
    void type_params(const std::vector<TypeParam> &params) {
        for (const TypeParam &param : params) {
            declare(param.name, "typeParameter", nullptr);

            for (const NamePath &bound : param.bounds) {
                path(bound, nullptr, true);
            }
        }
    }

    /**
     * Declare `name`: with `sym`, a module-level symbol or impl function, which an outline shows, at the symbol's
     * place (a function's first declaration) and with an impl function's impl as its detail; else at its own place.
     */
    void declare(const Ident &name, const char *kind, const Symbol *sym) {
        if (sym == nullptr) {
            record("decl", name, kind, target_of(name.loc));

            return;
        }

        std::string spelling = sym->impl != nullptr ? impl_function_spelling(*sym) : "";
        std::string container = spelling.empty() ? "" : spelling.substr(0, spelling.size() - sym->name.size() - 2);
        record("top", name, symbol_kind(*sym), target_of(declared_at(*sym)), container);
    }

    /** Names in types, calls, expressions and designators, and tags named without a body. */
    void uses() {
        // Calls first: the name a method call calls is the method's, which no other record may take.
        for (const Expr &expr : _module->ast.all<Expr>()) {
            if (expr.kind == ExprKind::Call && expr.lhs != nullptr) {
                callee(expr, *expr.lhs);
            }
        }

        for (const Type &type : _module->ast.all<Type>()) {
            if (type.kind == TypeKind::Named) {
                path(type.name, nullptr, true);
            }
        }

        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            path(tag.name, nullptr, true);
        }

        for (const Expr &expr : _module->ast.all<Expr>()) {
            if (expr.kind == ExprKind::Name) {
                path(expr.name, expr.sem, false);
            } else if (expr.kind == ExprKind::Member) {
                field(expr.member, expr.field);
            }
        }

        for (const Initializer &init : _module->ast.all<Initializer>()) {
            for (const InitItem &item : init.items) {
                for (const Designator &designator : item.designators) {
                    field(designator.field, designator.named_field);
                }
            }
        }
    }

    /** A member or designator, to the field the checker found, if it found one. */
    void field(const Ident &name, const Field *found) {
        record("use", name, "property", target_of(found != nullptr ? found->loc : Loc{}),
               found != nullptr ? described(found->type) : "");
    }

    /** The function a call calls through `x.m()` or `Tr::m(p)`, or the trait function a bound's method call calls. */
    void callee(const Expr &call, const Expr &function) {
        const TraitDecl *bound = call.bound_trait != nullptr ? call.bound_trait->trait_def : nullptr;

        if (function.kind == ExprKind::Member && call.method != nullptr) {
            record("use", function.member, "method", target_of(call.method->loc));
        } else if (function.kind == ExprKind::Member && bound != nullptr) {
            const Decl *declared = find_trait_function(*bound, function.member.name);
            record("use", function.member, "method", target_of(declared != nullptr ? declared->name.loc : Loc{}));
        } else if (function.kind == ExprKind::Name && call.method != nullptr) {
            qualifiers(function.name, call.method);
            record("use", function.name.segments.back(), "method", target_of(call.method->loc));
        }
    }

    /** A name as written: its qualifiers, then its last segment, by what resolution bound it to. */
    void path(const NamePath &name, const SemType *type, bool as_type) {
        if (name.segments.empty()) {
            return;
        }

        qualifiers(name, name.sym);
        const Ident &last = name.segments.back();
        const LocalRef &local = name.local;

        if (name.sym != nullptr) {
            record("use", last, symbol_kind(*name.sym), target_of(declared_at(*name.sym)), described(type));
        } else if (local.decl != nullptr) {
            record("use", last, as_type ? "type" : "variable", target_of(local.decl->name.loc), described(type));
        } else if (local.param != nullptr) {
            record("use", last, "parameter", target_of(local.param->name.loc), described(type));
        } else if (local.tag != nullptr) {
            const char *kind = local.tag->kind == TagKind::Enum ? "enum" : "struct";
            record("use", last, kind, target_of(local.tag->name.segments.back().loc));
        } else if (local.enumerator != nullptr) {
            record("use", last, "enumMember", target_of(local.enumerator->name.loc), described(type));
        } else if (local.type_param != nullptr) {
            record("use", last, "typeParameter", target_of(local.type_param->name.loc));
        } else if (name.c_decl != nullptr) {
            const CName &c = *name.c_decl;
            bool function = c.type != nullptr && c.type->kind == SemKind::Function;
            const char *kind = as_type ? "type" : c.is_macro ? "macro" : function ? "function" : "variable";
            record("use", last, kind, target_of(c.file, c.line, c.col), described(type));
        } else if (as_type) {
            record("use", last, "type", target_of(Loc{}));
        }
    }

    /**
     * The segments before a name's last: a module, else what the first one names in this file (a typedef of a struct),
     * else the trait or the type of the impl that defines `function`, which the name names or calls (`Self`, `T::Tr`).
     */
    void qualifiers(const NamePath &name, const Symbol *function) {
        const ImplInfo *impl = function != nullptr ? function->impl : nullptr;

        for (size_t i = 0; i + 1 < name.segments.size(); i++) {
            const Ident &ident = name.segments[i];
            auto bound = _module->scope.module_bindings.find(ident.name);
            const Symbol *seen = i == 0 ? find_unqualified(_module->scope, ident.name) : nullptr;

            if (bound != _module->scope.module_bindings.end()) {
                record("use", ident, "namespace", target_of(bound->second->file->path, 1, 1));
            } else if (seen != nullptr && seen->module != nullptr) {
                record("use", ident, symbol_kind(*seen), target_of(seen->loc));
            } else if (impl != nullptr && impl->trait != nullptr && impl->trait->name == ident.name) {
                record("use", ident, "interface", target_of(declared_at(*impl->trait)));
            } else if (impl != nullptr) {
                record("use", ident, "struct", target_of(declared_at(*impl->type)));
            }
        }
    }

    /** A value's type as a hover shows it; empty when the frontend does not know it. */
    static std::string described(const SemType *type) {
        return type == nullptr || type->kind == SemKind::Unknown ? "" : describe_type(type);
    }

    /**
     * Keep a record, unless its place has one already or the source there is not the name, as for `self` and its type
     * `Self`, which the parser places at a method's name.
     */
    void record(const char *role, const Ident &name, const char *kind, const std::string &to,
                const std::string &detail = "") {
        const Loc &at = name.loc;

        if (at.file != _module->file.get() || name.name.empty() ||
            at.file->text.compare(at.offset, name.name.size(), name.name) != 0) {
            return;
        }

        std::ostringstream line;
        line << role << '\t' << at.file->path << '\t' << at.line << '\t' << at.col << '\t' << name.name.size() << '\t'
             << kind << '\t' << to << '\t' << detail << '\n';
        _lines.emplace(at.offset, line.str());
    }

    std::ostream &_out;
    const Module *_module = nullptr;

    /** The current module's records by their offset: the first record for a place wins, and they print in order. */
    std::map<uint32_t, std::string> _lines;
};

} // namespace

void write_index(const Program &program, std::ostream &out) {
    Indexer indexer(out);

    for (const auto &module : program.modules) {
        indexer.module(*module);
    }
}

} // namespace cove
