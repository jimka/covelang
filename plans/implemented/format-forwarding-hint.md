# Warning for Functions That Forward a Format — Implementation Plan

## Overview

A function may take a format and `...args` and pass both on to `io::printf`. Without `gnu::format`, Cove does not check its calls, so a `Str` under `%s` is passed as a struct and prints garbage without a word (`gap:format-without-the-attribute`). Cove now warns the author, with the attribute to write and an editor fix that inserts it:

```text
main.cove:4:6: warning: Cove does not check calls of 'warn' against 'format', which it passes on with its arguments as the format of 'io::printf'; declare it '[[gnu::format(printf, 1, 2)]]' (spec 7.6)
main.cove:5:15: note: the format is passed on here
```

The work is in [src/sema/check_formats.cpp](../src/sema/check_formats.cpp), which already asks clang about every call with a format. It also shares one function of [src/sema/extract.cpp](../src/sema/extract.cpp), which lists what a function's body changes.

**Budget:** `src/` grows by at most **110 lines of code net**, 155 with comments and blank lines.[^size] On 2027-01-01 the user raised it to about 120 and 167, for an impl that reads its arguments (Implementation Notes). If the code goes past the budget, stop and report; do not add machinery.

---

## Architecture Decisions

The user decided on 2026-12-31 that Cove tells such a function to declare `gnu::format`. Everything below is a choice of this plan and open to change.

### A warning, not an error

The code is valid C, and the function may be right as it is: `if (raw) { puts(format); } else { vprintf(format, args); }` may be called with a raw text that holds a `%`. Only the author knows whether every call passes a format. `-Werror` makes the warning an error, as it does every other.[^warning]

An author who wants the calls unchecked copies the parameter to a variable and passes that: `const char *text = format;`. Cove then says nothing.

### Where it belongs

