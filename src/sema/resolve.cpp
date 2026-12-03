// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/resolve.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <optional>
#include <ranges>
#include <span>
#include <unordered_map>
#include <unordered_set>

#include "parse/parser.h"
#include "sema/lookup.h"
#include "sema/names.h"
#include "sema/tests.h"
#include "support/diag.h"

namespace cove {

namespace {

/** True if a block-scope name denotes a type: a tag or a typedef. */
bool is_local_type(const LocalRef &ref) {
    return ref.tag != nullptr || ref.type_param != nullptr ||
           (ref.decl != nullptr && (ref.decl->group->storage & STORAGE_TYPEDEF) != 0);
}

/**
 * The arguments of a macro call as written, `text` between its parentheses, split at each `,` outside parentheses and
 * literals, as the C preprocessor splits them (C23 6.10.5); one empty argument for empty text.
 */
std::vector<std::string> split_arguments(std::string_view text) {
    std::vector<std::string> pieces{""};
    int depth = 0;
    char quote = 0;  // the quote of the literal being read, or 0

    for (size_t i = 0; i < text.size(); i++) {
        char c = text[i];

        if (quote == 0 && depth == 0 && c == ',') {
            pieces.emplace_back();
            continue;
        }

        pieces.back() += c;

        if (quote != 0 && c == '\\' && i + 1 < text.size()) {
            pieces.back() += text[++i];  // an escaped character stays in the literal
        } else if (quote != 0) {
            quote = c == quote ? 0 : quote;
        } else {
            quote = c == '"' || c == '\'' ? c : 0;
            depth += static_cast<int>(c == '(') - static_cast<int>(c == ')');
        }
    }

    return pieces;
}

/**
 * Hoist `group`, a file-scope preprocessor line, to the top of the module's `.c`, and report a `#define` or `#undef` of
 * a name an earlier hoisted `#define` defines: there a macro of the file has one meaning (spec 2.4).
 *
 * @param defined - the names the module's hoisted `#define`s define so far.
 */
void hoist(Module &module, const DeclGroup *group, std::unordered_set<std::string> &defined) {
    module.hoisted.push_back(group);
    std::string word = directive_name(group->directive);

    if (word != "define" && word != "undef") {
        return;
    }

    std::string name = macro_name(group->directive);

    // An `#undef` of a header's macro, or of no macro, changes no meaning a hoisted `#define` of the file gave.
    if (defined.contains(name)) {
        report_redefined_macro(*group, name, word == "undef");
    }

    if (word == "define") {
        defined.insert(name);
    }
}

/**
 * Fill `module.hoisted` with the preprocessor lines find_hoisted_lines marks, in source order, which the `.c` prints at
 * the top (spec 2.4), and report one that gives a macro of the file a second meaning.
 */
void find_hoisted_directives(Module &module) {
    std::unordered_set<std::string> defined;

    for (const DeclGroup *group : module.ast.items) {
        auto at = std::ranges::find(module.directive_lines, group->loc.line, &std::pair<uint32_t, uint32_t>::first);
        auto directive = static_cast<uint32_t>(at - module.directive_lines.begin());

        if (group->kind == GroupKind::Directive && module.is_hoisted(directive)) {
            hoist(module, group, defined);
        }
    }
}

} // namespace

void find_hoisted_lines(Module &module) {
    std::vector<DirectivePlace> places = directive_places(module.tokens);
    auto stays = [](const std::string &word) { return word == "pragma" || word == "line"; };
    auto moves = [](const std::string &word) {
        return word == "define" || word == "undef" || word == "include" || word == "error" || word == "warning";
    };
    size_t index = 0;

    for (const Token &token : module.tokens) {
        bool file_scope = token.kind == TokenKind::Directive && places[index++] == DirectivePlace::FileScope;

        if (module.kept_in_place == nullptr && token.kind == TokenKind::Directive && !file_scope &&
            !stays(directive_name(token.text))) {
            module.kept_in_place = &token;
        }
    }

    std::unordered_set<std::string> hoisted_defines;
    index = 0;

    for (const Token &token : module.tokens) {
        bool directive = token.kind == TokenKind::Directive;
        bool file_scope = directive && places[index] == DirectivePlace::FileScope;
        bool before = module.kept_in_place == nullptr || token.loc.offset < module.kept_in_place->loc.offset;
        std::string word = directive ? directive_name(token.text) : "";
        bool hoisted = file_scope && before && moves(word);
        index += directive ? 1 : 0;

        if (directive) {
            module.directive_hoisted.push_back(hoisted);
            module.directive_reported.push_back(hoisted && word == "undef" && hoisted_defines.contains(macro_name(token.text)));
        }

        if (hoisted && word == "define") {
            hoisted_defines.insert(macro_name(token.text));
        }
    }
}

namespace {

/** Resolves the names of one module. */
class Resolver {
public:
    Resolver(Module &module, Program &program, bool warn_c_names)
        : _module(module), _program(program), _scope(module.scope), _impls(program.impls), _types(program.types),
          _warn_c_names(warn_c_names) {}

    void run() {
        for (DeclGroup *group : _module.ast.items) {
            if (group->kind == GroupKind::Impl) {
                resolve_impl(*group->impl);

                continue;
            }

            if (group->kind == GroupKind::Trait) {
                resolve_trait(*group->trait);

                continue;
            }

            resolve_definitions(group);
        }
    }

private:
    // ---- declarations

    /**
     * Resolve one declaration group's specifiers, declarators and initializers.
     *
     * @param declares_locals - declare the declared names in the current block scope (block-level groups).
     */
    void resolve_group(DeclGroup *group, bool declares_locals) {
        if (group->kind == GroupKind::StaticAssert) {
            Printed outer = std::exchange(_printed, Printed::InPlace);
            resolve_expr(group->assert_cond);
            resolve_expr(group->assert_message);
            _printed = outer;

            return;
        }

        if (group->kind == GroupKind::Directive) {
            return;
        }

        resolve_base(group->base);
        resolve_type(group->align_type);
        resolve_expr(group->align_expr);

        for (Decl *decl : group->decls) {
            resolve_derived(decl->type);
            resolve_expr(decl->bit_width);

            if (declares_locals) {
                reject_capture(decl->name);
                declare_local(decl->name, LocalRef{.decl = decl});
            }

            Printed outer = std::exchange(_printed, Printed::InPlace);
            resolve_initializer(decl->init);
            _printed = outer;
        }
    }

    /** Where the generated C prints the types of `group`, a file-scope, impl or trait group (spec 2.4). */
    Printed printed_place(const DeclGroup &group) const {
        bool type_definition = (group.storage & STORAGE_TYPEDEF) != 0 ||
                               (group.decls.empty() && group.defined_tag() != nullptr);

        if (type_definition) {
            return Printed::TypesHeader;
        }

        if (_self_sym != nullptr) {
            return _self_sym->kind == SymbolKind::Trait ? Printed::Nowhere : Printed::ImplSignature;
        }

        return (group.storage & STORAGE_STATIC) != 0 ? Printed::Ahead : Printed::ModuleHeader;
    }

    /** Resolve a file-scope or impl group, then the body of each function it defines. */
    void resolve_definitions(DeclGroup *group) {
        // A generic function's type parameters are in scope in its signature and body (spec 8.1).
        push_scope();

        for (Decl *decl : group->decls) {
            declare_type_params(decl->type_params);
        }

        _printed = printed_place(*group);
        resolve_group(group, false);

        for (Decl *decl : group->decls) {
            if (decl->body != nullptr) {
                resolve_function_body(decl);
            }
        }

        pop_scope();
    }

    /**
     * Resolve an impl block's signatures and bodies, with `Self` naming its struct (spec 3.1), and in a generic impl or
     * an impl on one instance the generic struct with the head's type arguments (spec 8.6).
     */
    void resolve_impl(ImplDecl &impl) {
        push_scope();
        declare_type_params(impl.type_params);
        _printed = Printed::ImplSignature;

        for (Type *arg : impl.target.type_args) {
            resolve_type(arg);
        }

        resolve_type(impl.type);  // a type-name head (spec 3.8), which the checker lowers to check its bounds (8.7)

        // A C struct or type the head names, also as `m::ctype`, is placed as any C name or tag is (spec 2.4, 2.5, 3.7,
        // 3.8), which records it for the index and unused imports.
        size_t segments = impl.target.segments.size();
        bool c_head = impl.head == nullptr &&
                      (segments == 1 || (segments == 2 && c_exports_naming(impl.target) != nullptr));

        if (impl.target_is_tag && impl.target.sym->is_c_struct()) {
            check_c_tag(impl.target, TagKind::Struct);
        } else if (c_head) {
            bind_c_name(impl.target, true);
            check_bound(impl.target, true);
        }

        // Collection made the symbol of an instance; `Self` names its generic with the head's arguments.
        bool instance = impl.target.sym->type != nullptr && impl.target.sym->type->kind == SemKind::Tag;
        _self_sym = instance ? struct_behind(*impl.head) : impl.target.sym;
        _self_type_args = impl.target.type_args.empty() ? nullptr : &impl.target.type_args;
        _self_impl = &impl;

        for (DeclGroup *item : impl.items) {
            resolve_definitions(item);
        }

        _self_sym = nullptr;
        _self_type_args = nullptr;
        _self_impl = nullptr;
        pop_scope();
    }

    /** Resolve a trait's declarations, with `Self` naming the trait (spec 3.3) and their own type parameters (8.7). */
    void resolve_trait(TraitDecl &trait) {
        _self_sym = trait.sym;

        for (DeclGroup *item : trait.items) {
            resolve_definitions(item);
        }

        _self_sym = nullptr;
    }

