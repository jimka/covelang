// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/index.h"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

#include "lex/lexer.h"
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

/** How an export or import line ends for a symbol: its kind, where it is declared, and 1 if static, else 0. */
std::string declared(const Symbol &sym) {
    return std::string(symbol_kind(sym)) + '\t' + target_of(declared_at(sym)) + '\t' + (sym.is_static ? "1" : "0");
}

class Indexer {
public:
    explicit Indexer(std::ostream &out) : _out(out) {}

    /**
     * Write the sorted lines: a `member` line for each field and method of each type a detail described, of what it
     * points to, holds as an array or returns as a function, as completion follows them, and of the types of those
     * members in turn; with them the `export` and `test` lines (docs/build.md, The editor index).
     */
    void members(Program &program) {
        std::set<std::string> keys;

        for (size_t i = 0; i < _typed.size(); i++) {
            for (const SemType *level = _typed[i]; level != nullptr; level = level->base) {
                SemType bare = *level;
                bare.quals = 0;

                std::string key = describe_type(&bare);

                if (!keys.insert(key).second) {
                    break;
                }

                type_members(program, *level, key);
            }
        }

        for (const std::string &line : _sorted) {
            _out << line;
        }
    }

    /**
     * Write the records of `module`'s file, in the order of their places, and its block lines; keep the names it binds
     * and what `m::` reaches through it, which also gives completion the file's own names and C names.
     */
    void module(const Module &module) {
        _module = &module;
        imports();
        declarations();
        uses();

        for (const auto &[offset, line] : _lines) {
            _out << line;
        }

        _lines.clear();
        blocks();
        bindings();
        exports(module);

        // A test file reaches the statics of the modules it names (spec 7.9).
        if (module.is_test_file) {
            _sorted.insert("test\t" + module.file->path + '\n');
        }
    }

private:
    /**
     * Keep the `export` lines of `module`, which an importer names as `m`, and whose names declared in `module`'s file
     * and C names are among those the file sees unqualified (spec 2.5): for each name `m::name` reaches, how it
     * resolves, where that differs from what the first module `module` passes on whole resolves it to, and a `passes`
     * line for each such module, written now so that its order is the imports' order. A module that passes on `module`
     * in turn, a cycle, is not inherited from.
     */
    void exports(const Module &module) {
        std::set<std::string> names;
        std::vector<const Module *> passed;
        auto add_names = [&names](const auto &map) {
            std::ranges::for_each(map, [&names](const auto &entry) { names.insert(entry.first); });
        };

        for (const Module *source : module.reexports) {
            add_names(source->scope.symbols);
        }

        add_names(module.scope.symbols);
        add_names(module.c_exported.typedefs);
        add_names(module.c_exported.values);
        add_names(module.c_exported.macros);

        for (const Import &import : module.imports.imports) {
            bool whole = import.is_export && import.names.empty() && import.target != nullptr;

            if (whole && std::ranges::find(import.target->reexports, &module) == import.target->reexports.end()) {
                passed.push_back(import.target);
                _out << "passes\t" << module.file->path << '\t' << import.target->file->path << '\n';
            }
        }

        for (const std::string &name : names) {
            std::string own = resolved(module, name);
            std::string inherited;

            for (size_t i = 0; inherited.empty() && i < passed.size(); i++) {
                inherited = resolved(*passed[i], name);
            }

            if (own != inherited) {
                _sorted.insert("export\t" + module.file->path + '\t' + name + '\t' +
                               (own.empty() ? "none\t\t0\t0\t0" : own) + '\n');
            }
        }
    }

    /**
     * What `m::name` names when `m` names `module`, as an export line's last five fields: kind, place, and 1 if static
     * (spec 2.5): the one declaration `exported_declarations` finds, else the C name or macro `module` exposes; empty
     * if it names nothing or is ambiguous.
     */
    static std::string resolved(const Module &module, const std::string &name) {
        std::vector<Symbol *> found = exported_declarations(module, name);

        if (found.size() == 1) {
            return declared(*found[0]);
        }

        const CDeclarations &c = module.c_exported;
        const auto *names = c.typedefs.contains(name) ? &c.typedefs : c.values.contains(name) ? &c.values : &c.macros;
        auto decl = names->find(name);

        if (!found.empty() || decl == names->end()) {
            return "";
        }

        const CName &c_name = decl->second;
        bool function = c_name.type != nullptr && c_name.type->kind == SemKind::Function;
        const char *value = c_name.is_macro ? "macro" : function ? "function" : "variable";

        return std::string(names == &c.typedefs ? "type" : value) + '\t' +
               target_of(c_name.file, c_name.line, c_name.col) + "\t0";
    }

