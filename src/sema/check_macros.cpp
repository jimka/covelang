// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>

#include "sema/check_internal.h"
#include "support/diag.h"

namespace cove {

/**
 * Add to `question` the Cove structs, unions and enums `type` holds, by value when `by_value`, else through a pointer:
 * each declared once, and each struct or union held by value defined after those its own fields hold by value, as C
 * needs a complete type there; a C tag is the module's headers' own.
 */
void Checker::add_cove_tags(const SemType *type, bool by_value, MacroQuestion &question) {
    TagInfo *tag = type->kind == SemKind::Tag && type->tag->def != nullptr ? type->tag : nullptr;

    for (const SemType *part : type->kind == SemKind::Tag ? std::vector<const SemType *>{} : type_parts(type)) {
        add_cove_tags(part, by_value && type->kind == SemKind::Array, question);
    }

    if (tag == nullptr) {
        return;
    }

    std::string spelling = c_type_spelling(_types.tag_type(*tag));

    if (std::ranges::find(question.tags, tag) == question.tags.end()) {
        question.tags.push_back(tag);

        // A Cove enum is an `int`, or its base, as a declaration with a fixed type says (spec 2.4).
        Type *base = tag->kind == TagKind::Enum ? tag->def->enum_base : nullptr;
        std::string fixed = base != nullptr ? " : " + c_type_spelling(lower_type(base)) : " : int";
        question.declarations += spelling + (tag->kind == TagKind::Enum ? fixed : "") + ";\n";
    }

    const std::vector<Field> *fields = by_value && tag->kind != TagKind::Enum ? fields_of(*tag) : nullptr;

    if (fields == nullptr || std::ranges::find(question.defined, tag) != question.defined.end()) {
        return;
    }

    question.defined.push_back(tag);
    std::string members;

    for (const Field &field : *fields) {
        add_cove_tags(field.type, true, question);
        members += "    " + c_declaration(field.type, field.name) + ";\n";
    }

    question.definitions += spelling + " {\n" + members + "};\n";
}

/**
 * An argument of a macro call as a value question writes it (spec 2.4): a dropped one, a literal and a name nothing
 * binds or that names a C declaration, as written; a type as C spells it; any other, a stand-in lvalue of its Cove
 * type, `(*(__typeof__(int) *)0)`, whose Cove tags `question` gains. Empty, with `why` set, when its type is unknown or
 * depends on a type parameter.
 */
std::string Checker::question_argument(Expr *arg, MacroQuestion &question, std::string &why) {
    bool literal = arg->kind == ExprKind::IntLiteral || arg->kind == ExprKind::FloatLiteral ||
                   arg->kind == ExprKind::CharLiteral || arg->kind == ExprKind::StringLiteral ||
                   arg->kind == ExprKind::BoolLiteral || arg->kind == ExprKind::NullptrLiteral;
    const NamePath *name = arg->kind == ExprKind::Name ? &arg->name : nullptr;
    bool c_name = name != nullptr && name->sym == nullptr && name->local == LocalRef{} &&
                  (name->c_decl == nullptr || std::ranges::none_of(_module->c_locals, [&](const CName &local) {
                       return &local == name->c_decl;
                   }));

    if (arg->dropped || literal || c_name) {
        return arg->macro_arg_text;
    }

    const SemType *type = arg->kind == ExprKind::TypeArg ? lower_type(arg->type) : arg->sem;
    const SemType *param = type_param_in(type);

    if (is_unknown(type) || param != nullptr) {
        why = param != nullptr ? "an argument's type depends on '" + param->param->name.name + "'"
                               : "the type of its argument '" + arg->macro_arg_text + "' is unknown";

        return "";
    }

    add_cove_tags(type, true, question);

    return arg->kind == ExprKind::TypeArg ? c_declaration(type, "")
                                          : "(*(__typeof__(" + c_declaration(type, "") + ") *)0)";
}

const SemType *Checker::macro_call_type(Expr *call) {
    MacroQuestion question;
    std::string why;
    std::string arguments;

    for (Expr *arg : call->args) {
        std::string text = why.empty() ? question_argument(arg, question, why) : "";
        arguments += (arguments.empty() ? "" : ", ") + text;
    }

    const MacroAnswer *answer = nullptr;

    if (why.empty() && _program.c_reader != nullptr) {
        std::string text = call->lhs->name.segments.back().name + "(" + arguments + ")";
        std::string snippet = question.declarations + question.definitions + "void __cove_value__(void) {\n" +
                              "    __typeof__((" + text + ")) *__cove_result__;\n}\n";
        answer = &_program.c_reader->ask(*_module, snippet, question.tags);
        why = answer->value == nullptr ? "with stand-ins for its arguments, C reports \"" + answer->problem + "\""
              : is_unknown(answer->value) ? "C gives it a type that Cove does not model"
                                          : "";
    }

    if (answer == nullptr || is_unknown(answer->value)) {
        _untyped_calls[call] = why;

        return _types.unknown();
    }

    return answer->value;
}

void Checker::note_untyped_call(const Expr *operand, const std::string &use, const Loc &loc) {
    while (operand->kind == ExprKind::Paren) {
        operand = operand->lhs;
    }

    auto why = _untyped_calls.find(operand);

    if (why != _untyped_calls.end()) {
        warning(loc, "Cove cannot tell the type of this call of '" + operand->lhs->name.segments.back().name +
                         "', so " + use + ": " + why->second + " (spec 2.4)");
    }
}

} // namespace cove