    /** Resolve a function's body, its parameters declared in the scope of its outermost block (C23 6.2.1). */
    void resolve_function_body(Decl *function) {
        _in_function = true;
        _function = function;
        _printed = Printed::InPlace;
        push_scope();

        for (Param &param : function->type->params) {
            declare_local(param.name, LocalRef{.param = &param});
        }

        declare_local(function->type->va_param.name, LocalRef{.param = &function->type->va_param});
        resolve_stmt(function->body);
        pop_scope();
        _in_function = false;
        _function = nullptr;
    }

    // ---- types

    /** Resolve a complete type: its derived layers and its base. */
    void resolve_type(Type *type) {
        if (type == nullptr) {
            return;
        }

        resolve_derived(type);

        resolve_base(innermost(type));
    }

    /** Resolve only the layers a declarator added (pointers, arrays, functions), stopping at the shared base. */
    void resolve_derived(Type *type) {
        while (type != nullptr && is_derived(type->kind)) {
            if (type->kind == TypeKind::Array) {
                resolve_expr(type->array_size);
            } else if (type->kind == TypeKind::Function) {
                resolve_params(type);
            }

            type = type->base;
        }
    }

    /** Parameters are in scope for the parameters after them, as in `int n, int a[n]`. */
    void resolve_params(Type *function) {
        push_scope();

        for (Param &param : function->params) {
            resolve_type(param.type);

            declare_local(param.name, LocalRef{.param = &param});
        }

        pop_scope();
    }

    void resolve_base(Type *type) {
        switch (type->kind) {
        case TypeKind::Builtin:
            resolve_expr(type->bitint_width);
            break;
        case TypeKind::Named:
            resolve_type_name(type->name);
            resolve_type_args(type->name);
            break;
        case TypeKind::Tag:
            resolve_tag(type->tag);
            break;
        case TypeKind::Typeof:
            resolve_expr(type->typeof_expr);
            resolve_type(type->typeof_type);
            break;
        case TypeKind::Macro: {
            resolve_value_name(type->name);  // a C name; its arguments are C tokens (spec 2.4)
            std::string arguments = type->macro_text.substr(type->macro_text.find('('));
            note_written_text(arguments);
            note_pasted_names(type->name, split_arguments(arguments.substr(1, arguments.size() - 2)));
            break;
        }
        case TypeKind::AtomicSpecifier:
            resolve_type(type->base);
            break;
        case TypeKind::Results:
            for (Type *element : type->results) {
                resolve_type(element);
            }

            break;
        case TypeKind::Inferred:
        case TypeKind::Pointer:
        case TypeKind::Array:
        case TypeKind::Function:
            break;
        }
    }

    /** Resolve a type name used without a keyword: a typedef, or a struct tag used as a type name (spec 7.1). */
    void resolve_type_name(NamePath &path) {
        if (path.segments.back().name.empty()) {
            return;  // as in resolve_value_name
        }

        // `Self` is the impl's struct, or in a trait the trait itself, which has no C spelling (spec 3.1).
        // In a generic impl or an impl on one instance, `Self` takes the head's type arguments, and none written; in a
        // trait none either, which resolve_type_args, skipping a trait's names, would not report (spec 8.3).
        if (!path.is_qualified() && path.segments[0].name == "Self") {
            path.sym = _self_sym;
            path.self_impl = _self_impl;

            if (_self_type_args != nullptr || (path.sym != nullptr && path.sym->kind == SymbolKind::Trait)) {
                check_type_arg_count(path, "Self", nullptr, path.type_args.size());
                path.type_args = _self_type_args != nullptr ? *_self_type_args : std::vector<Type *>{};
            }

            return;
        }

        if (!path.is_qualified()) {
            note_deferred_use(path.segments[0].name);

            if (const LocalRef *local = find_local(path.segments[0].name)) {
                if (!is_local_type(*local)) {
                    error(path.loc(), "'" + path.spelling() + "' is not a type");
                }

                path.local = *local;

                return;
            }
        }

        Symbol *sym = lookup_file_scope(path);

        if (sym == nullptr) {
            bind_c_name(path, true);
            check_bound(path, true);

            return;
        }

        if (!sym->is_type()) {
            error(path.loc(), "'" + path.spelling() + "' is not a type");

            return;
        }

        path.sym = sym;
    }

    void resolve_tag(TagDecl *tag) {
        bool local_definition = _in_function && tag->has_body;

        if (tag->has_name() && local_definition) {
            const Ident &name = tag->name.segments[0];
            reject_capture(name);
            declare_local(name, LocalRef{.tag = tag});
            _locals.back().tags[name.name] = tag;
        } else if (tag->has_name()) {
            resolve_tag_reference(tag);
        }

        bool collected = tag->name.sym != nullptr && tag->name.sym->tag_def == tag;

        if (!tag->type_params.empty() && !collected) {
            error(tag->loc, "a generic struct must be defined at file scope (spec 8.2)");
        }

        resolve_type(tag->enum_base);
        push_scope();
        declare_type_params(tag->type_params);

        if (!tag->type_params.empty()) {
            reject_nested_definitions(*tag);
        }

        for (DeclGroup *member : tag->members) {
            resolve_group(member, false);

            // A file-scope type is printed in the types header, after the module's headers and before its own lines.
            for (const Decl *field : member->kind == GroupKind::Directive ? std::vector<Decl *>{} : member->decls) {
                check_written_name(field->name, false, true);
            }
        }

        pop_scope();

        for (Enumerator &enumerator : tag->enumerators) {
            resolve_expr(enumerator.value);

            if (_in_function) {
                reject_capture(enumerator.name);
                declare_local(enumerator.name, LocalRef{.enumerator = &enumerator});
            }
        }
    }

    /** Resolve `struct X`: a local tag, a module-level tag, or (unresolved) a tag from C. */
    void resolve_tag_reference(TagDecl *tag) {
        NamePath &path = tag->name;

        if (!path.is_qualified()) {
            note_deferred_use(path.segments[0].name);

            if (TagDecl *local = find_local_tag(path.segments[0].name)) {
                path.local = LocalRef{.tag = local};

                return;
            }
        }

        Symbol *sym = lookup_file_scope(path);

        if (sym == nullptr) {
            if (!path.is_qualified() && !_scope.ambiguous_imports.contains(path.segments[0].name)) {
                check_c_tag(path, tag->kind);
            }

            return;
        }

        if (sym->kind != SymbolKind::Tag || sym->tag_kind != tag->kind) {
            error(path.loc(), "'" + path.spelling() + "' is not a " + std::string(tag_keyword(tag->kind)));

            return;
        }

        path.sym = sym;

        if (sym->is_generic() && !tag->has_body) {
            report_missing_type_args(path);
        }
    }

    /**
     * Report each struct, union or enum the body of a generic struct defines, other than an anonymous struct or union
     * member, whose own members are checked the same way: an instance substitutes only the fields, and a definition
     * would be printed once per instance (spec 8.2).
     */
    static void reject_nested_definitions(const TagDecl &body) {
        for (const DeclGroup *member : body.members) {
            const TagDecl *defined = member->kind == GroupKind::Declarations ? member->defined_tag() : nullptr;
            bool anonymous_member = defined != nullptr && member->decls.empty() && !defined->has_name() &&
                                    defined->kind != TagKind::Enum;

            if (anonymous_member) {
                reject_nested_definitions(*defined);
            } else if (defined != nullptr) {
                error(defined->loc, "a generic struct cannot define a struct, union or enum in its body; declare it at "
                                    "file scope (spec 8.2)");
            }
        }
    }

    /**
     * Check the type arguments written after a name against the type parameters of what it names (spec 8.3), and for
     * an impl function those written after its struct against its impl's (spec 8.6).
     */
    void resolve_type_args(NamePath &path) {
        // `Self`'s arguments are the impl head's own nodes, which resolve_impl resolved in the impl's scope; those
        // written after `Self::f` are the function's own (spec 8.6).
        bool is_self = path.segments[0].name == "Self";

        for (size_t i = 0; i < path.type_args.size() && !(is_self && !path.is_qualified()); i++) {
            resolve_type(path.type_args[i]);
        }

        for (size_t i = 0; i < path.head_type_args.size() && !is_self; i++) {
            resolve_type(path.head_type_args[i]);
        }

        // An ambiguous `*` name no local hides has been reported by lookup_module_level (spec 2.5).
        if (path.sym == nullptr && !path.is_qualified() && path.local == LocalRef{} &&
            _scope.ambiguous_imports.contains(path.segments[0].name)) {
            return;
        }

        const std::vector<TypeParam> *params = path.sym != nullptr ? path.sym->type_params() : nullptr;

        // `Tr::m<A>` names the trait, not the function, whose type parameters the checker counts (spec 8.7).
        if (path.sym != nullptr && path.sym->kind == SymbolKind::Trait) {
            return;
        }

        if (params != nullptr && path.type_args.empty()) {
            report_missing_type_args(path);
        } else {
            check_type_arg_count(path, path.spelling(), params, path.type_args.size());
        }

        const Symbol *function = path.sym;
        const std::vector<TypeParam> *impl_params = function != nullptr ? function->impl_type_params() : nullptr;

        if (impl_params != nullptr && path.head_type_args.empty()) {
            const std::string &type = function->impl->type->name;
            error(path.loc(), "'" + function->name + "' is generic; write the type arguments of its struct, as in '" +
                                  type + "<" + example_args(*impl_params) + ">::" + function->name + "' (spec 8.6)");
        } else if (function != nullptr && function->impl != nullptr) {
            check_type_arg_count(path, function->impl->type->name, impl_params, path.head_type_args.size());
        }
    }