    /**
     * Keep a `binding` line for each module name the file binds, which it can put before `::`, and an `import` line for
     * each name its imports bind unqualified, listed or by `*` (spec 2.5); an ambiguous `*` name binds none.
     */
    void bindings() {
        const std::string &file = _module->file->path;

        for (const auto &[name, target] : _module->scope.module_bindings) {
            _sorted.insert("binding\t" + file + '\t' + name + '\t' + target->file->path + '\n');
        }

        for (const auto &[name, sym] : _module->scope.imported) {
            _sorted.insert("import\t" + file + '\t' + name + '\t' + declared(*sym) + '\n');
        }
    }

    /**
     * Write a `block` line for each scope a body opens (C23 6.2.1): a function definition's, from its name to its `}`,
     * which holds its parameters and type parameters, then each compound statement's and each `for`'s. A body that did
     * not parse, which `cove check` goes on past, gives no line for its function or for a statement the error falls in,
     * which has no end, while the statements it finished before the error keep theirs.
     */
    void blocks() {
        for (const Decl &decl : _module->ast.all<Decl>()) {
            bool in_impl = decl.sym != nullptr && decl.sym->impl != nullptr;

            if (decl.body != nullptr) {
                block(decl.name.loc, decl.body->end_loc, decl.has_self ? "method" : in_impl ? "impl" : "function");
            }
        }

        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
            if (stmt.kind == StmtKind::Compound || stmt.kind == StmtKind::For) {
                block(stmt.loc, stmt.end_loc, "block");
            }
        }
    }

    /** Write a block line: its start and end, the `}` or the last token of a `for`, and its kind. */
    void block(const Loc &from, const Loc &to, const char *kind) {
        if (to.file != nullptr) {
            _out << "block\t" << _module->file->path << '\t' << from.line << '\t' << from.col << '\t' << to.line << '\t'
                 << to.col << '\t' << kind << '\n';
        }
    }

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
                    declare(decl->name, "property", nullptr, decl->sem);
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
            declare(decl.name, kind, decl.sym, decl.sem);
            type_params(decl.type_params);
        }

        for (const ImplDecl &impl : _module->ast.all<ImplDecl>()) {
            type_params(impl.type_params);
            path(impl.target, nullptr, true);
            path(impl.trait, nullptr, true);
        }

        for (const Type &type : _module->ast.all<Type>()) {
            for (const Param &param : type.params) {
                declare(param.name, "parameter", nullptr, param.sem);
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
     * place (a function's first declaration), with a function's type, `type`, as its detail and an impl function's
     * impl after it; else at its own place, with `type`, its declared type, as its detail.
     */
    void declare(const Ident &name, const char *kind, const Symbol *sym, const SemType *type = nullptr) {
        if (sym == nullptr) {
            record("decl", name, kind, target_of(name.loc), described(type));

            return;
        }

        std::string spelling = sym->impl != nullptr ? impl_function_spelling(*sym) : "";
        std::string container = spelling.empty() ? "" : spelling.substr(0, spelling.size() - sym->name.size() - 2);
        std::string signature = sym->kind == SymbolKind::Function ? described(type) : "";
        record("top", name, symbol_kind(*sym), target_of(declared_at(*sym)), signature, container);
    }

    /**
     * Keep the member lines of `type` under `key`: the fields of a struct, union or instance, whose fields are built
     * here if no code named one, then the methods of the type's impls and of its generic's impls. Only a struct,
     * built-in or pointer type has impls (spec 3.8), as `lookup_type_impls` asks for them.
     */
    void type_members(Program &program, const SemType &type, const std::string &key) {
        TagInfo *tag = type.kind == SemKind::Tag ? type.tag : nullptr;
        bool instance = tag != nullptr && !tag->type_args.empty();
        bool built = tag != nullptr && tag->fields_state == FieldsState::Built;
        const std::vector<Field> *fields =
            instance ? program.types.instance_fields(*tag) : (built ? &tag->fields : nullptr);

        for (size_t i = 0; fields != nullptr && i < fields->size(); i++) {
            const Field &field = (*fields)[i];
            member(key, field.name, field.is_composed ? "composed" : "property", field.loc, field.type);
        }

        bool has_impls = type.kind == SemKind::Tag || type.kind == SemKind::Builtin || type.kind == SemKind::Pointer;
        const Symbol *own = has_impls ? impl_type_symbol(program.impls, &type) : nullptr;
        const Symbol *generic = instance ? tag->sym : nullptr;

        for (const ImplInfo &impl : program.impls.all) {
            for (const auto &[name, function] : impl.functions) {
                bool method = function->decl != nullptr && function->decl->has_self;

                if (method && (impl.type == own || impl.type == generic)) {
                    member(key, name, "method", function->loc, function->decl->sem);
                }
            }
        }
    }

    /** Keep a member line: the type's key, the member's name, kind, place and type. */
    void member(const std::string &key, const std::string &name, const char *kind, const Loc &at,
                const SemType *type) {
        _sorted.insert("member\t" + key + '\t' + name + '\t' + kind + '\t' + target_of(at) + '\t' +
                       described(type) + '\n');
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

    /**
     * The function a call calls through `x.m()` or `Tr::m(p)`, with its type as the call has it, or the trait function
     * a bound's method call calls, whose type is not known.
     */
    void callee(const Expr &call, const Expr &function) {
        const TraitDecl *bound = call.bound_trait != nullptr ? call.bound_trait->trait_def : nullptr;

        if (function.kind == ExprKind::Member && call.method != nullptr) {
            record("use", function.member, "method", target_of(call.method->loc), described(function.sem));
        } else if (function.kind == ExprKind::Member && bound != nullptr) {
            const Decl *declared = find_trait_function(*bound, function.member.name);
            record("use", function.member, "method", target_of(declared != nullptr ? declared->name.loc : Loc{}));
        } else if (function.kind == ExprKind::Name && call.method != nullptr) {
            qualifiers(function.name, call.method);
            const Ident &last = function.name.segments.back();
            record("use", last, "method", target_of(call.method->loc), described(function.sem));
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

    /** A value's type as a hover shows it, kept for `members`; empty when the frontend does not know it. */
    std::string described(const SemType *type) {
        _typed.push_back(type);

        return type == nullptr || type->kind == SemKind::Unknown ? "" : describe_type(type);
    }

    /**
     * Keep a record, unless its place has one already or the source there is not the name, as for `self` and its type
     * `Self`, which the parser places at a method's name; `container`, an impl function's impl, is an eleventh field
     * when not empty.
     */
    void record(const char *role, const Ident &name, const char *kind, const std::string &to,
                const std::string &detail = "", const std::string &container = "") {
        const Loc &at = name.loc;

        if (at.file != _module->file.get() || name.name.empty() ||
            at.file->text.compare(at.offset, name.name.size(), name.name) != 0) {
            return;
        }

        std::ostringstream line;
        line << role << '\t' << at.file->path << '\t' << at.line << '\t' << at.col << '\t' << name.name.size() << '\t'
             << kind << '\t' << to << '\t' << detail << (container.empty() ? "" : '\t' + container) << '\n';
        _lines.emplace(at.offset, line.str());
    }

    std::ostream &_out;
    const Module *_module = nullptr;

    /** Every type a detail described, in order, and the types of their members, for `members`. */
    std::vector<const SemType *> _typed;

    /** The current module's records by their offset: the first record for a place wins, and they print in order. */
    std::map<uint32_t, std::string> _lines;

    /** The `member`, `export` and `test` lines, sorted, each once. */
    std::set<std::string> _sorted;
};

} // namespace

void write_index(Program &program, std::ostream &out) {
    Indexer indexer(out);

    for (const auto &module : program.modules) {
        indexer.module(*module);
    }

    indexer.members(program);

    // Each module, then each module whose impls it can call (spec 3.5), so that completion offers only their methods.
    for (const auto &from : program.modules) {
        for (const auto &to : program.modules) {
            if (impl_in_scope(*from, *to)) {
                out << "scope\t" << from->file->path << '\t' << to->file->path << '\n';
            }
        }
    }

    for (std::string_view word : keywords()) {
        out << "keyword\t" << word << '\n';
    }
}

} // namespace cove
