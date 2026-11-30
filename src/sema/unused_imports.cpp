// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/unused_imports.h"

#include <algorithm>
#include <cctype>
#include <unordered_set>

#include "lex/lexer.h"
#include "sema/impls.h"
#include "sema/lookup.h"

// What marks an import used: a module the program relies on without a name among those it brings in, its binding or a
// name it brings before a `::` or as an impl's head, a list entry or a name its `*` brings, a C name its module exposes,
// an impl's function in its module or one it re-exports, a word of a preprocessor line or of an attribute's arguments
// by its spelling, and, for a name left to C, every import (docs/build.md, warn_unused_imports).

namespace cove {

namespace {

/**
 * Whether `from`, or a module it imports at any depth, is one `holds` accepts: what removing an import of `from` may
 * drop from the program.
 */
template <typename Holds> bool reaches(const Module &from, Holds holds) {
    std::vector<const Module *> todo = {&from};
    std::unordered_set<const Module *> seen = {&from};

    while (!todo.empty()) {
        const Module *module = todo.back();
        todo.pop_back();

        if (holds(*module)) {
            return true;
        }

        for (const Import &import : module->imports.imports) {
            if (import.target != nullptr && seen.insert(import.target).second) {
                todo.push_back(import.target);
            }
        }
    }

    return false;
}

/** Whether a module has an `import c` line. */
bool has_c_header(const Module &module) {
    return std::ranges::any_of(module.imports.imports, [](const Import &i) { return i.kind == ImportKind::CHeader; });
}

/**
 * The modules holding a trait impl that a bound finds anywhere in the program (spec 8.7), not through an import: one
 * outside its trait's module, on a type its own module does not declare, such as a built-in, pointer or C struct type
 * (spec 3.7, 3.8). An impl in the trait's or the struct's module is loaded wherever that trait or struct is named.
 */
std::unordered_set<const Module *> free_impl_modules(const ImplTable &impls) {
    std::unordered_set<const Module *> result;

    for (const ImplInfo &impl : impls.all) {
        if (impl.trait != nullptr && impl.trait->module != impl.module &&
            (impl.type == nullptr || impl.type->module != impl.module)) {
            result.insert(impl.module);
        }
    }

    return result;
}

/** The uses of one module's imports, marked by the names its file writes. */
class ImportUses {
public:
    /**
     * Keep a use for each judged import: a module import, not `export import`, whose module loaded; mark those the
     * program relies on without a name, then the words of the file's preprocessor lines and attributes.
     *
     * @param free_impls - free_impl_modules' result.
     * @param c_names - Program::c_names, what some C file of the program declares.
     */
    ImportUses(const Module &module, const std::unordered_set<const Module *> &free_impls,
               const std::unordered_set<std::string> &c_names)
        : _module(module), _c_names(c_names) {
        for (const Import &import : module.imports.imports) {
            if (import.kind == ImportKind::Module && !import.is_export && import.target != nullptr) {
                _uses.push_back({&import, false, false, std::vector<bool>(import.names.size())});
            }
        }

        relied_on(free_impls);
        directive_words();
        attribute_words();
    }

    /**
     * Mark what a name of this spelling may use: the entry it binds, the import it is the binding of, an import whose
     * module declares or exposes it, and that import's `*`. Matching by spelling only ever adds uses.
     */
    void word(const std::string &name) {
        for (Use &use : _uses) {
            const Import &import = *use.import;
            bool listed = false;

            for (size_t j = 0; j < import.names.size(); j++) {
                if (import.names[j].binding == name) {
                    use.entries[j] = true;
                    listed = true;
                }
            }

            bool exported = !exported_declarations(*import.target, name).empty();
            use.wildcard = use.wildcard || (import.is_wildcard && exported);
            use.whole = use.whole || listed || exported || import.binding == name ||
                        import.target->c_exported.has(name);
        }
    }

    /** Mark every import whose module is `impl_module` or re-exports it, as impl_in_scope decides (spec 3.5). */
    void impl(const Module &impl_module) {
        for (Use &use : _uses) {
            const Module &target = *use.import->target;

            if (&target == &impl_module || std::ranges::count(target.reexports, &impl_module) > 0) {
                use.whole = true;
            }
        }
    }