    /**
     * Report `given` type arguments written after `name` where `params` (null for something not generic) takes none or
     * another number of them (spec 8.3).
     */
    static void check_type_arg_count(const NamePath &path, const std::string &name,
                                     const std::vector<TypeParam> *params, size_t given) {
        if (params == nullptr && given != 0) {
            error(path.loc(), "'" + name + "' is not generic, so it takes no type arguments (spec 8.3)");
        } else if (params != nullptr && given != params->size()) {
            std::string expected =
                std::to_string(params->size()) + (params->size() == 1 ? " type argument" : " type arguments");
            error(path.loc(), "'" + name + "' takes " + expected + ", but " + std::to_string(given) +
                                  (given == 1 ? " was" : " were") + " given (spec 8.3)");
        }
    }

    /** `int, int`: an `int` per type parameter in `params`, the type arguments a message suggests. */
    static std::string example_args(const std::vector<TypeParam> &params) {
        std::string arguments = "int";

        for (size_t i = 1; i < params.size(); i++) {
            arguments += ", int";
        }

        return arguments;
    }

    static void report_missing_type_args(const NamePath &path) {
        error(path.loc(), "'" + path.spelling() + "' is generic; write its type arguments, as in '" + path.spelling() +
                              "<" + example_args(*path.sym->type_params()) + ">' (spec 8.3)");
    }

    // ---- name lookup

    /**
     * Look up a name at file scope: the module's own symbols, then selective imports, or `module::name` through a
     * module binding (spec 2.5). A bare name never refers to a module. Returns null for unknown unqualified names,
     * which bind_c_name and check_bound place, for `m::name` naming a C name m exports, and after errors.
     */
    Symbol *lookup_file_scope(const NamePath &path) {
        if (!path.is_qualified()) {
            return lookup_module_level(_module, path.segments);
        }

        const std::string &first = path.segments[0].name;

        if (_scope.module_bindings.count(first) == 0) {
            error(path.loc(), "unknown module '" + first + "' in '" + path.spelling() + "'; is it imported?");

            return nullptr;
        }

        if (path.segments.size() > 2) {
            report_not_module_level(path);

            return nullptr;
        }

        // A C name the module exports is bound by bind_c_name (spec 2.5).
        return c_exports_naming(path) != nullptr ? nullptr : lookup_module_level(_module, path.segments);
    }

    /** Report a qualified name with too many segments to be `module::name`. */
    static void report_not_module_level(const NamePath &path) {
        error(path.loc(), "'" + path.spelling() + "' is not a module-level name; qualified names have the form "
                          "'module::name' (spec 2.5)");
    }

    /**
     * After `m::name` failed, add a note if a struct or typedef called `m` in this file has the static function `name`,
     * or a trait called `m` has the method `name`: the module hides it before `::` (spec 2.5).
     */
    void note_hidden_by_module(const NamePath &path) const {
        const std::string &name = path.segments[1].name;
        Symbol *head = find_unqualified(_scope, path.segments[0].name);
        Symbol *type = head != nullptr ? struct_behind(*head) : nullptr;
        bool type_has = type != nullptr &&
                        lookup_impl_function(_impls, *type, name, _module, ImplFunctionKind::Static).any() != nullptr;
        const Decl *method =
            head != nullptr && head->kind == SymbolKind::Trait ? find_trait_function(*head->trait_def, name) : nullptr;

        if (type_has || (method != nullptr && method->has_self)) {
            const char *kind = type_has ? "type" : "trait";
            std::string hint = type_has ? "use 'Self::" + name + "' inside its impls, a typedef, or import" : "import";

            note(path.loc(), "'" + head->name + "' before '::' names the module, not the " + kind + " '" + head->name +
                                 "' (spec 2.5); " + hint + " the module with 'as'");
        }
    }

    /** For `m::name` naming no declaration of module m but a C name m exports (spec 2.5), those C names; else null. */
    const CDeclarations *c_exports_naming(const NamePath &path) const {
        auto binding = _scope.module_bindings.find(path.segments[0].name);

        if (path.segments.size() != 2 || binding == _scope.module_bindings.end()) {
            return nullptr;
        }

        const std::string &name = path.segments[1].name;
        const CDeclarations &c = binding->second->c_exported;

        return exported_declarations(*binding->second, name).empty() && c.has(name) ? &c : nullptr;
    }

    /**
     * Bind a name that file-scope lookup did not find to the C declaration or macro it names, if any (spec 2.4, 2.5);
     * `m::` is dropped, so the name prints as C spells it. A name the module sees as a macro, or that module m exports
     * as one, is the definition in effect where Cove prints it (macro_here); where none is, and for any other name, the
     * declaration of it that the module sees or m exports, one a macro hides included.
     *
     * @param as_type - look in the macros, then the typedefs; else in the macros, then the values.
     * @returns false for a qualified name that names no C declaration either; lookup has already reported it.
     */
    bool bind_c_name(NamePath &path, bool as_type) {
        const CDeclarations *c = path.is_qualified() ? c_exports_naming(path) : &_module.c_visible;

        if (c == nullptr) {
            return false;
        }

        // What a warning needs from the name as written, before `m::` is dropped (warn_c_names).
        Loc loc = path.loc();
        std::string spelling = path.spelling();
        const Module *through = path.is_qualified() ? _scope.module_bindings.at(path.segments[0].name) : nullptr;

        if (path.is_qualified()) {
            path.c_module = path.segments[0];
        }

        path.segments.erase(path.segments.begin(), path.segments.end() - 1);
        _module.written_names.insert(path.segments[0].name);  // a C name prints as C spells it

        if (through != nullptr) {
            note_deferred_use(path.segments[0].name);  // `m::name` prints bare, as C spells it
        }

        const std::string &name = path.segments[0].name;
        const CDeclarations &hidden = through != nullptr ? through->c_exported_hidden : _module.c_visible_hidden;
        MacroAt here = c->macros.contains(name) ? macro_here(name, loc) : MacroAt{};
        path.c_decl = here.macro != nullptr ? here.macro : declaration_in({c, &hidden}, name, as_type);

        // An unqualified name's other findings are check_bound's.
        if (through != nullptr && path.c_decl == nullptr && here.removed_on != 0) {
            add_finding(path, as_type, NameProblem::UndefinedMacro, {}, here.removed_on);
        }

        if (path.c_decl != nullptr && path.c_decl->kind == CKind::Macro) {
            note_unseen_paste(path, *path.c_decl);
            warn_unknown_definition(path, *path.c_decl);
        }

        if (path.c_decl != nullptr && _warn_c_names && !is_quiet_c_name(through, name)) {
            warning(loc, "'" + spelling + "' is a C name, not a Cove declaration (warn_c_names)");
        }

        return true;
    }

    /**
     * For `path`, a name bound to `macro`, note the first macro its expansion reaches, not by a call of its own, whose
     * `##` pastes an argument (pastes_arguments), which only that expansion gives (spec 8.5): on the function being
     * resolved, whose copies warn (Checker::warn_unseen_paste), and with a warning here when Cove prints the name into
     * a header other modules include.
     */
    void note_unseen_paste(const NamePath &path, const CName &macro) {
        std::vector<std::string> pending = macro.uses;
        std::unordered_set<std::string> seen;

        while (!pending.empty()) {
            std::string name = std::move(pending.back());
            pending.pop_back();
            const CName *reached = seen.insert(name).second ? macro_here(name, path.loc()).macro : nullptr;

            if (reached != nullptr && pastes_arguments(*reached)) {
                record_unseen_paste(path, name);

                return;
            }

            if (reached != nullptr) {
                pending.insert(pending.end(), reached->uses.begin(), reached->uses.end());
            }
        }
    }

    /**
     * Warn at `path`, a name bound to `macro`, whose definition in effect Cove cannot tell (CName::shape_unknown), where
     * other modules read the text it is printed into, a header or a copy of a generic or exported `inline` function:
     * where such a module defines it otherwise, the guards give it its last definition (spec 8.5).
     */
    void warn_unknown_definition(const NamePath &path, const CName &macro) {
        const Symbol *function = _function != nullptr ? _function->sym : nullptr;
        bool copied = function != nullptr && (function->is_generic() || function->is_exported_inline());

        if (macro.shape_unknown && (copied || printed_in_header())) {
            std::string consequence = "where a module that defines it otherwise reads this text, Cove gives it its "
                                      "last definition, '" + macro.definition + "'";
            warning(path.loc(), unknown_shape_message(path.segments.back().name, consequence));
        }
    }

    /** Record `pasting`, a macro whose `##` the expansion of the macro at `path` gives arguments (note_unseen_paste). */
    void record_unseen_paste(const NamePath &path, const std::string &pasting) {
        const std::string &via = path.segments.back().name;

        if (printed_in_header()) {
            warning(path.loc(), "Cove cannot tell which names '" + pasting + "' forms with '##' in the expansion of '" +
                                    via + "', so a macro of an importing module's C file spelled so may reach this " +
                                    "declaration in the header it includes (spec 8.5)");
        }

        if (_function != nullptr && _function->unseen_paste.name.empty()) {
            _function->unseen_paste = Ident{pasting, path.loc()};
            _function->unseen_paste_via = via;
        }
    }

    /** True where Cove prints the text being resolved into a header that other modules include (spec 2.4). */
    bool printed_in_header() const {
        return _printed == Printed::ModuleHeader || _printed == Printed::ImplSignature ||
               _printed == Printed::TypesHeader;
    }

