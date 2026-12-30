// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/resolve.h"

#include <algorithm>
#include <initializer_list>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <unordered_map>

#include "parse/parser.h"
#include "sema/fixes.h"
#include "sema/lookup.h"
#include "sema/names.h"
#include "sema/tests.h"
#include "support/diag.h"
#include "support/source.h"

namespace cove {

namespace {

/** True if a block-scope name denotes a type: a tag or a typedef. */
bool is_local_type(const Binding &ref) {
    return ref.tag() != nullptr || ref.type_param() != nullptr ||
           (ref.c_name() != nullptr && ref.c_name()->kind == CKind::Typedef) ||
           (ref.decl() != nullptr && (ref.decl()->group->storage & STORAGE_TYPEDEF) != 0);
}

/**
 * The arguments of a macro call as written, `text` between its parentheses, split at each `,` outside parentheses and
 * literals, as the C preprocessor splits them (C23 6.10.5); one empty argument for empty text.
 */
std::vector<std::string> split_arguments(std::string_view text) {
    std::vector<std::string> pieces;
    const char *begin = text.data();
    int depth = 0;

    for (std::string_view token : c_tokens(text)) {
        depth += static_cast<int>(token == "(") - static_cast<int>(token == ")");

        if (depth == 0 && token == ",") {
            pieces.emplace_back(begin, token.data());
            begin = token.data() + token.size();
        }
    }

    pieces.emplace_back(begin, text.data() + text.size());

    return pieces;
}

/** Resolves the names of one module. */
class Resolver {
public:
    Resolver(Module &module, Program &program, bool warn_c_names)
        : _module(module), _program(program), _scope(module.scope), _impls(program.impls), _types(program.types),
          _warn_c_names(warn_c_names) {}

