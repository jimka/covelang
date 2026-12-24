// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/fixes.h"

#include <algorithm>
#include <map>
#include <ranges>
#include <set>

#include "modules/module_graph.h"
#include "sema/check.h"
#include "sema/extract.h"
#include "sema/index.h"
#include "sema/lookup.h"
#include "sema/module_names.h"
#include "sema/names.h"

namespace cove {

namespace {

/** The body of a function a fix writes: it compiles for every return type, and a call of it stops the program. */
constexpr const char *STUB = "__builtin_trap();";

/** The name an import of `target` binds without an alias, the last segment of `std::io` or of `import std::io`. */
std::string binding_of(const std::string &target) {
    return target.substr(target.find_last_of(": ") + 1);  // npos + 1 is 0
}

/** The name the import that `added`, an edit of import_edit's, inserts binds. */
std::string added_binding(const Edit &added) {
    return binding_of(added.text.substr(0, added.text.find(';')));
}

/**
 * The name a new import of `target` binds in `module` after `edits`: the path's last segment, or, if another import
 * has taken that, its last two joined by `_`, `std_io`; "" if that is taken too, or there is no such name.
 */
std::string free_binding(const Module &module, const std::string &target, const std::vector<Edit> &edits) {
    std::string last = binding_of(target);
    size_t parent_end = target.size() - last.size() - (last.size() < target.size() ? 2 : 0);  // before the last `::`
    std::string joined = binding_of(target.substr(0, parent_end)) + "_" + last;

    auto taken = [&](const std::string &name) {
        return std::ranges::any_of(module.imports.imports, [&](const Import &import) {
            return import.kind == ImportKind::Module && import.binding == name;
        }) || std::ranges::any_of(edits, [&](const Edit &added) { return added_binding(added) == name; });
    };

    bool joins = parent_end > 0 && joined.find("__") == std::string::npos && !taken(joined);

    return !taken(last) ? last : joins ? joined : "";
}

/** An import statement of `target` up to its list or `;`, binding `binding`. */
std::string import_head(const std::string &target, const std::string &binding) {
    return "import " + target + (binding == binding_of(target) ? "" : " as " + binding);
}

/** The offset after `name`. */
uint32_t end_of(const Ident &name) {
    return name.loc.offset + static_cast<uint32_t>(name.name.size());
}

/** `first`, the place of a declaration's first token, or that of its doc comment if the comment stands above it. */
Loc above_comment(const Module &module, const Loc &first) {
    // Line 0 for the signature's last, which no comment after code stands on.
    TextRange doc = doc_comment(module.comments, first.line, 0);

    return doc.line == 0 ? first : loc_at(*module.file, module.file->line_starts[doc.line - 1] + doc.col - 1);
}

/** The insertion of `text`, a declaration, above the one at file scope that holds `loc`. */
Edit declaration_edit(const Module &module, const Loc &loc, const std::string &text) {
    auto offset = [](const DeclGroup *item) { return item->loc.offset; };
    auto after = std::ranges::upper_bound(module.ast.items, loc.offset, {}, offset);

    return {.at = above_comment(module, (*std::prev(after))->loc), .text = text + "\n\n"};
}

/**
 * The insertion of `statement`, an import, into `module`'s file: above its last import, else above its first token, a
 * decided `#if` line included, or the comment directly above that one, which may document it.
 */
Edit import_edit(const Module &module, const std::string &statement) {
    if (!module.imports.imports.empty()) {
        return {.at = module.imports.imports.back().loc, .text = statement + "\n"};
    }

    Loc first = module.tokens.front().loc;

    if (!module.skipped_tokens.empty() && module.skipped_tokens.front().loc.offset < first.offset) {
        first = module.skipped_tokens.front().loc;
    }

    return {.at = above_comment(module, first), .text = statement + "\n\n"};
}

/** The insertion of `name` into the list of `import`, a statement of `module`'s file, or of a list with it. */
Edit list_edit(const Module &module, const Import &import, const std::string &name) {
    bool listed = import.list_open.file != nullptr;

    if (!import.names.empty()) {
        const ImportedName &last = import.names.back();

        return {.at = loc_at(*module.file, end_of({last.binding, last.binding_loc})), .text = ", " + name};
    }

    return {.at = listed ? loc_at(*module.file, import.list_open.offset + 1) : import.end,
            .text = (listed ? " " : " { ") + name + (listed ? "" : " }")};
}

} // namespace

bool note_imported_declaration(const Module &module, const Ident &name, NameUse use) {
    bool noted = false;

    for (const Import &import : module.imports.imports) {
        auto fitting = [&](const Symbol *sym) { return !sym->is_static && can_stand(use, *sym); };

        if (import.target != nullptr && std::ranges::any_of(exported_declarations(*import.target, name.name), fitting)) {
            const std::string &target = import.target->name;
            note(name.loc, "'" + name.name + "' is declared in module '" + target + "': write '" + import.binding +
                               "::" + name.name + "', or list it, as in 'import " + target + " { " + name.name +
                               " };' (spec 2.5)");
            offer_declared_name(module, import, name);
            noted = true;
        }
    }

    return noted;
}

namespace {

/** Writes names, types and the declarations of a trait's functions as `module`'s file must write them (spec 3.3). */
struct DeclarationWriter {
    const Program &program;
    const Module &module;
    const Symbol *trait = nullptr;                         // the one whose functions `definitions` writes
    std::vector<std::optional<std::string>> trait_args{};  // its type arguments in the impl