    /**
     * Mark what a name as resolved uses: each name before a `::`, a module, type or trait (`T::Tr::f`), by its
     * spelling, the import or entry that bound it or the C name it names, an impl's module; a C struct, a C tag, or a
     * name left to C that some C file of the program declares, marks every import, since any header in the program may
     * be the one that declares it; an `[[export]]` name the imports whose module's header declares it; a name no C file
     * declares, as `__func__` or a member in `offsetof`, marks none.
     * `m::cname` needs no word for `m`: the C name marks m's import, whose module exposes it.
     *
     * @param tag - `path` is the tag of `struct`, `union` or `enum`, which C keeps apart from other names.
     */
    void name(const NamePath &path, bool tag = false) {
        if (path.segments.empty()) {
            return;
        }

        const std::string &last = path.segments.back().name;
        auto imported = _module.scope.imported.find(last);
        bool bare = !path.is_qualified(); // also true for `m::cname`, whose `m` bind_c_name dropped
        bool unresolved = path.sym == nullptr && path.local == LocalRef{} && path.c_decl == nullptr;

        for (size_t i = 0; i + 1 < path.segments.size(); i++) {
            word(path.segments[i].name);
        }

        if (path.sym != nullptr && path.sym->impl != nullptr) {
            impl(*path.sym->impl->module);
        }

        if (bare && (path.c_decl != nullptr ||
                     (imported != _module.scope.imported.end() && imported->second == path.sym))) {
            word(last);
        } else if (bare && unresolved && export_name(last)) {
            return;
        } else if ((path.sym != nullptr && path.sym->is_c_struct()) ||
                   (bare && unresolved && (tag || _c_names.contains(last)))) {
            all();
        }
    }

    /** Append a finding for each judged import nothing used, else for each of its unused entries and its `*`. */
    void unused(std::vector<UnusedImport> &out) const {
        for (const Use &use : _uses) {
            const Import &import = *use.import;

            if (!use.whole) {
                out.push_back({&_module, &import, "", import.loc});

                continue;
            }

            for (size_t j = 0; j < import.names.size(); j++) {
                if (!use.entries[j]) {
                    out.push_back({&_module, &import, import.names[j].name, import.names[j].loc});
                }
            }

            if (import.is_wildcard && !use.wildcard) {
                out.push_back({&_module, &import, "*", import.wildcard_loc});
            }
        }
    }

private:
    /** What marks one judged import used. */
    struct Use {
        const Import *import = nullptr;

        /** The import is used. */
        bool whole = false;

        /** A name its `*` brings is used. */
        bool wildcard = false;

        /** Per Import::names, whether that entry is used. */
        std::vector<bool> entries;
    };

    /**
     * Mark whole each import whose removal may drop from the program a module it relies on without naming it: one with
     * a trait impl a bound finds anywhere, or, in a file with an `import c` line, one with a C header, since the file's
     * own headers are read after its imports' and may rely on them (spec 2.4). Its entries are still judged.
     */
    void relied_on(const std::unordered_set<const Module *> &free_impls) {
        bool own_headers = has_c_header(_module);

        for (Use &use : _uses) {
            use.whole = reaches(*use.import->target, [&](const Module &module) {
                return free_impls.contains(&module) || (own_headers && has_c_header(module));
            });
        }
    }

    /**
     * Mark each import whose module's header declares `name` as an `[[export]]` name, for a name left to C (spec 3.6).
     *
     * @returns true if the module's own or an import's header declares it.
     */
    bool export_name(const std::string &name) {
        bool declared = declares_export_name(_module, _module, name);

        for (Use &use : _uses) {
            if (declares_export_name(_module, *use.import->target, name)) {
                use.whole = true;
                declared = true;
            }
        }

        return declared;
    }

    /** Mark every judged import used. */
    void all() {
        for (Use &use : _uses) {
            use.whole = true;
        }
    }

    /** Each identifier of each preprocessor line as a word. */
    void directive_words() {
        auto word_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };

