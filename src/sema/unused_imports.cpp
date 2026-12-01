// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/unused_imports.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "lex/lexer.h"
#include "sema/c_headers.h"
#include "sema/impls.h"
#include "sema/lookup.h"

// What marks an import used: a module the program relies on without a name among those it brings in, its binding or a
// name it brings before a `::` or as an impl's head, a list entry or a name its `*` brings, a visible C name or tag its
// module exposes, a C name or tag of the file's C that is not visible whose header line its module reaches, either of
// them also as a C tag the type of a function-like macro's call holds, an impl's function in its module or one it
// re-exports, and a word of a preprocessor line or of an attribute's arguments by its spelling (docs/build.md,
// warn_unused_imports).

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
     * @param linked - linked_c_names' result.
     */
    ImportUses(const Module &module, const std::unordered_set<const Module *> &free_impls,
               const std::unordered_map<std::string, const Module *> &linked)
        : _module(module), _linked(linked) {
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
     * spelling, the import or entry that bound it, an impl's module; a C name, an impl's C head too, as c_name_use
     * says, but an `[[export]]` name, which marks the imports whose module's header declares it.
     * `m::cname` needs no word for `m`: the C name marks m's import, whose module exposes it.
     */
    void name(const NamePath &path) {
        if (path.segments.empty()) {
            return;
        }

        const std::string &last = path.segments.back().name;
        auto imported = _module.scope.imported.find(last);
        bool bare = !path.is_qualified(); // also true for `m::cname`, whose `m` bind_c_name dropped

        for (size_t i = 0; i + 1 < path.segments.size(); i++) {
            word(path.segments[i].name);
        }

        if (path.sym != nullptr && path.sym->impl != nullptr) {
            impl(*path.sym->impl->module);
        }

        // A C declaration of a Cove function's or variable's C name, as an `[[export]]` name: the definition links in
        // through each import that brings in its module.
        if (auto defined = _linked.find(last); bare && path.c_decl != nullptr && defined != _linked.end()) {
            auto defines = [&](const Module &module) { return &module == defined->second; };

            for (Use &use : _uses) {
                use.whole = use.whole || reaches(*use.import->target, defines);
            }
        }

        if (bare && imported != _module.scope.imported.end() && imported->second == path.sym) {
            word(last);
        } else if (bare && (path.sym == nullptr || path.c_decl != nullptr) && path.local == LocalRef{} &&
                   !export_name(last)) {
            c_name_use(last);
        }
    }

    /**
     * Mark what the C name or tag `key`, `struct tm`, uses: a visible one each import whose module exposes it (word);
     * one the module's C file declares but does not make visible, `__` names included, each import whose module
     * reaches the module whose header line brought it, as removing all of them would drop it from the module's C; one
     * the C file does not declare, as `__func__` or a member in `offsetof`, none (spec 2.4).
     */
    void c_name_use(const std::string &key) {
        if (_module.c_visible.has(key)) {
            word(key);

            return;
        }

        const CHeaderLine *line = find_in_c_file(_module, key).line;

        for (Use &use : _uses) {
            auto owns = [&](const Module &module) { return line != nullptr && &module == line->module; };
            use.whole = use.whole || reaches(*use.import->target, owns);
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

    /** Each identifier of the C text `text` as a word. */
    void text_words(std::string_view text) {
        auto word_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };

        for (size_t i = 0; i < text.size(); i++) {
            size_t start = i;

            while (i < text.size() && word_char(text[i])) {
                i++;
            }

            if (i > start && std::isdigit(static_cast<unsigned char>(text[start])) == 0) {
                word(std::string(text.substr(start, i - start)));
            }
        }
    }

    /**
     * Each identifier of each preprocessor line as a word, of each line the build skips (Module::skipped_tokens),
     * which another build may compile, and of each macro argument kept as written (ExprKind::MacroTokens) or that a
     * macro type takes, which nothing resolves (spec 2.4).
     */
    void directive_words() {
        for (const Token &token : _module.skipped_tokens) {
            if (token.kind == TokenKind::Identifier) {
                word(std::string(token.text));
            }
        }

        for (const std::vector<Token> *tokens : {&_module.tokens, &_module.skipped_tokens}) {
            for (const Token &token : *tokens) {
                if (token.kind == TokenKind::Directive) {
                    text_words(token.text);
                }
            }
        }

        for (const Expr &expr : _module.ast.all<Expr>()) {
            if (expr.kind == ExprKind::MacroTokens) {
                text_words(expr.macro_arg_text);
            }
        }

        // A macro type's arguments are C tokens, which nothing resolves either.
        for (const Type &type : _module.ast.all<Type>()) {
            if (type.kind == TypeKind::Macro) {
                text_words(type.macro_text.substr(type.macro_text.find('(')));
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

    /** The module that defines each C name a Cove function or variable links by (linked_c_names). */
    const std::unordered_map<std::string, const Module *> &_linked;

    /** One per judged import, in the order of the imports. */
    std::vector<Use> _uses;
};

/**
 * Mark the C tags of `type`, also through pointers, arrays and functions: the type of a macro call, whose expansion
 * the module's C holds, so it may name a tag only another import's header declares (spec 2.4).
 */
void macro_tags(ImportUses &uses, const SemType *type) {
    if (type->kind == SemKind::Tag && type->tag->def == nullptr) {
        uses.c_name_use(type->tag->name);
    }

    for (const SemType *part : type->kind == SemKind::Tag ? std::vector<const SemType *>{} : type_parts(type)) {
        macro_tags(uses, part);
    }
}

/** Mark the uses of the names, impl functions, struct operators and macro calls' tags of `module`'s arenas. */
void walk(ImportUses &uses, const Module &module, const ImplTable &impls) {
    auto bounds = [&uses](const std::vector<TypeParam> &params) {
        for (const TypeParam &param : params) {
            for (const NamePath &bound : param.bounds) {
                uses.name(bound);
            }
        }
    };

    for (const Type &type : module.ast.all<Type>()) {
        if (type.kind == TypeKind::Named || type.kind == TypeKind::Macro) {
            uses.name(type.name);
        }

        if (type.kind == TypeKind::Macro) {
            macro_tags(uses, type.macro_type);
        }
    }

    for (const Stmt &stmt : module.ast.all<Stmt>()) {
        if (stmt.macro_answer == nullptr) {
            continue;
        }

        for (const MacroAnswer::Declared &declared : stmt.macro_answer->declares) {
            macro_tags(uses, declared.type);
        }
    }

    for (const TagDecl &tag : module.ast.all<TagDecl>()) {
        bool c = tag.has_name() && !tag.name.is_qualified() && tag.name.sym == nullptr && tag.name.local == LocalRef{};

        if (c) {
            uses.c_name_use(c_tag_key(tag.kind, tag.name.segments[0].name));  // C keeps tags apart from names
        } else {
            uses.name(tag.name);
        }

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

        if (impl.target_is_tag && impl.target.sym != nullptr && impl.target.sym->is_c_struct()) {
            uses.c_name_use(c_tag_key(TagKind::Struct, impl.target.segments[0].name));
        }

        if (!impl.target.segments.empty()) {
            uses.word(impl.target.segments.back().name);
        }
    }

    // A member name in a macro's argument is a field's, which no import brings (spec 2.4).
    std::unordered_set<const Expr *> members;

    for (const Expr &call : module.ast.all<Expr>()) {
        for (const Expr *arg : call.kind == ExprKind::Call ? call.args : std::vector<Expr *>{}) {
            members.insert(arg->macro_role.kind == MacroRole::Member ? designator_head(arg) : nullptr);
        }
    }

    for (const Expr &expr : module.ast.all<Expr>()) {
        if (expr.kind == ExprKind::Name && !members.contains(&expr)) {
            uses.name(expr.name);
        }

        const CName *macro = expr.kind == ExprKind::Call && expr.lhs->kind == ExprKind::Name ? expr.lhs->name.c_decl
                                                                                               : nullptr;

        if (macro != nullptr && macro->function_like && expr.sem != nullptr) {
            macro_tags(uses, expr.sem);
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

/**
 * The module that defines each C name another translation unit can link to: of each function and variable that is
 * neither `static` nor generic, whose copies are each module's own (spec 8.5), and of each impl function that is not
 * generic, an impl's `static` meaning no `self` (spec 3.6).
 */
std::unordered_map<std::string, const Module *> linked_c_names(const Program &program) {
    std::unordered_map<std::string, const Module *> linked;
    auto generic = [](const Symbol &sym) { return sym.type_params() != nullptr || sym.impl_type_params() != nullptr; };

    for (const auto &module : program.modules) {
        for (const auto &[name, sym] : module->scope.symbols) {
            bool defined = sym->kind == SymbolKind::Function || sym->kind == SymbolKind::Variable;

            if (defined && !sym->is_static && !generic(*sym)) {
                linked.emplace(sym->c_name, module.get());
            }
        }

        for (const auto &sym : module->scope.impl_functions) {
            if (!generic(*sym)) {
                linked.emplace(sym->c_name, module.get());
            }
        }
    }

    return linked;
}

} // namespace

std::vector<UnusedImport> find_unused_imports(Program &program) {
    std::vector<UnusedImport> result;
    std::unordered_set<const Module *> free_impls = free_impl_modules(program.impls);
    std::unordered_map<std::string, const Module *> linked = linked_c_names(program);

    for (const auto &module : program.modules) {
        if (module->in_source_root) {
            ImportUses uses(*module, free_impls, linked);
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
