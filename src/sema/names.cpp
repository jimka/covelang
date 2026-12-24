// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/names.h"

#include <algorithm>
#include <ranges>

#include "sema/c_headers.h"
#include "sema/fixes.h"
#include "sema/lookup.h"
#include "sema/module_names.h"
#include "support/diag.h"

namespace cove {

namespace {

/** The C name or tag a finding is about, as messages spell it: `printf`, `struct tm`. */
std::string finding_key(const NameFinding &finding) {
    const std::string &name = finding.path->segments[0].name;

    return finding.is_tag ? c_tag_key(finding.tag_kind, name) : name;
}

} // namespace

const Module *exposing_module(const Program &program, const Module &module, const std::string &key) {
    auto exposes = [&](const Module *other) { return other != &module && other->c_exported.has(key); };

    for (const CHeaderLine &line : module.c_file_lines) {
        if (exposes(line.module)) {
            return line.module;
        }
    }

    for (const Module *other : program.build_order | std::views::join) {
        if (exposes(other)) {
            return other;
        }
    }

    return nullptr;
}

namespace {

/** The TagInfo the first C file of the program that declares the tag `key` means by it, or null. */
const TagInfo *first_c_tag(const Program &program, const std::string &key) {
    for (const Context &context : program.c_contexts | std::views::values) {
        for (size_t index = 0; index < context.names.size() + context.hidden.size(); ++index) {
            if (auto tag = context.entry(index).tags.find(key); tag != context.entry(index).tags.end()) {
                return tag->second.tag;
            }
        }
    }

    return nullptr;
}

/**
 * The file that declares the C name or tag of `finding`, by its last path component, which does not differ between
 * machines as libclang's absolute paths of system files do, from `entry`, the entry of the module's C file that holds
 * it: a tag's from the TagInfo it means there, or, for a tag only other C files declare, the first one's, a name's
 * from its CName.
 */
std::string file_name(const Program &program, const CDeclarations &entry, const NameFinding &finding) {
    std::string key = finding_key(finding);
    auto in_entry = finding.is_tag ? entry.tags.find(key) : entry.tags.end();
    const TagInfo *tag = in_entry != entry.tags.end() ? in_entry->second.tag
                         : finding.is_tag              ? first_c_tag(program, key)
                                                       : nullptr;
    const std::string &name = finding.path->segments[0].name;
    std::string path = tag != nullptr ? tag->c_place.file : "";

    for (const auto *names : {&entry.macros, &entry.typedefs, &entry.values}) {
        if (auto found = names->find(name); tag == nullptr && found != names->end()) {
            path = found->second.file;
        }
    }

    return path.substr(path.rfind('/') + 1);
}

/**
 * Where to find a C name or tag that `module` cannot see (spec 2.2, 2.4): "; module 'm' exposes it: import it"; when
 * no module exposes it and another module's header line brings it, which makes it visible to `module` as `module`
 * reads that header (not CFileDeclaration::hidden), that the module does not export it, with the lines to write; or
 * else ": 'f.h' declares it, which " and `brought`, said of the header that brings that file.
 */
std::string where_to_find(const Program &program, const Module &module, const NameFinding &finding,
                          const std::string &brought) {
    std::string key = finding_key(finding);

    if (const Module *exposing = exposing_module(program, module, key)) {
        return "; module '" + exposing->name + "' exposes it: import it";
    }

    // A name is in this module's C file (NotVisible); a tag may be only in another's (NotInCFile), its TagInfo's.
    CFileDeclaration in_file = find_in_c_file(module, key);
    const Module *owner = in_file.line != nullptr ? in_file.line->module : nullptr;
    std::string line_header = in_file.line != nullptr ? in_file.line->import->header : "";
    auto direct = [&](const Import &each) { return each.target == owner; };

    // Only where the header line makes the name visible to this module, as this module reads it, so that importing it
    // helps; `export c` there helps only a direct importer, of a module of the source root that sees the name, as a
    // library module's file is not the user's to edit.
    if (owner != nullptr && owner != &module && !in_file.hidden) {
        bool editable =
            owner->in_source_root && owner->c_own.has(key) && std::ranges::any_of(module.imports.imports, direct);
        std::string fix =
            editable ? ", or 'export c \"" + line_header + "\";' in module '" + owner->name + "'" : "";

        return "; module '" + owner->name + "' imports \"" + line_header +
               "\" but does not export it: write 'import c \"" + line_header + "\";' here" + fix;
    }

    std::string header = in_file.line != nullptr ? "'" + in_file.line->import->header + "' " : "";
    const CDeclarations none;
    const CDeclarations *entry = in_file.entry != nullptr ? in_file.entry : &none;

    return ": '" + file_name(program, *entry, finding) + "' declares it, which " + header + brought;
}

/** Suggest for `finding`, an Unknown one, a keyword, a local or, where none hides it, a name of the module. */
void suggest_name(const Module &module, const NameFinding &finding) {
    using Names = std::vector<std::string>;
    Names more = finding.as_type ? Names{"void", "char", "short", "int", "long", "float", "double", "unsigned", "bool"}
                                 : Names{"nullptr", "true", "false"};
    const Names keywords = more;
    std::ranges::copy(finding.near | std::views::keys, std::back_inserter(more));

    suggest_spelling(module, finding.path->segments[0], more, [&](const std::string &meant) {
        bool called = finding.use == NameUse::Callee;

        if (auto near = finding.near.find(meant); near != finding.near.end()) {
            const auto &[local, ref] = *near;
            const SemType *type = ref.decl != nullptr ? ref.decl->sem : ref.param != nullptr ? ref.param->sem : nullptr;

            return ref != LocalRef{} && (!called || is_callable(type));
        }

        return (!called && std::ranges::find(keywords, meant) != keywords.end()) ||
               (meant != "main" && names_use(module, meant, finding.use));
    });
}

/**
 * Report one Unknown finding by the C compiler's answer: not declared, with notes for the modules that declare
 * it and for the header of a C library function, a builtin used as a type, which is not one, or declared by C but given
 * type arguments.
 */
void report_unknown(const Program &program, const Module &module, const NameFinding &finding, CAnswer answer,
                    const std::string &problem) {
    const NamePath &path = *finding.path;
    const std::string &name = path.segments[0].name;

    if (answer == CAnswer::CannotTell) {
        warning(path.loc(), "Cove cannot tell whether '" + name + "' is declared: " + problem + " (spec 2.4)");
    } else if (answer == CAnswer::Unknown) {
        std::string what = finding.as_type ? "a declared type" : "declared";
        error(path.loc(), "'" + name + "' is not " + what + " (spec 2.4)");
        note_declaring_modules(program, module, path.segments[0], finding.as_type ? NameUse::Type : NameUse::Value);
        suggest_name(module, finding);

        auto header = program.c_library_headers.find(name);

        // The header clang records for a C library function, if including it after the C file declares it (spec 2.4).
        if (header != program.c_library_headers.end() && !finding.as_type &&
            program.c_reader->name_question(module, name, header->second).problem.empty()) {
            note(path.loc(), "the C compiler knows '" + name + "' as a function of the C library that \"" +
                                 header->second + "\" declares: write 'import c \"" + header->second +
                                 "\";' (spec 2.4)");
        } else {
            offer_function(program, module, path.segments[0], nullptr);
        }
    } else if (answer == CAnswer::Builtin && finding.as_type) {
        error(path.loc(), "'" + name + "' is not a type (spec 2.4)");
    } else if (!path.type_args.empty()) {
        error(path.loc(), "'" + name + "' is not generic, so it takes no type arguments (spec 8.3)");
    }
}

/**
 * The first of `module`'s own header lines whose header, read alone, does not compile (Context::unreadable), so that
 * Cove cannot tell what it would make visible; `c_file_lines.size()` for none.
 */
size_t unreadable_own_line(const Module &module) {
    for (size_t i = 0; i < module.c_file_lines.size(); ++i) {
        if (!module.c_context->unreadable[i].empty() && own_import(module, module.c_file_lines[i]) != nullptr) {
            return i;
        }
    }

    return module.c_file_lines.size();
}

/** Report one finding other than an Unknown one (spec 2.2, 2.4). */
void report_finding(const Program &program, const Module &module, const NameFinding &finding) {
    const NamePath &path = *finding.path;
    std::string key = finding_key(finding);

    switch (finding.problem) {
    case NameProblem::WrongKind:
        error(path.loc(), "'" + key + "' is " + (finding.as_type ? "not a type" : "a type, not a value") + " (spec 2.4)");
        break;
    case NameProblem::Unexpanded:
        error(path.loc(), "'" + key + "' names only a function-like macro, and C leaves it a name here, which nothing "
                                      "declares (spec 2.4)");
        break;
    case NameProblem::NotVisible: {
        if (size_t i = unreadable_own_line(module); i < module.c_file_lines.size()) {
            warning(path.loc(), "Cove cannot tell whether '" + key + "' is visible here: '" +
                                    module.c_file_lines[i].import->header +
                                    "' may declare it alone, but does not compile alone: " +
                                    module.c_context->unreadable[i] + " (spec 2.4)");

            return;
        }

        std::string where = where_to_find(program, module, finding, "includes but does not make visible");
        warning(path.loc(), "'" + key + "' is not visible here" + where +
                                (where.starts_with(";") ? " (spec 2.2)" : " (spec 2.4)"));
        break;
    }
    case NameProblem::NotInCFile:
        error(path.loc(), "'" + key + "' is not declared in this module's C" +
                              where_to_find(program, module, finding, "no header of this module's C includes") +
                              " (spec 2.4)");
        break;
    case NameProblem::Unknown:
    case NameProblem::MacroReplacesName:
    case NameProblem::UntoldArgument:
        break;
    }

    bool unseen = finding.problem == NameProblem::NotVisible || finding.problem == NameProblem::NotInCFile;

    if (unseen && !finding.is_tag) {
        note_imported_declaration(module, path.segments[0], finding.use);
    }

    if (const Module *exposing = unseen ? exposing_module(program, module, key) : nullptr) {
        offer_import(module, exposing->name);
    }
}

/**
 * Report an UntoldArgument finding, a name argument whose use libclang cannot tell (spec 2.4), as a warning: when its
 * callee is a C macro that libclang does not expand after the module's C file, or a name that nothing the frontend
 * reads declares and that the C compiler knows, a builtin among them (`answers`, null when none was asked); nothing
 * when the compiler does not know the callee, whose own error says more.
 */
void report_untold(const NameFinding &finding, const std::unordered_map<std::string, CAnswer> *answers) {
    const NamePath &callee = *finding.callee;
    const std::string &name = callee.segments.back().name;
    auto answer = answers != nullptr && answers->contains(callee.segments[0].name) ? answers->at(callee.segments[0].name)
                                                                                    : CAnswer::Unknown;
    bool known = answer == CAnswer::Known || answer == CAnswer::Builtin;
    std::string why = callee.c_decl != nullptr ? "does not expand '" + name + "' after this module's C file"
                                               : "does not know '" + name + "', which only the C compiler declares";

    if (callee.c_decl != nullptr || known) {
        const std::string &argument = finding.path->segments[0].name;
        warning(finding.path->loc(), "Cove cannot tell how '" + name + "' uses '" + argument + "': libclang, through " +
                                         "which Cove reads C, " + why + ", so '" + argument + "' is left to the C " +
                                         "compiler (spec 2.4)");
    }
}

} // namespace

std::vector<std::vector<std::string>> unknown_names(const Program &program) {
    std::vector<std::vector<std::string>> names(program.modules.size());
    bool any = false;

    for (const auto &module : program.modules) {
        std::vector<std::string> &own = names[static_cast<size_t>(module->index)];

        for (const NameFinding &finding : module->name_findings) {
            std::string query = finding.problem == NameProblem::Unknown ? finding.path->segments[0].name : "";

            if (!query.empty() && std::ranges::find(own, query) == own.end()) {
                own.push_back(query);
                any = true;
            }
        }
    }

    return any ? names : std::vector<std::vector<std::string>>{};
}

void report_names(const Program &program) {
    const std::vector<std::unordered_map<std::string, CAnswer>> &answers = program.c_name_answers;

    for (const auto &module : program.modules) {
        for (const NameFinding &finding : module->name_findings) {
            auto index = static_cast<size_t>(module->index);

            if (finding.problem == NameProblem::MacroReplacesName) {
                const std::string &name = finding.local.name;
                std::string subject = finding.called ? "'" + name + "'"
                                      : finding.field ? "'" + name + "' cannot be a field name in this module"
                                                      : "'" + name + "' cannot be a local, a parameter or a label " +
                                                            "in this module";
                error(finding.local.loc, macro_collision_message(subject, *finding.macro, finding.called));
            } else if (finding.problem == NameProblem::UntoldArgument) {
                report_untold(finding, index < answers.size() ? &answers[index] : nullptr);
            } else if (finding.problem == NameProblem::Unknown) {
                const auto &own = answers.at(static_cast<size_t>(module->index));
                report_unknown(program, *module, finding, own.at(finding.path->segments[0].name),
                               program.c_names_problem);
            } else {
                report_finding(program, *module, finding);
            }
        }
    }
}

void settle_expansion(const Program &program, const Module &module, Expr &leaf, uint8_t uses) {
    auto added = static_cast<uint8_t>(uses & ~leaf.uses);
    leaf.uses |= uses;
    bool member = leaf.kind == ExprKind::Member;
    NamePath &path = leaf.name;
    const Ident &name = member ? leaf.member : path.segments.back();

    // A C name C leaves a name is the declaration the macro hides, or an error with none; beside that, Untold tells
    // nothing of it, as C calls the name either way.
    if (!member && path.printing_settles) {
        if ((added & Bare) != 0) {
            path.c_decl = path.c_hidden;
        }

        if ((added & Bare) != 0 && path.c_hidden == nullptr) {
            report_finding(program, module, {.path = &path, .as_type = false, .problem = NameProblem::Unexpanded});
        }

        added = (leaf.uses & Bare) != 0 ? 0 : added;
    } else if ((added & Called) != 0) {
        std::string subject = member ? "the member '" + name.name + "'" : "'" + name.name + "'";
        error(name.loc, macro_collision_message(subject, *macro_at(program, module, name.name), true));
    }

    if ((added & Untold) != 0) {
        warning(name.loc, "Cove cannot tell whether C expands the function-like macro '" + name.name + "' here: " +
                              "libclang's expansion of the macro call it is passed to does not show it (spec 2.4)");
    }
}

std::string unknown_shape_message(const std::string &name, const std::string &consequence) {
    return "Cove cannot tell which of the definitions of '" + name + "' is in effect here, so " + consequence +
           " (spec 2.4)";
}

std::string macro_collision_message(const std::string &subject, const CName &macro, bool called,
                                    const std::string &fix) {
    std::string kind = macro.function_like ? "function-like macro" : "macro";
    std::string file = macro.file.substr(macro.file.rfind('/') + 1);
    std::string defines = !file.empty()          ? "'" + file + "' defines it as a " + kind
                          : macro.command_line ? "a '-D' flag defines it as a " + kind
                                               : "the C compiler predefines it as a " + kind;

    return called ? subject + " is called here, but " + defines + ", which the C preprocessor expands at this call" +
                        fix + " (spec 2.4)"
                  : subject + ": " + defines + ", which replaces it in the generated C" + fix + " (spec 2.4)";
}

} // namespace cove