    /** The imports the text written so far needs, which the file lacks. */
    std::vector<Edit> edits{};

    /** `decl`'s text up to its `;`, each name written as name_of says; none if one cannot be written. */
    std::optional<std::string> write(const Decl &decl) {
        const Ast &ast = trait->module->ast;
        const std::string &source = trait->module->file->text;
        uint32_t start = decl.group->loc.offset;
        uint32_t end = decl.signature_end.offset;
        std::string text = source.substr(start, end - start);
        std::map<uint32_t, Edit, std::greater<>> names;  // by offset, the last first, as `text` changes from its end
        bool ok = true;

        auto within = [&](const Loc &loc) { return loc.offset >= start && loc.offset < end; };
        auto add = [&](const NamePath &path) {
            // The parser places the types it adds, those of `self` and `...args`, where other text stands.
            if (!path.segments.empty() && within(path.loc()) &&
                source.compare(path.loc().offset, path.segments[0].name.size(), path.segments[0].name) == 0) {
                std::optional<std::string> name = name_of(path);
                Loc at = path.c_module.name.empty() ? path.loc() : path.c_module.loc;
                ok = ok && name.has_value();
                names[at.offset] = {at, end_of(path.segments.back()) - at.offset, name.value_or("")};
            }
        };

        for (const Type &type : ast.all<Type>()) {
            bool other = type.kind == TypeKind::Tag || type.kind == TypeKind::Macro || type.kind == TypeKind::Typeof;
            ok = ok && !(other && within(type.loc));
            add(type.name);
        }

        for (const Expr &expr : ast.all<Expr>()) {
            add(expr.name);
        }

        for (const TypeParam &param : decl.type_params) {
            std::ranges::for_each(param.bounds, add);
        }

        for (const auto &[offset, name] : names) {
            text.replace(offset - start, name.length, name.text);
        }

        return ok ? std::optional(text) : std::nullopt;
    }

    /**
     * What `path`, a name in the trait's declarations, is written as in the impl's file: a type parameter of the trait
     * as its argument there, a name of the function's own as it is, a C name alone, which the file must see.
     */
    std::optional<std::string> name_of(const NamePath &path) {
        const std::string &name = path.segments.back().name;
        const std::vector<TypeParam> &params = trait->trait_def->type_params;

        for (size_t i = 0; i < params.size(); i++) {
            if (&params[i] == path.local.type_param) {
                return trait_args[i];
            }
        }

        if (path.sym != nullptr && path.qualifiers.empty() && name != "Self") {
            return name_of(*path.sym);
        }

        bool seen = name == "Self" || path.local.type_param != nullptr || path.local.param != nullptr;

        if (path.c_decl != nullptr) {
            seen = c_name(name);
        }

        return seen ? std::optional(name) : std::nullopt;
    }

