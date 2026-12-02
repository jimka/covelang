// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/index.h"

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <string_view>
#include <unordered_map>

#include "lex/lexer.h"
#include "sema/impls.h"
#include "sema/lookup.h"
#include "sema/names.h"
#include "support/diag.h"

// The editor index of `cove check --index` (docs/build.md, The editor index): one line per name in a module's file,
// with what the name is, where it is declared and how it is used, and the lines of what the checker knows that an
// editor would otherwise guess: each declaration's lines and its type's declaration, each `.`'s receiver and its
// members. Each module's nodes are read from its arenas, one node kind at a time, so no walk of the syntax tree is
// needed.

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

/** The target of no declaration. */
const std::string NO_TARGET = target_of("", 0, 0);

/**
 * Where a struct, union or enum is declared: a Cove tag's name, the generic's for an instance, a block-scope
 * definition's name, else the header's place for a C tag; NO_TARGET for none.
 */
std::string tag_target(const TagInfo &tag) {
    if (tag.sym != nullptr && tag.sym->module != nullptr) {
        return target_of(tag.sym->loc);
    }

    return tag.def != nullptr && tag.def->has_name() ? target_of(tag.def->name.segments.back().loc)
                                                     : target_of(tag.c_place);
}

/** The kinds of record whose use reads, writes, calls or takes the address of a value. */
const std::set<std::string_view> VALUE_KINDS = {"variable", "parameter", "property", "enumMember", "function", "method",
                                                "macro"};

/** The index kind of a C name: `type` where a type is named, else `macro`, `function` or `variable`. */
const char *c_kind(const CName &c, bool as_type) {
    bool function = c.type != nullptr && c.type->kind == SemKind::Function;

    return as_type ? "type" : c.kind == CKind::Macro ? "macro" : function ? "function" : "variable";
}

/**
 * The C name or macro `c` declares as `name`, a typedef first, then a value, then a macro: its kind and its
 * declaration; nothing if it declares none.
 */
std::optional<std::pair<const char *, const CName *>> c_declared(const CDeclarations &c, const std::string &name) {
    const auto *names = c.typedefs.contains(name) ? &c.typedefs : c.values.contains(name) ? &c.values : &c.macros;
    auto decl = names->find(name);

    if (decl == names->end()) {
        return std::nullopt;
    }

    return std::pair{c_kind(decl->second, names == &c.typedefs), &decl->second};
}

/** How an export or import line ends for a symbol: its kind, where it is declared, and 1 if static, else 0. */
std::string declared(const Symbol &sym) {
    return std::string(symbol_kind(sym)) + '\t' + target_of(declared_at(sym)) + '\t' + (sym.is_static ? "1" : "0");
}

class Indexer {
public:
    Indexer(Program &program, std::ostream &out) : _program(program), _out(out) {}

