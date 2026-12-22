// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/unused_imports.h"

#include <algorithm>
#include <cctype>
#include <ranges>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "lex/lexer.h"
#include "sema/c_headers.h"
#include "sema/impls.h"
#include "sema/lookup.h"

// What marks an import used, by what resolution and checking recorded, never by spelling (docs/build/projects.md,
// warn_unused_imports): the import a module segment is the binding of; the list entry or `*` that bound a name or a
// qualifier to the symbol it was resolved to; a visible C name or tag by the imports whose module exposes it, one that
// is not visible by those reaching the module whose header line brought it, also as what a macro's expansion
// references and the macros it reaches; an impl's function, a name bound by its C symbol and a free trait impl a bound
// anywhere in the program found by the module that holds them; what the file's own headers rely on; the C
// names of attribute arguments and of `#pragma` lines; and the words of the lines the build skips.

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

/**
 * The modules of the free trait impls the bounds of the program found: each outside its trait's module, on a type that
 * module does not declare, such as a built-in, pointer or C struct type, which no name loads, so only the imports that
 * keep its module in the program keep it (spec 3.7, 3.8, 8.7). An impl in the trait's or the type's module is loaded
 * wherever that trait or type is named, which marks it.
 */
std::unordered_set<const Module *> needed_impls(const Program &program) {
    std::unordered_set<const Module *> needed;

    for (const auto &impls : program.bound_impls | std::views::values) {
        for (const ImplInfo *impl : impls) {
            if (impl->trait->module != impl->module && (impl->type == nullptr || impl->type->module != impl->module)) {
                needed.insert(impl->module);
            }
        }
    }

    return needed;
}

/** The uses of one module's imports, marked by what its file's names were resolved to. */
class ImportUses {
public:
    /**
     * Keep a use for each judged import: a module import whose module loaded; mark those the file's export lines name
     * and those the module relies on without a name, then the C names of the file's preprocessor lines and attributes.
     *
     * @param linked - linked_c_names' result.
     */
    ImportUses(const Program &program, const Module &module,
               const std::unordered_map<std::string, const Module *> &linked)
        : _program(program), _module(module), _linked(linked) {
        for (const Import &import : module.imports.imports) {
            if (import.kind == ImportKind::Module && import.target != nullptr) {
                _uses.push_back({&import, false, false, std::vector<bool>(import.names.size())});
            }
        }

        export_lines();
        relied_on();
        directive_words();
        attribute_words();
    }

    /**
     * Mark what a word of a line the build skips may use, by its spelling, as nothing resolves it: the entry it binds,
     * the import it is the binding of, an import whose module declares or exposes it, and that import's `*`.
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

    /** Mark the import whose binding the module name `name` is (spec 2.5). */
    void module(const std::string &name) {
        for (Use &use : _uses) {
            use.whole = use.whole || (!name.empty() && use.import->binding == name);
        }
    }

    /** Mark the import binding `name` when it binds `sym`: its entry, or the `*` of each of its imports. */
    void symbol(const std::string &name, const Symbol &sym) {
        auto bound = _module.scope.imported.find(name);

        if (bound == _module.scope.imported.end() || bound->second.sym != &sym) {
            return;  // the module's own declaration, or a name no import binds
        }

        for (Use &use : _uses) {
            if (std::ranges::count(bound->second.imports, use.import) == 0) {
                continue;
            }

            use.whole = true;

            if (bound->second.entry != nullptr) {
                use.entries[static_cast<size_t>(bound->second.entry - use.import->names.data())] = true;
            } else {
                use.wildcard = true;
            }
        }
    }

    /** Mark every import whose module is `module` or re-exports it, as impl_in_scope decides (spec 3.5). */
    void brings(const Module &module) {
        for (Use &use : _uses) {
            const Module &target = *use.import->target;

            if (&target == &module || std::ranges::count(target.reexports, &module) > 0) {
                use.whole = true;
            }
        }
    }

    /**
     * Mark the imports that put `owner`'s types header in the module's C, where a C tag binds a Cove type of it by its
     * C name (printed_c_tag): each reaching `owner`, unless it is the module itself.
     */
    void defines_c_tag(const Module &owner) {
        if (&owner != &_module) {
            reaching(owner);
        }
    }

    /** Mark every import whose module is `module` or imports it at any depth: removing all of them drops it. */
    void reaching(const Module &module) {
        for (Use &use : _uses) {
            use.whole = use.whole || reaches(*use.import->target, [&](const Module &each) { return &each == &module; });
        }
    }