    /** The trait's type argument `type` as the impl's head has it, where that can take a type parameter's place. */
    std::optional<std::string> argument(const Type &type, const SemType *sem) {
        if (type.quals != 0 || !type.name.type_args.empty()) {
            return std::nullopt;
        }

        if (type.kind == TypeKind::Named) {  // the source, as resolution drops the `m::` of a C name
            uint32_t start = type.loc.offset;
            return module.file->text.substr(start, end_of(type.name.segments.back()) - start);
        }

        bool word = type.kind == TypeKind::Builtin || type.kind == TypeKind::Tag;

        return word ? std::optional(describe_type(sem)) : std::nullopt;
    }

    /** Whether the file sees the C name or tag `key`, once `edits` are made. */
    bool c_name(const std::string &key) {
        const Module *exposing = exposing_module(program, module, key);

        return module.c_visible.has(key) ||
               (exposing != nullptr && reach_module(module, exposing->name, edits).has_value());
    }

    /**
     * `type`, its own qualifiers aside, as a parameter's or result's type up to the name, an array as the pointer it
     * decays to; none for one with text on both sides of the name, a type parameter, or a type the file cannot name.
     */
    std::optional<std::string> type_text(const SemType *type) {
        if (type->kind == SemKind::Pointer || type->kind == SemKind::Array) {
            auto base = type->base->kind == SemKind::Array ? std::nullopt : type_text(type->base);
            std::string quals = qualifiers_text(type->base->quals, Spelling::Cove);

            return !base                                   ? base
                   : type->base->kind == SemKind::Pointer ? *base + quals + "*"
                                                          : quals + *base + " *";
        }

        if (type->kind != SemKind::Tag) {
            bool words = type->kind == SemKind::Builtin || type->kind == SemKind::Vector ||
                         type->kind == SemKind::Matrix;
            size_t quals = qualifiers_text(type->quals, Spelling::Cove).size();

            return words ? std::optional(describe_type(type).substr(quals)) : std::nullopt;
        }

        const TagInfo &tag = *type->tag;

        const Symbol *alias = tag.def != nullptr ? tag.def->typedef_sym : nullptr;  // `P` of `typedef struct {…} P;`
        const Symbol *sym = alias != nullptr && alias->decl->type->kind == TypeKind::Tag ? alias : tag.sym;

        // C's, whose `_` marks a name internal to its library, as `struct _IO_FILE`.
        if (sym == nullptr || sym->module == nullptr) {
            bool nameable = tag.def == nullptr && tag.name().find(" _") == std::string::npos && c_name(tag.name());

            return nameable ? std::optional(tag.name()) : std::nullopt;
        }

        std::optional<std::string> name = name_of(*sym);
        std::string args;

        for (const SemType *arg : tag.type_args) {
            std::optional<std::string> text = type_text(arg);
            name = text ? name : std::nullopt;
            args += (args.empty() ? "<" : ", ") + qualifiers_text(arg->quals, Spelling::Cove) + text.value_or("");
        }

        return name ? std::optional(*name + args + (args.empty() ? "" : ">")) : std::nullopt;
    }

    /** A Cove declaration's name: alone where the impl's file finds it so, else through its module. */
    std::optional<std::string> name_of(const Symbol &sym) {
        if (find_unqualified(module.scope, sym.name) == &sym) {
            return sym.name;
        }

        auto through = sym.is_static ? std::nullopt : reach_module(module, sym.module->name, edits);

        return through.has_value() ? std::optional(*through + "::" + sym.name) : std::nullopt;
    }

