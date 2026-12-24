// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/fixes.h"

#include <algorithm>
#include <map>

#include "modules/module_graph.h"
#include "sema/lookup.h"

namespace cove {

namespace {

/** The name an import of `target` binds without an alias, the last segment of `std::io` or of `import std::io`. */
std::string binding_of(const std::string &target) {
    return target.substr(target.find_last_of(": ") + 1);  // npos + 1 is 0
}

/** The offset after `name`. */
uint32_t end_of(const Ident &name) {
    return name.loc.offset + static_cast<uint32_t>(name.name.size());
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

    // Line 0 for the signature's last, which no comment after code stands on.
    if (TextRange doc = doc_comment(module.comments, first.line, 0); doc.line != 0) {
        first = loc_at(*module.file, module.file->line_starts[doc.line - 1] + doc.col - 1);
    }

    return {.at = first, .text = statement + "\n\n"};
}

} // namespace

void offer(const Module &module, const std::string &title, const std::vector<Edit> &edits) {
    if (module.in_source_root) {
        fix(title, edits);
    }
}

std::optional<std::string> reach_module(const Module &module, const std::string &target, std::vector<Edit> &edits) {
    std::string binding = binding_of(target);
    std::string statement = "import " + target + ";";
    bool taken = module.name == target;

    for (const Import &import : module.imports.imports) {
        if (import.kind == ImportKind::Module && import.module_name() == target) {
            return import.binding;
        }

        taken = taken || (import.kind == ImportKind::Module && import.binding == binding);
    }

    for (const Edit &added : edits) {
        if (added.text.starts_with(statement)) {
            return binding;
        }

        taken = taken || binding_of(added.text.substr(0, added.text.find(';'))) == binding;
    }

    if (taken) {
        return std::nullopt;
    }

    edits.push_back(import_edit(module, statement));

    return binding;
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

    bool listed = import.list_open.file != nullptr;
    Loc at = import.end;
    std::string text = (listed ? " " : " { ") + name.name + (listed ? "" : " }");

    if (!import.names.empty()) {
        const ImportedName &last = import.names.back();
        at = loc_at(*module.file, end_of({last.binding, last.binding_loc}));
        text = ", " + name.name;
    } else if (listed) {
        at = loc_at(*module.file, import.list_open.offset + 1);
    }

    // A `*` lists all it can already.
    if (!import.is_wildcard) {
        offer(module, "Add '" + name.name + "' to the import of '" + import.module_name() + "'",
              {{.at = at, .text = text}});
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

} // namespace cove
