// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/names.h"

#include <algorithm>

#include "sema/lookup.h"
#include "support/diag.h"

namespace cove {

namespace {

/** The preprocessor line of `module` that brings the C name `name`, as its own `#define` or `#include` (spec 2.4). */
uint32_t bringing_line(const Module &module, const std::string &name) {
    const CDeclarations &c = module.c_visible;

    for (const auto *names : {&c.macros, &c.typedefs, &c.values}) {
        if (auto found = names->find(name); found != names->end() && found->second.directive != 0) {
            return module.directive_lines[found->second.directive - 1].first;
        }
    }

    return 0;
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
void report_unknown(const Module &module, const NameFinding &finding, CAnswer answer, const std::string &problem) {
    const NamePath &path = *finding.path;
    const std::string &name = path.segments[0].name;

    if (answer == CAnswer::CannotTell) {
        warning(path.loc(), "Cove cannot tell whether '" + name + "' is declared: " + problem + " (spec 2.4)");
    } else if (answer == CAnswer::Unknown) {
        std::string what = finding.as_type ? "a declared type" : "declared";
        error(path.loc(), "'" + name + "' is not " + what + " (spec 2.4)");
        note_imported_declaration(module, path);
    }
}

} // namespace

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
            std::string query = c_query(*module, *finding.path);

            if (finding.problem == NameProblem::Unknown && std::ranges::find(own, query) == own.end()) {
                own.push_back(query);
                any = true;
            }
        }
    }

    return any ? names : std::vector<std::vector<std::string>>{};
}

void report_names(const Program &program, const std::vector<std::unordered_map<std::string, CAnswer>> &answers,
                  const std::string &problem) {
    for (const auto &module : program.modules) {
        for (const NameFinding &finding : module->name_findings) {
            const NamePath &path = *finding.path;
            const std::string &name = path.segments[0].name;

            if (finding.problem == NameProblem::TooEarly) {
                error(path.loc(), "'" + name + "' is used before the preprocessor line on line " +
                                      std::to_string(bringing_line(*module, name)) + " that brings it (spec 2.4)");
            } else if (finding.problem == NameProblem::WrongKind) {
                error(path.loc(), "'" + name + "' is " + (finding.as_type ? "not a type" : "a type, not a value") +
                                      " (spec 2.4)");
            } else {
                const auto &own = answers.at(static_cast<size_t>(module->index));
                report_unknown(*module, finding, own.at(c_query(*module, path)), problem);
            }
        }
    }
}

} // namespace cove