    /** The definitions of `functions`, the trait's, indented as in an impl; none if one cannot be written. */
    std::optional<std::string> definitions(const std::vector<const Decl *> &functions) {
        std::string text;

        for (const Decl *decl : functions) {
            std::optional<std::string> declaration = write(*decl);

            if (!declaration.has_value()) {
                return std::nullopt;
            }

            text += (text.empty() ? "    " : "\n    ") + *declaration + " {\n        " + STUB + "\n    }\n";
        }

        return text;
    }
};

/** The insertion of `functions`, whole lines, at the end of `impl`. */
Edit impl_edit(const ImplDecl &impl, const std::string &functions) {
    bool open = impl.items.empty() && impl.end_loc.line != impl.signature_end.line;

    return {.at = impl.end_loc, .text = (open ? "" : "\n") + functions};
}

} // namespace

bool is_misspelling(std::string_view written, std::string_view meant) {
    // In a shorter name, one letter is half of it or more: `j` for `i`, `id` for `fd`.
    constexpr size_t MIN_MISSPELLED = 3;

    auto [left, right] = std::ranges::mismatch(written, meant);
    std::string_view extra(left, written.end());
    std::string_view missing(right, meant.end());

    while (!extra.empty() && !missing.empty() && extra.back() == missing.back()) {
        extra.remove_suffix(1);
        missing.remove_suffix(1);
    }

    bool swapped = extra.size() == 2 && missing.size() == 2 && extra[0] == missing[1] && extra[1] == missing[0];
    bool one_letter = extra.size() <= 1 && missing.size() <= 1 && written != meant &&
                      (std::string(extra) += missing).find_first_of("0123456789") == std::string::npos;

    // `cap` is no misspelling of `_cap`, as the `_` marks a name internal to its library (spec 2.2).
    return written.size() >= MIN_MISSPELLED && written.starts_with('_') == meant.starts_with('_') &&
           (swapped || one_letter);
}

void suggest_spelling(const Module &module, const Ident &name, const std::vector<std::string> &more,
                      const std::function<bool(const std::string &)> &fits) {
    // More names near one say little of which was meant, and fill the editor's list of fixes.
    constexpr size_t MAX_SUGGESTIONS = 3;

    std::set<std::string> meant;  // sorted, as the order must not follow the hash tables'
    auto add = [&](std::string_view near) {
        if (is_misspelling(name.name, near)) {
            meant.emplace(near);
        }
    };

    std::ranges::for_each(reached_modules(module) | std::views::transform(&Module::tokens) | std::views::join, add,
                          &Token::text);
    std::ranges::for_each(more, add);
    std::ranges::for_each(module.scope.module_bindings | std::views::keys, add);
    std::ranges::for_each(module.scope.imported | std::views::keys, add);

    for (const auto *names : {&module.c_visible.typedefs, &module.c_visible.values, &module.c_visible.macros}) {
        std::ranges::for_each(*names | std::views::keys, add);
    }

    std::erase_if(meant, [&](const std::string &near) { return !fits(near); });

    if (meant.empty() || meant.size() > MAX_SUGGESTIONS) {
        return;
    }

    note(name.loc, "did you mean '" + join_path({meant.begin(), meant.end()}, "' or '") + "'?");

    for (const std::string &each : meant) {
        offer(module, "Change to '" + each + "'",
              {{.at = name.loc, .length = static_cast<uint32_t>(name.name.size()), .text = each}});
    }
}

void offer(const Module &module, const std::string &title, const std::vector<Edit> &edits) {
    if (module.in_source_root) {
        fix(title, edits);
    }
}

std::optional<std::string> reach_module(const Module &module, const std::string &target, std::vector<Edit> &edits) {
    for (const Import &import : module.imports.imports) {
        if (import.kind == ImportKind::Module && import.module_name() == target) {
            return import.binding;
        }
    }

    for (const Edit &added : edits) {
        if (added.text.starts_with(import_head(target, added_binding(added)) + ";")) {
            return added_binding(added);
        }
    }

    std::string binding = module.name == target ? "" : free_binding(module, target, edits);

    if (binding.empty()) {
        return std::nullopt;
    }

    edits.push_back(import_edit(module, import_head(target, binding) + ";"));

    return binding;
}

std::optional<NameReach> reach_name(const Module &module, const std::string &target, const std::string &name) {
    for (const Import &import : module.imports.imports) {
        if (import.kind == ImportKind::Module && import.module_name() == target) {
            bool lists = import.list_open.file != nullptr;
            NameReach reach{.qualifier = lists ? "" : import.binding + "::", .edits = {}};

            if (lists) {
                reach.edits.push_back(list_edit(module, import, name));
            }

            return import.is_wildcard ? std::nullopt : std::optional(reach);
        }
    }

    std::string binding = module.name == target ? "" : free_binding(module, target, {});

    if (binding.empty()) {
        return std::nullopt;
    }

    return NameReach{.qualifier = "", .edits = {import_edit(module, import_head(target, binding) + " { " + name + " };")}};
}

void note_declaring_modules(const Program &program, const Module &module, const Ident &name, NameUse use) {
    bool noted = note_imported_declaration(module, name, use);

    if (program.module_names == nullptr) {  // the program of a ModuleNames has no list of its own
        return;
    }

    std::vector<std::string> modules = program.module_names->declaring(name.name, use, module.is_test_module);
    std::erase_if(modules, [&](const std::string &target) {
        return target == module.name || std::ranges::any_of(module.imports.imports, [&](const Import &import) {
            return import.kind == ImportKind::Module && import.module_name() == target;
        });
    });

    if (!modules.empty()) {
        note(name.loc, "'" + name.name + "' is declared in module" + (modules.size() == 1 ? "" : "s") + " '" +
                           join_path(modules, "', '") + "', which this file does not import (spec 2.5)");
    } else if (!noted) {
        std::string unread = program.module_names->unread_note(name.name, module.is_test_module);

        if (!unread.empty()) {
            note(name.loc, unread);
        }
    }

    // No import lists a name with `__` (spec 3.6).
    bool listable = name.name.find("__") == std::string::npos;

    for (const std::string &target : fixes_enabled() && listable ? modules : std::vector<std::string>{}) {
        if (std::optional<NameReach> reach = reach_name(module, target, name.name)) {
            offer(module, "Import '" + name.name + "' from '" + target + "'", reach->edits);
        }
    }
}

void error_unknown_module(const Program &program, const Module &module, const NamePath &path) {
    error(path.loc(), "unknown module '" + path.segments[0].name + "' in '" + path.spelling() + "'; is it imported?");
    offer_matching_modules(program, module, path);
    note_declaring_modules(program, module, path.segments[0], NameUse::Head);
    suggest_spelling(module, path.segments[0], {}, [&](const std::string &meant) {
        auto bound = module.scope.module_bindings.find(meant);

        return bound != module.scope.module_bindings.end()
                   ? exports_use(module, *bound->second, path.segments[1].name, NameUse::Any)
                   : names_use(module, meant, NameUse::Head);
    });
}

void offer_import(const Module &module, const std::string &target) {
    std::vector<Edit> edits;
    reach_module(module, target, edits);
    offer(module, "Import '" + target + "'", edits);
}

void offer_matching_modules(const Program &program, const Module &module, const NamePath &path) {
    if (!fixes_enabled()) {
        return;
    }

    // Listed once, as that walks the search directories: `cove check --index`, which alone prints fixes, checks one
    // program per process.
    static const std::map<std::string, Importable> MODULES = importable_modules(program);
    std::string written = "::" + path.spelling();
    bool matched = false;

    for (size_t count = path.segments.size() - 1; count > 0 && !matched; count--) {
        written.resize(written.rfind("::"));  // the first `count` segments

        for (const auto &[target, importable] : MODULES) {
            bool matches = ("::" + target).ends_with(written) && (!importable.test_file || module.is_test_module);
            matched = matched || (matches && target != module.name);
            std::vector<Edit> edits;

            if (auto name = matches ? reach_module(module, target, edits) : std::nullopt) {
                std::string title = edits.empty() ? "Write '" + *name + "::'" : "Import '" + target + "'";

                if ("::" + *name != written) {
                    uint32_t length = end_of(path.segments[count - 1]) - path.loc().offset;
                    edits.push_back({.at = path.loc(), .length = length, .text = *name});
                }

                offer(module, title, edits);
            }
        }
    }
}

void offer_declared_name(const Module &module, const Import &import, const Ident &name) {
    if (exported_declarations(*import.target, name.name).size() != 1) {
        return;  // ambiguous
    }

    // A `*` lists all it can already.
    if (!import.is_wildcard) {
        offer(module, "Add '" + name.name + "' to the import of '" + import.module_name() + "'",
              {list_edit(module, import, name.name)});
    }

    offer(module, "Write '" + import.binding + "::" + name.name + "'",
          {{.at = name.loc, .text = import.binding + "::"}});
}

void error_out_of_scope(const Module &module, const Loc &loc, const std::string &message, const std::string &name,
                        const Module *impl_module) {
    error(loc, message + (impl_module != nullptr ? out_of_scope_hint(name, *impl_module) : ""));

    if (impl_module != nullptr) {
        offer_import(module, impl_module->name);
    }
}

void offer_missing_functions(const Program &program, const ImplInfo &impl, const std::vector<const Decl *> &missing) {
    if (missing.empty() || !fixes_enabled()) {
        return;
    }

    const ImplDecl &block = *impl.decl;
    DeclarationWriter writer{.program = program, .module = *impl.module, .trait = impl.trait};

    for (size_t i = 0; i < block.trait.type_args.size(); i++) {
        writer.trait_args.push_back(writer.argument(*block.trait.type_args[i], block.trait.type_arg_types[i]));
    }

    if (std::optional<std::string> text = writer.definitions(missing)) {
        writer.edits.push_back(impl_edit(block, *text));
        offer(*impl.module, "Add the missing functions of '" + impl.trait->name + "'", writer.edits);
    }
}

void offer_impl(const Program &program, const Module &module, const Loc &loc, const SemType *type, const Symbol &trait,
                const std::vector<const SemType *> &trait_args) {
    const Symbol *declared = type->kind == SemKind::Tag ? type->tag->sym : nullptr;

    // An impl stands in its trait's module or its struct's, or anywhere for a C struct (spec 3.5).
    if (!fixes_enabled() || type->kind != SemKind::Tag || type->tag->kind != TagKind::Struct || is_float_trait(trait) ||
        !(declared == nullptr || declared->is_c_struct() || declared->module == &module || trait.module == &module)) {
        return;
    }

    DeclarationWriter writer{.program = program, .module = module, .trait = &trait};
    std::string args;

    for (const SemType *arg : trait_args) {
        bool word = arg->quals == 0 && arg->kind != SemKind::Pointer;  // else `const T` would mean another type
        writer.trait_args.push_back(word ? writer.type_text(arg) : std::nullopt);
        args += (args.empty() ? "<" : ", ") + writer.trait_args.back().value_or("");
    }

    std::vector<const Decl *> functions;
    std::ranges::copy(trait.trait_def->items | std::views::transform(&DeclGroup::decls) | std::views::join,
                      std::back_inserter(functions));

    // A method cannot have the name of a field (spec 3.4). A Cove struct's fields may not be read yet, a C one's are.
    bool clashes = std::ranges::any_of(functions, [&](const Decl *each) {
        auto same = [&](const Decl *field) { return field->name.name == each->name.name; };
        auto holds = [&](const DeclGroup *member) { return std::ranges::any_of(member->decls, same); };
        bool own = type->tag->def != nullptr && std::ranges::any_of(type->tag->def->members, holds);

        return each->has_self && (own || reads_field(type, each->name.name));
    });
    std::optional<std::string> name = writer.name_of(trait);
    std::optional<std::string> target = writer.type_text(type);
    std::optional<std::string> text = writer.definitions(functions);

    if (name && target && text && !clashes &&
        std::ranges::all_of(writer.trait_args, &std::optional<std::string>::has_value)) {
        std::string head = "impl " + *name + args + (args.empty() ? "" : ">") + " for " + *target;
        writer.edits.push_back(declaration_edit(module, loc, head + (text->empty() ? " {}" : " {\n" + *text + "}")));
        offer(module, "Implement '" + trait.name + "' for '" + *target + "'", writer.edits);
    }
}

} // namespace cove