    /**
     * Write the sorted lines: an `impl` line for each impl, with the declaration of the type it is on; an `implements`
     * line for each function of a trait impl, to the trait's declaration of it; a `static` line for each impl function
     * without `self`, under that declaration; an `unused` line for each unused import; with them the `binding`,
     * `callable`, `export`, `impl`, `import`, `span`, `type`, `tag` and `test` lines (docs/build.md, The editor
     * index). Then the `member` lines of each type a `dot` line numbered, in the order completion offers them.
     */
    void members(const std::vector<UnusedImport> &unused) {
        for (const ImplInfo &impl : _program.impls.all) {
            const TraitDecl *trait = impl.trait != nullptr ? impl.trait->trait_def : nullptr;
            std::string type = impl_type_place(*impl.type);
            impl_line(impl, type);

            for (const auto &[name, function] : impl.functions) {
                const Decl *declared = trait != nullptr ? find_trait_function(*trait, name) : nullptr;

                if (declared != nullptr) {
                    _sorted.insert("implements\t" + target_of(function->loc) + '\t' + target_of(declared->name.loc) +
                                   '\n');
                }

                if (!function->decl->has_self && type != NO_TARGET) {
                    _sorted.insert("static\t" + type + '\t' + name + '\t' + target_of(function->loc) + '\t' +
                                   described(function->decl->sem) + '\n');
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

        for (size_t number = 0; number < _numbered.size(); number++) {
            receiver_members(number, _numbered[number]);
        }
    }

    /**
     * Write the records of `module`'s file, in the order of their places, and its block lines; keep the names it binds
     * and what `m::` reaches through it, which also gives completion the file's own names and C names.
     */
    void module(const Module &module) {
        _module = &module;
        accesses();
        imports();
        declarations();
        uses();
        labels();

        for (const auto &[offset, line] : _lines) {
            _out << line;
        }

        _lines.clear();
        blocks();
        dots();
        bindings();
        tags();
        hidden();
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

            shadowed_c_name(module, name);
        }
    }

    /**
     * Keep a `cname` line for the C name `name` that `module` exposes when a Cove declaration of that name is what
     * `m::name` reaches (spec 2.5), so that its importers' scope completion still has the C name they see (spec 2.2).
     */
    void shadowed_c_name(const Module &module, const std::string &name) {
        auto c = exported_declarations(module, name).empty() ? std::nullopt : c_declared(module.c_exported, name);

        if (c) {
            _sorted.insert("cname\t" + module.file->path + '\t' + name + '\t' + c->first + '\t' + c_target(*c->second) +
                           '\n');
        }
    }

    /**
     * What `m::name` names when `m` names `module`, as an export line's last five fields: kind, place, and 1 if static
     * (spec 2.5): the one declaration `exported_declarations` finds, else the C name or macro `module` exposes; empty
     * if it names nothing or is ambiguous.
     */
    std::string resolved(const Module &module, const std::string &name) {
        std::vector<Symbol *> found = exported_declarations(module, name);

        if (found.size() == 1) {
            return declared(*found[0]);
        }

        auto c = found.empty() ? c_declared(module.c_exported, name) : std::nullopt;

        return c ? std::string(c->first) + '\t' + c_target(*c->second) + "\t0" : "";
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

        scope_blocks();
    }

    /**
     * Write a `generic` block over each generic struct, from its name to its `}`, and each generic impl, from `impl`
     * to its `}`, which holds their type parameters; and a `prototype` block over each parameter list but a function
     * definition's, from its `(` to its `)`, which holds parameters of prototype scope (C23 6.2.1).
     */
    void scope_blocks() {
        std::set<const Type *> defined;  // each function definition's own type, whose parameters its block holds

        for (const Decl &decl : _module->ast.all<Decl>()) {
            if (decl.has_body) {
                defined.insert(decl.type);
            }
        }

        for (const TagDecl &tag : _module->ast.all<TagDecl>()) {
            if (!tag.type_params.empty() && tag.has_body) {
                block(tag.name.segments.back().loc, tag.body_end, "generic");
            }
        }

        for (const ImplDecl &impl : _module->ast.all<ImplDecl>()) {
            if (!impl.type_params.empty()) {
                block(impl.loc, impl.end_loc, "generic");
            }
        }

        for (const Type &type : _module->ast.all<Type>()) {
            if (type.kind == TypeKind::Function && !defined.contains(&type)) {
                block(type.loc, type.end_loc, "prototype");
            }
        }
    }

    /**
     * Write a `dot` line at each `.`, `->` and `?.` whose operand's type is known, with the number of the type whose
     * members it reaches: the operand's, or for `->` what it points to.
     */
    void dots() {
        for (const Expr &expr : _module->ast.all<Expr>()) {
            const SemType *type = expr.kind == ExprKind::Member && expr.lhs != nullptr ? expr.lhs->sem : nullptr;
            bool through = type != nullptr && (type->kind == SemKind::Pointer || type->kind == SemKind::Array);
            type = expr.op == "->" ? (through ? type->base : nullptr) : type;

            if (type != nullptr && type->kind != SemKind::Unknown && expr.op_loc.file == _module->file.get()) {
                _out << "dot\t" << _module->file->path << '\t' << expr.op_loc.line << '\t' << expr.op_loc.col << '\t'
                     << type_number(type) << '\n';
            }
        }
    }

    /** The number of `type` without its qualifiers, numbered on first use, whose members `members` writes. */
    size_t type_number(const SemType *type) {
        type = _program.types.without_quals(type);
        auto [found, added] = _numbers.try_emplace(type, _numbered.size());

        if (added) {
            _numbered.push_back(type);
        }

        return found->second;
    }

    /**
     * Write the `member` lines of type `number`, `type`, as completion offers them after `.` (spec 3.4, 4.1, 5.2): at
     * each pointer level, outermost first, its members, then one depth at a time those of the structs its composed
     * fields hold, each struct once; each level and depth one rank more, and within one, by name.
     */
    void receiver_members(size_t number, const SemType *type) {
        uint32_t rank = 0;

        for (const SemType *level = type; level != nullptr; level = pointee(level)) {
            std::vector<const SemType *> depth{level};
            std::set<const SemType *> seen{level};

            for (; !depth.empty(); rank++) {
                std::set<std::string> lines;  // this rank's, sorted by name
                std::vector<const SemType *> next;

                for (const SemType *each : depth) {
                    own_members(each, [&](const std::string &name, const char *kind, const std::string &at,
                                          const SemType *member_type, bool scoped) {
                        lines.insert("member\t" + std::to_string(number) + '\t' + name + '\t' + kind + '\t' + at +
                                     '\t' + described(member_type) + '\t' + std::to_string(rank) + '\t' +
                                     (scoped ? "1" : "0") + '\n');
                        const SemType *held = _program.types.without_quals(member_type);

                        if (std::string_view(kind) == "composed" && seen.insert(held).second) {
                            next.push_back(held);
                        }
                    });
                }

                std::ranges::for_each(lines, [this](const std::string &line) { _out << line; });
                depth = std::move(next);
            }
        }
    }

    /** What a pointer points to, without its qualifiers; null for another type. */
    const SemType *pointee(const SemType *type) {
        return type->kind == SemKind::Pointer ? _program.types.without_quals(type->base) : nullptr;
    }

    /** A member's name, kind, place as a target, type, and whether the impl-scope rule decides it (spec 3.5). */
    using MemberSink = std::function<void(const std::string &, const char *, const std::string &, const SemType *, bool)>;

    /**
     * Give `sink` the members of `type` itself: the fields of a struct, union or instance; the methods of its impls and
     * of its generic's impls but those an impl of the instance hides (spec 8.6), with the instance's types; for a type
     * parameter, the methods its bounds declare, with the parameter for `Self` (spec 8.7).
     */
    void own_members(const SemType *type, const MemberSink &sink) {
        TagInfo *tag = type->kind == SemKind::Tag && type->tag->kind != TagKind::Enum ? type->tag : nullptr;
        bool instance = tag != nullptr && !tag->type_args.empty();
        bool built = tag != nullptr && tag->fields_state == FieldsState::Built;
        const std::vector<Field> *fields = instance ? _program.types.instance_fields(*tag) : built ? &tag->fields : nullptr;

        for (size_t i = 0; fields != nullptr && i < fields->size(); i++) {
            const Field &field = (*fields)[i];
            sink(field.name, field.is_composed ? "composed" : "property", field_target(field), field.type, false);
        }

        // Only a struct, union, built-in, vector or pointer type has impls (spec 3.8), as the checker asks for them.
        bool has_impls = type->kind == SemKind::Tag || type->kind == SemKind::Builtin ||
                         type->kind == SemKind::Vector || type->kind == SemKind::Pointer;
        const Symbol *own = has_impls ? impl_type_symbol(_program.impls, type) : nullptr;
        const Symbol *generic = instance ? tag->sym : nullptr;

        for (const ImplInfo &impl : _program.impls.all) {
            bool applies = impl.type != nullptr && (impl.type == own || impl.type == generic);

            for (const auto &[name, function] : impl.functions) {
                bool hidden = impl.type == generic && own != nullptr &&
                              hiding_function(_program.impls, *own, *function) != nullptr;
                Substitution substitution = impl.type == generic && function->impl_type_params() != nullptr
                                                ? bind_function_type_args(*function, tag->type_args)
                                                : Substitution{};

                if (applies && function->decl->has_self && !hidden) {
                    sink(name, "method", target_of(function->loc),
                         _program.types.substitute(function->decl->sem, substitution), true);
                }
            }
        }

        if (type->kind == SemKind::Param) {
            bound_methods(type, sink);
        }
    }

    /** Give `sink` the methods the bounds of the type parameter `type` declare, with `type` for `Self` (spec 8.7). */
    void bound_methods(const SemType *type, const MemberSink &sink) {
        for (const NamePath &bound : type->param->bounds) {
            const TraitDecl *trait = bound.sym != nullptr ? bound.sym->trait_def : nullptr;
            Substitution self = trait != nullptr ? Substitution{{&trait->self_param, type}} : Substitution{};

            for (const DeclGroup *group : trait != nullptr ? trait->items : std::vector<DeclGroup *>{}) {
                for (const Decl *decl : group->decls) {
                    if (decl->has_self) {
                        sink(decl->name.name, "method", target_of(decl->name.loc),
                             _program.types.substitute(decl->sem, self), false);
                    }
                }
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
     * Keep a `tag` line for each tag the file can name after `struct`, `union` or `enum`: its module's Cove tags, those
     * its imports bind and the C tags its module sees (spec 2.2), each under its keyword, with its declaration.
     */
    void tags() {
        auto add = [this](TagKind kind, const std::string &name, const std::string &to) {
            if (to != NO_TARGET) {
                _sorted.insert("tag\t" + _module->file->path + '\t' + std::string(tag_keyword(kind)) + '\t' + name +
                               '\t' + to + '\n');
            }
        };

        auto add_symbols = [&add](const auto &symbols) {
            for (const auto &[name, sym] : symbols) {
                if (sym->kind == SymbolKind::Tag) {
                    add(sym->tag_kind, name, target_of(declared_at(*sym)));
                }
            }
        };
        add_symbols(_module->scope.symbols);
        add_symbols(_module->scope.imported);

        for (const std::string &key : _module->c_visible.tags | std::views::keys) {
            for (TagKind kind : {TagKind::Struct, TagKind::Union, TagKind::Enum}) {
                std::string keyword = std::string(tag_keyword(kind)) + ' ';
                const TagInfo *tag = key.starts_with(keyword) ? _program.types.find_c_tag(kind, key.substr(keyword.size()))
                                                              : nullptr;

                if (tag != nullptr) {
                    add(kind, key.substr(keyword.size()), target_of(tag->c_place));
                }
            }
        }
    }

    /**
     * Keep a `hidden` line at each C name or tag the module's C file cannot see or does not declare, for which a
     * module exposes it (spec 2.2), naming that module, whose import the editor offers.
     */
    void hidden() {
        for (const NameFinding &finding : _module->name_findings) {
            bool unseen = finding.problem == NameProblem::NotVisible || finding.problem == NameProblem::NotInCFile;
            const Module *exposing = unseen ? finding_exposer(_program, *_module, finding) : nullptr;

            if (exposing != nullptr) {
                _sorted.insert("hidden\t" + target_of(finding.path->loc()) + '\t' + exposing->name + '\n');
            }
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
                    record("use", Ident{listed.name, listed.loc}, c_name->first, c_target(*c_name->second));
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
            const Ident *name = tag.has_name() ? &tag.name.segments.back() : nullptr;

            if (tag.has_body && name != nullptr) {
                declare(*name, tag.kind == TagKind::Enum ? "enum" : "struct", tag.name.sym);
                span(*name, tag.loc.line, name->loc.line, tag.body_end.line);
            }

            for (const DeclGroup *group : tag.members) {
                for (const Decl *decl : group->decls) {
                    declare(decl->name, "property", nullptr, decl->sem, name != nullptr ? name->name : "");
                }
            }

            for (const Enumerator &value : tag.enumerators) {
                declare(value.name, "enumMember", value.sym);
            }

            type_params(tag.type_params);
        }

        for (const TraitDecl &trait : _module->ast.all<TraitDecl>()) {
            declare(trait.name, "interface", trait.sym);
            span(trait.name, trait.loc.line, trait.name.loc.line, trait.end_loc.line);

            for (const DeclGroup *group : trait.items) {
                for (const Decl *decl : group->decls) {
                    declare(decl->name, decl->has_self ? "method" : "function", nullptr, decl->sem, trait.name.name);
                }
            }
        }

        for (const Decl &decl : _module->ast.all<Decl>()) {
            bool is_typedef = decl.group != nullptr && (decl.group->storage & STORAGE_TYPEDEF) != 0;
            const char *kind =
                is_typedef ? "type" : decl.has_self ? "method" : decl.is_function() ? "function" : "variable";
            declare(decl.name, kind, decl.sym, decl.sem);
            type_params(decl.type_params);
            type_line(decl.name, type_target(decl.type, decl.sem));

            if (decl.group != nullptr && decl.end_loc.file != nullptr) {
                span(decl.name, decl.group->loc.line, decl.signature_end.line, decl.end_loc.line);
            }
        }

        for (const ImplDecl &impl : _module->ast.all<ImplDecl>()) {
            type_params(impl.type_params);
            impl_head(impl);
            path(impl.trait, nullptr, true);
        }

        for (const Type &type : _module->ast.all<Type>()) {
            for (const Param &param : type.params) {
                declare(param.name, "parameter", nullptr, param.sem);
                type_line(param.name, type_target(param.type, param.sem));

                if (param.loc.file != nullptr) {
                    span(param.name, param.loc.line, param.name.loc.line, param.name.loc.line);
                }
            }

            declare(type.va_param.name, "parameter", nullptr);
        }
    }

    /**
     * Keep the `impl` line of `impl`: where its head is, its last name segment, else its `impl` keyword (`impl int`),
     * where its trait is, and `type`, where the type it is on is declared (impl_type_place).
     */
    void impl_line(const ImplInfo &impl, const std::string &type) {
        const ImplDecl &decl = *impl.decl;
        const Loc &head = decl.target.segments.empty() ? decl.loc : decl.target.segments.back().loc;
        const Loc trait = impl.trait != nullptr ? declared_at(*impl.trait) : Loc{};
        _sorted.insert("impl\t" + target_of(head) + '\t' + target_of(trait) + '\t' + type + '\n');
    }

    /**
     * Where the struct, union or enum an impl is on is declared, through pointers and typedefs (spec 3.7, 3.8, 8.6):
     * for a generic impl or an instance's, the generic struct; NO_TARGET for a built-in type.
     */
    std::string impl_type_place(const Symbol &type) {
        const SemType *sem = type.type != nullptr ? type.type
                                                  : _program.types.tag_type(_program.types.tag_for_symbol(type));

        for (; sem->kind == SemKind::Pointer; sem = sem->base) {
        }

        return sem->kind == SemKind::Tag ? tag_target(*sem->tag) : NO_TARGET;
    }

    /**
     * Where the type a declaration is declared with is declared, through pointers, arrays and a function's result: the
     * declaration a written type name names, else for a struct, union or enum, as `auto` or `typeof` give one, its
     * tag's; NO_TARGET for any other type.
     */
    std::string type_target(const Type *type, const SemType *sem) {
        for (; type != nullptr && type->base != nullptr && is_derived(type->kind); type = type->base) {
        }

        // A name whose declaration has no place, as a C typedef libclang gives no file, has its checked type's.
        std::string named = type != nullptr && type->kind == TypeKind::Named ? name_target(type->name, true).second
                                                                             : NO_TARGET;

        if (named != NO_TARGET) {
            return named;
        }

        for (; sem != nullptr && sem->base != nullptr && is_derived_type(*sem); sem = sem->base) {
        }

        return sem != nullptr && sem->kind == SemKind::Tag ? tag_target(*sem->tag) : NO_TARGET;
    }

    /** Whether a checked type is a pointer, an array or a function, whose base the walk to a declaration follows. */
    static bool is_derived_type(const SemType &type) {
        return type.kind == SemKind::Pointer || type.kind == SemKind::Array || type.kind == SemKind::Function;
    }

    /**
     * Keep a `type` line from the declaration of `name` to `to`, the declaration of its type, unless that is none; at
     * the name's place in the module's file, also where it is not spelled, as `self` at its method's `(`, which its
     * uses target.
     */
    void type_line(const Ident &name, const std::string &to) {
        if (to != NO_TARGET && name.loc.file == _module->file.get()) {
            _sorted.insert("type\t" + target_of(name.loc) + '\t' + to + '\n');
        }
    }

    /** Keep a `span` line of the declaration of `name`: its first line, its signature's last and its last. */
    void span(const Ident &name, uint32_t first, uint32_t signature, uint32_t last) {
        if (spells(name)) {
            _sorted.insert("span\t" + target_of(name.loc) + '\t' + std::to_string(first) + '\t' +
                           std::to_string(signature) + '\t' + std::to_string(last) + '\n');
        }
    }

    /** An impl's head, as `path` records it, or its qualifiers and its last segment to head_target's declaration. */
    void impl_head(const ImplDecl &impl) {
        const NamePath &head = impl.target;

        if (head.segments.empty() || head.sym == nullptr || head.sym->module != nullptr) {
            path(head, nullptr, true);

            return;
        }

        qualifiers(head, nullptr);
        auto [kind, to] = head_target(impl);

        if (to != NO_TARGET) {
            record("use", head.segments.back(), kind, to);
        }
    }

    /**
     * What an impl's head names, which `Self` names in it too, as an index kind and a target, once per impl: what
     * resolution bound it to; or, when its symbol is the one collection made for a C struct, a C typedef or an
     * instance, which has no module and no place, what its name names (type_name_target); for a head written as a
     * type (`impl box_t *`, `impl struct tm *`, `impl int`), the declaration it names through pointers, by its spelling
     * or else its type (type_target), none for a built-in type.
     */
    std::pair<const char *, std::string> head_target(const ImplDecl &impl) {
        auto known = _heads.find(&impl);

        if (known != _heads.end()) {
            return known->second;
        }

        const NamePath &head = impl.target;
        std::pair<const char *, std::string> found{"type", NO_TARGET};

        if (impl.type != nullptr) {
            found.second = type_target(impl.type, head.sym != nullptr ? head.sym->type : nullptr);
        } else if (!head.segments.empty() && (head.sym == nullptr || head.sym->module != nullptr)) {
            found = name_target(head, true);
        } else if (!head.segments.empty()) {
            found = type_name_target(head.segments, impl.target_is_tag);
        }

        return _heads.emplace(&impl, found).first->second;
    }

    /**
     * What a written impl type name names, as an index kind and a target, as collection and resolution look it up
     * (collect_impls.cpp, `resolve_impl_path`): the C tag of `struct tag`, the C typedef no Cove declaration hides,
     * else the Cove declaration, an instance's generic or a Cove typedef of a C struct; `type` and NO_TARGET for none.
     */
    std::pair<const char *, std::string> type_name_target(std::span<const Ident> segments, bool is_tag) {
        const CName *c = is_tag ? nullptr : c_typedef_name(*_module, segments);
        TagInfo *tag = is_tag ? _program.types.find_c_tag(TagKind::Struct, segments.back().name) : nullptr;
        const Symbol *sym = c == nullptr && tag == nullptr ? lookup_module_level(*_module, segments) : nullptr;

        if (c != nullptr) {
            return {"type", c_target(*c)};
        }

        if (tag != nullptr) {
            return {"struct", target_of(tag->c_place)};
        }

        return sym != nullptr && sym->module != nullptr ? std::pair{symbol_kind(*sym), target_of(sym->loc)}
                                                        : std::pair{"type", NO_TARGET};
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
     * impl as its container; else at its own place, with `type`, its declared type, as its detail, and `container`, a
     * field's struct or union or a trait function's trait.
     */
    void declare(const Ident &name, const char *kind, const Symbol *sym, const SemType *type = nullptr,
                 const std::string &container = "") {
        if (sym == nullptr) {
            record("decl", name, kind, target_of(name.loc), described(type), container);

            return;
        }

        std::string spelling = sym->impl != nullptr ? impl_function_spelling(*sym) : "";
        std::string impl = spelling.empty() ? "" : spelling.substr(0, spelling.size() - sym->name.size() - 2);
        std::string signature = sym->kind == SymbolKind::Function ? described(type) : "";
        record("top", name, symbol_kind(*sym), target_of(declared_at(*sym)), signature, impl);
    }

    /**
     * Fill `_access` with how each name of an expression is used (docs/build.md, The editor index): an argument of a
     * function-like macro's call, whose expansion may do anything with it, then the name a store writes, or a
     * designator, then a call's callee, then the operand of `&`, after parentheses, a name's last segment or a member's
     * name; then every other name of an expression, which is read.
     */
    void accesses() {
        _access.clear();
        auto mark = [this](const Expr *expr, const char *access) {
            expr = expr != nullptr ? strip_parens(expr) : nullptr;
            bool named = expr != nullptr && expr->kind == ExprKind::Name && !expr->name.segments.empty();
            const Ident *name = named                                               ? &expr->name.segments.back()
                                : expr != nullptr && expr->kind == ExprKind::Member ? &expr->member
                                                                                    : nullptr;

            if (name != nullptr) {
                _access.try_emplace(name->loc.offset, access);
            }
        };
        const auto &exprs = _module->ast.all<Expr>();

        for (const Expr &e : exprs) {
            bool named = e.kind == ExprKind::Call && e.lhs != nullptr && e.lhs->kind == ExprKind::Name;
            const NamePath *callee = named ? &e.lhs->name : nullptr;

            if (callee != nullptr && callee->c_decl != nullptr && callee->c_decl->function_like) {
                std::ranges::for_each(e.args, [&](const Expr *arg) { mark(arg, "macro"); });
            }
        }

        std::ranges::for_each(exprs, [&](const Expr &e) { mark(written_operand(e), "write"); });

        for (const Initializer &init : _module->ast.all<Initializer>()) {
            for (const InitItem &item : init.items) {
                std::ranges::for_each(item.designators, [this](const Designator &d) {
                    if (d.is_field) {
                        _access.try_emplace(d.field.loc.offset, "write");
                    }
                });
            }
        }

        std::ranges::for_each(exprs, [&](const Expr &e) {
            mark(e.kind == ExprKind::Call ? callee_of(e.lhs) : nullptr, "call");
        });
        std::ranges::for_each(exprs, [&](const Expr &e) {
            mark(e.kind == ExprKind::Unary && e.op == "&" ? e.lhs : nullptr, "address");
        });
        std::ranges::for_each(exprs, [&](const Expr &e) { mark(&e, "read"); });
    }

    /**
     * The expression a call calls, after parentheses and each `*` that gives a function, as `(*fp)(1)` calls `fp`
     * (C23 6.5.3.2); `(*to)(1)` calls the pointer `to` points to, which it reads.
     */
    static const Expr *callee_of(const Expr *callee) {
        for (; callee != nullptr; callee = callee->lhs) {
            callee = strip_parens(callee);
            const SemType *pointee = callee->kind == ExprKind::Unary && callee->op == "*" ? callee->sem : nullptr;

            if (pointee == nullptr || pointee->kind != SemKind::Function) {
                return callee;
            }
        }

        return nullptr;
    }

    /**
     * Keep a `callable` line for the declaration at `to`, a value a use names, when `type`, its type, is a pointer to a
     * function, so that `cove query callers` lists the uses of what can be called by its type, not its kind.
     */
    void callable_line(const std::string &to, const SemType *type) {
        bool pointer = type != nullptr && type->kind == SemKind::Pointer;

        if (to != NO_TARGET && pointer && type->base->kind == SemKind::Function) {
            _sorted.insert("callable\t" + to + '\n');
        }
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

    /** Where a field is declared: in a Cove struct, else in a C header. */
    static std::string field_target(const Field &field) {
        return field.loc.file != nullptr ? target_of(field.loc) : target_of(field.c_place);
    }

    /**
     * A member or designator, to the field the checker found, if it found one; for a C member, a `type` line from its
     * place to its type's declaration, as for any C declaration a record names.
     */
    void field(const Ident &name, const Field *found) {
        record("use", name, "property", found != nullptr ? field_target(*found) : target_of(Loc{}),
               found != nullptr ? described(found->type) : "");

        if (found != nullptr) {
            callable_line(field_target(*found), found->type);
        }

        if (found != nullptr && found->loc.file == nullptr && !found->c_type_place.file.empty()) {
            _sorted.insert("type\t" + target_of(found->c_place) + '\t' + target_of(found->c_type_place) + '\n');
        }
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
            record("use", function.member, "method", target_of(declared != nullptr ? declared->name.loc : Loc{}),
                   described(function.sem));
        } else if (function.kind == ExprKind::Name && call.method != nullptr) {
            qualifiers(function.name, call.method);
            const Ident &last = function.name.segments.back();
            record("use", last, "method", target_of(call.method->loc), described(function.sem));
        } else if (function.kind == ExprKind::Name && function.name.c_decl != nullptr &&
                   function.name.c_decl->function_like) {
            macro_call(call, function.name);
        }
    }

    /**
     * A function-like macro's name at its call, with the call's type as its detail; and an `untyped` line there with
     * the reason when Cove cannot tell that type (spec 2.4).
     */
    void macro_call(const Expr &call, const NamePath &macro) {
        const Ident &last = macro.segments.back();
        record("use", last, "macro", c_target(*macro.c_decl), described(call.sem));
        type_line(last, type_target(nullptr, call.sem));
        auto why = _program.untyped_calls.find(&call);

        if (why != _program.untyped_calls.end() && spells(last)) {
            _sorted.insert("untyped\t" + target_of(last.loc) + '\t' + why->second + '\n');
        }
    }

    /** A name as written: its qualifiers, then its last segment, by what resolution bound it to. */
    void path(const NamePath &name, const SemType *type, bool as_type) {
        if (name.segments.empty()) {
            return;
        }

        module_use(name.c_module);  // `m` of `m::cname`, which resolution dropped
        qualifiers(name, name.sym);
        auto [kind, to] = name_target(name, as_type);

        if (kind != nullptr) {
            record("use", name.segments.back(), kind, to, described(type));
            callable_line(to, type);
        }

        // A macro's type is its use's, which no declaration of it gives: a `type` line at the use.
        if (name.c_decl != nullptr && name.c_decl->kind == CKind::Macro) {
            type_line(name.segments.back(), type_target(nullptr, type));
        }
    }

    /**
     * What resolution bound a name's last segment to: its index kind and its declaration as a target; a null kind for
     * nothing, or for a type name, `type` and NO_TARGET.
     */
    std::pair<const char *, std::string> name_target(const NamePath &name, bool as_type) {
        const LocalRef &local = name.local;

        if (name.self_impl != nullptr && !name.is_qualified()) {
            return head_target(*name.self_impl);
        }

        if (name.sym != nullptr) {
            return {symbol_kind(*name.sym), target_of(declared_at(*name.sym))};
        }

        if (local.decl != nullptr) {
            return {as_type ? "type" : "variable", target_of(local.decl->name.loc)};
        }

        if (local.param != nullptr) {
            return {"parameter", target_of(local.param->name.loc)};
        }

        if (local.tag != nullptr) {
            return {local.tag->kind == TagKind::Enum ? "enum" : "struct", target_of(local.tag->name.segments.back().loc)};
        }

        if (local.enumerator != nullptr) {
            return {"enumMember", target_of(local.enumerator->name.loc)};
        }

        if (local.type_param != nullptr) {
            return {"typeParameter", target_of(local.type_param->name.loc)};
        }

        if (name.c_decl != nullptr) {
            return {c_kind(*name.c_decl, as_type), c_target(*name.c_decl)};
        }

        return {as_type ? "type" : nullptr, NO_TARGET};
    }

    /**
     * Where a C name is declared, as a target: its header's place, with a `span` line of its extent and a `type` line
     * to its type's declaration when the header reader gave them; for a macro of the module's own `#define`, the
     * directive's line in the module's file and the macro's name there; else NO_TARGET.
     */
    std::string c_target(const CName &c) {
        if (c.file.empty()) {
            return c.kind == CKind::Macro && c.directive != 0 ? own_macro_target(c.directive - 1) : NO_TARGET;
        }

        std::string to = target_of(c.file, c.line, c.col);

        if (c.first_line != 0) {
            std::string last = std::to_string(c.last_line);
            _sorted.insert("span\t" + to + '\t' + std::to_string(c.first_line) + '\t' + last + '\t' + last + '\n');
        }

        if (!c.type_place.file.empty()) {
            _sorted.insert("type\t" + to + '\t' + target_of(c.type_place) + '\n');
        }

        return to;
    }

    /**
     * Where the module's own preprocessor line `directive`, a `#define`, defines its macro: the name after `define` on
     * its first line, with a `span` line over its lines.
     */
    std::string own_macro_target(uint32_t directive) {
        const auto [first, last] = _module->directive_lines.at(directive);
        std::string_view text = _module->file->line_text(first);
        size_t keyword = text.find("define");
        size_t name = keyword == std::string_view::npos ? keyword : text.find_first_not_of(" \t", keyword + 6);

        if (name == std::string_view::npos) {
            return NO_TARGET;
        }

        std::string to = target_of(_module->file->path, first, static_cast<uint32_t>(name + 1));
        _sorted.insert("span\t" + to + '\t' + std::to_string(first) + '\t' + std::to_string(last) + '\t' +
                       std::to_string(last) + '\n');

        return to;
    }

    /**
     * The segments before a name's last: a module, else for `Self` what its impl's head names, else what the first one
     * names in this file (a typedef of a struct), else the trait or the type of the impl that defines `function`,
     * which the name names or calls (`T::Tr`), the type as the name spells it (type_name_target).
     */
    void qualifiers(const NamePath &name, const Symbol *function) {
        const ImplInfo *impl = function != nullptr ? function->impl : nullptr;

        for (size_t i = 0; i + 1 < name.segments.size(); i++) {
            const Ident &ident = name.segments[i];
            const Symbol *seen = i == 0 ? find_unqualified(_module->scope, ident.name) : nullptr;

            if (module_use(ident)) {
                continue;
            }

            if (i == 0 && name.self_impl != nullptr) {
                auto [kind, to] = head_target(*name.self_impl);
                record("use", ident, kind, to);
            } else if (seen != nullptr && seen->module != nullptr) {
                record("use", ident, symbol_kind(*seen), target_of(seen->loc));
            } else if (impl != nullptr && impl->trait != nullptr && impl->trait->name == ident.name) {
                record("use", ident, "interface", target_of(declared_at(*impl->trait)));
            } else if (impl != nullptr) {
                auto [kind, to] = type_name_target(std::span(name.segments).first(i + 1), false);
                record("use", ident, kind, to);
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

    /** A value's type as a hover shows it; empty when the frontend does not know it. */
    static std::string described(const SemType *type) {
        return type == nullptr || type->kind == SemKind::Unknown ? "" : describe_type(type);
    }

    /**
     * Whether `name` is spelled at its place in the module's file, unlike `self`, which the parser places at its
     * method's `(`, and its type `Self`, at the method's name.
     */
    bool spells(const Ident &name) const {
        const Loc &at = name.loc;

        return at.file == _module->file.get() && !name.name.empty() &&
               at.file->text.compare(at.offset, name.name.size(), name.name) == 0;
    }

    /**
     * Keep a record of twelve fields, unless its place has one already or the name is not spelled there: its access,
     * for a use of a value, how `_access` says the name is used, a function's or method's `address` where it is read;
     * `container`, an impl function's impl, a field's struct or union or a trait function's trait.
     */
    void record(const char *role, const Ident &name, const char *kind, const std::string &to,
                const std::string &detail = "", const std::string &container = "") {
        if (!spells(name)) {
            return;
        }

        const Loc &at = name.loc;
        auto found = std::string_view(role) == "use" && VALUE_KINDS.contains(kind) ? _access.find(at.offset)
                                                                                    : _access.end();
        bool function = std::string_view(kind) == "function" || std::string_view(kind) == "method";
        std::string_view access = found == _access.end()                           ? ""
                                  : function && std::string_view(found->second) == "read" ? "address"
                                                                                           : found->second;
        std::ostringstream line;
        line << role << '\t' << at.file->path << '\t' << at.line << '\t' << at.col << '\t' << name.name.size() << '\t'
             << kind << '\t' << to << '\t' << detail << '\t' << access << '\t' << container << '\n';
        _lines.emplace(at.offset, line.str());
    }

    Program &_program;
    std::ostream &_out;
    const Module *_module = nullptr;

    /** How the current module's expressions use each name, by its offset (accesses). */
    std::unordered_map<uint32_t, const char *> _access;

    /** What each impl's head names (head_target). */
    std::unordered_map<const ImplDecl *, std::pair<const char *, std::string>> _heads;

    /** The number of each type a `dot` line names, and the types by number, whose `member` lines `members` writes. */
    std::unordered_map<const SemType *, size_t> _numbers;
    std::vector<const SemType *> _numbered;

    /** The current module's records by their offset: the first record for a place wins, and they print in order. */
    std::map<uint32_t, std::string> _lines;

    /** The sorted lines of `members`, each once: `export`, `impl`, `implements`, `span`, `type` and the others. */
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
