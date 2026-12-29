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
    const std::string &name = finding.path->segments.back().name;

    return finding.is_tag ? c_tag_key(finding.tag_kind, name) : name;
}

} // namespace

std::optional<CAnswer> c_name_answer(const Program &program, const Module &module, const NamePath &path) {
    auto unknown = [&](const NameFinding &finding) {
        return finding.path == &path && finding.problem == NameProblem::Unknown;
    };

    if (std::ranges::none_of(module.name_findings, unknown)) {
        return std::nullopt;
    }

    const std::string &problem = program.c_reader->name_question(module, path.segments.back().name).problem;

    return problem.empty()                 ? CAnswer::Known
           : problem == BUILTIN_NOT_CALLED ? CAnswer::Builtin
           : problem == UNPARSED_FLAGS     ? CAnswer::CannotTell
                                           : CAnswer::Unknown;
}

const Module *exposing_module(const Program &program, const Module &module, const std::string &key) {
    auto exposes = [&](const Module *other) {
        return other != &module && other->c_exposed.contains(key) &&
               std::ranges::count(module.imports.imports, other, &Import::target) == 0;
    };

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
        for (const CPart &part : context.parts) {
            if (auto tag = part.names->tags.find(key); tag != part.names->tags.end()) {
                return tag->second.tag;
            }
        }
    }

    return nullptr;
}

/** The last component of `path`, which does not differ between machines as libclang's paths of system files do. */
std::string last_part(const std::string &path) {
    return path.substr(path.rfind('/') + 1);
}

/**
 * Where to find a C name or tag that `module` cannot see (spec 2.2, 2.4): "; module 'm' exposes it: import it"; when
 * no module exposes it and another module's header line brings it, which makes it visible to `module` as `module`
 * reads that header (not CFound::hidden), that the module does not export it, with the lines to write; or else
 * ": 'f.h' declares it, which " and `brought`, said of the header that brings that file.
 */
std::string where_to_find(const Program &program, const Module &module, const NameFinding &finding,
                          const std::string &brought) {
    std::string key = finding_key(finding);

    if (const Module *exposing = exposing_module(program, module, key)) {
        return "; module '" + exposing->name + "' exposes it: import it";
    }

    // A name is in this module's C file (NotVisible); a tag may be only in another's (NotInCFile), its TagInfo's.
    const CMeaning &found = c_meaning(module, key);
    const CFound &in_file = finding.is_tag ? found.tag : found.reads(finding.as_type, finding.called);
    const Module *owner = in_file.line != nullptr ? in_file.line->module : nullptr;
    std::string line_header = in_file.line != nullptr ? in_file.line->import->header : "";
    auto direct = [&](const Import &each) { return each.target == owner; };

    // Only where the header line makes the name visible to this module, as this module reads it, so that importing it
    // helps; `export c` there helps only a direct importer, of a module of the source root that sees the name, as a
    // library module's file is not the user's to edit.
    if (owner != nullptr && owner != &module && !in_file.hidden) {
        bool editable =
            owner->in_source_root && owns(*owner, key) && std::ranges::any_of(module.imports.imports, direct);
        std::string fix =
            editable ? ", or 'export c \"" + line_header + "\";' in module '" + owner->name + "'" : "";

        return "; module '" + owner->name + "' imports \"" + line_header +
               "\" but does not export it: write 'import c \"" + line_header + "\";' here" + fix;
    }

    std::string header = in_file.line != nullptr ? "'" + in_file.line->import->header + "' " : "";
    const TagInfo *tag = found.tag_info != nullptr ? found.tag_info : first_c_tag(program, key);
    std::string file = !finding.is_tag ? in_file.name->file : tag != nullptr ? tag->c_place.file : "";

    return ": '" + last_part(file) + "' declares it, which " + header + brought;
}

