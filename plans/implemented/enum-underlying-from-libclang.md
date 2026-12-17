---
depends-on: [self-referential-tagless-types]
---

# Enum Types Asked with the Enum's Definition — Implementation Plan

## Overview

Cove asks libclang the underlying type of a Cove enum without a fixed type (spec 7.4). Today the question writes each enumerator's value as a number, so Cove asks only when it knows every value. An enum with a value Cove does not evaluate, such as `TWICE(3)`, `sizeof(int)` or a header macro of a 128-bit type, is never asked. Its type is one Cove cannot tell (`Checker::decide_enum`, [src/sema/check_constant.cpp:822](src/sema/check_constant.cpp#L822)).[^which]

That untold type then spoils macro questions. `add_cove_tags` ([src/sema/check_macros.cpp:32](src/sema/check_macros.cpp#L32)) leaves such an enum out of the C it writes, and libclang recovers from the gap with a wrong answer. On this branch, with `#define SOME_HEADER_MACRO ((unsigned __int128)3)`, this code gives two wrong diagnostics:[^repro]

```cove
typedef struct {
    enum { LO, HI = SOME_HEADER_MACRO } k;
    int v;
} S;

int f(S s) {
    (void)ID(s.k).x;    // error: … the operand has type 'int'          (it is the enum)
    return ID(s).v;     // error: 'struct <anonymous>' has no member named 'v'
}
```

This plan asks libclang with the enum's own definition. The question holds each enumerator with its value as C writes it: the parts Cove knows as numbers, and the rest as C, with the Cove constants, types and variables it names. The same question also gives the constants' type, `int` or the enum's (C23 6.7.3.3). Any macro question that still reaches an enum whose type Cove cannot tell is not answered, and gives that enum's reason. The change lives in the checker's constant code ([src/sema/check_constant.cpp](src/sema/check_constant.cpp)), the enum question ([src/backend/c_probe.cpp](src/backend/c_probe.cpp)), the macro questions ([src/sema/check_macros.cpp](src/sema/check_macros.cpp), [src/sema/check_c_names.cpp](src/sema/check_c_names.cpp)) and libclang's answer reader ([src/sema/c_headers.cpp](src/sema/c_headers.cpp)).

**Budget:** at most 185 added lines of code under `src/` (300 with comments and blank lines), counted by the formula in `## Verification`; at most 110 added test lines. Line numbers in this plan are those of `feature/clang-own-records` (3cf2ea75); the plan `self-referential-tagless-types`, which comes first, moves some of them.

---

## Decisions made by the user (2026-12-17)

1. **Ask libclang for the type.** An enum without a tag whose underlying type Cove cannot tell is no longer left out of a question. Cove asks libclang for its type with the enum's own definition, its enumerators and their value expressions as the generated C writes them, rather than saying it cannot tell.

Every other choice below is this plan's proposal.

---

## Architecture Decisions

### The question holds the enum's definition, written by the checker (proposal)

`Checker::decide_enum` writes each enumerator's value as C through a new function, `Checker::enum_value_text`, and asks the question whatever the values are. This follows the precedent of macro questions: `question_argument` ([src/sema/check_macros.cpp:97](src/sema/check_macros.cpp#L97)) writes a literal or a C name as written, a Cove type through `add_cove_tags` and `c_declaration`, and a Cove value as a stand-in lvalue of its type. The enum writer adds one thing the precedent lacks: a Cove constant whose value Cove does not know is written as its own value's C.[^checker-writes]

| Part of a value | Written in the question |
|---|---|
| any part whose value Cove knows, `4`, `RED + 1` | that value cast to its type: `((int)4)` |
| a literal Cove does not evaluate, `2.5` | as written |
| a C name, `SOME_HEADER_MACRO` | as written |
| a call of a C function or function-like macro, `TWICE(3)` | `TWICE(((int)3))`: each argument by its role, as `question_argument` does |
| an enumerator of the enum asked, value unknown, `HI` | its name in the question: `__cove_e1__` |
| an enumerator of another enum, value unknown, `T0` of `enum Twice { T0 = TWICE(3) }` | its value's C cast to its type: `((int)((int)(TWICE(((int)3))) + 0))` |
| an enumerator without `= e` after such a one, the second after `T0` | the same, `+ 2` in place of `+ 0` |
| a `constexpr` object, value unknown, `constexpr long D = sizeof(int) * 2;` | `((long)(sizeof(int) * ((int)2)))` |
| a Cove type, `sizeof(struct Pair)` | `sizeof(struct main__Pair)`, the struct defined first as `add_cove_tags` does |
| a Cove variable or function, `table` of `int table[4]` | a stand-in, `(*(__cove_value_0 *)0)` with `typedef int __cove_value_0[4];`, which C takes only where nothing is evaluated, as in `sizeof` |
| operators, `?:`, casts, `sizeof`, `alignof`, `[]` | as C, each operand written by these rules; a unary operator's operand in parentheses |
| a member access, a compound literal, `??`, `?.`, a call of a Cove function, a macro whose expansion names a local | not written: the type is one Cove cannot tell, with that reason (below) |

The enum is written as the generated C writes it, with question names and its attributes:

```c
// enum { LO, HI = SOME_HEADER_MACRO }
typedef enum { __cove_e0__, __cove_e1__ = SOME_HEADER_MACRO } __cove_enum__;
// enum After { AF = T0 + 1 }, after enum Twice { T0 = TWICE(3) } is decided
typedef enum { __cove_e0__ = ((int)((int)(TWICE(((int)3))) + 0)) + ((int)1) } __cove_enum__;
```

An enumerator without `= e` has no `=` in the question, so C computes it as the previous plus 1. A known part is cast to its own type, so C sees the type each constant has while the list is read.[^known-cast] Cove's own knowledge of the values does not change: `WORD` of `enum Sized { WORD = sizeof(int) }` still has a value Cove does not evaluate (spec 7.13).[^values]

### The same question gives the constants' type (proposal)

A constant's type is `int` when every value fits `int`, else the enum's (C23 6.7.3.3). With a value Cove does not know, Cove cannot tell which. Today it gives such a constant the silent unknown type, which would hide the reason once the enum's type is known. The question's probe therefore answers both facts at once:

| Constants | Answer, `__typeof__` of the probe | `EnumAnswer` |
|---|---|---|
| `int`, as `enum { A = TWICE(3) }` | `unsigned int` | `underlying` `unsigned int`, `enum_typed_constants` false |
| the enum's, as `enum { A = sizeof(int), B = 3000000000 }` | `unsigned int *` | `underlying` `unsigned int`, `enum_typed_constants` true |
| `int`, with a negative value, as `enum { A = TWICE(3) - 7 }` | `int` | `underlying` `int`, `enum_typed_constants` false |

The probe is `_Generic(__cove_e0__, int: G, default: (__typeof__(G) *)0)`, where `G` is today's `_Generic` over pointers to the integer types.[^encoding] `TagInfo::enum_typed_constants` keeps the flag, and `enum_constants_type` reads it where a value is unknown.

### clang's too-large warning is read in the question (proposal)

clang gives an enum whose values no integer type holds a type that truncates them, with the warning `-Wenum-too-large`. Today Cove finds that by checking each known value against the answer. With values Cove does not know, only clang can tell. The enum question is therefore asked with warnings: `RETURNS_FLAGS` ([src/sema/c_headers.cpp:88](src/sema/c_headers.cpp#L88)) becomes `WARNING_FLAGS` and gains `-Wenum-too-large`, and `read_answer` takes that warning in the question as the answer's problem, as it takes an error.[^warnings] `enum_underlying` then gives `TypeTable::too_large_enum`'s type, whose message a header enum already uses, and `decide_enum`'s own check of the values is deleted.

### A question that reaches an enum Cove cannot tell is not answered (proposal)

After this plan, a Cove enum's type is one Cove cannot tell only when libclang rejects the enum, when its values exceed every integer type, or when a value holds a form Cove does not write. A macro question that reaches such an enum would still get a wrong answer from libclang's recovery. So `add_cove_tags` records the first such enum's underlying type in a new field, `MacroQuestion::untold`, and each question that uses `add_cove_tags` reads it:

| Question | With `untold` set |
|---|---|
| a macro call's value (`macro_call_type`) | the call has the enum's untold type, as for an argument of unknown type |
| an object-like macro typed with the locals it names (`expansion_type`) | the use has the enum's untold type |
| the enum question itself (`decide_enum`) | the enum's type is one Cove cannot tell, for that reason |
| the C-name check (`check_c_name`) | no question: the C compiler judges the clash at the Cove line[^c-name] |

This removes the known gap of `.agents/ssot/macro-calls.md` on enums without a tag: no question leaves such an enum out and reads libclang's recovery.

### What still cannot be asked (proposal)

The enum's type is one Cove cannot tell, with a reason, in these cases. Spec 7.4 states them as rules:

| Case | Reason |
|---|---|
| a value holds a member access, a compound literal, `??`, `?.`, a call of a Cove function, or a macro whose expansion names a local | `the value of 'MB' holds a member access, which Cove does not write in a question, so Cove cannot ask libclang the underlying type of 'enum Member'`[^member] |
| a value names a type or Cove name whose type Cove cannot tell, or one a type parameter decides | that type's reason, or `the value of 'N' depends on 'T'`, then `, so Cove cannot ask libclang the underlying type of '…'` |
| libclang rejects the enum, as `enum Bad { BAD = counted }` with `int counted` | `libclang gives no underlying type of 'enum Bad': expression is not an integer constant expression` |
| the values exceed every integer type | `clang has no integer type that holds every value of 'enum Huge'` |
| a value needs the enum's own type, `enum F { C = sizeof(enum F) }`, which C rejects | the silent unknown, as today for a cycle C rejects[^silent] |

---

## Public API

No user-facing API changes. Internal declarations:

```cpp
// src/sema/check.h — replaces EnumQuestion's `values` and EnumTypeAnswers' result
/** A Cove enum without a fixed type, asked with its definition once its type is first needed (spec 7.4). */
struct EnumQuestion {
    TagInfo *tag = nullptr;
    const Module *module = nullptr;  // the enum's own module, in whose C file it is asked
    std::string head;                // the C its values need first: Cove tags and stand-ins (Checker::enum_value_text)
    std::vector<std::string> values; // each enumerator's value as C, empty for one C computes as the previous plus 1
    std::vector<TagInfo *> tags;     // the Cove tags `head` declares, as CReader::ask takes them
};

/** libclang's answer for an EnumQuestion (spec 7.4). */
struct EnumAnswer {
    const SemType *underlying = nullptr;  // an integer builtin, or an unknown type with the reason
    bool enum_typed_constants = false;    // its constants have the enum's type rather than `int` (C23 6.7.3.3)
};

using EnumTypeAnswers = std::function<EnumAnswer(const EnumQuestion &)>;

// src/backend/c_probe.h
EnumAnswer enum_underlying(Program &program, const EnumQuestion &question);

// src/sema/types.h, struct TagInfo, after `underlying`
bool enum_typed_constants = false;

// src/sema/check_internal.h, struct MacroQuestion, after `for_constant`
const SemType *untold = nullptr;  // the underlying type of the first Cove enum it reaches that Cove cannot tell

// src/sema/check_internal.h, class Checker, after `enumerator_value`
const Decl *constexpr_object(const NamePath &path);
std::string enum_value_text(const Expr *expr, const Enumerator &at, MacroQuestion &question, const SemType *&blocking);
std::string enum_name_text(const NamePath &path, const Enumerator &at, MacroQuestion &question,
                           const SemType *&blocking);
std::string enum_call_text(const Expr *call, const Enumerator &at, MacroQuestion &question, const SemType *&blocking);
std::string question_type_text(const SemType *type, const std::string &name, const Enumerator &at,
                               MacroQuestion &question, const SemType *&blocking);

// src/sema/c_headers.h, CReader
const MacroAnswer &ask(const Module &module, const std::string &snippet, const std::vector<TagInfo *> &cove_tags,
                       const RoleProbe *probe = nullptr, bool warnings = false);
```

---

## Internal Structure

`decide_enum`, the part after the fixed-type `return` (replaces `values`, `open_value`, the `EnumQuestion` loop and both branches):

```cpp
// libclang reads the enum as C writes it (spec 7.4): each value's C, after the Cove tags and stand-ins it needs; a
// value Cove does not write, or a type it cannot tell, leaves the type to that reason.
MacroQuestion written;
const SemType *blocking = nullptr;
EnumQuestion question{.tag = &tag, .module = module};

for (const Enumerator &enumerator : decl.enumerators) {
    question.values.push_back(enumerator.value != nullptr ? enum_value_text(enumerator.value, enumerator, written, blocking)
                                                          : "");
}

blocking = blocking != nullptr ? blocking : written.untold;
question.head = written.declarations + written.definitions + written.stand_ins;
question.tags = written.tags;
EnumAnswer answer = blocking == nullptr ? _answers(question) : EnumAnswer{};
std::string cannot_ask = ", so Cove cannot ask libclang the underlying type of '" + tag.name + "'";
tag.underlying = blocking == nullptr        ? answer.underlying
                 : blocking->reason.empty() ? blocking
                                            : _types.untold(blocking->reason + cannot_ask);
tag.enum_typed_constants = answer.enum_typed_constants;
_module = outer;
```

`enum_value_text`, after `decide_enum` in `check_constant.cpp`:

```cpp
ConstantValue value = constant_value(expr);
MacroRole::Kind role = expr->macro_role.kind;  // a macro argument's role, else Value
auto text = [&](const Expr *part) { return enum_value_text(part, at, question, blocking); };
auto type = [&](const Type *written) { return question_type_text(lower_type(written), "", at, question, blocking); };

// A constant of an enum still being decided has no integer type yet, so it is written by its kind.
if (value.state == ConstantValue::State::Known && is_integer(integer_type_of(value.type))) {
    return "((" + c_declaration(integer_type_of(value.type), "") + ")" + c_integer_text(value.value) + ")";
}

if (expr->kind == ExprKind::MacroTokens ||
    (role != MacroRole::Value && (role != MacroRole::Type || expr->kind == ExprKind::Name))) {
    return expr->macro_arg_text;  // as question_argument keeps it
}

switch (expr->kind) {
case ExprKind::IntLiteral:  /* FloatLiteral, CharLiteral, BoolLiteral, NullptrLiteral */  return expr->text;
case ExprKind::StringLiteral: return literal_text(*expr);
case ExprKind::Name: if (expr->name.expansion_locals.empty()) { return enum_name_text(expr->name, at, question, blocking); } break;
case ExprKind::Call: if (/* callee a Name with no sym and LocalRef{} */) { return enum_call_text(expr, at, question, blocking); } break;
case ExprKind::Paren: return "(" + text(expr->lhs) + ")";
case ExprKind::Unary: return expr->op + "(" + text(expr->lhs) + ")";
case ExprKind::PostIncDec: return text(expr->lhs) + expr->op;
case ExprKind::Binary: case ExprKind::Assign: return text(expr->lhs) + " " + expr->op + " " + text(expr->rhs);
case ExprKind::Comma: return text(expr->lhs) + ", " + text(expr->rhs);
case ExprKind::Conditional: return text(expr->cond) + " ? " + text(expr->lhs) + " : " + text(expr->rhs);
case ExprKind::Index: return text(expr->lhs) + "[" + text(expr->rhs) + "]";
case ExprKind::Cast: return "(" + type(expr->type) + ")" + text(expr->lhs);
case ExprKind::SizeofExpr: return "sizeof(" + text(expr->lhs) + ")";
case ExprKind::SizeofType: return "sizeof(" + type(expr->type) + ")";
case ExprKind::AlignofType: return "alignof(" + type(expr->type) + ")";
case ExprKind::TypeArg: return type(expr->type);
default: break;  // Member, CompoundLiteral, Coalesce, Chain
}

std::string what = expr->kind == ExprKind::Member            ? "a member access"
                   : expr->kind == ExprKind::CompoundLiteral ? "a compound literal"
                   : expr->kind == ExprKind::Call            ? "a call of a Cove function"
                   : expr->kind == ExprKind::Name            ? "a macro whose expansion names a local"
                                                             : "'??' or '?.'";
blocking = blocking != nullptr ? blocking
                               : _types.untold("the value of '" + at.name.name + "' holds " + what +
                                               ", which Cove does not write in a question");

return "0";
```

Write the switch with one `case` label per line and braces as the code conventions require; the sketch above is compressed.

`enum_name_text`:

```cpp
const Enumerator *enumerator = path.sym != nullptr ? path.sym->enumerator : path.local.enumerator;
const TagDecl &asked = *at.owner;

if (enumerator != nullptr && enumerator->owner == &asked) {
    return "__cove_e" + std::to_string(enumerator - asked.enumerators.data()) + "__";
}

// Another enum's constant: the value of the nearest one at or before it with `= e`, plus the count between them, in
// the constant's own type, which decides that enum first (enumerator_type).
if (enumerator != nullptr) {
    const Enumerator *valued = enumerator;

    while (valued->value == nullptr && valued != enumerator->owner->enumerators.data()) {
        valued--;
    }

    std::string type = question_type_text(integer_type_of(enumerator_type(*enumerator)), "", at, question, blocking);
    std::string base = valued->value != nullptr ? enum_value_text(valued->value, at, question, blocking) : "0";

    return "((" + type + ")((" + type + ")(" + base + ") + " + std::to_string(enumerator - valued) + "))";
}

// A constexpr object as its initializer's C in its type; one met again, a cycle C rejects, falls to a stand-in.
const Decl *constant = constexpr_object(path);

if (constant != nullptr && _constants_in_progress.insert(constant).second) {
    std::string type = question_type_text(_types.without_quals(decl_type(constant)), "", at, question, blocking);
    std::string text = "((" + type + ")(" + enum_value_text(constant->init->expr, at, question, blocking) + "))";
    _constants_in_progress.erase(constant);

    return text;
}

if (path.sym == nullptr && path.local == LocalRef{}) {
    return path.segments.back().name;  // a C name
}

// Any other Cove name as a stand-in of its type, which C takes only where nothing is evaluated (question_argument).
const Decl *decl = path.sym != nullptr ? (path.sym->definition != nullptr ? path.sym->definition : path.sym->decl)
                                       : path.local.decl;
const SemType *type = decl != nullptr                     ? decl_type(decl)
                      : path.local.param != nullptr        ? param_type(*path.local.param)
                      : path.local.c_name != nullptr       ? path.local.c_name->type
                                                           : _types.unknown();  // resolution reported it
std::string stand_in = "__cove_value_" + std::to_string(std::ranges::count(question.stand_ins, '\n'));
question.stand_ins += "typedef " + question_type_text(type, stand_in, at, question, blocking) + ";\n";

return "(*(" + stand_in + " *)0)";
```

`question_type_text` (the type as C spells it, its tags added to `question`):

```cpp
const SemType *param = type_param_in(type);
const SemType *untold = is_unknown(type)   ? type
                        : param != nullptr ? _types.untold("the value of '" + at.name.name + "' depends on '" +
                                                           param->param->name.name + "'")
                                           : nullptr;

if (untold != nullptr) {
    blocking = blocking != nullptr ? blocking : untold;

    return "int " + name;  // a placeholder: a blocked question is not asked
}

add_cove_tags(type, true, question);

return c_declaration(type, name);
```

`enum_call_text` writes `call->lhs->name.segments.back().name`, then `(`, each of `call->args` through `enum_value_text` separated by `, ` (by index, so an empty first argument keeps its comma), then `)`.

`constexpr_object(path)` moves the test out of `named_constant` ([src/sema/check_constant.cpp:488](src/sema/check_constant.cpp#L488)): the `Decl` a `Variable` symbol's definition, else its declaration, else `path.local.decl`, when its group has `STORAGE_CONSTEXPR` and an initializer that is no brace list; else null. `named_constant` then reads `const Decl *decl = constexpr_object(path);` and tests `decl != nullptr && _constants_in_progress.insert(decl).second`.

`enum_constants_type` ([src/sema/check_constant.cpp:703](src/sema/check_constant.cpp#L703)), its last line becomes:

```cpp
if (std::ranges::any_of(values, too_big)) {
    return enum_type;
}

// A value Cove does not evaluate leaves the type to libclang's answer, once the enum is decided (decide_enum).
const TagInfo &info = *enum_type->tag;

return !is_integer(info.underlying) ? nullptr : info.enum_typed_constants ? enum_type : int_type;
```

`enum_underlying` ([src/backend/c_probe.cpp:274](src/backend/c_probe.cpp#L274)):

```cpp
std::string text = question.head + "typedef enum " + attrs + (attrs.empty() ? "{" : " {");

for (size_t j = 0; j < question.values.size(); j++) {
    std::string value = question.values[j].empty() ? "" : " = " + question.values[j];
    text += (j == 0 ? " __cove_e" : ", __cove_e") + std::to_string(j) + "__" + value;
}

// `underlying` is a value of the enum's underlying type (the existing comment on compatible pointers stays); the
// answer is that type where the constants are `int`, and a pointer to it where they have the enum's type.
std::string underlying = "_Generic((__cove_enum__ *)0";
// … the existing loop over BuiltinKind::Bool to UnsignedInt128, appending to `underlying` …
underlying += ")";
text += " } __cove_enum__;\nvoid __cove_value__(void) { __typeof__((_Generic(__cove_e0__, int: " + underlying +
        ", default: (__typeof__(" + underlying + ") *)0))) *__cove_result__; }\n";
const MacroAnswer &answer = program.c_reader->ask(*question.module, text, question.tags, nullptr, true);
const SemType *type = answer.problem.empty() ? answer.value : nullptr;  // an error's recovery is no answer
bool enum_typed = type != nullptr && type->kind == SemKind::Pointer;
const std::string &name = question.tag->name;

if (type != nullptr) {
    return {.underlying = enum_typed ? type->base : type, .enum_typed_constants = enum_typed};
}

return {.underlying = answer.problem == ENUM_TOO_LARGE
                          ? program.types.too_large_enum(name)
                          : program.types.untold("libclang gives no underlying type of '" + name + "': " + answer.problem)};
```

with, in the file's anonymous namespace, `constexpr std::string_view ENUM_TOO_LARGE = "enumeration values exceed range of largest integer";` and the doc comment "clang 20's text of `-Wenum-too-large`, a warnings question's problem (read_answer)".

---

## Ordered Implementation Steps

1. **Answer types.** In [src/sema/check.h](src/sema/check.h) (lines 16–24), replace `EnumQuestion` and `EnumTypeAnswers` with the `## Public API` versions and add `EnumAnswer` between them. In [src/backend/c_probe.h](src/backend/c_probe.h) line 40, `enum_underlying` returns `EnumAnswer`; its doc comment becomes "libclang's answer for the Cove enum `question.tag`, asked with its definition in `question.module` (spec 7.4)". In [src/sema/types.h](src/sema/types.h), after `TagInfo::underlying` (line 105), add `enum_typed_constants` with the doc comment "A Cove enum without a fixed type: libclang gives its constants the enum's type, not `int`, as a value outside `int` does (C23 6.7.3.3); enum_constants_type reads it where Cove does not know every value." `src/main.cpp` line 733 needs no change. Check: `grep -n "EnumAnswer" src/sema/check.h src/backend/c_probe.h` lists the struct, the alias and the declaration.

2. **Warnings questions.** In [src/sema/c_headers.cpp](src/sema/c_headers.cpp), rename `RETURNS_FLAGS` (line 88) to `WARNING_FLAGS`, add `"-Wenum-too-large"` (array size 3), and change its doc comment to "What a warnings question's parse passes libclang in place of `-w`: every warning off, the null-pointer warnings its stand-ins would give among them, then the ones it reads: control reaching the end of the returns question's function (CReader::returns), and an enum's values exceeding every integer type (enum_underlying)." Rename its uses at lines 602 and 3553–3563. In `read_answer` (line 3787), in the diagnostics loop, add `bool too_large = question && take(clang_getDiagnosticOption(diagnostic, nullptr)) == "-Wenum-too-large";` and make the error test `(... >= CXDiagnostic_Error && question && text != FALLS_OFF) || too_large`; extend the function's doc comment: "…; in a warnings question, clang's `-Wenum-too-large` is a problem as an error is." Add `bool warnings = false` after `probe` to `CReader::ask` in [src/sema/c_headers.h](src/sema/c_headers.h) line 389, with `@param warnings - parse with WARNING_FLAGS in place of -w, so that the problem holds clang's warning that an enum's values exceed every integer type.`, and pass it on at line 4351. Check: `grep -n "RETURNS_FLAGS" src` finds nothing.

3. **The enum question.** Rewrite `enum_underlying` ([src/backend/c_probe.cpp:274](src/backend/c_probe.cpp#L274)) as `## Internal Structure` shows, adding `ENUM_TOO_LARGE`. Check: `grep -n "c_integer_text" src/backend/c_probe.cpp` finds nothing.

4. **Macro questions read `untold`.** In [src/sema/check_internal.h](src/sema/check_internal.h), add `MacroQuestion::untold` after `for_constant` (line 106) with the `## Public API` comment. In `add_cove_tags` ([src/sema/check_macros.cpp:32](src/sema/check_macros.cpp#L32)), in the block that first meets a tag, after `fixed` is computed, add `question.untold = question.untold == nullptr && tag->kind == TagKind::Enum && fixed.empty() ? underlying : question.untold;` with the comment "An enum whose type Cove cannot tell has no C a question can write, so the question cannot be answered (spec 2.4)." Change the doc comment's end to "…, an enum with its underlying type and one enumerator; an enum whose underlying type Cove cannot tell is not written, and is the question's `untold`; a C tag is the module's headers' own." In `macro_call_type` (line 166), after the arguments loop, add `blocking = blocking != nullptr ? blocking : question.untold;`. In `expansion_type` (line 230), after the locals loop, return `question.untold` when it is set. In `check_c_name` ([src/sema/check_c_names.cpp:136](src/sema/check_c_names.cpp#L136)), return when `text.empty() || question.untold != nullptr`, and add to its doc comment: "A declaration that reaches an enum whose type Cove cannot tell is left to the C compiler." Check: `grep -n "question.untold" src/sema/*.cpp` lists four files' uses.

5. **The writer.** In [src/sema/check_constant.cpp](src/sema/check_constant.cpp), add `constexpr_object` before `named_constant` and use it there; add `question_type_text`, `enum_value_text`, `enum_name_text` and `enum_call_text` after `decide_enum`, each with a doc comment (the first sentence of each is in `## Internal Structure`'s lead-ins; `enum_value_text`'s states the table of the first decision). Declare them in [src/sema/check_internal.h](src/sema/check_internal.h) after `enumerator_value` (line 492). Check: the build compiles them (step 7).

6. **Deciding.** In `decide_enum` ([src/sema/check_constant.cpp:822](src/sema/check_constant.cpp#L822)), replace everything after the fixed-type `return` with `## Internal Structure`'s code; `enum_values` and `holds_integer` are no longer called there. Change `enum_constants_type` as shown, and its doc comment's end to "…, the enum's when a known value does not, libclang's answer where a value is unknown (TagInfo::enum_typed_constants), null while the enum is decided or when its type cannot be told." Change `decide_enum`'s doc comment in `check_internal.h` (line 294) to "Decide `tag` once if it is an open Cove enum (_open_enums): its fixed type, else libclang's for its definition as C writes it (enum_value_text, _answers)." Check: `grep -n "cannot ask libclang the underlying type" src` finds only the `cannot_ask` line.

7. **Build.** `make` (debug_checked) and `make lint` under the heavy lock. Check: both pass.

8. **New test.** Add `tests/diagnostics/enum_underlying_asked/` with `main.cove`, `values.h` and `expected.txt` as `## Expected Behaviour` gives them. Check: the diagnostics command of `## Verification` prints nothing for it, on the host and with each `--target`.

9. **Changed tests.** Make the edits of `## Expected Behaviour`, "Existing tests". Check: the diagnostics command prints nothing for `exact_parameters`, `unknown_reasons` and `default_arguments`.

10. **Documentation.** Make the edits of `## Documentation Impact`. Check: `grep -rn "Cove does not evaluate the value of 'WORD', so it cannot ask" docs .agents` finds nothing; `grep -n "An enum without a tag whose underlying\|An enum with neither a tag" .agents/ssot/macro-calls.md` finds nothing.

11. **Full run.** `make test` under the project's guarded-run rules. Check: it passes, with only the test changes of steps 8 and 9.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check.h` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_constant.cpp` |
| Modify | `src/sema/check_macros.cpp` |
| Modify | `src/sema/check_c_names.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/backend/c_probe.h` |
| Modify | `src/backend/c_probe.cpp` |
| Create | `tests/diagnostics/enum_underlying_asked/main.cove` |
| Create | `tests/diagnostics/enum_underlying_asked/values.h` |
| Create | `tests/diagnostics/enum_underlying_asked/expected.txt` |
| Modify | `tests/diagnostics/exact_parameters/expected.txt` |
| Modify | `tests/diagnostics/unknown_reasons/main.cove` |
| Modify | `tests/diagnostics/unknown_reasons/expected.txt` |
| Modify | `tests/diagnostics/default_arguments/main.cove` |
| Modify | `tests/diagnostics/default_arguments/expected.txt` |
| Modify | `docs/spec/7-4-lowering.md` |
| Modify | `docs/spec/7-13-exact-parameters.md` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/rationale/macro-calls.md` |
| Modify | `docs/rationale/exact-parameters.md` |
| Modify | `docs/build/commands.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/enum-types.md` |
| Modify | `.agents/ssot/macro-calls.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All cases are diagnostics tests (`cove emit`), so all are automatic. Every output is the same on x86-64, AArch64 and RISC-V 64: each picks `unsigned int` for an enum of non-negative values within `unsigned int`, and `int` and `long` have the same sizes.[^encoding]

### New test `tests/diagnostics/enum_underlying_asked`

`values.h`:

```c
#define ID(x) (x)
#define TWICE(x) ((x) * 2)
#define SOME_HEADER_MACRO ((unsigned __int128)3)
```

`main.cove` (line numbers matter: the file starts with the four comment lines):

```cove
// Enum types asked with the enum's definition (spec 7.4): libclang reads each value Cove does not evaluate as C
// writes it, with the Cove constants, types and variables it names, and gives the underlying type and the constants'
// type; a value Cove does not write, or one C rejects, leaves the type to its reason, which a macro call whose
// argument reaches the enum passes on (spec 2.4).
import c "values.h";

typedef struct {
    enum { LO, HI = SOME_HEADER_MACRO } k;
    int v;
} S;

typedef enum { K0 = SOME_HEADER_MACRO } Kind;
enum Twice { T0 = TWICE(3) }
enum Big { B0 = TWICE(1500000000u) }
enum After { AF = T0 + 1 }
constexpr long DOUBLE_INT = sizeof(int) * 2;
enum Doubled { DOUBLED = DOUBLE_INT }
struct Pair { int a; int b; }
enum PairSize { PAIR_SIZE = sizeof(struct Pair) }
int table[4] = {};
enum Count { COUNT = sizeof(table) / sizeof(table[0]) }
enum Huge { HUGE_LOW = -1, HUGE_HIGH = TWICE(0x4000000000000000ul) }
struct Pair origin = { 4, 5 };
enum Member { MB = sizeof(origin.a) }
int counted = 0;
enum Bad { BAD = counted }
typedef struct { enum Bad b; int v; } HoldsBad;

static void take_int([[exact]] int v) {
    (void)v;
}

static void take_kind([[exact]] Kind k) {
    (void)k;
}

int main() {
    S s = {};
    Kind kind = K0;
    enum Twice t = T0;
    enum After af = AF;
    enum Doubled d = DOUBLED;
    enum PairSize ps = PAIR_SIZE;
    enum Count c = COUNT;
    enum Huge h = HUGE_LOW;
    enum Member mb = MB;
    enum Bad bad = BAD;
    HoldsBad hb = {};
    (void)ID(s).v.x;        // int: the struct is asked with its enum's type
    (void)ID(s.k).x;        // the enum without a tag
    take_kind(ID(kind));    // passes: the call has the enum's own type
    (void)(kind + 0).x;     // unsigned int
    (void)(t + 0).x;        // unsigned int
    take_int(T0);           // passes: an int, as 6 fits int
    take_int(B0);           // enum Big: 3000000000 is outside int
    (void)(af + 0).x;       // unsigned int: 7, through T0's C
    (void)(d + 0).x;        // unsigned int: 8, through DOUBLE_INT's C
    (void)(ps + 0).x;       // unsigned int: struct Pair defined in the question
    (void)(c + 0).x;        // unsigned int: 4, through a stand-in of table
    (void)(h + 0).x;        // cannot tell: no integer type of clang holds -1 and 2 to the 63
    (void)(mb + 0).x;       // cannot tell: Cove does not write the member access
    (void)(bad + 0).x;      // cannot tell: C takes no variable in a constant
    (void)ID(hb).v;         // cannot tell: the argument reaches enum Bad
    return 0;
}
```

`expected.txt`, where `N` stands for `'.x' needs a struct or union, but the operand has type` and `W` for `warning: Cove cannot tell the type of this operand, so '.x' is printed as written:` (write them out in full):

```text
main.cove:49:19: error: N 'int' (spec 4.1)
main.cove:50:19: error: N 'enum <anonymous>' (spec 4.1)
main.cove:52:22: error: N 'unsigned int' (spec 4.1)
main.cove:53:19: error: N 'unsigned int' (spec 4.1)
main.cove:55:14: error: argument 1 of 'take_int' has type 'enum Big', and its [[exact]] parameter of type 'int' takes no conversion (spec 7.13)
main.cove:56:20: error: N 'unsigned int' (spec 4.1)
main.cove:57:19: error: N 'unsigned int' (spec 4.1)
main.cove:58:20: error: N 'unsigned int' (spec 4.1)
main.cove:59:19: error: N 'unsigned int' (spec 4.1)
main.cove:60:19: W clang has no integer type that holds every value of 'enum Huge' (spec 2.4)
main.cove:61:20: W the value of 'MB' holds a member access, which Cove does not write in a question, so Cove cannot ask libclang the underlying type of 'enum Member' (spec 2.4)
main.cove:62:21: W libclang gives no underlying type of 'enum Bad': expression is not an integer constant expression (spec 2.4)
main.cove:63:18: warning: Cove cannot tell the type of this operand, so '.v' is printed as written: libclang gives no underlying type of 'enum Bad': expression is not an integer constant expression (spec 2.4)
```

Lines 51 and 54 give nothing. Line 49 is the plan's motivating example: `ID(s).v` is an `int`, not the false `has no member named 'v'`. Lines 50 and 51 are arguments of the enum's own type, typed exactly. Should Cove add a diagnostic of its own for `BAD = counted`, pin it and say so in the implementation notes.

### Existing tests

- `exact_parameters`: `enum Sized { WORD = sizeof(int) }` is now an `unsigned int` with `int` constants. Delete the line for `main.cove:188:14` (`take_int(WORD)` passes, by rule 3). The line for `main.cove:224:17` becomes `main.cove:224:17: error: argument 1 of 'take_int' has type 'unsigned int', and its [[exact]] parameter of type 'int' takes no conversion (spec 7.13)`.
- `unknown_reasons`: this test covers reasons, so it keeps an enum Cove cannot tell.[^keep-untold] Line 9 becomes `enum Sized { WORD = counted }`. In the lines for `main.cove:25:20` and `main.cove:91:30`, the reason becomes `libclang gives no underlying type of 'enum Sized': expression is not an integer constant expression`. The line for `86:26` stays.
- `default_arguments`: likewise, line 12 becomes `enum Size { SMALL = counter, LARGE }`. In the lines for `main.cove:40:25` and `main.cove:41:29`, the text in parentheses becomes `libclang gives no underlying type of 'enum Size': expression is not an integer constant expression`.
- No other test changes: `tests/project/test_index.sh` still shows `Cove does not evaluate the value of 'WORD'` for the values, and `test_enum_types.sh` keeps `clang has no integer type that holds every value of 'enum Wide'`, now from libclang's warning.

---

## Verification

Run builds and tests under the project's guarded-run rules, heavy ones under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`.

- `make` builds `build/debug_checked/cove`; `make lint` passes for the changed sources.
- Diagnostics: in each of `tests/diagnostics/enum_underlying_asked`, `exact_parameters`, `unknown_reasons` and `default_arguments`, `../../../build/debug_checked/cove emit main.cove -d <scratch dir> 2>&1 | grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' | diff - expected.txt` prints nothing (add the test's `flags` where it has one). In `enum_underlying_asked`, the same also holds with `--cflag --target=aarch64-linux-gnu` and with `--cflag --target=riscv64-linux-gnu` after `main.cove`; CI's Arm job runs it on AArch64 too.
- The motivating example: in a scratch copy of the test, `(void)ID(s.k).x` gives the error naming `'enum <anonymous>'`, not `'int'`.
- The gap is gone: `grep -n "enum without a tag whose underlying\|An enum with neither a tag" .agents/ssot/macro-calls.md` finds nothing.
- `make test` passes, and `git diff <base> -- tests/diagnostics tests/errors tests/project` shows only the changes of `## Expected Behaviour`; `<base>` is the commit this branch starts from, the tip of `self-referential-tagless-types`.
- Size: `git diff <base> -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` is at most 185, and `git diff <base> -- src | grep '^+' | grep -vc '^+++'` at most 300. `git diff --stat <base> -- tests` adds at most 110 lines.

---

## Documentation Impact

- [docs/spec/7-4-lowering.md:65](docs/spec/7-4-lowering.md#L65):
    - Replace "and a Cove enum's is asked of libclang, by its values and attributes after the module's C file, when the enum's type is first needed, so `NEXT` of `enum Next { NEXT = HUGE + 1 }` asks about `enum Big` first." with "and a Cove enum's is asked of libclang after the module's C file, when the enum's type is first needed, with the enum's definition: its attributes and its enumerators, each value as C writes it, a part whose value Cove knows as that value of its type, another Cove constant as its own value's C, a Cove type as C spells it, defined in the question, and a Cove variable or function as a value of its type, which C takes only where nothing is evaluated, as in `sizeof`. So `enum Sized { WORD = sizeof(int) }` is an `unsigned int`, and `NEXT` of `enum Next { NEXT = HUGE + 1 }` asks about `enum Big` first."
    - After "else `int`." add "Where a value is one Cove does not evaluate, libclang tells which, in the same question, so `WORD` is an `int`."
    - Replace "Cove cannot tell the type of a Cove enum with a value Cove does not evaluate (7.13), of one libclang rejects," with "Cove cannot tell the type of a Cove enum whose value holds a member access, a compound literal, `??`, `?.`, a call of a Cove function or a macro whose expansion names a local, which Cove does not write in a question, or names a type or a value whose type Cove cannot tell or a type parameter decides, of one libclang rejects, as `enum Bad { BAD = counted }` with a variable `counted`, of one whose values need its own type, which C rejects,".
    - Replace the closing example "`Cove does not evaluate the value of 'WORD', so it cannot ask libclang the underlying type of 'enum Sized'`" with "`libclang gives no underlying type of 'enum Bad': expression is not an integer constant expression`".
- [docs/spec/7-13-exact-parameters.md:23](docs/spec/7-13-exact-parameters.md#L23): replace "Cove cannot tell it while a value is one it does not evaluate;" with "where a value is one Cove does not evaluate, libclang tells it, asked with the enum's definition (7.4);".
- [docs/spec/2-modules.md:123](docs/spec/2-modules.md#L123): after "so `va_arg(ap, Pair).a` reads its member." add "A call one of whose arguments has a type that reaches, at any depth, an enum whose underlying type Cove cannot tell (7.4) has a type Cove cannot tell, for that enum's reason, as has an object-like macro typed with such a local."
- [docs/rationale/macro-calls.md:27](docs/rationale/macro-calls.md#L27): replace "or an enum whose underlying type it cannot ask" with "or an enum whose underlying type libclang does not give".
- [docs/rationale/exact-parameters.md:28](docs/rationale/exact-parameters.md#L28): replace "It asks libclang one question per Cove enum without a fixed type, when its type is first needed," with "It asks libclang one question per Cove enum without a fixed type, with the enum's definition as C writes it, when its type is first needed,".
- [docs/build/commands.md:115](docs/build/commands.md#L115): replace "by its values, when its type is first needed" with "by its definition, when its type is first needed".
- [ARCHITECTURE.md](ARCHITECTURE.md), stage 4 (line 8):
    - Replace "or else, once `enum_values` knows every value, to the answer of the `EnumTypeAnswers` function `generate_c` passes in for an `EnumQuestion` of its values and module; an enum with a value Cove gives none gets an unknown type with the reason of the first such value, and one with a value the answer does not hold (`holds_integer`), as clang truncates values beyond every integer type, `TypeTable::too_large_enum`'s." with "or else to the `EnumAnswer` of the `EnumTypeAnswers` function `generate_c` passes in for an `EnumQuestion` of its module and definition, and `TagInfo::enum_typed_constants` to whether that answer gives the constants the enum's type: `enum_value_text` writes each value as C, a part `constant_value` knows as that value cast to its type, an enumerator of the enum as `__cove_e<k>__` and another Cove constant as its own value's C cast to its type (`enum_name_text`, `constexpr_object`), a C name as written, a C call through `enum_call_text`, a type through `question_type_text` and `add_cove_tags`, any other Cove name as a stand-in `(*(__cove_value_<n> *)0)` of its type, and for a member access, a compound literal, `??`, `?.`, a call of a Cove function or a macro naming a local a reason instead; such a reason, a type Cove cannot tell, or a question's `MacroQuestion::untold` gives `underlying` that reason, after which `, so Cove cannot ask libclang …` follows, and `enum_underlying` gives `TypeTable::too_large_enum`'s type where clang warns that the values exceed every integer type."
    - After "`enum_constants_type`, once its enum is decided" add ", by `enum_typed_constants` where a value is unknown".
    - Replace "an enum with its underlying type and one enumerator, and none where Cove cannot tell that type (`add_cove_tags`, `MacroQuestion`)" with "an enum with its underlying type and one enumerator, and where Cove cannot tell that type none, recording the type in `MacroQuestion::untold`, which then gives the call that type, as it gives `expansion_type`'s use, and keeps `check_c_name` from asking (`add_cove_tags`, `MacroQuestion`)".
- [ARCHITECTURE.md](ARCHITECTURE.md), stage 6 (line 10): replace "parsed with `RETURNS_FLAGS` in place of `-w` (`ask`'s and `question_unit`'s `warnings`)" with "parsed with `WARNING_FLAGS` in place of `-w` (`ask`'s and `question_unit`'s `warnings`, which `CReader::ask` also passes for `enum_underlying`'s question, whose `-Wenum-too-large` warning `read_answer` takes as its problem)".
- [.agents/ssot/enum-types.md](.agents/ssot/enum-types.md):
    - Under Decisions, add: "Ask libclang for the type (user decision, 2026-12-17): a Cove enum whose values Cove does not evaluate, as `enum { LO, HI = SOME_HEADER_MACRO }`, gets its underlying type from libclang, asked with the enum's own definition, its enumerators and their values as C writes them, rather than a type Cove cannot tell. The means are plan choices (`plans/implemented/enum-underlying-from-libclang.md`)."
    - In Plan choices, the bullet "A Cove enum without a fixed type is asked of libclang …": replace "a typedef of the enum's values and attributes and a `_Generic` over pointers to the integer types from `bool` to `unsigned __int128`" with "with `-Wenum-too-large` read (`WARNING_FLAGS`), a typedef of the enum's definition, its attributes and each value as `Checker::enum_value_text` writes it, and a `_Generic` over pointers to the integer types from `bool` to `unsigned __int128`, whose answer is a pointer to the type where the constants have the enum's type (`TagInfo::enum_typed_constants`)".
    - Replace the bullet "A Cove enum with a value Cove does not evaluate, or one libclang rejects, …" with "A Cove enum whose value holds a form Cove does not write in a question (a member access, a compound literal, `??`, `?.`, a call of a Cove function, a macro whose expansion names a local), or names a type or value whose type Cove cannot tell or a type parameter decides, and one libclang rejects, has a type Cove cannot tell, with the reason; so has one libclang warns of for values no integer type holds (`-Wenum-too-large`), a header enum's warning read by the header parse and a Cove enum's by its question (c-compiler.md). Not chosen: writing the values with the backend's printer, whose C names Cove declarations a question does not hold, and checking the values before the enum is decided, which would check them twice."
    - In the Constants bullet, add at its end: "; where a value is one Cove does not evaluate, the question's answer tells it (`enum_constants_type`)."
- [.agents/ssot/macro-calls.md](.agents/ssot/macro-calls.md): delete the Known gaps line about an enum without a tag whose underlying type Cove cannot tell (as `self-referential-tagless-types` left it). Under Plan choices, add: "A question whose types reach, at any depth, a Cove enum whose underlying type Cove cannot tell is not answered: a macro call or an object-like macro typed with stand-ins has that enum's unknown type, with its reason, and the C-name check leaves the declaration to the C compiler (`MacroQuestion::untold`, set by `add_cove_tags`; `plans/implemented/enum-underlying-from-libclang.md`)."
- [.agents/ssot/README.md](.agents/ssot/README.md), the Enum types line: replace "a Cove enum's asked when first needed; constants' types by C23; cannot-tell where libclang cannot be asked." with "a Cove enum's asked when first needed, with its definition as C writes it; constants' types by C23, libclang's where a value is not evaluated; cannot-tell where libclang rejects the enum or Cove does not write a value."
- No `make api-docs`: nothing under `lib/` changes.

---

## Potential Challenges

- **The order of the two plans.** `self-referential-tagless-types` rewrites `add_cove_tags`; add the `untold` line to its version, after `fixed` in the block that first meets a tag.
- **Recursive decisions.** `enum_name_text` calls `enumerator_type`, which may decide another enum while this one's `MacroQuestion` is half written; each `decide_enum` has its own locals and restores `_module`, so this is safe.
- **Reparsing.** A warnings question and a plain one parse with different flags, so switching between them reparses the context. Enum questions all come first, before any check, so a run switches about once per context, and the cache keeps every answer.
- **A Known part of an enum being decided.** A constant of the asked enum may have a known value but an enum type whose underlying is still unknown; the `is_integer(integer_type_of(...))` test in `enum_value_text` sends it to its question name.
- **A new Cove diagnostic.** If `check_tag` reports something for `BAD = counted`, pin it in the tests; do not change the checker for it.

---

## Critical Files

- [src/sema/check_constant.cpp](src/sema/check_constant.cpp): `decide_enum`, `enum_values`, `enum_constants_type`, `enumerator_value`, `named_constant`, `constant_value`.
- [src/sema/check_macros.cpp](src/sema/check_macros.cpp): `add_cove_tags` and `question_argument`, the precedent for writing Cove types and values in a question.
- [src/backend/c_probe.cpp](src/backend/c_probe.cpp): `enum_underlying`.
- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `HeaderReader::ask`, `question_unit`, `read_answer`, `CReader::returns` (the precedent for a warnings question).
- [src/sema/check_internal.h](src/sema/check_internal.h): `MacroQuestion`, `Checker`.
- [docs/spec/7-4-lowering.md](docs/spec/7-4-lowering.md) line 65 and [docs/spec/7-13-exact-parameters.md](docs/spec/7-13-exact-parameters.md).
- [plans/self-referential-tagless-types.md](plans/self-referential-tagless-types.md): the prior plan's `add_cove_tags` and `c_tag_spelling`.

---

## Non-Goals

- **Values.** Cove still does not know the value of `sizeof(int)`, `TWICE(3)` or a 128-bit macro. The index shows them as unknown, and `[[exact]]` rule 2 does not judge such a constant by its value (spec 7.13).[^values]
- **Forms not written.** A member access, a compound literal, `??`, `?.`, a call of a Cove function and a macro naming a local stay a type Cove cannot tell, with that reason.[^member]
- **Header enums.** Their types are read with their declarations as today.
- **Types Cove does not model.** A value that casts to `_Float16` gives that type's reason; writing such a type by its C spelling is left out.

---

## Notes

[^which]: `decide_enum` asks only when `enum_values` knows every value; one with state Unevaluated, Undefined or Implementation stops it with `unknown_value`'s reason. The forms Cove does not evaluate are those of spec 7.13: `sizeof`, `alignof`, a call (a function-like macro's included), a variable, a `?:` inside arithmetic, a header macro libclang gives no value (one of a type wider than 8 bytes, as `probe_value` reads only `long long`), a macro defined only on the command line, a cast through a non-integer type, 128-bit values from 2 to the 127, `_BitInt` beyond 128 bits, and arithmetic on an enum Cove cannot tell. Nothing about them is missing from libclang; only the question's text was.

[^repro]: Checked with `build/debug_checked/cove` of `feature/clang-own-records`: `ID(s.k).x` reported `the operand has type 'int'`, as libclang recovers from `unknown type name '__cove_anonymous_<n>'` by typing the member `int`, and `ID(s).v` reported `'struct <anonymous>' has no member named 'v'`. With `HI = ((int)(2.5 * 2))`, which libclang evaluates, the enum is typed and both work, so the only cause is the enum's untold type.

[^checker-writes]: The backend's printer (`expr_text`) was considered, since `enum_underlying` already lives in the backend. It prints Cove names by their C names, `main__N`, `lib__X`, `struct main__S`, which a question does not declare: the question would need the part of each types header the values reach, in order. It also reads the checker's results (auto-deref, composed paths), which do not exist before the enums are decided. Checking the values first was rejected too: `check_tag` checks them again later, which would run every check of them twice. The checker writes the values from what it already has: `constant_value`, `lower_type`, `add_cove_tags` and the declared types of names.

[^known-cast]: C23 6.7.3.3 types a constant, while the list is read, as `int` when its value fits, else as its value's expression. Casting a known part to its own type keeps that type, where a bare literal could change it (`3000000000` is a `long`, `(unsigned int)3000000000` an `unsigned int`). An enum type is written as its underlying type, which is compatible with it, so arithmetic, `sizeof` and `_Generic` read the same.

[^values]: Spec 7.13 makes `= sizeof(int)` a constant Cove does not evaluate, "which a cast answers", and the index's value lines and the `[[exact]]` errors depend on that. The user's decision asks for the type; reading values from libclang would change spec 7.13 and is a decision of its own.

[^encoding]: Checked with clang 20 for `x86_64-linux-gnu`, `aarch64-linux-gnu` and `riscv64-linux-gnu`: `__typeof__` of the probe is `unsigned int` for `{ 0, ((unsigned __int128)3), next }`, `unsigned int *` for `{ sizeof(int), 3000000000 }`, and `int` for `{ TWICE(3) - 7 }`. A constant of an enum whose compatible type is `int` would select the `int:` association too, but such an enum's constants are `int` anyway: only a value outside `int` gives them the enum's type, and then the enum is not `int`.

[^warnings]: `-w`, which every question passes, also silences `-Werror=enum-too-large` and `#pragma clang diagnostic error "-Wenum-too-large"` (both checked with clang 20), so the question must replace `-w`, as the returns question already does. Reading the warning also catches values that exceed every type only once C computes them, such as `-1` beside `TWICE(0x4000000000000000ul)`; `decide_enum`'s own check of known values against the answer is then redundant and goes.

[^c-name]: `check_c_name` writes a standing declaration of the Cove name after the C file. A declaration reaching an enum Cove cannot tell gave libclang's `unknown type name` as a false clash error. A real clash still fails the C compiler, which reports it at the Cove line through `#line`.

[^member]: A member access needs to know whether `.` auto-derefs and whether a member is promoted from a composed field (`Expr::composed_path`). The checker records both only when it checks the expression, after the enums are decided. Writing `.` as written would give libclang's error for a pointer, a reason that is wrong for Cove code. Such values are rare in an enum, mostly `sizeof(s.field)`, so they get an honest reason; `sizeof(T)` and the member's type are the usual way around it.

[^silent]: `decide_enum` takes the enum from the open ones first, so a value that needs the enum's own type sees the silent unknown, as a cycle through `typeof` does (`check_constant.cpp`, the comment at the erase). C rejects both, and the C compiler reports it. Today such an enum gets `Cove does not evaluate the value of …`; it now gets the silent unknown, as the precedent gives a cycle C rejects.

[^keep-untold]: `unknown_reasons` checks that each kind of untold type passes its reason on, and `default_arguments` checks spec 7.15's sentence on the reason in parentheses. With `sizeof(int)`, both enums would now be typed and those checks would be lost. A variable as the value keeps an enum Cove cannot tell, now for libclang's reason. `exact_parameters` instead shows the new typing: its `WORD` becomes an `int` constant of an `unsigned int` enum.

---

## Implementation Notes

- **`[[exact]]` for a constant of the parameter's own type (deviation; user decision 2026-12-17: keep it).** The plan expects `take_int(T0)` and `take_int(WORD)` to pass "by rule 3" and `take_int(B0)` to fail by type, but `fits_as_constant` judges an enumerator whose value Cove does not evaluate by its value, a cannot-tell error, before rule 3 is reached (spec 7.13 named `= sizeof(int)` as such an error). Asked whether a constant whose value Cove does not evaluate should be judged by its type once its type is known, the implementation chose to let it pass when it has the parameter's own type (rule 3), which is exact whatever its value (4 lines in `src/sema/check_exact.cpp`, a sentence in spec 7.13 and the ssot's exact-parameters line), and to keep the cannot-tell error otherwise, because a type-only error, as the plan expected for `take_int(B0)`, would be wrong for an enum-typed constant whose value `int` holds (`enum Big { B0 = TWICE(1), B1 = 3000000000 }`), which rule 2 passes. So `take_int(B0)` in `enum_underlying_asked` pins the cannot-tell error, and its comment says so. User decision 2026-12-17: keep the `[[exact]]` own-type pass; the plan choice is now the user's (exact-parameters.md).
- **A blocked question writes nothing more.** `enum_value_text` returns `0` once `blocking` is set, as a blocked question is not asked. Besides saving work, this ends what would otherwise recurse without end: another enum's enumerator whose own value names itself, which libclang rejected, so its type is unknown and its value's C is never needed.
- **`-Wswitch-enum`.** The switch of `enum_value_text` lists `Member`, `CompoundLiteral`, `MacroTokens`, `Coalesce` and `Chain` as cases that break, in place of the sketch's `default`, which the build's `-Wswitch-enum` rejects.
- **Size (user decision 2026-12-17: the overrun is accepted).** `src/` adds 286 code lines (budget 185) and 429 in all (budget 300); `git diff --stat` of `tests` adds 121 (budget 110). The code follows the plan's sketches one to one; the overrun is the compressed switch written one label per line with the cases `-Wswitch-enum` requires (about 30 lines), the `[[exact]]` change (4), the early return (3) and the audit's fixes below (59); the tests' overrun is the audit's cases. The code was kept as sketched, because no shorter shape of the switch keeps one statement per line. After the 2026-12-17 fold (typed pointer `+` and `-`, the simplification pass and the last review's fixes below), `src/` adds 315 code lines and 473 in all, and `tests` 143; the code is larger by item, not by shape (the simplification pass's breakdown is below). User decision 2026-12-17: the overrun is accepted at these counts and those of the next fold, Cove's own operators below, after which `src/` adds 356 code lines and 529 in all, and `tests` 196.
- **Verification.** The diagnostics command prints nothing for `enum_underlying_asked` on the host and with `--target=aarch64-linux-gnu` and `--target=riscv64-linux-gnu`, and for `exact_parameters`, `unknown_reasons` and `default_arguments`; `test_enum_types.sh` and `test_index.sh` pass; a scratch program checked `sizeof(enum F)` in its own value (the silent unknown), a cycle of `constexpr` objects (libclang's reason), a chain through another enum's implicit enumerator, `sizeof("abc")`, `alignof`, `?:`, an empty macro argument, a typedef'd struct without a tag, `[[gnu::packed]]` (`unsigned char`), a cast through `double`, a C function's call in `sizeof`, and a Cove function's (the reason), each also from the cache.
- **Audit round 1, sub-slices.** A value holding `table[:2]` crashed the writer, which wrote an `Index` as `a[b]` with a null `rhs`, and `table[1:3]` was written as an element. Invariant: `enum_value_text` writes only the forms whose C means what Cove means; a sub-slice (`Expr::op` `:`) lowers to a call of std's slice functions (spec 7.14), so it joins the forms not written, with the reason "a sub-slice". Only the switch and the reason ladder read it.
- **Audit round 1, enumerators C has not declared.** `enum F { F0 = F1, F1 = … }` gave libclang's `use of undeclared identifier '__cove_e1__'`, a question's own name, and `enum B : int { B0 = B0 + 1 }` with `enum A { A0 = B0 }` recursed without end, as a fixed-type enum is never asked. Invariant: a question names only enumerators C has declared there (C23 6.2.1): of the enum asked, those before the one being written, else a reason naming both; of another enum, one whose value is not already being written, kept in `_enumerators_in_progress` as `_constants_in_progress` keeps `constexpr` objects, inserted and erased around the one value, so it is empty between questions; a cycle gives the silent unknown, as the precedent gives a cycle C rejects. Only `enum_name_text` reads either. The test now pins the forward reference, the cycle against crashing (its enum is not used, so not its silence), a sub-slice, own names with the `+ n` after an implicit enumerator, a cast, `?:` and `alignof`, and `expansion_type`'s `untold` path.
- **Undefined and implementation-defined values.** An enum whose value C leaves undefined or to the implementation, as `enum U { U0 = 2147483647 + 1 }`, had a type Cove could not tell, and now has the type clang gives it, folding the value as the build does; the index still shows the value's reason (spec 7.13). Not changed: the build's clang is the source of the type (enum-types.md). User decision 2026-12-17: OK as is.
- **Audit round 2, an index of a slice.** `sizeof(sl[0])` of a `Slice<long> sl` was written as C `[]` on the slice's struct stand-in, so libclang's "subscripted value is not an array, pointer, or vector" reached the user as the cause for a valid program. Invariant (the one round 1 stated): an `Index` is written as C `[]` only where C subscripts what Cove does; `s[i]` of a slice is `*s.at(i)` (spec 7.14), so it is written as a stand-in lvalue of the slice's element, which keeps `sizeof` answerable. The values are not checked yet, so `indexed_type` types the operand from declarations, as the stand-ins do (`declared_type`, the ladder `enum_name_text` used, now shared with `enum_stand_in`): a Cove name, through parentheses, `?:` and `[]`; any other operand is C's or a form not written, so never a slice. Only the `Index` case reads it. Not chosen: `Checker::name_type`, the checker's own, which warns and reports as it types, so the later check of the value would report twice.
- **Audit round 3, operands typed by every written form.** Round 2's claim that any operand `indexed_type` does not follow "is C's or a form not written" was false: `(*ps)[0]` and `(0, sl)[0]` reach a slice through `*` and `,`, which are written, so libclang's "subscripted value is not an array" came back; and the slice's stand-in skipped writing its operands, so `sizeof(sl[FI1])` lost round 1's forward-reference reason. Invariant: `indexed_type` answers for every operand, a type from declarations through parentheses, `?:`, `=`, `,`, `[]` and `*`, null for what C types (a C name, a string literal, a call of C, `calls_c`, now shared with the switch), and nullopt for any other form, which blocks the question with the reason "an index of what Cove types only when it checks the value", so no form it does not follow reaches libclang; and an `Index` writes both operands before choosing, so their checks always run. Only the `Index` case reads it. Not chosen then: typing `+` and `-` on pointers, which `(p + 1)[0]` needs; the user decided otherwise (below).
- **Audit cap (user decision 2026-12-17: one more review round).** The audit's third round, its last, found the two items above, both in round 2's fix; per the audit's rule that a fix which breeds findings means its shape is wrong, the fix took the reviewer's sturdier shape, a typer that answers for every form, rather than adding forms one by one. It was made after the last round, so no reviewer has read it: should it get another review round? The fix was made rather than leaving two known BLOCKING items open, with the failing cases written first, `enum_underlying_asked` and the plan's other tests passing, and the full `make test` run; the user asked for one more review round, whose result is below.
- **Typed pointer `+` and `-` (user decision 2026-12-17).** An index such as `sizeof((p + 1)[0])` is answered again rather than blocked. `indexed_type` reads `a[b]` as `*(a + b)` and `*p` as `p[0]`: of `+`, `-` and `[]` it takes the operand that points, either way round (`p + n`, `n + p`, `p - n`, `p[n]`, `n[p]`), decayed for `+` and `-` (C23 6.5.7); `p - q` is a number; a slice's `[]` gives its element. For `n[p]` to be typed, so must `n`: a "number" (a literal, `sizeof`, `alignof`, an operator other than `+`, `-`, `*` and `&`) gives null, reaching no slice. This also closed a hole of round 3's typer: `ONE[pw][0]`, a C `ONE` and a `Slice<long> *pw`, was written as C `[]` on the slice, giving libclang's error as the cause. Test first: `Sums`, `Arrays` and `Swapped` gave the blocked reason or libclang's error before the change.
- **Simplification pass (user decision 2026-12-17).** The role test that `enum_value_text` copied from `question_argument` is one predicate, `kept_as_written`; the too-large warning is matched once, by its text `ENUM_TOO_LARGE`, in `read_answer` and `enum_underlying`, where `read_answer` matched it by option name and `enum_underlying` by text; the `Index` case reads its slice element in one test. Measured by the plan's formula, `src/` went from 302 code lines and 449 in all (after the `+`/`-` item) to 304 and 454: the shared predicate's definition and the shared constant's header line count as added, while the lines they replace count as removed, so the tree's own count is about even (one line more). The pass gives one predicate and one match where there were two, not fewer lines; no shorter shape of the rest was found that keeps one statement per line.
- **Last review round (2026-12-17).** The reviewer read round 3's typer first and found no crash, no recursion and the forward-reference reason kept. BLOCKING, fixed: a Cove struct reached through a pointer was only declared in the question, so `sizeof(*pp)`, `sizeof(pp[0])` and, newly answered, `sizeof((pp + 1)[0])` gave libclang's "incomplete type" as the cause; `question_type_text` now defines the tags reached through pointer and array levels too, as spec 7.4's "defined in the question" says (a pointee holding an enum Cove cannot tell then blocks with that reason, rare and exact). Advisories fixed: a `?:` is typed by both branches, so `(1 ? 0 : pw)[0][0]` is answered, not written on the slice; a function-like macro's call is no longer taken as C's, so `ID(wide)[0]` gives the reason rather than libclang's error. The test's index cases moved into a function, where an enum may name variables, as the reviewer noted the file-scope ones are rejected by a full check; `FwdIdx` stays at file scope through `*(Slice<long> *)nullptr`. Left (advisory): the file-scope cases `Count`, `Member`, `Bad` and `Sliced` still name variables; the header parse still matches `-Wenum-too-large` by option name, its own older mechanism.
- **Cove's own operators get Cove's reason (user decision 2026-12-17).** The last review's advisory: an operator trait's operator, as `sizeof(g + g)` where `g`'s struct has `impl ops::Add`, and a slice conversion of `?:` or `=`, as `sizeof(1 ? longs : wide)` or `sizeof(wide = longs)`, were written as C, so the enum's reason was libclang's `invalid operands to binary expression` or `incompatible operand types`. Invariant: the question writes an operator only where C has it for its operands' types; `cove_operator` gives the reason for the others, as the checker tells them: an operator of the operator-trait table (`find_operator`) on two of one struct type, as `binary_type` compares them (spec 8.8), `==` and `!=` with a vector operand, which give one `bool` where C gives a lane mask (7.11), and a `?:` with a slice or `Str` branch beside an operand of another type, or an `=` to one from another, which the checker converts (7.14, 7.7). An operand has the type `indexed_type` gives from declarations before the value is checked, and a C name or a C function's call its C type, so a C struct with a Cove impl counts (`corigin + make_cpoint()`). `Str` is included, as `sizeof(text = "abc")` is the same conversion of a string literal and gave libclang's `assigning to ... from incompatible type 'char[4]'`. The reasons are `an operator trait's '+'`, `'==' on vectors`, `a '?:' that converts to a slice or 'Str'` and `an assignment that converts to a slice or 'Str'`. C's operators on numbers, arrays and pointers, `=` on a struct, a vector's `<`, and `?:` and `=` of one slice or `Str` type, which convert nothing, are written as before. Left, recorded as a known gap in the ssot: an operand of a form Cove types only when it checks the value, in practice a function-like macro's result, blocks none of these, so `ID(g) + ID(g)` is still written as C and gets libclang's reason. Test first: `enum_underlying_asked`'s `converted` gave libclang's errors for `Added`, `CAdded`, `Branch`, `Stored` and `Text`, typed `Lanes` as C's lane mask, a wrong size that nothing reported, and blocked `Same` in an earlier shape of the fix; `Plain` and `Same` stay answered; the host and both targets print the same. Spec 7.4, ARCHITECTURE.md item 4 and `.agents/ssot/enum-types.md` list the new cases. The fold's one audit round found the C struct, the vector `==` and the same-type slices (BLOCKING, fixed as above, test first); left as advisories: a `?:` or `=` whose other operand is a number gets the conversion reason, where the check then reports the error, and the macro gap above. `src/` grows by 41 code lines and 56 in all, the tests by 53.
