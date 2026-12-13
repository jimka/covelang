---
depends-on: [default-arguments]
---

# Named Arguments — Implementation Plan

## Overview

A call may name its arguments, `indent(2, .tabs = true)`, and so leave out the defaulted parameters before a named one. The parser keeps each name beside its value; the type checker places every written argument on a parameter, by position and then by name, in the `place_arguments` of plan [default-arguments](default-arguments.md), which this plan extends by one step, and which fills `Expr::filled` with the defaults of the parameters left out. The C printer then writes the C call that positional C would have, as it does for defaults, with no change of its own.

```cove
int indent(int depth, int width = 8, bool tabs = false) {
    return tabs ? depth : depth * width;
}

int a = indent(2, .tabs = true);     // C: named__indent(2, 8, true)
int b = indent(.depth = 3);          // C: named__indent(3, 8, false)
```

The work is in the parser ([src/parse/parse_expr.cpp:323](../src/parse/parse_expr.cpp#L323)), the type checker's `check_call_arguments` ([src/sema/check_expr.cpp:377](../src/sema/check_expr.cpp#L377)) and `declaration_of` ([src/sema/check.cpp:508](../src/sema/check.cpp#L508)), the backend's `called_functions` ([src/backend/instances.cpp:196](../src/backend/instances.cpp#L196)), the index ([src/sema/index.cpp:377](../src/sema/index.cpp#L377), [:1046](../src/sema/index.cpp#L1046), [:1168](../src/sema/index.cpp#L1168)) and VS Code's completion ([editors/vscode/completion.js:459](../editors/vscode/completion.js#L459)) and Change Signature ([editors/vscode/signature.js:515](../editors/vscode/signature.js#L515)). After `.` at the start of an argument, completion offers the parameters a named argument may still name there. `std::sort`'s `sort_stable_with`, whose allocator comes before its comparator, defaults it, now that a call can leave it out by naming the comparator. The spec gets section 7.16.

**Budget (hard): at most 155 added lines of code in `src/` and at most 247 added lines in all**, by the formulas in `## Verification`, raised by the user from 150 and 235 on 2026-12-14 for the fixes the Implementation Notes list last; about 137 code lines are planned, 62 of them in `check_expr.cpp`.[^budget] **`editors/` gains at most 47 lines, at most 30 of them in `signature.js`** (35 and 16 before the same raise). If the implementation passes a limit, stop and report instead of trimming by special cases.

---

## Decisions Made by the User

Made on 2026-12-13 on [research/default-and-named-arguments.md](../research/default-and-named-arguments.md), decision 5 on this plan's first draft; not open.

1. Named arguments are spelled `.name = value`, kept knowing that C3 moved from it to `name: value`. Not `name = value`, which is C's assignment.
2. Named arguments come in the order the parameters are declared; positional arguments first, then named ones; each parameter is given at most once.
3. A named argument to a trait's function uses the trait's parameter names, also where the call resolves to an impl's function on a concrete type.
4. This is the second of two plans; defaults (plan default-arguments) come first.
5. Completion offers parameter names after `.` at the start of a call argument: the callee's parameters not yet given, in the order they are declared (decided after this plan's first draft, which left it as a known gap).

---

## Architecture Decisions

### A call keeps its names beside its values: `ArgName`

The parser stores a named argument's value in `Expr::args`, as any argument, and its name in a new `Expr::arg_names`, one `ArgName` per named argument, which are the last `arg_names.size()` entries of `args`. An `ArgName` also keeps the place of its `.`, for completion, and whether it is finished (`### Completion`). The type checker sets `ArgName::param` to the parameter the name names. The precedent is a designator ([src/parse/ast.h:582](../src/parse/ast.h#L582)): the parser writes `Designator::field`, the checker `named_field`, and the index records the name as a use of what it names.[^beside]

### Positional arguments first: a parse error otherwise

In a call's argument loop, `.` at an argument's start begins a named argument: `.`, a name, `=`, then the value. Once a call has a named argument, an argument that does not start with `.`, `...e` included, is a parse error: `a positional argument cannot follow a named one; name it, or move it before them (spec 7.16)`. A `.` never starts an argument today (`.5` is one number token), so no valid program changes. `self` is a keyword, so `.self = p` is the parser's `expected a parameter's name, found 'self'`.

A function-like macro's arguments are parsed as today, in `parse_macro_arguments`, so `.x = 1` there means what C's preprocessor makes of it.[^macros]

### Which calls: those with a declaration

A call may name arguments exactly when `check_call_arguments` receives the callee's declaration. That is a call by name of a Cove function, method, static function or trait function, the calls that get defaults. Any other call with a named argument is one error at its first name: `'fp' takes no named arguments: only a call by name of a function Cove declares at file scope, in an impl or in a trait has the parameter names they need (spec 7.16)`. This covers C functions, function pointers, fields that hold one, block-scope declarations and callees of unknown type.[^which-calls] The check comes first in `check_call_arguments`, before its early return for a callee that is no function, so a name is never dropped silently.

### A trait impl's function is called by its trait's declaration

`declaration_of` returns, for a function of a trait impl, the trait's declaration of that function (`find_trait_function`), and the function's own declaration otherwise. Every call of an impl's function, `b.scaled(…)` and `Scale::scaled(&b, …)`, then takes its names from the trait (decision 3), as a call through a bound already does (`found.declared`, [check_impl.cpp:565](../src/sema/check_impl.cpp#L565)).[^trait-declaration] `[[exact]]` and defaults read the same declaration, which changes nothing for them: an impl marks the same parameters as its trait ([check_impl.cpp:301](../src/sema/check_impl.cpp#L301)), and neither has defaults.

### Placing the arguments: default-arguments' `place_arguments`, with names

`check_call_arguments` places every written argument on a parameter before it converts any, in `place_arguments`, which plan default-arguments adds and runs for every call with a declaration that passed the count check and does not forward a `va_list`. This plan adds step 2:

1. The positional arguments, now the first `args.size() - arg_names.size()`, take the parameters after `self` in order.
2. `name_arguments` gives each named argument the parameter of its name, searched after `self`, and marks it passed. A name no parameter has, a parameter already given, and a parameter before the one the previous argument took are errors (table below).
3. A parameter left with no argument and no default is default-arguments' error, at the callee: `this call of 'pad' leaves out 'width', which has no default (spec 7.15)`.
4. When some parameter is left out, `Expr::filled` is set as default-arguments sets it, else cleared.

Steps 3 and 4, `least` and the count error stay as default-arguments writes them. A miscounted call with names is not converted, since its arguments' parameters are not known; default-arguments converts a miscounted call by position, which stays so for a call without names.[^one-rule]

The conversion loop then finds each written argument's parameter through `Expr::argument_position(i)`: the position of the `i`th null of `filled`, or `i` when `filled` is empty. The backend's `called_functions` ([instances.cpp:196](../src/backend/instances.cpp#L196)), which gives a generic's `inline` parameters the functions their arguments name, uses the same function, so `sort_stable_with<int>(a, n, .compare = less)` gives `compare` its copy.[^positional-readers]

| Call, with `int indent(int depth, int width = 8, bool tabs = false)` | Result |
| --- | --- |
| `indent(2, .tabs = true)` | `filled` = null, `width`, null; C `…indent(2, 8, true)` |
| `indent(2, .width = 3, .tabs = false)` | nothing left out, `filled` empty; C `…indent(2, 3, false)` |
| `indent(2, .depht = 1)` | `'indent' has no parameter 'depht' (spec 7.16)`, with the note `'indent' is declared here` |
| `indent(2, .depth = 3)` | `'indent' is given 'depth' twice (spec 7.16)` |
| `indent(2, .tabs = true, .width = 3)` | at `width`: `'width' comes before 'tabs' among the parameters of 'indent', so its argument goes first (spec 7.16)` |
| `gap(.b = 2)`, with `int gap(int a = 10, int b)` | `filled` = `a`, null; C `…gap(10, 2)`; 12 |
| `pad(.fill = 1)`, with `int pad(int left = 0, int width, int fill = 32)` | at `pad`: `this call of 'pad' leaves out 'width', which has no default (spec 7.15)` |

A defaulted parameter before one without a default, which default-arguments allows and a call by position must pass, is left out by naming a later one: `gap(.b = 2)`, and `sort_stable_with<Person>(people, n, .compare = by_name)`.

### Completion: the parameters a named argument may still name

Completion after `.` at an argument's start (decision 5) needs three facts the editor cannot read from the text: that the call goes on past a `.` with no name yet, which parameters the arguments before and after it take, and the callee's parameters, which may be a trait's (decision 3). Each comes from the stage that knows it, as the receiver after `x.` comes from the check's `dot` line.[^completion]

- **Parser.** A named argument not finished is one where `)`, `,` or a later line follows its `.` or its name: `frame(1, .)` or `frame(1, .wi)` as it is typed. `parse_argument_name` reports it with `report_missing`, `expected a parameter's name, found ')'` or `expected '=' after the parameter's name, found ')'`, and parsing goes on, as for a member name missing after `.` ([parse_expr.cpp:351](../src/parse/parse_expr.cpp#L351)). It keeps an `ArgName` with `finished` false, its name empty at the `.` when none is typed, and an empty `MacroTokens` value, which the checker types as unknown with no finding, as it does an empty macro argument. Any other token where the name or `=` belongs stays the error it is, so `.self = &b` is still `expected a parameter's name, found 'self'`.
- **Checker.** A call with an unfinished name skips the count check, since the parser reported it. `name_arguments` sets the unfinished name's `offered` to the parameters a name may take there: from the one after the previous argument's parameter, positional or named, to the one before the next named argument's, else to the end. As names come in declared order, each once, those are exactly the parameters not yet given that keep the order. It then returns false, so the call is neither placed nor converted, and no left-out error is reported for a call being typed.
- **Index.** An `argument` line per offered parameter, in their order, written with each file's `dot` lines: `argument`, the file, the line and column of the `.`, the parameter's name and its type as `uses` describes it. A parameter without a name is left out.
- **VS Code.** `membersAt`, which `complete()` calls after `.`, `->` and `?.`, first looks for `argument` lines at the operator's place, as it looks for a `dot` line there; it offers their parameters, kind `parameter`, with the type as detail, ranked in their order. A callee with no declaration has no lines and gets nothing, as it takes no names.