- **Precedent:** `note_format` ([check_formats.cpp:148](../src/sema/check_formats.cpp#L148)) records each call with a format, and `check_formats` asks clang about all calls of a module in one question. A forwarding call becomes one more kind of recorded call.
- **Precedent for the fix:** `[[commutative]]` before a method ([check_impl.cpp:1011](../src/sema/check_impl.cpp#L1011)), by `offer`, at the start of the declaration.
- **What changes first:** the walk inside `changed_in` ([extract.cpp:1289](../src/sema/extract.cpp#L1289)), which finds what a body changes for the editor's "inline variable", becomes a function of its own, `for_changes`. Both callers then use one rule.
- **What goes away:** the known gap, and `va_param_type`, which becomes `va_list_type`.

### When Cove warns

All of these must hold. Otherwise Cove says nothing.

1. A function body has a call whose callee has a `printf` or `scanf` format and takes its arguments as a `va_list`. It may be a call ending in `...e` of a Cove function with `gnu::format`, or a call of a Cove function whose attribute ends in 0. Or it calls a C function whose last parameter is a `va_list` and the one before it a `char *`, as `vprintf` and `vsnprintf`.
2. The callee's format is a parameter of the function, by name, parentheses aside, and points to `char`.
3. The body never changes that parameter: no store, no `&`, no macro that writes it or may.
4. The `va_list` holds the function's own arguments, from the first on (see the next table).
5. The declaration by which calls of the function are checked has no `gnu::format`.

| The `va_list` passed | Third number of the attribute |
|---|---|
| the function's own `...args` | the number of parameters plus 1 |
| a variable that `va_start` started, in a function with plain `...` | the number of parameters plus 1 |
| a variable that `va_copy` made from a parameter | that parameter's, by this table |
| a parameter of type `va_list` | 0 |
| any of these that `va_arg` also reads | none: no warning, as `gnu::format` can only describe the arguments from the first `...` one |

The user's words were about `...args`. The other rows come from the same function. A `va_list` parameter counts because `note(format, ...args)` may call `append(format, args)`: if nobody told `append`, `note` would stay unreported too.

### Clang tells which callee has a format

libclang does not say which C function has a format. So Cove asks about a C function and a Cove function alike, with the text `"%["` as the format. Clang 20's answer also tells the kind:

| Callee | Clang's finding for `"%["` |
|---|---|
| `printf`'s kind | `incomplete format specifier` |
| `scanf`'s kind | `no closing ']' for '%[' in scanf format string` |
| no format | none |

A header's own function with `__attribute__((format(printf, 1, 0)))` is found in the same way.

### The numbers in the attribute

A method's hidden `self` is parameter 1, as in spec 7.6. `function.type->params` already holds it, so nothing is added for it.

| Function | Attribute |
|---|---|
| `void warn(const char *format, ...args)` | `gnu::format(printf, 1, 2)` |
| `int say(const char *tag, const char *fmt, ...args)` | `gnu::format(printf, 2, 3)` |
| method `void put(int level, const char *format, ...args)` | `gnu::format(printf, 3, 4)` |
| `static` function in an impl, `void log(const char *format, ...args)` | `gnu::format(printf, 1, 2)` |
| `void append(const char *format, va_list args)` | `gnu::format(printf, 1, 0)` |

### Traits

Calls of a trait's method are checked by the trait's declaration, also `x.m()` on the type itself (`declaration_of`). An attribute on the impl's function alone checks nothing. So the warning stands at the trait's function and its fix changes the trait. The note stands at the call in the impl. A trait that has the attribute needs none on its impls.

### Once per function, and wrappers one at a time

A function gets one warning, for its first such call. A wrapper of a wrapper is told only once the inner one has the attribute, since until then the inner one has no format Cove knows. The first warning stays until it is followed, so no hole is left unreported on the way.

### Functions that would be told today

Found by running a prototype over the repository.[^search] Each would be told rightly.

| Where | Function |
|---|---|
| `lib/`, `bench/`, `tests/std` | none |
| `docs/rationale/named-variadic-parameters.md` | `say`, then `warn` |
| `tests/run/named_varargs/lib.cove` | the trait function `Teller::tell`, whose impl has the attribute and whose trait lacks it |
| `tests/diagnostics/checked_names/geo.cove` | `say` |
| `tests/gaps/format-strings.txt` | `warn` of the gap that closes |

---

## Internal Structure

In `src/sema/check_internal.h`, `FormatCall` gains one field:

```cpp
const Param *own = nullptr;  // the function's parameter that is the format of a call that passes a va_list; or null
```

`Checker` gains:

```cpp
const SemType *va_list_type();  // in place of va_param_type(Param &)
std::optional<size_t> first_listed(const Decl &function, const Binding &list);
void warn_unchecked_calls(const FormatCall &call, const std::string &kind);
std::unordered_set<const Decl *> _told_formats;  // by the declaration that the warning stands at
```

In `src/sema/extract.h`:

```cpp
/** A place in a function's body that changes a variable or parameter after its declaration, or may (for_changes). */
struct BodyChange {
    Binding of;               // what it changes, or a part of; nothing for an object without a name
    const Expr *at = nullptr;
    const char *how = "";     // as a refusal says it: "is assigned again"
    bool assigned = false;    // a store, not a use that may lead to one
    char access = 'w';        // for an argument of a macro, its MacroAnswer::accesses, `?` where it does not tell
};

void for_changes(const Decl &function, const std::function<void(const BodyChange &)> &f);
```

The question for a forwarding call, `vsnprintf(p, n, format, args)`:

```c
{ (vsnprintf)(0, 0, "%[", *(__builtin_va_list *)0); }
```

`"%["` stands on a line of its own whose expression is the format's argument, as every format does.

---

## Ordered Implementation Steps

1. **Tests first.** Write `tests/diagnostics/format_undeclared` and the rows of `test_index_missing.sh` from `## Expected Behaviour`. `make test ONLY='diagnostics/format_undeclared project/test_index_missing'` must fail because the warnings are missing.

2. **`for_changes`,** a commit that changes no behaviour. Move the `walk` of `changed_in` into it, below `for_parts` in `src/sema/extract.cpp`. `changed_in` keeps its rule about which stores count (`automatic`, `meets`) in the callback. Three things to get right:
   - an argument of a macro has the `access` that `e->rare->macro_answer->accesses` gives at its index, or `?`;
   - a name in `expansion_locals` has access `r` where the expression is `ExprKind::MacroTokens`, in which C looks nothing up, and `w` elsewhere. Without this, `va_start(a, format)` counts as a change of `format`;
   - `changed_in` ignores `access`, so the editor's refusals stay as they are.

   Check: `make test ONLY='project/test_extract*'`.

3. **`va_list_type`** in `src/sema/check_type.cpp` returns the type, and `check_definitions` in `src/sema/check.cpp` stores it in `param.sem` and `_param_types`. Check: `grep -rn va_param_type src architecture` — expect zero matches.

4. **`note_format`:**
   - Move the lookup of the attribute, on the declarator and then its group, to a function `declared_format(const Decl *)`, null for a null argument.
   - The branch for a C function also takes one without `...` whose last parameter's type is `va_list_type()` and whose parameter before that points to `char`. Its `format` is that parameter's number and its `first` is 0. The `0, ` written before the format are one fewer than `format`.
   - Where `first` is 0, the call is in a function body, the format's argument points to `char`, and `declared_format(declaration_of(_at.function->sym))` is null, set `own` to the parameter the argument names.
   - A C function without `...` and without `own` is not recorded, so a literal format of `vprintf` stays the C compiler's to check.

5. **`add_format_call`:** with `own`, write `"%["` for the format and `, *(__builtin_va_list *)0` as the one argument.

6. **`format_finding`:** for a line whose call has `own`, call `warn_unchecked_calls` on the two findings of the table above, and return null for every finding.

7. **`first_listed`** gives the third number, or none:
   - none at once for a `list` that names neither a parameter nor a variable;
   - start from the parameter, if `list` is one;
   - then go through the module's `Expr`s for calls whose first argument names `list` and that call no Cove function (`Callee::function`). What decides is which names the callee reaches (`names_through`):

    | Reaches | Answer |
    |---|---|
    | `__builtin_va_arg` | none, at once |
    | `__builtin_va_start`, `__builtin_c23_va_start` | the number of parameters plus 1 |
    | `__builtin_va_copy`, with a second argument that names a parameter | that parameter's answer |

   A `list` that is a parameter ignores `__builtin_va_copy`, so `first_listed` calls itself at most once.

8. **`warn_unchecked_calls`:** return without a warning if `first_listed` gives none, or if `for_changes` finds a change of `own` with another access than `r`. Then warn once per declaration, add the note, and `offer` the fix for the module of the declaration (`spelling_module`). The fix inserts the attribute and a space at `declared->group->loc`. The title is `Write [[gnu::format(printf, 1, 2)]] before 'warn'`.

9. **Correct what is told:** the attribute on `Teller::tell` in `tests/run/named_varargs/lib.cove`, on `say` in `tests/diagnostics/checked_names/geo.cove`, and on both functions of the rationale's `logger.cove`.

10. **Close the gap:** remove `gap:format-without-the-attribute` and its case. Add the entry and the cases that `## Non-Goals` names.

11. **Documents,** as `## Documentation Impact` lists them.

12. **Commits** follow the repository's layout. No commit message has a co-author trailer: a hook rejects it.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_formats.cpp`, `src/sema/check_internal.h`, `src/sema/check_type.cpp`, `src/sema/check.cpp`, `src/sema/extract.cpp`, `src/sema/extract.h` |
| Modify | `src/lex/words.h` (hover text of `gnu::format`) |
| Create | `tests/diagnostics/format_undeclared/main.cove`, `sink.cove`, `log.h`, `expected.txt` |
| Modify | `tests/project/test_index_missing.sh`, `tests/run/named_varargs/lib.cove`, `tests/diagnostics/checked_names/geo.cove`, `tests/gaps/format-strings.txt` |
| Modify | `docs/spec/7-6-named-variadic-parameters.md`, `docs/rationale/named-variadic-parameters.md`, `docs/tour/working-with-c.md`, `docs/releases.md`, `ROADMAP.md` |
| Modify | `architecture/2-parser.md`, `architecture/4-type-checker.md`, `architecture/7-driver.md`, `.agents/ssot/format-strings.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

**The bug.** Today this prints garbage without a message:

```cove
void warn(const char *format, ...args) {
    io::printf(format, ...args);
}

int main() {
    Str s = "ab";
    warn("%s %d\n", s, 7);
    return 0;
}
```

It should give the warning of `## Overview`. With the attribute written, it prints `ab 7` without a message.

**Told** (`tests/diagnostics/format_undeclared`). Each function takes `const char *format, ...args` unless the row says otherwise. `log.h` declares `clog` with a format attribute and `cplain` without one, both taking `(const char *, va_list)`.

| Body or kind | Numbers |
|---|---|
| `io::printf(format, ...args)`, `vprintf(format, args)`, `vprintf((format), args)` | `printf, 1, 2` |
| `vsnprintf(p, n, format, args)` after `char *p, size_t n` | `printf, 3, 4` |
| the same, after a `va_copy` that a first `vsnprintf` measures with | `printf, 3, 4` |
| only a `va_copy` of `args` is passed, to `vprintf` or as `...copy` | `printf, 1, 2` |
| `vscanf(format, args)` | `scanf, 1, 2` |
| `vsscanf(s, format, args)` after `const char *s` | `scanf, 2, 3` |
| `clog(format, args)` | `printf, 1, 2` |
| `assert(format != nullptr)` first | `printf, 1, 2` |
| passed on in one branch only, `puts(format)` in the other | `printf, 1, 2` |
| parameters `(const char *format, va_list args)`, also in a generic function | `printf, 1, 0`, and `2, 0` after a `T x` |
| plain `...` with `va_start(a, format)`, and with `va_start(a)` | `printf, 1, 2` |
| `static`, `inline`, `[[discardable]]` and one with a doc comment | `printf, 1, 2` |
| a method, and a `static` function of an impl | the table of numbers above |
| two impls of the trait of `sink.cove`, which has no attribute, one impl's function with the attribute | one warning, in `sink.cove` |

**Not told:**

| Body | Why |
|---|---|
| any of the above with the attribute | declared |
| an impl's function whose trait has the attribute | its calls are checked |
| `format = "x"`, `format++`, `format, n = split(format)`, `&format`, a macro that increments its argument, one that names `format` itself | the format may be another |
| `va_arg(args, int)` first, also by a macro of `log.h` and before a `va_copy` | no attribute can say it |
| `vprintf("%d", args)`, `vprintf(format + 1, args)`, `vprintf(text, args)` with a variable `text` | another format |
| `vprintf(format.data, args)` with a `Str format` | `gnu::format` takes no `Str` |
| `cplain(format, args)` | Cove cannot know that it takes a format |
| a wrapper of a function that is itself told | told once the inner one is declared |

**Other checks:**

- `test_index_missing.sh`: the fix on a function with a doc comment, on one with `[[discardable]]`, on a method and on a trait's function. Applied, each leaves no diagnostic.
- The same functions are told with `--cflag --target=aarch64-linux-gnu`, where a `va_list` is a struct, with that for RISC-V 64, where it is a pointer, and with `-O2 -D_FORTIFY_SOURCE=3`. Check by hand.
- `-Werror` makes the warning an error.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='diagnostics/* docs/* README.md gaps/* run/named_varargs run/str_formats project/test_extract* project/test_index_missing project/test_named_varargs project/test_mocks std/* api/examples'`.
- **Newly told code:** only the functions of _Functions that would be told today_. Another one is either right, and gets the attribute, or a bug in the rule.
- **A second opinion:** `cove build --cflag -Wformat-nonliteral` on `format_undeclared` with every fix applied. Clang must report no call that Cove told about, since it stays quiet only where the attribute covers the format.
- `make lint`; `python3 tools/docs/prose_check.py` on the changed documents; `make docs`.
- Size: `git diff --numstat main -- src`, and the count without comments and blank lines, against the budget.
- One full `make test` at the end; `make test-checked` once on the tip, as `src/` changes.

## Documentation Impact

- **Spec 7.6, Formats:** a paragraph with the rule, the table of the third number, that a trait's declaration is the one that counts, and how to leave the calls unchecked. In _A `Str` under `%s`_, the sentence on a function without `gnu::format` mentions the warning.
- **Rationale:** both functions of `logger.cove` get the attribute, with the generated C beside them taken anew from `cove emit`. Add the reason for a warning, and under "Not chosen" why Cove does not check by what the body does.[^inference]
- **Tour:** one sentence where `gnu::format` is explained. **`words.h`:** one sentence that Cove warns where it is missing.
- **Release notes, Unreleased:** a line under the language's news, naming `-Werror`.
- **Architecture:** `4-type-checker.md` (Formats of `printf` calls): `own`, the `"%["` question, `first_listed`, `warn_unchecked_calls`. `7-driver.md` (an inline variable): `for_changes`. `2-parser.md`: `va_list_type` in place of `va_param_type`.
- **`.agents/ssot/format-strings.md`:** the decision is no longer "not built"; this plan's choices; the gaps. Its line in `README.md` too. **`ROADMAP.md:316`:** nothing stays open.

---

## Potential Challenges

- **Clang's words may change** with another version. `format_undeclared` fails then, for both kinds.
- **`"%["` in a question of a C function whose parameter before the format is a struct** gives a C error in place of a finding, so there is no warning. That is the known gap `format-after-a-struct`.

## Critical Files

- [src/sema/check_formats.cpp](../src/sema/check_formats.cpp), all of it.
- [src/sema/extract.cpp:1289](../src/sema/extract.cpp#L1289): `changed_in`, and `for_addresses` above it.
- [src/sema/check.cpp:655](../src/sema/check.cpp#L655): `declaration_of`.
- [src/sema/check_impl.cpp:1009](../src/sema/check_impl.cpp#L1009): the precedent for the fix.
- [plans/implemented/printf-format-check.md](implemented/printf-format-check.md), its Implementation Notes included.

## Non-Goals

- **Checking the calls without the attribute.**[^inference]
- **A message where Cove cannot tell** that the function's own format describes its arguments: a format that is changed, another text, a `va_arg` first, or a C function without a format attribute. Its calls stay unchecked without a word. A "cannot tell" warning there would name no remedy: the attribute may be wrong, and there is nothing else to write. The ssot file gets one entry for these, with the cases `gap:format-changed-before-it-is-passed`, `gap:format-after-a-read-argument` and `gap:format-to-a-plain-c-function`.
- **A `vprintf` that a header's macro calls** with `format` and `args`: `gap:format-through-a-macro`, whose entry then names this too.
- **`-fno-builtin`:** a call of `vprintf` is not known there, as in `gap:format-without-builtins`.
- **Checking the literal format of a `vprintf` call.** The C compiler does.

## Notes

[^size]: A prototype of the whole design was built on 2026-12-31 and thrown away. It took 99 lines of code net, 142 with comments and blank lines. About 25 of the 142 are `for_changes`, which moves code more than it adds.

[^warning]: The user made a mismatch an error because the call is certainly wrong. Here nothing is certainly wrong, and an error would stop programs that work, also C code brought to Cove. Clang 22 has the same check as a warning that is off by default, `-Wmissing-format-attribute`; the clang 20 that Cove uses has not. It does not notice a changed parameter.

[^search]: `cove check` with the prototype on the programs of `tests/run` and `tests/errors`, and the targeted tests on every program of `tests/diagnostics`, every whole file in `docs/` and std's tests in debug. Three checks failed, the ones that the table explains; `tests/run/named_varargs` only gets the warning, which its test does not compare. `bench/` has no function with a `va_list` or `...args`, by search.

[^inference]: Cove could work out the format from the body and check the calls without the attribute. For it: nothing to write, old code is covered at once, and wrappers of wrappers follow. It is possible, since formats are judged once every body of the program is checked. Against it: a call is an error because of a line in another function's body, perhaps in another module, and nothing in the declaration says so. A change of that body changes which calls elsewhere compile. A function that prints a raw text on one path would have right calls refused, with no way to say so. The generated header would need the attribute too, or clang would not check C callers. Telling costs one edit per function, which the editor makes, and the declaration then says it to readers, to clang and to C callers. The user decided on telling; inference beside it would be a decision of theirs.

## Implementation Notes

Where the code departs from the plan, each to avoid an untrue warning or a fix that makes right calls errors:

- **`only_forwards`, the plan's `first_listed`, takes every use of the function's lists,** where the plan looked for `va_arg`, `va_start` and `va_copy` among the names that a called macro reaches. It answers yes only if each use is a call that passes the list on with the function's format, a `va_start`, a `va_copy`, a `va_end` or a cast to `void`. The first review found one untrue warning after another in what the plan's rule did not look for: a call that sums the arguments, another format in another branch, a destructured list, a macro that pastes `va_arg` together. All have this one cause, so the rule now names what is known to be right. A header's own macro around `va_start` is no longer seen through, so such a function is not told.
- **One attribute for all impls of a trait.** The plan took the first impl's. Now `warn_unchecked_calls` warns after all modules are judged, and only where `only_forwards` holds for every impl's function with the same attribute.
- **A C function without a format counts against the warning.** A call that passes the same parameter and list to one (`log_plain(format, args)`), beside one to `vprintf`, may read anything. `_forwarded` has no entry for such a call, so `only_forwards` finds a use of the list that it does not know.
- **The message names the parameter as the trait does,** where the warning stands, and as the impl does if the trait leaves it unnamed.
- **The last argument must be a `va_list`** for `own` to be set. The plan asked only for a 0 as the callee's third number, which `gnu::format(strftime, 1, 0)` has too, without any list.
- **The trait's function must fit the impl's** in the format's type and in `...`. Else a trait's `int` was told to be a format, beside the error about the mismatch.
- **`BodyChange` has no `assigned`:** its `access` is `s` for a store.
- **One new known gap** where the warning may not be true: `gap:format-changed-by-a-pasted-name`, a macro that pastes the name of the parameter or the list together, which the editor's "inline variable" does not see either.
- **Every impl of a trait is looked at,** also one that passes no format on. Such an impl may read its arguments, and the attribute would then make right calls of it errors. This was first left as a known gap, since the budget had no room for it. The user decided on 2027-01-01 to close it, with a limit of about 120 lines of code net. `warn_unchecked_calls` now asks `only_forwards` of every impl's function, so the check that a function's own warning rests on serves the other impls too. An impl that leaves its arguments alone does not stop the warning.
- **A call of the declaration itself counts as one with the attribute,** as of an impl that wraps another and passes its format on to it by the same trait. Else no such trait would be told.
- **A list is known by what the body does with it,** not by its type. A `va_list` is a `void *` on RISC-V, and Cove cannot tell the type of a `__builtin_va_list` or of `__LINE__`. The reviews of this change found untrue and lost warnings with each rule that used the type. Any name that reaches clang's `__builtin_va_arg` answers no, so a list in a struct's field or a macro's own list needs no rule.

The second opinion of `-Wformat-nonliteral` still names the impl's functions whose trait has the attribute, since the C code has no declaration of a trait's function. Every other call that Cove told about is quiet once the fixes are applied.