    /** True where Cove prints the text being resolved at the top of the `.c`, after its hoisted lines (spec 2.4). */
    bool printed_ahead() const { return _printed == Printed::Ahead || _printed == Printed::CopyPrototype; }

    /**
     * The macro `name` of the module's C file where the name at `loc` is printed (macro_at, spec 2.4): on its line of
     * the `.c`, at the top for a `static` declaration's types and a copy's prototype, and in a header as its headers
     * define it; where it has none there, at the top or in a header, the definition of an own line above the name,
     * which own_line_problem reports.
     */
    MacroAt macro_here(const std::string &name, const Loc &loc) const {
        MacroAt at = macro_at(_program, _module, name, printed_in_header() ? MacroScope::Types : MacroScope::Code,
                              printed_ahead() ? 0 : loc.line);
        MacroAt own = (printed_in_header() || printed_ahead()) && at.macro == nullptr
                          ? macro_at(_program, _module, name, MacroScope::Code, loc.line)
                          : MacroAt{};

        return own.macro != nullptr && own.macro->directive != 0 ? own : at;
    }

    /** The declaration `name` names in the first of `sets` that has one, as a type if `as_type`. */
    static const CName *declaration_in(std::initializer_list<const CDeclarations *> sets, const std::string &name,
                                       bool as_type) {
        for (const CDeclarations *c : sets) {
            const std::unordered_map<std::string, CName> &names = as_type ? c->typedefs : c->values;

            if (auto found = names.find(name); found != names.end()) {
                return &found->second;
            }
        }

        return nullptr;
    }

    /** The line of the first own preprocessor line in place below `line` that defines the macro `name`; 0 for none. */
    uint32_t defining_line_below(const std::string &name, uint32_t line) const {
        const Context *context = _module.c_context;

        for (uint32_t d = 0; context != nullptr && d < context->own_macros.size(); ++d) {
            auto found = context->own_macros[d].macros.find(name);

            if (_module.directive_lines[d].first > line && found != context->own_macros[d].macros.end() &&
                found->second.directive == d + 1) {
                return _module.directive_lines[d].first;
            }
        }

        return 0;
    }

    /**
     * Place an unqualified name that no local or Cove declaration gives, after bind_c_name (spec 2.4), by the first that
     * applies of: a name of an own preprocessor line used before it, or where the C that Cove prints there does not
     * see it (own_line_problem), a finding; a macro that an own line removes there, or that only an own line below
     * defines, with no declaration of it, a finding; a visible C name of the other kind, a finding; a visible C name,
     * bound; one the module's C file declares but does not make visible, bound to that declaration with a warning, or
     * left to C when it starts with `__`; the C symbol of a function or variable the generated C declares, an
     * `[[export]]` name, bound to it (bind_export_name); else a finding, which the C compiler settles where the name is
     * (report_names).
     */
    void check_bound(NamePath &path, bool as_type) {
        const std::string &name = path.segments[0].name;
        const CName *c = path.c_decl;

        // `m::name` keeps its own errors, also once bind_c_name dropped `m::` (spec 2.5).
        if (path.is_qualified() || !path.c_module.name.empty() || _scope.ambiguous_imports.contains(name)) {
            return;
        }

        if (c != nullptr && c->directive != 0) {
            note_own_c_name(path, name);
        }

        _module.written_names.insert(name);  // bound to C or left to it, it prints as written

        bool visible = _module.c_visible.has(name);
        std::optional<NameProblem> own = c != nullptr ? own_line_problem(path, c->directive) : std::nullopt;
        uint32_t removed_on = c == nullptr ? macro_here(name, path.loc()).removed_on : 0;
        uint32_t below = c == nullptr && removed_on == 0 ? defining_line_below(name, path.loc().line) : 0;
        bool wrong_kind = c != nullptr ? c->kind == CKind::Macro && c->names_type != as_type
                                       : declaration_in({&_module.c_visible, &_module.c_visible_hidden}, name, !as_type) !=
                                             nullptr;
        CFileDeclaration in_file = visible ? CFileDeclaration{} : find_in_c_file(_module, name);

        if (own) {
            path.c_decl = *own == NameProblem::TooEarly ? nullptr : c;
            add_finding(path, as_type, *own, {}, _module.directive_lines[c->directive - 1].first);
        } else if (removed_on != 0 || below != 0) {
            add_finding(path, as_type, removed_on != 0 ? NameProblem::UndefinedMacro : NameProblem::TooEarly, {},
                        removed_on != 0 ? removed_on : below);
        } else if (visible && wrong_kind) {
            add_finding(path, as_type, NameProblem::WrongKind);
        } else if (c != nullptr) {
            return;
        } else if (in_file.entry != nullptr && !is_reserved_c_name(name)) {
            const CName *macro = macro_here(name, path.loc()).macro;
            const std::unordered_map<std::string, CName> &names = as_type ? in_file.entry->typedefs : in_file.entry->values;
            const CName *declared = macro != nullptr ? macro : names.contains(name) ? &names.at(name) : nullptr;
            bool right_kind = declared != nullptr && (declared->kind != CKind::Macro || declared->names_type == as_type);
            path.c_decl = right_kind ? declared : nullptr;
            add_finding(path, as_type, right_kind ? NameProblem::NotVisible : NameProblem::WrongKind);
        } else if (Symbol *exported = in_file.entry == nullptr ? export_symbol(name) : nullptr) {
            bind_export_name(path, *exported, as_type);
        } else if (in_file.entry == nullptr) {
            add_finding(path, as_type, NameProblem::Unknown);
        } else {
            path.left_to_c = true;
        }
    }

    /** Bind the C symbol of `exported` to it, checked as its Cove name is (spec 2.4 rule 4), or report it as a type. */
    static void bind_export_name(NamePath &path, Symbol &exported, bool as_type) {
        if (as_type) {
            error(path.loc(), "'" + path.spelling() + "' is not a type");

            return;
        }

        path.sym = &exported;
        path.by_c_name = true;
    }

    /**
     * For a name an own preprocessor line of the module brings, `directive` (CName::directive): TooEarly when it is
     * used before that line; OwnLineInHeader when Cove prints it into C other modules read; OwnLineInPlace when it is
     * printed at the top of the `.c`, as a `static` declaration's types and a copy's prototype are, but the line stays
     * in place (spec 2.4). Nothing for a name of a header.
     */
    std::optional<NameProblem> own_line_problem(const NamePath &path, uint32_t directive) const {
        if (directive == 0) {
            return std::nullopt;
        }

        if (path.loc().line < _module.directive_lines[directive - 1].first) {
            return NameProblem::TooEarly;
        }

        if (printed_in_header()) {
            return NameProblem::OwnLineInHeader;
        }

        bool kept = printed_ahead() && !_module.is_hoisted(directive - 1);

        return kept ? std::optional(NameProblem::OwnLineInPlace) : std::nullopt;
    }

    /**
     * Record a finding of `problem` for `path`, which report_names reports; `tag` for `struct X` and its kin, `line`
     * the own preprocessor line its message names.
     */
    void add_finding(const NamePath &path, bool as_type, NameProblem problem, std::optional<TagKind> tag = {},
                     uint32_t line = 0) {
        _module.name_findings.push_back({.path = &path,
                                         .as_type = as_type,
                                         .problem = problem,
                                         .is_tag = tag.has_value(),
                                         .tag_kind = tag.value_or(TagKind::Struct),
                                         .printed = _printed,
                                         .local = {},
                                         .line = line});
    }

    /**
     * Remember the first name of an own preprocessor line in the function being resolved, whose body a copy into
     * other modules cannot use (copy_blocker, spec 7.5, 8.4).
     */
    void note_own_c_name(const NamePath &path, const std::string &key) {
        if (_function != nullptr && _function->own_c_name.name.empty()) {
            _function->own_c_name = Ident{key, path.loc()};
        }
    }

    /**
     * Place `struct X`, `union X` or `enum X` that no Cove declaration or local names (spec 2.4), binding it to the tag
     * the module's C file means (NamePath::c_tag): a visible tag, as the header declares it, after own_line_problem for
     * an own line's; one the module's C file declares but does not make visible, with a warning, or none when its name
     * starts with `__`; one only other modules' C files declare, an error, since this module's C would name another,
     * incomplete struct; one no header declares keeps C's meaning.
     */
    void check_c_tag(NamePath &path, TagKind kind) {
        std::string key = c_tag_key(kind, path.segments[0].name);
        path.c_tag = c_tag_in(_module, kind, path.segments[0].name);
        auto visible = _module.c_visible.tags.find(key);
        std::optional<NameProblem> problem;

        if (visible != _module.c_visible.tags.end()) {
            if (visible->second.directive != 0) {
                note_own_c_name(path, key);
            }

            problem = own_line_problem(path, visible->second.directive);
        } else if (find_in_c_file(_module, key).entry != nullptr) {
            problem = is_reserved_c_name(key) ? std::nullopt : std::optional(NameProblem::NotVisible);
        } else if (declared_in_some_c_file(key)) {
            problem = NameProblem::NotInCFile;
        }

        uint32_t directive = visible != _module.c_visible.tags.end() ? visible->second.directive : 0;

        if (problem) {
            add_finding(path, true, *problem, kind, directive != 0 ? _module.directive_lines[directive - 1].first : 0);
        }
    }