| Typed, the cursor at `\|`, with `int frame(int left, int width = 8, int fill = 32, bool tabs = false)` | Offered |
| --- | --- |
| `frame(1, .\|);` or `frame(1, .wi\|);` | `width`, `fill`, `tabs` |
| `frame(1, .width = 2, .\|);` | `fill`, `tabs` |
| `frame(1, .\|, .tabs = true);` | `width`, `fill` |
| `frame(.\|);` | `left`, `width`, `fill`, `tabs` |
| `fp(.\|);`, `fp` a function pointer | nothing; the error `'fp' takes no named arguments: …` |

### The index: a named argument is a use of its parameter, which it writes

`uses` records each `ArgName` as a `use` of kind `parameter` whose target is `ArgName::param`'s name, with the parameter's type as its detail; `accesses` marks it `write`, as it marks a field designator. Rename (F2) of a parameter then edits the named arguments that name it, and Find All References, hover and Go to Definition work on them, with no change to the extension.[^index] Renaming a trait function's parameter edits the named arguments of calls of its impls, which name the trait's (decision 3); renaming an impl's parameter does not touch them.

### Change Signature: an argument after a named one is named too

`callItems` ([signature.js:515](../editors/vscode/signature.js#L515)) writes each new argument list in the new parameter order, as now, and writes `.name = ` before every argument after the first named one that is not named already, `name` being its parameter's name in the box. A function without defaults has every parameter given in every call, so the result keeps positional arguments first, names in declared order and each parameter once. Reordering `mix(int a, int b, int c)` to `int c, int a, int b` turns `mix(1, .b = 2, .c = 3)` into `mix(.c = 3, .a = 1, .b = 2)`, and a new parameter's value after a named argument is named.

A function with defaults stays refused, as default-arguments decided.[^change-signature]

### std: `sort_stable_with` defaults its allocator

`sort::sort_stable_with<T>` and the `Slice<T>` method `sort_stable_with` give `alloc` the default `nullptr` and keep the comparator last, so `sort_stable_with<Person>(people, n, .compare = by_name)` and `s.sort_stable_with(.compare = by_name)` sort on the heap. Their `alloc` items say so. Default-arguments left them without one, as a call by position still passes the allocator before the comparator.[^sort-order]

### Section 7.16

The rules go in a new spec page, `docs/spec/7-16-named-arguments.md`, after 7.15, which default-arguments adds; 3.4's argument-count sentence and 7.15 link to it.

---

## Public API

The language: an argument of a call may be `.identifier = assignment-expression`; once one is, every later one is.

```text
argument-expression-list: positional-arguments (',' named-arguments)? | named-arguments
named-argument: '.' identifier '=' assignment-expression
```

std:

```cove
// lib/std/sort.cove:1121
Error sort_stable_with<T>(T *data, size_t n, const Allocator *alloc = nullptr, inline int (*compare)(const T *, const T *));
// lib/std/sort.cove:1227, impl<T> Slice<T>
inline Error sort_stable_with(const Allocator *alloc = nullptr, inline int (*compare)(const T *, const T *)) const;
```

Compiler types and functions:

```cpp
// src/parse/ast.h, before struct Expr
/** A named argument's name, `.name = value` in a call (spec 7.16). */
struct ArgName {
    Loc dot;                         // Parser: the `.`, where completion offers the names
    Ident name;                      // Parser: the name after `.`, empty at the `.` while none is typed
    bool finished = false;           // Parser: `=` follows the name; else the value is an empty MacroTokens
    const Param *param = nullptr;    // Type checking: the parameter it names, the trait's for a trait impl's function
    std::span<const Param> offered;  // Type checking: for one not finished, the parameters a name may take there
};

// src/parse/ast.h, struct Expr, after `commas`
std::vector<ArgName> arg_names;    // Parser: the names of a call's last arg_names.size() arguments (spec 7.16)
size_t argument_position(size_t written) const;  // the C call's position, after the receiver, of written argument
                                                 // `written`: the written-th null of `filled`, else `written`

// src/parse/parser_internal.h, class Parser, after parse_call_argument (line 290)
bool parse_argument_name(Expr *call);

// src/sema/check_internal.h, class Checker, after place_arguments, which default-arguments adds
bool name_arguments(Expr *call, size_t skipped, const Decl &declaration, std::vector<bool> &passed);

// src/backend/instances.h:115, was (const Symbol *callee, const std::vector<Expr *> &args, size_t skipped)
std::vector<std::string> called_functions(const Symbol *callee, const Expr &call, size_t skipped);
```

---

## Internal Structure

The parser's argument loop ([parse_expr.cpp:323](../src/parse/parse_expr.cpp#L323)):

```cpp
// Positional arguments come first; `.name = value` names its parameter (spec 7.16).
if (!call->arg_names.empty() && !at(".")) {
    fail_here("a positional argument cannot follow a named one; name it, or move it before them (spec 7.16)");
}

call->forwards_va = accept("...");   // as now

if (call->forwards_va || !at(".") || parse_argument_name(call)) {
    call->args.push_back(call->forwards_va ? parse_assignment() : parse_call_argument());   // as now
}
```

`parse_argument_name`, after `parse_call_argument` ([parse_expr.cpp:408](../src/parse/parse_expr.cpp#L408)):

```cpp
bool Parser::parse_argument_name(Expr *call) {
    Loc dot = advance().loc;
    auto unfinished = [this] { return at(")") || at(",") || peek().loc.line > previous_loc().line; };
    Ident name = unfinished() ? Ident{"", dot} : expect_identifier("a parameter's name");
    call->arg_names.push_back(ArgName{dot, name, !unfinished()});

    if (call->arg_names.back().finished) {
        expect("=", "after the parameter's name");

        return true;
    }

    // Not finished, as while it is typed: reported, and kept with an empty value for completion (spec 7.16).
    report_missing(name.name.empty() ? "a parameter's name" : "'=' after the parameter's name");
    call->args.push_back(_ast.make<Expr>(ExprKind::MacroTokens, peek().loc));

    return false;
}
```

Its doc comment: it reads a named argument's `.name =` and returns true when a value follows; one not finished, no name or no `=` before `)`, `,` or a later line, is reported and kept, with an empty `MacroTokens` value, and it returns false. `end_line_at_missing` is not called: a call's `(` is open, so it would do nothing.

`Expr::argument_position` in [src/parse/ast.cpp](../src/parse/ast.cpp), after `Decl::has_va_param`:

```cpp
size_t Expr::argument_position(size_t written) const {
    for (size_t i = 0, seen = 0; i < filled.size(); i++) {
        if (filled[i] == nullptr && seen++ == written) {
            return i;
        }
    }

    return written;
}
```

`declaration_of` ([check.cpp:508](../src/sema/check.cpp#L508)):

```cpp
const Decl *declaration_of(const Symbol *function) {
    const Symbol *trait = function != nullptr && function->impl != nullptr ? function->impl->trait : nullptr;

    if (trait != nullptr) {
        return find_trait_function(*trait->trait_def, function->name);   // decision 3
    }

    return function != nullptr ? function->decl : nullptr;
}
```

`check_call_arguments`, as default-arguments leaves it, changes in four places:

```cpp
// 1. First, before `pointer` is tested:
// A named argument needs the parameter names of a Cove function's declaration (spec 7.16).
if (!call->arg_names.empty() && declaration == nullptr) {
    error(call->arg_names[0].name.loc, callee_name(callee_ident(call)) + " takes no named arguments: only a call by "
          "name of a function Cove declares at file scope, in an impl or in a trait has the parameter names they need "
          "(spec 7.16)");

    return;
}

// 2. `miscounted` skips a call with a name not finished:
// The parser reported a named argument not finished, and its call is not counted (spec 7.16).
bool unfinished = std::ranges::any_of(call->arg_names, [](const ArgName &named) { return !named.finished; });
bool miscounted = !unfinished && (variadic || !call->forwards_va) && (given < least || (given > needed && !at_least));

// 3. `placed` converts a miscounted call only without names:
// Each written argument's parameter, by position or by name, and the defaults of those left out (spec 7.15, 7.16).
bool placed = miscounted ? call->arg_names.empty()
                         : declaration == nullptr || call->forwards_va || place_arguments(call, skipped, *declaration);

// 4. The conversion loop runs over every written argument, at its parameter:
for (size_t i = 0; i < args.size(); i++) {
    size_t at = skipped + call->argument_position(i);

    if (at >= params.size()) {
        break;   // the arguments of `...`; positions only grow
    }
    // the body as now, with `at` for every `i + skipped`
}
```

`place_arguments`, as default-arguments writes it, changes in two places:

```cpp
// 1. The positional arguments are those before the names:
size_t positional = std::min(skipped + call->args.size() - call->arg_names.size(), params.size());

// 2. After `std::fill`, before `std::vector<const Param *> filled;`:
if (!name_arguments(call, skipped, declaration, passed)) {
    return false;
}
```

`name_arguments`, in check_expr.cpp after `place_arguments`:

```cpp
bool Checker::name_arguments(Expr *call, size_t skipped, const Decl &declaration, std::vector<bool> &passed) {
    const std::vector<Param> &params = declaration.type->params;
    std::string callee = callee_name(callee_ident(call));
    size_t next = skipped + call->args.size() - call->arg_names.size();   // the first parameter a name may take
    ArgName *typed = nullptr;   // a name not finished, offered the parameters up to the next name's (spec 7.16)

    for (ArgName &named : call->arg_names) {
        if (!named.finished) {
            named.offered = std::span(params).subspan(std::min(next, params.size()));
            typed = &named;

            continue;
        }

        auto found = std::ranges::find(params.begin() + static_cast<std::ptrdiff_t>(skipped), params.end(),
                                       named.name.name, [](const Param &param) { return param.name.name; });
        auto at = static_cast<size_t>(found - params.begin());
        // found == end: error(named.name.loc, callee + " has no parameter '" + name + "' (spec 7.16)");
        //               note(declaration.name.loc, callee + " is declared here"); return false

        if (typed != nullptr) {
            typed->offered = typed->offered.first(std::max(at, next) - next);
            typed = nullptr;
        }

        // passed[at]:   error(named.name.loc, callee + " is given '" + name + "' twice (spec 7.16)"); return false
        // at < next:    error(named.name.loc, "'" + name + "' comes before '" + params[next - 1].name.name +
        //                     "' among the parameters of " + callee + ", so its argument goes first (spec 7.16)"); return false
        named.param = &*found;
        passed[at] = true;
        next = at + 1;
    }

    // A call being typed is placed once its names are finished (spec 7.16).
    return std::ranges::all_of(call->arg_names, &ArgName::finished);
}
```

`at < next` with `passed[at]` false means `at` lies between the positional arguments and the previous named one, so `params[next - 1]` is that named one's parameter and has a name. `name_arguments` searches from `skipped`, so it never finds `self`. A name not finished leaves `next` as it was, so the next name's `at - next` is the length of what it is offered, none when that name's parameter comes before it. A next name no parameter has bounds nothing, and the unfinished one is offered the parameters to the end; the error at that name stands.

`called_functions` ([instances.cpp:196](../src/backend/instances.cpp#L196)):

```cpp
for (size_t i = 0; i < call.args.size(); i++) {
    size_t at = skipped + call.argument_position(i);

    if (at < params.size() && params[at].is_inline) {
        functions[at] = function_named(call.args[i]);
    }
}
```

and `call_text` ([c_printer.cpp:488](../src/backend/c_printer.cpp#L488)) passes `*expr` for `expr->args`.

The index, in `accesses` after the designator loop ([index.cpp:1068](../src/sema/index.cpp#L1068)):

```cpp
// A named argument gives its parameter a value, as a designator gives a field one (spec 7.16).
for (const Expr &e : exprs) {
    std::ranges::for_each(e.arg_names, [this](const ArgName &named) { _access.try_emplace(named.name.loc.offset, "write"); });
}
```

and in `uses`, in the last loop over expressions ([index.cpp:1197](../src/sema/index.cpp#L1197)), after the `Name` and `Member` branches; a name that names no parameter, wrong or not finished, gets no record:

```cpp
for (const ArgName &named : expr.arg_names) {
    if (named.param != nullptr) {
        record("use", named.name, "parameter", target_of(named.param->name.loc), described(named.param->sem));
    }
}
```

and a function `arguments()` after `dots()` ([index.cpp:377](../src/sema/index.cpp#L377)), called after it (line 184), with a doc comment: the parameters a named argument not finished may name, at its `.`, in their order, for completion (spec 7.16).

```cpp
void arguments() {
    for (const Expr &expr : _module->ast.all<Expr>()) {
        for (const ArgName &named : expr.arg_names) {
            for (const Param &param : named.offered) {
                if (!param.name.name.empty() && named.dot.file == _module->file.get()) {
                    _out << "argument\t" << _module->file->path << '\t' << named.dot.line << '\t' << named.dot.col
                         << '\t' << param.name.name << '\t' << described(param.sem) << '\n';
                }
            }
        }
    }
}
```

`parseIndex` ([editors/vscode/index.js:532](../editors/vscode/index.js#L532)) reads the lines into a new Map `named`, from a file to `{ line, character, name, type }` in the lines' order, returned as `named` and described in its doc comment beside `dots`:

```js
argument: f => {
    const { file, ...at } = placeAt(f, 1);
    add(named, file, { ...at, name: f[4], type: f[5] });
},
```

`membersAt` ([completion.js:459](../editors/vscode/completion.js#L459)), after `const dot = …`:

```js
// After `.` at an argument's start, the parameters a named argument may name there, in their order (spec 7.16).
const named = op ? (found.index.named.get(file) ?? []).filter(a => a.line === at.line && a.character === at.character) : [];

if (named.length) {
    return new Map(named.map((a, rank) => [a.name, { name: a.name, kind: 'parameter', type: a.type, rank, local: true }]));
}
```

`local` makes `item` show the type as the detail, as it does for a local in scope, and `rank` keeps the declared order. Wrap the two long lines under 120 columns as the file does.

`callItems` ([signature.js:515](../editors/vscode/signature.js#L515)), with `const NAMED = new RegExp(`^\\.\\s*${WORD}\\s*=`, 'u');` beside `NAMES`:

```js
// Once one argument is named, every later one is, so that positional arguments stay first (spec 7.16).
return now => {
    let named = false;
    const items = change.map(e => {
        const text = 'old' in e ? now[self + e.old] : e.value;
        named ||= NAMED.test(text);

        return named && !NAMED.test(text) ? `.${paramName(e.text, plan.keywords).name} = ${text}` : text;
    });

    return [...now.slice(0, self), ...items, ...now.slice(self + plan.fixed)];
};
```

---

## Ordered Implementation Steps

Plan default-arguments must be implemented and merged first; every step below edits its code, as it stands on main then.

1. **AST.** In [src/parse/ast.h](../src/parse/ast.h), add `struct ArgName` before `struct Expr` (line 692), with `#include <span>` if missing, and, in `Expr`, `arg_names` and `argument_position` after `commas` (line 719), each with the doc comment of `## Public API`. Define `argument_position` in [src/parse/ast.cpp](../src/parse/ast.cpp) after `Decl::has_va_param` (line 122). Check: `make` builds.
2. **Parser.** In `parse_postfix_tail`'s argument loop ([parse_expr.cpp:323-333](../src/parse/parse_expr.cpp#L323)), add the positional check and the `parse_argument_name` condition of `## Internal Structure`, keeping the `...e` comment above `accept("...")`; add `parse_argument_name` after `parse_call_argument`, declared in [parser_internal.h:290](../src/parse/parser_internal.h#L290). Check: `cove emit` on `int f(int a, int b) { return a + b; } int main() { return f(1, .b = 2) - 3; }` gives no parse error; `f(.a = 1, 2)` gives the positional message; `f(1, .)` and `f(1, .b)` give the two `expected …, found ')'` messages.
3. **`declaration_of`.** Replace its body ([check.cpp:508](../src/sema/check.cpp#L508)) as in `## Internal Structure`; its doc comment in [check_internal.h:66](../src/sema/check_internal.h#L66) becomes: "The declaration whose parameters a call of `function` names, marks and defaults: a trait impl's function's is its trait's (spec 3.3, 7.16); null for a callee that is no Cove function (spec 7.13)." Check: `tests/diagnostics/exact_parameters` prints its `expected.txt` unchanged.
4. **Placing.** In [src/sema/check_expr.cpp](../src/sema/check_expr.cpp), make the four changes to `check_call_arguments` and the two to `place_arguments`, and add `name_arguments` after `place_arguments` with a doc comment (each named argument's parameter and the errors of `### Placing`; for a name not finished, the parameters it is offered, and false); declare it in [check_internal.h](../src/sema/check_internal.h) after `place_arguments`. Update the doc comments: `check_call_arguments` also rejects a named argument without a declaration, counts no call with a name not finished, and converts each argument at its parameter; `place_arguments` also places named arguments through `name_arguments`. Check: the call rows of the table in `### Placing` give their results, and `cove emit` of `tests/diagnostics/default_arguments` prints its `expected.txt` unchanged.
5. **Backend.** Change `called_functions` in [instances.h:115](../src/backend/instances.h#L115) and [instances.cpp:196](../src/backend/instances.cpp#L196) to take `const Expr &call`, with the loop of `## Internal Structure`, and say in its doc comment that argument `i` meets parameter `skipped + call.argument_position(i)`. In `call_text` ([c_printer.cpp:488](../src/backend/c_printer.cpp#L488)) pass `*expr`. Check: `grep -rn "called_functions(" src/` shows the new signature in all three places.
6. **Index.** In [src/sema/index.cpp](../src/sema/index.cpp), add the `accesses` loop, the `uses` records and `arguments()` of `## Internal Structure`; `accesses`'s doc comment adds "a named argument's name" beside "a designator". Check: the `test_index.sh` lines of `## Verification` pass, and `cove check --index` of a file holding `frame(1, .);` prints the `argument` lines of `width`, `fill` and `tabs`, in that order.
7. **Language tests.** Add `tests/run/named_arguments/`, `tests/diagnostics/named_arguments/`, `tests/diagnostics/named_argument_unfinished/`, `tests/errors/named_argument_positional/` and `tests/errors/named_argument_self/`, and the `named` block of `tests/project/test_index.sh` (`## Verification`). Run each with run.sh's own commands (`check_run`, `check_diagnostic`, `check_error`).
8. **std.** In [lib/std/sort.cove](../lib/std/sort.cove), give `alloc` the default `= nullptr` in `sort_stable_with` (line 1121) and in the `Slice` method `sort_stable_with` (line 1227); both `alloc` items become ``the allocator of the scratch's block, null, its default, meaning `mem::heap`; left out by naming `compare`, as in `.compare = by_name` ``. Add the std test of `## Verification` to [tests/std/source/sort_test.cove](../tests/std/source/sort_test.cove). Run `make PROFILE=release api-docs`. Check: `cove test --filter sort_test` in `tests/std` passes.
9. **VS Code.** In [editors/vscode/signature.js](../editors/vscode/signature.js), add `NAMED` after `NAMES` (line 25) with a doc comment, and give `callItems` the new return of `## Internal Structure`; its doc comment adds "an argument after a named one named too". In [editors/vscode/index.js](../editors/vscode/index.js), read the `argument` lines into `named` and describe it in `parseIndex`'s doc comment; in [editors/vscode/completion.js](../editors/vscode/completion.js), add the `named` lookup to `membersAt`, whose doc comment and `complete()`'s add "or, after `.` at an argument's start, the parameters a named argument may name there". In [tests/project/test_vscode.sh](../tests/project/test_vscode.sh), add the completion, rename and Change Signature cases of `## Verification`.
10. **Documents.** Everything in `## Documentation Impact`.
11. **Full run.** `make`, `make PROFILE=release`, `make lint`, the size formulas, and `make test` through the guard.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/parse/ast.h`, `src/parse/ast.cpp` |
| Modify | `src/parse/parse_expr.cpp`, `src/parse/parser_internal.h` |
| Modify | `src/sema/check.cpp`, `src/sema/check_internal.h`, `src/sema/check_expr.cpp` |
| Modify | `src/backend/instances.h`, `src/backend/instances.cpp`, `src/backend/c_printer.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `editors/vscode/signature.js`, `editors/vscode/index.js`, `editors/vscode/completion.js` |
| Create | `tests/run/named_arguments/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/named_arguments/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/named_argument_unfinished/main.cove`, `expected.txt` |
| Create | `tests/errors/named_argument_positional/main.cove`, `expect` |
| Create | `tests/errors/named_argument_self/main.cove`, `expect` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `tests/std/source/sort_test.cove` |
| Modify | `lib/std/sort.cove` |
| Modify | `docs/api/` (regenerated by `make api-docs`) |
| Create | `docs/spec/7-16-named-arguments.md` |
| Modify | `docs/spec.md`, `docs/spec/3-impl-blocks-and-traits.md`, `docs/spec/7-13-exact-parameters.md`, `docs/spec/7-15-default-arguments.md` |
| Create | `docs/rationale/named-arguments.md` |
| Modify | `docs/rationale.md`, `docs/rationale/default-arguments.md`, `mkdocs.yml` |
| Modify | `docs/tour.md`, `docs/from-c.md`, `README.md`, `docs/conventions.md` |
| Modify | `docs/std/README.md`, `docs/std/sort.md`, `docs/std/slice.md` |
| Modify | `docs/editors/refactoring.md`, `docs/editors/imports-and-completion.md`, `docs/editors/checking-and-navigation.md` |
| Modify | `docs/build/editor-index.md`, `docs/build/commands.md` |
| Modify | `ARCHITECTURE.md` |
| Create | `.agents/ssot/named-arguments.md` |
| Modify | `.agents/ssot/README.md`, `.agents/ssot/default-arguments.md`, `.agents/ssot/editor-refactoring.md`, `.agents/ssot/exact-parameters.md`, `.agents/ssot/editor-completion.md`, `.agents/ssot/parsing.md` |

---

## Expected Behaviour

All rows are testable by `make test`; the index, editor and std rows by `test_index.sh`, `test_vscode.sh` and tests/std. The declarations are those of `tests/run/named_arguments/` and `tests/diagnostics/named_arguments/` (`## Verification`): `indent`, `gap`, `pad`, `mix`, `Box` with `make` and `grow`, the trait `Scale` and its impl for `Box` (parameter `k`), `twice<T: Scale>`, `negate` and `apply<T>`; `frame` is that of `### Completion`, in `tests/diagnostics/named_argument_unfinished/` with its first two parameters.

| Input | Result |
| --- | --- |
| `indent(2, .tabs = true)` | C `…indent(2, 8, true)`; 2 |
| `indent(.depth = 3)` | C `…indent(3, 8, false)`; 24 |
| `indent(1, .width = 4)` | 4 |
| `indent(2, .width = 3, .tabs = false)` | C `…indent(2, 3, false)`, nothing filled; 6 |
| `gap(1, 2)`, `gap(.b = 2)` | 3, 12; the second's C `…gap(10, 2)` |
| `Box::make(.w = 3)`, then `b.grow(.times = 2)` with `int grow(int by = 1, int times = 1)` | C `…Box__grow(&b, 1, 2)`; 5 |
| `b.scaled(.factor = 2)`, impl parameter `k`, trait parameter `factor` | 10: the trait's name (decision 3) |
| `x.scaled(.factor = 2)` in `twice<T: Scale>(const T *x)`, called as `twice<Box>(&b)` | 10 |
| `Scale::scaled(&b, .factor = 3)` | 15 |
| `apply<int>(3, .f = negate)` with `int apply<T>(T v, int scale = 1, inline int (*f)(T))` | the copy for `negate`, C passing `1` for `scale`; -3 |
| `indent(2, .depht = 1)` | `'indent' has no parameter 'depht' (spec 7.16)` at `depht`; note `'indent' is declared here` at `indent`'s declaration |
| `b.scaled(.k = 2)` | `'scaled' has no parameter 'k' (spec 7.16)`; note at the trait's `scaled` |
| `indent(2, .depth = 3)` | `'indent' is given 'depth' twice (spec 7.16)` |
| `indent(2, .tabs = true, .width = 3)` | at `width`: `'width' comes before 'tabs' among the parameters of 'indent', so its argument goes first (spec 7.16)` |
| `gap(5)` | at `gap`: `this call of 'gap' leaves out 'b', which has no default (spec 7.15)`, default-arguments' message |
| `pad(.fill = 1)`, `int pad(int left = 0, int width, int fill = 32)` | at `pad`: `this call of 'pad' leaves out 'width', which has no default (spec 7.15)` |
| `mix(1, .c = 3)`, `int mix(int a, int b, int c)` | `'mix' takes 3 arguments, but 2 were given` |
| `gap()` | `'gap' takes 1 to 2 arguments, but 0 were given` |
| `int (*fp)(int, int, bool) = indent; fp(1, .width = 2, .tabs = true);` | at `width`: `'fp' takes no named arguments: only a call by name of a function Cove declares at file scope, in an impl or in a trait has the parameter names they need (spec 7.16)` |
| `abs(.x = 1)`, `abs` from `stdlib.h` | the same message for `'abs'` |
| `f(.a = 1, 2)` | parse error at `2`: `a positional argument cannot follow a named one; name it, or move it before them (spec 7.16)` |
| `b.grow(.self = &b)` | parse error: `expected a parameter's name, found 'self'` |
| `int a = frame(1, .);` and `int b = frame(1, .wi);`, `int frame(int left, int width = 8)` | at each `)`: `expected a parameter's name, found ')'` and `expected '=' after the parameter's name, found ')'`; no other error |
| An `[[exact]]` message, `argument 2 of 'same'` | word for word as before |
| `twice(.v = 3)` and `b.scaled(.factor = 2)` in `cove check --index` | `use` records of kind `parameter`, access `write`, targets `twice`'s `v` and the trait's `factor` |
| F2 on `thrice`'s `v`, or on `v` in `geo::thrice(.v = 3)`, to `times` | edits the parameter, its use in the body and the named argument |
| Completion at `frame(1, .\|);`, `frame(1, .wi\|);`, `frame(1, .width = 2, .\|);`, `frame(1, .\|, .tabs = true);`, `frame(.\|);` and `fp(.\|);` | as the table of `### Completion` says |
| Change Signature of `mix` to `int c, int a, int b` | `mix(1, .b = 2, .c = 3)` becomes `mix(.c = 3, .a = 1, .b = 2)` |
| `sort::sort_stable_with<Pair>(pairs, n, .compare = by_key_descending)` and `s.sort_stable_with(.compare = by_key_descending)` | the same order as with `nullptr` passed |

---

## Verification

- `make` (debug_checked) and `make PROFILE=release` build, and `make lint` (clang-tidy) passes.
- **Size:** `git diff main -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 155 (code), and `git diff main -- src | grep '^+' | grep -v '^+++' | wc -l` at most 247 (all lines). `git diff main -- editors | grep '^+' | grep -v '^+++' | wc -l` at most 47, and `git diff main -- editors/vscode/signature.js | grep '^+' | grep -v '^+++' | wc -l` at most 30.
- **`tests/run/named_arguments/`**: `main.cove` imports `std::io` and declares `indent`, `gap(int a = 10, int b)`, `struct Box { int w; }` with `impl Box { static Box make(int w = 1); int grow(int by = 1, int times = 1); }`, `trait Scale { int scaled(int factor) const; }` with `impl Scale for Box` whose parameter is `k`, `int twice<T: Scale>(const T *x)`, `int negate(int v)` and `int apply<T>(T v, int scale = 1, inline int (*f)(T))`, all with bodies. `main` prints the result rows of `## Expected Behaviour` from `indent(2, .tabs = true)` to `apply`, one `io::printf` line per group. It must compile under run.sh's `STRICT_C`.
- **`tests/diagnostics/named_arguments/`**: `main.cove` declares `indent`, `gap`, `pad`, `mix`, `Box`, `Scale` and its impl, imports `c "stdlib.h"`, and holds one call per error row of `## Expected Behaviour` but the parse errors, which the tests below hold. `expected.txt` holds `cove emit`'s lines; check each against the table before committing it.
- **`tests/diagnostics/named_argument_unfinished/`**: `main.cove` declares `int frame(int left, int width = 8)` and in `main` holds `int a = frame(1, .);` and `int b = frame(1, .wi);`; `expected.txt` holds exactly the two parse errors of `## Expected Behaviour`, which shows that a call being typed gets no count or left-out error.
- **`tests/errors/named_argument_positional/`** (`f(.a = 1, 2)`) and **`named_argument_self/`** (`b.grow(.self = &b)`): `expect` holds cove's line for each.
- **`tests/project/test_index.sh`**, at its end, a project `named` whose `source/main.cove` is

    ```cove
    trait Scale {
        int scaled(int factor) const;
    }

    struct Box {
        int w;
    }

    impl Scale for Box {
        int scaled(int k) const {
            return self.w * k;
        }
    }

    int twice(int v) {
        return 2 * v;
    }

    int main() {
        Box b = { .w = 2 };

        return twice(.v = 3) + b.scaled(.factor = 2) - 10;
    }
    ```

    and `out=$(cd named && index)`, then `grep -qxF 'use|source/main.cove|22|19|1|parameter|source/main.cove|15|15|int|write|' <<<"$out"` and `grep -qxF 'use|source/main.cove|22|38|1|parameter|source/main.cove|2|20|int|write|' <<<"$out"`.
- **`tests/project/test_vscode.sh`, completion**, after the `chain` project's member cases ([line 913](../tests/project/test_vscode.sh#L913)), in the same style: a project `frames` whose `source/main.cove` is `int frame(int left, int width = 8, int fill = 32, bool tabs = false)` returning their sum, and a `main` declaring `int (*fp)(int, int, int, bool) = frame;`, then a blank line at line index 6 and `return 0;`. A helper writes a typed line in place of the blank, runs `cove check --index`, parses it with `parseIndex` and calls `membersAt` at a given character, as `at` does. The rows of `### Completion`'s table give their names in order, `fp(.);` gives null, and `tabs`'s item has type `bool` and rank 3 at `frame(.);`.
- **`tests/project/test_vscode.sh`, rename** (the `ren` project, [line 1715](../tests/project/test_vscode.sh#L1715)): `geo_test.cove` gains `\n[[test]] void triples() {\n    test::check(geo::thrice(.v = 3) == 9);\n}\n` at its end, and the table at line 1746 the rows `[['geo', 20, 16], 'times', ['geo 20:16', 'geo 21:16', 'geo_test 9:30'], []]` and `[['geo_test', 9, 30], 'times', ['geo 20:16', 'geo 21:16', 'geo_test 9:30'], []]`.
- **`tests/project/test_vscode.sh`, Change Signature** (the `sig` project, [line 2154](../tests/project/test_vscode.sh#L2154)): `geo_test.cove`'s `mixes` gains the line `    test::check(geo::mix(1, .b = 2, .c = 3) == 123);` after its first; the `mix` reorder row (line 2202) gains `'geo_test 7     test::check(geo::mix(.c = 3, .a = 1, .b = 2) == 123);'`; `reordered.edit.replaced.length` (line 2242) becomes 4; the refusal row's pattern (line 2265) becomes `/source\/(main\.cove:14|geo_test\.cove:[67]):/`.
- **tests/std**: one `[[test]]` in `sort_test.cove` that sorts two copies of the same `Pair`s, one with `sort::sort_stable_with<Pair>(a, n, nullptr, by_key_descending)` and one with `sort::sort_stable_with<Pair>(b, n, .compare = by_key_descending)`, and a third through a `Slice<Pair>`'s `s.sort_stable_with(.compare = by_key_descending)`, and checks that the three orders are equal and each `Error` succeeded.
- `make test` through the guard (`guarded-test.sh`), never directly: the new tests pass, the whole-file `cove` blocks of the documents compile, and no other test's output changes but the test_vscode.sh rows above.
- `cove emit` of the spec's example shows `named__indent(2, 8, true)`, and `cove run` prints `2 24 4`.

---

## Documentation Impact

- **`docs/spec/7-16-named-arguments.md`** (new), in 7.15's shape:
    - Opening: an argument may name its parameter, `.name = value`; a named argument may leave out the defaulted parameters before it (7.15). Then this whole file, which prints `2 24 4`:

        ```cove
        // named.cove
        import std::io;

        int indent(int depth, int width = 8, bool tabs = false) {
            return tabs ? depth : depth * width;
        }

        int main() {
            io::printf("%d %d %d\n", indent(2, .tabs = true), indent(.depth = 3), indent(1, .width = 4));

            return 0;
        }
        ```

    - **Order.** Positional arguments first, then named ones, in the order the parameters are declared, each parameter once. An argument after a named one that is not named, `...e` included, is an error. Errors: a name no parameter has (with a note at the declaration), a parameter given twice, a name before the previous one's parameter, a parameter left out without a default; with the messages of `## Expected Behaviour`.
    - **Which calls.** The calls that get defaults: a call by name of a function declared at file scope, in an impl or in a trait, `f(…)`, `(f)(…)`, `T::f(…)`, `x.m(…)`, `Tr::m(p, …)`, `f<int>(…)`, a promoted method and a call through a bound. A call of a trait impl's function names the trait's parameters, whatever the impl calls them. `self` is a keyword and is never named. A C function, a call through a pointer and any other callee take none, since their types carry no names and a C function's names vary between its declarations. A function-like macro's arguments are C's (2.4).
    - **Names are API.** Every parameter of a Cove function can be named, so renaming one can break callers.
    - **Lowering.** The C call is the arguments as written, in order, with each left-out default in its place (7.15): `indent(2, .tabs = true)` → `named__indent(2, 8, true)`; `indent(.depth = 3)` → `named__indent(3, 8, false)`.
- **`docs/spec.md`:** `- [7.16 Named arguments](spec/7-16-named-arguments.md)` after 7.15's line. **`mkdocs.yml`:** `spec/7-16-named-arguments.md` after `spec/7-15-default-arguments.md`.
- **`docs/spec/7-15-default-arguments.md`,** "Calls": after `gap(5, 6)`, "or names `b`, leaving `a` out: `gap(.b = 6)` (7.16)".
- **`docs/spec/3-impl-blocks-and-traits.md` 3.4,** after the count sentence default-arguments writes ("… or fewer, the parameters it leaves out having a default (7.15) …"): "An argument may name its parameter (7.16)."
- **`docs/spec/7-13-exact-parameters.md`, Which calls are checked:** "a call through a bound (8.7), which reads the trait's declaration" becomes "a call of a trait's function, through a bound (8.7) or of an impl's function, which reads the trait's declaration".
- **`docs/rationale/named-arguments.md`** (new), in the shape of `named-variadic-parameters.md`: a sentence with the rules' link; the spec's example beside its generated C (the definition and the `printf` line); **Why** (a `true` or a number at a call says nothing, `indent(2, 8, true)`; a defaulted parameter before a needed one, such as `sort_stable_with`'s allocator before its comparator, could not be left out; without overloading (spec 8.1) the alternative is a second function); **Cost** (none at run time, the C call is the positional one; a parameter's name becomes part of the function's API, and the editor's rename updates the calls that name it); **Not chosen** (`name: value` of C3, Swift and Kotlin, since `.name = value` reads like C's designators; `name = value`, C's assignment; any order, as C#, Kotlin and Python allow, which Cove can allow later without changing a valid program; names for C functions, whose declarations disagree and whose glibc names are reserved; names through pointers, whose types carry none, as Swift's SE-0111 took labels out of function types; Python's `/`; impls required to keep their trait's names; options structs with field defaults, as Zig's). Add it after `default-arguments.md` in `docs/rationale.md`'s list and `mkdocs.yml`'s rationale nav, group "Inlining and parameters".
- **`docs/tour.md`:** the section `### Default arguments`, which default-arguments adds, becomes `### Default and named arguments` and gains a fragment `indent(2, .tabs = true);   // indent(2, 8, true)` and `sort::sort_stable_with<Person>(people, n, .compare = by_name);`, and one sentence: an argument can name its parameter, skipping the defaults before it; named arguments come after positional ones, in the parameters' order ([spec 7.16](spec/7-16-named-arguments.md)).
- **`docs/from-c.md`,** a row in "C patterns and their Cove form": `A \`true\` or \`0\` whose meaning the call does not say, \`indent(2, 8, true)\`, or a comment naming it, \`/* tabs */ true\`` | `indent(2, .tabs = true)`, the arguments between left to their defaults | `[Named arguments](rationale/named-arguments.md)`.
- **`README.md`,** after default-arguments' line: `- Named arguments: \`indent(2, .tabs = true)\` names an argument and leaves the defaults before it out, so \`sort_stable_with<Person>(people, n, .compare = by_name)\` takes no allocator ([why](docs/rationale/named-arguments.md)).`
- **`docs/conventions.md`,** Functions: "A parameter's name is part of the function's API, since a call may name it ([spec 7.16](spec/7-16-named-arguments.md)): renaming a library function's parameter breaks the calls that name it. Name an argument whose value does not say what it is, such as `true`, a number or `nullptr`, and to leave out the defaults before it."
- **`docs/std/README.md`,** default-arguments' allocator rule ends "`sort_stable_with` takes it before its comparator, so a call passes it."; that becomes "`sort_stable_with` takes it before its comparator and defaults it too, left out by naming the comparator: `.compare = by_name` ([spec 7.16](../spec/7-16-named-arguments.md))." **`docs/std/sort.md`** (near line 165) and **`docs/std/slice.md`** (line 96): `sort_stable_with`'s allocator defaults to null, left out by naming `compare`, with `sort::sort_stable_with<Person>(people, n, .compare = by_name)` and `s.sort_stable_with(.compare = by_name)`.
- **`docs/editors/refactoring.md`:** Renaming (line 5): "Renaming a parameter renames the named arguments that name it, `v` in `twice(.v = 3)`; calls of a trait impl's function name the trait's parameters, so they follow a rename of the trait's parameter, not of the impl's ([spec 7.16](../spec/7-16-named-arguments.md))." Changing a signature (line 127): "An argument after a named one is written named, so reordering `mix`'s parameters to `int c, int a, int b` turns `mix(1, .b = 2, .c = 3)` into `mix(.c = 3, .a = 1, .b = 2)`." **`docs/editors/imports-and-completion.md`** (line 22), after the members sentence: "After `.` at the start of a call's argument, it offers the parameters a named argument can name there ([spec 7.16](../spec/7-16-named-arguments.md)): those after the arguments before it and before the next named one, in their order, each with its type; a call through a pointer or of a C function gets none, as it takes no names." **`docs/editors/checking-and-navigation.md`** (line 43) and **`docs/build/commands.md`** (line 117): the three syntax errors that typing makes become four, adding "a named argument's name or `=` missing before `)`, `,` or a later line, as in `frame(1, .)`".
- **`docs/build/editor-index.md`,** the access table's `write` row: "… or a designator, or a named argument's name" with the example "`v` in `twice(.v = 3)`". The order sentence (line 86): "… and its `dot` lines" becomes "… its `dot` lines and its `argument` lines". After the `dot` paragraph (line 106): "An `argument` line, six fields, gives a parameter a named argument not finished may name, one line per parameter in the order they are declared: `argument`, the file, the line and column of the argument's `.`, the parameter's name and its type. A call being typed, `frame(1, .)`, gets one for each parameter after those its arguments give and before the next named argument's ([spec 7.16](../spec/7-16-named-arguments.md))." with an example line `argument|source/main.cove|7|14|width|int` (for `    frame(1, .);` on line 7) in the style of line 122.
- **`ARCHITECTURE.md`:** item 2: `parse_postfix_tail` reads `.name = value` into `Expr::arg_names` (`ArgName`) through `parse_argument_name`, and only named arguments may follow one; one not finished, no name or no `=` before `)`, `,` or a later line, is reported by `report_missing` and kept with an empty `MacroTokens` value, beside the other syntax errors typing makes; a macro call's arguments are unchanged. Item 4: `declaration_of` gives a trait impl's function its trait's declaration; `check_call_arguments` rejects named arguments without a declaration, counts no call with a name not finished, and `place_arguments` places the named arguments through `name_arguments`, which sets `ArgName::param`, or, for a name not finished, `ArgName::offered`; each argument is converted at `Expr::argument_position`. Item 5: `called_functions` takes the call and places arguments by `argument_position`. Item 7, where `src/sema/index.cpp` is described: `uses` records a named argument as a use of its parameter, `accesses` marks it `write`, and `arguments()` writes the `argument` lines of `offered`. Item 9: `membersAt` offers the `argument` lines at a `.`; `callItems` names every argument after a named one.
- **`.agents/ssot/named-arguments.md`** (new): title "Named arguments"; a one-line summary; **Decisions**: the five of 2026-12-13. **Plan choices**, "from plan named-arguments, not the user's and open to change": only calls with a declaration (Cove functions by name; not C functions, pointers or macros); every parameter nameable, no `/`; `self` a keyword, never named; a named argument skips only defaulted parameters; an unknown name noted at the declaration rather than listing the parameters; a trait impl's function called by its trait's declaration for names, `[[exact]]` and defaults alike; default-arguments' `place_arguments` extended by `name_arguments`, positions read through `Expr::argument_position`; a miscounted call with names not converted; a named argument not finished (no name or no `=` before `)`, `,` or a later line) reported and kept with an empty `MacroTokens` value, its call neither counted nor placed; completion offers the parameters after the previous argument's and before the next name's, from the checker's `ArgName::offered` through `argument` lines; the index records a named argument as a `write` use of its parameter; Change Signature names every argument after a named one and still refuses functions with defaults; `sort_stable_with`'s `alloc` defaults to `nullptr`.
- **`.agents/ssot/README.md`:** after the Default arguments line: `- [Named arguments](named-arguments.md): \`.name = value\` after the positional arguments, in the parameters' order, each once, skipping only defaulted parameters; calls of Cove functions by name only; a trait impl's calls use the trait's names; the index records them as uses of the parameter.`
- **`.agents/ssot/default-arguments.md`,** Plan choices: "`sort_stable_with`'s allocator without a default while a call cannot leave it out" becomes "`sort_stable_with`'s allocator defaults to `nullptr`, left out by naming `compare` (plan named-arguments)".
- **`.agents/ssot/editor-completion.md`,** Plan choices: "From plan named-arguments: after `.` at an argument's start, the parameters a named argument may name there, from `argument` lines at the `.`, in declared order, with their types; none for a callee without a declaration." **`.agents/ssot/README.md`,** the Editor completion line adds "after `.` at an argument's start, the parameters a named argument may still name".
- **`.agents/ssot/parsing.md`,** the plan choice of syntax errors that typing makes: three become four, adding a named argument's name or `=` missing before `)`, `,` or a later line (an empty name at the `.`, an empty `MacroTokens` value; plan named-arguments).
- **`.agents/ssot/editor-refactoring.md`,** Plan choices: "From plan named-arguments: rename edits named arguments through the index's records; Change Signature writes every argument after a named one named."
- **`.agents/ssot/exact-parameters.md`,** Plan choices: "From plan named-arguments: a call of a trait impl's function reads the trait's declaration (`declaration_of`), which marks the same parameters."

---

## Potential Challenges

- **Plan default-arguments' code is not on main yet.** Its plan's `## Internal Structure` gives `least`, `miscounted`, `placed` and `place_arguments` as this plan extends them; read it before step 4, and cite its code by those names.
- **`offered` points into the declaration's parameters.** It is a `std::span` over `declaration.type->params`, which no stage changes after the parser, so it stays valid until the index is written after every check. A call checked twice sets it anew.
- **The empty `MacroTokens` value meets every walk of `Expr::args`.** Resolution, the checker and the index already meet one in macro calls (an empty macro argument); the conversion loop, `called_functions` and the printer never do, since a call with one is not placed and the backend does not run after its parse error.
- **`test_vscode.sh`'s rename rows:** the new call is of `thrice`, which no other row renames, so the rows for `twice` keep their counts.
- **`make api-docs` moves every entry below a changed line;** run it once, after the last edit under `lib/`.

---

## Critical Files

- [plans/default-arguments.md](default-arguments.md): `Expr::filled`, `check_call_arguments`'s `least`, `miscounted` and `placed`, `place_arguments`, the printer's `filled` loop.
- [src/sema/check_expr.cpp:371-432](../src/sema/check_expr.cpp#L371): `check_call_arguments` and `report_argument_count`.
- [src/sema/check_impl.cpp:245-320](../src/sema/check_impl.cpp#L245): trait conformance, which keeps an impl's `[[exact]]` marks equal to its trait's; [:380-650](../src/sema/check_impl.cpp#L380): the method, bound and `Tr::m` calls.
- [src/parse/parse_expr.cpp:290-360](../src/parse/parse_expr.cpp#L290): the call's argument loop, and a member name missing after `.`, the precedent for a name not finished; [src/parse/parser.cpp:391-412](../src/parse/parser.cpp#L391): `end_line_at_missing` and `report_missing`.
- [src/sema/index.cpp:377-388](../src/sema/index.cpp#L377): `dots()`, the precedent for `arguments()`; [editors/vscode/completion.js:448-469](../editors/vscode/completion.js#L448): `membersAt`; [tests/project/test_vscode.sh:880-913](../tests/project/test_vscode.sh#L880): completion against a real index.
- [src/parse/ast.h:582](../src/parse/ast.h#L582): `Designator`, the precedent for a name beside a value.
- [src/sema/index.cpp:1046-1086](../src/sema/index.cpp#L1046) and [:1168-1213](../src/sema/index.cpp#L1168): `accesses` and `uses`, the designator's records.
- [src/backend/instances.cpp:196-215](../src/backend/instances.cpp#L196): `called_functions`.
- [editors/vscode/signature.js:505-530](../editors/vscode/signature.js#L505): `callItems`.
- [docs/spec/7-13-exact-parameters.md](../docs/spec/7-13-exact-parameters.md): the shape of a spec page.
- [research/default-and-named-arguments.md](../research/default-and-named-arguments.md): sections 2, 3, 5 and 8, and its Decisions.

---

## Non-Goals

- **Completion in a call whose `)` is not typed yet:** the call is the parse error it is today, which stops the body, as for a member name after `.` inside such a call; VS Code closes `(` as it is typed.
- **Change Signature for functions with defaults:** still refused, as default-arguments decided.[^change-signature]
- **Named arguments in any order:** decision 2; allowing it later changes no valid program.
- **Names for C functions, calls through pointers and function-like macros:** see `### Which calls`.
- **An opt-out of names, as Python's `/`:** no need has appeared.
- **Rewriting std's and the documents' calls to use names:** only `sort_stable_with`'s examples, whose allocator can now be left out, show one.

---

## Notes

[^budget]: Counted from the snippets of `## Internal Structure`: about 10 code lines in ast.h (`ArgName` 7, `Expr` 2, an include), 8 in ast.cpp, 20 in the parser (the loop 6, `parse_argument_name` 13, its declaration), 5 in `declaration_of`, 1 declaration in check_internal.h, about 62 in check_expr.cpp (the no-declaration error 6, `unfinished` and `miscounted` 2, `placed` 2, the loop 10, `place_arguments` 4, `name_arguments` 38, 10 of them for completion), 8 in the backend, 1 in the printer and 22 in the index (`accesses` 3, `uses` 6, `arguments()` 13): about 137. The research report estimated 80 to 90; it had no trait-declaration lookup, no access mark in the index, a list of parameters in place of a note, and no completion, which takes about 37 of these lines. The formula counts a changed line as added, so the about 10 changed lines of the conversion loop count in full. Under `editors/`: `signature.js` 16 as before, `index.js` about 9 (the `argument` reader, the Map, its doc comment) and `completion.js` about 8 (the lookup and two doc comments), about 33.

[^beside]: A new `ExprKind` wrapping each named argument would put a node of its own in `Expr::args`, which name resolution, the checker's walks, the index and the printer all read as values. Keeping the names in a separate list leaves every one of those readers as it is: the value is an ordinary argument.

[^macros]: A function-like macro's arguments are split and typed as C's preprocessor splits them (spec 2.4). C has no named arguments, but `.x = 1` is valid tokens for a macro that puts its arguments in a brace list, the options-struct idiom of section 6 of the research report. Leaving macro calls as they are keeps that idiom's meaning.

[^which-calls]: The research report proposed exactly these calls. C functions are left out because their parameter names come from whichever declaration libclang reads, may differ between declarations, and are reserved names in glibc (`__restrict __format`); N4172 allowed names only when every declaration agreed. A pointer's type carries no names, as Swift's SE-0111 decided for its function types.

[^trait-declaration]: The research report offered a second option, requiring an impl's functions to keep the trait's parameter names. The user chose the trait's names (decision 3). Taking the declaration from the trait in `declaration_of` serves every call form at once, the three that reach `declaration_of` and the bound call, which already passes the trait's.

[^one-rule]: Default-arguments' `place_arguments` keeps a `passed` mark per parameter and fills `filled` from the marks, so that this plan only adds the marks of named arguments (its footnote `slots`). The left-out error, `least`, the count error, `filled` and the printer serve both features unchanged, and one function decides which parameter each argument meets. A miscounted call with names is not converted because a named argument's position is known only once it is placed.

[^positional-readers]: A search for readers of `Expr::args` by parameter position (`args[i]` against `params[i + skipped]`) found three: the conversion loop, `called_functions` and `note_self_pointers` ([check_copies.cpp:92](../src/sema/check_copies.cpp#L92)). The last serves calls through a bound of a trait function, which has no defaults, so a named argument there is always at its own position.

[^sort-order]: The proposal kept `sort_stable_with`'s order, allocator before comparator, so that the comparator stays last like every `inline` comparator parameter of `std::sort`, and made the allocator a default. Default-arguments allows a default there (its decision 4) but left it out, since a call by position passes the comparator and so the allocator too; a named comparator is the first call that leaves it out. Kotlin also allows a default before a parameter without one, usable only by name. The other option, moving the comparator before the allocator, would break the convention and every existing call.

[^completion]: The editor reads no source for structure (`docs/build/editor-index.md`), so it cannot tell the callee of a `.` in an argument list, which may be a method through auto-deref or a trait impl's function named by its trait, nor which parameters the other arguments take. The checker knows both when it places the arguments. A `.` at an argument's start was a parse error that stopped the body, so the parser keeps the call, as it keeps `x.` for member completion. The offered parameters are contiguous, between the previous argument's parameter and the next name's, so a `std::span` into the declaration's parameters holds them without a list of their own. One `argument` line per parameter carries its type for the item's detail, as `member` lines carry theirs.

[^index]: Rename edits the records of the index whose target is in the renamed declaration's group and whose text is the old name ([rename.js:150](../editors/vscode/rename.js#L150)), and refuses when a check of the changed text finds a new error. Without the records, F2 on a parameter that a call names would leave `.v` unchanged, and the check would then refuse the rename. The `write` access follows the documented table, where a designator, which also gives a member its value, is `write`; without it the record would have an empty access, which the table does not allow for a use of a value.

[^change-signature]: With defaults, the box's `type name = value` could mean "add a parameter whose calls pass `value`" or "add a parameter with this default", and an existing parameter's default would need a way to change; the call rewriting would also map each argument by name and leave out the defaulted ones. That is a design of its own, which no user need has asked for yet. A function without defaults has every parameter given in every call, so naming every argument after a named one is all its rewriting needs.

## Implementation Notes

- **Size.** Measured against the start point, feature/default-arguments (55fe8129 at first, then 3e42cd0c and 183485ef after its advisory fixes, onto which this branch was rebased), since `main` lacks that plan's lines: `src/` code 137 of 150, all lines 217 of 235; `editors/` 33 of 35, `signature.js` 16 of 16. To fit, `Expr::arg_names` has a trailing comment.
- **`declaration_of` keeps a function's own declaration when its trait does not declare it.** The plan returned `find_trait_function`'s answer, null for an impl function the trait lacks, which trait conformance already reports; a named argument in a call of it would then also get `takes no named arguments`, a wrong cause. It returns the trait's declaration when there is one, else the function's own, in fewer lines than the plan's.
- **`ArgName` is built with all five fields**, `ArgName{dot, name, !unfinished(), nullptr, {}}`, as the build's `-Wmissing-field-initializers` (and its designated form) warns about the plan's three.
- **The index's `argument` lines are read by place.** `parseIndex` keeps `named` as a Map from the placeKey of the `.` to its parameters, `{ name, type }` in order, where the plan kept per-file lists with places that `membersAt` filtered; `membersAt` then looks the `.` up in one line, and spreads each entry into its item. `FIELDS` gains `argument: 6`, which the plan did not list, as `parseIndex` skips a line of a kind it does not count. Both keep `editors/` under its 35 lines; `complete()`'s doc comment gains its sentence at its end rather than rewrapping its paragraph.
- **The `test_index.sh` record of `factor`** has the name's length, 6, in its fifth field, where the plan's Verification wrote 1.
- **The std test** sorts `PAIRS` pairs from `fill_pairs`, the file's own, three times.
- **Audit round 1, a named argument over lines.** The plan's rule that a later line also leaves a named argument unfinished rejected valid programs with a wrong cause: `.width` followed by a line `= 2` gave `expected '=' after the parameter's name, found '='`. The rule now is that a named argument is unfinished exactly when `)` or `,` stands where its name or `=` belongs, and every other token is read by the grammar, as the member-name precedent tests only for an identifier. Its only reader is `parse_argument_name`; the checker reads `ArgName::finished` as before, and a call being typed, `frame(1, .)`, still ends at its `)`. `tests/run/named_arguments` holds a call whose names and `=` go over lines; the documents no longer say "or a later line".
- **Audit round 1, layout.** New lines over 120 columns are wrapped, and `membersAt`'s early return is followed by a blank line; `callItems`' doc comment gains its sentence at its end, so `signature.js` stays at 16 lines.
- **Advisories fixed at the user's request (2026-12-14).** Each changes one rule; its readers are listed.
    - *Change Signature, a comment before a named argument.* `NAMED` is built from `GAP`, so an item is named when `.name =` follows its blanks and comments; its one reader is `callItems`. `geo_test.cove`'s named call has `/* b */` before `.b`, which the reorder row failed on first.
    - *No second error on a callee in error.* The no-names error stands unless the callee's own error left it untyped, the unknown type without a reason, as the cast check reads it; a C type Cove does not model has a reason and keeps the error. Its one reader is `check_call_arguments`.
    - *`[[exact]]`'s message names a named argument as written*, `argument '.b' of 'same'`; a positional one keeps its number. The message's one reader is `check_exact_argument`'s `ExactNames`.
    - *A call with names and too few* is not counted but placed, so it gets the left-out error at the parameter, as one with defaults does; too many is still counted, since placement would read past the parameters. Readers: `miscounted` and `placed`.
    - *Completion offers only names that are no error*: from the next parameter to the first without a default. Decision 5 says "not yet given"; its ssot line records the narrowing.
    - *Completion after a name in error.* `name_arguments` reports each name's error and goes on from the last good name. It returns whether every name has a parameter, which a name not finished or in error lacks, so the call is still not placed after any error.
    - *Hover type.* A named argument's use gives the type its parameter has at the call, `ArgName::type` from the conversion loop, so `const Self *` shows as `const struct Box *`. A call that is not placed has no type to give and shows none. The completion items of `argument` lines still show the declaration's type, `Self` included, as a call being typed is not placed.
    - *Coverage.* New tests cover a promoted method, `(indent)(…)`, F2 on a trait's parameter from its declaration and from a call, and a Change Signature that names a new parameter's value. Only the comment case exposed a bug.
    - *Docs.* Spec 7.16's "Which calls" is reworded against 7.15, and it states the left-out error for a short call with names and the `[[exact]]` naming. The conventions sentence and `docs/std/slice.md`'s long line are fixed, and this plan no longer lists `Box::Scale::scaled(…)`, which Cove rejects.
    - *Size after the fixes:* `src/` code 146 of 150, all lines 233 of 235; `editors/` 33 of 35, `signature.js` 16 of 16. To fit, `name_arguments` returns by `ArgName::param` in place of a flag.
    - *Rebased onto default-arguments' advisory fixes (3e42cd0c).* Three conflicts in `check_call_arguments` were resolved by keeping both sides. `least` keeps default-arguments' `std::views::drop` count, with this plan's `unfinished` and `miscounted` after it. `placed` keeps this plan's form. The `[[exact]]` call passes `ExactNames`' new `noun`, `argument`, beside this plan's `which`. The sizes against 3e42cd0c are unchanged: code 146, all lines 233. The later rebase onto 183485ef, which adds tests and `hasDefault`'s comment stripping, applied cleanly and changes no size.
- **Two items of the last review, fixed at the user's request (2026-12-14), who raised the budget to 155 code lines and 245 in all, `editors/` to 41 and `signature.js` to 24, for them.** Each changes one rule; its readers are listed.
    - *Completion gives a parameter's type at the call.* `check_call_arguments` keeps, for a name not finished, the types its `offered` parameters have in the function called, `ArgName::offered_types`, from the callee's own function type, which is concrete while the call is not placed; the index's `argument` lines give them, so a trait impl's `const Self *` shows as `const struct Box *`, with the trait's name. Its one reader is `Indexer::arguments`. `test_index.sh` has `a.joined(.)` for `impl Join for Box`.
    - *`paramName` reads past a comment after the name*, `int w /* default=8 */`, which made Change Signature say the parameter has no name. It reads the text with its literals and comments blanked, offsets kept, by `blanked`, which `hasDefault` now uses too. Its readers are Change Signature's parsing of the input box, the declaration items it retypes and the names it adds to calls. The bug predates both plans, so the fix is a commit of its own; `test_vscode.sh` retypes such a parameter. It adds 8 lines to `signature.js`.
    - *Rebased onto default-arguments' last fixes (c8de01c5).* One conflict in `check_internal.h`, where both sides add before `declaration_of`, kept both: default-arguments' `report_no_value` and this plan's doc comment of `declaration_of`; and one in `ARCHITECTURE.md`'s checker paragraph, which took this plan's text with default-arguments' sentence on `report_no_value`.
    - *Size after the fixes,* against c8de01c5: `src/` code 152 of 155, all lines 243 of 245; `editors/` 41 of 41, `signature.js` 24 of 24, of which `paramName`'s fix is 8 lines in each.
- **A review of those fixes, fixed at the user's request (2026-12-14), who raised the budget of `editors/` to 47 and of `signature.js` to 30 for it.**
    - *The input box split an item at its first `=`*, also one in a comment, so `int w /* default=8 */`, left as it was or retyped to `long`, lost `w` and gained a parameter `default`. `parseParameters`, the third reader of a parameter's text, now splits at the first default `=` of the blanked text, `DEFAULT`, which `hasDefault` shares; `paramName` blanks its text once. It is part of the commit of `paramName`'s fix, renamed for both. `test_vscode.sh` retypes the parameter to `long w /* default=8 */`, which keeps the comment.
    - *The "takes no named arguments" skip keeps its test*, a callee of the unknown type without a reason. default-arguments' `holds_undeclared` does not fit it: it would add the error to `b.nope(.x = 1)`, whose callee has an error of its own, a member nothing declares, that is no undeclared name; `(*5)(.x = 1)` stays the C compiler's to reject.
    - *Rebased onto default-arguments' review fixes (1f2502ce).* The conflict in `ARCHITECTURE.md`'s checker paragraph took this plan's text with default-arguments' sentence on `holds_undeclared`.
    - *Size after the fixes,* against 1f2502ce: `src/` code 152 of 155, all lines 243 of 245; `editors/` 47 of 47, `signature.js` 30 of 30, of which the Change Signature fixes are 14 lines in each.

- **A static function called with `.` offered the wrong names.** `b.made(.)` offered `h`, not `w`: the method call passed `skipped` 1 to `check_call_arguments` for a function without `self`. Fixed in default-arguments (773605a6), where the call now passes 1 only for a function with `self` and the clamp it replaces is gone; `test_index.sh` checks that `a.made(.)` is offered `w` alone. Sizes are unchanged against the new base.
- **A trait impl's function whose shape differs from its trait's, fixed at the user's request (2026-12-14), who raised the budget to 247 lines in all for it.** `declaration_of` gave the trait's declaration while `skipped` and the function type came from the impl's function. So with a trait method and an impl static, `b.m(.)` offered `self` and `b.m(.a = 1)` left out `self`; with the reverse, `b.s(.a = 1)` had no parameter `a`; and where the trait's function has more parameters, `check_call_arguments` read past the function type's parameters for `ArgName::offered_types` (an ASan heap-buffer-overflow, an out-of-bounds read in release, also through `Tr::m(&b, .)`). `declaration_of` now gives the trait's declaration only where both have `self` or neither and as many parameters, else the function's own, as for a function the trait does not declare; trait conformance reports the difference. Its readers are every call form's `check_call_arguments` (`exact_parameter`, the defaults, `name_arguments`), and through `ArgName::param` the index's use records. `test_index.sh` has the three shapes, checked through `fails`, which fails on a sanitizer report of the debug build.
    - *Rebased onto default-arguments' static-call fixes (92ba9f1e)* without conflicts.
    - *Size after the fix,* against 92ba9f1e: `src/` code 154 of 155, all lines 247 of 247; `editors/` 47 of 47, `signature.js` 30 of 30.
    - *Rebased onto default-arguments' fix for a `.` call whose type arguments are wrong (09a916ce)* without conflicts. That call now has the unknown type, so it offers no parameters; `test_index.sh`'s `shapes` project checks `b.conv<char, int>(.)`, which offered `u` of type `U` before.