    /**
     * Mark each import reaching the module of a free trait impl a bound of the program found (needed_impls), whichever
     * module's bound found it: removing all of them drops the impl, and one made redundant by another is counted used,
     * as two imports giving the same names are.
     */
    void free_impls(const std::unordered_set<const Module *> &needed) {
        for (Use &use : _uses) {
            auto holds = [&](const Module &each) { return needed.contains(&each); };
            use.whole = use.whole || reaches(*use.import->target, holds);
        }
    }

    /**
     * Mark what a name as resolved uses: each segment before the last by its record (NamePath::qualifiers), a module,
     * the binding of a symbol, a C typedef; then the last by what it was bound to. A module segment covers only the
     * segment after it, the rest of its reference: in `m::T::Tr::f`, `Tr` is looked up in the file (spec 3.4).
     */
    void name(const NamePath &path) {
        if (path.segments.empty()) {
            return;
        }

        bool after_module = !path.c_module.name.empty();  // `m::cname`, whose `m` bind_c_name dropped
        module(path.c_module.name);

        for (size_t i = 0; i + 1 < path.segments.size(); i++) {
            const std::string &segment = path.segments[i].name;
            const Qualifier qualifier = i < path.qualifiers.size() ? path.qualifiers[i] : Qualifier{};
            bool through_module = after_module;
            after_module = qualifier.sym == nullptr && qualifier.c_typedef == nullptr &&
                           _module.scope.module_bindings.contains(segment);

            if (after_module) {
                module(segment);
            } else if (qualifier.sym != nullptr && !through_module) {
                symbol(segment, *qualifier.sym);
            } else if (qualifier.c_typedef != nullptr && !through_module) {
                c_name_use(segment);
            }
        }

        last(path, after_module || path.is_qualified());
    }

    /**
     * Mark what the C name or tag `key`, `struct tm`, uses: a visible one each import whose module exposes it
     * (exposed); one the module's C file declares but does not make visible, `__` names included, each import whose
     * module reaches the module whose header line brought it, as removing all of them would drop it from the module's
     * C; one the C file does not declare, as `__func__` or a member in `offsetof`, none (spec 2.4).
     */
    void c_name_use(const std::string &key) {
        if (_module.c_visible.has(key)) {
            exposed(key);

            return;
        }

        const CHeaderLine *line = find_in_c_file(_module, key).line;

        if (line != nullptr && line->module != &_module) {
            reaching(*line->module);
        }
    }