    /** True if some module's C file declares the tag `key`, `struct tm`. */
    bool declared_in_some_c_file(const std::string &key) const {
        for (const Context &context : _program.c_contexts | std::views::values) {
            for (size_t index = 0; index < context.names.size() + context.hidden.size(); ++index) {
                if (context.entry(index).tags.contains(key)) {
                    return true;
                }
            }
        }

        return false;
    }

    /**
     * The function or variable the generated C declares by the C symbol `name`, the module's own or an import's (spec
     * 2.4 rule 4, 3.6), or null.
     */
    Symbol *export_symbol(const std::string &name) const {
        Symbol *found = exported_c_symbol(_module, _module, name);

        for (const Import &import : _module.imports.imports) {
            found = found == nullptr && import.target != nullptr ? exported_c_symbol(_module, *import.target, name)
                                                                 : found;
        }

        return found;
    }

    /**
     * True for a use of the C name `name` that warn_c_names leaves quiet: through `m::`, one module m passes on by a
     * list; unqualified, one that this module or a module it imports passes on by a list.
     *
     * @param through - the module of `m::name`, or null for an unqualified name.
     */
    bool is_quiet_c_name(const Module *through, const std::string &name) const {
        if (through != nullptr) {
            return through->c_listed.contains(name);
        }

        auto lists = [&](const Import &import) {
            return import.target != nullptr && import.target->c_listed.contains(name);
        };

        return _module.c_listed.contains(name) || std::ranges::any_of(_module.imports.imports, lists);
    }

    void resolve_value_name(NamePath &path) {
        // A name not yet typed after `::`, which the parser reported (parse_name_path): left unbound, with no finding,
        // but with what its head names, for the editor.
        if (path.segments.back().name.empty()) {
            record_unfinished_head(path);

            return;
        }

        if (!path.is_qualified()) {
            note_deferred_use(path.segments[0].name);

            auto declared = _declared_uses.find(path.loc().offset);
            const LocalRef *local = declared != _declared_uses.end() ? &declared->second
                                                                     : find_local(path.segments[0].name);

            if (local != nullptr) {
                if (is_local_type(*local)) {
                    error(path.loc(), "'" + path.spelling() + "' is a type, not a value");
                }

                // A name a macro call statement declares is C's, printed as written (spec 2.4).
                path.local = local->c_name != nullptr ? LocalRef{} : *local;
                path.c_decl = local->c_name;

                return;
            }
        }

        if (path.is_qualified() && resolve_impl_path(path)) {
            return;
        }

        Symbol *sym = lookup_file_scope(path);

        if (sym == nullptr) {
            if (!bind_c_name(path, false)) {
                note_hidden_by_module(path);
            }

            check_bound(path, false);
            note_expansion_locals(path);

            return;
        }

        if (sym->is_type() || sym->kind == SymbolKind::Trait) {
            error(path.loc(), "'" + path.spelling() + "' is a " + (sym->is_type() ? "type" : "trait") + ", not a value");

            return;
        }

        path.sym = sym;
    }

    // ---- impl functions (spec 3.4)

    /**
     * Resolve the impl forms of a qualified value name (spec 3.4): `T::f`, `T::Tr::f` and `Tr::m`, where `T` and `Tr`
     * may be module-qualified and `T` may be `Self`, a C typedef of a struct or a Cove typedef of one (spec 3.7),
     * recording what `T` and `Tr` name as written in `path.qualifiers`. Returns false for a plain `module::name`, which
     * the caller resolves.
     */
    bool resolve_impl_path(NamePath &path) {
        std::span<const Ident> segments = path.segments;
        bool is_self = segments[0].name == "Self";
        size_t head_length = is_self ? 1 : reference_length(_module, segments);

        if (head_length == segments.size()) {
            return false;
        }

        std::span<const Ident> rest = segments.subspan(head_length);
        const TagInfo *c_struct = is_self ? nullptr : c_typedef_struct(_module, segments.first(head_length));
        path.qualifiers.assign(segments.size() - 1, {});

        if (c_struct != nullptr) {
            path.qualifiers[head_length - 1].c_typedef = c_typedef_name(_module, segments.first(head_length));
            resolve_type_path(path, c_struct->sym, rest);

            return true;
        }

        Symbol *head = is_self ? _self_sym : lookup_module_level(_module, segments.first(head_length));
        path.qualifiers[head_length - 1].sym = is_self ? nullptr : head;

        if (is_self) {
            path.self_impl = _self_impl;
            check_type_arg_count(path, "Self", nullptr, path.head_type_args.size());
            path.head_type_args = _self_type_args != nullptr ? *_self_type_args : std::vector<Type *>{};
        }

        if (head == nullptr) {
            // An ambiguous `*` name has been reported by lookup_module_level (spec 2.5).
            if (head_length == 1 && !_scope.ambiguous_imports.contains(segments[0].name)) {
                report_unknown_head(path);
            }
        } else if (head->kind == SymbolKind::Trait) {
            resolve_trait_method_path(path, *head, rest);
        } else if (Symbol *type = struct_behind(*head)) {
            resolve_type_path(path, type, rest);
        } else if (const TagInfo *behind = c_struct_behind(*head, _types)) {
            resolve_type_path(path, behind->sym, rest);
        } else if (_names_target && head->kind == SymbolKind::Typedef) {
            // mock's `T::m`, where the typedef T names a built-in or pointer type (spec 3.8, 7.9)
            const SemType *named = typedef_head_type(*head, _types);
            resolve_type_path(path, named != nullptr ? impl_type_symbol(_impls, named) : nullptr, rest);
        } else if (head->kind == SymbolKind::Typedef) {
            error(path.loc(), "'" + head->name + "' in '" + path.spelling() + "' is not a struct or trait" +
                                  self_call_advice(path));
        } else {
            error(path.loc(), "'" + head->name + "' in '" + path.spelling() + "' is not a struct or trait (spec 3.4)");
        }

        return true;
    }

    /** For `T::f` on a type no struct is, how an impl on it calls its static function (spec 3.4, 3.8). */
    static std::string self_call_advice(const NamePath &path) {
        return "; an impl's static functions on it are called as 'Self::" + path.segments.back().name +
               "()' inside the impl (spec 3.4, 3.8)";
    }

    /** In `T::` with no name typed after it yet, record what `T` names (NamePath::qualifiers), as resolve_impl_path. */
    void record_unfinished_head(NamePath &path) const {
        size_t head_length = reference_length(_module, path.segments);

        if (path.segments[0].name == "Self" || head_length >= path.segments.size()) {
            return;
        }

        std::span<const Ident> head = std::span(path.segments).first(head_length);
        path.qualifiers.assign(path.segments.size() - 1, {});
        path.qualifiers[head_length - 1] = {lookup_module_level(_module, head), c_typedef_name(_module, head)};
    }

    /**
     * Explain a qualified name whose first segment is neither a module-level struct or trait nor a module: a local, a
     * C typedef, which is no struct, or another C name, by what it names; else an unknown module.
     */
    void report_unknown_head(const NamePath &path) const {
        const std::string &first = path.segments[0].name;
        std::string in = "'" + first + "' in '" + path.spelling() + "'";
        const CName *c_typedef = c_typedef_name(_module, std::span(path.segments).first(1));

        if (find_local(first) != nullptr) {
            error(path.loc(), in + " is not a struct, trait or module");
        } else if (c_typedef != nullptr) {
            error(path.loc(), in + " is a C typedef of '" + describe_type(c_typedef->type) +
                                  "', not a struct or trait" + self_call_advice(path));
        } else if (_module.c_visible.has(first)) {
            error(path.loc(), in + " is a C name, not a struct, trait or module");
        } else {
            error(path.loc(), "unknown module '" + first + "' in '" + path.spelling() + "'; is it imported?");
        }
    }

    /**
     * `T::f` or `T::Tr::f` on struct `type`, null for a C struct no impl names, which has no functions (spec 3.7). For
     * a generic struct, the impls of the instance its type arguments name, then the generic's (spec 8.6); a function
     * of the instance's own impls takes no type arguments of the struct.
     */
    void resolve_type_path(NamePath &path, const Symbol *type, std::span<const Ident> rest) {
        static const Symbol no_impls;  // in no impl table, so every lookup finds nothing
        const Symbol *generic = type != nullptr && type->is_generic() ? type : nullptr;

        if (generic != nullptr) {
            std::vector<const SemType *> args;

            for (const Type *arg : path.head_type_args) {
                args.push_back(impl_head_type(_module, *arg, _types));
            }

            bool named =
                args.size() == generic->type_params()->size() && std::ranges::find(args, nullptr) == args.end();
            type = named ? impl_type_symbol(_impls, _types.tag_type(_types.instance_tag(*generic, args))) : nullptr;
        }

        const Symbol &found = type != nullptr ? *type : no_impls;

        if (rest.size() == 1) {
            resolve_type_function(path, found, rest[0].name, generic);
        } else {
            resolve_trait_function_of_type(path, found, rest, generic);
        }

        if (generic != nullptr && path.sym != nullptr && path.sym->impl_type_params() == nullptr) {
            path.head_type_args.clear();
        }
    }

    /** T in `T::f` or `T::Tr::f` as written, which for a C struct may differ from its symbol's name (spec 3.7). */
    static const std::string &written_type(const NamePath &path, size_t rest_length) {
        return path.segments[path.segments.size() - rest_length - 1].name;
    }

