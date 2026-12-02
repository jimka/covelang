// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/names.h"

#include <algorithm>
#include <ranges>

#include "sema/lookup.h"
#include "support/diag.h"

namespace cove {

namespace {

/** The C name or tag a finding is about, as messages spell it: `printf`, `struct tm`. */
std::string finding_key(const NameFinding &finding) {
    const std::string &name = finding.path->segments[0].name;

    return finding.is_tag ? c_tag_key(finding.tag_kind, name) : name;
}

/**
 * The module that exposes the C name or tag `key` to its importers (spec 2.2): the first of the modules of `module`'s
 * C file's header lines whose exports hold it, else the first in build order whose do, so a module that imports
 * `module` comes last; null if none.
 */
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
 * Where to find a C name or tag that `module` cannot see (spec 2.2, 2.4): "; module 'm' exposes it: import it", or,
 * when no module exposes it, ": 'f.h' declares it, which " and `brought`, said of the header that brings that file.
 */
std::string where_to_find(const Program &program, const Module &module, const NameFinding &finding,
                          const std::string &brought) {
    std::string key = finding_key(finding);

    if (const Module *exposing = finding_exposer(program, module, finding)) {
        return "; module '" + exposing->name + "' exposes it: import it";
    }

    // A name is in this module's C file (NotVisible); a tag may be only in another's (NotInCFile), its TagInfo's.
    CFileDeclaration in_file = find_in_c_file(module, key);
    std::string header = in_file.line != nullptr ? "'" + in_file.line->import->header + "' " : "";
    const CDeclarations none;
    const CDeclarations *entry = in_file.entry != nullptr ? in_file.entry : &none;

    return ": '" + file_name(program, *entry, finding) + "' declares it, which " + header + brought;
}

/** The message of a finding about a name of the module's own preprocessor line (spec 2.4). */
std::string own_line_message(const Module &module, const NameFinding &finding) {
    std::string key = finding_key(finding);
    std::string head = "'" + key + "' comes from this file's preprocessor line on line " +
                       std::to_string(finding.line) + ", which ";

    if (finding.problem == NameProblem::OwnLineInHeader) {
        bool type = finding.printed == Printed::TypesHeader;
        std::string what = type ? "type" : "declaration";
        std::string fix = finding.printed == Printed::ModuleHeader ? "make it 'static', or " : "";

        return head + "the modules that import this one do not see, but Cove prints this " + what +
               " into the header they include; " + fix + "take '" + key + "' from an 'import c' header (spec 2.4)";
    }

    const Token &kept = *module.kept_in_place;
    std::string word = "'#" + directive_name(kept.text) + "'";

    std::string printed = finding.printed == Printed::CopyPrototype ? "the prototype of this call's copy"
                                                                    : "this declaration";

    return head + "stays in place below the " + word + " on line " + std::to_string(kept.loc.line) +
           " inside Cove code, but Cove prints " + printed + " before the module's code; move the line above that " +
           word + " (spec 2.4)";
}

/** The word of `module`'s own preprocessor line on `line`, `undef` for `#undef X`. */
std::string directive_word(const Module &module, uint32_t line) {
    auto on_line = [&](const Token &token) { return token.kind == TokenKind::Directive && token.loc.line == line; };
    auto found = std::ranges::find_if(module.tokens, on_line);

    return found != module.tokens.end() ? directive_name(found->text) : "";
}

/** After `name` was reported as not declared, a note naming the first import whose module declares it (spec 2.5). */
void note_imported_declaration(const Module &module, const NamePath &path) {
    const std::string &name = path.segments[0].name;

    for (const Import &import : module.imports.imports) {
        auto exported = [](const Symbol *sym) { return !sym->is_static; };

        if (import.target != nullptr && std::ranges::any_of(exported_declarations(*import.target, name), exported)) {
            const std::string &target = import.target->name;
            note(path.loc(), "'" + name + "' is declared in module '" + target + "': write '" + import.binding + "::" +
                                 name + "', or list it, as in 'import " + target + " { " + name + " };' (spec 2.5)");

            return;
        }
    }
}

/** Report one Unknown finding by the C compiler's answer. */
void report_unknown(const Program &program, const Module &module, const NameFinding &finding, CAnswer answer,
                    const std::string &problem) {
    const NamePath &path = *finding.path;
    const std::string &name = path.segments[0].name;

    if (answer == CAnswer::CannotTell) {
        warning(path.loc(), "Cove cannot tell whether '" + name + "' is declared: " + problem + " (spec 2.4)");
    } else if (answer == CAnswer::Unknown) {
        std::string what = finding.as_type ? "a declared type" : "declared";
        error(path.loc(), "'" + name + "' is not " + what + " (spec 2.4)");
        note_imported_declaration(module, path);

        if (const Module *exposing = exposing_module(program, module, name)) {
            note(path.loc(), "'" + name + "' is a C name that module '" + exposing->name + "' exposes: import it " +
                                 "(spec 2.2)");
        }
    }
}

/** Report one finding other than an Unknown one (spec 2.2, 2.4). */
void report_finding(const Program &program, const Module &module, const NameFinding &finding) {
    const NamePath &path = *finding.path;
    std::string key = finding_key(finding);

    switch (finding.problem) {
    case NameProblem::TooEarly:
        error(path.loc(), "'" + key + "' is used before the preprocessor line on line " +
                              std::to_string(finding.line) + " that brings it (spec 2.4)");
        break;
    case NameProblem::WrongKind:
        error(path.loc(), "'" + key + "' is " + (finding.as_type ? "not a type" : "a type, not a value") + " (spec 2.4)");
        break;
    case NameProblem::NotVisible: {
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
    case NameProblem::OwnLineInHeader:
    case NameProblem::OwnLineInPlace:
        error(path.loc(), own_line_message(module, finding));
        break;
    case NameProblem::UndefinedMacro:
        error(path.loc(), "'" + key + "' is a macro that the '#" + directive_word(module, finding.line) + "' on line " +
                              std::to_string(finding.line) + " removes, and no declaration of it is visible here " +
                              "(spec 2.4)");
        break;
    case NameProblem::Unknown:
    case NameProblem::MacroReplacesName:
    case NameProblem::UntoldArgument:
        break;
    }
}

/**
 * Report an UntoldArgument finding, a name argument whose use libclang cannot tell (spec 2.4), as a warning: when its
 * callee is a C macro that libclang does not expand after the module's C file, or a name that nothing the frontend
 * reads declares and that the C compiler knows (`answers`, null when none was asked); nothing when the compiler does
 * not know the callee, whose own error says more.
 */
void report_untold(const Module &module, const NameFinding &finding,
                   const std::unordered_map<std::string, CAnswer> *answers) {
    const NamePath &callee = *finding.callee;
    const std::string &name = callee.segments.back().name;
    bool known = answers != nullptr && answers->contains(c_query(module, callee)) &&
                 answers->at(c_query(module, callee)) == CAnswer::Known;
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

const Module *finding_exposer(const Program &program, const Module &module, const NameFinding &finding) {
    return exposing_module(program, module, finding_key(finding));
}

std::string c_query(const Module &module, const NamePath &path) {
    uint32_t line = path.loc().line;
    auto before = std::ranges::count_if(module.directive_lines, [&](const auto &lines) { return lines.first < line; });

    return std::to_string(before) + " " + path.segments[0].name;
}

std::vector<std::vector<std::string>> unknown_names(const Program &program) {
    std::vector<std::vector<std::string>> names(program.modules.size());
    bool any = false;

    for (const auto &module : program.modules) {
        std::vector<std::string> &own = names[static_cast<size_t>(module->index)];

        for (const NameFinding &finding : module->name_findings) {
            std::string query = finding.problem == NameProblem::Unknown ? c_query(*module, *finding.path) : "";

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
                error(finding.local.loc, macro_collision_message(*module, subject, *finding.macro, finding.called));
            } else if (finding.problem == NameProblem::UntoldArgument) {
                report_untold(*module, finding, index < answers.size() ? &answers[index] : nullptr);
            } else if (finding.problem == NameProblem::Unknown) {
                const auto &own = answers.at(static_cast<size_t>(module->index));
                report_unknown(program, *module, finding, own.at(c_query(*module, *finding.path)),
                               program.c_names_problem);
            } else {
                report_finding(program, *module, finding);
            }
        }
    }
}

void report_redefined_macro(const DeclGroup &line, const std::string &name, bool undefined) {
    error(line.loc, "'" + name + "' is " + (undefined ? "undefined" : "defined again") + " on line " +
                        std::to_string(line.loc.line) + ", but Cove prints a file's preprocessor lines at file scope " +
                        "before its code, so each macro of the file has one meaning in it; give one of them another " +
                        "name (spec 2.4)");
}

std::string unknown_shape_message(const std::string &name, const std::string &consequence) {
    return "Cove cannot tell which of the definitions of '" + name + "' is in effect here, so " + consequence +
           " (spec 2.4)";
}

std::string macro_collision_message(const Module &module, const std::string &subject, const CName &macro, bool called,
                                    const std::string &fix) {
    std::string kind = macro.function_like ? "function-like macro" : "macro";
    std::string file = macro.file.substr(macro.file.rfind('/') + 1);
    std::string line = macro.directive != 0 ? std::to_string(module.directive_lines[macro.directive - 1].first) : "";
    std::string defines = !file.empty()            ? "'" + file + "' defines it as a " + kind
                          : macro.directive != 0 ? "its '#define' on line " + line + " defines it as a " + kind
                          : macro.command_line   ? "a '-D' flag defines it as a " + kind
                                                 : "the C compiler predefines it as a " + kind;

    return called ? subject + " is called here, but " + defines + ", which the C preprocessor expands at this call" +
                        fix + " (spec 2.4)"
                  : subject + ": " + defines + ", which replaces it in the generated C" + fix + " (spec 2.4)";
}

} // namespace cove