/** Suggest for `finding`, an Unknown one, a keyword, a local or, where none hides it, a name of the module. */
void suggest_name(const Module &module, const NameFinding &finding) {
    using Names = std::vector<std::string>;
    Names more = finding.as_type ? Names{"void", "char", "short", "int", "long", "float", "double", "unsigned", "bool"}
                                 : Names{"nullptr", "true", "false"};
    const Names keywords = more;
    std::ranges::copy(finding.near | std::views::keys, std::back_inserter(more));

    suggest_spelling(module, finding.path->segments.back(), more, [&](const std::string &meant) {
        bool called = finding.use == NameUse::Callee;

        if (auto near = finding.near.find(meant); near != finding.near.end()) {
            const auto &[local, ref] = *near;
            const SemType *type = ref.decl() != nullptr    ? ref.decl()->sem
                                  : ref.param() != nullptr ? ref.param()->sem
                                                           : nullptr;

            return ref != Binding{} && (!called || is_callable(type));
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
void report_unknown(const Program &program, const Module &module, const NameFinding &finding) {
    const NamePath &path = *finding.path;
    const std::string &name = path.segments.back().name;
    auto answer = c_name_answer(program, module, path);

    if (answer == CAnswer::CannotTell) {
        warning(path.loc(), "Cove cannot tell whether '" + name + "' is declared: " + UNPARSED_FLAGS + " (spec 2.4)");
    } else if (answer == CAnswer::Unknown) {
        std::string what = finding.as_type               ? "a declared type"
                           : finding.discards != nullptr ? "declared; to drop a result, write '(void)', not '_ ='"
                                                         : "declared";
        error(path.loc(), "'" + name + "' is not " + what + " (spec 2.4)");

        if (finding.discards != nullptr) {
            uint32_t through_equals = finding.discards->loc.offset + 1 - path.loc().offset;
            offer(module, "Replace '_ =' with '(void)'", {{path.loc(), through_equals, "(void)"}});
        }

        note_declaring_modules(program, module, path.segments.back(), finding.as_type ? NameUse::Type : NameUse::Value);
        suggest_name(module, finding);

        // The header clang records for a C library function, if including it after the C file declares it (spec 2.4).
        const std::string &hint = program.c_reader->name_question(module, name).note;
        bool named = !finding.as_type && hint.starts_with(INCLUDE_HEADER);
        std::string header = named ? hint.substr(INCLUDE_HEADER.size(), hint.find('>') - INCLUDE_HEADER.size()) : "";

        if (named && program.c_reader->name_question(module, name, header).problem.empty()) {
            note(path.loc(), "the C compiler knows '" + name + "' as a function of the C library that \"" + header +
                                 "\" declares: write 'import c \"" + header + "\";' (spec 2.4)");
        } else {
            offer_function(program, module, path.segments.back(), nullptr);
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

} // namespace

void report_passed_other(const NamePath &path, const PassedOther &other) {
    const std::string &name = path.segments.back().name;
    bool alike = other.name && other.read.definition == other.name->definition;  // where only the values tell
    auto shown = [&](const CName &c) {
        std::string text = c.kind == CKind::Macro && !alike ? c.definition
                           : c.constant                     ? other.key + " = " + decimal_text(*c.constant)
                                                            : describe_type(c.type);

        return "'" + text + (c.file.empty() ? "'" : "' in '" + last_part(c.file) + "'");
    };
    std::string written = (other.untold ? "Cove cannot tell whether '" : "'") +
                          (path.is_qualified() ? path.segments[0].name + "::" : "") + name;
    std::string by = "module '" + other.module->name + "' does";
    std::string instead = other.name ? "not " + shown(*other.name) + " as " + by : "which " + by + " not pass on";
    written += other.key != name ? "', through '" + other.key + "'," : "'";
    warning(path.segments[0].loc, written + " reads " + shown(other.read) + ", " + instead + ": this module's C " +
                                      "holds only one " + (other.name ? "of them" : "'" + name + "'") + " (spec 2.4)");
}

namespace {

/**
 * Warn that `finding`, a Replaced one, reads what a header `module` does not see gives the name (spec 2.4), in place of
 * what: with how to get that back, but where a conditional skips the declaration, which nothing gives back.
 */
void report_replaced(const Module &module, const NameFinding &finding) {
    const std::string &name = finding.path->segments.back().name;

    if (auto other = passed_other(module, *finding.path, finding.as_type, finding.called)) {
        report_passed_other(*finding.path, *other);

        return;
    }

    const CMeaning &meaning = c_meaning(module, name);
    const CFound &read = meaning.reads(finding.as_type, finding.called);
    const CName &seen = *meaning.replaced_name(finding.as_type, finding.called);
    bool macro = read.name->kind == CKind::Macro;
    bool seen_macro = seen.kind == CKind::Macro;
    auto place = [](const CName &c) {
        return std::string(c.kind == CKind::Macro ? "macro" : "declaration") +
               (c.command_line ? " a '-D' flag defines" : " in '" + last_part(c.file) + "'");
    };
    std::string brought = read.line->module != &module
                              ? "which module '" + read.line->module->name + "' brings"
                              : "which '" + read.line->import->header + "' includes but does not make visible";
    std::string header = " in a header this module imports itself, after its others, ";
    std::string fix = seen_macro && macro ? "; '#undef " + name + "' and that '#define' again," + header + "give it back"
                      : seen_macro        ? "; that '#define' again," + header + "gives it back"
                      : macro && &seen != meaning.replaced
                          ? "; '#undef " + name + "'" + header + "gives the declaration back"
                          : "";
    warning(finding.path->loc(), "'" + name + "' reads the " + place(*read.name) + ", " + brought + ", not the " +
                                     place(seen) + fix + " (spec 2.4)");
}

/** Report one finding other than an Unknown one (spec 2.2, 2.4). */
void report_finding(const Program &program, const Module &module, const NameFinding &finding) {
    const NamePath &path = *finding.path;
    std::string key = finding_key(finding);

    switch (finding.problem) {
    case NameProblem::WrongKind:
        if (path.to.c_name() != nullptr && c_meaning(module, key).replaced_name(finding.as_type, finding.called)) {
            error(path.loc(), macro_collision_message("'" + key + "'", *path.to.c_name(), false));
            break;
        }

        error(path.loc(), "'" + key + "' is " + (finding.as_type ? "not a type" : "a type, not a value") + " (spec 2.4)");
        break;
    case NameProblem::Unexpanded:
        error(path.loc(), "'" + key + "' names only a function-like macro, and C leaves it a name here, which nothing "
                                      "declares (spec 2.4)");
        break;
    case NameProblem::Replaced:
    case NameProblem::NotVisible: {
        if (size_t i = unreadable_own_line(module); i < module.c_file_lines.size()) {
            warning(path.loc(), "Cove cannot tell whether " +
                                    std::string(finding.problem == NameProblem::Replaced ? "what C reads as '" : "'") +
                                    key + "' is visible here: '" + module.c_file_lines[i].import->header +
                                    "' may declare it alone, but does not compile alone: " +
                                    module.c_context->unreadable[i] + " (spec 2.4)");

            return;
        }

        if (finding.problem == NameProblem::Replaced) {
            report_replaced(module, finding);
            break;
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
        note_imported_declaration(module, path.segments.back(), finding.use);
    }

    if (const Module *exposing = unseen ? exposing_module(program, module, key) : nullptr) {
        offer_import(module, exposing->name);
    }
}

/**
 * Report an UntoldArgument finding, a name argument whose use libclang cannot tell (spec 2.4), as a warning: when its
 * callee is a C macro that libclang does not expand after the module's C file, or a name that nothing the frontend
 * reads declares and that the C compiler knows, a builtin among them (c_name_answer); nothing when the compiler does
 * not know the callee, whose own error says more.
 */
void report_untold(const Program &program, const Module &module, const NameFinding &finding) {
    const NamePath &callee = *finding.callee;
    const std::string &name = callee.segments.back().name;
    auto answer = callee.to.c_name() == nullptr ? c_name_answer(program, module, callee) : std::nullopt;
    bool known = answer == CAnswer::Known || answer == CAnswer::Builtin;
    std::string why = callee.to.c_name() != nullptr ? "does not expand '" + name + "' after this module's C file"
                                                    : "does not know '" + name +
                                                          "', which only the C compiler declares";

    if (callee.to.c_name() != nullptr || known) {
        const std::string &argument = finding.path->segments.back().name;
        warning(finding.path->loc(), "Cove cannot tell how '" + name + "' uses '" + argument + "': libclang, through " +
                                         "which Cove reads C, " + why + ", so '" + argument + "' is left to the C " +
                                         "compiler (spec 2.4)");
    }
}

} // namespace

void report_names(const Program &program) {
    for (const auto &module : program.modules) {
        for (const NameFinding &finding : module->name_findings) {
            if (finding.problem == NameProblem::MacroReplacesName) {
                const std::string &name = finding.local.name;
                std::string subject = finding.called ? "'" + name + "'"
                                      : finding.field ? "'" + name + "' cannot be a field name in this module"
                                                      : "'" + name + "' cannot be a local, a parameter or a label " +
                                                            "in this module";
                error(finding.local.loc, macro_collision_message(subject, *finding.macro, finding.called));
            } else if (finding.problem == NameProblem::UntoldArgument) {
                report_untold(program, *module, finding);
            } else if (finding.problem == NameProblem::Unknown) {
                report_unknown(program, *module, finding);
            } else if (finding.problem != NameProblem::Replaced || !finding.path->printing_settles) {
                report_finding(program, *module, finding);  // else settle_expansion does, where C expands the name
            }
        }
    }
}

void settle_expansion(const Program &program, const Module &module, Expr &leaf, uint8_t uses) {
    auto added = static_cast<uint8_t>(uses & ~leaf.uses);
    leaf.uses |= uses;
    bool member = leaf.kind == ExprKind::Member;
    NamePath &path = leaf.name;
    const Ident &name = member ? leaf.access->member : path.segments.back();

    // A C name C leaves a name is the declaration the macro hides, or an error with none; beside that, Untold tells
    // nothing of it, as C calls the name either way.
    if (!member && path.printing_settles) {
        if ((added & Bare) != 0) {
            path.to = path.rare->c_hidden;
        }

        if ((added & Bare) != 0 && path.rare->c_hidden == nullptr) {
            report_finding(program, module, {.path = &path, .as_type = false, .problem = NameProblem::Unexpanded});
        }

        if ((added & Called) != 0 && (passed_other(module, path, false, true) ||
                                      c_meaning(module, name.name).replaced_name(false, true) != nullptr)) {
            report_finding(program, module, {.path = &path, .problem = NameProblem::Replaced, .called = true});
        }

        added = (leaf.uses & Bare) != 0 ? 0 : added;
    } else if ((added & Called) != 0) {
        std::string subject = member ? "the member '" + name.name + "'" : "'" + name.name + "'";
        error(name.loc, macro_collision_message(subject, *c_meaning(module, name.name).macro.name, true));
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

std::string hidden_c_name_message(const std::string &written, const std::string &name, uint32_t line) {
    return "'" + written + "' names the C name '" + name + "', but the generated C would read the local '" + name +
           "' declared on line " + std::to_string(line) + ": rename the local (spec 2.5)";
}

std::string capture_message(const std::string &name, uint32_t line, const std::string &through) {
    return "'" + name + "' cannot be declared here: the defer on line " + std::to_string(line) + " uses that name" +
           through + ", and its copies at later exits would refer to this declaration (spec 7.12)";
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