    /**
     * `T::f`: the static function `name`, inherent first, then exactly one trait impl (spec 3.4); as mock's target, a
     * method if there is no such static function (spec 7.9).
     */
    void resolve_type_function(NamePath &path, const Symbol &type, const std::string &name, const Symbol *generic) {
        ImplLookup found = lookup_impl_function(_impls, type, name, _module, ImplFunctionKind::Static, generic);

        if (_names_target && found.outcome == ImplLookup::Outcome::NotFound) {
            found = lookup_impl_function(_impls, type, name, _module, ImplFunctionKind::Method, generic);
        }

        switch (found.outcome) {
        case ImplLookup::Outcome::Found:
            path.sym = found.function;
            break;
        case ImplLookup::Outcome::Ambiguous:
            report_ambiguous_static(path, name, found.candidates);
            break;
        case ImplLookup::Outcome::NotFound:
            report_no_static_function(path, type, name, found.out_of_scope, generic);
            break;
        }
    }

    /** `T::f` found no static function: explain a method of that name, else report it missing (spec 3.1, 3.5). */
    void report_no_static_function(const NamePath &path, const Symbol &type, const std::string &name,
                                   const Symbol *out_of_scope, const Symbol *generic) const {
        ImplLookup methods = lookup_impl_function(_impls, type, name, _module, ImplFunctionKind::Method, generic);
        const Symbol *method = methods.any();

        if (method != nullptr && trait_declares_static(*method)) {
            report_static_in_trait(path, name, *method->impl->trait);
        } else if (method != nullptr) {
            error(path.loc(), "'" + name + "' is a method of '" + written_type(path, 1) + "', not a static function; "
                              "call it on a value, as in 'x." + name + "()' (spec 3.4)");
        } else {
            const Symbol *hidden = out_of_scope != nullptr ? out_of_scope : methods.out_of_scope;
            std::string hint = hidden != nullptr ? out_of_scope_hint(name, *hidden->impl->module) : "";
            std::string kind = _names_target ? "method or static function" : "static function";
            error(path.loc(), "'" + written_type(path, 1) + "' has no " + kind + " named '" + name + "'" + hint);
        }
    }

    /** `T::f` where several trait impls in scope define `f` (spec 3.4 step 4), or mock's `T::m` (spec 7.9). */
    static void report_ambiguous_static(const NamePath &path, const std::string &name,
                                        const std::vector<Symbol *> &candidates) {
        const std::string &type = written_type(path, 1);
        bool method = candidates.front()->decl->has_self;  // only mock's target finds methods (spec 7.9)
        std::string traits;
        std::string calls;

        for (const Symbol *candidate : candidates) {
            const std::string &trait = candidate->impl->trait->name;
            traits += (traits.empty() ? "" : ", ") + trait;
            calls += (calls.empty() ? "" : " or ") + ("'" + type + "::" + trait + "::" + name + (method ? "'" : "()'"));
        }

        error(path.loc(), (method ? "method '" : "static function '") + name + "' of '" + type + "' is defined by " +
                              "more than one trait (" + traits + "); " + (method ? "name" : "call") + " it as " +
                              calls + " (spec 3.4)");
    }

    /** `T::Tr::f`: static function `f` of `Tr`'s impl for `type`, else for `generic` if not null (spec 3.4, 8.6). */
    void resolve_trait_function_of_type(NamePath &path, const Symbol &type, std::span<const Ident> rest,
                                        const Symbol *generic) {
        size_t trait_length = reference_length(_module, rest);

        if (trait_length + 1 != rest.size()) {
            report_not_module_level(path);

            return;
        }

        const Symbol *trait = lookup_trait(_module, rest.first(trait_length), path.loc());
        const std::string &name = rest.back().name;

        if (trait == nullptr) {
            return;
        }

        path.qualifiers[path.segments.size() - 2].sym = trait;

        const ImplInfo *impl = find_trait_impl(_impls, type, *trait);
        impl = impl == nullptr && generic != nullptr ? find_trait_impl(_impls, *generic, *trait) : impl;

        if (impl == nullptr || !impl_in_scope(_module, *impl->module)) {
            std::string hint = impl != nullptr ? out_of_scope_hint(name, *impl->module) : "";
            error(path.loc(),
                  "'" + written_type(path, rest.size()) + "' does not implement trait '" + trait->name + "'" + hint);

            return;
        }

        bind_trait_function(path, *impl, name);
    }

    /**
     * Bind `T::Tr::f` to the static function `name` of `impl`, which this file can see (spec 3.4), or as mock's target
     * to a method (spec 7.9).
     */
    void bind_trait_function(NamePath &path, const ImplInfo &impl, const std::string &name) const {
        const Symbol &trait = *impl.trait;
        const Decl *declared = find_trait_function(*trait.trait_def, name);
        auto it = impl.functions.find(name);

        // The trait's declaration decides whether the name exists and is static (spec 3.3); an impl that disagrees
        // fails conformance, which resolution errors would otherwise hide.
        if (declared == nullptr) {
            error(path.loc(), "trait '" + trait.name + "' has no function named '" + name + "'");
        } else if (declared->has_self && !_names_target) {
            error(path.loc(), "'" + name + "' is a method; call it as '" + trait.name + "::" + name + "(p)' (spec 3.4)");
        } else if (it == impl.functions.end()) {
            error(path.loc(), "impl of trait '" + trait.name + "' for '" + impl.type->name + "' is missing '" + name +
                                  "' (spec 3.3)");
        } else if (it->second->decl->has_self && !declared->has_self) {
            report_static_in_trait(path, name, trait);
        } else {
            path.sym = it->second;
        }
    }

    /** True if `function` is a method in a trait impl whose trait declares it static (spec 3.1, 3.3). */
    static bool trait_declares_static(const Symbol &function) {
        const Symbol *trait = function.impl->trait;

        if (trait == nullptr || !function.decl->has_self) {
            return false;
        }

        const Decl *declared = find_trait_function(*trait->trait_def, function.name);

        return declared != nullptr && !declared->has_self;
    }

    /** `T::f` or `T::Tr::f` names a function the trait declares static but the impl defines as a method. */
    static void report_static_in_trait(const NamePath &path, const std::string &name, const Symbol &trait) {
        error(path.loc(), "'" + name + "' is static in trait '" + trait.name + "' but not in this impl (spec 3.1)");
    }

    /** `Tr::m`: check that the trait declares method `m`; the type checker picks the impl from the receiver. */
    static void resolve_trait_method_path(NamePath &path, Symbol &trait, std::span<const Ident> rest) {
        if (rest.size() != 1) {
            report_not_module_level(path);

            return;
        }

        const std::string &name = rest[0].name;
        const Decl *function = find_trait_function(*trait.trait_def, name);

        if (function == nullptr) {
            error(path.loc(), "trait '" + trait.name + "' has no function named '" + name + "'");
        } else if (!function->has_self) {
            error(path.loc(), "'" + name + "' is a static function of trait '" + trait.name + "'; call it through a "
                              "type, as in 'T::" + trait.name + "::" + name + "()' (spec 3.4)");
        } else {
            path.sym = &trait;
        }
    }

    // ---- scopes

    void push_scope() {
        _locals.emplace_back();
    }

    /** Declare each type parameter in the current scope, naming itself, and resolve its bounds (spec 8, 8.7). */
    void declare_type_params(std::vector<TypeParam> &params) {
        for (TypeParam &param : params) {
            declare_local(param.name, LocalRef{.type_param = &param});

            for (NamePath &bound : param.bounds) {
                bound.sym = lookup_trait_path(_module, bound);
            }
        }
    }

    void pop_scope() {
        _locals.pop_back();
    }

    /** Declare a block-scope name. */
    void declare_local(const Ident &name, LocalRef ref) {
        if (name.name.empty()) {
            return;
        }

        // A declarator `name(…)`, of a parameter or a block-scope function, prints `(` after the name.
        const Type *type = ref.param != nullptr ? ref.param->type : ref.decl != nullptr ? ref.decl->type : nullptr;

        if (ref.type_param == nullptr && ref.c_name == nullptr) {
            check_written_name(name, type != nullptr && type->kind == TypeKind::Function, false);
        }

        auto [earlier, added] = _locals.back().names.try_emplace(name.name, ref);

        // On a clash the first binding stays; any other later declaration binds the name, as in C.
        if (!added && redeclares(earlier->second, ref)) {
            bool param = earlier->second.param != nullptr;
            std::string what = param ? "a parameter of this function" : "declared in this block";
            error(name.loc, "'" + name.name + "' is already " + what + ", on line " +
                                std::to_string(declared_line(earlier->second)) + " (C23 6.7)");
        } else if (!added) {
            earlier->second = ref;
        }
    }

    /** The line of the declaration `ref` names: a variable, typedef, function, parameter or enumeration constant. */
    static uint32_t declared_line(const LocalRef &ref) {
        return ref.decl != nullptr ? ref.decl->name.loc.line
               : ref.param != nullptr ? ref.param->name.loc.line
                                      : ref.enumerator->name.loc.line;
    }

    /**
     * Whether two declarations of one name in one block break C23 6.7's constraint: both are ordinary identifiers, a
     * variable, function, typedef, parameter or enumeration constant, and not both declarations with linkage, an
     * `extern` or a function's, nor both typedefs, which C allows when they name the same type and the C compiler
     * judges. A function's parameters and its body's outermost block are one block (C23 6.2.1).
     */
    static bool redeclares(const LocalRef &earlier, const LocalRef &later) {
        auto ordinary = [](const LocalRef &ref) {
            return ref.decl != nullptr || ref.param != nullptr || ref.enumerator != nullptr;
        };
        auto storage = [](const LocalRef &ref) { return ref.decl != nullptr ? ref.decl->group->storage : 0; };
        auto linked = [&](const LocalRef &ref) {
            bool function = ref.decl != nullptr && ref.decl->type->kind == TypeKind::Function;

            return (storage(ref) & STORAGE_EXTERN) != 0 || (function && (storage(ref) & STORAGE_TYPEDEF) == 0);
        };
        bool typedefs = (storage(earlier) & storage(later) & STORAGE_TYPEDEF) != 0;

        return ordinary(earlier) && ordinary(later) && !(linked(earlier) && linked(later)) && !typedefs;
    }

