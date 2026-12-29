// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <utility>

#include "sema/check_internal.h"
#include "sema/lookup.h"
#include "sema/names.h"
#include "support/diag.h"

namespace cove {

/**
 * The question about the value of `text` (spec 2.4): the type of its value, whether C takes its address, and
 * whether it is a null pointer constant (C23 6.3.2.3), each on a line of its own after the value's, so that where the
 * value has an error, that is the answer's problem. `question` holds what `text` needs declared, and `parameters` is
 * the function's parameter list (Checker::question_parameters).
 */
CQuestion value_question(const std::string &text, const MacroQuestion &question, const std::string &parameters) {
    return question.in_function(CQuestion::Kind::Value,
                                // A bit-field has no typeof, so its type is a comma's; the next line's wins elsewhere.
                                "    __typeof__((0, (" + text + "))) *__cove_result__;\n    " +
                                    result_probe("(" + text + ")") + "\n    __typeof__(&(" + text +
                                    ")) *__cove_address__;\n    __typeof__(nullptr) __cove_null__ = (" + text + ");\n",
                                parameters);
}

/** The question about `text` as a statement, the other parameters as value_question's. */
static CQuestion statement_question(const std::string &text, const MacroQuestion &question,
                                    const std::string &parameters) {
    return question.in_function(CQuestion::Kind::Statement, "    { " + text + "; }\n", parameters);
}

/** True if `expr` is all of the statement being checked, whose value nothing uses. */
bool Checker::is_statement(const Expr *expr) const {
    return _at.statement != nullptr && _at.statement->kind == StmtKind::Expr && _at.statement->expr == expr;
}

bool is_plain(const Decl *decl, const Param *param) {
    auto none = [](const Attributes &attrs) { return attributes_text(attrs).empty(); };

    return decl == nullptr ? param != nullptr && none(param->attrs)
                           : none(decl->attrs) && none(decl->group->attrs) && decl->group->align_type == nullptr &&
                                 decl->group->align_expr == nullptr;
}

bool needs_block_tag(const SemType *type) {
    const TagInfo *tag = type->kind == SemKind::Tag ? type->tag : nullptr;
    bool unnamed = tag != nullptr && is_unnamed(*tag);  // else its or its typedef's name lets it reach itself

    return (tag != nullptr && is_block_tag(*tag)) || std::ranges::any_of(type_parts(type), needs_block_tag) ||
           (unnamed && std::ranges::any_of(tag->fields, needs_block_tag, &Field::type));
}

/**
 * Add to `question` the Cove structs, unions and enums `type` holds, by value when `by_value`, else through a pointer:
 * each declared once, and each struct or union held by value defined after those its own fields hold by value, as C
 * needs a complete type there, with the program's layout, or inexact (written_members); a struct, union or enum without
 * a name that a file-scope typedef declares, as itself or through pointers, by the tag the generated C gives it, the
 * typedef's C name (c_tag_spelling), with that typedef where C spells the type by it; any other without a name, which C cannot declare, defined wherever it is held, under its C
 * spelling (TagInfo::c_spelling), an enum with its underlying type and one enumerator; an enum whose underlying type
 * Cove cannot tell is not written, and blocks the question; a C tag is the module's headers' own. A tag of a block, or
 * made of one (needs_block_tag), is written apart, for the function (MacroQuestion::in_function), and one whose name
 * another tag of the question has, as one of an outer block, blocks it, as C could not name both.
 */
void Checker::add_cove_tags(const SemType *type, bool by_value, MacroQuestion &question) {
    TagInfo *held = type->kind == SemKind::Tag ? type->tag : nullptr;
    bool written = held != nullptr && (held->def != nullptr || is_unnamed(*held) || is_block_tag(*held));
    TagInfo *tag = written ? held : nullptr;

    for (const SemType *part : type->kind == SemKind::Tag ? std::vector<const SemType *>{} : type_parts(type)) {
        add_cove_tags(part, by_value && type->kind == SemKind::Array, question);
    }

    if (tag == nullptr) {
        return;
    }

    std::string spelling = c_type_spelling(_types.tag_type(*tag));
    std::string own = c_tag_spelling(*tag);  // `struct main__Pair` where the type is spelled `main__Pair`
    bool unnamed = is_unnamed(*tag);
    bool in_block = needs_block_tag(_types.tag_type(*tag));
    std::string attrs = tag->def != nullptr ? written_attributes(tag->def->attrs, tag->def->loc, question) : "";
    std::string head = std::string(tag_keyword(tag->kind)) + " " + attrs + (unnamed ? "" : without_keyword(own));

    if (std::ranges::find(question.tags, tag) == question.tags.end()) {
        bool taken = std::ranges::find(question.tags, own, [](TagInfo *other) { return c_tag_spelling(*other); }) !=
                     question.tags.end();
        question.block(taken ? _types.untold("two tags in scope here are both '" + own + "' in C") : nullptr);
        question.tags.push_back(tag);

        // A Cove enum has its underlying type, and none where Cove cannot tell it, so that a question needing the type
        // cannot tell either (spec 7.4).
        const SemType *underlying = tag->kind == TagKind::Enum ? tag->underlying : nullptr;
        std::string fixed = underlying != nullptr && is_integer(underlying) ? " : " + c_type_spelling(underlying) : "";

        // An enum whose type Cove cannot tell has no C a question can write, so the question cannot be answered (spec
        // 2.4).
        question.block(tag->kind == TagKind::Enum && fixed.empty() ? underlying : nullptr);
        std::string enumerator = " { __cove_enumerator_" + std::to_string(question.tags.size()) + " } ";
        std::string typedef_line = own != spelling ? "typedef " + own + " " + spelling + ";\n" : "";
        std::string &declarations = in_block ? question.block_declarations : question.declarations;
        declarations += unnamed ? "" : (tag->kind == TagKind::Enum ? head + fixed : own) + ";\n" + typedef_line;
        question.definitions += unnamed && tag->kind == TagKind::Enum && !fixed.empty()
                                    ? "typedef " + head + fixed + enumerator + spelling + ";\n"
                                    : "";
    }

    const std::vector<Field> *fields = (by_value || unnamed) && tag->kind != TagKind::Enum ? fields_of(*tag) : nullptr;

    if (fields == nullptr || std::ranges::find(question.defined, tag) != question.defined.end()) {
        return;
    }

    question.defined.push_back(tag);
    const TagDecl *def = tag->def;  // null for a macro type's struct, whose layout only its fields give here
    question.exact &= def != nullptr;
    std::string members =
        def != nullptr ? written_members(*def, bind_type_params(def->type_params, tag->type_args), question) : "";

    for (const Field &field : def == nullptr ? *fields : std::vector<Field>{}) {
        add_cove_tags(field.type, true, question);
        members += "    " + c_declaration(field.type, field.name) + ";\n";
    }

    std::string &definitions =
        needs_block_tag(_types.tag_type(*tag)) ? question.block_definitions : question.definitions;
    definitions += (unnamed ? "typedef " : "") + head + " {\n" + members + "} " + (unnamed ? spelling : "") + ";\n";
}

/** The C of `attrs`, written at `loc`; inexact in another module's C where an argument may be a macro there. */
std::string Checker::written_attributes(const Attributes &attrs, const Loc &loc, MacroQuestion &question) {
    auto numbers = [](const Attribute &attr) {
        return join_path(attr.args, "").find_first_not_of("0123456789") == std::string::npos;
    };
    question.exact &= std::ranges::all_of(attrs, numbers) || spelling_module(loc) == _at.module;
    std::string text = attributes_text(attrs);

    return text.empty() ? "" : text + " ";
}

namespace {

/** Whether `module` writes a `#pragma pack` or a macro that can hold one, whose reach in a function body is not told. */
bool packs(const Module &module) {
    auto holds = [](const std::string &text) { return text.find("pack") != std::string::npos; };

    if (std::ranges::any_of(module.ast.all<DeclGroup>(), holds, &DeclGroup::directive)) {
        return true;
    }

    auto reach = [&](const std::string &written) {
        std::string text = written;

        for (const std::string &name : names_through(module, written)) {
            const CName *macro = c_meaning(module, name).macro.name;
            text += macro != nullptr ? macro->definition : "";
        }

        return text;
    };
    // An argument that becomes the pragma's text, as `PRAGMA(pack(1))` of `_Pragma(#x)`, may hold the word.
    bool written = std::ranges::any_of(module.written_names, holds, reach);

    return std::ranges::any_of(module.written_names, [&](const std::string &name) {
        std::string text = reach(name);
        return text.find("_Pragma") != text.npos && (holds(text) || (written && text.find("(#") != text.npos));
    });
}

} // namespace

/**
 * The C of the members of `def`, a struct or union, in order, with the layout the generated C gives them: their
 * attributes, alignment and bit widths, and `arguments` in place of its type parameters.
 */
std::string Checker::written_members(const TagDecl &def, const Substitution &arguments, MacroQuestion &question) {
    std::string text;
    question.exact &= !def.in_body || !packs(*spelling_module(def.loc));

    for (const DeclGroup *group : def.members) {
        const Decl *decl = group->decl;
        question.exact &= group->kind != GroupKind::Directive;
        Type *aligned = group->align_type;
        std::string align = aligned == nullptr ? written_count(group->align_expr, question)
                                               : written_type(_types.substitute(lower_type(aligned), arguments), "",
                                                              question, aligned);
        text += "    " + written_attributes(group->attrs, group->loc, question);
        text += align.empty() ? "" : "alignas(" + align + ") ";

        if (is_anonymous_member(*group)) {
            const TagDecl &inner = *group->base->tag;
            text += std::string(tag_keyword(inner.kind)) + " " + written_attributes(inner.attrs, inner.loc, question) +
                    "{\n" + written_members(inner, arguments, question) + "}";
        } else if (decl != nullptr) {
            const SemType *type = in_copy(_types.substitute(decl->sem, arguments));
            question.exact &= type_param_in(type) == nullptr;  // that of the generic function `def` stands in
            add_cove_tags(type, true, question);
            std::string name = decl->name.name + " " + written_attributes(decl->attrs, group->loc, question);
            text += written_declarator(decl->type, type, name, question);
            text += decl->bit_width != nullptr ? " : " + written_count(decl->bit_width, question) : "";
        }

        text += ";\n";
    }

    return text;
}

/**
 * Add to `question` the Cove tags of `type`, a value's an expansion uses (add_cove_tags), those it reaches through
 * pointers and arrays defined too, as C needs them complete in `p[0]`, `p + 1` and `sizeof(*p)` (C23 6.5.4.4, 6.5.7).
 */
void Checker::add_value_tags(const SemType *type, MacroQuestion &question) {
    add_cove_tags(type, true, question);

    for (; type->kind == SemKind::Pointer || type->kind == SemKind::Array; type = type->base) {
        add_cove_tags(type->base, true, question);
    }
}

namespace {

/** True if `type` is or holds a struct, union or enum, through pointers, arrays and functions. */
bool holds_tag(const SemType *type) {
    return type->kind == SemKind::Tag || std::ranges::any_of(type_parts(type), holds_tag);
}

} // namespace

bool kept_as_written(const Expr *arg) {
    MacroRole::Kind role = arg->macro_role.kind;  // a macro argument's role, else Value

    return arg->kind == ExprKind::MacroTokens ||
           (role != MacroRole::Value && (role != MacroRole::Type || arg->kind == ExprKind::Name));
}

/** True if `name` is one that a macro call of a body declares, which no question's C file has. */
bool Checker::names_c_local(const NamePath &name) const {
    return std::ranges::any_of(_at.module->c_locals, [&](const CName &local) { return &local == name.to.c_name(); });
}

/**
 * An argument of a macro call as a question writes it (spec 2.4): one kept as written or not checked by its role, a
 * literal and a name nothing binds or that names a C declaration, as written; a type that holds no tag as C spells it,
 * which names no declaration and lets `unsigned T` read; any other type as the stand-in typedef `__cove_arg_<n>`, and a
 * value as a stand-in lvalue of its Cove type, `(*(__cove_arg_<n> *)0)`, `n` its `index` among the call's arguments,
 * which MacroAnswer::accesses numbers by, whose typedef `question` gains with its Cove
 * tags, so that what the stand-in names is no reference of the expansion's. `0`, with the question blocked by the
 * argument's type, when that is unknown or depends on a type parameter (blocked_call_type): the answer's references
 * still count. A question about a call that declares names has `__cove_any__` instead (UNTOLD_VALUE).
 */
std::string Checker::question_argument(Expr *arg, size_t index, MacroQuestion &question) {
    bool literal = arg->kind == ExprKind::IntLiteral || arg->kind == ExprKind::FloatLiteral ||
                   arg->kind == ExprKind::CharLiteral || arg->kind == ExprKind::StringLiteral ||
                   arg->kind == ExprKind::BoolLiteral || arg->kind == ExprKind::NullptrLiteral;
    const NamePath *name = arg->kind == ExprKind::Name ? &arg->name : nullptr;
    bool c_name = name != nullptr && name->to.sym() == nullptr && !name->to.is_local() &&
                  name->rare->expansion_locals.empty() && !names_c_local(*name);

    bool own = question.declaring && name != nullptr && name->to.c_name() != nullptr &&  // what this call declares
               name->to.c_name()->line == _at.statement->loc.line() &&
               name->to.c_name()->col == _at.statement->loc.col();

    if (kept_as_written(arg) || literal || c_name || own) {
        return arg->rare->macro_arg_text;
    }

    const SemType *type = arg->kind == ExprKind::TypeArg ? lower_type(arg->type) : arg->sem;
    const SemType *param = type_param_in(type);

    if (is_unknown(type) || param != nullptr) {
        question.block(type != nullptr ? type : _types.untold("this argument of the call reads what the call declares"));

        return !question.declaring ? "0" : arg->kind == ExprKind::TypeArg ? "__typeof__(__cove_any__)" : "__cove_any__";
    }

    if (question.declaring && name != nullptr && name->to.is_local()) {
        declare_expansion_local(*name, name->segments.back().name, name->to, question);

        return arg->rare->macro_arg_text;  // the expansion may paste it too, as in `int *l##_guard = &(l)`
    }

    add_value_tags(type, question);
    question.for_constant = question.for_constant || (arg->kind != ExprKind::TypeArg && !runtime_operand(arg));
    bool type_arg = arg->kind == ExprKind::TypeArg;

    if (type_arg && !holds_tag(type)) {
        return c_declaration(type, "");
    }

    std::string stand_in = "__cove_arg_" + std::to_string(index);
    question.add_stand_in(type, "typedef " + c_declaration(type, stand_in) + ";\n");

    return type_arg ? stand_in : "(*(" + stand_in + " *)0)";
}

/**
 * The type of `what`, a macro call, whose argument has type `blocking` (question_argument): an unknown type passes on
 * as it is, and one that depends on a type parameter gives the reason (spec 2.4, 8.4).
 */
const SemType *Checker::blocked_call_type(const SemType *blocking, const std::string &what) {
    const SemType *param = type_param_in(blocking);

    return param == nullptr ? blocking
                            : _types.untold("an argument of " + what + " has a type that depends on '" +
                                            param->param->name.name + "'");
}

/**
 * The parameter list of the function a question about the checked body asks in: `...` where the C function the body is
 * printed into ends in `...`, so that `va_start` reads as there, else `void`; a body with a named variadic parameter is
 * printed into its va_list variant, which takes a `va_list` instead (spec 2.4, 7.6).
 */
std::string Checker::question_parameters() const {
    bool variadic = _at.function != nullptr && _at.function->type->variadic && !_at.function->has_va_param();

    return variadic ? "..." : "void";
}

/**
 * The C of `use`, a macro's name or its call, in a value or initializer question: the name, a call with each argument
 * as question_argument writes it.
 */
std::string Checker::macro_use_text(const Expr *use, MacroQuestion &question) {
    if (use->kind == ExprKind::Name) {
        return use->name.segments.back().name;
    }

    std::string text = use->lhs->name.segments.back().name + "(";

    for (size_t i = 0; i < use->args.size(); i++) {
        text += (i == 0 ? "" : ", ") + question_argument(use->args[i], i, question);
    }

    return text + ")";
}

/**
 * True, with a warning the first time, if `answer`, about the macro's name or call `use`, says that C looks up a name in
 * an argument kept as written, where C seemed to look nothing up, as a C declaration's though Cove binds it: a syntax
 * error hid the argument from read_roles, so the answer is not about what the program means.
 */
bool Checker::misread(const Expr *use, const MacroAnswer &answer) {
    for (const Expr *arg : use->args) {
        for (const auto &[name, local] : arg->name.rare->expansion_locals) {
            // A tag's key has its keyword first, `struct pt`.
            auto names = [&](const std::string &key) { return key.substr(key.find(' ') + 1) == name; };

            if (arg->kind == ExprKind::MacroTokens && std::ranges::any_of(answer.references, names) &&
                _misread.insert(use).second) {
                warning(use->lhs->loc, "the expansion of '" + callee_ident(use).name + "' reads '" + name +
                                           "' of an argument as a C header declares it, not as Cove binds it here: " +
                                           "name the argument with another name (spec 2.4)");
            }
        }
    }

    return _misread.contains(use);
}

/**
 * The type C gives the call of a function-like macro `call` (spec 2.4), asked with a stand-in for each argument and for
 * each local its expansion names, as a statement when `statement`, whose value is not used: its value's type, or the
 * unknown type an argument passes on, or why C cannot type it, a local without a stand-in that C reads
 * (declare_expansion_local). A call C reads as a statement but not as an expression, as `do … while (0)`, is an error
 * here, where a value is needed, and has type `void`; as a macro's whole argument, a type Cove cannot tell.
 */
const SemType *Checker::macro_call_type(Expr *call, bool statement) {
    MacroQuestion question;
    std::string name = call->lhs->name.segments.back().name;
    const std::vector<CName *> &declared = statement ? _at.statement->rare->declared : std::vector<CName *>{};
    question.declaring = !declared.empty();
    question.locals = question.declaring ? "    " + std::string(UNTOLD_VALUE) + "\n" : "";
    std::string text = macro_use_text(call, question);
    const SemType *by_argument = question.blocking;
    declare_expansion_locals(call->lhs->name, question, call);

    std::string parameters = question_parameters();
    auto ask_statement = [&](const std::string &body) -> const MacroAnswer & {
        return _program.c_reader->ask(*_at.module, statement_question(body, question, parameters));
    };
    const MacroAnswer &answer =
        statement ? ask_statement(text)
                  : _program.c_reader->ask(*_at.module, value_question(text, question, parameters));
    const SemType *blocking = by_argument != nullptr || answer.value == nullptr ? question.blocking : nullptr;
    call->rare.edit().macro_answer = &answer;
    call->addressable = blocking == nullptr && answer.addressable;
    call->null_pointer = blocking == nullptr ? question.null_answer(answer.null_pointer) : NullAnswer::CannotTell;

    misread(call, answer);

    // A type the question before the arguments that read the names told stays, so that a tag is one tag.
    if (std::ranges::any_of(declared, is_unknown, &CName::type)) {
        type_call_names(declared, *_at.statement->rare->macro_answer, answer, question, "this call of '" + name + "'");
    }

    if (statement) {
        return _types.unknown();  // a statement's value is not used, so its question asks for none
    }

    if (blocking != nullptr) {
        return blocked_call_type(blocking, "this call of '" + name + "'");
    }

    // A call C reads as a statement but not as an expression has no value; `(void)0, call;` tells it from an expression
    // its expansion ends with `;`, which C takes as a value. A macro's whole argument stands where that macro puts it.
    if (answer.value == nullptr && ask_statement(text).problem.empty() &&
        !ask_statement("(void)0, " + text).problem.empty()) {
        std::string what = "'" + name + "' expands to a statement, which has no value";

        if (call == _at.macro_argument) {
            return _types.untold(what + ", and the macro it is passed to decides whether C takes it there");
        }

        error(call->lhs->loc, what + "; C takes a call of it only as a statement of its own (spec 2.4)");

        return _types.builtin(BuiltinKind::Void);
    }

    return answer.value != nullptr ? answer.value
                                   : _types.untold("libclang reports \"" + answer.problem + "\" for this call of '" + name +
                                                   "' with stand-ins for its arguments");
}

/**
 * Keep `answer`, to the value `question` about `expr`, an object-like macro's name, on it. Where C reads no value of a
 * whole statement, as of `do … while (0)`, a deferred one is asked about as a statement, for check_captures.
 */
void Checker::keep_answer(Expr *expr, const MacroAnswer &answer, const MacroQuestion &question) {
    bool statement = answer.value == nullptr && is_statement(expr) && in_deferred_statement();
    const std::string &name = expr->name.segments.back().name;
    expr->rare.edit().macro_answer =
        statement ? &_program.c_reader->ask(*_at.module, statement_question(name, question, "void")) : &answer;
}

/**
 * The type of `expr`, a use of an object-like macro whose expansion names locals or parameters there
 * (NameDetails::expansion_locals), as C reads it there (spec 2.4): libclang's type for the expansion in a function that
 * first declares a stand-in of each, of its Cove type, with whether C takes its address and whether it is a null
 * pointer constant; else C's reason, or why a local that C reads has no stand-in.
 */
const SemType *Checker::expansion_type(Expr *expr) {
    const NamePath &path = expr->name;
    const std::string &name = path.segments.back().name;
    MacroQuestion question;
    declare_expansion_locals(path, question);

    const MacroAnswer &answer =
        _program.c_reader->ask(*_at.module, value_question(name, question, question_parameters()));
    keep_answer(expr, answer, question);

    if (answer.value == nullptr && question.blocking != nullptr) {
        return question.blocking;
    }

    expr->addressable = answer.addressable;
    expr->null_pointer = question.null_answer(answer.null_pointer);

    return answer.value != nullptr ? answer.value
                                   : _types.untold("libclang reports \"" + answer.problem + "\" for the expansion of '" + name +
                                                   "' with the locals it names");
}

/** True if libclang cannot have made `type` up: no part is unknown, an own tag or, without `lengths`, an array. */
static bool stands_alone(const SemType *type, bool lengths) {
    bool own_tag = type->kind == SemKind::Tag && type->tag->def == nullptr && !type->tag->c_spelling.empty();

    return !is_unknown(type) && (type->kind != SemKind::Array || (lengths && type->length.has_value())) && !own_tag &&
           std::ranges::all_of(type_parts(type), [&](const SemType *part) { return stands_alone(part, lengths); });
}

/**
 * Give each of `names`, the C locals of what the macro call `what` declares by `call`, the type and value libclang has
 * for it in `answer`, to `question` (spec 2.4). With an error or an untyped argument, libclang makes up fields' types
 * and enumerators' values, and lengths by them, so only a type that stands alone (stands_alone) is told, else why not.
 */
void Checker::type_call_names(const std::vector<CName *> &names, const MacroAnswer &call, const MacroAnswer &answer,
                              const MacroQuestion &question, const std::string &what) {
    bool trusted = answer.problem.empty() && question.blocking == nullptr;
    bool lengths = type_param_in(question.blocking) == nullptr && std::ranges::all_of(answer.declares, [](const auto &d) {
        return d.kind != CKind::Constant && stands_alone(d.type, true);
    });
    const SemType *reason = question.blocking != nullptr
                                ? blocked_call_type(question.blocking, what)
                                : _types.untold("libclang reports \"" + answer.problem + "\" for " + what +
                                                " with stand-ins for its arguments");
    auto next = answer.declares.begin();  // the names of both answers stand in one order

    for (size_t i = 0; i < names.size(); i++) {
        auto name = std::ranges::find(next, answer.declares.end(), call.declares[i].name, &MacroAnswer::Declared::name);
        bool told = name != answer.declares.end() &&
                    (trusted || (name->kind != CKind::Constant && stands_alone(name->type, lengths)));
        names[i]->type = told ? name->type : reason;
        names[i]->constant = told ? name->constant : std::nullopt;
        next = name != answer.declares.end() ? name + 1 : next;
    }
}

/**
 * The type that the macro call `type` names (spec 2.4): the one the parser was told where that stands (parsed_macro_type),
 * else libclang's with what the call names of Cove's declared, or why libclang rejects it. A call that declares names
 * too is always asked about again, so that its type and its names have the same tags.
 */
const SemType *Checker::macro_type(Type *type) {
    const std::vector<CName *> &declared = type->rare->declared;

    if (const SemType *told = declared.empty() ? parsed_macro_type(*type) : nullptr) {
        return told;
    }

    MacroQuestion question;
    question.subject = "the type '" + type->rare->macro_text + "'";
    declare_expansion_locals(type->name, question);
    std::string probe = "    " + result_probe(type->rare->macro_text) + "\n";
    const MacroAnswer &answer =
        _program.c_reader->ask(*_at.module, question.in_function(CQuestion::Kind::Statement, probe));
    type_call_names(declared, *type->rare->macro_answer, answer, question, question.subject);
    type->rare.edit().macro_answer = declared.empty() ? &answer : type->rare->macro_answer;

    return answer.problem.empty()         ? answer.value
           : question.blocking != nullptr ? question.blocking
                                          : _types.untold("libclang reports \"" + answer.problem + "\" for " +
                                                          question.subject);
}

/** The type of `local`, which a macro's expansion names; null for a block-scope enumerator. */
const SemType *Checker::local_type(const Binding &local) {
    return local.decl() != nullptr         ? in_copy(decl_type(local.decl()))
           : local.tag() != nullptr        ? lower_tag(local.tag())
           : local.param() != nullptr      ? in_copy(param_type(*local.param()))
           : local.c_name() != nullptr     ? local.c_name()->type
           : local.type_param() != nullptr ? _types.type_param(*local.type_param())
                                           : nullptr;
}

/**
 * Declare to `question` each local the expansion of the macro `path` names where it is used, those in the arguments of
 * `call` that are kept as written too, first those of a type that needs a block's tag, so that the others' are written
 * knowing whether one may hide a header's.
 */
void Checker::declare_expansion_locals(const NamePath &path, MacroQuestion &question, const Expr *call) {
    question.asks_constant |= path.asks_constant;
    std::vector<std::pair<std::string, Binding>> locals = path.rare->expansion_locals;

    for (const Expr *arg : call != nullptr ? call->args : std::vector<Expr *>{}) {
        for (const auto &named : kept_as_written(arg) ? arg->name.rare->expansion_locals : decltype(locals){}) {
            bool own = named.second == Binding{} || std::ranges::find(locals, named) != locals.end();
            locals.insert(locals.end(), own ? 0 : 1, named);
        }
    }

    for (bool of_block : {true, false}) {
        for (const auto &[name, local] : locals) {
            const SemType *type = local_type(local);

            if ((type != nullptr && needs_block_tag(type)) == of_block && std::ranges::count(_declaring, local) == 0) {
                _declaring.push_back(local);
                declare_expansion_local(path, name, local, question);
                _declaring.pop_back();
            }
        }
    }
}

/**
 * Add to `question` the stand-in declaration of `local`, which the expansion of `path` names `name`, of its Cove type,
 * a `typedef` for a local typedef, an `extern` one for a module's or an unsized array, and its Cove tags, all a tag
 * needs; in a constant question a `constexpr` object with its value (written_constant), when an integer, else the
 * question is inexact. A local with no stand-in blocks the question, and is declared so that each use of it is an
 * error, so an expansion has no value exactly where C reads the local, not a member of its name: a block-scope
 * enumerator, a type parameter, or a local whose type is or holds one Cove cannot tell or depends on a type parameter.
 */
void Checker::declare_expansion_local(const NamePath &path, const std::string &name, const Binding &local,
                                      MacroQuestion &question) {
    std::string names = "the expansion of '" + path.segments.back().name + "' names '" + name + "', ";
    const SemType *type = local_type(local);
    const SemType *param = type != nullptr ? type_param_in(type) : nullptr;
    const SemType *untold = is_unknown(type) ? type : nullptr;

    if (type == nullptr || param != nullptr) {
        std::string depends = param != nullptr ? " depends on '" + param->param->name.name + "'" : "";
        untold = _types.untold(path.to.is_local() && param != nullptr ? question.subject + depends  // no expansion's
                               : param != nullptr                     ? names + "whose type" + depends
                               : names + "a block-scope enumerator Cove does not declare to libclang");
    } else if (untold == nullptr) {
        const SemType *earlier = std::exchange(question.blocking, nullptr);
        add_value_tags(type, question);
        untold = std::exchange(question.blocking, earlier);  // an enum its type holds, which no question can write
    }

    if (untold != nullptr || local.tag() != nullptr) {
        question.block(untold);
        question.locals += untold == nullptr        ? ""
                           : local.tag() != nullptr ? "    struct __attribute__((__unavailable__)) " + name + ";\n"
                                                    : "    int " + name + " __attribute__((__unavailable__));\n";

        return;
    }

    bool type_name = (local.decl() != nullptr && (local.decl()->group->storage & STORAGE_TYPEDEF) != 0) ||
                     (local.c_name() != nullptr && local.c_name()->kind == CKind::Typedef);
    bool constant = local.decl() != nullptr && (local.decl()->group->storage & STORAGE_CONSTEXPR) != 0;
    question.for_constant = question.for_constant || constant;  // its stand-in is no named constant
    const Type *written = local.written_type();
    auto declared = [&](const std::string &as) {
        return written != nullptr ? written_declarator(written, type, as, question) : c_declaration(type, as);
    };
    bool exported = local.decl() != nullptr && local.decl()->sym != nullptr;
    bool unsized = type->kind == SemKind::Array && !type->length && !type->untold_length;  // which C does not define
    std::string storage = type_name ? "typedef " : exported || unsized ? "extern " : "";
    std::string declaration = storage + declared(name);

    // A header's tag is named before the function, where no block's tag of its name hides it.
    if (!question.block_declarations.empty() && !needs_block_tag(type) && !constant) {
        std::string stand_in = "__cove_local_" + name;
        question.add_stand_in(type, "typedef " + declared(stand_in) + ";\n");
        declaration = storage + stand_in + " " + name;
    }

    question.add_value(is_plain(local.decl(), local.param()) && (!constant || is_integer(type)) &&
                       !(exported && type->untold_length));
    question.stand_in_count++;  // the declaration below

    if (constant && type->kind != SemKind::Array && !question.subject.empty()) {
        std::string typed = is_integer(type) ? written_type(_types.without_quals(type), name, question, written)
                                             : declared(name);
        declaration = "constexpr " + typed + " = " + written_object(*local.decl(), question);
    } else if (!exported && local.param() == nullptr) {
        if (question.folds && local.decl() != nullptr && !question.objects.try_emplace(local.decl(), name).second) {
            return;  // declared already, with the names of its initializer, or by this call's caller
        }

        declaration += folded_value(type, local.decl(), question);
    }

    std::string line = "    " + declaration + ";\n";
    question.locals += question.locals.find(line) == std::string::npos ? line : "";
}

/**
 * libclang's answer whether C takes `value`, a macro's name or its call, as the initializer of an object of `target`,
 * with C's error (spec 2.4): `value` is set where it does. Null where no question is needed or can be asked: a value
 * with a type, but for the `void` C reads `({})` as; a type that is no aggregate, depends on a type parameter or is an
 * array of a length Cove does not know; and a use whose arguments, locals or target Cove cannot declare to libclang.
 * With `string`, also whether C takes an expression of an array's type with a macro in it, as it takes a string
 * literal, for an array of any length: asked about as the program writes it (written_constant).
 */
const MacroAnswer *Checker::initializer_answer(Expr *value, const SemType *target, bool string) {
    const NamePath &path = (value->kind == ExprKind::Call ? value->lhs : value)->name;
    bool arrays = string && value->sem->kind == SemKind::Array && target->kind == SemKind::Array;
    bool macro = arrays ? uses_macro(value) : path.to.c_name() != nullptr && path.to.c_name()->kind == CKind::Macro;
    bool untyped = arrays || is_void(value->sem) || (is_unknown(value->sem) && !value->sem->reason.empty());
    bool sized = arrays || target->kind != SemKind::Array || target->length.has_value();

    if (!macro || !untyped || !is_aggregate(target) || !sized || type_param_in(target) != nullptr) {
        return nullptr;
    }

    MacroQuestion question;
    question.standing = arrays;
    question.locals = arrays ? "    " + std::string(UNTOLD_VALUE) + "\n" : "";
    std::string text = arrays ? written_constant(value, question) : macro_use_text(value, question);
    declare_expansion_locals(path, question, value);
    add_cove_tags(target, true, question);

    if (question.blocking != nullptr) {
        return nullptr;
    }

    const SemType *declared = arrays ? _types.array_of(target->base) : target;
    std::string object = "    " + c_declaration(declared, "__cove_object__") + " = " + text + ";\n";
    const MacroAnswer &answer =
        _program.c_reader->ask(*_at.module, question.in_function(CQuestion::Kind::Value, object));

    // Where C takes it, what it references is the use's answer.
    value->rare.set(&ExprDetails::macro_answer, answer.value != nullptr ? &answer : value->rare->macro_answer);

    // A `void` value has its own error.
    return (answer.value != nullptr ? !misread(value, answer) : !is_void(value->sem)) ? &answer : nullptr;
}

/**
 * The type of a string literal (spec 2.4), after checking each of its pieces: C23's, `char[]`, for unprefixed literals
 * alone (6.4.5); else the type libclang gives its C text
 * in the module's C file as it stands on the literal's line. A name piece must be an object-like macro or a name
 * nothing binds, which only the C compiler may know: one bound to a local, a Cove declaration, a predefined function
 * name, a C function, variable or constant or a function-like macro is an error; one that names a type, which
 * resolution reports, gives no type. Pieces that libclang cannot read as one literal are an error, unless a piece binds
 * nothing, whose unknown type, and its reason, the literal then has. The silent unknown after an error.
 */
const SemType *Checker::string_literal_type(Expr *literal) {
    bool c23 = !literal->args.empty() || literal->text.starts_with('"');  // every piece so far is unprefixed
    const SemType *unbound = nullptr;  // the type of the first piece that binds nothing, which only C may know

    for (Expr *piece : literal->args) {
        check_expr(piece);
        const NamePath &name = piece->name;
        const CName *c = name.to.c_name();

        if (piece->kind == ExprKind::StringLiteral) {
            c23 = c23 && piece->text.starts_with('"');
        } else if (c != nullptr && c->names_type) {
            return _types.unknown();
        } else if (name.to.sym() != nullptr || name.to.is_local() || piece->rare->in_function != nullptr ||
                   (c != nullptr && (c->kind != CKind::Macro || c->function_like))) {
            error(piece->loc, "'" + name.spelling() + "' cannot join the string literal next to it: only a macro " +
                                  "that expands to a string literal can (spec 2.4)");

            return _types.unknown();
        } else {
            c23 = false;
            unbound = unbound == nullptr && c == nullptr ? piece->sem : unbound;
        }
    }

    if (c23) {
        return _types.array_of(_types.builtin(BuiltinKind::Char), string_length(*literal), true);
    }

    const MacroAnswer &answer = _program.c_reader->ask(*_at.module, value_question(literal_text(*literal)));

    if (answer.value == nullptr && unbound == nullptr) {
        error(literal->loc, "C does not read these pieces as one string literal: libclang reports \"" +
                                answer.problem + "\" (spec 2.4)");
    }

    return answer.value != nullptr ? answer.value : unbound != nullptr ? unbound : _types.unknown();
}

/**
 * Check a call with a macro's arguments (spec 2.4): when its callee is a function-like macro and the parser split its
 * arguments, their number by C23's rule, exactly the named parameters, at least as many with `...`; then each
 * argument by its role, a type where only a type may stand, a member designator against its base argument's members.
 *
 * @returns false after reporting a wrong number of arguments, which the C preprocessor stops at.
 */
bool Checker::check_macro_call(Expr *call) {
    const CName *macro = call->called->callee.c_name;
    size_t given = 0;

    for (const Expr *arg : call->args) {
        given += arg->macro_span;
    }

    if (macro != nullptr && macro->kind == CKind::Macro && macro->shape_unknown) {
        warning(call->lhs->loc, unknown_shape_message(callee_ident(call).name, "it does not check this call's arguments"));

        return true;
    }

    if (macro != nullptr && macro->function_like && call->preprocessor_split &&
        (given < macro->params || (given > macro->params && !macro->variadic))) {
        report_argument_count(call, macro->params, macro->params, given, macro->variadic);

        return false;
    }

    std::string callee = "'" + callee_ident(call).name + "'";

    for (size_t i = 0, piece = 0; i < call->args.size(); piece += call->args[i++]->macro_span) {
        Expr *arg = call->args[i];
        const MacroRole &role = arg->macro_role;
        bool named = designator_head(arg)->kind == ExprKind::Name;

        // A member designator's index expressions are values, which print lowered.
        for (Expr *step = arg; role.kind == MacroRole::Member && (step->kind == ExprKind::Member ||
                                                                  step->kind == ExprKind::Index); step = step->lhs) {
            if (step->kind == ExprKind::Index) {
                check_expr(step->rhs);
                check_expr(step->cond);
            }
        }

        if (role.kind == MacroRole::Type && arg->kind != ExprKind::TypeArg && arg->kind != ExprKind::Name) {
            error(arg->loc, callee + " needs a type as its argument " + std::to_string(piece + 1) + " (spec 2.4)");
        } else if (role.kind == MacroRole::Member && !named) {
            error(arg->loc, callee + " uses its argument " + std::to_string(piece + 1) + " as a member name of its " +
                                "argument " + std::to_string(role.base + 1) + ", as in 'offsetof(Pair, b)' or " +
                                "'offsetof(Circle, base.x)' (spec 2.4)");
        } else if (role.kind == MacroRole::Member) {
            check_designator(arg, macro_argument_at(call, role.base));
        }
    }

    return true;
}

/** The argument of the macro call `call` that spans its C preprocessor's argument `piece`, or null for none. */
const Expr *Checker::macro_argument_at(const Expr *call, size_t piece) {
    for (const Expr *arg : call->args) {
        if (piece < arg->macro_span) {
            return arg;
        }

        piece -= arg->macro_span;
    }

    return nullptr;
}

/**
 * Check `arg`, a member designator, a name then `.name` and `[index]` steps, against the C members of `base`, the
 * argument whose members it names: its type for a type, its checked type for a value, with pointer levels removed
 * (spec 2.4). Each name must be a field of the struct or union as C declares it, since a macro reads the C struct and
 * compose promotion does not apply (spec 5.1), and each index must apply to an array. A base of unknown type, a type
 * parameter's, and a C struct whose members are unknown or a macro stop the walk.
 */
void Checker::check_designator(Expr *arg, const Expr *base) {
    const SemType *type = base == nullptr                    ? nullptr
                          : base->kind == ExprKind::TypeArg ? lower_type(base->type)
                                                            : base->sem;
    std::vector<Expr *> steps;  // from the name on

    for (Expr *step = arg; steps.empty() || steps.front()->kind != ExprKind::Name; step = step->lhs) {
        steps.insert(steps.begin(), step);
    }

    while (type != nullptr && type->kind == SemKind::Pointer) {
        type = type->base;
    }

    for (const Expr *step : steps) {
        type = type != nullptr ? _types.without_quals(type) : nullptr;

        if (type == nullptr || is_unknown(type) || type_param_in(type) != nullptr) {
            return;
        }

        if (step->kind == ExprKind::Index) {
            if (step->op == ":") {
                error(step->loc, "'[a:b]' makes a slice, which a member designator cannot name (spec 2.4)");

                return;
            }

            if (type->kind != SemKind::Array) {
                error(step->loc, "'[]' in a member designator needs an array, but '" + describe_type(type) +
                                     "' is not one (spec 2.4)");

                return;
            }

            type = type->base;
            continue;
        }

        const Ident &member = step->kind == ExprKind::Name ? step->name.segments[0] : step->access->member;

        if (!is_record(type)) {
            error(member.loc, "'" + member.name + "' names a member, which needs a struct or union, but '" +
                                  describe_type(type) + "' is neither (spec 2.4)");

            return;
        }

        MemberLookup found = lookup_member(*type->tag, member, false);
        bool field = found.outcome == MemberLookup::Outcome::Field;

        if (field && !found.path.empty()) {
            std::string path = dotted_path(found.path);
            error(member.loc, "'" + member.name + "' is promoted from '" + path + "' in Cove, but '" +
                                  type->tag->sym->name + "''s C struct has no member '" + member.name + "', and a " +
                                  "macro reads the C struct: write '" + path + "." + member.name + "' (spec 5.1)");

            return;
        }

        if (!field) {
            bool function =
                found.outcome == MemberLookup::Outcome::Method || found.outcome == MemberLookup::Outcome::Bound;
            report_member_lookup(member, type, function ? MemberLookup{} : found, nullptr, NameUse::Field);

            return;
        }

        check_written_member(member, type->tag, false);
        type = view(found.field->type);
    }
}

/**
 * Note `member`, a member name the module prints as written, and report it when a macro of its C file replaces it
 * (spec 2.4): a function-like one where it is `called`, which replaces it whatever its type; else for a Cove struct
 * `owner`, unless the field's definition, in its module's types header, was already reported; not for a C struct's, as
 * a member macro is how C libraries rename members. For a member of `unknown`, a type Cove cannot tell, `owner` null,
 * a warning that Cove cannot tell whether the member is the macro's, which gives the reason; nothing for the silent
 * unknown.
 *
 * @returns true if it reported.
 */
bool Checker::check_written_member(const Ident &member, const TagInfo *owner, bool called, const SemType *unknown) {
    _program.modules.at(static_cast<size_t>(_at.module->index))->written_names.insert(member.name);
    const Module *defining = owner != nullptr && owner->def != nullptr && owner->sym != nullptr ? owner->sym->module
                                                                                                : nullptr;

    if (owner == nullptr && (unknown == nullptr || unknown->reason.empty())) {
        return false;
    }

    const CName *macro = c_meaning(*_at.module, member.name).expands(called);
    bool reported = defining != nullptr && c_meaning(*defining, member.name).expands(false) != nullptr;
    bool call = called && macro != nullptr && macro->function_like;

    if (macro == nullptr || (reported && !called) || (owner != nullptr && defining == nullptr && !call)) {
        return false;
    }

    std::string named = call ? "" : " cannot be named in this module";

    // A called function-like macro replaces the member of a C struct or of a type Cove cannot tell alike. Otherwise a
    // header's macro may be a C struct's member macro, which C means, and the type that would tell is one Cove cannot
    // tell.
    if (call && defining == nullptr) {
        std::string fix = "; to call the member, put it in parentheses, as in '(s." + member.name + ")(…)', which the "
                          "preprocessor does not expand, or write what the macro expands to";
        error(member.loc, macro_collision_message("the member '" + member.name + "'", *macro, true, fix));
    } else if (owner == nullptr) {
        std::string file = macro->file.substr(macro->file.rfind('/') + 1);
        std::string defines = macro->command_line ? "a '-D' flag defines"
                              : file.empty()        ? "the C compiler predefines"
                                                    : "'" + file + "' defines";
        warning(member.loc, "Cove cannot tell whether '" + member.name + "' is the member that " + defines +
                                " as a macro, as for a C struct, or one the macro replaces in the generated C: " +
                                unknown->reason + " (spec 2.4)");
    } else {
        std::string name = (defining != _at.module ? defining->name + "::" : "") + owner->sym->name;
        std::string subject = "'" + member.name + "', a field of '" + name + "'," + named;
        error(member.loc, macro_collision_message(subject, *macro, call, "; rename the field"));
    }

    return true;
}

void Checker::note_unknown(const SemType *type, const std::string &use, const Loc &loc) {
    if (is_unknown(type) && type != nullptr && !type->reason.empty() && !type->reported) {
        warning(loc, "Cove cannot tell the type of this operand, so " + use + ": " + type->reason + " (spec 2.4)");
    }
}

/**
 * libclang's answer for the value of the object-like macro `path` where it is used (value_question): its type, whether it
 * is a null pointer constant, and C's error.
 */
const MacroAnswer *Checker::macro_value(const NamePath &path) {
    const std::string &name = path.segments.back().name;

    return &_program.c_reader->ask(*_at.module, value_question(name));
}

} // namespace cove