    /** Resolve the file-scope typedefs, or all else, whose names before `::` read them bound (qualifier_type). */
    void run(bool typedefs) {
        for (DeclGroup *group : _module.ast.items) {
            if (((group->storage & STORAGE_TYPEDEF) != 0) != typedefs) {
                continue;
            }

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
    struct BlockScope;

    // ---- declarations

    /**
     * Resolve one declaration group's specifiers, declarators and initializers.
     *
     * @param declares_locals - declare the declared names in the current block scope (block-level groups).
     */
    void resolve_group(DeclGroup *group, bool declares_locals) {
        group->in_body = _in_function;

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

        // A block-scope `struct X;` declares a tag of its block, unless the block has one, that a later definition in
        // it completes (C23 6.7.2.3).
        TagDecl *alone = group->base->kind == TypeKind::Tag && group->decl == nullptr ? group->base->tag : nullptr;

        if (_in_function && alone != nullptr && !alone->has_body && alone->has_name()) {
            _locals.back().tags.try_emplace(alone->name.segments[0].name, alone);
        }

        resolve_base(group->base);
        resolve_type(group->align_type);
        resolve_expr(group->align_expr);

        if (Decl *decl = group->decl; decl != nullptr) {
            resolve_derived(decl->type);
            resolve_expr(decl->bit_width);

            if (declares_locals) {
                // `extern int total;` where no local is `total` names the object that a deferred statement uses.
                if (!has_linkage(decl) || find_local(decl->name.name) != nullptr) {
                    reject_capture(decl->name);
                }

                declare_local(decl->name, decl);
            }

            Printed initializer = _printed == Printed::Constant ? Printed::Constant : Printed::InPlace;
            Printed outer = std::exchange(_printed, initializer);
            bool outer_initializer = std::exchange(_initializer, true);
            resolve_initializer(decl->init);
            _initializer = outer_initializer;
            _printed = outer;
        }
    }

    /**
     * Where the generated C prints the types of `group`, a file-scope, impl or trait group whose function or variable
     * `_declaring` holds (spec 2.4).
     */
    Printed printed_place(const DeclGroup &group) const {
        if (_declaring != nullptr && _declaring->is_constexpr_object()) {
            return Printed::Constant;
        }

        bool type_definition = (group.storage & STORAGE_TYPEDEF) != 0 ||
                               (group.decl == nullptr && group.defined_tag() != nullptr);

        if (type_definition) {
            return Printed::TypesHeader;
        }

        if (_self_sym != nullptr) {
            return _self_sym->kind == SymbolKind::Trait ? Printed::Nowhere : Printed::ImplSignature;
        }

        return (group.storage & STORAGE_STATIC) != 0 ? Printed::InPlace : Printed::ModuleHeader;
    }

    /** Resolve a file-scope or impl group, then the body of the function it defines. */
    void resolve_definitions(DeclGroup *group) {
        // A generic function's type parameters are in scope in its signature and body (spec 8.1).
        push_scope();
        Decl *decl = group->decl;

        if (decl != nullptr) {
            declare_type_params(decl->type_params);
        }

        Symbol *declared = decl != nullptr ? decl->sym : nullptr;
        bool object = declared != nullptr &&
                      (declared->kind == SymbolKind::Function || declared->kind == SymbolKind::Variable);
        _declaring = object ? declared : nullptr;
        _printed = printed_place(*group);
        resolve_group(group, false);
        _declaring = nullptr;

        if (decl != nullptr && decl->body != nullptr) {
            resolve_function_body(decl);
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

        for (Type *arg : impl.trait.type_args) {
            resolve_type(arg);
        }

        if (impl.trait.to.sym() != nullptr) {
            check_trait_arg_count(impl.trait, *impl.trait.to.sym(), impl.trait.type_args.size());
        }

        resolve_type(impl.type);  // a type-name head (spec 3.8), which the checker lowers to check its bounds (8.7)

        // A C struct or type the head names, also as `m::ctype`, is placed as any C name or tag is (spec 2.4, 2.5, 3.7,
        // 3.8), which records it for the index and unused imports.
        if (impl.target_is_tag && impl.type_sym->is_c_struct()) {
            check_c_tag(impl.target, TagKind::Struct);
        } else if (impl.target.to == Binding{} && !impl.target.segments.empty()) {  // none for `impl int`
            bind_c_name(impl.target, lookup_file_scope(impl.target, NameUse::Struct), true);
        }

        // Collection made the symbol of an instance; `Self` names its generic with the head's arguments, or for a
        // typedef of the instance, which writes none, the instance's symbol, as for `impl int` (spec 8.6).
        const SemType *type = impl.type_sym->type;
        bool instance = type != nullptr && type->kind == SemKind::Tag && !impl.target.type_args.empty();
        _self_sym = instance ? impl.target.to.sym() : impl.type_sym;
        _self_type_args = impl.target.type_args.empty() ? nullptr : &impl.target.type_args.get();
        _self_impl = &impl;

        for (DeclGroup *item : impl.items) {
            resolve_definitions(item);
        }

        _self_sym = nullptr;
        _self_type_args = nullptr;
        _self_impl = nullptr;
        pop_scope();
    }

    /** Resolve a trait's declarations, with `Self` naming the trait, its type parameters and their own (3.3, 8.7). */
    void resolve_trait(TraitDecl &trait) {
        _self_sym = trait.sym;
        push_scope();
        declare_type_params(trait.type_params);

        for (DeclGroup *item : trait.items) {
            resolve_definitions(item);
        }

        pop_scope();
        _self_sym = nullptr;
    }

    /** Resolve a function's body, its parameters declared in the scope of its outermost block (C23 6.2.1). */
    void resolve_function_body(Decl *function) {
        _in_function = true;
        _function = function;
        _printed = Printed::InPlace;
        push_scope();

        for (Param &param : function->type->params.edit()) {
            declare_local(param.name, &param);
        }

        if (function->has_va_param()) {
            Param &va_param = function->type->rare.edit().va_param;
            declare_local(va_param.name, &va_param);
        }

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
            _in_default = true;
            resolve_initializer(param.default_value);  // a default sees the parameters before it (spec 7.15)
            _in_default = false;
            declare_local(param.name, &param);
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
            note_deferred_macro({.type = type}, type->name);
            break;
        case TypeKind::Tag:
            resolve_tag(type->tag);
            break;
        case TypeKind::Typeof:
            resolve_expr(type->rare->typeof_expr);
            resolve_type(type->rare->typeof_type);
            break;
        case TypeKind::Macro: {
            resolve_value_name(type->name, true);  // a C name; its arguments are C tokens (spec 2.4)
            std::string arguments = type->rare->macro_text.substr(type->rare->macro_text.find('('));
            note_expansion_locals(type->name, arguments);
            note_deferred_macro({.type = type}, type->name);
            note_written_text(arguments);
            note_pasted_names(type->name, split_arguments(arguments.substr(1, arguments.size() - 2)));

            if (_in_function) {
                type->rare.edit().declared = make_call_names(type->rare->macro_answer, type->loc);
                bind_block_names(type->rare->macro_answer, type->rare->declared, type->loc);
            }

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
            path.to = _self_sym;
            path.rare.set(&NameDetails::self_impl, _self_impl);
            check_printed_symbol(path);

            if (_self_type_args != nullptr || (path.to.sym() != nullptr && path.to.sym()->kind == SymbolKind::Trait)) {
                check_type_arg_count(path, "Self", nullptr, path.type_args.size());
                path.type_args = _self_type_args != nullptr ? *_self_type_args : std::vector<Type *>{};
            }

            return;
        }

        if (!path.is_qualified()) {
            note_deferred_use(path.segments[0].name);

            if (const Binding *local = find_local(path.segments[0].name)) {
                if (!is_local_type(*local)) {
                    error(path.loc(), "'" + path.spelling() + "' is not a type");
                } else if (_type_arguments && local->decl() != nullptr) {
                    local->decl()->used_by_type = true;
                }

                path.to = *local;

                return;
            }
        }

        const NameMeaning found = lookup_file_scope(path, NameUse::Type);
        Symbol *sym = found.sym();

        if (sym == nullptr) {
            bind_c_name(path, found, true);

            return;
        }

        if (!sym->is_type()) {
            error(path.loc(), "'" + path.spelling() + "' is not a type");

            return;
        }

        path.to = sym;
        check_printed_symbol(path);
    }

    void resolve_tag(TagDecl *tag) {
        tag->in_body = _in_function;
        bool local_definition = _in_function && tag->has_body;

        if (tag->has_name() && local_definition) {
            const Ident &name = tag->name.segments[0];
            reject_capture(name, true);
            declare_local(name, tag);
            auto earlier = _locals.back().tags.find(name.name);

            if (earlier != _locals.back().tags.end() && !earlier->second->has_body) {
                earlier->second->completed_by = tag;
            }

            _locals.back().tags[name.name] = tag;

            // The references that declared the tag in this block name this definition (C23 6.7.2.3).
            for (TagDecl *reference : std::exchange(innermost_block().declared_tags[name.name], {})) {
                if (reference->kind == tag->kind) {
                    reference->name.to = tag;
                }
            }
        } else if (tag->has_name()) {
            resolve_tag_reference(tag);
        }

        bool collected = tag->name.to.sym() != nullptr && tag->name.to.sym()->tag_def == tag;

        if (!tag->type_params.empty() && !collected) {
            error(tag->loc, "a generic struct must be defined at file scope (spec 8.2)");
        }

        resolve_type(tag->enum_base);
        push_scope();
        _locals.back().members = true;
        declare_type_params(tag->type_params);

        if (!tag->type_params.empty()) {
            reject_nested_definitions(*tag);
        }

        for (DeclGroup *member : tag->members) {
            resolve_group(member, false);

            // A file-scope type is printed in the types header, after the module's headers.
            if (member->decl != nullptr) {
                check_written_name(member->decl->name, false, true);
            }
        }

        pop_scope();

        for (Enumerator &enumerator : tag->enumerators) {
            resolve_expr(enumerator.value);

            if (_in_function) {
                reject_capture(enumerator.name);
                declare_local(enumerator.name, &enumerator);
            }
        }
    }

    /**
     * Resolve `struct X`: a local tag, a module-level tag, the Cove type the module's generated C defines under its C
     * name where the module's C file does not define it (printed_c_tag), or (unresolved) a tag from C.
     */
    void resolve_tag_reference(TagDecl *tag) {
        NamePath &path = tag->name;

        if (!path.is_qualified()) {
            note_deferred_use(path.segments[0].name, true);

            if (TagDecl *local = find_local_tag(path.segments[0].name)) {
                path.to = local;

                return;
            }
        }

        Symbol *sym = lookup_file_scope(path, NameUse::Type).sym();
        const std::string &name = path.segments[0].name;
        bool c_tag = sym == nullptr && !path.is_qualified() && !path.reported;
        // Where the module's C file does not define the tag, a Cove type its generated C defines under that name does.
        if (Symbol *printed = c_tag ? printed_c_tag(_module, tag->kind, name) : nullptr) {
            path.to = printed;
            path.by_c_name = true;

            return;
        }

        if (sym == nullptr) {
            if (c_tag) {
                check_c_tag(path, tag->kind);
            }

            // In a function, a tag the module's C file does not declare is declared in the innermost block, unless an
            // earlier reference declared it in a block around it (C23 6.7.2.3).
            if (c_tag && _in_function && path.to.c_tag() == nullptr) {
                auto scopes = _locals | std::views::reverse;
                auto declared = [&](const BlockScope &scope) { return scope.declared_tags.contains(name); };
                auto earlier = std::ranges::find_if(scopes, declared);
                (earlier != scopes.end() ? *earlier : innermost_block()).declared_tags[name].push_back(tag);
            }

            return;
        }

        if (sym->kind != SymbolKind::Tag || sym->tag_kind != tag->kind) {
            error(path.loc(), "'" + path.spelling() + "' is not a " + std::string(tag_keyword(tag->kind)));

            return;
        }

        path.to = sym;
        check_printed_symbol(path);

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
            bool anonymous_member = defined != nullptr && member->decl == nullptr && !defined->has_name() &&
                                    defined->kind != TagKind::Enum;

            if (anonymous_member) {
                reject_nested_definitions(*defined);
            } else if (defined != nullptr) {
                error(defined->loc, "a generic struct cannot define a struct, union or enum in its body; declare it at "
                                    "file scope (spec 8.2)");
            }
        }
    }

    /** Resolve `args`, the type arguments written in one list. */
    void resolve_arguments(const std::vector<Type *> &args) {
        bool outer = std::exchange(_type_arguments, true);

        for (Type *arg : args) {
            resolve_type(arg);
        }

        _type_arguments = outer;
    }

    /**
     * Check the type arguments written after a name against the type parameters of what it names (spec 8.3), and for
     * an impl function those written after its struct against its impl's (spec 8.6).
     *
     * @param called - `path` is a call's callee, which may leave out a function's own type arguments (spec 8.3).
     */
    void resolve_type_args(NamePath &path, bool called = false) {
        // `Self`'s arguments are the impl head's own nodes, which resolve_impl resolved in the impl's scope; those
        // written after `Self::f` are the function's own (spec 8.6).
        bool is_self = path.segments[0].name == "Self";

        if (!is_self || path.is_qualified()) {
            resolve_arguments(path.type_args);
        }

        if (path.reported) {
            return;
        }

        const std::vector<TypeParam> *params = path.to.sym() != nullptr ? path.to.sym()->type_params() : nullptr;

        // `Tr::m<A>` names the trait, not the function, whose type parameters the checker counts (spec 8.7).
        if (path.to.sym() != nullptr && path.to.sym()->kind == SymbolKind::Trait) {
            return;
        }

        bool missing = params != nullptr && path.type_args.empty();
        // A name nothing binds has its own error: lookup's for `m::name`, else report_names' once the C compiler is
        // asked, which says that one C declares is not generic (spec 2.4, 2.5).
        bool unbound = path.to == Binding{} && !path.left_to_c;

        // A call may leave out its function's own type arguments, which its arguments decide (spec 8.3).
        if (missing && !(called && path.to.sym()->kind == SymbolKind::Function)) {
            report_missing_type_args(path);
        } else if (!missing && !unbound) {
            check_type_arg_count(path, path.spelling(), params, path.type_args.size());
        }

        // A generic impl's function counts the arguments before `::` against its struct's parameters, with their
        // defaults, or a family impl's own one (spec 8.2, 8.6).
        const Symbol *function = path.to.sym();
        const std::vector<TypeParam> *impl_params = function != nullptr ? function->impl_type_params() : nullptr;
        const std::vector<TypeParam> *struct_params =
            impl_params != nullptr && function->impl->type->is_generic() ? function->impl->type->type_params()
                                                                         : impl_params;

        // A typedef of an instance gave them all (resolve_impl_path).
        size_t given = path.rare->head_type_args.size() + path.rare->head_type_arg_types.size();

        if (struct_params != nullptr && given == 0) {
            const std::string &type = function->impl->type->name;
            error(path.loc(), "'" + function->name + "' is generic; write the type arguments of its struct, as in '" +
                                  type + "<" + example_args(*struct_params) + ">::" + function->name + "' (spec 8.6)");
        } else if (function != nullptr && function->impl != nullptr) {
            check_type_arg_count(path, function->impl->type->name, struct_params, given);
        }
    }

    /**
     * Report `given` type arguments written after `name` where `params` (null for something not generic) takes none, or
     * fewer than those before its defaults or more than all of them (spec 8.2, 8.3).
     */
    static void check_type_arg_count(const NamePath &path, const std::string &name,
                                     const std::vector<TypeParam> *params, size_t given) {
        if (params == nullptr && given != 0) {
            error(path.loc(), "'" + name + "' is not generic, so it takes no type arguments (spec 8.3)");
        } else if (params != nullptr && (given < required_type_args(*params) || given > params->size())) {
            error(path.loc(), "'" + name + "' takes " + expected_type_args(*params) + ", but " + std::to_string(given) +
                                  (given == 1 ? " was" : " were") + " given (spec 8.3)");
        }
    }

    /** `int, int`: an `int` per type parameter of `params` before its defaults, the arguments a message suggests. */
    static std::string example_args(const std::vector<TypeParam> &params) {
        std::string arguments = "int";

        for (size_t i = 1; i < required_type_args(params); i++) {
            arguments += ", int";
        }

        return arguments;
    }

    /** Report `path`, naming `trait`, written with as many type arguments as it has no parameters for (spec 8.3). */
    static void check_trait_arg_count(const NamePath &path, const Symbol &trait, size_t given) {
        const std::vector<TypeParam> &params = trait.trait_def->type_params;
        check_type_arg_count(path, trait.name, params.empty() ? nullptr : &params, given);
    }

    static void report_missing_type_args(const NamePath &path) {
        error(path.loc(), "'" + path.spelling() + "' is generic; write its type arguments, as in '" + path.spelling() +
                              "<" + example_args(*path.to.sym()->type_params()) + ">' (spec 8.3)");
    }

    // ---- name lookup

    /**
     * Look up a name at file scope: the module's own symbols, then selective imports, or `module::name` through a
     * module binding (spec 2.5), recording in `path` its import and whether an error is out. A bare name never refers
     * to a module. bind_c_name places what is found to be C's.
     */
    NameMeaning lookup_file_scope(NamePath &path, NameUse use) {
        bool too_long = path.segments.size() > 2;
        NameMeaning found = too_long ? meaning(_module, path.segments[0].name, "")
                                     : lookup_module_level(_module, path.segments, use);

        if (path.is_qualified() && found.import == nullptr) {
            error_unknown_module(_program, _module, path);
            found.reported = true;
        } else if (too_long) {
            report_not_module_level(path);
            found.reported = true;
        }

        path.import = found.import;
        path.reported = found.reported;

        return found;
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
        std::optional<HeadProblem> problem;
        const TypeFunctions &functions = functions_of(_impls, qualifier_type(path, {.to = head}, problem));
        bool type_has = lookup_impl_function(functions, name, _module, ImplFunctionKind::Static).any() != nullptr;
        const Decl *method =
            head != nullptr && head->kind == SymbolKind::Trait ? find_trait_function(*head->trait_def, name) : nullptr;

        if (type_has || (method != nullptr && method->has_self)) {
            const char *kind = type_has ? "type" : "trait";
            std::string hint = type_has ? "use 'Self::" + name + "' inside its impls, a typedef, or import" : "import";

            note(path.loc(), "'" + head->name + "' before '::' names the module, not the " + kind + " '" + head->name +
                                 "' (spec 2.5); " + hint + " the module with 'as'");
        }
    }

    /**
     * Place a name that file-scope lookup `found` to be C's, `name` or an `m::name` that module m passes on, by what
     * the module's C file makes of it (c_meaning, spec 2.4, 2.5); nothing for another. The first that applies decides:
     * - a type for a value or a value for a type, a macro's expansion included: a finding;
     * - what C reads there, a macro with the declaration it hides (NameDetails::c_hidden): bound to it, with a warning
     *   where an import passes another on, or the module does not see that record or, in its place, sees another;
     * - only a function-like macro, which does not expand there: a finding;
     * - the C symbol of a function or variable the generated C declares, an `[[export]]` name: bound to it;
     * - no C name at all: a finding, which the C compiler settles where the name is (report_names).
     * One starting with `__` that the module does not list is left to C, a macro clang predefines too.
     *
     * @param expanded - `(` follows the name, so a function-like macro expands (spec 2.4).
     */
    void bind_c_name(NamePath &path, const NameMeaning &found, bool as_type, bool expanded = false) {
        const CMeaning *c = found.c;

        if (c == nullptr) {
            return;
        }

        // What a warning needs from the name as written, before it is shown as C's (warn_c_names).
        Loc loc = path.loc();
        std::string spelling = path.spelling();
        const Module *through = path.is_qualified() ? path.import->module() : nullptr;
        const std::string &name = path.segments.back().name;
        path.from_c = true;
        _module.written_names.insert(name);  // a C name prints as C spells it

        const CName *used = c->used(as_type, expanded);
        bool macro = used != nullptr && used->kind == CKind::Macro;
        bool wrong = macro ? used->names_type != as_type
                           : used == nullptr && (as_type ? c->value : c->type).name != nullptr;
        bool reserved = is_reserved_c_name(name);
        path.to = c->visible ? used : nullptr;
        path.rare.set(&NameDetails::c_hidden, macro ? (as_type ? c->type : c->value).name : nullptr);

        if (path.to.c_name() != nullptr && path.to.c_name()->kind == CKind::Macro) {
            note_unseen_paste(path, *path.to.c_name());
            warn_unknown_definition(path, *path.to.c_name());
        }

        if (through != nullptr && path.to.c_name() != nullptr && path.to.c_name()->kind != CKind::Macro) {
            check_printed_name(loc, spelling, name);  // `m::name` prints bare, as C spells it
        } else if (through != nullptr) {
            note_deferred_use(name);
        }

        if (path.to.c_name() != nullptr && _warn_c_names && !is_quiet_c_name(through, name)) {
            warning(loc, "'" + spelling + "' is a C name, not a Cove declaration (warn_c_names)");
        }

        if (wrong && (c->visible || !reserved)) {
            add_finding(path, as_type, NameProblem::WrongKind, {}, expanded);
        } else if (used != nullptr && c->visible && (passed_other(_module, path, as_type, expanded) ||
                                                     c->replaced_name(as_type, expanded) != nullptr)) {
            add_finding(path, as_type, NameProblem::Replaced, {}, expanded);
        } else if (used != nullptr && c->visible && c->reads(as_type, expanded).seen) {
            return;
        } else if (used != nullptr && c->in_file && !reserved) {
            path.to = used;
            add_finding(path, as_type, NameProblem::NotVisible, {}, expanded);
        } else if (c->macro.name != nullptr && (c->visible || (c->in_file && !reserved))) {
            add_finding(path, as_type, NameProblem::Unexpanded, {}, expanded);
        } else if (Symbol *exported = c->in_file ? nullptr : exported_c_symbol(_module, name)) {
            bind_export_name(path, *exported, as_type);
        } else if (!c->in_file && (!reserved || c->macro.name == nullptr)) {
            add_finding(path, as_type, NameProblem::Unknown, {}, expanded);
            add_near(_module.name_findings.back());
        } else {
            path.left_to_c = true;
        }
    }

    /** True if `call`, a declaring macro call statement or null, declares `name`. */
    static bool declares(const Stmt *call, const std::string &name) {
        return call != nullptr && std::ranges::any_of(call->rare->macro_answer->declares,
                                                      [&](const auto &declared) { return declared.name == name; });
    }

    /**
     * Note for pending defers that the generated C prints a name written `spelling` at `loc` as `name`, and report it
     * where that C would read a local of that name, or for a `tag` a block's (spec 2.5). A default prints as its value,
     * and a type argument as part of a copy's name; a local with linkage is the same C object. So too in an argument of
     * a macro call that declares `name`, wherever its expansion reads the argument.
     */
    void check_printed_name(const Loc &loc, const std::string &spelling, const std::string &name, bool tag = false) {
        note_deferred_use(name, tag);
        const TagDecl *hiding_tag = tag ? find_local_tag(name) : nullptr;
        const Binding *local = tag ? nullptr : find_local(name);
        bool printed = local != nullptr && (is_ordinary(*local) || local->c_name() != nullptr);
        bool hides = hiding_tag != nullptr || (printed && !has_linkage(*local));
        bool declared = !tag && declares(_declaring_call, name);

        if ((!hides && !declared) || _in_default || _type_arguments || _printed == Printed::Nowhere) {
            return;
        }

        uint32_t line = hiding_tag != nullptr ? hiding_tag->loc.line() : hides ? declared_line(*local) : 0;
        error(loc, declared ? "'" + spelling + "' names the C name '" + name + "', but this call declares a '" + name +
                                  "', which the generated C may read instead: rename the declared one (spec 2.5)"
                            : hidden_c_name_message(spelling, name, line));
    }

    /**
     * check_printed_name for the symbol `path` is bound to, whose `[[export]]` name alone a local may have: any other C
     * name holds `__` (spec 3.6), as a generic's copies' do, and that of the header copy a call of an `inline` one calls.
     */
    void check_printed_symbol(const NamePath &path) {
        const Symbol *sym = path.to.sym();

        bool copy = sym != nullptr && _callee != nullptr && &_callee->name == &path && sym->is_exported_inline();

        if (sym != nullptr && !copy && !sym->is_generic() && sym->c_name.find("__") == std::string::npos) {
            check_printed_name(path.loc(), path.spelling(), sym->c_name, sym->kind == SymbolKind::Tag);
        }
    }

    /**
     * For `path`, a name bound to `macro`, note the first macro its expansion reaches, not by a call of its own, whose
     * `##` pastes an argument (pastes_arguments), which only that expansion gives (spec 8.5): on the function being
     * resolved, whose copies warn (Checker::warn_unseen_paste), and with a warning here when Cove prints the name into
     * a header other modules include.
     */
    void note_unseen_paste(const NamePath &path, const CName &macro) {
        const std::string &via = path.segments.back().name;
        const std::set<std::string> names = names_through(_module, via);
        auto pasting = std::ranges::find_if(names, [&](const std::string &name) {
            const CName *reached = c_meaning(_module, name).macro.name;

            return reached != nullptr && reached != &macro && pastes_arguments(*reached);
        });

        if (pasting != names.end() && printed_in_header()) {
            header_warning(path.loc(), "Cove cannot tell which names '" + *pasting + "' forms with '##' in the " +
                                           "expansion of '" + via + "', so a macro of an importing module's C " +
                                           "file spelled so may reach this declaration in the header it includes " +
                                           "(spec 8.5)");
        }

        if (pasting != names.end() && _function != nullptr && _function->rare->unseen_paste.name.empty()) {
            _function->rare.edit().unseen_paste = Ident{*pasting, path.loc()};
            _function->rare.edit().unseen_paste_via = via;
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
            header_warning(path.loc(), unknown_shape_message(path.segments.back().name, consequence));
        }
    }

    /** True where Cove prints the text being resolved into a header that other modules include (spec 2.4). */
    bool printed_in_header() const {
        return _printed == Printed::ModuleHeader || _printed == Printed::ImplSignature ||
               _printed == Printed::TypesHeader || _printed == Printed::Constant;
    }

    /** Warn at `loc` now, or, in a constant, once place_constants puts it in the types header (Printed::Constant). */
    void header_warning(const Loc &loc, const std::string &text) {
        if (_printed == Printed::Constant) {
            _program.placed_diagnostics.emplace_back(_declaring, false, Diagnostic{Severity::Warning, loc, text});
        } else {
            warning(loc, text);
        }
    }

    /** Bind the C symbol of `exported` to it, checked as its Cove name is (spec 2.4 rule 4), or report it as a type. */
    static void bind_export_name(NamePath &path, Symbol &exported, bool as_type) {
        if (as_type) {
            error(path.loc(), "'" + path.spelling() + "' is not a type");

            return;
        }

        path.to = &exported;
        path.by_c_name = true;
    }

    /** Record a finding of `problem` for `path`, which report_names reports; `tag` for `struct X` and its kin. */
    void add_finding(const NamePath &path, bool as_type, NameProblem problem, std::optional<TagKind> tag = {},
                     bool called = false) {
        _module.name_findings.push_back({.path = &path,
                                         .as_type = as_type,
                                         .problem = problem,
                                         .is_tag = tag.has_value(),
                                         .tag_kind = tag.value_or(TagKind::Struct),
                                         .called = called,
                                         .use = as_type ? NameUse::Type : use_of(path)});
    }

    /**
     * Place `struct X`, `union X` or `enum X` that no Cove declaration or local names (spec 2.4), binding it to the tag
     * the module's C file means (Binding::c_tag): a visible tag, as the header declares it; one the module's C file
     * declares but does not make visible, with a warning, or none when its name starts with `__`; one only other
     * modules' C files declare, an error, since this module's C would name another, incomplete struct; one no header
     * declares keeps C's meaning. Neither finding is recorded for a generated C name (generated_c_name), which the
     * generated C may define.
     */
    void check_c_tag(NamePath &path, TagKind kind) {
        std::string key = c_tag_key(kind, path.segments[0].name);
        const CMeaning &found = c_meaning(_module, key);
        path.to = found.tag_info;
        std::optional<NameProblem> problem;

        if (found.visible) {
            return;
        }

        if (found.in_file) {
            problem = is_reserved_c_name(key) ? std::nullopt : std::optional(NameProblem::NotVisible);
        } else if (declared_in_some_c_file(key)) {
            problem = NameProblem::NotInCFile;
        }

        if (problem && !generated_c_name(_program, path.segments[0].name)) {
            add_finding(path, true, *problem, kind);
        }
    }

    /** True if some module's C file declares the tag `key`, `struct tm`. */
    bool declared_in_some_c_file(const std::string &key) const {
        return std::ranges::any_of(_program.c_parts | std::views::values,
                                   [&](const CDeclarations &names) { return names.has(key); });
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

    /** @param expanded - `(` follows the name, so a function-like macro expands (spec 2.4). */
    void resolve_value_name(NamePath &path, bool expanded) {
        // Before the function is looked up, which reads them; `Self`'s are the impl head's own (resolve_type_args).
        if (path.segments[0].name != "Self") {
            resolve_arguments(path.rare->head_type_args);
        }

        // A name not yet typed after `::`, which the parser reported (parse_name_path): left unbound, with no finding,
        // but with what its head names, for the editor.
        if (path.segments.back().name.empty()) {
            record_unfinished_head(path);

            return;
        }

        if (!path.is_qualified()) {
            note_deferred_use(path.segments[0].name);

            if (const Binding *local = find_local(path.segments[0].name)) {
                if (is_local_type(*local)) {
                    error(path.loc(), "'" + path.spelling() + "' is a type, not a value");
                }

                // A name a macro call statement declares is C's, printed as written (spec 2.4).
                path.to = *local;

                return;
            }
        }

        if (path.is_qualified() && resolve_impl_path(path)) {
            return;
        }

        const NameMeaning found = lookup_file_scope(path, use_of(path));
        Symbol *sym = found.sym();

        if (sym == nullptr) {
            bind_c_name(path, found, false, expanded);

            if (path.reported && path.is_qualified()) {
                note_hidden_by_module(path);
            }

            note_expansion_locals(path);

            return;
        }

        if (sym->is_type() || sym->kind == SymbolKind::Trait) {
            error(path.loc(), "'" + path.spelling() + "' is a " + (sym->is_type() ? "type" : "trait") + ", not a value");

            return;
        }

        path.to = sym;
    }

    // ---- impl functions (spec 3.4)

    /**
     * Resolve the impl forms of a qualified value name (spec 3.4): `T::f`, `T::Tr::f` and `Tr::m`, where `T` and `Tr`
     * may be module-qualified and `T` may be `Self`, a struct, or a Cove or C typedef of any type an impl can be on
     * (spec 3.7, 3.8), recording what `T` and `Tr` name as written in its qualifiers; a typedef of an instance
     * passes its type arguments as `Self` passes its impl's (spec 8.6). Returns false for a plain `module::name`, which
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
        const Qualifier named = is_self ? Qualifier{} : read_head(path, head_length);
        Symbol *head = is_self ? _self_sym : named.to.sym();
        std::vector<Qualifier> &qualifiers = path.rare.edit().qualifiers;
        qualifiers.assign(segments.size() - 1, {});
        qualifiers[head_length - 1] = named;

        if (rest.size() > 1) {  // `Tr` or `n::Tr` of `T::Tr::f`, looked up at file scope as the head is
            const ImportBinding *&import = qualifiers[head_length].import;
            import = meaning(_module, rest[0].name, "").import;
            import = import != nullptr ? import : meaning(_module, "", rest[0].name).import;
        }

        // A typedef, of a block, of Cove or of C, names the impls of its type (spec 3.4), mock's `T::m` too (spec 7.9).
        bool is_struct = head != nullptr && head->kind == SymbolKind::Tag && head->tag_kind == TagKind::Struct;
        bool is_typedef = named.to.decl() != nullptr || named.to.c_name() != nullptr ||
                          (head != nullptr && head->kind == SymbolKind::Typedef);

        if (is_self) {
            path.rare.edit().self_impl = _self_impl;
            check_type_arg_count(path, "Self", nullptr, path.rare->head_type_args.size());
            path.rare.edit().head_type_args = _self_type_args != nullptr ? *_self_type_args : std::vector<Type *>{};
        }

        if (is_typedef && !path.rare->head_type_args.empty()) {
            // Once, resolving no further (spec 8.3).
            check_type_arg_count(path, segments[head_length - 1].name, nullptr, path.rare->head_type_args.size());
        } else if (is_typedef || named.to.tag() != nullptr || is_struct) {
            resolve_type_path(path, named, rest);
        } else if (head == nullptr) {
            if (!path.reported) {
                report_unknown_head(path);
            }
        } else if (head->kind == SymbolKind::Trait) {
            resolve_trait_method_path(path, *head, rest);
        } else {
            error(path.loc(), "'" + head->name + "' in '" + path.spelling() + "' is not a struct or trait (spec 3.4)");
        }

        return true;
    }

    /**
     * What the first `length` segments of `path`, which stand before `::`, name (spec 3.4): a type of a block, a C
     * typedef, else a declaration at file scope, recording in `path` its import and whether an error is out.
     */
    Qualifier read_head(NamePath &path, size_t length) const {
        std::span<const Ident> head = std::span(path.segments).first(length);

        if (const Binding *local = length == 1 ? find_local(head[0].name, true) : nullptr) {
            if (local->decl() != nullptr) {
                local->decl()->used_by_type = true;
            }

            return {.to = *local};
        }

        const NameMeaning found = lookup_module_level(_module, head, NameUse::Head);
        const CName *type = found.c_type();
        path.import = found.import;
        path.reported = found.reported;

        if (Symbol *sym = found.sym()) {
            return {.to = sym};
        }

        return {.to = type != nullptr && type->kind == CKind::Typedef ? type : nullptr};
    }

    /**
     * In `T::` with no name typed after it yet, record what `T` names, as resolve_impl_path: `Self` its impl; and the
     * type it names (qualifier_type).
     */
    void record_unfinished_head(NamePath &path) {
        bool is_self = path.segments[0].name == "Self";
        size_t head_length = is_self ? 1 : reference_length(_module, path.segments);
        path.rare.set(&NameDetails::self_impl, is_self ? _self_impl : nullptr);

        if (head_length >= path.segments.size()) {  // `m::`
            path.import = meaning(_module, path.segments[0].name, "").import;

            return;
        }

        std::optional<HeadProblem> problem;
        std::vector<Qualifier> &qualifiers = path.rare.edit().qualifiers;
        qualifiers.assign(path.segments.size() - 1, {});
        Qualifier &qualifier = qualifiers[head_length - 1];
        qualifier = is_self ? Qualifier{} : read_head(path, head_length);
        qualifier.type = qualifier_type(path, qualifier, problem);
    }

    /**
     * Explain a qualified name whose head, `x` or `m::x`, is neither a module-level struct or trait nor a module: a
     * local or a C name, by what it names; else an unknown module.
     */
    void report_unknown_head(const NamePath &path) const {
        const std::string &first = path.segments[path.import != nullptr ? 1 : 0].name;
        std::string in = "'" + first + "' in '" + path.spelling() + "'";

        if (path.import == nullptr && find_local(first) != nullptr) {
            error(path.loc(), in + " is not a struct, trait or module");
        } else if (c_meaning(_module, first).visible) {
            error(path.loc(), in + " is a C name, not a struct, trait or module");
        } else {
            error_unknown_module(_program, _module, path);
        }
    }

    /**
     * The type `T` names in `T::f`, `named` being what resolution found it to name (Qualifier::type): for `Self`, the
     * type its impl is on; for a typedef, its type; for a generic struct, the instance its arguments give, else, as
     * while `Box::` is typed, its own type, which reaches the generic's functions; else the struct's type. Null if it
     * names none. Where the type or an argument cannot be read, the cause is in `problem`.
     */
    const SemType *qualifier_type(const NamePath &path, const Qualifier &named,
                                  std::optional<HeadProblem> &problem) const {
        if (path.segments[0].name == "Self" && _self_impl != nullptr) {
            return _self_impl->type_sym != nullptr ? impl_type(_types, *_self_impl) : nullptr;
        }

        if (const CName *c = named.to.c_name()) {
            // As the type a macro call declares, which only the checker asks libclang about.
            if (is_unknown(c->type)) {
                problem = {path.loc(), "cannot be told" + (c->type->reason.empty() ? "" : ": " + c->type->reason)};
            }

            return c->type;
        }

        const Symbol *sym = named.to.sym();

        if (sym != nullptr ? !sym->is_type() : !named.to.is_local()) {
            return nullptr;
        }

        bool generic = sym != nullptr && sym->kind == SymbolKind::Tag && sym->is_generic();
        NamePath head;
        head.segments = {path.segments[reference_length(_module, path.segments) - 1]};
        head.to = named.to;
        head.type_args = path.rare->head_type_args;
        const SemType *type = bound_type(_module, head, _types, problem.emplace());

        if (type != nullptr || (generic && head.type_args.empty())) {
            problem.reset();
        }

        return type == nullptr && generic ? owner_type(_types, *sym) : type;
    }

    /**
     * `T::f` or `T::Tr::f`, `named` being what `T` names (spec 3.4): a function of that type (qualifier_type,
     * functions_of), an instance's generic's and a C struct's declaration's included (spec 2.4, 8.6). A function of an
     * instance's own impls takes no type arguments of the struct; a generic impl's takes those the type gives it, as
     * through a typedef or `Self`. Where the type or an argument cannot be read, that is an error unless the function
     * is sure.
     */
    void resolve_type_path(NamePath &path, const Qualifier &named, std::span<const Ident> rest) {
        std::optional<HeadProblem> problem;
        const SemType *type = qualifier_type(path, named, problem);
        path.rare.edit().qualifiers[path.segments.size() - rest.size() - 1].type = type;
        const TypeFunctions &functions = functions_of(_impls, type);

        // Without the arguments, only what the generic's impls give every instance is sure (spec 8.6): an inherent
        // function or, in `T::Tr::f`, one of `Tr`. An impl on one instance that hides it is found with the copy
        // (copied_function).
        const Symbol *trait = problem.has_value() && rest.size() > 1
                                  ? lookup_module_level(_module, rest.first(rest.size() - 1), NameUse::Trait).sym()
                                  : nullptr;
        auto sure = [&](const Symbol *function) {
            return function->name == rest.back().name && function->impl->trait == trait;
        };

        if (problem.has_value() && std::ranges::none_of(functions.every_function(), sure)) {
            // An empty `why` is a cause reported already.
            if (!problem->why.empty()) {
                error(path.loc(), "'" + path.spelling() + "' cannot be resolved: the type before '::' " + problem->why +
                                      " (spec 3.4)");
            }

            return;
        }

        if (rest.size() == 1) {
            resolve_type_function(path, type, functions, rest[0].name);
        } else {
            resolve_trait_function_of_type(path, functions, rest);
        }

        // `T` names a generic struct or one of its instances (spec 8.6).
        bool generic = type != nullptr && type->kind == SemKind::Tag && type->tag->sym != nullptr &&
                       type->tag->sym->is_generic();

        if (generic && path.to.sym() != nullptr && path.to.sym()->impl_type_params() == nullptr) {
            path.rare.edit().head_type_args.clear();
            path.rare.edit().head_type_arg_types.clear();
        } else if (path.to.sym() != nullptr && path.to.sym()->impl != nullptr && path.rare->head_type_args.empty()) {
            path.rare.set(&NameDetails::head_type_arg_types, owner_arguments(*path.to.sym()->impl, type));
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
    void resolve_type_function(NamePath &path, const SemType *type, const TypeFunctions &functions,
                               const std::string &name) {
        ImplLookup found = lookup_impl_function(functions, name, _module, ImplFunctionKind::Static);

        if (_names_target && found.outcome == ImplLookup::Outcome::NotFound) {
            found = lookup_impl_function(functions, name, _module, ImplFunctionKind::Method);
        }

        switch (found.outcome) {
        case ImplLookup::Outcome::Found:
            path.to = found.function;
            break;
        case ImplLookup::Outcome::Ambiguous:
            report_ambiguous_static(path, name, found.candidates);
            break;
        case ImplLookup::Outcome::NotFound:
            report_no_static_function(path, type, functions, name);
            break;
        }
    }

    /** `T::f` found no static function: explain a method of that name, else report it missing (spec 3.1, 3.5). */
    void report_no_static_function(const NamePath &path, const SemType *type, const TypeFunctions &functions,
                                   const std::string &name) const {
        ImplLookup methods = lookup_impl_function(functions, name, _module, ImplFunctionKind::Method);
        const Symbol *method = methods.any();

        if (method != nullptr && trait_declares_static(*method)) {
            report_static_in_trait(path, name, *method->impl->trait);
        } else if (method != nullptr) {
            error(path.loc(), "'" + name + "' is a method of '" + written_type(path, 1) + "', not a static function; "
                              "call it on a value, as in 'x." + name + "()' (spec 3.4)");
        } else {
            std::vector<std::string> modules = missing_impl_modules(
                _program, _module, {{type, ImplFunctionKind::Static}, {type, ImplFunctionKind::Method}}, name);
            std::string kind = _names_target ? "method or static function" : "static function";
            error_out_of_scope(_module, path.loc(), "'" + written_type(path, 1) + "' has no " + kind + " named '" +
                                                        name + "'", name, modules);

            if (modules.empty()) {
                suggest_spelling(_module, path.segments.back(), {}, [&](const std::string &meant) {
                    return lookup_impl_function(functions, meant, _module, ImplFunctionKind::Static).function != nullptr;
                });
            }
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

    /** `T::Tr::f`: static function `f` of `Tr` that `functions`, those of `T`'s type, give (spec 3.4, 8.6). */
    void resolve_trait_function_of_type(NamePath &path, const TypeFunctions &functions, std::span<const Ident> rest) {
        size_t trait_length = reference_length(_module, rest);

        if (trait_length + 1 != rest.size()) {
            report_not_module_level(path);

            return;
        }

        Symbol *trait = lookup_trait(_program, _module, rest.first(trait_length), path.loc()).sym();
        const std::string &name = rest.back().name;

        if (trait == nullptr) {
            return;
        }

        path.rare.edit().qualifiers[path.segments.size() - 2].to = trait;

        const TraitFunctions *implemented = functions.implemented(*trait);
        const ImplInfo *scope = implemented != nullptr ? implemented->scope_of(name) : nullptr;

        if (scope == nullptr || !impl_in_scope(_module, *scope->module)) {
            error_out_of_scope(_module, path.loc(),
                               "'" + written_type(path, rest.size()) + "' does not implement trait '" + trait->name +
                                   "'" + operator_only(functions, trait), name,
                               scope != nullptr ? std::vector{scope->module->name} : std::vector<std::string>{});

            return;
        }

        bind_trait_function(path, *implemented, name);
    }

    /**
     * Bind `T::Tr::f` to the static function `name` of `implemented`, which this file can see (spec 3.4), or as mock's
     * target to a method (spec 7.9).
     */
    void bind_trait_function(NamePath &path, const TraitFunctions &implemented, const std::string &name) const {
        const ImplInfo &impl = *implemented.impl;
        const Symbol &trait = *impl.trait;
        const Decl *declared = find_trait_function(*trait.trait_def, name);
        auto it = implemented.functions.find(name);

        // The trait's declaration decides whether the name exists and is static (spec 3.3); an impl that disagrees
        // fails conformance, which resolution errors would otherwise hide.
        if (declared == nullptr) {
            error(path.loc(), "trait '" + trait.name + "' has no function named '" + name + "'");
        } else if (declared->has_self && !_names_target) {
            error(path.loc(), "'" + name + "' is a method; call it as '" + trait.name + "::" + name + "(p)' (spec 3.4)");
        } else if (it == implemented.functions.end()) {
            error(path.loc(), "impl of trait '" + trait.name + "' for '" + impl.type->name + "' is missing '" + name +
                                  "' (spec 3.3)");
        } else if (it->second->decl->has_self && !declared->has_self) {
            report_static_in_trait(path, name, trait);
        } else {
            path.to = it->second;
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
    void resolve_trait_method_path(NamePath &path, Symbol &trait, std::span<const Ident> rest) const {
        if (rest.size() != 1) {
            report_not_module_level(path);

            return;
        }

        const std::string &name = rest[0].name;
        const Decl *function = find_trait_function(*trait.trait_def, name);

        if (function == nullptr) {
            error(path.loc(), "trait '" + trait.name + "' has no function named '" + name + "'");
            suggest_spelling(_module, rest[0], {}, [&](const std::string &meant) {
                const Decl *found = find_trait_function(*trait.trait_def, meant);

                return found != nullptr && found->has_self;
            });
        } else if (!function->has_self) {
            error(path.loc(), "'" + name + "' is a static function of trait '" + trait.name + "'; call it through a "
                              "type, as in 'T::" + trait.name + "::" + name + "()' (spec 3.4)");
        } else {
            path.to = &trait;
        }

        if (!path.rare->head_type_args.empty()) {
            check_trait_arg_count(path, trait, path.rare->head_type_args.size());
        }
    }

    // ---- scopes

    void push_scope() {
        _locals.emplace_back();
    }

    /**
     * Declare each type parameter in the current scope, naming itself, and resolve its bounds, one per trait (spec 8,
     * 8.7), then, once every parameter is declared, its bounds' type arguments and its default (spec 8.2), whose names
     * the index records.
     */
    void declare_type_params(std::span<TypeParam> params) {
        for (TypeParam &param : params) {
            declare_local(param.name, &param);

            for (NamePath &bound : param.bounds) {
                bind_trait_path(_program, _module, bound);
                auto same_trait = [&](const NamePath &earlier) { return earlier.to.sym() == bound.to.sym(); };

                if (bound.to.sym() != nullptr && std::any_of(param.bounds.data(), &bound, same_trait)) {
                    error(bound.loc(), "type parameter '" + param.name.name + "' names trait '" + bound.to.sym()->name +
                                           "' in two bounds (spec 8.7)");
                }
            }
        }

        for (TypeParam &param : params) {
            for (NamePath &bound : param.bounds) {
                for (Type *arg : bound.type_args) {
                    resolve_type(arg);
                }

                if (bound.to.sym() != nullptr) {
                    check_trait_arg_count(bound, *bound.to.sym(), bound.type_args.size());
                }
            }

            resolve_type(param.default_type);
        }
    }

    void pop_scope() {
        for (HidingLocal *hiding : _locals.back().hiding) {
            hiding->end = _last_offset;
        }

        _locals.pop_back();
    }

    /** Note that `name`, declared in `scope` as `ref`, hides the C name of an exported method, if it does (spec 2.5). */
    void note_hiding(BlockScope &scope, const Ident &name, const Binding &ref) {
        if (_program.exported_methods.contains(name.name) && !has_linkage(ref)) {
            scope.hiding.push_back(&_module.hiding_locals.emplace_back(name));
        }
    }

    /** Declare a block-scope name. */
    void declare_local(const Ident &name, Binding ref) {
        if (name.name.empty()) {
            return;
        }

        // A declarator `name(…)`, of a parameter or a block-scope function, prints `(` after the name.
        const Type *type = ref.written_type();

        if (ref.type_param() == nullptr && ref.c_name() == nullptr) {
            check_written_name(name, type != nullptr && type->kind == TypeKind::Function, false);
        }

        note_hiding(_locals.back(), name, ref);
        auto [earlier, added] = _locals.back().names.try_emplace(name.name, ref);

        // On a clash the first binding stays; any other later declaration binds the name, as in C.
        if (!added && redeclares(earlier->second, ref)) {
            bool param = earlier->second.param() != nullptr;
            std::string what = param ? "a parameter of this function" : "declared in this block";
            error(name.loc, "'" + name.name + "' is already " + what + ", on line " +
                                std::to_string(declared_line(earlier->second)) + " (C23 6.7.1)");
        } else if (!added) {
            earlier->second = ref;
        }
    }

    /** The line of the declaration `ref` names, ordinary (is_ordinary) or a macro call statement's. */
    static uint32_t declared_line(const Binding &ref) {
        return ref.decl() != nullptr         ? ref.decl()->name.loc.line()
               : ref.param() != nullptr      ? ref.param()->name.loc.line()
               : ref.enumerator() != nullptr ? ref.enumerator()->name.loc.line()
               : ref.c_name() != nullptr     ? ref.c_name()->line
                                             : 0;
    }

    /**
     * True for a declaration of an ordinary identifier (C23 6.2.3) that Cove prints: a variable, function, typedef,
     * parameter or enumeration constant; false for a tag, and for a type parameter, which prints as its argument.
     */
    static bool is_ordinary(const Binding &ref) {
        return ref.decl() != nullptr || ref.param() != nullptr || ref.enumerator() != nullptr;
    }

    /** True for a declaration with linkage (C23 6.2.2): an `extern`'s, or a function's, also one a macro declares. */
    static bool has_linkage(const Binding &ref) {
        bool function = ref.decl() != nullptr && ref.decl()->type->kind == TypeKind::Function;

        return (storage_of(ref) & STORAGE_EXTERN) != 0 || (function && (storage_of(ref) & STORAGE_TYPEDEF) == 0) ||
               (ref.c_name() != nullptr && ref.c_name()->linked);
    }

    /** The storage classes a local's declaration is written with. */
    static uint8_t storage_of(const Binding &ref) {
        return ref.decl() != nullptr ? ref.decl()->group->storage : 0;
    }

    /**
     * Whether two declarations of one name in one block break C23 6.7.1's constraint: both are ordinary identifiers,
     * and not both declarations with linkage, nor both typedefs, which C allows when they name the same type and the C
     * compiler judges. A function's parameters and its body's outermost block are one block (C23 6.2.1).
     */
    static bool redeclares(const Binding &earlier, const Binding &later) {
        bool typedefs = (storage_of(earlier) & storage_of(later) & STORAGE_TYPEDEF) != 0;

        return is_ordinary(earlier) && is_ordinary(later) && !(has_linkage(earlier) && has_linkage(later)) && !typedefs;
    }

    /**
     * Record a finding for `name`, which the module prints as written where `_printed` says (spec 2.4): a local,
     * parameter, label or `field` that a macro of the module's C file replaces there, a function-like one where the
     * name is `called`.
     */
    void check_written_name(const Ident &name, bool called, bool field) {
        _module.written_names.insert(name.name);
        const CName *in_effect = c_meaning(_module, name.name).macro.name;

        if (in_effect != nullptr && in_effect->shape_unknown && _printed != Printed::Nowhere) {
            warning(name.loc, unknown_shape_message(name.name, "it cannot tell whether '" + name.name +
                                                                   "' replaces this name"));

            return;
        }

        if (const CName *macro = _printed != Printed::Nowhere ? c_meaning(_module, name.name).expands(called) : nullptr) {
            _module.name_findings.push_back({.problem = NameProblem::MacroReplacesName,
                                             .local = name,
                                             .macro = macro,
                                             .field = field,
                                             .called = called && macro->function_like});
        }
    }

    /** What `name` names in the innermost block that declares it, or, if `types_only`, declares it as a type. */
    const Binding *find_local(const std::string &name, bool types_only = false) const {
        for (auto scope = _locals.rbegin(); scope != _locals.rend(); ++scope) {
            auto it = scope->names.find(name);

            if (it != scope->names.end() && (!types_only || is_local_type(it->second))) {
                return &it->second;
            }
        }

        return nullptr;
    }

    /** What `path`, a name in an expression, is used as. */
    NameUse use_of(const NamePath &path) const {
        auto is_all_of = [&](const Expr *expr) { return expr != nullptr && &path == &strip_parens(expr)->name; };

        return is_all_of(_callee) ? NameUse::Callee : is_all_of(_sizeof_operand) ? NameUse::Value : NameUse::Read;
    }

    /** Fill NameFinding::near; a variable has no value yet in its own declaration, so it cannot stand there. */
    void add_near(NameFinding &finding) const {
        const Ident &name = finding.path->segments.back();

        for (const std::string &local : _locals | std::views::transform(&BlockScope::names) | std::views::join |
                                            std::views::keys) {
            if (is_misspelling(name.name, local)) {
                const Binding &ref = *find_local(local);
                const Decl *decl = _sizeof_operand == nullptr ? ref.decl() : nullptr;
                const Initializer *init = decl != nullptr ? decl->init : nullptr;
                bool right_kind = finding.use == NameUse::Value || is_local_type(ref) == finding.as_type;
                bool has_value = init == nullptr || name.loc.offset >= init->end;
                finding.near[local] = right_kind && has_value ? ref : Binding{};
            }
        }

        if (_declaring != nullptr && _declaring->kind == SymbolKind::Variable && _sizeof_operand == nullptr) {
            finding.near.emplace(_declaring->name, Binding{});
        }
    }

    /** The innermost scope that is a block, as a member list's tags belong to the block around it (C23 6.7.2.3). */
    BlockScope &innermost_block() {
        return *std::ranges::find(_locals | std::views::reverse, false, &BlockScope::members);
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

    /** Resolve `defer statement`, then record the names and macros it uses on the block that holds it. */
    void resolve_defer(Stmt *stmt) {
        _deferred.push_back({.depth = _locals.size(), .line = stmt->loc.line(), .names = {}, .macros = {.stmt = stmt}});
        resolve_stmt(stmt->body);
        BlockScope &block = _locals.back();
        block.deferred.merge(_deferred.back().names);  // the first defer to use a name keeps it

        MacroDefer &macros = _deferred.back().macros;

        if (!macros.uses.empty() || !_program.exported_methods.empty()) {
            block.macro_defers.push_back(&_module.macro_defers.emplace_back(std::move(macros)));
        }

        _deferred.pop_back();
    }

    /** Note a use of `name`, or of the `tag` `struct name`, by each deferred statement being resolved without its own. */
    void note_deferred_use(const std::string &name, bool tag = false) {
        for (DeferredUses &uses : _deferred) {
            auto declares = [&](const BlockScope &scope) {
                return tag ? scope.tags.contains(name) : scope.names.contains(name);
            };

            if (!std::ranges::any_of(std::span(_locals).subspan(uses.depth), declares)) {
                uses.names.try_emplace((tag ? "struct " : "") + name, uses.line);
            }
        }
    }

    /** Record `use` on each deferred statement being resolved, if `name` is a macro it expands. */
    void note_deferred_macro(const ExpandedUse &use, const NamePath &name) {
        if (name.to.c_name() != nullptr && name.to.c_name()->kind == CKind::Macro) {
            std::ranges::for_each(_deferred, [&](DeferredUses &uses) { uses.macros.uses.push_back(use); });
        }
    }

    /**
     * Report a block-scope declaration of a name, or a `tag`, a pending `defer` uses, whose copies would see it, and
     * record it for those whose macros may, as the checker knows (Checker::check_captures).
     */
    void reject_capture(const Ident &name, bool tag = false) {
        size_t outermost = _deferred.empty() ? 0 : _deferred.back().depth;
        const uint32_t *line = nullptr;

        for (size_t i = _locals.size(); i > outermost; i--) {
            const BlockScope &scope = _locals[i - 1];
            auto it = scope.deferred.find(name.name);
            it = tag && it == scope.deferred.end() ? scope.deferred.find("struct " + name.name) : it;
            line = line == nullptr && it != scope.deferred.end() ? &it->second : line;

            for (MacroDefer *macros : scope.macro_defers) {
                macros->later.emplace_back(name, tag);
            }
        }

        if (line != nullptr) {
            error(name.loc, capture_message(name.name, *line));
        }
    }

    // ---- expressions and statements

    /** Record the function or variable `path` names in the declaration resolved, and a constant's first object. */
    void note_declaration_use(const NamePath &path) {
        Symbol *sym = path.to.sym();

        if (_declaring == nullptr || sym == nullptr ||
            (sym->kind != SymbolKind::Function && sym->kind != SymbolKind::Variable)) {
            return;
        }

        _declaring->declaration_uses.push_back({sym, _initializer});

        if (_declaring->is_constexpr_object() && !sym->is_constexpr_object() && _declaring->object_use.name.empty()) {
            _declaring->object_use = Ident{path.spelling(), path.loc()};
        }
    }

    void resolve_expr(Expr *expr) {
        if (expr == nullptr) {
            return;
        }

        expr->in_expansion = _in_expansion && !_type_arguments;
        _last_offset = std::max(_last_offset, expr->end);

        if (expr->kind == ExprKind::Name) {
            resolve_value_name(expr->name, expr == _callee || _macro_argument);
            check_printed_symbol(expr->name);
            // Printing tells how C uses a function-like macro's name an expansion call's argument holds
            // (settle_expansion).
            expr->name.printing_settles = _macro_argument && expr != _callee && expr->name.to.c_name() != nullptr &&
                                          expr->name.to.c_name()->function_like;
            note_declaration_use(expr->name);
            note_deferred_macro({.expr = expr}, expr->name);
            resolve_type_args(expr->name, _callee != nullptr && expr == strip_parens(_callee));

            return;
        }

        resolve_type(expr->type);
        resolve_initializer(expr->init);
        resolve_expr(expr->cond);

        if (expr->kind == ExprKind::Call) {
            _callee = expr->lhs;
            _call = expr;
        }

        const Expr *outer_operand = _sizeof_operand;
        _sizeof_operand = expr->kind == ExprKind::SizeofExpr ? expr->lhs : outer_operand;
        resolve_expr(expr->lhs);
        _sizeof_operand = outer_operand;

        // The right operand of `.` and `->` is a member name, kept in expr->member; it needs no resolution here, but a
        // method's type arguments do (spec 8.6).
        resolve_expr(expr->rhs);

        for (Type *arg : expr->name.type_args) {
            resolve_type(arg);
        }

        if (expr->kind == ExprKind::Call) {
            resolve_call_arguments(expr);
            note_deferred_macro({.expr = expr}, expr->lhs->name);
        } else {
            std::ranges::for_each(expr->args, [&](Expr *piece) { resolve_expr(piece); });    // a string's (spec 2.4)
        }
    }

    /** A C local for each name `call`, null for none, declares at `loc`, untyped until the checker asks about it. */
    std::vector<CName *> make_call_names(const MacroAnswer *call, const Loc &loc) {
        std::vector<CName *> declared;

        for (const MacroAnswer::Declared &name : call != nullptr ? call->declares : decltype(call->declares){}) {
            const SemType *type = _types.untold("Cove has not read the call that declares '" + name.name + "'");
            CName local{.type = type, .kind = name.kind, .file = _module.file->path,
                        .line = loc.line(), .col = loc.col()};
            local.linked = name.linked;
            declared.push_back(&_module.c_locals.emplace_back(std::move(local)));
        }

        return declared;
    }

    /** Bind `name`, or a tag as `struct foo`, that a macro call at `loc` declares as `local`, in the innermost block. */
    void bind_call_name(const std::string &name, CName &local, const Loc &loc) {
        if (!is_tag_key(name)) {
            note_hiding(innermost_block(), Ident{name, loc}, &local);
            innermost_block().names[name] = &local;

            return;
        }

        TagDecl &tag = _module.c_local_tags.emplace_back();
        std::string own = name.substr(name.find(' ') + 1);
        tag.kind = name[0] == 's' ? TagKind::Struct : name[0] == 'u' ? TagKind::Union : TagKind::Enum;
        tag.loc = loc;
        tag.name.segments = {Ident{own, loc}};
        tag.name.to = &local;
        innermost_block().tags[own] = &tag;
    }

    /** Bind what `call`, written at `loc`, declares with `scope` in the innermost block, as its C locals `declared`. */
    void bind_block_names(const MacroAnswer *call, const std::vector<CName *> &declared, const Loc &loc,
                          MacroAnswer::Scope scope = MacroAnswer::Scope::Block) {
        for (size_t i = 0; call != nullptr && i < declared.size(); i++) {
            if (const std::string &name = call->declares[i].name; call->declares[i].scope == scope) {
                reject_capture(Ident{name.substr(name.find(' ') + 1), loc},
                               name.find(' ') != std::string::npos);
                bind_call_name(name, *declared[i], loc);
            }
        }
    }

    /**
     * Push a scope with the names of the declaring macro call `call` that its argument `arg` sees, whose pieces start at
     * `piece` (MacroAnswer::Declared::args): one of which that does not tell which declaration it is has no type.
     */
    void push_call_scope(const Stmt &call, size_t piece, Expr *arg) {
        push_scope();

        for (size_t i = 0; i < call.rare->declared.size(); i++) {
            const auto &[name, type, kind, scope, linked, constant, args] = call.rare->macro_answer->declares[i];
            std::string uses = piece < args.size() ? args.substr(piece, arg->macro_span) : "";
            CName *local = call.rare->declared[i];
            std::erase(uses, '-');
            arg->reads_declared |= arg->kind != ExprKind::MacroTokens && uses.find_first_of("d?") != std::string::npos;

            if (!uses.empty() && uses.find_first_not_of('o') == std::string::npos) {
                continue;
            }

            if (uses.empty() || uses.find_first_not_of('d') != std::string::npos) {
                local = &_module.c_locals.emplace_back(*local);
                local->type = _types.untold("libclang does not tell one declaration that this '" + name +
                                            "' means in the expansion of '" + callee_ident(call.expr).name + "'");
            }

            bind_call_name(name, *local, call.loc);
        }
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

        bool outer = std::exchange(_macro_argument, is_expansion_call(*call));
        bool expansion = std::exchange(_in_expansion, _in_expansion || is_expansion_call(*call));

        const Stmt *declaring = _declaring_call != nullptr && _declaring_call->expr == call ? _declaring_call : nullptr;
        size_t piece = 0;

        for (Expr *arg : call->args) {
            if (declaring != nullptr) {
                push_call_scope(*declaring, piece, arg);
            }

            _names_target = arg == call->args.front() && mock_function(*call) != nullptr;
            resolve_macro_argument(arg, callee);

            if (arg->macro_role.kind == MacroRole::Other && callee != nullptr && drops(callee->to.c_name(), piece)) {
                note_dropped_names(*arg);
            }

            _names_target = false;
            piece += arg->macro_span;

            if (declaring != nullptr) {
                pop_scope();
            }
        }

        _macro_argument = outer;
        _in_expansion = expansion;

        std::vector<std::string> pieces;

        for (const Expr *arg : call->preprocessor_split ? call->args : std::vector<Expr *>{}) {
            std::ranges::copy(split_arguments(arg->rare->macro_arg_text), std::back_inserter(pieces));
        }

        if (callee != nullptr && call->preprocessor_split) {
            note_pasted_names(*callee, pieces);
        }

        // The expansion of an argument kept as tokens may name a tag, as `struct n` does.
        bool macro = callee != nullptr && callee->to.c_name() != nullptr && callee->to.c_name()->kind == CKind::Macro;

        if (macro && std::ranges::any_of(call->args, [](const Expr *arg) {
                return arg->macro_role.kind == MacroRole::Other;
            })) {
            note_hiding_locals(call->lhs->name, false);
        }
    }

    /** Note the names the `##` of `callee` form in a call with `pieces` (spec 8.5); warn of one its module reads otherwise. */
    void note_pasted_names(const NamePath &callee, const std::vector<std::string> &pieces) {
        for (const std::string &name : callee.to.c_name() != nullptr && callee.to.c_name()->kind == CKind::Macro
                                           ? pasted_names(*callee.to.c_name(), pieces)
                                           : std::vector<std::string>{}) {
            _module.written_names.insert(name);
            NamePath formed = callee;
            formed.segments.back().name = name;

            auto as_type = passed_other(_module, formed, true, false);

            // A name that the macro's module does not have is this module's own, as in `y::INIT(count)`.
            if (auto other = as_type ? as_type : passed_other(_module, formed, false, false); other && other->name) {
                report_passed_other(callee, *other);
            }
        }
    }

    /**
     * Note each identifier of `text`, tokens of a macro call that the generated C prints as written, in written_names,
     * as a macro its expansion reaches may replace it there too (spec 2.4).
     */
    void note_written_text(std::string_view text) {
        for (std::string_view name : c_identifiers(text)) {
            _module.written_names.insert(std::string(name));
        }
    }

    /**
     * Record on `path`, a macro whose expansion reads names that no replacement list spells, each tag of a block, and
     * with `pasted` each local no macro replaces, that hides a C declaration of the module's C file: C reads the
     * block's there, as a question then does.
     */
    void note_hiding_locals(NamePath &path, bool pasted) {
        std::map<std::string, Binding> hiding;  // by key, the innermost block's

        for (const BlockScope &scope : _locals) {
            for (const auto &[name, local] : scope.names) {
                const CMeaning &meaning = c_meaning(_module, name);

                if (pasted && meaning.in_file && meaning.macro.name == nullptr && local.tag() == nullptr) {
                    hiding[name] = local;
                }
            }

            for (const auto &[name, tag] : scope.tags) {
                if (c_meaning(_module, c_tag_key(tag->kind, name)).in_file) {
                    hiding[c_tag_key(tag->kind, name)] = tag;
                }
            }
        }

        for (const auto &[key, local] : hiding) {
            path.rare.edit().expansion_locals.emplace_back(key.substr(key.find(' ') + 1), local);
        }
    }

    /**
     * Record on `path`, a use of an object-like macro or a call's function-like one, each local and parameter its
     * expansion names here: each identifier of its replacement list, and of those of the macros in effect here that it
     * reaches or the call passes it, that names one (NameDetails::expansion_locals), and whether one of them holds a `#`
     * (NamePath::stringizes) or is `__builtin_constant_p` (NamePath::asks_constant). A local spelled like a macro is
     * an error, so a name is one or the other. One that pastes an argument may name any of
     * note_hiding_locals. A name that only Cove declares to C counts as a local does (note_exported_name), but in a
     * macro its headers' parse typed, which needs none, and for a call that names a type, those of its `arguments` too.
     */
    void note_expansion_locals(NamePath &path, std::string_view arguments = {}) {
        const CName *macro = path.to.c_name();
        std::vector<std::string_view> names = c_identifiers(arguments);
        CName written{.uses = {names.begin(), names.end()}};
        std::vector<const CName *> pending{&written};
        std::set<std::string> seen{path.segments.back().name};

        bool called = _callee != nullptr && &_callee->name == &path;
        bool told = macro != nullptr && (macro->names_type || !is_unknown(macro->type));  // by its headers alone
        bool pastes = false;

        if (macro != nullptr && macro->kind == CKind::Macro && (!macro->function_like || called || !arguments.empty())) {
            pending.push_back(macro);
        }

        for (const Expr *arg : called ? _call->args : std::vector<Expr *>{}) {
            if (const CName *passed = passed_macro(_module, arg->rare->macro_arg_text)) {
                pending.push_back(passed);
            }
        }

        while (!pending.empty()) {
            const CName *next = pending.back();
            pending.pop_back();

            for (size_t at = next->definition.find('#'); at != std::string::npos; at = next->definition.find('#', at + 2)) {
                path.stringizes = path.stringizes || next->definition.compare(at, 2, "##") != 0;
            }

            pastes = pastes || pastes_arguments(*next);

            for (const std::string &name : next->uses) {
                if (!seen.insert(name).second) {
                    continue;
                }

                const Binding *local = find_local(name);
                TagDecl *tag = find_local_tag(name);  // which C keeps apart from a variable of its name (C23 6.2.3)

                if (local != nullptr && local->tag() == nullptr) {
                    path.rare.edit().expansion_locals.emplace_back(name, *local);
                }

                if (tag != nullptr) {
                    path.rare.edit().expansion_locals.emplace_back(name, tag);
                }

                const CName *reached = local == nullptr && tag == nullptr ? c_meaning(_module, name).macro.name : nullptr;

                if (reached != nullptr) {
                    pending.push_back(reached);
                } else if (local == nullptr && tag == nullptr && !told) {
                    note_exported_name(path, name);
                }
            }
        }

        path.asks_constant = seen.contains("__builtin_constant_p");

        if (pastes) {
            note_hiding_locals(path, true);
        }
    }

    /** Record on `path`, a macro's use, the Cove function, variable or typedef and the tags of the C name `name`. */
    void note_exported_name(NamePath &path, const std::string &name) {
        auto [known, is_new] = _exported.try_emplace(name);
        bool sought = is_new && !c_meaning(_module, name).in_file;

        if (const Symbol *sym = sought ? exported_c_symbol(_module, name, true) : nullptr) {
            known->second.emplace_back(name, sym->decl);
        }

        for (TagKind kind : {TagKind::Struct, TagKind::Union, TagKind::Enum}) {
            if (const Symbol *owner = is_new ? printed_c_tag(_module, kind, name) : nullptr) {
                TagDecl *tag = owner->tag_def != nullptr ? owner->tag_def : owner->decl->group->defined_tag();
                known->second.emplace_back(name, tag);
            }
        }

        if (!known->second.empty()) {
            std::ranges::copy(known->second, std::back_inserter(path.rare.edit().expansion_locals));
        }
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
     * such an argument exists; any other argument stays a value. Each keeps its text, as a macro call's (macro_arg_text).
     */
    void assign_untold_roles(Expr *call) {
        auto named = [](const Expr *arg) { return designator_head(arg)->kind == ExprKind::Name; };

        if (std::ranges::none_of(call->args, named)) {
            return;
        }

        RoleProbe probe{call->lhs->name.segments.back().name, {call->args.size(), RoleProbe::MARKED}};
        const std::vector<MacroRole> &roles = _program.c_reader->macro_roles(_module, probe);

        for (size_t i = 0; i < call->args.size() && i < roles.size(); i++) {
            uint32_t from = (i == 0 ? call->loc : call->called->commas[i - 1]).offset + 1;
            uint32_t to = (i < call->called->commas.size() ? call->called->commas[i] : call->called->close).offset;
            call->args[i]->macro_role = named(call->args[i]) ? roles[i] : MacroRole{};
            call->args[i]->rare.edit().macro_arg_text = call->loc.file->text.substr(from, to - from);
        }
    }

    /** Whether the replacement list of `macro`, if a function-like one, nowhere names its parameter `i`. */
    static bool drops(const CName *macro, size_t i) {
        std::string_view text = macro != nullptr ? std::string_view(macro->definition) : "";
        size_t close = std::min(text.find(')'), text.size());
        std::vector<std::string_view> parameters = c_identifiers(text.substr(0, close));  // after the macro's name

        // The list of GNU's `args...`, or one with a comment, has another count of names.
        return macro != nullptr && macro->function_like && parameters.size() == size_t{macro->params} + 1 &&
               (i < macro->params || macro->variadic) &&
               std::ranges::count(c_identifiers(text.substr(close)), i < macro->params ? parameters[i + 1] : "__VA_ARGS__") == 0;
    }

    /**
     * Note each name of `arg`, tokens a macro call drops, that would name a local or a declaration here, so that
     * references and rename see it; not a member, a part of `m::name`, a name declared there or one in braces, which it does not parse.
     */
    void note_dropped_names(const Expr &arg) {
        const std::vector<Token> &tokens = _module.tokens;
        auto token = std::ranges::lower_bound(tokens, arg.begin, {}, [](const Token &t) { return t.loc.offset; });
        std::string_view before;
        bool declares = false;  // after a type's or a tag's word, as in `int n` and `struct n`

        for (; token->loc.offset < arg.end && !token->is("{"); ++token) {
            std::string name(token->text);
            const Binding *local = find_local(name);
            Symbol *symbol = local == nullptr ? find_unqualified(_scope, name) : nullptr;
            bool part = before == "." || before == "->" || before == "?." || before == "::" || (token + 1)->is("::");
            part |= std::exchange(declares, token->kind == TokenKind::Identifier ||
                                                (token->kind == TokenKind::Keyword && !token->is("sizeof")));
            before = token->text;

            if ((local != nullptr || symbol != nullptr) && !part) {
                NamePath &path = _module.dropped_names.emplace_back();
                path.segments.push_back({name, token->loc});
                path.to = local != nullptr ? *local : Binding(symbol);
            }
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
                resolve_expr(step->kind == ExprKind::Index ? step->cond : nullptr);
            }
            break;
        case MacroRole::Other:
            note_written_text(arg->rare->macro_arg_text);

            for (std::string_view word : c_identifiers(arg->rare->macro_arg_text)) {
                std::string name(word);

                const Binding *local = find_local(name);
                bool bound = local != nullptr || find_unqualified(_scope, name) != nullptr;
                const CName *c = local != nullptr ? local->c_name() : nullptr;
                bool own = local == nullptr || (c != nullptr && _declaring_call != nullptr &&  // the call's
                                                c->line == _declaring_call->loc.line() &&
                                                c->col == _declaring_call->loc.col());

                if (bound) {
                    arg->name.rare.edit().expansion_locals.emplace_back(name, own ? Binding{} : *local);
                }
            }

            break;
        case MacroRole::Unknown:
            note_written_text(arg->rare->macro_arg_text);

            if (const Expr *head = designator_head(arg); head->kind == ExprKind::Name) {
                _module.name_findings.push_back({.path = &head->name,
                                                 .as_type = false,
                                                 .problem = NameProblem::UntoldArgument,
                                                 .callee = callee});

                // Bound for the case that nothing declares the callee, whose own error then stands for what is wrong.
                size_t findings = _module.name_findings.size();
                std::vector<Diagnostic> dropped;
                Loc end = loc_at(*_module.file, static_cast<uint32_t>(_module.file->text.size()));
                DiagnosticScope scope(dropped, loc_at(*_module.file, 0), end);
                resolve_expr(arg);
                _module.name_findings.resize(findings);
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
        bool controls = stmt->kind >= StmtKind::If && stmt->kind <= StmtKind::Switch;  // a block, and its body
        bool scoped = (stmt->kind == StmtKind::Compound && !body) || controls;

        if (stmt->heads_loop) {
            resolve_stmt(stmt->init);  // what the macro declares before its loop stays visible after it
        }

        if (scoped) {
            push_scope();
        }

        if (stmt->decl != nullptr) {
            resolve_group(stmt->decl, true);
        }

        if (stmt->kind == StmtKind::Label) {
            check_written_name(stmt->rare->label, false, false);
        }

        stmt->rare.set(&StmtDetails::declared, make_call_names(stmt->rare->macro_answer, stmt->loc));
        resolve_stmt(stmt->heads_loop ? nullptr : stmt->init);
        const Stmt *outer = std::exchange(_declaring_call, stmt->rare->macro_answer != nullptr ? stmt : nullptr);
        resolve_expr(stmt->kind == StmtKind::DoWhile ? nullptr : stmt->expr);
        _declaring_call = outer;
        resolve_expr(stmt->inc);

        bind_block_names(stmt->rare->macro_answer, stmt->rare->declared, stmt->loc);

        if (stmt->heads_loop) {
            const StmtDetails &head = *stmt->init->rare;
            bind_block_names(head.macro_answer, head.declared, stmt->loc, MacroAnswer::Scope::Body);
        }

        // A destructuring declaration's call runs before its names exist (spec 6.3), so it is resolved first. A typed
        // discard, `T _`, declares no name (spec 6.3).
        for (DeclGroup *element : stmt->elements) {
            if (element != nullptr) {
                resolve_group(element, !is_typed_discard(*element));
            }
        }

        for (Stmt *item : stmt->items) {
            resolve_stmt(item);
        }

        if (controls) {
            push_scope();
        }

        resolve_stmt(stmt->body);

        if (controls) {
            pop_scope();
            resolve_expr(stmt->kind == StmtKind::DoWhile ? stmt->expr : nullptr);  // in source order (_last_offset)
            push_scope();
            resolve_stmt(stmt->else_body);
            pop_scope();
        }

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

    /** The file-scope function or variable whose group, not its body, is being resolved; null elsewhere (spec 7.4). */
    Symbol *_declaring = nullptr;

    /** True while an initializer of `_declaring` is resolved. */
    bool _initializer = false;

    /** True in an argument of an expansion call (is_expansion_call), standing where the macro puts it (spec 2.4). */
    bool _macro_argument = false;

    /** True anywhere in an argument of an expansion call, also inside another call there (Expr::in_expansion). */
    bool _in_expansion = false;

    /** True in a parameter's default, which prints as its value at the calls, never as a name (spec 7.15). */
    bool _in_default = false;

    /** True in type arguments, which name a generic's copy, so C sees no member written there (Expr::in_expansion). */
    bool _type_arguments = false;

    /**
     * The callee of the call being resolved, as written: a generic function it names, parentheses aside, may leave out
     * its list (spec 8.3), and a function-like macro expands only where the name is all of it (spec 2.4).
     */
    const Expr *_callee = nullptr;
    const Expr *_call = nullptr;  // that call

    /** The operand of the `sizeof` being resolved, or null: a type may be all of it, and no variable in it is read. */
    const Expr *_sizeof_operand = nullptr;

    /**
     * Inside an impl, its struct, the generic one for a generic impl or an impl on one instance; inside a trait, the
     * trait; what `Self` names (spec 3.1, 8.6). Null elsewhere.
     */
    Symbol *_self_sym = nullptr;

    /** Inside a generic impl or an impl on one instance, the head's type arguments, which `Self` takes (spec 8.6). */
    const std::vector<Type *> *_self_type_args = nullptr;

    /** Inside an impl, the impl, whose head names what `Self` names, for NameDetails::self_impl; null elsewhere. */
    const ImplDecl *_self_impl = nullptr;

    /** One block scope: its ordinary names, and its struct, union and enum tags, which C keeps apart (C23 6.2.3). */
    struct BlockScope {
        std::unordered_map<std::string, Binding> names;
        std::unordered_map<std::string, TagDecl *> tags;

        /** The names this block's `defer`s use, a tag's as `struct T`, each with the line of the first (spec 7.12). */
        std::unordered_map<std::string, uint32_t> deferred;

        /** This block's `defer`s that use macros, in Module::macro_defers. */
        std::vector<MacroDefer *> macro_defers;

        /** The references `struct X` that declared X in this block, which its definition here binds (C23 6.7.2.3). */
        std::unordered_map<std::string, std::vector<TagDecl *>> declared_tags;

        /** The locals of this block in Module::hiding_locals. */
        std::vector<HidingLocal *> hiding;

        /** A struct's or union's member list, whose tags belong to the block around it. */
        bool members = false;
    };

    /** A deferred statement being resolved: the scope depth it starts at, its line, and the names it uses from outside. */
    struct DeferredUses {
        size_t depth = 0;
        uint32_t line = 0;
        std::unordered_map<std::string, uint32_t> names;
        MacroDefer macros;
    };

    /** The deferred statements being resolved, innermost last (spec 7.12). */
    std::vector<DeferredUses> _deferred;

    std::vector<BlockScope> _locals;
    std::unordered_map<std::string, std::vector<std::pair<std::string, Binding>>> _exported;  // note_exported_name's
    bool _in_function = false;

    /** Where the last expression resolved ends, before which a scope that is closed then ends. */
    uint32_t _last_offset = 0;

    /** Resolving the first argument of std::test's mock or unmock, whose `T::m` may name a method (spec 7.9). */
    bool _names_target = false;

    /** Resolving a declaring macro call: its statement; null elsewhere. */
    const Stmt *_declaring_call = nullptr;
};

} // namespace

bool resolve_names(Program &program) {
    int errors_before = error_count();

    // Every module's typedefs first: a name before `::` reads the types they give (Resolver::qualifier_type).
    for (bool typedefs : {true, false}) {
        for (const auto &module : program.modules) {
            // Only the user's own modules are checked, test files excepted (warn_c_names).
            bool warn = program.warn_c_names && module->in_source_root && !module->is_test_file;
            Resolver(*module, program, warn).run(typedefs);
        }
    }

    stop_since(errors_before);  // any error stops name resolution

    return error_count() == errors_before;
}

} // namespace cove