    /**
     * Record a finding for `name`, which the module prints as written where `_printed` says (spec 2.4): a local,
     * parameter, label or `field` that a macro of the module's C file replaces there, a function-like one where the
     * name is `called`. A header the module's `.c` includes first sees only the module's headers.
     */
    void check_written_name(const Ident &name, bool called, bool field) {
        MacroScope scope = printed_in_header() ? MacroScope::Types : MacroScope::Code;
        _module.written_names.insert(name.name);
        const CName *in_effect = macro_at(_program, _module, name.name, scope, name.loc.line).macro;

        if (in_effect != nullptr && in_effect->shape_unknown && _printed != Printed::Nowhere) {
            warning(name.loc, unknown_shape_message(name.name, "it cannot tell whether '" + name.name +
                                                                   "' replaces this name"));

            return;
        }

        if (const CName *macro = _printed != Printed::Nowhere ? replacing_macro(_program, _module, name, scope, called)
                                                              : nullptr) {
            _module.name_findings.push_back({.problem = NameProblem::MacroReplacesName,
                                             .local = name,
                                             .macro = macro,
                                             .field = field,
                                             .called = called && macro->function_like});
        }
    }

    const LocalRef *find_local(const std::string &name) const {
        for (auto scope = _locals.rbegin(); scope != _locals.rend(); ++scope) {
            if (auto it = scope->names.find(name); it != scope->names.end()) {
                return &it->second;
            }
        }

        return nullptr;
    }

    /** The innermost block-scope definition of the tag `name`, or null. */
    TagDecl *find_local_tag(const std::string &name) const {
        for (auto scope = _locals.rbegin(); scope != _locals.rend(); ++scope) {
            if (auto it = scope->tags.find(name); it != scope->tags.end()) {
                return it->second;
            }
        }

        return nullptr;
    }

    // ---- deferred statements (spec 7.12)

    /** Resolve `defer statement`, then record the names it uses on the block that holds it. */
    void resolve_defer(Stmt *stmt) {
        _deferred.push_back({_locals.size(), stmt->loc.line, {}});
        resolve_stmt(stmt->body);
        _locals.back().deferred.merge(_deferred.back().names);  // the first defer to use a name keeps it
        _deferred.pop_back();
    }

    /** Note a use of `name` by each deferred statement being resolved that does not declare `name` itself. */
    void note_deferred_use(const std::string &name) {
        for (DeferredUses &uses : _deferred) {
            auto declares = [&](const BlockScope &scope) { return scope.names.contains(name); };

            if (!std::ranges::any_of(std::span(_locals).subspan(uses.depth), declares)) {
                uses.names.try_emplace(name, uses.line);
            }
        }
    }

    /** Report a block-scope declaration of a name a pending `defer` uses, whose copies would see it. */
    void reject_capture(const Ident &name) {
        size_t outermost = _deferred.empty() ? 0 : _deferred.back().depth;

        for (size_t i = _locals.size(); i > outermost; i--) {
            if (auto it = _locals[i - 1].deferred.find(name.name); it != _locals[i - 1].deferred.end()) {
                error(name.loc, "'" + name.name + "' cannot be declared here: the defer on line " +
                                    std::to_string(it->second) + " uses that name, and its copies at later exits " +
                                    "would refer to this declaration (spec 7.12)");

                return;
            }
        }
    }

    // ---- expressions and statements

    void resolve_expr(Expr *expr) {
        if (expr == nullptr) {
            return;
        }

        if (expr->kind == ExprKind::Name) {
            resolve_value_name(expr->name);
            resolve_call_type_args([&] { resolve_type_args(expr->name); });

            return;
        }

        resolve_type(expr->type);
        resolve_initializer(expr->init);
        resolve_expr(expr->cond);
        resolve_expr(expr->lhs);

        // The right operand of `.` and `->` is a member name, kept in expr->member; it needs no resolution here, but a
        // method's type arguments do (spec 8.6).
        resolve_expr(expr->rhs);

        resolve_call_type_args([&] {
            for (Type *arg : expr->name.type_args) {
                resolve_type(arg);
            }
        });

        if (expr->kind == ExprKind::Call) {
            resolve_call_arguments(expr);
        } else {
            std::ranges::for_each(expr->args, [&](Expr *piece) { resolve_expr(piece); });    // a string's (spec 2.4)
        }

        for (GenericAssoc &assoc : expr->assocs) {
            resolve_type(assoc.type);
            resolve_expr(assoc.expr);
        }
    }

    /**
     * The names of the declaring macro call `call`, by offset, that C binds to what it declares, by `answer`, each
     * name of which `declared` gives a local: each occurrence of a declared name among the call's identifiers of that
     * spelling, counted from the callee on, as libclang counts them in the call's text (MacroAnswer::Declared::uses).
     */
    std::unordered_map<uint32_t, LocalRef> declared_uses(const Expr &call, const MacroAnswer &answer,
                                                         const std::vector<std::pair<std::string, LocalRef>> &declared) {
        const std::vector<Token> &tokens = _module.tokens;
        auto offset = [](const Token &token) { return token.loc.offset; };
        auto at = std::ranges::lower_bound(tokens, call.lhs->loc.offset, {}, offset);
        std::unordered_map<std::string, uint16_t> seen;  // each spelling's occurrences so far
        std::unordered_map<uint32_t, LocalRef> uses;
        int depth = 0;

        for (; at != tokens.end() && at->kind != TokenKind::Eof; ++at) {
            bool identifier = at->kind == TokenKind::Identifier;
            uint16_t occurrence = identifier ? seen[std::string(at->text)]++ : 0;

            for (size_t i = 0; identifier && i < answer.declares.size(); i++) {
                const MacroAnswer::Declared &name = answer.declares[i];

                if (name.name == at->text && std::ranges::find(name.uses, occurrence) != name.uses.end()) {
                    uses[at->loc.offset] = declared[i].second;
                }
            }

            depth += static_cast<int>(at->is("(")) - static_cast<int>(at->is(")"));

            if (depth == 0 && at->is(")")) {
                break;
            }
        }

        return uses;
    }

    /**
     * Run `resolve`, which resolves the type arguments of a call, where Cove prints them: in its copy's prototype, at
     * the top of the `.c`, for a call in the `.c` (spec 2.4).
     */
    template <typename Resolve> void resolve_call_type_args(const Resolve &resolve) {
        Printed outer = _printed;
        _printed = outer == Printed::InPlace || outer == Printed::Ahead ? Printed::CopyPrototype : outer;
        resolve();
        _printed = outer;
    }

    /**
     * Resolve the arguments of `call` by how a macro's expansion uses each (spec 2.4): a value or a type as any
     * argument, only the index expressions of a member designator, nothing of tokens C looks nothing up in. A callee
     * nothing the frontend reads declares asks libclang how it uses its name arguments (assign_untold_roles).
     */
    void resolve_call_arguments(Expr *call) {
        const NamePath *callee = call->lhs->kind == ExprKind::Name ? &call->lhs->name : nullptr;

        if (callee != nullptr && !call->preprocessor_split && is_unknown_name(*callee)) {
            assign_untold_roles(call);
        }

        for (Expr *arg : call->args) {
            _names_target = arg == call->args.front() && mock_function(*call) != nullptr;
            resolve_macro_argument(arg, callee);
            _names_target = false;
        }

        std::vector<std::string> pieces;

        for (const Expr *arg : call->preprocessor_split ? call->args : std::vector<Expr *>{}) {
            std::ranges::copy(split_arguments(arg->macro_arg_text), std::back_inserter(pieces));
        }

        if (callee != nullptr && call->preprocessor_split) {
            note_pasted_names(*callee, pieces);
        }
    }

    /** Note the names the `##` of the macro `callee` names form in a call with `pieces` (pasted_names, spec 8.5). */
    void note_pasted_names(const NamePath &callee, const std::vector<std::string> &pieces) {
        for (const std::string &name : callee.c_decl != nullptr && callee.c_decl->kind == CKind::Macro
                                           ? pasted_names(*callee.c_decl, pieces)
                                           : std::vector<std::string>{}) {
            _module.written_names.insert(name);
        }
    }

    /**
     * Note each identifier of `text`, tokens of a macro call that the generated C prints as written, in written_names,
     * as a macro its expansion reaches may replace it there too (spec 2.4).
     */
    void note_written_text(std::string_view text) {
        auto word_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };

        for (size_t i = 0; i < text.size(); i++) {
            size_t start = i;

            while (i < text.size() && word_char(text[i])) {
                i++;
            }

            if (i > start && std::isdigit(static_cast<unsigned char>(text[start])) == 0) {
                _module.written_names.insert(std::string(text.substr(start, i - start)));
            }
        }
    }

