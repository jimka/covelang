#include "sema/check_internal.h"

namespace cove {

/** Lower a syntactic type to a semantic type: derived layers around a lowered base. */
const SemType *Checker::lower_type(const Type *type) {
    if (type == nullptr) {
        return _types.unknown();
    }

    switch (type->kind) {
    case TypeKind::Pointer:
        return _types.with_quals(_types.pointer_to(lower_type(type->base)), type->quals);
    case TypeKind::Array:
        return _types.array_of(lower_type(type->base));
    case TypeKind::Function: {
        std::vector<const SemType *> params;

        for (const Param &param : type->params) {
            params.push_back(param_type(param));
        }

        return _types.function(lower_type(type->base), std::move(params), type->variadic);
    }
    case TypeKind::Builtin:
    case TypeKind::Named:
    case TypeKind::Tag:
    case TypeKind::Typeof:
    case TypeKind::AtomicSpecifier:
    case TypeKind::Inferred:
        return lower_base(type);
    }

    return _types.unknown();
}

/** Lower a base type (builtin, typedef name, tag, `typeof`, `_Atomic(T)`), applying its qualifiers. */
const SemType *Checker::lower_base(const Type *base) {
    switch (base->kind) {
    case TypeKind::Builtin:
        return _types.with_quals(_types.builtin(base->builtin), base->quals);
    case TypeKind::Named:
        return _types.with_quals(lower_named(base->name), base->quals);
    case TypeKind::Tag:
        return _types.with_quals(lower_tag(base->tag), base->quals);
    case TypeKind::Typeof: {
        const SemType *operand = base->typeof_expr != nullptr ? check_expr(base->typeof_expr)
                                                              : lower_type(base->typeof_type);

        return _types.with_quals(base->typeof_unqual ? _types.without_quals(operand) : operand, base->quals);
    }
    case TypeKind::AtomicSpecifier:
        return _types.with_quals(lower_type(base->base), static_cast<uint8_t>(base->quals | QUAL_ATOMIC));
    case TypeKind::Inferred:
    case TypeKind::Pointer:
    case TypeKind::Array:
    case TypeKind::Function:
        break;
    }

    return _types.unknown();
}

/** Lower a typedef or tag used as a type name; unknown if it names nothing the frontend can see. */
const SemType *Checker::lower_named(const NamePath &path) {
    if (path.sym != nullptr) {
        switch (path.sym->kind) {
        case SymbolKind::Typedef:
            return path.sym->decl != nullptr ? decl_type(path.sym->decl) : _types.unknown();
        case SymbolKind::Tag:
            return _types.tag_type(_types.tag_for_symbol(*path.sym));
        case SymbolKind::Trait:
            // `Self` in a trait's declarations (spec 3.3).
            return _types.tag_type(_types.trait_self(*path.sym));
        case SymbolKind::Function:
        case SymbolKind::Variable:
        case SymbolKind::EnumConstant:
            return _types.unknown();
        }
    }

    if (path.local.decl != nullptr) {
        return decl_type(path.local.decl);
    }

    if (path.local.tag != nullptr) {
        return _types.tag_type(_types.tag_for_definition(*path.local.tag));
    }

    return _types.unknown();
}

/** Lower a `struct`/`union`/`enum` specifier to the one TagInfo of that tag. */
const SemType *Checker::lower_tag(const TagDecl *tag) {
    if (tag->name.sym != nullptr) {
        return _types.tag_type(_types.tag_for_symbol(*tag->name.sym));
    }

    if (tag->name.local.tag != nullptr) {
        return _types.tag_type(_types.tag_for_definition(*tag->name.local.tag));
    }

    if (tag->has_body) {
        return _types.tag_type(_types.tag_for_definition(*tag));
    }

    return _types.tag_type(_types.c_tag(tag->kind, tag->name.spelling()));
}

/** The type a declaration declares, memoized; C23 `auto` takes its initializer's type. */
const SemType *Checker::decl_type(const Decl *decl) {
    auto memo = _decl_types.find(decl);

    if (memo != _decl_types.end()) {
        return memo->second;
    }

    if (_decls_in_progress.count(decl) > 0) {
        return _types.unknown();
    }

    _decls_in_progress.insert(decl);

    const SemType *result = _types.unknown();

    if (decl->type->kind != TypeKind::Inferred) {
        result = lower_type(decl->type);
    } else if (decl->init != nullptr && !decl->init->is_list) {
        // C23 `auto`: the declared type is the initializer's, after array and function decay and without qualifiers.
        result = _types.without_quals(_types.decayed(check_expr(decl->init->expr)));
    }

    _decls_in_progress.erase(decl);
    _decl_types[decl] = result;

    return result;
}

/** The type of a parameter after C's adjustment of arrays and functions to pointers. */
const SemType *Checker::param_type(const Param &param) {
    auto memo = _param_types.find(&param);

    if (memo != _param_types.end()) {
        return memo->second;
    }

    const SemType *lowered = lower_type(param.type);

    // C's parameter adjustment: arrays and functions are passed as pointers.
    const SemType *adjusted = _types.decayed(lowered);
    _param_types[&param] = adjusted;

    return adjusted;
}

/** The named members of a tag, built on first use; null when they are unknown or being built. */
const std::vector<Field> *Checker::fields_of(TagInfo &tag) {
    if (tag.def == nullptr || tag.fields_state == FieldsState::Building) {
        return nullptr;
    }

    if (tag.fields_state == FieldsState::NotBuilt) {
        tag.fields_state = FieldsState::Building;
        collect_fields(*tag.def, tag.fields);
        tag.fields_state = FieldsState::Built;
    }

    return &tag.fields;
}

/** Append the named members of `def` to `out`, flattening C11 anonymous struct and union members. */
void Checker::collect_fields(const TagDecl &def, std::vector<Field> &out) {
    for (const DeclGroup *group : def.members) {
        if (group->kind != GroupKind::Declarations) {
            continue;
        }

        for (const Decl *decl : group->decls) {
            if (!decl->name.name.empty()) {
                out.push_back(Field{decl->name.name, lower_type(decl->type)});
            }
        }

        const Type *base = group->base;
        bool is_anonymous_member = group->decls.empty() && base != nullptr && base->kind == TypeKind::Tag &&
                                   base->tag->has_body && !base->tag->has_name();

        if (is_anonymous_member) {
            collect_fields(*base->tag, out);
        }
    }
}

/** Look up member `name`: own fields first, then impl functions in scope (spec 3.4 steps 2–4, 4.1 rule 3). */
MemberLookup Checker::lookup_member(TagInfo &tag, const std::string &name) {
    const std::vector<Field> *fields = fields_of(tag);

    if (fields != nullptr) {
        for (const Field &field : *fields) {
            if (field.name == name) {
                return MemberLookup{.outcome = MemberLookup::Outcome::Field, .field = &field};
            }
        }
    }

    // Spec 3.4 step 5 (composition) will repeat the field and impl lookups over composed structs, one depth at a time.
    if (tag.sym != nullptr) {
        MemberLookup found = lookup_impl_member(*tag.sym, name);

        if (found.outcome != MemberLookup::Outcome::NotFound || fields != nullptr) {
            return found;
        }
    }

    return MemberLookup{.outcome = fields == nullptr ? MemberLookup::Outcome::Incomplete : MemberLookup::Outcome::NotFound};
}

/**
 * Spec 3.4 steps 3–4 for `x.m`: the method `m`, inherent first, then exactly one trait impl. Only when there is no
 * such method does a static function `m` count, so the caller can say it must be called as `T::m()`.
 */
MemberLookup Checker::lookup_impl_member(const Symbol &type, const std::string &name) {
    ImplLookup methods = lookup_impl_function(_impls, type, name, *_module, ImplFunctionKind::Method);

    if (methods.outcome == ImplLookup::Outcome::Found) {
        return MemberLookup{.outcome = MemberLookup::Outcome::Method, .function = methods.function};
    }

    if (methods.outcome == ImplLookup::Outcome::Ambiguous) {
        return MemberLookup{.outcome = MemberLookup::Outcome::Ambiguous,
                            .candidates = {methods.candidates.begin(), methods.candidates.end()}};
    }

    ImplLookup statics = lookup_impl_function(_impls, type, name, *_module, ImplFunctionKind::Static);

    if (const Symbol *function = statics.any()) {
        return MemberLookup{.outcome = MemberLookup::Outcome::Method, .function = function};
    }

    const Symbol *hidden = methods.out_of_scope != nullptr ? methods.out_of_scope : statics.out_of_scope;

    return MemberLookup{.outcome = MemberLookup::Outcome::NotFound, .function = hidden};
}

} // namespace cove
