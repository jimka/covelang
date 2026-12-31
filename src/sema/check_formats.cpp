// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <charconv>

#include "sema/check_internal.h"
#include "sema/names.h"
#include "support/diag.h"

// The arguments of a call against its `printf` or `scanf` format (spec 7.6). libclang judges them, in one question for
// all calls of a module, where a stand-in of its type is each argument; Cove places and words what it finds.

namespace cove {

namespace {

/** The struct that stands for every value no conversion takes, as only that matters of its type (format_type). */
constexpr std::string_view RECORD = "struct __cove_record__";

/** The number that `text`, an argument of an attribute, is; 0 for any other text, as a macro's name. */
size_t attribute_number(const std::string &text) {
    size_t number = 0;
    std::from_chars(text.data(), text.data() + text.size(), number);

    return number;
}

/** The `gnu::format` among `attrs`, however spelled, or null. */
const Attribute *format_attribute(const Attributes &attrs) {
    auto found = std::ranges::find_if(attrs, [](const Attribute &attr) {
        return attr.prefix == "gnu" && attr.name == "format" && attr.args.size() == 3;
    });

    return found != attrs.end() ? &*found : nullptr;
}

/** True if `type` is or holds a type Cove cannot spell in C, which it cannot tell or which an error left. */
bool holds_untold(const SemType *type) {
    return (is_unknown(type) && type->spelling.empty()) || std::ranges::any_of(type_parts(type), holds_untold);
}

/** True if `format` is known when compiling: a string literal, or a `?:` of two such formats. */
bool is_known_format(const Expr *format) {
    const Expr *e = strip_parens(format);

    return e->kind == ExprKind::StringLiteral ||
           (e->kind == ExprKind::Conditional && is_known_format(e->lhs) && is_known_format(e->rhs));
}

/** Pass `arg` of `noted` as a length and data in each copy where it is a `Str`, for the `s` at `at` of `literal`. */
void pass_as_text(const FormatCall &noted, Expr *arg, Expr *literal, size_t at) {
    std::vector<const SemType *> &types = noted.call->rare.edit().temporary_types;

    // First, as the `typeof` of a `??` that holds the call names its temporaries.
    if (types.empty()) {
        std::vector<const Expr *> &temporaries = noted.statement->temporaries.edit();
        temporaries.insert(temporaries.begin(), noted.call);
    }

    types.resize(noted.call->args.size());
    types[static_cast<size_t>(std::ranges::find(noted.call->args, arg) - noted.call->args.begin())] = arg->sem;
    arg->under_s = true;
    literal->rare.edit().text_conversions[at] = arg;
}

} // namespace

/** Write a known format (is_known_format), each piece of a literal on a line of its own, from its first column. */
void FormatQuestion::add_format(Expr *format) {
    Expr *e = strip_parens(format);

    if (e->kind == ExprKind::Conditional) {
        add("(*(bool *)0) ? (");
        add_format(e->lhs);
        add(") : (");
        add_format(e->rhs);
        add(")");
    } else if (e->args.empty()) {
        add(std::string(e->text), e, e);
    } else {
        size_t start = 0;

        // One of a piece's two texts is empty: a macro's name or a literal.
        for (Expr *piece : e->args) {
            std::string spelled = piece->name.spelling() + std::string(piece->text);
            add(spelled, piece, e, start);
            start += spelled.size() + 1;  // literal_text puts a space between two
        }
    }
}

/**
 * How a question writes the type of an argument of type `type`: as C spells it, but without a Cove tag, as two blocks
 * of a module may each have one of a name: an enum as its underlying type and a struct, union, vector or matrix as
 * RECORD, also where a pointer points to it. Empty for `void` and a type Cove cannot tell.
 */
std::string Checker::format_type(const SemType *type) {
    const SemType *value = integer_type_of(_types.decayed(type));

    if (value == nullptr || is_void(value) || holds_untold(value)) {
        return "";
    }

    if (is_record(value) || value->kind == SemKind::Vector || value->kind == SemKind::Matrix) {
        return std::string(RECORD);
    }

    if (!is_pointer(value) || !holds_tag(value)) {
        return c_declaration(_types.without_quals(value), "");
    }

    bool function = value->base->kind == SemKind::Function;  // which decays to the pointer again
    std::string pointee = function ? std::string(RECORD) : format_type(value->base);

    return pointee.empty() ? "" : pointee + " *";
}

/**
 * Record `call`, whose arguments fit `function`, the callee's type after `skipped` parameters, if it has a format: that
 * of the `gnu::format` of its `declaration`, or for a C function with `...` its last parameter where that points to
 * `char`, as libclang knows whether that is one. Where a type parameter decides an argument's type, each copy is
 * judged.
 */
void Checker::note_format(Expr *call, const SemType &function, size_t skipped, const Decl *declaration) {
    const Attribute *own = declaration != nullptr ? format_attribute(declaration->attrs) : nullptr;
    const DeclGroup *group = declaration != nullptr ? declaration->group : nullptr;
    const Attribute *attribute = own == nullptr && group != nullptr ? format_attribute(group->attrs) : own;
    FormatCall noted{.call = call, .format = call->args.size(), .first = call->args.size()};
    size_t format = function.params.size();  // counted from 1 with `self`, as is `first`
    size_t first = format + 1;

    if (attribute != nullptr) {
        // `0` for arguments in a va_list, of which only the format's text is checked.
        format = attribute_number(attribute->args[1]);
        first = call->forwards_va ? 0 : attribute_number(attribute->args[2]);
        std::string kind = canonical_attribute_name(attribute->args[0]) + "__, 1, " + (first == 0 ? "0" : "2");
        noted.callee = "[[__gnu__::__format__(__" + kind + ")]] void (*__cove_format__)(const char *, ...); " +
                       "__cove_format__(";
    } else if (call->called->callee.kind == Callee::Kind::C && function.variadic && !call->forwards_va &&
               format > 0 && function.params.back()->kind == SemKind::Pointer &&
               _types.without_quals(function.params.back()->base) == _types.builtin(BuiltinKind::Char)) {
        noted.callee = "(" + strip_parens(call->lhs)->name.segments.back().name + ")(";  // in `()`, no macro's call
        std::ranges::for_each(function.params | std::views::drop(1), [&](auto *) { noted.callee += "0, "; });
    } else {
        return;
    }

    for (size_t i = call->args.size(); i-- > 0;) {
        size_t at = skipped + call->argument_position(i) + 1;
        noted.format = at == format ? i : noted.format;
        noted.first = first != 0 && at >= first ? i : noted.first;
    }

    // Only an argument of `...` may become two.
    noted.statement = function.variadic && first == function.params.size() + 1 ? _at.statement : nullptr;

    auto depends = [](const Expr *arg) { return arg->sem != nullptr && holds_param(arg->sem); };

    // Where a default gives the format, or one of the arguments of a function without `...`, only clang judges it.
    if (noted.format == call->args.size() || (!function.variadic && !call->called->filled.empty())) {
        return;
    }

    if (std::ranges::any_of(call->args.get() | std::views::drop(noted.first), depends)) {
        add_copy_need({.loc = call->loc, .format = noted});
    } else {
        _format_calls[_at.module].push_back(noted);
    }
}

/**
 * Write `noted` in `question`. An argument whose type Cove cannot tell, of which it warns, is a line without an
 * expression. Under a format that is not known, only the arguments that no conversion takes are passed, each to a `%p`.
 */
void Checker::add_format_call(const FormatCall &noted, FormatQuestion &question) {
    const std::vector<Expr *> &args = noted.call->args;
    bool known = is_known_format(args[noted.format]);
    std::string conversions;
    std::vector<std::pair<std::string, Expr *>> passed;

    for (Expr *arg : args | std::views::drop(noted.first)) {
        const SemType *type = in_copy(arg->sem);
        const SemType *promoted = is_bit_field(arg) ? _types.promoted(type) : type;

        if (is_bit_field(arg) && !is_unknown(type) && promoted != _types.builtin(BuiltinKind::Int) &&
            promoted != _types.builtin(BuiltinKind::UnsignedInt)) {
            type = _types.untold("C may promote a bit-field to 'int', by its width");
        }

        std::string spelled = format_type(type);

        // A name that only the C compiler knows, as `__FILE__` or `__func__`, whose type C tells there.
        if (spelled.empty() && arg->kind == ExprKind::Name &&
            c_name_answer(_program, *_at.module, arg->name) == CAnswer::Known) {
            spelled = "__typeof__(" + arg->name.spelling() + ")";
        }

        if (known && spelled.empty()) {
            if (_at.copy_args == nullptr) {  // else once more for each copy
                note_unknown(type, "only the C compiler checks it against the format", arg->loc);
            }

            passed.emplace_back(", (*(int *)0)", nullptr);  // under a `*`, clang reads on only after an int
        } else if (known || spelled == RECORD) {
            passed.emplace_back(", (*(__typeof__(" + spelled + ") *)0)", arg);
            conversions += "%p";
        }
    }

    if (!known && passed.empty()) {
        return;
    }

    question.call = &noted;
    question.add("{ " + noted.callee);

    if (known) {
        question.add_format(args[noted.format]);
    } else {
        question.add("\"" + conversions + "\"");
    }

    std::ranges::for_each(passed, [&](const auto &argument) { question.add(argument.first, argument.second); });
    question.add("); }");
}

/**
 * The place and the message of `found`, clang 20's finding about a format of `question`, by its fixed text and its
 * ranges, the last of which is the conversion's. One about an argument stands there, but one about a width or a
 * precision at its `*`, with the argument's range first. None for an argument whose type Cove cannot tell,
 * and for a `Str` under a `%s` that takes it, which is recorded for the printer (pass_as_text).
 */
std::optional<std::pair<Loc, std::string>> Checker::format_finding(const MacroAnswer::Error &found,
                                                                   const FormatQuestion &question) {
    const std::string &text = found.text;
    const TextRange &range = found.ranges.back();
    const FormatQuestion::Line &piece = question.lines.at(range.line - 1);
    const FormatQuestion::Line &at = question.lines.at(found.line - 1);
    Expr *arg = at.literal != nullptr ? question.lines.at(found.ranges.front().line - 1).expr : at.expr;

    if (arg == nullptr) {
        return std::nullopt;
    }

    std::string conversion = "a conversion";  // one that a macro gives, at least in part
    std::string part = text.starts_with("field ") ? "the " + text.substr(6, text.find(' ', 6) - 6) + " of " : "";

    if (piece.literal != nullptr && piece.expr->kind == ExprKind::StringLiteral && range.line == range.end_line) {
        conversion = "'" + std::string(piece.expr->text.substr(range.col - 1, range.end_col - range.col)) + "'";
    }

    if (text.starts_with("format specifies type '") || !part.empty()) {
        const SemType *type = in_copy(arg->sem);
        auto quoted = [&](size_t from) { return text.substr(from, text.find('\'', from) - from); };
        std::string takes = quoted(text.find('\'') + 1);
        // clang's name for a type only it knows, `typeof(typeof (5))` (aka `int`) for `__LINE__` (add_format_call)
        size_t has = text.find(" has type '");
        size_t aka = text.find(" (aka '", has);
        std::string given = !is_unknown(type) ? describe_type(type) : quoted(aka < text.size() ? aka + 7 : has + 11);
        std::string message = "no conversion of a format takes a value of type '";

        if (piece.literal != nullptr) {
            message = part + conversion + " takes '" + takes + "', but this argument has type '";
        }

        // clang's first range is the conversion for a struct under `printf`'s, but the argument for one under `scanf`'s.
        bool text_wanted = is_std_str(type) && takes == "char *" && at.call->statement != nullptr &&
                           question.lines.at(found.ranges.front().line - 1).literal != nullptr;
        // In one piece, where `.*` goes before the `s`, and without an escape, which may spell any part.
        bool whole = conversion.ends_with("s'") && conversion.find('\\') == std::string::npos;
        std::string advice = "; write '%.*s' and pass its length as an 'int', then its data";

        if (text_wanted && whole && conversion.find_first_of(".$") == std::string::npos) {
            pass_as_text(*at.call, arg, piece.literal, piece.start + range.end_col - 2);  // end_col is after the `s`

            return std::nullopt;
        }

        if (text_wanted && whole) {
            advice = "; a 'Str' goes under a '%s' without a precision or an argument number";
        } else if (!text_wanted && (piece.literal != nullptr || !is_std_str(type))) {
            advice = "";
        }

        return {{arg->loc, message + given + "'" + advice + " (spec 7.6)"}};
    }

    if (text == "data argument not used by format string") {
        return {{arg->loc, "no conversion of the format uses this argument (spec 7.6)"}};
    }

    Loc start = piece.expr->loc;

    return {{piece.expr->kind == ExprKind::Name ? start : loc_at(*start.file, start.offset + range.col - 1),
             text.starts_with("more '%' conversions than data arguments")
                 ? conversion + " has no argument (spec 7.6)"
                 : "the C compiler does not take this format: " + text + " (spec 7.6)"}};
}

/** What libclang finds in the formats of `calls`, each with its place, in the module being checked or copied into. */
std::vector<std::pair<Loc, std::string>> Checker::format_findings(const std::vector<FormatCall> &calls) {
    FormatQuestion question;
    question.add(std::string(RECORD) + " { char __cove_none__; }; void __cove_formats__(void) {");
    std::ranges::for_each(calls, [&](const FormatCall &call) { add_format_call(call, question); });

    if (question.lines.size() == 1) {
        return {};
    }

    question.add("}");

    // A copy's C has the headers of the module it goes into and the macros of its generic's (spec 8.5).
    const Module &reader = _at.copied_into != nullptr ? *_at.copied_into : *_at.module;
    const MacroAnswer &answer =
        _program.c_reader->ask(reader, {.text = question.text,
                                        .macros = module_macros(_program, *_at.module, {&reader}).save,
                                        .warnings = CWarnings::Some});
    std::vector<std::pair<Loc, std::string>> findings;

    for (const MacroAnswer::Error &error : answer.errors) {
        // One without ranges is no format's.
        if (auto finding = error.ranges.empty() ? std::nullopt : format_finding(error, question)) {
            findings.push_back(std::move(*finding));
        }
    }

    return findings;
}

void Checker::check_formats(const Module &module) {
    Enter formats(*this, {.module = &module});

    for (const auto &[loc, message] : format_findings(_format_calls[&module])) {
        error(loc, message);
    }
}

} // namespace cove