    /**
     * Record on `path`, a use of an object-like macro, each local and parameter its expansion names here: each identifier
     * of its replacement list, and of those of the macros in effect here that it reaches, that names one
     * (NamePath::expansion_locals). A local spelled like a macro is an error, so a name is one or the other.
     */
    void note_expansion_locals(NamePath &path) {
        const CName *macro = path.c_decl;
        std::vector<const CName *> pending;
        std::set<std::string> seen{path.segments[0].name};

        if (macro != nullptr && macro->kind == CKind::Macro && !macro->function_like) {
            pending.push_back(macro);
        }

        while (!pending.empty()) {
            const CName *next = pending.back();
            pending.pop_back();

            for (const std::string &name : next->uses) {
                if (!seen.insert(name).second) {
                    continue;
                }

                if (const LocalRef *local = find_local(name)) {
                    path.expansion_locals.emplace_back(name, *local);
                } else if (const CName *reached = macro_here(name, path.loc()).macro) {
                    pending.push_back(reached);
                }
            }
        }
    }

    /** The text of the macro call `call`, `DECLARE_LIKE(n, cursor)`, from its arguments as written. */
    static std::string macro_call_text(const Expr &call) {
        std::string text = call.lhs->name.spelling() + "(";

        for (size_t i = 0; i < call.args.size(); i++) {
            text += (i == 0 ? "" : ", ") + call.args[i]->macro_arg_text;
        }

        return text + ")";
    }

    /** True for a bare name that nothing the frontend reads declares, which the C compiler is asked about. */
    bool is_unknown_name(const NamePath &path) const {
        return std::ranges::any_of(_module.name_findings, [&](const NameFinding &finding) {
            return finding.path == &path && finding.problem == NameProblem::Unknown;
        });
    }

    /**
     * Give each argument of `call` that is a name or a `.`/`[]` chain the role libclang reads for it in a call of the
     * callee as written (spec 2.4): libclang knows clang's builtins, as `__builtin_offsetof`'s member. Asked only when
     * such an argument exists; any other argument stays a value.
     */
    void assign_untold_roles(Expr *call) {
        auto named = [](const Expr *arg) { return designator_head(arg)->kind == ExprKind::Name; };

        if (_program.c_reader == nullptr || std::ranges::none_of(call->args, named)) {
            return;
        }

        RoleProbe probe{call->lhs->name.segments[0].name, std::string(call->args.size(), 'a')};
        std::optional<uint32_t> line =
            printed_in_header() ? std::nullopt : std::optional(printed_ahead() ? 0 : call->loc.line);
        const std::vector<MacroRole> &roles = _program.c_reader->macro_roles(_module, probe, line);

        for (size_t i = 0; i < call->args.size() && i < roles.size(); i++) {
            call->args[i]->macro_role = named(call->args[i]) ? roles[i] : MacroRole{};
        }
    }

    /**
     * Resolve one argument of a call by its role (resolve_call_arguments): for an Unknown one, record that Cove cannot
     * tell how the expansion uses its name, which report_names reports against the callee's answer.
     */
    void resolve_macro_argument(Expr *arg, const NamePath *callee) {
        switch (arg->macro_role.kind) {
        case MacroRole::Value:
            resolve_expr(arg);
            break;
        case MacroRole::Type:
            if (arg->kind == ExprKind::Name) {
                resolve_type_name(arg->name);
            } else {
                resolve_expr(arg);
            }
            break;
        case MacroRole::Member:
            // Only a designator's index expressions are values; its names are members (Checker::check_designator).
            for (Expr *step = arg; step->kind == ExprKind::Member || step->kind == ExprKind::Index; step = step->lhs) {
                resolve_expr(step->kind == ExprKind::Index ? step->rhs : nullptr);
            }
            break;
        case MacroRole::Other:
            note_written_text(arg->macro_arg_text);
            break;
        case MacroRole::Unknown:
            note_written_text(arg->macro_arg_text);

            if (const Expr *head = designator_head(arg); head->kind == ExprKind::Name) {
                _module.name_findings.push_back({.path = &head->name,
                                                 .as_type = false,
                                                 .problem = NameProblem::UntoldArgument,
                                                 .printed = _printed,
                                                 .callee = callee});
            }
            break;
        }
    }

    void resolve_initializer(Initializer *init) {
        if (init == nullptr) {
            return;
        }

        resolve_expr(init->expr);

        for (InitItem &item : init->items) {
            for (Designator &designator : item.designators) {
                resolve_expr(designator.index);
            }

            resolve_initializer(item.value);
        }
    }

    void resolve_stmt(Stmt *stmt) {
        if (stmt == nullptr) {
            return;
        }

        if (stmt->kind == StmtKind::Defer) {
            resolve_defer(stmt);

            return;
        }

        // A function's body block is the parameters' scope (C23 6.2.1), which resolve_function_body pushed.
        bool body = _function != nullptr && stmt == _function->body;
        bool scoped = (stmt->kind == StmtKind::Compound && !body) || stmt->kind == StmtKind::For;

        if (scoped) {
            push_scope();
        }

        if (stmt->decl != nullptr) {
            resolve_group(stmt->decl, true);
        }

        if (stmt->kind == StmtKind::Label) {
            check_written_name(stmt->label, false, false);
        }

        // The names a macro call statement declares belong to its block, typed as libclang reads them, and its call's
        // arguments see them where C binds them there (spec 2.4).
        std::vector<std::pair<std::string, LocalRef>> declared;

        for (const MacroAnswer::Declared &name : stmt->macro_answer != nullptr ? stmt->macro_answer->declares
                                                                                : decltype(MacroAnswer::declares){}) {
            // libclang finds the declaration invalid where it gives no type, which a use that needs one says.
            bool invalid = name.type->kind == SemKind::Unknown && name.type->reason.empty() && stmt->expr != nullptr &&
                           stmt->macro_answer != nullptr;
            const SemType *type = invalid ? _types.untold("libclang finds the declaration of '" + name.name + "' in '" +
                                                          macro_call_text(*stmt->expr) + "' invalid: \"" +
                                                          stmt->macro_answer->problem + "\"")
                                          : name.type;
            CName &local = _module.c_locals.emplace_back(CName{.type = type, .kind = name.kind});
            local.file = _module.file->path;
            local.line = stmt->loc.line;
            local.col = stmt->loc.col;
            declared.emplace_back(name.name, LocalRef{.c_name = &local});
        }

        _declared_uses = stmt->macro_answer != nullptr ? declared_uses(*stmt->expr, *stmt->macro_answer, declared)
                                                       : decltype(_declared_uses){};
        resolve_stmt(stmt->init);
        resolve_expr(stmt->expr);
        resolve_expr(stmt->inc);
        _declared_uses.clear();

        for (const auto &[name, local] : declared) {
            reject_capture(Ident{name, stmt->loc});
            _locals.back().names[name] = local;
        }

        // A destructuring declaration's call runs before its names exist (spec 6.3), so it is resolved first.
        for (DeclGroup *element : stmt->elements) {
            if (element != nullptr) {
                resolve_group(element, true);
            }
        }

        for (Stmt *item : stmt->items) {
            resolve_stmt(item);
        }

        resolve_stmt(stmt->body);
        resolve_stmt(stmt->else_body);

        if (scoped) {
            pop_scope();
        }
    }

    Module &_module;
    Program &_program;
    ModuleScope &_scope;
    const ImplTable &_impls;
    TypeTable &_types;

    /** Where the generated C prints what is being resolved (spec 2.4). */
    Printed _printed = Printed::InPlace;

    /** The function whose body is being resolved; null outside one. */
    Decl *_function = nullptr;

    /** Warn at each use of a C name that is not quiet (warn_c_names). */
    bool _warn_c_names;

    /**
     * Inside an impl, its struct, the generic one for a generic impl or an impl on one instance; inside a trait, the
     * trait; what `Self` names (spec 3.1, 8.6). Null elsewhere.
     */
    Symbol *_self_sym = nullptr;

    /** Inside a generic impl or an impl on one instance, the head's type arguments, which `Self` takes (spec 8.6). */
    const std::vector<Type *> *_self_type_args = nullptr;

    /** Inside an impl, the impl, whose head names what `Self` names, for NamePath::self_impl; null elsewhere. */
    const ImplDecl *_self_impl = nullptr;

    /** One block scope: its ordinary names, and its struct, union and enum tags, which C keeps apart (C23 6.2.3). */
    struct BlockScope {
        std::unordered_map<std::string, LocalRef> names;
        std::unordered_map<std::string, TagDecl *> tags;

        /** The names this block's `defer`s use, each with the line of the first `defer` using it (spec 7.12). */
        std::unordered_map<std::string, uint32_t> deferred;
    };

    /** A deferred statement being resolved: the scope depth it starts at, its line, and the names it uses from outside. */
    struct DeferredUses {
        size_t depth = 0;
        uint32_t line = 0;
        std::unordered_map<std::string, uint32_t> names;
    };

    /** The deferred statements being resolved, innermost last (spec 7.12). */
    std::vector<DeferredUses> _deferred;

    std::vector<BlockScope> _locals;
    bool _in_function = false;

    /** Resolving the first argument of std::test's mock or unmock, whose `T::m` may name a method (spec 7.9). */
    bool _names_target = false;

    /** Resolving a declaring macro call: by offset, the names of its arguments C binds to what it declares. */
    std::unordered_map<uint32_t, LocalRef> _declared_uses;
};

} // namespace

bool resolve_names(Program &program) {
    // A preprocessor line's error does not change what any name binds, so type checking still runs after one.
    for (const auto &module : program.modules) {
        find_hoisted_directives(*module);
    }

    int errors_before = error_count();

    for (const auto &module : program.modules) {
        // Only the user's own modules are checked, test files excepted (warn_c_names).
        bool warn = program.warn_c_names && module->in_source_root && !module->is_test_file;
        Resolver(*module, program, warn).run();
    }

    return error_count() == errors_before;
}

} // namespace cove