    /**
     * Mark what the expansion of `macro` references: what `answer`, its question, read, or for none the macro's own
     * references (CName::references), then each macro it reaches through CName::uses in the `.c` (macro_at), whose
     * expansion libclang does not report.
     */
    void expansion(const MacroAnswer *answer, const CName *macro) {
        if (macro == nullptr) {
            return;
        }

        for (const std::string &key : answer != nullptr ? answer->references : macro->references) {
            c_name_use(key);
        }

        std::vector<const CName *> pending{macro};
        std::unordered_set<std::string> seen;

        while (!pending.empty()) {
            const CName *reached = pending.back();
            pending.pop_back();

            for (const std::string &name : reached->uses) {
                const CName *found = seen.insert(name).second ? macro_at(_program, _module, name) : nullptr;

                if (found != nullptr) {
                    c_name_use(name);
                    pending.push_back(found);
                }
            }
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
     * Mark what a name's last segment uses: an impl function, or a name bound by its C symbol, by the module that holds
     * it, a Cove type by each import reaching its module (defines_c_tag); a symbol, unqualified, by its binding; a C
     * declaration of a name a Cove function or variable links by, by the module that defines it; a C name by
     * c_name_use.
     *
     * @param qualified - a module segment comes before it, which marked its import.
     */
    void last(const NamePath &path, bool qualified) {
        const std::string &name = path.segments.back().name;
        const Symbol *sym = path.sym;

        bool type = sym != nullptr && (sym->kind == SymbolKind::Tag || sym->kind == SymbolKind::Typedef);

        if (path.by_c_name && type) {
            defines_c_tag(*sym->module);
        } else if (sym != nullptr && (sym->impl != nullptr || path.by_c_name)) {
            brings(sym->impl != nullptr ? *sym->impl->module : *sym->module);
        } else if (sym != nullptr && !qualified) {
            symbol(name, *sym);
        }

        // A C declaration of a Cove function's or variable's C name: the definition links in through each import that
        // brings in its module.
        if (auto defined = _linked.find(name); path.c_decl != nullptr && defined != _linked.end()) {
            reaching(*defined->second);
        }

        bool c_name = (sym == nullptr || path.c_decl != nullptr) && path.local == LocalRef{};

        if (c_name && path.c_module.name.empty() && !path.is_qualified()) {
            c_name_use(name);
        }
    }

    /** Mark the imports whose module exposes the visible C name or tag `key`, and the entries listing it (spec 2.2). */
    void exposed(const std::string &key) {
        for (Use &use : _uses) {
            const Import &import = *use.import;

            for (size_t j = 0; j < import.names.size(); j++) {
                use.entries[j] = use.entries[j] || import.names[j].name == key;
            }

            use.whole = use.whole || import.target->c_exported.has(key);
        }
    }

    /**
     * Mark what a word of C text the build keeps uses, by C's identity, its spelling: c_name_use, then each import
     * reaching the module that defines a Cove function or variable of that C name (linked_c_names).
     */
    void c_text(const std::string &word) {
        c_name_use(word);

        if (auto defined = _linked.find(word); defined != _linked.end()) {
            reaching(*defined->second);
        }
    }

    /**
     * Mark what each export line uses (spec 2.2): the import line it names, and for a bare entry the list entry that
     * binds it. An `m::n` entry uses the import of `m`, not a list entry of `n`.
     */
    void export_lines() {
        for (const Export &line : _module.imports.exports) {
            for (Use &use : _uses) {
                use.whole = use.whole || use.import == line.import;

                for (const ExportedName &entry : line.names) {
                    bool bare = entry.import == use.import && entry.qualifier.empty();
                    use.whole = use.whole || entry.import == use.import;

                    for (size_t j = 0; j < use.import->names.size() && bare; j++) {
                        use.entries[j] = use.entries[j] || use.import->names[j].binding == entry.name;
                    }
                }
            }
        }
    }

    /**
     * Mark each import reaching a module whose header line one of the module's own header lines relies on
     * (Context::relies), as removing all of them drops a declaration or macro that line's header uses.
     */
    void relied_on() {
        const Context *context = _module.c_context;
        const std::vector<CHeaderLine> &lines = _module.c_file_lines;

        for (size_t l = 0; l < context->relies.size(); ++l) {
            for (uint32_t relied : lines[l].module == &_module ? context->relies[l] : std::vector<uint32_t>{}) {
                if (relied < lines.size() && lines[relied].module != &_module) {
                    reaching(*lines[relied].module);
                }
            }
        }
    }

    /**
     * Each identifier of the preprocessor line `text` after its directive's name, outside its string and character
     * literals, to `mark`.
     */
    template <typename Mark> static void text_words(std::string_view text, Mark mark) {
        auto word_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
        std::string_view directive = directive_of(text);

        for (size_t i = static_cast<size_t>(directive.data() - text.data()) + directive.size(); i < text.size(); i++) {
            size_t start = i;

            if (text[i] == '"' || text[i] == '\'') {
                char close = text[i];

                for (i++; i < text.size() && text[i] != close; i++) {
                    i += text[i] == '\\' ? 1 : 0;
                }

                continue;
            }

            while (i < text.size() && word_char(text[i])) {
                i++;
            }

            if (i > start && std::isdigit(static_cast<unsigned char>(text[start])) == 0) {
                mark(std::string(text.substr(start, i - start)));
            }
        }
    }

    /** The name of the directive of the preprocessor line `text`, `pragma` in `#  pragma weak f`, within it. */
    static std::string_view directive_of(std::string_view text) {
        size_t start = std::min(text.find_first_not_of("# \t"), text.size());
        size_t end = start;

        while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) != 0 || text[end] == '_')) {
            end++;
        }

        return text.substr(start, end - start);
    }

    /**
     * The words of each line the build skips, and of each decided conditional (Module::skipped_tokens), which another
     * build may compile and nothing resolves; the C names of each kept `#pragma` line, whose tokens C23 macro-replaces
     * (6.10.8). A kept `#error` or `#warning` marks nothing.
     */
    void directive_words() {
        for (const Token &token : _module.skipped_tokens) {
            if (token.kind == TokenKind::Identifier) {
                word(std::string(token.text));
            } else if (token.kind == TokenKind::Directive) {
                text_words(token.text, [this](const std::string &name) { word(name); });
            }
        }

        for (const Token &token : _module.tokens) {
            if (token.kind == TokenKind::Directive && directive_of(token.text) == "pragma") {
                text_words(token.text, [this](const std::string &each) { c_text(each); });
            }
        }
    }

    /**
     * The C names in the arguments of each attribute, between `[[` and `]]`: they are C text that nothing resolves.
     * The attribute's own name, such as `test`, names nothing an import declares.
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
                c_text(std::string(tokens[i].text));
            }
        }
    }

    const Program &_program;
    const Module &_module;

    /** The module that defines each C name a Cove function or variable links by (linked_c_names). */
    const std::unordered_map<std::string, const Module *> &_linked;

    /** One per judged import, in the order of the imports. */
    std::vector<Use> _uses;
};

