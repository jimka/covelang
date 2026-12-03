// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/index.h"

#include <algorithm>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <sstream>

#include "lex/lexer.h"
#include "sema/impls.h"
#include "sema/lookup.h"
#include "support/diag.h"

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

std::string target_of(const CPlace &place) {
    return target_of(place.file, place.line, place.col);
}

/** Where a field is declared: in a Cove struct, else in a C header. */
std::string field_target(const Field &field) {
    return field.loc.file != nullptr ? target_of(field.loc) : target_of(field.c_place);
}

/** The index kind of a C name: `type` where a type is named, else `macro`, `function` or `variable`. */
const char *c_kind(const CName &c, bool as_type) {
    bool function = c.type != nullptr && c.type->kind == SemKind::Function;

    return as_type ? "type" : c.is_macro ? "macro" : function ? "function" : "variable";
}

/**
 * The C name or macro `c` declares as `name`, a typedef first, then a value, then a macro: its kind and its place as a
 * record's target; nothing if it declares none.
 */
std::optional<std::pair<const char *, std::string>> c_declared(const CDeclarations &c, const std::string &name) {
    const auto *names = c.typedefs.contains(name) ? &c.typedefs : c.values.contains(name) ? &c.values : &c.macros;
    auto decl = names->find(name);

    if (decl == names->end()) {
        return std::nullopt;
    }

    const CName &c_name = decl->second;

    return std::pair{c_kind(c_name, names == &c.typedefs), target_of(c_name.file, c_name.line, c_name.col)};
}

/** How an export or import line ends for a symbol: its kind, where it is declared, and 1 if static, else 0. */
std::string declared(const Symbol &sym) {
    return std::string(symbol_kind(sym)) + '\t' + target_of(declared_at(sym)) + '\t' + (sym.is_static ? "1" : "0");
}

class Indexer {
public:
    Indexer(Program &program, std::ostream &out) : _program(program), _out(out) {}