        for (const Token &token : _module.tokens) {
            for (size_t i = 0; token.kind == TokenKind::Directive && i < token.text.size(); i++) {
                size_t start = i;

                while (i < token.text.size() && word_char(token.text[i])) {
                    i++;
                }

                if (i > start && std::isdigit(static_cast<unsigned char>(token.text[start])) == 0) {
                    word(std::string(token.text.substr(start, i - start)));
                }
            }
        }
    }

    /**
     * Each identifier in the arguments of an attribute, between `[[` and `]]`, as a word: they are C text that nothing
     * resolves. The attribute's own name, such as `test`, names nothing an import declares.
     */
    void attribute_words() {
        const std::vector<Token> &tokens = _module.tokens;
        bool inside = false;
        int depth = 0; // of the parentheses inside the attribute

        for (size_t i = 0; i + 1 < tokens.size(); i++) {
            if (!inside && tokens[i].is("[") && tokens[i + 1].is("[")) {
                inside = true;
            } else if (inside && depth == 0 && tokens[i].is("]") && tokens[i + 1].is("]")) {
                inside = false;
            } else if (inside) {
                depth += static_cast<int>(tokens[i].is("(")) - static_cast<int>(tokens[i].is(")"));
            }

            if (inside && depth > 0 && tokens[i].kind == TokenKind::Identifier) {
                word(std::string(tokens[i].text));
            }
        }
    }

    const Module &_module;

    /** One per judged import, in the order of the imports. */
    std::vector<Use> _uses;

    /** Program::c_names: an unresolved name some C file declares may be any import's. */
    const std::unordered_set<std::string> &_c_names;
};

/** Mark the uses of the names, impl functions and struct operators of `module`'s arenas. */
void walk(ImportUses &uses, const Module &module, const ImplTable &impls) {
    auto bounds = [&uses](const std::vector<TypeParam> &params) {
        for (const TypeParam &param : params) {
            for (const NamePath &bound : param.bounds) {
                uses.name(bound);
            }
        }
    };

    for (const Type &type : module.ast.all<Type>()) {
        if (type.kind == TypeKind::Named) {
            uses.name(type.name);
        }
    }

    for (const TagDecl &tag : module.ast.all<TagDecl>()) {
        uses.name(tag.name, true);
        bounds(tag.type_params);
    }

    for (const Decl &decl : module.ast.all<Decl>()) {
        bounds(decl.type_params);
    }

    // An impl's head by its spelling too: collection resolves it to an instance or to the struct behind a typedef, not
    // to the symbol its import binds, and no local can hide it.
    for (const ImplDecl &impl : module.ast.all<ImplDecl>()) {
        uses.name(impl.target);
        uses.name(impl.trait);
        bounds(impl.type_params);

        if (!impl.target.segments.empty()) {
            uses.word(impl.target.segments.back().name);
        }
    }

    for (const Expr &expr : module.ast.all<Expr>()) {
        if (expr.kind == ExprKind::Name) {
            uses.name(expr.name);
        }

        if (expr.method != nullptr && expr.method->impl != nullptr) {
            uses.impl(*expr.method->impl->module);
        }

        bool typed = expr.receiver_type != nullptr && expr.receiver_type->kind != SemKind::Param;

        const ImplInfo *found = expr.bound_trait != nullptr && typed
                                    ? find_type_trait_impl(impls, expr.receiver_type, *expr.bound_trait)
                                    : nullptr;

        if (found != nullptr) {
            uses.impl(*found->module);
        }
    }
}

} // namespace

std::vector<UnusedImport> find_unused_imports(Program &program) {
    std::vector<UnusedImport> result;
    std::unordered_set<const Module *> free_impls = free_impl_modules(program.impls);

    for (const auto &module : program.modules) {
        if (module->in_source_root) {
            ImportUses uses(*module, free_impls, program.c_names);
            walk(uses, *module, program.impls);
            uses.unused(result);
        }
    }

    return result;
}

std::string unused_import_message(const UnusedImport &unused) {
    if (unused.entry.empty()) {
        return "'" + unused.import->binding + "' is imported but never used";
    }

    if (unused.entry == "*") {
        return "no name that '*' brings from '" + unused.import->binding + "' is used";
    }

    return "'" + unused.entry + "' is listed but never used";
}

} // namespace cove
