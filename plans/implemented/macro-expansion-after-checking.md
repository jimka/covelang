---
depends-on: [macro-argument-callees]
---

# Macro Expansion After Checking — Implementation Plan

## Overview

On `feature/macro-argument-callees` (tip ab90a4ed), the parser asks libclang how C uses a function-like macro's name written in another function-like macro's argument (`ID(TWICE)` an error, `APPLY(TWICE, 3)` valid). It spells the call for that question as it guesses the backend will print it (`Parser::printed_text`). The guess is wrong wherever the backend rewrites a value argument after checking, by its types: `?.`, `??`, an operator trait's operator, `s[i]`, a method call, named and default arguments. So `APPLY(po?.twice, 3)` is a false member error, `FA(TWICE, ps?.a ?? 0)` a false Unexpanded error, and `FA(halve, ps?.a ?? 0)` with a local `halve` passes silently and runs wrong.

This plan moves the question to where the call's C exists: the backend asks it while it prints the call, from the very text it prints, for every printed copy. The resolver no longer needs the answer: it binds such a name as `main` did, to the macro, and records the declaration the macro hides. Printing then settles each name (`settle_expansion`): it rebinds it to the hidden declaration, or reports the error or warning. `generate_c` prints before it judges unused imports and writes the editor index, so both read the settled bindings. `cove check` prints too (without writing files), so it reports these diagnostics. The parser's question machinery goes away, together with the checker's three readers of the parse-time answer. The parse-time side being deleted is `note_argument_uses`, `printed_text`, `local_or_member`, `token_uses`, `_token_uses`, `TypeOracle::macro_expansions`, `printed_macro` and `printed_name`. The checker's three readers are `warn_untold`, the local rule in `used_name_type` and `member_type`'s called lookup. This is a stage restructure: an answer that needs the printed C is computed after checking, by the printer, and not guessed earlier.

**Budget (hard), measured against the branch tip ab90a4ed:** at most **170 added code lines** in `src/` and at least **145 deleted code lines**, so the net change is at most **+25 code lines**; at most **290 added lines in all**, comments and blank lines included. Once the work is folded into the feature commit (dcde3178), that commit adds at most **195 code lines** over the scanner commit 2ce02bd0, up from the 178 the user approved for the parse-time design.[^budget] `lib/` and `editors/` gain no line. If the implementation passes a limit, stop and report instead of trimming.

---

## Architecture Decisions

### The backend asks while it prints the call