    /**
     * Write the sorted lines: a `member` line for each field and method of each type a detail described, of what it
     * points to, holds as an array or returns as a function, as completion follows them, and of the types of those
     * members in turn, and a `tag` line for each of those types that is a struct, union or enum with a place; an
     * `implements` line for each function of a trait impl, to the trait's declaration of it; an `unused` line for each
     * unused import; with them the `binding`, `export`, `impl`, `import` and `test` lines (docs/build.md, The editor
     * index).
     */
    void members(const std::vector<UnusedImport> &unused) {
        std::set<std::string> keys;

        for (size_t i = 0; i < _typed.size(); i++) {
            for (const SemType *level = _typed[i]; level != nullptr; level = level->base) {
                SemType bare = *level;
                bare.quals = 0;

                std::string key = describe_type(&bare);

                if (!keys.insert(key).second) {
                    break;
                }

                type_members(*level, key);
            }
        }

        for (const ImplInfo &impl : _program.impls.all) {
            const TraitDecl *trait = impl.trait != nullptr ? impl.trait->trait_def : nullptr;

            for (const auto &[name, function] : impl.functions) {
                const Decl *declared = trait != nullptr ? find_trait_function(*trait, name) : nullptr;

                if (declared != nullptr) {
                    _sorted.insert("implements\t" + target_of(function->loc) + '\t' + target_of(declared->name.loc) +
                                   '\n');
                }
            }
        }

        for (const UnusedImport &finding : unused) {
            const Loc &at = finding.import->loc;
            _sorted.insert("unused\t" + at.file->path + '\t' + std::to_string(at.line) + '\t' + std::to_string(at.col) +
                           '\t' + finding.entry + '\n');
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
        labels();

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

        auto c = found.empty() ? c_declared(module.c_exported, name) : std::nullopt;

        return c ? std::string(c->first) + '\t' + c->second + "\t0" : "";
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
     * which has no end, while the statements it finished before the error keep theirs. A `partial` line marks each such
     * body at its function's name, so that an editor can keep an earlier index and say which body does not parse.
     */
    void blocks() {
        for (const Decl &decl : _module->ast.all<Decl>()) {
            bool in_impl = decl.sym != nullptr && decl.sym->impl != nullptr;

            if (decl.body != nullptr) {
                block(decl.name.loc, decl.body->end_loc, decl.has_self ? "method" : in_impl ? "impl" : "function");
            } else if (decl.has_body) {
                _out << "partial\t" << _module->file->path << '\t' << decl.name.loc.line << '\t' << decl.name.loc.col
                     << '\n';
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

    /**
     * Each imported module's name, to the module's file, and each segment of its path; each listed name, to what it
     * names, a C name as `m::name` resolves it, or as the module sees it for a C header's list.
     */
    void imports() {
        for (const Import &import : _module->imports.imports) {
            const CDeclarations &c = import.target != nullptr ? import.target->c_exported : _module->c_visible;
            import_path(import);

            for (const ImportedName &listed : import.names) {
                auto bound = _module->scope.imported.find(listed.binding);
                auto c_name = c_declared(c, listed.name);

                if (bound != _module->scope.imported.end()) {
                    std::string to = target_of(declared_at(*bound->second));
                    record("use", Ident{listed.name, listed.loc}, symbol_kind(*bound->second), to);
                    record("use", Ident{listed.binding, listed.binding_loc}, symbol_kind(*bound->second), to);
                } else if (c_name) {
                    record("use", Ident{listed.name, listed.loc}, c_name->first, c_name->second);
                }
            }
        }
    }

    /**
     * Each segment of a module import's path, as a module name: to the module the path up to it names when the program
     * loaded one, else to none; then the name it binds, which `as` may give, to the imported module.
     */
    void import_path(const Import &import) {
        std::string name;
        std::string to;

        for (size_t i = 0; i < import.path_locs.size(); i++) {
            name += (i == 0 ? "" : "::") + import.path[i];
            const Module *module = loaded(name);
            to = module != nullptr ? target_of(module->file->path, 1, 1) : target_of(Loc{});
            record("use", Ident{import.path[i], import.path_locs[i]}, "namespace", to);
        }

        record("use", Ident{import.binding, import.binding_loc}, "namespace", to);
    }

    /** The module the program loaded as `name` (`util::text`), or null. */
    const Module *loaded(const std::string &name) const {
        auto found =
            std::ranges::find_if(_program.modules, [&name](const auto &module) { return module->name == name; });

        return found != _program.modules.end() ? found->get() : nullptr;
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
            impl_head(impl);
            path(impl.trait, nullptr, true);

            // Where the head is, its last name segment, else its `impl` keyword (`impl int`), and where its trait is.
            const Loc &head = impl.target.segments.empty() ? impl.loc : impl.target.segments.back().loc;
            const Loc trait = impl.trait.sym != nullptr ? declared_at(*impl.trait.sym) : Loc{};
            _sorted.insert("impl\t" + target_of(head) + '\t' + target_of(trait) + '\n');
        }

        for (const Type &type : _module->ast.all<Type>()) {
            for (const Param &param : type.params) {
                declare(param.name, "parameter", nullptr, param.sem);
            }

            declare(type.va_param.name, "parameter", nullptr);
        }
    }

    /**
     * An impl's head, as `path` records it; or, when its symbol is the one collection made for a C struct, a C typedef
     * or an instance, which has no module and no place, its last segment by what its name names, as collection looks
     * it up (collect_impls.cpp): the C tag of `impl struct tag`, the C typedef no Cove declaration hides, else the
     * Cove declaration, an instance's generic or a Cove typedef of a C struct.
     */
    void impl_head(const ImplDecl &impl) {
        const NamePath &head = impl.target;

        if (head.segments.empty() || head.sym == nullptr || head.sym->module != nullptr) {
            path(head, nullptr, true);

            return;
        }

        qualifiers(head, nullptr);
        const Ident &last = head.segments.back();
        const CName *c = impl.target_is_tag ? nullptr : c_typedef_name(*_module, head.segments);
        TagInfo *tag = impl.target_is_tag ? _program.types.find_c_tag(TagKind::Struct, last.name) : nullptr;
        const Symbol *sym = c == nullptr && tag == nullptr ? lookup_module_level(*_module, head.segments) : nullptr;

        if (c != nullptr) {
            record("use", last, "type", target_of(c->file, c->line, c->col));
        } else if (tag != nullptr) {
            record("use", last, "struct", target_of(tag->c_place));
        } else if (sym != nullptr && sym->module != nullptr) {
            record("use", last, symbol_kind(*sym), target_of(sym->loc));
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
    void type_members(const SemType &type, const std::string &key) {
        TagInfo *tag = type.kind == SemKind::Tag ? type.tag : nullptr;
        tag_line(tag, key);
        bool instance = tag != nullptr && !tag->type_args.empty();
        bool built = tag != nullptr && tag->fields_state == FieldsState::Built;
        const std::vector<Field> *fields =
            instance ? _program.types.instance_fields(*tag) : (built ? &tag->fields : nullptr);

        for (size_t i = 0; fields != nullptr && i < fields->size(); i++) {
            const Field &field = (*fields)[i];
            member(key, field.name, field.is_composed ? "composed" : "property", field_target(field), field.type);
        }

        bool has_impls = type.kind == SemKind::Tag || type.kind == SemKind::Builtin || type.kind == SemKind::Pointer;
        const Symbol *own = has_impls ? impl_type_symbol(_program.impls, &type) : nullptr;
        const Symbol *generic = instance ? tag->sym : nullptr;

        for (const ImplInfo &impl : _program.impls.all) {
            for (const auto &[name, function] : impl.functions) {
                bool method = function->decl != nullptr && function->decl->has_self;

                if (method && (impl.type == own || impl.type == generic)) {
                    member(key, name, "method", target_of(function->loc), function->decl->sem);
                }
            }
        }
    }

    /**
     * Keep a `tag` line for `key` when `tag` is a struct, union or enum whose declaration has a place: a Cove tag's,
     * the generic's for an instance, else the header's for a C tag.
     */
    void tag_line(const TagInfo *tag, const std::string &key) {
        Loc at = tag != nullptr && tag->sym != nullptr ? declared_at(*tag->sym) : Loc{};
        bool in_c = at.file == nullptr && tag != nullptr && !tag->c_place.file.empty();

        if (at.file != nullptr || in_c) {
            _sorted.insert("tag\t" + key + '\t' + (in_c ? target_of(tag->c_place) : target_of(at)) + '\n');
        }
    }

    /** Keep a member line: the type's key, the member's name, kind, place as a target and type. */
    void member(const std::string &key, const std::string &name, const char *kind, const std::string &at,
                const SemType *type) {
        _sorted.insert("member\t" + key + '\t' + name + '\t' + kind + '\t' + at + '\t' + described(type) + '\n');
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
            if (type.kind == TypeKind::Named || type.kind == TypeKind::Macro) {
                path(type.name, nullptr, type.kind == TypeKind::Named);
            }
        }

        // A C tag named without a body, `struct tm`, to where its header declares it, before `path` finds no target.
        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            const NamePath &name = tag.name;
            bool bare = !tag.has_body && tag.has_name() && name.sym == nullptr && name.local == LocalRef{};
            const TagInfo *c_tag = bare ? _program.types.find_c_tag(tag.kind, name.segments[0].name) : nullptr;

            if (c_tag != nullptr) {
                const char *kind = tag.kind == TagKind::Enum ? "enum" : "struct";
                record("use", name.segments[0], kind, target_of(c_tag->c_place));
            }

            path(name, nullptr, true);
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
        record("use", name, "property", found != nullptr ? field_target(*found) : target_of(Loc{}),
               found != nullptr ? described(found->type) : "");
    }

    /**
     * A record for each label, which declares it, and for each `goto`, to the label of its name in the same function,
     * or to none; a function is found by the start of its body, as bodies do not nest.
     */
    void labels() {
        std::set<uint32_t> bodies;  // the offset of each function body's `{`

        for (const Decl &decl : _module->ast.all<Decl>()) {
            if (decl.body != nullptr) {
                bodies.insert(decl.body->loc.offset);
            }
        }

        auto function_of = [&bodies](const Loc &at) {
            auto next = bodies.upper_bound(at.offset);

            return next == bodies.begin() ? UINT32_MAX : *std::prev(next);
        };
        std::map<std::pair<uint32_t, std::string>, Loc> declared;  // (function, name) -> the label's place

        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
            if (stmt.kind == StmtKind::Label) {
                declared.emplace(std::pair{function_of(stmt.loc), stmt.label.name}, stmt.label.loc);
                record("decl", stmt.label, "label", target_of(stmt.label.loc));
            }
        }

        for (const Stmt &stmt : _module->ast.all<Stmt>()) {
            if (stmt.kind == StmtKind::Goto) {
                auto found = declared.find({function_of(stmt.loc), stmt.label.name});
                record("use", stmt.label, "label", target_of(found != declared.end() ? found->second : Loc{}));
            }
        }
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

        module_use(name.c_module);  // `m` of `m::cname`, which resolution dropped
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
            record("use", last, c_kind(c, as_type), target_of(c.file, c.line, c.col), described(type));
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
            const Symbol *seen = i == 0 ? find_unqualified(_module->scope, ident.name) : nullptr;

            if (module_use(ident)) {
                continue;
            }

            if (seen != nullptr && seen->module != nullptr) {
                record("use", ident, symbol_kind(*seen), target_of(seen->loc));
            } else if (impl != nullptr && impl->trait != nullptr && impl->trait->name == ident.name) {
                record("use", ident, "interface", target_of(declared_at(*impl->trait)));
            } else if (impl != nullptr) {
                record("use", ident, "struct", target_of(declared_at(*impl->type)));
            }
        }
    }

    /** A module name the file binds, before `::`, to the module's file; false, with no record, for another name. */
    bool module_use(const Ident &ident) {
        auto bound = _module->scope.module_bindings.find(ident.name);

        if (bound != _module->scope.module_bindings.end()) {
            record("use", ident, "namespace", target_of(bound->second->file->path, 1, 1));
        }

        return bound != _module->scope.module_bindings.end();
    }

    /** A value's type as a hover shows it, kept for `members`; empty when the frontend does not know it. */
    std::string described(const SemType *type) {
        _typed.push_back(type);

        return type == nullptr || type->kind == SemKind::Unknown ? "" : describe_type(type);
    }

    /**
     * Keep a record, unless its place has one already or the source there is not the name, as for `self`, which the
     * parser places at its method's `(`, and its type `Self`, at the method's name; `container`, an impl function's
     * impl, is an eleventh field when not empty.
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

    Program &_program;
    std::ostream &_out;
    const Module *_module = nullptr;

    /** Every type a detail described, in order, and the types of their members, for `members`. */
    std::vector<const SemType *> _typed;

    /** The current module's records by their offset: the first record for a place wins, and they print in order. */
    std::map<uint32_t, std::string> _lines;

    /** The sorted lines of `members`, each once: `member`, `export`, `impl`, `implements`, `tag` and the others. */
    std::set<std::string> _sorted;
};

} // namespace

void write_index(Program &program, std::ostream &out, const std::vector<UnusedImport> *unused) {
    Indexer indexer(program, out);

    for (const auto &module : program.modules) {
        indexer.module(*module);
    }

    static const std::vector<UnusedImport> none;
    indexer.members(unused != nullptr ? *unused : none);

    // Each module, then each module whose impls it can call (spec 3.5), so that completion offers only their methods.
    for (const auto &from : program.modules) {
        for (const auto &to : program.modules) {
            if (impl_in_scope(*from, *to)) {
                out << "scope\t" << from->file->path << '\t' << to->file->path << '\n';
            }
        }
    }

    // Each file the headers' reading read, so that an editor checks again when one of them changes.
    std::set<std::string> headers;

    for (const Context &context : program.c_contexts | std::views::values) {
        headers.insert(context.files.begin(), context.files.end());
    }

    for (const std::string &header : headers) {
        out << "header\t" << header << '\n';
    }

    // Each run of lines the build skips (spec 2.4), whose words rename offers as edits to confirm.
    for (const auto &module : program.modules) {
        for (const auto &[first, last] : module->skipped) {
            out << "skip\t" << module->file->path << '\t' << first << '\t' << last << '\n';
        }
    }

    if (unused == nullptr) {
        out << "unused\t" << error_count() << '\n';
    }

    for (std::string_view word : keywords()) {
        out << "keyword\t" << word << '\n';
    }
}

} // namespace cove