/**
 * Mark an impl's head by what it names as written (ImplDecl::head): a module segment, the binding of its symbol, the
 * Cove type `impl struct X` names by its C name (spec 2.4), a C typedef, or the C tag of `impl struct X` (spec 3.7).
 */
void impl_head(ImportUses &uses, const ImplDecl &impl) {
    const NamePath &target = impl.target;

    if (target.segments.empty()) {
        return;
    }

    const std::string &name = target.segments.back().name;
    uses.module(target.c_module.name);

    if (target.is_qualified()) {
        uses.module(target.segments[0].name);
    } else if (impl.head != nullptr && target.by_c_name) {
        uses.defines_c_tag(*impl.head->module);
    } else if (impl.head != nullptr) {
        uses.symbol(name, *impl.head);
    } else if (target.c_decl != nullptr && target.c_module.name.empty()) {
        uses.c_name_use(name);
    }

    if (impl.target_is_tag && target.sym != nullptr && target.sym->is_c_struct()) {
        uses.c_name_use(c_tag_key(TagKind::Struct, name));
    }
}

/** Mark the uses of the names, impl functions, struct operators and macro expansions of `module`'s arenas. */
void walk(ImportUses &uses, const Program &program, const Module &module) {
    auto bounds = [&uses](const std::vector<TypeParam> &params) {
        for (const TypeParam &param : params) {
            for (const NamePath &bound : param.bounds) {
                uses.name(bound);
            }
        }
    };
    auto object_like = [](const NamePath &path) {
        const CName *c = path.c_decl;

        return c != nullptr && c->kind == CKind::Macro && !c->function_like ? c : nullptr;
    };

    for (const Type &type : module.ast.all<Type>()) {
        if (type.kind == TypeKind::Named || type.kind == TypeKind::Macro) {
            uses.name(type.name);
        }

        if (type.kind == TypeKind::Macro) {
            uses.expansion(type.macro_answer, type.name.c_decl);
        } else if (type.kind == TypeKind::Named) {
            uses.expansion(nullptr, object_like(type.name));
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

    for (const ImplDecl &impl : module.ast.all<ImplDecl>()) {
        impl_head(uses, impl);
        uses.name(impl.trait);
        bounds(impl.type_params);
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
            uses.expansion(nullptr, object_like(expr.name));
        }

        const CName *macro = expr.kind == ExprKind::Call && expr.lhs->kind == ExprKind::Name ? expr.lhs->name.c_decl
                                                                                               : nullptr;

        if (macro != nullptr && macro->function_like) {
            uses.expansion(expr.macro_answer, macro);
        }

        if (expr.method != nullptr && expr.method->impl != nullptr) {
            uses.brings(*expr.method->impl->module);
        }

        // A sub-slice of an array with constant bounds calls nothing but needs std::slice's impls (spec 7.14).
        if (expr.op == ":" && expr.converted_from != nullptr) {
            uses.brings(*expr.sem->tag->sym->module);
        }

        bool typed = expr.receiver_type != nullptr && expr.receiver_type->kind != SemKind::Param;

        // An operator on a struct calls its trait's function; a bound's method call has a type parameter receiver.
        const OperatorTrait *row = typed && expr.bound_trait != nullptr ? find_operator(expr.op) : nullptr;
        const Symbol *found = row != nullptr ? trait_function(program.impls, expr.receiver_type, *expr.bound_trait,
                                                              std::string(row->method))
                                             : nullptr;

        if (found != nullptr) {
            uses.brings(*found->impl->module);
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
    std::unordered_map<std::string, const Module *> linked = linked_c_names(program);
    std::unordered_set<const Module *> needed = needed_impls(program);
    const std::unordered_set<const Module *> no_owners;

    for (const auto &module : program.modules) {
        if (module->in_source_root) {
            ImportUses uses(program, *module, linked);
            walk(uses, program, *module);
            uses.free_impls(needed);
            auto owners = program.c_tag_owners.find(module.get());

            for (const Module *owner : owners != program.c_tag_owners.end() ? owners->second : no_owners) {
                uses.defines_c_tag(*owner);
            }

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