The rule that changes is **"the expansion question's text is the generated C of the call"**: today it is the parser's spelling, which approximates that C. After this plan, the question is the backend's printed text itself, so it matches the C by construction. The precedent is the printer's existing handling of macro calls in `call_text` ([src/backend/c_printer.cpp:667](src/backend/c_printer.cpp#L667)). It already decides from the printed callee whether a call may be a macro's invocation (`expands_as_macro`, [:632](src/backend/c_printer.cpp#L632)) and switches `Instances::in_macro_argument` while it prints the arguments.

An **expansion call** is a call that a function-like macro's expansion reaches. It is either a call the parser split as the preprocessor does (`Expr::preprocessor_split`), or a call whose callee is itself an expansion call, as `ID(APPLY)(TWICE, 3)`. The question is asked once per outermost expansion call, by the new `call_text`. It prints the call with an alias in place of each **leaf**: a name or member that a function-like macro of the module's C file spells and that is not the callee being printed. It then asks libclang how C uses each leaf, settles each one, and spells the aliases back.

| Printed call | Leaves | Why |
|---|---|---|
| `APPLY(TWICE, 3)` | `TWICE` | `APPLY` is the callee |
| `ID(APPLY)(TWICE, 3)` | `APPLY`, `TWICE` | `ID` is the inner callee; the outer call extends the expansion call |
| `FA(TWICE, ((cove_n = ps) ? cove_n->a : 0))` | `TWICE` | `a` is no macro's name |
| `APPLY(((cove_n = po) ? cove_n->twice : nullptr), 3)` | `twice` | a member |

Nothing else needs the printed text, because a `(` printed right after an expression is always the `(` of a call of that expression.[^unit-boundary] So no token outside the outermost expansion call can put `(` after a leaf.

### The resolver binds without the answer, and records the hidden declaration

What the resolver must decide before checking is only which declaration a C name binds. It decides it as `main` did. In a function-like macro's argument, a name that a function-like macro replaces binds the macro (`expanded`). In addition, `bind_c_name` and `check_bound`'s in-file branch record the declaration the macro hides in `NamePath::c_hidden`. A name in an expansion call's arguments that is bound to a function-like macro and is not the callee gets `NamePath::printing_settles`. No finding is recorded for it.[^binding-before-answer]

`Resolver::_macro_argument` comes back from `main` with one change: it is set for the arguments of every expansion call (`is_expansion_call`), the calls of a call included. As on `main`, a plain call inside such an argument resets it. A name there is followed by `,` or `)` in the printed C, so it stays a name, and the resolver answers it exactly without asking. `ID(use(TWICE))` stays the Unexpanded error that `report_names` gives.

### Printing settles each leaf, in one function

`settle_expansion` (`src/sema/names.cpp`) is the one place that turns a leaf's answer into bindings and diagnostics. The rules it gave the checker and the resolver before are deleted there. `Expr::uses` collects the `MacroUse` set over every printing of the leaf: header and source, and every copy of a generic, `inline` or `[[cpu]]` function. Only bits new to the leaf act, so a diagnostic comes once.

| Leaf | Answer adds | Result |
|---|---|---|
| C name (`printing_settles`) | `Bare` | binds `c_hidden`; with none, the Unexpanded error (`report_finding`) |
| C name | `Called` only | keeps the macro |
| C name | `Untold` without `Bare` | the cannot-tell warning; keeps the macro |
| local or parameter | `Called` | `'halve' is called here, but … expands at this call` (`macro_collision_message`) |
| member | `Called` | `the member 'twice' is called here, but …` |
| local or member | `Untold` | the cannot-tell warning, also beside `Bare` |
| a Cove symbol's name, a C name not `printing_settles` | anything | not collected as a leaf |

`Bare` wins for a C name, in one expansion (`BOTH(halve)`) or across copies (one copy calls it, another leaves it a name): it binds the declaration, or gives the error where there is none. A name that a `##` pastes, or that the expansion drops (`DROP(TWICE)`), gets no bit, so no diagnostic.

### The printer's state lives in `Instances`

`Instances` gets three fields: `program`, set once by `emit_program`; `expansion`, the current outermost expansion call's `Expansion` (its module and leaves), null outside one; and `callee`, the callee expression being printed. The question is asked in the C file of the module whose source holds the outermost call, found by `Expr::loc.file`. Text that prints elsewhere, such as a copy in another module's `.c`, is guarded to mean what its own module's C file means (`guarded`, [src/backend/emit_c.cpp:721](src/backend/emit_c.cpp#L721)), so that module's C file is the context C really uses.[^context]

### libclang's side: one `CReader::macro_uses`, the reading moved from the parser

`CReader::macro_expansions` ([src/sema/c_headers.cpp:4890](src/sema/c_headers.cpp#L4890)) becomes `CReader::macro_uses`. It takes the printed call, holding aliases `__cove_name_<i>__` (`expansion_alias`), and the leaves' spellings. It returns each leaf's `MacroUse` set. It writes the alias defines and the calls of the question, as `note_argument_uses` did, and reads each name with `copy_uses`, which moves unchanged from `parse_expr.cpp`. `spelled_aliases` writes each alias as its spelling. The question's text, its `_Static_assert` tag, `read_answer` and the answers cache's `expansion` lines stay as they are.

| Call printed | Question calls |
|---|---|
| `FA(__cove_name_0__, ((t = ps) ? t->a : 0))` | `FA(TWICE, ((t = ps) ? t->a : 0))`, then `FA(__cove_name_0__, ((t = ps) ? t->a : 0))` with `#define __cove_name_0__(...) __cove_called__ TWICE(__VA_ARGS__)` |
| `APPLY(__cove_name_0__, __cove_name_1__)` | the call with both spelled, then once with only alias 0 kept, then once with only alias 1 kept |

`#define __COUNTER__ 0` is not added: it is not exact, so a macro that expands `__COUNTER__` keeps the cannot-tell warning.[^counter]

### `generate_c` prints before judging imports and writing the index

`emit_program` moves up in `generate_c` ([src/main.cpp:757](src/main.cpp#L757)). It now runs right after the error count check that follows `report_names`, and before `find_unused_imports`, the warnings and `write_extract`/`write_index`, which read the settled bindings. When the check had errors, nothing prints. A name that printing has not settled, because of errors elsewhere or because it sits in a generic function that no copy prints, gets no `use` record in the index: the index cannot tell what it names. A name whose leaf printing dropped gets no record either.[^printing-errors]

### Deleted, not kept beside the new path

These parts are restored to the branch's start point (`main` 025860f3):

- `parse_expr.cpp`, `parser.h`, `parser_internal.h`, `collect.cpp` and `collect.h`: the question machinery and the three oracle methods.
- `check_expr.cpp` and `check_internal.h`: `call_type` reports a called local again, as on `main`; `used_name_type` has no local rule; `member_type` looks up as not called; `warn_untold` is gone.

`resolve.cpp` gets the reverse of dcde3178's hunks, then the lines of step 4. No reader of `Expr::uses` is left outside `settle_expansion` and the index.

---

## Public API

```cpp
// src/parse/ast.h — MacroUse stays as on the branch.
struct NamePath {
    // … after by_c_name
    /**
     * Resolution: for a name bound to a function-like macro, the C declaration the macro hides, which the name binds
     * where C leaves it a name (settle_expansion); null for none.
     */
    const CName *c_hidden = nullptr;

    /**
     * Resolution: the name stands in an expansion call's arguments (is_expansion_call), bound to a function-like macro,
     * and printing settles what it names by how C uses it there (settle_expansion, spec 2.4).
     */
    bool printing_settles = false;
};

struct Expr {
    // … uses keeps its place
    /**
     * Backend: for a name or member printed in an expansion call, the MacroUse set of every printing of it
     * (settle_expansion, spec 2.4); 0 where none was asked.
     */
    uint8_t uses = 0;
};

/**
 * True for a call a function-like macro's expansion reaches: one the parser split as the preprocessor does, or a call
 * of such a call, as `ID(f)(x)` (spec 2.4).
 */
inline bool is_expansion_call(const Expr &call);   // after designator_head

// src/backend/instances.h
/** A name or member printed in an expansion call, as an alias, with the spelling it prints as (spec 2.4). */
struct ExpansionLeaf {
    const Expr *expr = nullptr;
    std::string spelling;
};

/** The outermost expansion call being printed: the module whose C file its question is asked in, and its leaves. */
struct Expansion {
    const Module *module = nullptr;
    std::vector<ExpansionLeaf> leaves;
};

class Instances {
    // … after in_macro_argument
    /** The program printed, set by emit_program, whose C reader asks the expansion questions. */
    const Program *program = nullptr;

    /** The outermost expansion call being printed (call_text); null outside one. */
    Expansion *expansion = nullptr;

    /** The callee being printed (call_body_text), which is no leaf. */
    const Expr *callee = nullptr;
};

// src/sema/c_headers.h
/** The alias a macro_uses question writes for its `i`th name: `__cove_name_<i>__` (spec 2.4). */
std::string expansion_alias(size_t i);

/** `text` with expansion_alias(i) spelled `names[i]` for each `i` but `kept`. */
std::string spelled_aliases(std::string text, const std::vector<std::string> &names, size_t kept = SIZE_MAX);

class CReader {
    // replaces macro_expansions
    std::vector<uint8_t> macro_uses(const Module &module, const std::string &call,
                                    const std::vector<std::string> &names);
};

// src/sema/names.h
/**
 * Settle `leaf`, a name or member printed in an expansion call of `module`'s source, by `uses`, how C uses it in one
 * printing (spec 2.4): rebind a C name C leaves a name to the declaration the macro hides, or report it where none is;
 * report a local or member C calls, and warn where Cove cannot tell; only what `uses` adds to Expr::uses acts.
 */
void settle_expansion(const Program &program, const Module &module, Expr &leaf, uint8_t uses);
```

---

## Internal Structure

`call_text` becomes a wrapper; the current body is renamed `call_body_text` (file-local, declared before its first use):

```cpp
std::string call_text(const Expr *expr) {
    Instances &instances = active_instances();

    if (instances.expansion != nullptr || !is_expansion_call(*expr)) {
        return call_body_text(expr);
    }

    auto owns = [&](const std::unique_ptr<Module> &module) { return module->file.get() == expr->loc.file; };
    auto owner = std::ranges::find_if(instances.program->modules, owns);
    Expansion expansion{.module = owner != instances.program->modules.end() ? owner->get() : nullptr};
    instances.expansion = &expansion;
    std::string text = call_body_text(expr);
    instances.expansion = nullptr;

    return settled_text(std::move(text), expansion);
}
```

In `call_body_text`, the line before `std::string callee =` is `const Expr *outer_callee = std::exchange(active_instances().callee, expr->lhs);`, and the line after that statement restores it.

```cpp
std::string leaf_text(const Expr *leaf, const std::string &spelling) {
    Instances &instances = active_instances();
    Expansion *expansion = leaf != instances.callee ? instances.expansion : nullptr;
    bool name = leaf->kind == ExprKind::Name;
    bool asked = expansion != nullptr && expansion->module != nullptr &&
                 (!name || leaf->name.printing_settles || leaf->name.local != LocalRef{});
    const CName *macro = asked ? macro_at(*instances.program, *expansion->module, spelling) : nullptr;

    if (macro == nullptr || !macro->function_like) {
        return spelling;
    }

    expansion->leaves.push_back({leaf, spelling});

    return expansion_alias(expansion->leaves.size() - 1);
}

std::string settled_text(std::string text, const Expansion &expansion) {
    const Program &program = *active_instances().program;
    std::vector<std::string> names;

    for (const ExpansionLeaf &leaf : expansion.leaves) {
        names.push_back(leaf.spelling);
    }

    std::vector<uint8_t> uses = names.empty() ? std::vector<uint8_t>{}
                                              : program.c_reader->macro_uses(*expansion.module, without_marks(text), names);

    for (size_t i = 0; i < uses.size(); i++) {
        // Printing settles what only the printed C tells: the leaf's binding and its diagnostics (spec 2.4).
        settle_expansion(program, *expansion.module, const_cast<Expr &>(*expansion.leaves[i].expr), uses[i]);
    }

    return spelled_aliases(std::move(text), names);
}
```

The two leaf sites: in `unconverted_text`'s `Name` case ([c_printer.cpp:1317](src/backend/c_printer.cpp#L1317)), `use_text(expr->name)` becomes `leaf_text(expr, use_text(expr->name))`. In `member_text` ([:526](src/backend/c_printer.cpp#L526)), `expr->member.name` becomes `leaf_text(expr, expr->member.name)`.

`settle_expansion`, `names.cpp`, after `report_names`:

```cpp
void settle_expansion(const Program &program, const Module &module, Expr &leaf, uint8_t uses) {
    auto added = static_cast<uint8_t>(uses & ~leaf.uses);
    leaf.uses |= uses;
    bool member = leaf.kind == ExprKind::Member;
    NamePath &path = leaf.name;
    const Ident &name = member ? leaf.member : path.segments.back();

    // A C name C leaves a name is the declaration the macro hides, or an error with none; beside that, Untold tells
    // nothing of it, as C calls the name either way.
    if (!member && path.printing_settles) {
        if ((added & Bare) != 0) {
            path.c_decl = path.c_hidden;
        }

        if ((added & Bare) != 0 && path.c_hidden == nullptr) {
            report_finding(program, module, {.path = &path, .as_type = false, .problem = NameProblem::Unexpanded});
        }

        added = (leaf.uses & Bare) != 0 ? 0 : added;
    } else if ((added & Called) != 0) {
        std::string subject = member ? "the member '" + name.name + "'" : "'" + name.name + "'";
        error(name.loc, macro_collision_message(subject, *macro_at(program, module, name.name), true));
    }

    if ((added & Untold) != 0) {
        warning(name.loc, "Cove cannot tell whether C expands the function-like macro '" + name.name + "' here: " +
                              "libclang's expansion of the macro call it is passed to does not show it (spec 2.4)");
    }
}
```

`CReader::macro_uses`, replacing `macro_expansions`:

```cpp
std::vector<uint8_t> CReader::macro_uses(const Module &module, const std::string &call,
                                         const std::vector<std::string> &names) {
    std::string question(EXPANSION_MACROS);

    for (size_t i = 0; i < names.size(); i++) {
        question += "#define " + expansion_alias(i) + "(...) " + std::string(CALLED) + " " + names[i] + "(__VA_ARGS__)\n";
    }

    // The call as printed, then once per name with only its alias kept.
    for (size_t i = 0; i <= names.size(); i++) {
        question += "#line 1\n_Static_assert(0, \"" + std::string(EXPANSION_TAG) + std::to_string(i) + " \" __cove_x((";
        question += spelled_aliases(call, names, i == 0 ? SIZE_MAX : i - 1) + ")));\n";
    }

    std::vector<std::string> expansions = ask(module, question, {}).expansions;
    expansions.resize(names.size() + 1);
    std::vector<uint8_t> uses;

    for (size_t i = 0; i < names.size(); i++) {
        uses.push_back(copy_uses(expansions[0], expansions[i + 1], expansion_alias(i), names[i]));
    }

    return uses;
}
```

---

## Ordered Implementation Steps

Work on top of `feature/macro-argument-callees`. Per the fold rule, the code changes fold into dcde3178 and the document changes into b3fc551c and 56281b56. The tests come first (step 1); watch them fail on the branch's build before the code changes.

1. **Tests, first.**
    - `git checkout 025860f3 -- tests/diagnostics/parenthesized_callees tests/diagnostics/member_macro_calls`. In `parenthesized_callees/expected.txt`, write the branch's Unexpanded text (`'X' names only a function-like macro, and C leaves it a name here, which nothing declares (spec 2.4)`) in place of `main`'s, as `names.cpp` keeps the branch's message (`string_pieces/expected.txt` already has it). In `parenthesized_callees/main.cove`, the header comment's last clause, `in another macro's argument it is left to that macro, but not in a call there.`, becomes `in a call inside another macro's argument too.`
    - Create `tests/diagnostics/macro_argument_names/` with `names.h`, `macros.cove`, `util.cove`, `main.cove` and `expected.txt`, holding every row of Expected Behaviour's three grids and its carried-over list. `names.h` holds every macro, function and struct of the branch's `parenthesized_callees/callees.h` and `member_macro_calls/calls.h` (`CAT`, `APPLY`, `ID` and `CNT` once). `macros.cove` is `import c "names.h";` and `export c "names.h";`. `util.cove` holds both branch `util.cove` functions, `twin` and `at`. `main.cove` imports `macros`, `util { twin, at }`, `std::ops` and `std::slice { Slice }`. It has no diagnostic that resolution or checking gives, since those stop printing. It has the header comment of the branch's `parenthesized_callees/main.cove`, rewritten to say that the call is asked as it prints, after checking.
    - Write `expected.txt` from the grids: each error or warning at the name's or member's column, with the texts of Expected Behaviour. The lines come in printing order: module by module, each module's header before its source, definitions in source order. The order is the printer's, so take it from a run, but every line's presence and text from the grids.
    - `tests/project/test_c_header_cache.sh`: in the branch's lines `cp -r …/diagnostics/parenthesized_callees callees`, replace `parenthesized_callees` by `macro_argument_names`.
    - Check: `make test ONLY='diagnostics/macro_argument_names'` fails on the branch's build at the rows the audit named (`APPLY(po?.twice, 3)`, `FA(TWICE, ps?.a ?? 0)`, `FA(halve, ps?.a ?? 0)`).

2. **Restore the parse-time and checker files.** `git checkout 025860f3 -- src/parse/parse_expr.cpp src/parse/parser.h src/parse/parser_internal.h src/sema/collect.cpp src/sema/collect.h src/sema/check_expr.cpp src/sema/check_internal.h`. Check: `git grep -n 'note_argument_uses\|printed_text\|printed_name\|printed_macro\|token_uses\|warn_untold\|local_or_member' src/` prints nothing.

3. **`src/parse/ast.h`.** Add `c_hidden` and `printing_settles` after `by_c_name` ([:157](src/parse/ast.h#L157)). Change `Expr::uses` ([:846](src/parse/ast.h#L846)) to its new doc comment and `= 0`. Add `is_expansion_call` after `designator_head` ([:979](src/parse/ast.h#L979)): `return call.preprocessor_split || (call.lhs->kind == ExprKind::Call && is_expansion_call(*call.lhs));`. Keep `MacroUse` ([:107](src/parse/ast.h#L107)). Check: `grep -n 'printing_settles\|c_hidden\|is_expansion_call' src/parse/ast.h` gives three declarations.

4. **`src/sema/resolve.cpp`.**
    - `git diff 2ce02bd0 dcde3178 -- src/sema/resolve.cpp | git apply -R`. This restores `_macro_argument`, the `std::exchange` lines, `resolve_value_name(expr->name, expr == _callee || _macro_argument)` and the doc comments.
    - In `resolve_call_arguments` ([:1694](src/sema/resolve.cpp#L1694)), the restored `std::exchange(_macro_argument, call->preprocessor_split)` becomes `std::exchange(_macro_argument, is_expansion_call(*call))`. `_macro_argument`'s doc comment becomes: `True in an argument of an expansion call (is_expansion_call), which stands where the macro puts it (spec 2.4).`
    - In `resolve_expr`, after the restored `resolve_value_name` call, add a comment and the statement: `// Printing tells how C uses a function-like macro's name an expansion call's argument holds (settle_expansion).` then `expr->name.printing_settles = _macro_argument && expr != _callee && expr->name.c_decl != nullptr && expr->name.c_decl->function_like;`.
    - In `bind_c_name` ([:763](src/sema/resolve.cpp#L763)), split the binding: `const CName *declared = declaration_in({c, &hidden}, name, as_type);`, `path.c_decl = macro != nullptr ? macro : declared;`, `path.c_hidden = macro != nullptr ? declared : nullptr;`.
    - In `check_bound`'s in-file branch ([:910](src/sema/resolve.cpp#L910)), the same: `const CName *named = names.contains(name) ? &names.at(name) : nullptr;`, `declared = macro != nullptr ? macro : named;`, and `path.c_hidden = macro != nullptr ? named : nullptr;`.
    - Update `bind_c_name`'s doc comment: a function-like macro's binding also records the declaration it hides (`NamePath::c_hidden`).
    - Check: `make PROFILE=release` builds once steps 5 to 8 are done.

5. **`src/sema/c_headers.cpp` and `c_headers.h`.** Move `CALLED` and `copy_uses` (with its doc comment) from the branch's `parse_expr.cpp` (lines 557 to 594 at ab90a4ed, `git show ab90a4ed:src/parse/parse_expr.cpp`) into the anonymous namespace before `CReader::macro_roles`. Add `expansion_alias`, `spelled_aliases` and `CReader::macro_uses` as in Internal Structure. `spelled_aliases` replaces each `expansion_alias(i)` but `kept` with `names[i]`; `__cove_name_1__` is not a substring of `__cove_name_10__`, so plain `find` and `replace` are exact. Delete `macro_expansions` and its declaration ([c_headers.h:432](src/sema/c_headers.h#L432)). Its doc comment moves to `macro_uses`, rewritten: the call as the backend prints it, the aliases, one question, and `copy_uses`. Update the three constants' doc comments ([c_headers.cpp:99](src/sema/c_headers.cpp#L99) to 110) and `MacroAnswer::expansions`' ([c_headers.h:339](src/sema/c_headers.h#L339)) to name `macro_uses`. Check: `git grep -n macro_expansions src/` prints nothing.

6. **`src/sema/names.cpp` and `names.h`.** Add `settle_expansion` as in Internal Structure, after `report_names`, with its declaration and doc comment in `names.h`. It calls the file-local `report_finding` ([names.cpp:195](src/sema/names.cpp#L195)) and `macro_at` (include `sema/c_headers.h` if it is missing).

7. **The backend.**
    - `src/backend/instances.h`: forward-declare `struct Program;`, then add `ExpansionLeaf`, `Expansion` and the three fields after `in_macro_argument` ([:74](src/backend/instances.h#L74)).
    - `src/backend/emit_c.cpp`: after `Instances instances(…);` ([:1564](src/backend/emit_c.cpp#L1564)), `instances.program = &program;`.
    - `src/backend/c_printer.cpp`: include `sema/c_headers.h` and `sema/names.h`. Rename the current `call_text` to `call_body_text`, declare it in the file-local namespace, and add the `callee` exchange around `std::string callee = …` ([:678](src/backend/c_printer.cpp#L678)). Add `leaf_text`, `settled_text` and the new `call_text` with their doc comments, and the two leaf sites, as in Internal Structure. `call_text`'s doc comment keeps the current one and adds a sentence: the outermost expansion call prints its leaves as aliases, asks how C uses each and spells them back (spec 2.4).
    - Check: `make PROFILE=release` and `make lint` pass.

8. **`src/sema/index.cpp`.** At [:1620](src/sema/index.cpp#L1620), `if (expr.kind == ExprKind::Name)` becomes `if (expr.kind == ExprKind::Name && (!expr.name.printing_settles || (expr.uses & (Called | Bare)) != 0))`, with the comment `// A name printing has not settled names nothing the index can tell (settle_expansion).`.

9. **`src/main.cpp`, `generate_c`** ([:757](src/main.cpp#L757)). After `ok = ok && cove::error_count() == 0;`, add `ok = ok && cove::emit_program(program, check_only ? "" : c_dir, c_files);` with the comment `// Printing settles how C uses the function-like macros' names in macro calls' arguments, which the imports' judgement and the index read (spec 2.4).` The `return` becomes `return done(ok);`. Update `generate_c`'s doc comment: print, then find the unused imports, then the index. Check: `cove check` on `tests/diagnostics/macro_argument_names/main.cove` prints the grid's lines, and with `--index` prints the index after them.

10. **Spec 2.4** (`docs/spec/2-modules.md`).
    - Line 129, the macro-argument item: replace `which Cove asks libclang for` by `which Cove asks libclang for, about the call as the generated C prints it after type checking, so with what '?.', '??', an operator trait's operator, 's[i]', a method call and named or default arguments become there`, with backticks around each form. Add, after the item's examples: `So 'APPLY(po?.twice, 3)' leaves the member a name, as the generated C puts ':' after it, and 'FA(TWICE, ps?.a ?? 0)' with '#define FA(f, a) ((void)(a), f a)' calls 'TWICE', as the generated C puts '(' after it.`, again with backticks. Then add: `Cove tells this as it prints the program, once the program has no other error, and for a generic function in each copy it prints.`
    - Line 150: the sentence `It also counts at a local or parameter passed to another macro whose expansion puts '(' after it (above)` stays, as `above` now describes the printed call.
    - Check: `python3 tools/docs/prose_check.py docs/spec/2-modules.md` names no sentence of these lines among the longest.

11. **`docs/rationale/checked-macro-calls.md`.**
    - Line 49: `It stringizes the call, as the generated C prints it` becomes `It stringizes the call as the backend prints it, after type checking`.
    - Line 55, **Cost.**: `A call whose arguments hold a function-like macro's name asks one more question` gains `, once per printed copy of it, cached by its text`.
    - **Not chosen.**: add `- Asking while parsing, with the call spelled as the parser expects the backend to print it: the backend rewrites a value argument by its types after checking, so 'FA(TWICE, ps?.a ?? 0)' was a false error and 'FA(halve, ps?.a ?? 0)' with a local 'halve' passed (2026-12-23).` and `- Defining '__COUNTER__' as 0 in the question: a value pasted into a name could change what C calls (2026-12-23).`, both with backticks.

12. **`ARCHITECTURE.md`.**
    - Item 2 (line 6): delete the three sentences starting `Before it parses them, \`note_argument_uses\``, `` `printed_text` spells the call`` and `` `parse_primary` and a member's parse set `Expr::uses` ``.
    - Item 3 (line 7), the sentence starting `` `bind_c_name` binds a name the module sees as a macro``: replace `the name's \`Expr::uses\`, item 2, holding no \`Bare\`` by `` the callee, or a name in an expansion call's argument (`Resolver::_macro_argument`, `is_expansion_call`)``. After `(`drop_macros`, item 6, `declaration_in`)`, add `; such a binding records the declaration the macro hides (`NamePath::c_hidden`), and a name in an expansion call's argument bound to a function-like macro, not the callee, gets `NamePath::printing_settles`, which printing settles (item 5)`.
    - Item 4 (line 8): delete the sentence starting `` `used_name_type` reports a local or parameter``.
    - Item 5 (line 9): add a sentence. `call_text` prints the outermost expansion call (`is_expansion_call`) with each leaf as an alias, a name or member a function-like macro of its module's C file spells that is not the callee (`leaf_text`, `Instances::expansion`, `Instances::callee`); the module is the one whose file holds the call. `settled_text` then asks `CReader::macro_uses` (item 6) about the printed text and settles each leaf (`settle_expansion`). That function rebinds a `printing_settles` name C leaves a name to `NamePath::c_hidden`, or gives the Unexpanded error; it reports a local or member C calls, and warns where the answer is `Untold`, `Expr::uses` collecting every printing's bits so that only new ones act.
    - Item 6 (line 10), the sentence starting `A macro call's expansion is a question too, \`CReader::macro_expansions\``: rename it to `CReader::macro_uses`. Say that it takes the printed call with aliases `__cove_name_<i>__` (`expansion_alias`, `spelled_aliases`), defines each as `__cove_called__` and the name's call, and reads each name's copies with `copy_uses`.
    - Item 7 (line 11), the sentence starting `` `generate_c` runs the stages in order``: `then find unused imports and print the C` becomes `then print the C, which settles the names in macro calls' arguments, then find unused imports and write the index`.

13. **`.agents/ssot`.**
    - `checked-names.md`, Decisions, the paragraph of 2026-12-23 (line 26): add `The user's decision of 2026-12-23, after the final audit round found the parser's spelling of the call wrong where the backend rewrites an argument by its types: the question is asked after checking, from the backend's printing of the call (plans/implemented/macro-expansion-after-checking.md).`, with backticks around the path.
    - Plan choices, the callee bullet (line 41): replace the clause from `in another function-like macro's argument it expands` to the end of the clause about `printed_text` by `in an expansion call's argument, resolution binds it to the macro and records the declaration it hides (NamePath::c_hidden), and printing asks libclang about the call it prints (CReader::macro_uses) and settles the name, its binding and diagnostics in one place (settle_expansion), Bare winning across copies`, with code backticks.
    - Known gaps: keep the two of lines 48 and 49.
    - `macro-calls.md`, the Roles bullet (line 34): its last sentence becomes `A call whose arguments hold a function-like macro's name asks, as the backend prints it, for its expansion and once per such name with an alias that marks each call of it, stringized in a failing '_Static_assert' whose message libclang reports (plans/implemented/macro-expansion-after-checking.md).`, with backticks.
    - `c-headers.md`, the Macro collisions bullet (line 28): `(\`Expr::uses\`)` becomes `` (`settle_expansion`, as the backend prints the call) ``.
    - `README.md`, the Checked names line: `which the preprocessor gives` becomes `which the preprocessor gives for the call as printed`.

14. **Verification**, as below, then fold per the fold rule.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify (restore to 025860f3) | `src/parse/parse_expr.cpp` |
| Modify (restore to 025860f3) | `src/parse/parser.h` |
| Modify (restore to 025860f3) | `src/parse/parser_internal.h` |
| Modify (restore to 025860f3) | `src/sema/collect.cpp` |
| Modify (restore to 025860f3) | `src/sema/collect.h` |
| Modify (restore to 025860f3) | `src/sema/check_expr.cpp` |
| Modify (restore to 025860f3) | `src/sema/check_internal.h` |
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/names.cpp` |
| Modify | `src/sema/names.h` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/main.cpp` |
| Modify (restore to 025860f3, keep the new Unexpanded text) | `tests/diagnostics/parenthesized_callees/*` |
| Modify (restore to 025860f3) | `tests/diagnostics/member_macro_calls/*` |
| Create | `tests/diagnostics/macro_argument_names/names.h` |
| Create | `tests/diagnostics/macro_argument_names/macros.cove` |
| Create | `tests/diagnostics/macro_argument_names/util.cove` |
| Create | `tests/diagnostics/macro_argument_names/main.cove` |
| Create | `tests/diagnostics/macro_argument_names/expected.txt` |
| Modify | `tests/project/test_c_header_cache.sh` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/rationale/checked-macro-calls.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/checked-names.md` |
| Modify | `.agents/ssot/macro-calls.md` |
| Modify | `.agents/ssot/c-headers.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

Every row is in `tests/diagnostics/macro_argument_names` unless marked otherwise; the test is the grid. The texts:

- **U**: error `'<n>' names only a function-like macro, and C leaves it a name here, which nothing declares (spec 2.4)`.
- **L**: error `'<n>' is called here, but 'names.h' defines it as a function-like macro, which the C preprocessor expands at this call (spec 2.4)`.
- **M**: error `the member '<n>' is called here, but 'names.h' defines it as a function-like macro, which the C preprocessor expands at this call (spec 2.4)`.
- **W**: warning `Cove cannot tell whether C expands the function-like macro '<n>' here: libclang's expansion of the macro call it is passed to does not show it (spec 2.4)`.
- **ok**: no diagnostic. For a C name that hides a function, `(m)` means it binds the macro and `(f)` the function.

The rows' names are: `TWICE`, macro only; `macros::TWICE`; `halve` as a local, a parameter `int (*halve)(int)`; the member `po->twice` of `struct ops *po`; `(TWICE)`; `ID(TWICE)`, inside a nested macro call; and `halve` as a C name, a function that a macro hides.

**Grid 1: the name stands alone; another argument the backend rewrites decides.** `FA(<name>, <kind>)` with `#define FA(f, a) ((void)(a), f a)`: C calls the name when the printed `<kind>` starts with `(`.

| Name | `&ps?.a` (`?.`), prints `(…` | `ps?.a ?? 0` (`??`), `(…` | `v < w` (`ops::Ord` on `struct V`), `(…` | `s[i]`, `std__slice__…_at(…)[0]` | `p.get()`, `main__P__get(&p)` | `g(.y = 1)`, `main__g(7, 1)` | `3` | `(3)` |
|---|---|---|---|---|---|---|---|---|
| `TWICE` | ok | ok | ok | U | U | U | U | ok |
| `macros::TWICE` | ok | ok | ok | U | U | U | U | ok |
| local `halve` | L | L | L | ok | ok | ok | ok | L |
| `po->twice` | M | M | M | ok | ok | ok | ok | M |
| `(TWICE)` | U | U | U | U | U | U | U | U |
| `ID(TWICE)` | ok | ok | ok | U | U | U | U | ok |
| C name `halve` | ok (m) | ok (m) | ok (m) | not in the test[^c-rejects] | — | — | — | ok (m) |

**Grid 2: the name stands inside the argument the backend rewrites.** `APPLY(<arg>, 3)` with `#define APPLY(f, x) f(x)`; `fp` is `int (*)(int)`.

| Name | in `??`: `fp ?? <name>`, prints `((t = fp) ? t : <name>)(3)` | in `?.`: `po?.twice`, prints `(… ? t->twice : nullptr)(3)` | plain `<name>` |
|---|---|---|---|
| `TWICE` | U | — | ok |
| `macros::TWICE` | U | — | ok |
| local `halve` | ok | — | L |
| member | ok (`fp ?? po->twice`) | ok (the audit's false member error is gone) | M (`po->twice`) |
| `(TWICE)` | U | — | U |
| `ID(TWICE)` | U | — | ok |
| C name `halve` | ok (f) | — | ok (m) |

In an operator trait's operands, `s[i]`'s slice and index, a method call's arguments and named or default arguments, the printed name stands inside a call's parentheses, so `,` or `)` follows it. It stays a name, as written. One row stands for them: `APPLY(pick(.f = halve), 4)` with a local `halve`, `typedef int (*Fn)(int);` and `Fn pick(Fn g = nullptr, Fn f = nullptr)` returning `f`, which prints `main__pick(nullptr, halve)(4)`: ok.

**Grid 3: the expansion outcomes.**

| Name | Called: `APPLY(n, 3)` | bare: `ID(n)` | both: `BOTH(n)` | cannot tell: `CNT(n, 3)` | dropped: `DROP(n)` |
|---|---|---|---|---|---|
| `TWICE` | ok | U | U | W | ok |
| `macros::TWICE` | ok | U | U | W | ok |
| local `halve` | L | ok | L | W | ok |
| `po->twice` | M | ok | M | W | ok |
| C name `halve` | ok (m) | ok (f) | ok (f) | W | ok |

**Generic copies.** `int first<T: ops::Ord>(T a, T b) { return FA(TWICE, a < b); }`, called with two `struct V` and with two `int`, gives U once: the `int` copy prints `TWICE a < b`. The `V` copy prints `TWICE (…compare(&a, &b) < 0)` and calls it. Any warning the checker already gives for an argument whose type depends on `T` stays as it is. `int unused<T>(T a) { return ID(TWICE); }`, never called, gives nothing, as no C of it exists.

**Carried over** from the branch's tests, with the branch's results: `FWD(TWICE, 3)`, `ID(TWICE)(3)`, `APPLY(4 + TWICE, 3)`, `APPLY(ID(TWICE), 3)`, `int (*v)(int) = ID(halve);` (f), `APPLY(CALL3, TWICE)`, `APPLY(ID, TWICE)(3)`, `APPLY(DROP, TWICE)`, `APPLY(APPLY(ID, TWICE), 3)`, `AP2(ID, TWICE)`, `JOIN(TWICE, (3))`, `JOIN(ID(TWICE), (3))`, `APPLY(CALL3, ID(TWICE))`, `JOIN(TWICE, PAREN3)`, `JOIN(TWICE, ID((3)))`, `ID(APPLY)(TWICE, 3)`, `APPLY(choose, 1)`, `APPLY(twin, 2)`, `AT(TWICE, 3)` and `G0()(TWICE, 3)` are ok. `ID(ID(TWICE))`, `(ID(TWICE))(3)`, `JOIN(TWICE, 3)`, `APPLY(APPLY, 3)`, `TWO(DROPN, (DROPN))` (at the second `DROPN`), `SUM3(1'000, TWICE, 'a')`, `CAT(TWICE, )`, `macros::ID(macros::TWICE)`, `FA(TWICE, twin(3))` and `APPLY(SELFC, 3)` are U. `JOIN(TWICE, LP)` and `PX(TWICE)` are W. With locals: `APPLY(CALL3, halve)`, `JOIN(halve, PAREN3)`, `ID(APPLY)(halve, 4)`, `APPLY(SELF, 3)`, `APPLY(twin, 2)`, `J2(NONE, (1))` and `APPLY(choose, 1)` are L, and `APPLY(SELFC, 3)` is W. Members: `ID(o.twice)(4)` and `APPLY(po->isdig, 3)` are M, `ID(o.twice)` is ok, and `APPLY(q.at, 1)` is M, with `util`'s Cove `at` beside it changing nothing. `CNT(o.twice, 1)` and `APPLY(so.SELFT, 3)` are W.

**Unchanged rows, in other tests:** `(TWICE)(3)`, `TWICE;`, `ID(use(TWICE))` and the other rows of `main`'s `parenthesized_callees` keep their resolution-time diagnostics; `main`'s `member_macro_calls` keeps its member-call errors.

**Index (manual, `cove check --index`):** in the test program, `halve` in `int (*v)(int) = ID(halve);` has a `use` line to the function, and `halve` in `APPLY(halve, 4)` (a C name) one to the macro. Once a type error is added elsewhere, neither has a `use` line, and the other names keep theirs.

**Run (manual):** a scratch program over `names.h` that prints, with `io::printf`, `FA(TWICE, ps?.a ?? 0)` with `ps->a` 3, `APPLY(fp ?? halve, 8)` with `fp` null, `APPLY(TWICE, 3)`, `ID(APPLY)(TWICE, 3)` and `first(v, w)` for `struct V` values with `x` 1 and 2 runs under `cove run` and prints `6 4 6 6 2`.

---

## Verification

- `make test ONLY='diagnostics/macro_argument_names diagnostics/parenthesized_callees diagnostics/member_macro_calls diagnostics/string_pieces'` passes.
- Targeted checks: `make test ONLY='diagnostics/* errors/* run/* project/test_vscode project/test_c_header_cache project/test_index std?debug'`. `std debug` covers std's and glibc's macro calls; `assert(major >= 1 && minor >= 0)` with `sys/sysmacros.h` and locals `major` and `minor` must check clean, as on the branch.
- `make lint` passes, and the docs site's strict build (`make test ONLY=site`).
- The two manual checks of Expected Behaviour.
- Grep: `git grep -n 'Expr::uses\|\.uses\b' src/` shows only `ast.h`, `names.cpp` (`settle_expansion`) and `index.cpp`; `git grep -n 'macro_expansions\|printed_text\|note_argument_uses' src/ ARCHITECTURE.md .agents/` prints nothing.
- Size, against the branch tip: `git diff ab90a4ed -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 170. The same with `'^-[^-]'` and `'^-\s*(…)'` prints at least 145, and `git diff ab90a4ed -- src/ | grep -c '^+[^+]'` at most 290. After folding, `git diff 2ce02bd0 <feature commit> -- src/` counts at most 195 added code lines. `git diff --stat ab90a4ed -- lib/ editors/` prints nothing.
- Before calling the stack done: one full `make test` through the guard, and `make test-checked` once on the stack's tip, as CLAUDE.md says for a stack that changes `src/`.

---

## Documentation Impact

Spec 2.4 (step 10), `docs/rationale/checked-macro-calls.md` (step 11), `ARCHITECTURE.md` items 2 to 7 (step 12), `.agents/ssot` (step 13). Unchanged: the README's feature list, `docs/tour.md` and `docs/from-c.md`, which do not describe names in macro arguments; `docs/std/` and `docs/api/`, as `lib/` does not change.

---

## Potential Challenges

- **A leaf printed as the callee.** `expands_as_macro` reads the printed callee's last name. The `callee` exchange must wrap the whole `std::string callee = …` statement, or a callee printed as an alias stops forward marks.
- **The marks.** The question gets `without_marks(text)`. The returned text keeps its marks, and `spelled_aliases` must run on it, not on the unmarked copy.
- **Files written before the import warning.** `emit_program` now writes the C before `-Werror` counts the unused-import warnings. A build that then fails has written correct C, which the next build rewrites only if it changed.
- **A diagnostic per printing.** Errors repeat at one place only through `g_reported`; warnings do not, which is why `settle_expansion` acts only on new bits. Do not drop that.
- **`report_finding` is file-local** in `names.cpp`; `settle_expansion` must sit in the same file, inside `namespace cove` and after the anonymous namespace.
- **The test must have no resolution or checking error:** one stops printing, and every grid row would then be missing.

---

## Critical Files

- [src/backend/c_printer.cpp:667](src/backend/c_printer.cpp#L667) `call_text`, [:632](src/backend/c_printer.cpp#L632) `expands_as_macro`, [:519](src/backend/c_printer.cpp#L519) `member_text`, [:1311](src/backend/c_printer.cpp#L1311) `unconverted_text`: the precedent.
- [src/backend/emit_c.cpp:1563](src/backend/emit_c.cpp#L1563) `emit_program`, [:721](src/backend/emit_c.cpp#L721) `guarded`.
- [src/backend/instances.h:51](src/backend/instances.h#L51) `Instances`.
- `git show ab90a4ed:src/parse/parse_expr.cpp`, lines 556 to 694: `copy_uses` and the question code this plan moves or deletes.
- [src/sema/c_headers.cpp:4890](src/sema/c_headers.cpp#L4890) `macro_expansions`, and `read_answer`'s expansion reading ([:4262](src/sema/c_headers.cpp#L4262)).
- [src/sema/resolve.cpp:736](src/sema/resolve.cpp#L736) `bind_c_name`, [:881](src/sema/resolve.cpp#L881) `check_bound`, [:1620](src/sema/resolve.cpp#L1620) `resolve_expr`, [:1694](src/sema/resolve.cpp#L1694) `resolve_call_arguments`.
- [src/sema/names.cpp:195](src/sema/names.cpp#L195) `report_finding`, [:314](src/sema/names.cpp#L314) `macro_collision_message`.
- [src/main.cpp:672](src/main.cpp#L672) `generate_c`.
- `plans/in-progress/macro-argument-callees.md` on the branch, Implementation Notes: every round's scenario, each a row above.

---

## Non-Goals

- **A call through an object-like macro naming a function-like one,** `AP(TWICE, 3)` with `#define AP APPLY`: the false Unexpanded error stays, a known gap by the user's decision of 2026-12-23 (`checked-names.md`).
- **`__COUNTER__`:** a macro that expands it keeps the cannot-tell warning ([^counter]).
- **A program with errors:** these diagnostics come once it has no other error, and the index gives no definition for an unsettled name meanwhile ([^printing-errors]).
- **A generic function no copy prints:** no C of it exists, so nothing is asked or reported; its such names have no index definition.
- **Names inside a macro's replacement text** stay C's (checked-names.md's first known gap); a builtin in a macro argument keeps its known gap and `Checker::_macro_argument`.

---

## Notes

[^budget]: Estimated from the steps. Deleted code lines against ab90a4ed: `parse_expr.cpp` 89, `parser.h` 4, `parser_internal.h` 5, `collect.cpp`/`.h` 21, `check_expr.cpp` 16, `check_internal.h` 1, `macro_expansions` about 8, and resolver lines about 2, so about 146. Added code lines: about 50 in `c_headers.cpp`, of which 22 are `copy_uses` moved; about 40 in the backend; about 22 in `settle_expansion`; about 10 in the resolver; about 7 in `ast.h`; about 5 restored in `call_type`; about 8 in `main.cpp`; 2 in the index. That is about 160 added, so net about +14. The 178 lines the user approved were for the parse-time design. This design keeps that design's question and reading, and adds the printer's leaves and the one settling function.

[^unit-boundary]: In `src/backend/c_printer.cpp`, the only text printed as `<expression>(` is `call_text`'s callee followed by its `(` ([:713](src/backend/c_printer.cpp#L713)); every other `+ "("` opens a parenthesis of its own text (searched with `grep -n '+ "("' src/backend/c_printer.cpp`). A call whose callee is an expansion call is an expansion call itself, so its arguments are inside the question. A callee in parentheses, `(ID(f))(3)`, ends in `)`, which no expansion crosses.

[^binding-before-answer]: The binding changes no type that the answer would change. A macro call's type comes from libclang's question of the call with a C name written as is (`question_argument`, [src/sema/check_macros.cpp:114](src/sema/check_macros.cpp#L114)), so `int (*f)(int) = ID(isalpha)` is typed by C itself whatever the name binds. A name inside a larger argument, as `4 + TWICE`, is typed as the macro, the unknown type `main` gave it, and C, not that type, decides the call's type. The printing of the name is its C spelling either way. What depends on the answer is only the binding the index and the import check read, and the diagnostics, and printing settles both. Binding to the hidden declaration first was rejected: `NotVisible` findings, the unseen-paste and unknown-definition warnings and `report_names` all already handle the macro binding, as on `main`.

[^context]: `guarded` defines, around text printed outside its module's file, the macros of the names it spells as its module has them, so that it "means in every translation unit what its module's checks checked". The question therefore uses the module whose source holds the call. A default argument printed into the call comes from another module's declaration, but its text is part of the calling module's piece, so the calling module is still the right one. The checker's other macro questions already use the declaring module.

[^counter]: The audit proposed `#define __COUNTER__ 0` in the question (clang accepts it with `-Wbuiltin-macro-redefined`). It would make the real call and each aliased call expand alike. But the real compile's counter value differs, and a macro may paste that value into a name, as `CAT(SEL, __COUNTER__)(f)`. The pasted name may be another function-like macro, which changes whether C calls `f`. So the answer would be confident and could be wrong. The cannot-tell warning stays exact.

[^printing-errors]: The printer runs only on a program with no error, as for every error printing finds today (`cove check` calls `emit_program` with an empty directory only when `ok`). Printing a program with type errors is not safe: the printer reads types and methods the checker sets only on success. So these diagnostics come after the others are fixed, as the C compiler's do. That is the consequence of asking about the printed C, which the user chose.

[^c-rejects]: `FA(halve, s[i])` expands to `halve std__slice__…`, which C rejects as a syntax error, whatever the name binds. Cove binds the function there, and the call's type question reports libclang's error, as it does for any such macro call. The grid leaves these cells out so that the test holds only this plan's diagnostics.

---

## Implementation Notes

- **The planner's questions (2026-12-23).** (1) These diagnostics now come only for a program with no other error, and never for a generic function no copy prints; as the plan's Non-Goals say, a name printing has not settled has no `use` line in the editor index, so hover, go to definition and `cove query refs` show nothing for it meanwhile; after audit round 1 that holds only for a name whose macro hides a declaration (below). Decided as recommended, then accepted by the user (user decision, 2026-12-23). (2) The folded feature commit could add up to about 195 code lines over the scanner commit; the user then raised the budget for the member fix below to about 182 added code lines and a net of about +29 against ab90a4ed, and for its root fix to about 206 and +53, about 231 for the feature commit over the scanner's (user decisions, 2026-12-23). (3) A member C calls on this path gets the plain collision message, without the "put it in parentheses" fix text: decided as recommended, pending the user's review. `checked-names.md` records (1), with the index, the budget and (3).
- **A member's own errors, settled by printing (user decisions, 2026-12-23).** With `member_type` restored to main's, the checker first looked `q.at` in `APPLY(q.at, 1)` up as not called, before printing tells how C uses it, and reported `'struct pt' has no member named 'at'`, a checking error even where C calls the member, whose error is the member call. The first implementation moved the row to `member_macro_calls` and recorded a known gap; the user asked for the fix the round 1 reviewer proposed, which keeps the missing member's error for printing. Writing it showed the same wrong cause for every other error of such a member: `APPLY(n.at, 2)` with an `int n` is `'.at' needs a struct or union`, and `APPLY(p.twice, 3)` with a Cove method `P::twice` is `'twice' is a method of 'struct P'; call it`, while C calls both, so the member-call error is right; a build of the narrow fix (185 added code lines, net +26) gave both wrongly. The user then chose the root fix and raised the budget. Rule changed: for a member in an argument of an expansion call as written, at any depth, outside type arguments (`Expr::in_expansion`, which the resolver's walk sets, `Resolver::_in_expansion` and `_type_arguments`, after audit rounds 4 and 5), that a function-like macro of the module's C file spells (`macro_at`, `leaf_text`'s own test), `check_expr` checks the member's object first, then holds each error and warning of checking the member at its own text, from its `.` to its name, with their notes, in the member's entry of `Program::postponed_members` (`postpone_diagnostics` with a `Postponement`, `src/support/diag.cpp`: `error`, `warning` and `note` append to the entry, and count nothing, what they report there; named `Expr::held`, `hold_diagnostics` and `Program::held_members` until the advisory batch below); what a declaration checked meanwhile reports, at its own place, is reported as anywhere. After printing, `emit_program` reports them (after audit round 5) unless printing found C calls the member and never leaves it: where it has `Called`, the member-call error, which `settle_expansion` gives, stands for them; both for `BOTH(pp->at)`; an `Untold` answer gives the cannot-tell warning alone; a member C drops, as in `DROP(q.at)`, has the role `Other` and is never checked. Readers: a called member never reaches `check_expr` (call checking calls `find_member` itself); `leaf_text` asks the members printed inside an expansion call, and what it never asks, a member printed elsewhere or not at all, C cannot call, so its held diagnostics are reported after printing like those of a member C leaves; members in type arguments are never marked (after audit round 5); the object's diagnostics are never held, as `find_member`'s own check of the object then finds its type kept; nothing is counted while held, so printing runs; a member whose lookup failed has the unknown type with no reason, so nothing warns about it later; the index records no field for it. A program with another error reports nothing of a held member, as question (1) says; a generic function no copy prints reports its held members' diagnostics, as printing never asks about them. The rows are in `macro_argument_names`: `APPLY(q.at, 1)`, `APPLY(n.at, 2)` and `APPLY(p.twice, 3)` are the member-call error, `ID(q.at)` the missing member, `ID(n.at)` the error that `.at` needs a struct or union, `ID(p.twice)` the error that the method must be called, `BOTH(pp->at)` both errors and `DROP(q.at)` nothing; every other line is unchanged, and the method `twice` is in an `impl P` block of its own after the other rows so that `test_index.sh`'s lines stay. `member_macro_calls` is main's again, the known gap is gone, and spec 2.4 gives `APPLY(q.at, 1)` again, with `ID(q.at)` checked as anywhere else. Test-first: the rows ran on the earlier build and gave checking errors, which stopped printing.
- **`Instances::callee` is `Instances::printing_callee`:** the plan's name shadows `Instances::called_functions`' parameter `callee`, which `-Wshadow -Werror` rejects. `Expansion`'s designated initializer names `.leaves = {}` for `-Wmissing-designated-field-initializers`.
- **`call_text`'s doc comment** stays on `call_text`, with the plan's added sentence; `call_body_text` gets a one-line comment that points to it. `CALLED` moved next to the other expansion constants at the top of `c_headers.cpp`, and `copy_uses` into the anonymous namespace before `CReader::macro_roles`.
- **`TWO(DROPN, (DROPN))`** is the Unexpanded error at the first `DROPN`, as on the branch, not at the second, as the plan's carried-over list says: the expansion is `DROPN (DROPN) + DROPN`, whose last token is the first argument's copy, left a name, while the second argument is the dropped argument of the call. The branch's `STR(TWICE)` row is not in the plan's list and was left out.
- **ARCHITECTURE.md item 4:** besides deleting the checker's readers, the sentence on `call_type` is main's again, as `call_type` reports a called local again.
- **Test-first.** `tests/diagnostics/macro_argument_names` was written from the grids before the code and run on the branch's build (ab90a4ed): it gave the audit's rows wrong, among them the false member error at `APPLY(po?.twice, 3)`, no error at `FA(halve, ps?.a ?? 0)` with a local `halve`, and the member error at `FA(po->twice, (3))` with no error for `FA(po->twice, &ps?.a)`. On the new build each line of the run matched its grid cell; `expected.txt` holds that run, in printing order, with the generic copy's error last.
- **Verification.** `make test ONLY='diagnostics/* errors/* run/* project/test_vscode project/test_c_header_cache project/test_index std?debug'` passes (526 checks, again after audit round 1's fixes; with `docs/*`, 634 checks after the hold and again after audit rounds 4 and 5's fixes), as do `make lint` and the docs site's strict build. `assert(major >= 1 && minor >= 0)` with `sys/sysmacros.h` and locals `major` and `minor` checks clean. The plan's scratch program prints `6 4 6 6 2` under `cove run`. In `cove check --index` of the test, `halve` in `int (*v)(int) = ID(halve);` and in `ID(halve)` has a `use` line to the function and in `APPLY(halve, 3)` one to the macro; with a type error added, those three have none, and the callees keep theirs.
- **Size.** Against ab90a4ed, `src/` adds 248 code lines and deletes 155 (net +93), 381 non-blank lines added in all. The user accepted about 225 added code lines and a net of +71, 250 for the feature commit (user decision, 2026-12-23), which audit rounds 4 and 5's fixes had reached from the budget of about 206 and +53; the second audit loop's fixes added 14 more, 11 in its round 1 and 3 in its round 2, and the advisory batch 2, 241 in all, of which the user accepted about 246 with the `#line` fix (user decision, 2026-12-23: "yes, accept 246, do the #line fix"), which added 7. The folded feature commit adds 272 code lines over the scanner commit 2ce02bd0, 411 non-blank in all, and deletes 11. Before audit round 1's fixes it added 165 and 190, after them 192 and 285; the hold added 39, round 4's fix 11 and round 5's 8. `lib/` and `editors/` gain no line.
- **Audit round 1, fixed.** Each fix with the rule it changes and its readers:
    - **B1, no automated test of the rebinding, the index lines or acting once.** Tests first: `test_index.sh` now runs `cove check --index` over `macro_argument_names` and asserts that `halve` in `ID(halve)` and `BOTH(halve)` names the function, in `APPLY(halve, 3)` the macro, in `CNT(halve, 3)` nothing, and that with an undeclared name added elsewhere, which stops printing, the first three have no `use` line; with `settle_expansion`'s rebinding line removed, the check failed, as predicted. `macro_argument_names` gains `copies<T>`, a generic with two printed copies, and the `inline` function `printed_twice`, printed into the header and the source, each with a cannot-tell warning and a local's collision error; with the "only new bits act" rule removed, both warnings came twice (the errors once, by `g_reported`).
    - **B2, the index went silent for every unsettled name.** Rule changed: a `printing_settles` name printing has not settled gets a `use` line where its macro hides no declaration (`NamePath::c_hidden` null), as the name as written can then name only the macro; one whose macro hides a declaration still gets none, as the index cannot tell which it names. The reader is `index.cpp`'s name loop alone (the index feeds hover, definition and `cove query`); a settled name keeps its rule, and with no hidden declaration a Bare settlement sets `c_decl` null, which records nothing. `test_index.sh` asserts that `TWICE` in `APPLY(TWICE, 3)` keeps its `use` line to the macro after a type error. The remaining silence, for a name that hides a declaration in a program with an error elsewhere or in a generic function no copy prints, is put to the user with question (1).
    - **B3, `APPLY(q.at, 1)` names the struct's missing member where C calls the member:** left for the user's decision, who asked for the reviewer's fix (above). The reviewer's fix shape: in an expansion call's argument, the checker leaves a member a function-like macro spells and the struct lacks untyped, marked for printing, and `settle_expansion` reports the member-call error for Called or the missing member for Bare, about 10 to 15 code lines, past the plan's budget of 170 added code lines.
- **Audit round 2 (follow-up), fixed.** B2 closed, B3 found honestly recorded and put to the user; B1 partial: the two negative index assertions were written `! grep …`, which `bash -e` never stops on, so neither could fail. They are now `if grep …; then exit 1; fi`, the form `test_settings.sh` and `test_watch.sh` use; each was run on a text holding the line it forbids and exited 1. Rule restored: every assertion of the new index section can fail. The reviewer counted 12 more `! grep` lines in `tests/project/*.sh` that predate this branch (`test_typedef_statics.sh`, `test_debug_info.sh`, `test_unseen_c.sh`, `test_cpu_copies.sh` and others), each inert unless it is its script's last command; they are outside this plan and left for the user, with the reviewer's root fix, a `lacks` helper in `tests/project/lib.sh` used at every such place.
- **Audit round 3 (final): no BLOCKING finding.** Every earlier finding is closed, or recorded for the user. Not changed (ADVISORY, left for the user): `settle_expansion` looks the macro up again by the Cove name and dereferences it unchecked, where carrying `leaf_text`'s `CName` in `ExpansionLeaf` would make one source; a mocked C function in a test build prints as its hook and is never settled; `Instances::program` is set after construction; three new lines pass 120 columns and a double blank line follows `EXPANSION_TAG`; a diagnostic in a generic body does not name the copy it comes from; the rationale still says "token" for the alias's place; the silent path where no module's file holds the call, which no input reaches.
- **Audit round 4 (follow-up, on the held member diagnostics), fixed.** Round 1's B3 was ruled CLOSED, with `APPLY(n.at, 2)`, `APPLY(p.twice, 3)` and their `ID` forms. Two findings:
    - **B1, the hold followed the checker's call stack, not the call's text.** `Checker::_in_expansion` was set while an expansion call was checked, so a declaration checked lazily meanwhile, a C23 `auto` global, a parameter's `typeof`, an enumerator, an array designator, had its macro-spelled members held; printing never asks them, as they print elsewhere, so their errors were lost and `cove check` passed a program clang then rejected. The same dynamic scope let the hold take what a declaration checked during a held member's lookup reported, as the fields of a struct the lookup builds. The reviewer proposed swapping the state in `decl_type`; `fields_of` and `decide_enum` enter other declarations too, so the root is that the hold's two questions, which members and which diagnostics, were answered by when the checker runs rather than by where the text is. Rule changed: which members, by the text, as written (`Expr::in_expansion`, set by the resolver's walk, which printing's region follows: every marked member prints inside its call); which diagnostics, by their place, the member's own text from its `.` to its name (`DiagnosticHold`), with their notes. Readers: `check_expr` alone holds; `leaf_text` asks what prints inside the call, which every marked member does, so each held member is settled; `settle_expansion` replays; `error`, `warning` and `note` hold only what the hold covers, so another declaration's diagnostics, at their own places, are reported as anywhere. Test first: `member_macro_calls` gains `late_uses`, whose expansion calls first read a `static auto` global, a function with a parameter `typeof`, an enumerator and, through `ls->at`, a struct whose fields are built inside the held lookup, each declared after it with a member the struct lacks; on round 4's build only the enumerator's error came, after the fix all five, and with the place filter disabled the two field errors were lost again.
    - **B2, spec 2.4 called `APPLY(q.at, 1)` "the same error" as `q.at(1)`,** whose message adds the fix text: it now says the same error without its fix text, as question (3) has it.
- **Audit round 5 (follow-up), and a step back.** Round 4's B2 was ruled CLOSED and B1 PARTIAL: every instance it cited reported, but a member in a type argument, `APPLY(TWICE, idt<typeof(q.at)>(1))` or `idt<typeof(ID(q.at))>(1)`, was marked and held, while printing prints a generic call as its copy's name and never asks it, so its error was lost; the notes, ARCHITECTURE.md and `Expr::in_expansion`'s comment said every marked member prints inside its call. Rounds 4 and 5 both found a held member printing never asks, from a fix of an earlier round, so by the audit skill's rule on findings that keep coming the design was wrong, not the code. Why they kept coming: which members may be C's to call was decided twice, by the checker or the resolver before printing and by `leaf_text` while printing, and a held member's diagnostics were reported only where the second found it. The space: a member in an expansion call's argument is printed inside the call, where C calls it, leaves it or the expansion does not tell; or printed outside any expansion call, where C leaves it, as `(` would make it a call Cove checks itself; or never printed, as in a type argument, where C never sees it. Only the first can be anything but the member Cove checked. The root: printing is the only authority on which members C may call, so what it does not settle stands. Rule changed: `emit_program` reports every held member's diagnostics after printing (`Program::held_members`) unless printing found C calls it and never leaves it, in place of `settle_expansion` replaying them on `Bare`; a member the resolver's region takes that printing never asks is reported as checked, so no mismatch of the two loses a diagnostic. With that, the region only decides where a member's check may wait for printing; type arguments are left out of it (`Resolver::_type_arguments`), as C never sees them, so a member there is the checking error it is on main, and its unknown type cannot reach printing, where `copies<typeof(q.at)>` gave a copy whose C name collided. Readers: `check_expr` holds and records the member; `settle_expansion` gives the member-call error and the cannot-tell warning, and no longer the held diagnostics; `emit_program` reports them before it decides whether printing failed, so they stop the build; the index and the unused-import check run after, on a program printing found clean. Tests: `member_macro_calls` gains `APPLY(dbl, idt<typeof(gq.at)>(1))` and `idt<typeof(APPLY(gq.at, 1))>(1)`, which round 5's build passed silently; both report now, and with the type arguments' exclusion undone the reviewer's four probes still report, through the report after printing alone. `macro_argument_names` reports its held members after the rest of printing, so its lines for `ID(q.at)`, `BOTH(pp->at)`, `ID(n.at)` and `ID(p.twice)` moved to the end.
- **Second audit loop, round 1 (first, on the whole branch after the user accepted the size), fixed.** One finding: the leaves were printed as aliases, `__cove_name_<i>__`, and spelled back by searching the printed text, so a string in the call that spelled an alias was rewritten too, and `SHOW(TWICE, "__cove_name_0__", 3)` printed `TWICE`; the question searched its text alike, so a string spelling `__cove_called__` made the answer `Untold` and gave a false cannot-tell warning. Rule changed: `leaf_text` prints a leaf's place, its index after a raw newline and a control byte (`expansion_leaf`, after round 2 below), which no C token holds, as the printer's line marks start; `spelled_leaves` spells each place as its name, or for the question as its alias, and `macro_uses` names the aliases and the marker by a prefix (after round 2 below, the first of `__cove_`, `__cove__`, … that the call's expansion with every name spelled does not hold), so each it finds in an expansion is the question's, a stringized alias included. Readers: `settled_text`, which spells the places in the text it returns and passes the text with its places to `macro_uses`; `macro_uses`, which writes them as names and aliases; `copy_uses`, which takes the marker's name. Tests: `tests/run/macro_argument_strings` prints both strings as written and gets each call's value, and `macro_argument_names` gains `spelled_strings`, with no warning; on the round's build the run printed `TWICE` and the row warned.
- **Second audit loop, round 2 (follow-up), fixed.** Round 1's finding was ruled PARTIAL, with two findings of its own space, where something the question did not choose spells what it writes. (1) The place was a lone control byte between two others, which a Cove string may hold as written (the lexer rejects only a newline in one), so `LOG("…\x03…")` threw from `std::stoul` and stopped cove, a call with no leaf included, and a string holding a digit between two such bytes printed the leaf's name in its place; the precedent, the line marks, starts with a raw newline, which no C token holds, and the fix had left it out. (2) The prefix was chosen against the call's text only, while the expansion also holds the macros' own text, so `SAID(TWICE, 6)`, whose macro writes `"__cove_called__ __cove_name_0__"`, gave a false cannot-tell warning. Why they kept coming: what the question writes was told apart from the text C sees by searching the text for spellings that only the question was assumed to write; the text holds the call's strings and the macros' bodies too. The root: a mark C text cannot hold, the line marks' form, and names checked against the text they are searched in, the expansion, not a part of it. Rule changed: a place starts with `LEAF_START`, a raw newline and the control byte, and ends with the byte, so `spelled_leaves` finds only places; `macro_uses` asks with the first prefix and asks again with the next while the expansion with every name spelled holds it (a call whose expansion holds Cove's own `__cove_` names, as `__cove_value__`, is asked twice), and `copy_uses` relies on that. Readers: `spelled_leaves`, `macro_uses` and `copy_uses`; the line-mark functions find only `\n\x01` and `\n\x02`. Tests: `tests/run/macro_argument_strings` gains `SIZED(TWICE, "\x030\x03", 5)`, `LEN("\x03x\x03")` with raw bytes and `SAID(TWICE, 6)`, and `macro_argument_names`' `spelled_strings` gains `SAID(TWICE, n)` with no warning; on round 2's build the run stopped cove and the row warned.
- **Second audit loop, round 3 (final).** Round 2's findings are closed by its fixes; no correctness bug was found in the model. Three BLOCKING findings: (1) the question puts each call at `#line 1`, so `__LINE__` and `__FILE__` expand there to other values than in the real C, which the line marks put at the Cove call's line and file; a macro that pastes `__LINE__` to choose what it does with a name, `#define SEL(f) CAT2(PICK_, __LINE__)(f)`, gives `Called` in the question while C leaves the name. The exact fix writes the call's own `#line <line> "<path>"` before each of the question's calls (`call_text` passing the call's `Loc` through `settled_text` to `macro_uses`), about 3 to 5 code lines past the limit of about 240 the user set for root fixes, so it is put to the user, not done. (2) The Size bullet and `checked-names.md` gave the accepted 225 and 250, not the tree's: both corrected above. (3) This note said a generic function no copy prints reports nothing of a held member, while since audit round 5 `emit_program` reports it: corrected above. ADVISORY, put to the user: a held member's errors wait, with every diagnostic printing gives, for a program with no other error, where main reports a missing member in the same run as the other errors; question (1) was answered before the hold existed.
- **The advisory batch (the user's request, 2026-12-23).** Four items the audit rounds left: the diagnostics checking a member postpones were named `held`, `hold_diagnostics` and `DiagnosticHold`, beside `set_diagnostics_quiet`'s held text, `g_held` and `take_held_diagnostics`, in the same file; they are now `PostponedDiagnostic`, `Postponement` and `postpone_diagnostics`, whose doc comment tells the two apart. `check_expr` checked the object by `check_unread(expr->lhs) != nullptr` inside the condition that decides the postponement, for its side effect alone; it is now a statement before the postponement starts. `Expr::held`, a vector on every expression for a rare case, is gone: the diagnostics go into the member's entry of `Program::postponed_members`, a deque of the member and its diagnostics, as a member checked while another's are postponed adds an entry; `Expr::in_expansion` stays, a `bool` beside the expression's other flags. `find_member`'s doc comment says that what it reports of a member stays at the member's text, which the postponement covers. Also `settle_expansion`'s doc comment is wrapped again and two lines of 120 columns and more are shortened. Readers: `check_expr`, `emit_program` and `diag.cpp`'s `error`, `warning` and `note`; the targeted checks pass unchanged.
- **The user's answers to the final round (user decisions, 2026-12-23): "yes, accept 246, do the #line fix".** (1) About 246 added code lines are accepted (Size above). (2) Round 3's finding (1) is fixed. Rule changed: each of the question's calls stands at `#line <n>`, `n` the line of the C file that holds the call's end, where clang takes `__LINE__` from in a macro call's expansion; `settled_text` gets it by writing the printed call through a `CWriter` synced to the call's start, `call_text`'s `expr->loc`, as the C file writes it, forward marks padding by newlines (`CWriter::line`), and passes it to `macro_uses`. `__FILE__` stays the question's, `cove-question`: `read_answer` and the answers cache's dependencies tell the question's text apart by that presumed file, and `__FILE__`, a string, decides no use. Readers: `settled_text`, `macro_uses`; the other questions keep their `#line 1 "cove-question"`. Tests: `macro_argument_names`' `spelled_strings` gains `SEL(TWICE)`, `#define SEL(f) CAT2(PICK_, __LINE__)(f)` with only `PICK_1` defined, which is now the Unexpanded error, as C leaves `TWICE` a name at line 222, and gave nothing on the round's build; `tests/run/macro_argument_strings` gains `SEL(TWICE)` at line 12 with `PICK_12` defined, which the round's build rejected with that false error and which now runs. A call over three lines, `SEL(` then `TWICE);` two lines below, was checked by hand: it expands by the `PICK_` of its last line, as clang's C does. (3) A held member's own errors appear once the program has no other error, as for the other diagnostics printing gives: accepted.
