// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/parameters.h"

#include <algorithm>
#include <memory>

#include "parse/parser.h"
#include "program.h"
#include "sema/c_headers.h"
#include "sema/types.h"
#include "support/diag.h"

namespace cove {

namespace {

/**
 * What the parser asks about the names of a list that no program declares, which a parameter's type names as any
 * unknown name does: only that `NAME(…)` before a parameter's name is a macro's type, not `T (*name)(…)`.
 */
class UndeclaredNames : public TypeOracle {
public:
    UndeclaredNames() { _macro.type = &_some_type; }

    bool names_type(std::string_view, std::string_view, bool) const override { return false; }
    bool names_generic(std::string_view, std::string_view) const override { return false; }
    bool declares(std::string_view, std::string_view) const override { return false; }
    const CName *function_macro(std::string_view, std::string_view) const override { return nullptr; }
    std::vector<MacroRole> macro_roles(std::string_view, const std::string &) const override { return {}; }

    const MacroAnswer *macro_call(std::string_view, std::string_view name, const std::string &text, const MacroPieces &,
                                  const LocalIsType &) const override {
        return text.compare(name.size(), 2, "(*") == 0 ? nullptr : &_macro;
    }

    bool macro_declares_at_file_scope(std::string_view, std::string_view, const std::string &) const override {
        return false;
    }

private:
    SemType _some_type;
    MacroAnswer _macro;
};

/** The offset of the `)` that closes the first `(` of `tokens`; the last token's when none does. */
size_t closing_offset(const std::vector<Token> &tokens) {
    int depth = 0;
    auto closes = [&depth](const Token &token) {
        depth += static_cast<int>(token.is("(")) - static_cast<int>(token.is(")"));

        return depth == 0 && token.is(")");
    };
    auto close = std::ranges::find_if(tokens, closes);

    return close == tokens.end() ? tokens.back().loc.offset : close->loc.offset;
}

} // namespace

void write_parameters(const std::string &list, std::ostream &out) {
    // In a trait, where a type may be `Self`; the check of the edited text refuses it elsewhere.
    const std::string before = "trait T { static void f(";
    Module module;
    module.file = std::make_unique<SourceFile>(SourceFile{.path = "", .text = before + list + "); }", .line_starts = {0}});
    const SourceFile &file = *module.file;
    const uint32_t size = static_cast<uint32_t>(file.text.size());
    std::vector<Diagnostic> found;
    DiagnosticScope scope(found, loc_at(file, 0), loc_at(file, size));
    bool lexed = lex_module(module);
    bool closed = !lexed || closing_offset(module.tokens) == before.size() + list.size();  // not by a `)` of the list

    if (!closed || !lexed || !parse_module_declarations(module, UndeclaredNames())) {
        out << "refuse\t" << (closed ? escaped_field(found.back().message) : "The brackets do not match.") << '\n';

        return;
    }

    const Type &type = *module.ast.items[0]->trait->items[0]->decl->type;
    size_t from = before.size();
    auto between = [&](size_t begin, size_t end) { return escaped_field(module.file->text.substr(begin, end - begin)); };

    for (size_t i = 0; i < type.params.size(); i++) {
        const Param &param = type.params[i];
        size_t end = i < type.commas.size() ? type.commas[i].offset : type.end_loc.offset;
        size_t declared = end;

        if (param.default_value != nullptr) {
            auto value = std::ranges::find(module.tokens, param.default_value->loc.offset,
                                           [](const Token &token) { return token.loc.offset; });
            declared = std::prev(value)->loc.offset;  // its `=`
        }

        size_t name = param.name.name.empty() ? declared : param.name.loc.offset;
        size_t after = name + param.name.name.size();
        out << "parameter\t" << between(from, name) << '\t' << param.name.name << '\t' << between(after, declared)
            << (declared == end ? "" : "\t" + between(declared + 1, end)) << '\n';
        from = end + 1;
    }

    if (type.variadic) {
        out << "variadic\t" << between(from, type.end_loc.offset) << '\n';
    }
}

} // namespace cove
