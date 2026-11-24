---
depends-on: [release-lto, generic-results, const-self, std-error, std-io-errors, std-mem, std-vec, std-pool, string-update, generic-inline, mkdocs-site, release-asserts, cove-test]
---

# Mocks and White-Box Tests — Implementation Plan

## Overview

A test replaces a function for the rest of its process with `test::mock(f, fake)`, and gets it back with `test::unmock(f)`. In a test build the compiler gives every mocked function a *hook*: a function pointer variable, null until a test sets it, that the function's code tests first. A test file also reaches every module's `static` names, as `m::name`. Under `cove test --release` there are no hooks: a test that reaches `mock` or `unmock` is reported as skipped, and everything else tests what ships.

The work is in the resolver and lookup ([src/sema/resolve.cpp](src/sema/resolve.cpp), [src/sema/lookup.cpp](src/sema/lookup.cpp)), the checks in `cove-test`'s `src/sema/tests.cpp`, a new `src/backend/mocks.cpp`, the backend's declarations ([src/backend/emit_c.cpp](src/backend/emit_c.cpp)), the header reader ([src/sema/c_headers.cpp](src/sema/c_headers.cpp)), one parser rule and `lib/std/test.cove`. A normal build generates the C it generates today.

**Budget, hard:** at most 267 net lines of code in `src/`, not counting blank lines and comments. The prototype of this design took 266, and 432 with blanks and comments.[^prototype] Outside the budget, `lib/std/test.cove` grows by 12 code lines and the feature's test script is about 750 lines. If `src/` needs more than 267, stop and report.

**Line numbers are those of `46c1edd`**, the tip of `feature/string-update`. `generic-inline`, `mkdocs-site`, `release-asserts` and `cove-test` land before this plan. `cove-test` creates `src/sema/tests.cpp`, `src/sema/tests.h`, `src/project/test_runner.cpp`, `lib/std/test.cove`, `emit_test_main` and `test_project`, and changes `call_text`, `emit_module_source`, `emit_program`, `ModuleLoader` and `main.cpp`. Find each of those places by the quoted name or words.

---

## Decisions Made by the User

Decided by the user on 2026-11-22:

1. Unit testing needs mocking. They rejected fakes through seams alone: "I'm not sure how useful unit testing would be without the ability for mocks. You would only be able to mock a very limited amount of functions for instance, or have the 'unit tests' be more like black box testing."
2. "Mocks off under release, all statics reachable, write both plans": `cove test --release` has no hooks and reports mocking tests as skipped, so everything else tests what ships (chosen over mocks everywhere), and every test file may reach every module's `static` names (chosen over only `x_test.cove` reaching those of `x.cove`).

Accepted proposals. The user was shown these and asked for the plans, so they are accepted proposals, not the user's own wording:

3. `test::mock(function, fake)` and `test::unmock(function)`, done by compiler-generated hooks in test builds, as shown in [Addendum: What the user was shown](#addendum-what-the-user-was-shown).
4. The six holes of that demonstration are closed: functions with several results, `noreturn` C functions, bindings without a body, unnamed parameters, a trait method two traits share, and a static through an import list.
5. A hard budget of 260 code lines in `src/`, raised to 267 by decision 6.

Decided by the user on 2026-11-23, answering this plan's questions:

6. The module that defines `main` is reachable too: "Might as well go for it, it looks cheap." In a test build its `main` is renamed, which costs 7 lines, so the budget is 267.
7. Accepted as this plan proposed them: the grammar `T::m<A>` in test files only, naming one static generic giving every static of its module external linkage, a test file importing a C function's header to mock it, and one line of headroom in the budget.

Everything else is a choice of this plan. Do not record it as a user decision.

---

## Architecture Decisions

### A mock is a hook the backend writes while it prints

The precedent is the registry of generic copies: [`Instances`](src/backend/instances.h#L27) is reached from the printer through `active_instances()`, and the copies it finds while printing are declared where they are needed. Hooks follow it. The checker records what is mocked in a new `Program::mocks`; the printer records each hook it uses in the same struct, and `emit_program` declares them all in `cove_types.h` and defines them in `cove-test-main.c`.

A hook is `void (*<C name>__mock__)(void)`, null until set, cast to the function's exact type where it is called. Each mocked function, each generic copy and each C name has one: `dep__plain__mock__`, `dep__twice__int__mock__`, `time__mock__`.[^hook-shape]

`std::test`'s `mock` and `unmock` are declarations with no body, `void mock(...);`, and a language item as the checks are ([`is_std_str`](src/sema/check_expr.cpp#L41) and `cove-test`'s `check_site_text`): `mock_function` recognizes them by module and name, and the printer writes their calls.

### A mocked Cove function tests its hook at the start of each body

Every definition of a mocked function goes through [`emit_function_definition`](src/backend/c_statements.cpp#L345): the original, its inline and always-inline copies, and every copy of a generic. Each starts, on the line of its `{`, with the test of its hook.

```c
int dep__plain(int x) { if (dep__plain__mock__ != nullptr) { return ((typeof(dep__plain) *)dep__plain__mock__)(x); }
    return x + 1;
}
```

So a call through a function pointer, a table, a bound, an operator, a forced `[[inline]]` call and a generic copy in any module all reach the fake.[^prologue] An always-inline copy of a generic tests the hook of the generic's ordinary copy, `dep__twice__int__mock__`, whose prototype it registers.

| Mocked | Printed with the test |
|---|---|
| `dep::plain` | `dep__plain`, `dep__plain__inline__` if exported `inline`, `dep__plain__always_inline__` if forced |
| `dep::twice<int>` | `dep__twice__int` and `dep__twice__int__always_inline__`, in every module, both testing `dep__twice__int__mock__` |
| `dep::Box<char>::get`, an instance's own function | its own definition; a generic body's `b.get()` reaches it for `Box<char>` |
| `dep::parse`, several results | `auto cove_r__ = ((typeof(dep__parse) *)dep__parse__mock__)(x); return (struct dep__parse__ret){ cove_r__._0, cove_r__._1 };` |

An unnamed parameter gets the name `cove_p<i>__` in a mocked function's definition, so the hook can pass it on.

### A mocked C function or binding is tested at each use in Cove code

A C function has no Cove body, so every use of its name in Cove code goes through the hook, as a function designator so that `&f` keeps working:

```c
return (*(time__mock__ != nullptr ? (typeof(time) *)time__mock__ : &time))(nullptr);
```

A binding, a Cove declaration with no body such as `[[export("sensor_version")]] int version();`, is mocked the same way, by its C name. The C name is the key, so a binding and a header's declaration of the same function share one hook.

| Use of a mocked C name | Through the hook |
|---|---|
| `atoi("1")`, `&atoi`, `int (*p)(const char *) = atoi;` in a body | yes |
| the same in a header's `static inline` function, a C library, a macro's expansion | no: C calling C |
| a pointer saved before `mock` ran | no |
| `abs` as a local's name, an enumerator, a member `.time`, a struct tag `struct stat`, or a Cove function `atoi` in another module | no: not the C name |
| a file-scope, `static` or `constexpr` object's initializer | an error, below |
| `std::test`'s own code, its copies and inline copies included | no, so a check reports under any mock |

`typeof(f) *` drops gcc's `const` and `pure` qualifiers of the function's type, so the C compiler never merges or drops calls of a fake.[^const-pure]

### mock and unmock lower to an assignment checked by C

| Cove | C with hooks | C under `--release` |
|---|---|---|
| `test::mock(time, at_200);` | `((void)(time__mock__ = (void (*)(void))_Generic((net_test__at_200), typeof(time) *: (net_test__at_200))));` | `((void)_Generic((net_test__at_200), typeof(time) *: (net_test__at_200)), std__test__skip("mocks are off under --release"));` |
| `test::unmock(time);` | `((void)(time__mock__ = nullptr));` | `((void)sizeof(typeof(time) *), std__test__skip("mocks are off under --release"));` |
| `test::mock(dep::parse, refuses);` | `((void)(dep__parse__mock__ = (void (*)(void))cove_fake0__));` | `((void)mocks_test__refuses, std__test__skip(…));` |

The selection has one association, the target's pointer type, so a fake of another type is a C compile error at the test's line. Under `--release` the fake is still checked and used, so `-Werror` finds no unused function, and `skip` never returns, so no test passes by running on without its mock.

### Several results go through an adapter

Each function with a return type list returns a struct of its own (spec 7.4), so no fake's type matches. The checker requires the fake to be the name of a function whose Cove type is the target's, `matches_trait_type`, and the printer writes an adapter beside the module's copies:

```c
[[maybe_unused]] static struct dep__parse__ret cove_fake0__(int x) { auto cove_r__ = mocks_test__refuses(x); return (struct dep__parse__ret){ cove_r__._0, cove_r__._1 }; }
```

The hook holds the adapter. Adapters are numbered per program, `cove_fake<n>__`, and each module prints those it made after its copies' prototypes.[^adapter]

### What cannot be mocked is an error

| Target | Message after `cannot mock '<name>': ` |
|---|---|
| a variable, an enumerator | `it is not a function` |
| a C name with a macro of its name, also one optimization makes (`toupper` at `-O2`) | `it is a macro` |
| a C name the file's headers do not declare: a local, a `__builtin_`, a name of a header the file does not import | `Cove sees no C function of that name (is its header imported here?)` |
| a C function its header marks `noreturn`, `_Noreturn` or `[[noreturn]]` | `it does not return` |
| a Cove function with `...` or `...args` | `it takes a variable number of arguments` |
| a Cove function or binding marked `noreturn`, or with `const`, `pure`, `malloc`, `noreturn`, `returns_nonnull`, `unsequenced` or `reproducible`, any prefix | `an attribute tells the C compiler what it does` |
| a generic with type arguments, inside a generic function | `a generic's copy is mocked only outside generic functions` |

Each message ends `; put a Cove function in between and mock that (spec 7.9)`. Under `--release`, where nothing is replaced, a macro is not an error.

Three more errors:

- `mock(function, fake) and unmock(function) take a function's name and work only in cove test (spec 7.9)`: outside a test build, with the wrong number of arguments, or with a first argument that is not a name.
- `the fake of a function with several results must be the name of a function of type '<type>' (spec 7.9)`.
- `'<name>' is mocked by a test, and a static initializer cannot follow a mock; put a Cove function in between and mock that (spec 7.9)`, at a use of a mocked C name or binding in a file-scope, `static` or `constexpr` initializer, which C requires to be constant.

### The target names a method as `T::m`

Only in mock's and unmock's first argument, `T::m` finds a method where `T` has no static function `m`, and `T::Tr::m` a trait's method. The other forms are spec 3.4's.

| Target | Names |
|---|---|
| `dep::Conn::send` | `Conn`'s method `send` |
| `dep::Conn::dep::Read::take` | the method `take` of `Conn`'s impl of `Read`; plain `dep::Conn::take` is ambiguous when `Peek` defines `take` too |
| `dep::Box<int>::get`, `dep::Box<char>::get` | the generic impl's copy for `int`; the instance's own function for `char` |
| `CText::width` with `typedef const char *CText;` | the method `width` of `impl const char *` (spec 3.8) |
| `dep::B<long>::conv<int>`, `S::m::Pick::pick<int>` | a method's copy with type arguments of its own |
| `dep::twice<int>`, `dep::hidden`, `dep::version`, `atoi` | a generic's copy, a static, a binding, a C function |

The ambiguity error for a method says `method 'take' of 'S' is defined by more than one trait (A, B); name it as 'S::A::take' or 'S::B::take'`. A test file of a test build may write type arguments after a qualified name directly before `,` or `)`, where C allows no `>`, which is how `T::m<int>` is a value.[^type-args]

### A test file reaches every static through external linkage

In a test build, `m::name` in a test file names `m`'s own `static` declaration, through a qualified name or an import list (`import d { g };`). The static is marked `Symbol::is_reached`. In Cove it stays static: the copy rules of 7.5 and 8.4 and the import rules see it as before. In the C of the test build it loses `static` and `inline` and is declared in its module's header like an exported one.[^linkage]

| Reached static | In the test build's C |
|---|---|
| `static int hidden(int x)` | `int dep__hidden(int x)`, its prototype in `dep.cove.h` |
| `static inline int f(int x)` | `int dep__f(int x)`: no `inline`, as for an exported `inline` function's original |
| `static int x;`, `static thread_local int depth = 1;`, `static int grid[2][3];` | `extern int dep__x;` and so on in the header |
| `static const int weights[] = { 1, 2, 3 };` | `extern const int dep__weights[];` in the header; `sizeof` of it in a test does not compile |
| `static constexpr int CAP = 4;` | `[[maybe_unused]] constexpr int dep__CAP = 4;` in the header and not in the `.c`, since `constexpr` gives internal linkage (C23 6.2.2) |
| `static (int, bool) f(int)` | its results struct and prototype in the header |
| a static an `[[inline]]` statement of its module forces | the original as above; its always-inline copy stays in the module's `.c`, declared there |
| a static generic | its copies are printed in the test file, so every static of its module is reached |
| a static of anonymous struct type | not declarable: the C compiler reports the use (a known gap) |

An exported `inline` function that uses a static is still the error of 7.5, as in a normal build. A test file that is no test build's, such as one `cove emit` reads alone, reaches no static.

### A test build renames a tested module's main

`cove-test`'s generated main is the test program's `main`. So in a test build, a `main` outside a test file is renamed `<prefix>__main`, as its module mangles any other function, and `Symbol::was_main` marks it. `cove-test`'s error then fires only for a `main` in a test file. A test calls the renamed function and reaches its module's statics like any other module's.

| Source | In a test build's C | In a normal build's C |
|---|---|---|
| `int main(int argc, char **argv)` in `main.cove` | `int main__main(int argc, char **argv)` | `int main(int argc, char **argv)` |
| `int main(int argc, char **argv)` in `tools/cli.cove` | `int tools__cli__main(int argc, char **argv)` | `int main(int argc, char **argv)` |
| `int main()` in `net_test.cove` | the error of 7.8, `cove test supplies main` | — |

The renamed function's body ends with `return 0;` on the line of its `}`, because reaching the `}` of `main` returns 0 and reaching the `}` of another function returns no value a caller may use.[^main-return] Code is in [Addendum: The module with main](#addendum-the-module-with-main).

### std::test reports under any mock

`std::test`'s own code tests no hook: the printer leaves C names alone in its file (`Mocks::unmocked`). Its checks stop using functions of other modules that a test may mock: `equal_text` compares with `memcmp` itself, `equal_c_text` uses `strlen`, and `succeeded` reads `e.code`. `succeeded` stores the error, and `print_failure` prints the error's message last, after the failure's place and its count, since `error::message` calls what a test may mock. The abort handler of `expect_abort` passes only if no check failed.

A test may still mock `std::test`'s own functions, and gets what it asked for.

### Mocks in a test build only

`Program::mocks.hooks` is set by `test_project` to `!opts.release`. A normal build, `cove emit` of a test file alone and `cove test --release` record no hook, rename no parameter and write no adapter, so their C is what the same program compiles to without this plan, apart from the reached statics' linkage.[^release]

---

## Public API

### `std::test`

Added to `lib/std/test.cove`, after the declaration of `details`:

```cove
/**
 * mock(f, fake): from here to the test's end or unmock(f), each call of f calls fake, which has f's type. f is a
 * function's name, `T::m` for a method. Cove writes the code of the call (spec 7.9).
 */
void mock(...);

/** unmock(f): f is itself again. */
void unmock(...);
```

### Compiler interfaces

```cpp
// src/program.h, a new struct before Program, and Program::mocks after `impls`
struct Mocks {
    bool hooks = false;                               // cove test without --release, set by the driver
    std::unordered_set<const Symbol *> functions;     // mocked Cove functions with a body
    std::unordered_set<std::string> c_functions;      // C names of mocked C functions and bindings
    const SourceFile *unmocked = nullptr;             // std::test's file
    std::set<std::string> used_hooks;                 // printing: every hook the C uses
    size_t adapters = 0;                              // printing: how many adapters, which numbers them
};
// in Module, after in_source_root
bool is_test_file = false;                            // a test file of a test build, set by load_tests

// src/sema/symbols.h, in Symbol after is_static
bool was_main = false;                              // a test build's renamed main
bool is_reached = false;

// src/sema/tests.h
const Symbol *mock_function(const Expr &expr);
void check_mock(Program &program, const Expr &call, const Decl *caller);

// src/sema/lookup.h
Symbol *lookup_exported(const Module &from, const Module &target, const std::string &name, const Loc &loc);

// src/sema/c_headers.h, in CName after must_use
bool noreturn = false;

// src/sema/check_internal.h
explicit Checker(Program &program);                   // replaces the three-argument constructor

// src/backend/instances.h, in Instances
Instances(TypeTable &types, const ImplTable &impls, Mocks &mocks);
Mocks &mocks;
std::string adapters;                                 // the adapters of the module being printed
bool in_static_initializer = false;

// src/backend/c_printer.h
std::string name_text(const NamePath &path, bool as_type);                  // moved out of the anonymous namespace
std::string forwarded_return_text(const Decl &function, const std::string &callee);
std::string use_text(const NamePath &path);                                 // in mocks.cpp
std::string hook_prologue(const Decl &function);                            // in mocks.cpp
std::string mock_text(const Expr &call, bool mocks);                        // in mocks.cpp

// src/parse/parser_internal.h
bool at_call_type_args(bool as_value = false) const;
const bool _in_test_file;
```

---

## Ordered Implementation Steps

Write the test of step 2 before the code. Give every function the doc comment `~/.claude/CODE_CONVENTIONS.md` asks for; the addendum's code has them.

1. **Check the base.**
   - `plans/implemented/` holds `cove-test.md`, `release-asserts.md` and `generic-inline.md`.
   - `make test` passes; note its count, `N`. `grep -n 'ALWAYS_INLINE_SUFFIX' src/backend/c_printer.h` finds the constant `generic-inline` added.
   - Keep a copy of this `cove` and `lib/` for the comparisons in Verification.

2. **Write the feature's test.** Create `tests/project/test_mocks.sh` from [Addendum: The feature's test](#addendum-the-features-test), with the part of [Addendum: The module with main](#addendum-the-module-with-main) before its last comment, `# Outside cove test …`. Check: it fails, at the first `cove test`.

3. **Share what the stages need** (code in [Addendum: Compiler code](#addendum-compiler-code)).
   - [src/program.h:66](src/program.h#L66): `struct Mocks` before `Program`, `Program::mocks` after `impls` ([line 86](src/program.h#L86)), `Module::is_test_file` after `in_source_root` ([line 53](src/program.h#L53)), and `#include <set>` and `<unordered_set>`.
   - [src/sema/symbols.h:38](src/sema/symbols.h#L38): `was_main` and `is_reached` after `is_static`.
   - `cove-test`'s `ModuleLoader::load_tests`: `module->is_test_file = true;` before `_program.test_modules.push_back(module);`.
   - [src/main.cpp](src/main.cpp), `cove-test`'s `test_project`: `program.mocks.hooks = !opts.release;` after `cove::CcCommand cmd;`.

4. **Reach the statics.**
   - [src/sema/lookup.cpp:219](src/sema/lookup.cpp#L219) and [lookup.h:34](src/sema/lookup.h#L34): `lookup_exported` takes `from` first. At [line 235](src/sema/lookup.cpp#L235), before the error for a static, mark it reached when `from.is_test_file`, and with a static generic every static of `target`. Pass `module` at [line 258](src/sema/lookup.cpp#L258) and at [src/sema/collect.cpp:410](src/sema/collect.cpp#L410).
   - [src/sema/collect.cpp:546](src/sema/collect.cpp#L546): `names_generic_function` accepts a static in a test file, so `d::hidden_same<int>` parses.
   - [src/backend/c_printer.cpp:610](src/backend/c_printer.cpp#L610) `storage_text`: no `static` and no `inline` for a reached symbol's group.
   - `src/backend/emit_c.cpp`: `emit_declarations` ([line 559](src/backend/emit_c.cpp#L559)) declares a reached static in the header pass, its forced copy's prototype in the `.c` pass, a reached `constexpr` object's definition in the header and an unsized array as `extern T name[];`. `emit_definition` ([line 765](src/backend/emit_c.cpp#L765)) and `emit_top_level_group` ([line 817](src/backend/emit_c.cpp#L817)) follow.
   - Check: in the feature's test, `statics_test` builds once step 9 is done; `make` is clean of clang-tidy errors now.

5. **Read `noreturn` from the headers.** [src/sema/c_headers.h:20](src/sema/c_headers.h#L20): `CName::noreturn`. [src/sema/c_headers.cpp:193](src/sema/c_headers.cpp#L193): `is_noreturn` after `is_must_use`; set it in `record` ([line 269](src/sema/c_headers.cpp#L269)); write and read it in the cache after `must_use` ([lines 825, 858, 861, 987](src/sema/c_headers.cpp#L825)).
   - Check: `make test` still passes; the cache key holds a digest of the executable, so old caches are not read.

6. **Name the targets.** In [src/sema/resolve.cpp](src/sema/resolve.cpp), with `#include "sema/tests.h"` at [line 7](src/sema/resolve.cpp#L7):
   - `bool _names_target = false;` after `_in_function` ([line 975](src/sema/resolve.cpp#L975)), set around the first argument of a mock call in `resolve_expr`'s loop over `args` ([line 890](src/sema/resolve.cpp#L890)).
   - `resolve_type_function` ([line 668](src/sema/resolve.cpp#L668)): with `_names_target`, a method when no static function is found.
   - `report_ambiguous_static` ([line 703](src/sema/resolve.cpp#L703)): the wording for a method.
   - `bind_trait_function` ([line 752](src/sema/resolve.cpp#L752)) becomes a `const` member: a method is accepted with `_names_target` ([line 761](src/sema/resolve.cpp#L761)), and the static-in-trait error needs a static declaration ([line 766](src/sema/resolve.cpp#L766)).
   - `resolve_impl_path`, after the `c_struct_behind` branch ([line 609](src/sema/resolve.cpp#L609)): a typedef of a built-in or pointer type.
   - [src/parse/parser.cpp:415](src/parse/parser.cpp#L415), [parser_internal.h:114](src/parse/parser_internal.h#L114) and [:235](src/parse/parser_internal.h#L235), [parser.cpp:86](src/parse/parser.cpp#L86) and [parse_expr.cpp:431](src/parse/parse_expr.cpp#L431): `at_call_type_args(bool as_value)` and `_in_test_file`.

7. **Check mock and unmock.** In `cove-test`'s `src/sema/tests.cpp` and `tests.h`, `mock_function` and `check_mock` with their helpers. The checker gets the program: [src/sema/check_internal.h:132](src/sema/check_internal.h#L132) and [check.cpp:12](src/sema/check.cpp#L12), [check.cpp:356](src/sema/check.cpp#L356), a member `Program &_program;` before `_types` ([line 284](src/sema/check_internal.h#L284)), and the call after `note_call(expr);` ([src/sema/check_expr.cpp:64](src/sema/check_expr.cpp#L64)).
   - In `cove-test`'s `collect_tests`, rename a test build's `main` outside a test module at the start of its loop over `module->scope.symbols`, as [Addendum: The module with main](#addendum-the-module-with-main) shows. `check_symbol`'s error for `main` then sees only a test file's.
   - Check: the feature test's `refused` part passes once step 9 builds.

8. **Print the hooks.**
   - Create `src/backend/mocks.cpp` from the addendum. The Makefile compiles every `src/**/*.cpp`.
   - [src/backend/c_printer.h:105](src/backend/c_printer.h#L105): the five declarations after `expr_text`.
   - [src/backend/c_printer.cpp:33](src/backend/c_printer.cpp#L33): move `name_text` out of the anonymous namespace, its doc comment to the header, below the namespace's end ([line 391](src/backend/c_printer.cpp#L391)). `expr_text` prints a name with `use_text` ([line 634](src/backend/c_printer.cpp#L634)). `call_text` prints a mock call with `mock_text` first. `declarator_entry_text` ([line 365](src/backend/c_printer.cpp#L365)) sets `in_static_initializer` around the initializer.
   - [src/backend/c_statements.cpp:45](src/backend/c_statements.cpp#L45): `returned_results` above `results_return_text`, which uses it at [line 58](src/backend/c_statements.cpp#L58); `forwarded_return_text` before `emit_function_definition`; `emit_compound` ([line 145](src/backend/c_statements.cpp#L145)) takes `first` and `last`; `emit_function_definition` passes `hook_prologue(function)` and, for a `was_main` symbol, `"return 0; "` ([line 348](src/backend/c_statements.cpp#L348)), with `#include "sema/symbols.h"`.
   - [src/backend/instances.h:29](src/backend/instances.h#L29) and `instances.cpp`: the constructor, `mocks`, `adapters` cleared by `start_module` ([line 61](src/backend/instances.cpp#L61)), and the base copy an always-inline copy of a mocked generic registers, in `copy_name` after `generic-inline`'s `_functions.push_back`.
   - `src/backend/emit_c.cpp`: the hooks' declarations before `#endif` of the types header ([line 513](src/backend/emit_c.cpp#L513)), the adapters after the copies' prototypes ([line 699](src/backend/emit_c.cpp#L699)), the definitions in `emit_test_main`, `program.mocks` to `Instances` ([line 885](src/backend/emit_c.cpp#L885)), and `program.mocks.c_functions.clear();` before `emit_types_header` ([line 898](src/backend/emit_c.cpp#L898)).

9. **Change std::test** as [Addendum: std::test](#addendum-stdtest) shows.
   - Check: `project/test_mocks` passes with gcc and clang, and `make test` passes with `N + 1`.

10. **Count the budget.** At most 267 net code lines in `src/`. Report the total with blanks and comments too.

11. **Write the documents** per Documentation Impact. Check: `make test` passes; `make docs` passes if MkDocs is installed, with 19 rationale tab sets.

12. **Update CLAUDE.md, NOTES.md and ROADMAP.md** per Documentation Impact. Check: `grep -n 'test::mock' CLAUDE.md NOTES.md ROADMAP.md` finds all three.

13. **Verify** per Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/backend/mocks.cpp` |
| Modify | `src/program.h`, `src/sema/symbols.h` |
| Modify | `src/sema/lookup.h`, `src/sema/lookup.cpp`, `src/sema/collect.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/parse/parser.cpp`, `src/parse/parser_internal.h`, `src/parse/parse_expr.cpp` |
| Modify | `src/sema/tests.h`, `src/sema/tests.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check.cpp`, `src/sema/check_expr.cpp` |
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/backend/c_printer.h`, `src/backend/c_printer.cpp`, `src/backend/c_statements.cpp` |
| Modify | `src/backend/instances.h`, `src/backend/instances.cpp`, `src/backend/emit_c.cpp` |
| Modify | `src/modules/module_graph.cpp`, `src/main.cpp` |
| Modify | `lib/std/test.cove` |
| Create | `tests/project/test_mocks.sh` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `docs/tour.md`, `docs/from-c.md`, `docs/build.md`, `docs/std/test.md`, `README.md` |
| Modify | `CLAUDE.md`, `NOTES.md`, `ROADMAP.md` |

---

## Expected Behaviour

All automated, in `tests/project/test_mocks.sh` (P), except the Verification rows (V).

| Case | Expected | Test |
|---|---|---|
| The 47 tests of the fixture, gcc and clang, debug, `--cflag -O2` with `lto = true`, strict flags | `47 passed, 0 failed, 0 skipped` | P |
| The same under `--release` | `2 passed, 0 failed, 45 skipped`, `skipped: mocks are off under --release`, no `__mock__` in the C | P |
| The same tests with every `test::mock(…);` deleted | `2 passed, 45 failed`: each mocking test needs its mock | P |
| A mocked function, `inline` function, static, static `inline`, static generic, function with an unnamed parameter | the fake answers | P |
| A call through a pointer, a `static const` table, a thread, a forced `[[inline]]` call, a bound, an operator | the fake answers | P |
| A method, a trait method two traits share, a method of `impl const char *`, a generic impl's copy, an instance's own function reached from a generic body | the fake answers | P |
| Several results: plain, forced, static, generic, generic method, unnamed parameter, `io::open_file` | the fake's values | P |
| A binding, `atoi`, `abs` in an exported `inline` function, `time`, `write`, a variadic C function, a header's `static inline` function, `stat` beside `struct stat`, `vsnprintf` | the fake answers | P |
| `strlen` (pure) and a `const` C function, each called twice | the fake is called twice | P |
| `malloc` and `realloc` under `Vec::push` | `push` fails | P |
| A spy that unmocks, calls the real one and mocks again; unmock | as written | P |
| C calling C: a macro's expansion and a C library function calling the mocked one | the real one, a documented limit | P |
| A mock set by a helper module of the tests | the fake answers | P |
| `atoi`, `abs` and `write` mocked, with Cove's `names::atoi`, an enumerator `abs`, a local `write` and a member `.time` | those are untouched | P |
| Every static kind of the table above, reached | readable and writable | P |
| A `static constexpr` object, gcc only | usable as a constant in the test | P |
| Every refusal of the table above, and a fake of the wrong results | the messages | P |
| A wrong fake | `_Generic` C error | P |
| A C function in a static initializer, mocked | the static-initializer error | P |
| `mock` outside cove test; `lib::hidden` outside a test build | the errors | P |
| An exported `inline` function that uses a reached static | the error of 7.5 | P |
| `std::test`'s checks with `fprintf`, `snprintf`, `vsnprintf`, `strlen`, `memcmp`, `write`, `malloc`, `strerror`, `Error::failed` and `error::message` mocked | six failures, each reported | P |
| A function that optimization makes a macro, under `--release` | skipped, no error | P |
| The example of docs/std/test.md | 3 passed; under `--release` 1 passed, 2 skipped | P |
| A module without a mocked function, debug test build | the same C with and without the mocks | P |
| Mocks removed, then restored | rebuilt each time, totals right | P |
| A test of the module with `main`: a static, and `app::main(2, argv)` with a mocked static, a body that reaches its `}` | `2 passed`; the call returns 0; under `--release` 1 passed, 1 skipped | P |
| The same project built and run normally | its C has `int main(`; `cove run -- 5` prints `12` | P |
| A `main` in a test file | the error of 7.8 | P (`cove-test`'s test) |
| Normal builds and test builds without mocks | the C of the start point | V |

---

## Verification

- `make` and `make PROFILE=release` are clean. `make test` passes with `N + 1`.
- The budget count of step 10 holds.
- **A normal build is unchanged.** For every `tests/run/*/main.cove`, emit with step 1's compiler and the new one, both with step 1's `lib/` as `COVE_HOME`. `diff -r -x cove-c-headers.cache` shows nothing. The prototype gave 58 of 58.
- **A test build without mocks is unchanged.** In copies of `tests/std`, `cove test` and `cove test --release` with both compilers, `COVE_HOME` at step 1's `lib/`: `diff -r -x cove-c-headers.cache -x obj` of the two `build/` directories shows nothing.
- **The mocks do the work.** Make `hook_prologue` return early for every function: `project/test_mocks` fails in its first loop. Drop the `unmocked` test from `use_text`: it fails in its `runtime` part. Put both back.
- **Both compilers are used.** `command -v gcc clang` finds both, since the script skips a missing one.
- **Sanitizers.** In a copy of the fixture's project, `cflags` and `ldflags` with `-fsanitize=address,undefined,function -fno-sanitize-recover=all` under clang, and without `function` under gcc: `47 passed`.
- **Header reading.** `cove emit` of a file importing `std::libc`, `pthread.h` and `sys/socket.h` with an empty cache takes as long as before, within noise.

---

## Documentation Impact

Keep Python-Markdown's rules that `mkdocs-site` adds to CLAUDE.md: a blank line before every list, four spaces inside a list item. The Cove blocks with `mock` or a reached static are fragments, with no `// <path>.cove` first line, since `make test` compiles whole files with `cove emit`, where both are errors.

### `docs/spec.md`

- 2.5, in the bullet "In a module `m` that re-exports others", after "A `static` declaration is not passed on and hides the name in its module's own re-exports.", add: "In a test build a test file's `m::name` also names `m`'s own `static` declarations (7.9)."
- 3.4: after the `T::f` rules, add: "As the first argument of `std::test`'s `mock` and `unmock`, `T::m` and `T::Tr::m` may name a method (7.9)."
- 7.8, add a bullet at its end: "A test file may mock functions and reach other modules' statics (7.9)." Replace `cove-test`'s rule that a module of a test build defining `main` is an error with: "A test build has a `main` of its own. A `main` in a test file is an error; a `main` in another module is renamed `<prefix>__main` in the test build, and returns 0 when its body reaches its `}`, so a test can call it (7.9)."
- Add after 7.8, as 7.9, so that section 9 keeps its number:

````markdown
### 7.9 Mocks and statics in tests

In a test build (7.8), `std::test::mock(f, fake)` makes every call of `f` call `fake` until `unmock(f)` or the end of the test's process, and a test file reaches every module's `static` names.

- **Statics.** In a test file, `m::name` and `import m { name };` name `m`'s own `static` declaration too. It stays `static` in Cove, so 7.5's and 8.4's rules apply to it as before, and gets external linkage in the test build's C: it is declared in `m`'s header without `static` and without `inline`, a `constexpr` object is defined there, and an array of unknown size is declared incomplete. Naming a static generic gives every static of its module external linkage, since its copy is printed in the test file. Outside a test build, and in a module no test file names, statics are unchanged. The module that defines `main` is reached like any other, its `main` as `m::main` (7.8).
- **Targets.** `f` is a function's name: a Cove function, a generic's copy (`twice<int>`), a static, a binding without a body, a C function a header of the file declares, or a method or static function written `T::m`, `T::Tr::m` or `T::m<A>`. In mock's and unmock's first argument, `T::m` names a method when `T` has no static function `m`, and `T` may be a typedef of a built-in or pointer type to name its impls' functions (3.8). `fake` has `f`'s type, a method's with `self` as its first parameter. For a function with several results, `fake` must be the name of a function of `f`'s type.
- **Where it applies.** A mocked Cove function is replaced in every call: direct, through a pointer or table saved at any time, in its inline, always-inline and generic copies, a bound's method and an operator (8.7, 8.8). A mocked C function or binding is replaced in each use of its name in Cove code, `&f` included, but not where C calls it: in a C library, a header's inline function, a macro's expansion, or through a pointer saved before `mock` ran. `std::test`'s own code is never replaced, so a check reports under any mock.
- **Errors.** `f` cannot be: a variable; a C name a macro also defines; a C name the file's headers do not declare, such as a `__builtin_`; a function that does not return; a Cove function with variable arguments; one with an attribute that lets the C compiler assume what it does (`const`, `pure`, `malloc`, `noreturn`, `returns_nonnull`, `unsequenced`, `reproducible`); or a generic's copy inside a generic function. A mocked C function in a file-scope, `static` or `constexpr` initializer is an error. Outside a test build `mock` and `unmock` are errors. Each refused case is mocked by putting a Cove function in between.
- **Release.** Under `cove test --release`, mocks have no hooks: a call of `mock` or `unmock` checks its arguments and skips the test, as `std::test::skip` does, and the program is compiled as without mocks. A macro is not an error there.
- **Lowering.** Each mocked function, copy and C name has a hook, `void (*<C name>__mock__)(void)`, declared in the types header and defined in the generated main. A mocked Cove function's definitions start, on the line of their `{`, with `if (h != nullptr) { return ((typeof(f) *)h)(args); }`; an always-inline copy of a generic tests its ordinary copy's hook. A mocked C name `f` prints as `(*(h != nullptr ? (typeof(f) *)h : &f))`. `mock(f, g)` prints as `((void)(h = (void (*)(void))_Generic((g), typeof(f) *: (g))))`, so C reports a fake of another type; with several results the hook holds an adapter `cove_fake<n>__` that calls `g` and returns its values in `f`'s struct (7.4). An unnamed parameter of a mocked function gets the name `cove_p<i>__`.

```c
int dep__plain(int x) { if (dep__plain__mock__ != nullptr) { return ((typeof(dep__plain) *)dep__plain__mock__)(x); }
    return x + 1;
}
```
````

### `docs/rationale.md`

Add after `cove-test`'s "## Tests" section, with a blank line after **Not chosen.**:

````markdown
## Mocks

A test replaces a function with `test::mock(f, fake)`, a method as `T::m`, and reaches any module's statics as `m::name`. Rules: [spec 7.9](spec.md#79-mocks-and-statics-in-tests).

```cove
static time_t at_200([[maybe_unused]] time_t *t) { return 200; }

[[test]] void reads_the_clock() {
    test::mock(time, at_200);
    test::equal<long>(net::uptime(), 100);
}
```
```c
// generated C, abridged
void net_test__reads_the_clock(void) {
    ((void)(time__mock__ = (void (*)(void))_Generic((net_test__at_200), typeof(time) *: (net_test__at_200))));
    std__test__report__inline__(std__test__equal__long(net__uptime(), 100), …);
}
// net.c
long net__uptime(void) {
    return (*(time__mock__ != nullptr ? (typeof(time) *)time__mock__ : &time))(nullptr) - 100;
}
```

**Why.** A unit test needs to replace what its code calls: the clock, the file system, a method of another module. Seams alone reach only the calls a design passes in, so most calls could not be tested. The compiler knows every call and every definition, so it gives a mocked function a hook that the function tests first. That covers calls through pointers, inline copies and generic copies, which the linker's wrapping misses under inlining and link-time optimization. A test can read a module's statics because the test build gives them external linkage; the code the test calls is unchanged.

**Cost.** None in a normal build or under `cove test --release`, which have no hooks, so release tests test what ships. In a debug test build a mocked function tests a pointer on each call, and a module without a mocked function compiles as before.

**Not chosen.**

- Mocks under `--release` too: the shipped code would be tested with hooks in it.
- Only `x_test.cove` reaching the statics of `x.cove`: a test of one module often needs another's.
- A hook in every function of every test build: every module would compile again for every new mock, and calls through hooks would slow every test.
- Wrapping at the link (`--wrap`): an inlined, generic or same-file call never reaches the linker.
````

### `docs/tour.md`

At the end of `cove-test`'s "### Testing it", add:

````markdown
A test can replace a function for the rest of its process, and reach a module's statics:

```cove
static time_t at_200([[maybe_unused]] time_t *t) { return 200; }

[[test]] void reads_the_clock() {
    test::mock(time, at_200);    // every call of time in Cove code calls at_200
    test::equal<long>(geo::uptime(), 100);
}
```

Under `cove test --release` such a test is skipped ([std::test](std/test.md#mocks)).
````

### `docs/from-c.md`

A row in the C-patterns table, after `cove-test`'s test row:

````markdown
| A link-time `--wrap`, a function pointer kept only for tests, or `#include "x.c"` to reach statics | `test::mock(f, fake)` and `m::name` in a `*_test.cove` file | [Mocks](rationale.md#mocks) |
````

### `docs/build.md`, "## Testing"

Add a bullet: "Under `--release` there are no mocks: a test that calls `test::mock` or `test::unmock` is reported as `skip`, and the rest test the code that ships ([std::test](std/test.md#mocks))."

### `docs/std/test.md`

- Add `mock(f, fake)` and `unmock(f)` to the function table: "replace `f` until `unmock(f)` or the test's end; under `--release`, skip the test" and "make `f` itself again", cost "a hook test per call of a mocked function, in debug test builds only".
- A section "## Mocks" with the example of [Addendum: What the user was shown](#addendum-what-the-user-was-shown) as fragments, the rule "you can mock a function where Cove code calls it; for anything else, put a Cove function in between and mock that", the target table and the refusal table of this plan, and the paragraph on statics.
- Limits: C calling C, a macro's expansion and a pointer to a C function saved before `mock` are not replaced; a static of anonymous struct type cannot be reached; `sizeof` of a reached array of unknown size does not compile; a test that mocks `std::test`'s own functions gets what it asked for.

### `README.md`

The tests line `cove-test` adds gains: ", mocks of any function, C ones included, and access to statics ([why](docs/rationale.md#mocks))".

### `CLAUDE.md`

- Decisions, the bullet "Symbols are mangled with `__` separators": `main` is never mangled, except in a test build, where a `main` outside a test file becomes `<prefix>__main` so that tests can call it and reach its module (user decision, 2026-11-23).
- Architecture item 8, **Tests**, add: "Mocks (spec 7.9): `check_mock` in `src/sema/tests.cpp` checks `std::test::mock` and `unmock`, recognized by `mock_function`, and records the targets in `Program::mocks`; the resolver's `_names_target` lets their first argument name a method; `src/backend/mocks.cpp` prints the hooks: `hook_prologue` at the start of each definition of a mocked Cove function, `use_text` at each use of a mocked C name or binding, `mock_text` for the calls, and an adapter for several results; the hooks are declared in `cove_types.h` and defined in `cove-test-main.c`. `lookup_exported` reaches a static from a test file (`Module::is_test_file`) and marks it `Symbol::is_reached`, which `storage_text` and `emit_declarations` give external linkage. `CName::noreturn` is read by `is_noreturn` in `src/sema/c_headers.cpp`. In a test build `collect_tests` renames a `main` outside a test file and marks it `Symbol::was_main`, whose body `emit_function_definition` ends with `return 0;`."
- The decisions bullet **Tests** that `cove-test` adds gets, in its user decisions part: "mocks off under `--release`, every static reachable from test files (2026-11-22); the module with `main` reachable, its `main` renamed in test builds; `T::m<A>` in test files only; a static generic reaching every static of its module; a mocked C function's header imported by the test file (2026-11-23)"; in its accepted proposals part: "`test::mock(function, fake)` and `test::unmock(function)` through compiler-generated hooks, the six holes closed, a budget of 267 lines"; in its plan choices part: "adapters for several results, the refusals of spec 7.9, external linkage for reached statics, `std::test` immune to hooks".
- Known gaps: the list under Non-Goals' "Known gaps".

### `NOTES.md`, `ROADMAP.md`

- NOTES: the features row linking `plans/implemented/test-mocks.md`, and the test count.
- ROADMAP: mark mocks and white-box access done where `cove test` is.

### The site

`mkdocs.yml` is unchanged: no page is added. The rationale shows one more tab set, 19.

---

## Potential Challenges

- **The budget has one line to spare.** Fold no feature in; a fix that needs lines takes them from the builtin-typedef target (3 lines) and the method wording (3 lines), which are conveniences. The rename of `main` is not one of them: the user asked for it.
- **`cove-test`'s line `call_text` returns** wraps checks. `mock_text` returns before it, so a mock call is never wrapped; `mock` returns `void`, which `check_site_text` ignores anyway.
- **Order in `emit_program`.** `c_functions` is cleared after the modules print and before the types header prints, so a type definition never names a hook that is declared after it.
- **`typeof(f)` of a static generic's copy** registers the copy in the test module, which prints it as any copy. It is `[[maybe_unused]]`.
- **clang 18 has no `constexpr`.** The constexpr case of the test runs with gcc only, and the fixture uses `static const`.
- **clang links an `-flto` build only with the flag at the link.** The script's optimized row sets `lto = true` in `[profile.debug]` and passes `--cflag -O2`, not `--cflag -flto`.
- **glibc's ctype functions are macros**, and at `-O2` `toupper` too. A debug `--cflag -O2` build refuses to mock them; `--release` does not, as it replaces nothing.

---

## Critical Files

- [src/backend/instances.h](src/backend/instances.h) and `instances.cpp`: the registry found while printing, the precedent of the hooks.
- [src/backend/c_statements.cpp:345](src/backend/c_statements.cpp#L345) `emit_function_definition`: every body prints here.
- [src/backend/emit_c.cpp:555](src/backend/emit_c.cpp#L555) `emit_declarations` and `emit_generic_copies`.
- [src/sema/lookup.cpp:219](src/sema/lookup.cpp#L219) `lookup_exported`.
- [src/sema/resolve.cpp:575](src/sema/resolve.cpp#L575) `resolve_impl_path` and the functions after it.
- [src/sema/check_expr.cpp:41](src/sema/check_expr.cpp#L41) `is_std_str`: the language item.
- `cove-test`'s `src/sema/tests.cpp`, `emit_test_main`, `lib/std/test.cove` and `tests/project/test_cove_test.sh`.
- Spec 3.4, 6.2–6.4, 7.4–7.6, 8.5–8.8.

---

## Non-Goals

- **Mocking C calling C**, through a macro, or through a pointer saved before `mock`. Put a Cove function in between.
- **Mocks under `--release`**, and mocks outside `cove test`.
- **Mocking variables.** A test assigns a reached static or exported variable itself.
- **Checking a fake's type in Cove for one result.** C's `_Generic` does it.

Known gaps, for CLAUDE.md:

- A Cove function exported under a C name with `[[export]]` and mocked by that C name through a header replaces the Cove code's uses of the C name only, not its body: mock it by its Cove name.
- A block-scope declaration of a C function, `int atoi(const char *);` in a body, is a local, so its uses are not replaced.
- A C function named in an attribute's arguments, `[[gnu::cleanup(free)]]`, or a mocked C name used as a member name in a macro argument, `offsetof(S, time)`, is C: the first is not replaced, the second fails in C.
- `[[inline]]` in a test file on a call of another module's static is reported by the C compiler.
- A reached static of anonymous struct type, or one whose type uses a static `const` that is not `constexpr`, does not compile in the header.
- A mock in a forked child under `--release` skips only the child.
- A hook is a plain pointer, so setting a mock while other threads call the function is a data race.

---

## Addendum: What the user was shown

```cove
static int hundred([[maybe_unused]] dep::Conn *c, [[maybe_unused]] int n) { return 100; }
static time_t at_100([[maybe_unused]] time_t *t) { return 100; }

[[test]] void sends_twice() {
    test::mock(dep::Conn::send, hundred);       // a method
    test::equal<int>(dep::via_method(), 200);
}

[[test]] void reads_the_clock() {
    test::mock(time, at_100);                   // a C function
    test::equal<long>(dep::via_time(), 100);
}

[[test]] void white_box() {
    test::equal<int>(dep::hidden(41), 42);      // a static function
}
```

With the rule: you can mock a function where Cove code calls it; for anything else, put a Cove function in between and mock that. A fake of the wrong type is a compile error. A mock ends with its test's process.

---

## Addendum: Limits, as told and as planned

| Limit | Told | Planned |
|---|---|---|
| C calling C (a library, a header's inline function) | silent | silent, and tested |
| A C function reached through a macro | silent | silent; naming a macro as the target is an error |
| A pointer to a C function saved before mock | silent | silent |
| A C function in a file-scope or static initializer | an error of the C compiler | a Cove error naming the function, before C runs |
| `__builtin_` functions | an error | an error, as a name no header declares |
| Cove functions with variable arguments | an error | an error |
| Cove functions marked pure, const, malloc or noreturn | an error | an error, also `returns_nonnull`, `unsequenced`, `reproducible` |
| A C function whose header the test file does not import | not mentioned | an error: the file must import the header that declares it |
| A generic's copy inside a generic function | not mentioned | an error |
| The fake of several results | a hole | must be a function's name of the exact type |
| C `const` and `pure` functions | not mentioned | mocked; each call reaches the fake |

---

## Addendum: The module with main

Prototyped on this design, with both compilers, debug and `--release`: a test of `main`'s statics and a mocked call inside `main` passed, and `cove run` of the program was unchanged. It took 7 code lines, 10 in all.

`src/sema/symbols.h`, in `Symbol` after `is_static`:

```cpp
    /** A test build's renamed main, whose end still returns 0 as C's main does (C23 5.1.2.2.3). */
    bool was_main = false;
```

`cove-test`'s `src/sema/tests.cpp`, `collect_tests`, at the start of the loop over a module's symbols:

```cpp
        for (const auto &[name, sym] : module->scope.symbols) {
            if (program.is_test_build() && sym->c_name == "main" && !is_test_module(*module)) {
                sym->c_name = module->mangle_prefix + "__main";
                sym->was_main = true;
            }

            ok = check_symbol(program, *sym) && ok;
        }
```

`src/backend/c_statements.cpp`, with `#include "sema/symbols.h"` after `#include "backend/c_printer.h"`:

```cpp
/** Emit a compound statement whose `{` continues the current line, followed on that line by `first`. */
void emit_compound(CWriter &out, const Stmt *stmt, int indent, const std::string &first = "", const std::string &last = "") {
    // ...
    out.sync(stmt->end_loc);
    out.write(pad(indent) + last + "}\n");
}

void emit_function_definition(CWriter &out, const Decl &function, const std::string &head) {
    out.sync(function.group->loc);
    out.write(head + " ");
    std::string last = function.sym != nullptr && function.sym->was_main ? "return 0; " : "";
    emit_compound(out, function.body, 0, hook_prologue(function), last);
}
```

Give `emit_compound`'s doc comment the new parameter: "and preceded on the line of its `}` by `last`".

The part of the feature's test, before its comment `# Outside cove test …`:

```sh
# The module that defines main is reached too: its main is renamed in the test build and returns 0 at its end.
mkdir -p withmain/source
printf '[project]\nname = "m"\n' >withmain/cove.project
cat >withmain/source/main.cove <<'COVE'
import c "stdio.h";

static int parse(const char *s) { return s[0] - '0'; }

int main(int argc, char **argv) {
    if (argc > 1) {
        printf("%d\n", parse(argv[1]) + 7);
    }
}
COVE
cat >withmain/source/main_test.cove <<'COVE'
import main as app;
import std::test;

static int two([[maybe_unused]] const char *s) { return 2; }

[[test]] void white() { test::equal<int>(app::parse("3"), 3); }

[[test]] void whole() {
    test::mock(app::parse, two);
    char name[] = "m";
    char arg[] = "5";
    char *argv[] = { name, arg, nullptr };
    test::equal<int>(app::main(2, argv), 0);
}
COVE
(cd withmain && "$COVE" test "${STRICT[@]}" | grep -q '^2 passed, 0 failed, 0 skipped$')
(cd withmain && "$COVE" test --release "${STRICT[@]}" | grep -q '^1 passed, 0 failed, 1 skipped$')
(cd withmain && test "$("$COVE" run -- 5)" = 12 && grep -q '^int main(' build/debug/c/main.c)
```

---

## Addendum: Compiler code

From the prototype, which built clean under clang-tidy and passed `make test` and the feature's test with gcc 13 and clang 18.

### `src/backend/mocks.cpp`, the whole file

```cpp
#include "backend/c_printer.h"
#include "backend/instances.h"
#include "program.h"
#include "support/diag.h"

// The C of mocks (spec 7.9): hooks, the uses of mocked C functions, and the calls of std::test's mock and unmock.

namespace cove {

namespace {

/** What mock and unmock print where mocks have no hooks, so that no test goes on without its mock. */
constexpr const char *MOCKS_OFF = "std__test__skip(\"mocks are off under --release\")";

/** The hook of `function`, a function's or copy's C name, registered so that it is declared and defined. */
std::string hook_name(const std::string &function) {
    return *active_instances().mocks.used_hooks.insert(function + "__mock__").first;
}

/**
 * The adapter from `fake` to `target`, a function with several results of C name `name`: each returns a struct of its
 * own, so the adapter returns what the fake returns in the target's struct.
 */
std::string adapter(const NamePath &target, const std::string &name, const std::string &fake) {
    const Symbol &sym = *target.sym;
    const Decl &decl = sym.definition != nullptr ? *sym.definition : *sym.decl;
    std::vector<const SemType *> args = target.head_type_arg_types;
    args.insert(args.end(), target.type_arg_types.begin(), target.type_arg_types.end());

    Instances &instances = active_instances();
    Instances::Scope scope(instances, bind_function_type_args(sym, args), name);
    std::string out = "cove_fake" + std::to_string(instances.mocks.adapters++) + "__";
    std::string head = function_base_text(decl) + " " + declarator_text(decl.type, out);
    instances.adapters += "[[maybe_unused]] static " + head + " { " + forwarded_return_text(decl, fake) + " }\n";

    return out;
}

} // namespace

std::string use_text(const NamePath &path) {
    std::string name = name_text(path, false);
    Instances &instances = active_instances();
    const Symbol *sym = path.sym;
    const LocalRef &local = path.local;
    bool binding = sym != nullptr && sym->kind == SymbolKind::Function && sym->definition == nullptr;
    bool from_c = sym == nullptr && local.decl == nullptr && local.param == nullptr && local.enumerator == nullptr;

    if ((!binding && !from_c) || !instances.mocks.c_functions.contains(name) ||
        path.loc().file == instances.mocks.unmocked) {
        return name;
    }

    if (instances.in_static_initializer) {
        error(path.loc(), "'" + name + "' is mocked by a test, and a static initializer cannot follow a mock; put a "
                              "Cove function in between and mock that (spec 7.9)");
    }

    std::string hook = hook_name(name);

    // A function designator, as the name is, so `&f` keeps working. typeof(f) also leaves out gcc's const and pure.
    return "(*(" + hook + " != nullptr ? (typeof(" + name + ") *)" + hook + " : &" + name + "))";
}

std::string hook_prologue(const Decl &function) {
    Instances &instances = active_instances();
    const Symbol *sym = function.sym;

    if (!instances.mocks.functions.contains(sym)) {
        return "";
    }

    std::string name = sym->is_generic() ? instances.printed_copy() : sym->c_name;

    // An always-inline copy tests its ordinary copy's hook.
    if (name.ends_with(ALWAYS_INLINE_SUFFIX)) {
        name.resize(name.rfind(ALWAYS_INLINE_SUFFIX));
    }

    std::string hook = hook_name(name);
    std::string callee = "((typeof(" + name + ") *)" + hook + ")";

    return " if (" + hook + " != nullptr) { " + forwarded_return_text(function, callee) + " }";
}

std::string mock_text(const Expr &call, bool mocks) {
    const NamePath &target = call.args[0]->name;
    std::string name = name_text(target, false);
    std::string type = "typeof(" + name + ") *";
    bool hooks = active_instances().mocks.hooks;
    std::string value = hooks ? "nullptr" : "sizeof(" + type + ")";

    if (mocks) {
        bool several = target.sym != nullptr && target.sym->decl->group->base->kind == TypeKind::Results;
        std::string fake = expr_text(call.args[1]);

        // With one result C checks the fake's type: the selection has no association for another.
        value = !several ? "_Generic((" + fake + "), " + type + ": (" + fake + "))"
                : hooks  ? adapter(target, name, fake)
                         : fake;
    }

    if (!hooks) {
        return "((void)" + value + ", " + MOCKS_OFF + ")";
    }

    return "((void)(" + hook_name(name) + " = (void (*)(void))" + value + "))";
}

} // namespace cove
```

### `src/sema/tests.cpp`

At the end of the anonymous namespace, before its `} // namespace`; add `#include <array>`:

```cpp
/** The attributes that let a C compiler drop, merge or end at a call, so that a hook or fake would be skipped. */
constexpr auto BLOCKING_ATTRIBUTES = std::to_array<std::string_view>(
    {"const", "pure", "malloc", "noreturn", "returns_nonnull", "unsequenced", "reproducible"});

/** True if `attrs` hold one of BLOCKING_ATTRIBUTES, with any prefix. */
bool has_blocking(const Attributes &attrs) {
    auto listed = [&](std::string_view name) { return std::ranges::find(attrs, name, &Attribute::name) != attrs.end(); };

    return std::ranges::any_of(BLOCKING_ATTRIBUTES, listed);
}

/** True if the declaration `decl`, which may be null, lets a C compiler skip a hook or a fake. */
bool blocks_mocks(const Decl *decl) {
    return decl != nullptr && (decl->group->is_noreturn || has_blocking(decl->group->attrs) || has_blocking(decl->attrs));
}

/** Why `target`, what mock names in `caller`'s body, cannot be mocked, or empty (spec 7.9). */
std::string mock_refusal(const Program &program, const NamePath &target, const Decl *caller) {
    const Symbol *sym = target.sym;

    if (sym == nullptr) {
        const CName *c = target.c_decl;

        // Optimization makes macros of some C functions, which matters only where a hook would replace their uses.
        return program.mocks.hooks && program.c_macros.contains(target.spelling()) ? "it is a macro"
               : c == nullptr ? "Cove sees no C function of that name (is its header imported here?)"
               : c->type->kind != SemKind::Function && c->type->kind != SemKind::Unknown ? "it is not a function"
               : c->noreturn ? "it does not return"
                             : "";
    }

    // A generic's body cannot tell which function its copy's type arguments reach (spec 8.6).
    bool in_generic = sym->is_generic() && caller != nullptr && caller->sym->is_generic();
    const Decl *body = sym->definition;
    bool variadic = body != nullptr && (body->type->variadic || body->has_va_param());

    return sym->kind != SymbolKind::Function ? "it is not a function"
           : in_generic ? "a generic's copy is mocked only outside generic functions"
           : variadic   ? "it takes a variable number of arguments"
           : blocks_mocks(sym->decl) || blocks_mocks(body) ? "an attribute tells the C compiler what it does"
                                                           : "";
}
```

After the namespace:

```cpp
const Symbol *mock_function(const Expr &expr) {
    const Expr *callee = expr.lhs;
    const Symbol *sym = callee != nullptr && callee->kind == ExprKind::Name ? callee->name.sym : nullptr;
    bool in_std_test = sym != nullptr && sym->module != nullptr && sym->module->name == "std::test";

    return in_std_test && (sym->name == "mock" || sym->name == "unmock") ? sym : nullptr;
}

void check_mock(Program &program, const Expr &call, const Decl *caller) {
    const Symbol *function = mock_function(call);

    if (function == nullptr) {
        return;
    }

    bool mocks = function->name == "mock";

    if (!program.is_test_build() || call.args.size() != (mocks ? 2U : 1U) || call.args[0]->kind != ExprKind::Name) {
        error(call.lhs->loc, "mock(function, fake) and unmock(function) take a function's name and "
                             "work only in cove test (spec 7.9)");

        return;
    }

    const NamePath &target = call.args[0]->name;

    if (std::string why = mock_refusal(program, target, caller); !why.empty()) {
        error(target.loc(), "cannot mock '" + target.spelling() + "': " + why +
                                "; put a Cove function in between and mock that (spec 7.9)");

        return;
    }

    const SemType *type = call.args[0]->sem;

    // With several results each function returns a struct of its own (spec 7.4), so an adapter calls the fake.
    if (mocks && type->kind == SemKind::Function && type->base->kind == SemKind::Results) {
        const Expr *fake = call.args[1];

        if (fake->kind != ExprKind::Name || fake->name.sym == nullptr || !matches_trait_type(type, fake->sem)) {
            error(fake->loc, "the fake of a function with several results must be the name of a function of type '" +
                                 describe_type(type) + "' (spec 7.9)");
        }
    }

    if (!program.mocks.hooks) {
        return;  // --release has no hooks
    }

    program.mocks.unmocked = function->module->file.get();
    const Symbol *sym = target.sym;

    if (sym != nullptr && sym->definition != nullptr) {
        program.mocks.functions.insert(sym);
    } else {
        program.mocks.c_functions.insert(sym != nullptr ? sym->c_name : target.spelling());
    }

    if (sym != nullptr) {
        std::vector<Param> &params = (sym->definition != nullptr ? sym->definition : sym->decl)->type->params;

        // The hook and the adapter pass each parameter on by its name.
        for (size_t i = 0; i < params.size(); i++) {
            if (params[i].name.name.empty()) {
                params[i].name.name = "cove_p" + std::to_string(i) + "__";
            }
        }
    }
}
```

`tests.h` declares `mock_function` ("The function of std::test that `expr` calls when that is mock or unmock (spec 7.9), else null.") and `check_mock` ("Check `call`, in `caller`'s body (null at file scope), if it calls mock or unmock, and record what it mocks where mocks have hooks (spec 7.9).").

### Smaller edits

`src/sema/lookup.cpp`, in `lookup_exported`, replacing `if (found[0]->is_static) {` and keeping its error as the `else if` branch:

```cpp
    if (found[0]->is_static && from.is_test_file) {
        for (const auto &[own_name, own] : target.scope.symbols) {
            own->is_reached |= own->is_static && (own.get() == found[0] || found[0]->is_generic());
        }
    } else if (found[0]->is_static) {
```

Its declaration's comment in `lookup.h` ends: "or that target's own declaration is static and `from`, the module that names it, is no test file of a test build. A test file reaches it (spec 7.8), and with a static generic every static of target, since the generic's copy in the test file names them."

`src/sema/collect.cpp`, the end of `ModuleTypeOracle::names_generic_function`:

```cpp
    auto visible = [&](const Symbol *sym) { return !sym->is_static || _module.is_test_file; };

    return std::ranges::any_of(found, [&](const Symbol *sym) { return visible(sym) && is_generic_function(sym); });
```

`src/backend/c_printer.cpp`, `storage_text`, after `std::string out = …;`, and the `static` and `inline` lines:

```cpp
    // A static that a test file reaches has external linkage, and as in an exported function no `inline` (spec 7.8).
    const Symbol *sym = group.decls.empty() ? nullptr : group.decls.front()->sym;
    bool reached = sym != nullptr && sym->is_reached;
    …
    out += (group.storage & STORAGE_STATIC) != 0 && !reached ? "static " : "";
    …
    out += group.is_inline && with_inline && !reached ? "inline " : "";
```

`call_text` starts with:

```cpp
    if (const Symbol *mock = mock_function(*expr)) {
        return mock_text(*expr, mock->name == "mock");
    }
```

`declarator_entry_text`, the initializer:

```cpp
    if (decl->init != nullptr) {
        // A file-scope, static or constexpr object's value is fixed before a test runs (spec 7.9).
        active_instances().in_static_initializer =
            decl->sym != nullptr || (decl->group->storage & (STORAGE_STATIC | STORAGE_CONSTEXPR)) != 0;
        out += " = " + initializer_text(decl->init);
        active_instances().in_static_initializer = false;
    }
```

`expr_text`'s `ExprKind::Name` case returns `use_text(expr->name)`. The file includes `sema/tests.h`.

`src/backend/c_statements.cpp`:

```cpp
/** `return (struct f__ret){ cove_r__._0, … };`: the results temporary's values in `function`'s struct (spec 7.4). */
std::string returned_results(const Decl &function) {
    std::string fields;

    for (size_t i = 0; i < function.group->base->results.size(); i++) {
        fields += (i > 0 ? ", " : "") + std::string(RESULTS_TEMPORARY) + "._" + std::to_string(i);
    }

    return "return (" + results_struct_type(function) + "){ " + fields + " };";
}

// results_return_text's else branch, in place of its loop over `types`:
        out += std::string("auto ") + RESULTS_TEMPORARY + " = " + expr_text(stmt->expr) + "; ";

        return out + returned_results(*stmt->results_function) + " }";

/** Emit a compound statement whose `{` continues the current line, followed on that line by `first`. */
void emit_compound(CWriter &out, const Stmt *stmt, int indent, const std::string &first = "") {
    out.write("{" + first + "\n");
    …

std::string forwarded_return_text(const Decl &function, const std::string &callee) {
    std::string arguments;

    for (const Param &param : function.type->params) {
        arguments += (arguments.empty() ? "" : ", ") + param.name.name;
    }

    std::string call = callee + "(" + arguments + ")";

    if (function.group->base->kind == TypeKind::Results) {
        return std::string("auto ") + RESULTS_TEMPORARY + " = " + call + "; " + returned_results(function);
    }

    return function.returns_void ? call + "; return;" : "return " + call + ";";
}

// emit_function_definition's last line:
    emit_compound(out, function.body, 0, hook_prologue(function));
```

`src/backend/emit_c.cpp`:

```cpp
// emit_types_header, before out.write("\n#endif\n"):
    for (const std::string &hook : program.mocks.used_hooks) {
        out.write("extern void (*" + hook + ")(void);\n");
    }

// emit_declarations, the loop's start:
        // A reached static is declared in the header, but its always-inline copy stays in its module (spec 7.8).
        if (statics && sym->is_reached && sym->definition != nullptr && sym->definition->forced_copy) {
            out.write(inline_copy_head(*sym->definition, true) + ";\n");
        }

        bool internal = sym->is_static && !sym->is_reached;

        if (internal != statics || (statics && sym->definition == nullptr) || sym->is_generic()) {

// …its forced copy's prototype: `if (forced && sym->is_static == statics) {`
// …and before `} else if (sym->kind == SymbolKind::Variable) {`:
        } else if (sym->is_reached && (primary_decl(*sym)->group->storage & STORAGE_CONSTEXPR) != 0) {
            // constexpr gives internal linkage (C23 6.2.2), so the header defines a reached one (spec 7.8).
            out.write("[[maybe_unused]] " + group_text(*primary_decl(*sym)->group, 0) + "\n");

// …in the variable branch:
            // `extern int table[];` can be declared again, which a test file that reaches it needs.
            bool unsized = sym->is_reached && decl->type->kind == TypeKind::Array &&
                           !has_unrepeatable_type(decl->type->base);

            if ((unsized || !has_unrepeatable_type(decl->type)) && !constexpr_static) {

// emit_generic_copies, before its return:
    // Adapters call fakes and copies, which are declared by now.
    prototypes.write(instances.adapters);

// emit_definition, the variant's head:
        bool internal = decl.sym->is_static && !decl.sym->is_reached;
        emit_function_definition(out, decl, va_variant_head(decl, internal ? "static " : ""));

// emit_top_level_group, before its last `if`:
    const Symbol *sym = group.decls.front()->sym;
    bool in_header = sym != nullptr && sym->is_reached && (group.storage & STORAGE_CONSTEXPR) != 0;

    if (all_prototypes || in_header || ((group.storage & STORAGE_EXTERN) != 0 && no_initializers)) {

// emit_test_main, after its #include loop; its comment becomes "A test build's main: the hooks of its mocks and the
// table of its tests, by `module::name`, for std::test::run."
    for (const std::string &hook : program.mocks.used_hooks) {
        out += "void (*" + hook + ")(void);\n";
    }

// emit_program:
    Instances instances(program.types, program.impls, program.mocks);
    …
    program.mocks.c_functions.clear();  // the hooks are declared after the type definitions, which need only types
    std::string types = emit_types_header(program, order, instances);
```

`src/backend/instances.h` and `.cpp` (`struct Mocks;` forward-declared, `program.h` included in the `.cpp`):

```cpp
    Instances(TypeTable &types, const ImplTable &impls, Mocks &mocks) : mocks(mocks), _types(types), _impls(impls) {}

    /** The program's mocks, with the hooks printing uses (spec 7.9). */
    Mocks &mocks;

    /** The adapters of the mocks the module being printed makes (spec 7.9); cleared by start_module. */
    std::string adapters;

    /** While true, a static initializer prints, which cannot test a hook (spec 7.9). */
    bool in_static_initializer = false;

// start_module: adapters.clear();
// copy_name, inside the `if` that registers a new copy, after the loop over `args`:
        // An always-inline copy tests its ordinary copy's hook, by that copy's type (spec 7.9).
        if (always && mocks.functions.contains(&generic)) {
            (void)copy_name(generic, args, nullptr);
        }
```

`src/sema/resolve.cpp`:

```cpp
// resolve_impl_path, after the c_struct_behind branch:
        } else if (_names_target && head->kind == SymbolKind::Typedef) {
            // mock's `T::m`, where the typedef T names a built-in or pointer type (spec 3.8, 7.9)
            const SemType *named = impl_head_type(*head->module, *head->decl->type, _types);
            resolve_type_path(path, named != nullptr ? impl_type_symbol(_impls, named) : nullptr, rest);

// resolve_type_function, after its lookup (and its comment gains "; as mock's target, a method if there is no such
// static function (spec 7.9)"):
        if (_names_target && found.outcome == ImplLookup::Outcome::NotFound) {
            found = lookup_impl_function(_impls, type, name, _module, ImplFunctionKind::Method, generic);
        }

// report_ambiguous_static:
        bool method = candidates.front()->decl->has_self;  // only mock's target finds methods (spec 7.9)
        …
            calls += (calls.empty() ? "" : " or ") + ("'" + type + "::" + trait + "::" + name + (method ? "'" : "()'"));
        …
        error(path.loc(), (method ? "method '" : "static function '") + name + "' of '" + type + "' is defined by " +
                              "more than one trait (" + traits + "); " + (method ? "name" : "call") + " it as " +
                              calls + " (spec 3.4)");

// bind_trait_function, now `void … const`:
        } else if (declared->has_self && !_names_target) {
        …
        } else if (it->second->decl->has_self && !declared->has_self) {

// resolve_expr's loop over the arguments:
        for (Expr *arg : expr->args) {
            _names_target = arg == expr->args.front() && mock_function(*expr) != nullptr;
            resolve_expr(arg);
            _names_target = false;
        }
```

`src/parse/parser.cpp`: `at_call_type_args(bool as_value)` returns `end != 0 && (at("(", end) || (as_value && (at(",", end) || at(")", end))))`, its comment gaining "or, where the name may be a value, by a `,` or `)`, which C allows after no `>`"; the constructor initializes `_in_test_file(module.is_test_file)`; `parse_expr.cpp:431` passes `_in_test_file`.

`src/sema/c_headers.cpp`, after `is_must_use`:

```cpp
/**
 * True for a function its header says does not return: libclang shows GNU's attribute at the end of the function's
 * type, and `_Noreturn` and `[[noreturn]]` only in the declaration it prints, which a body may follow.
 */
bool is_noreturn(CXCursor function) {
    std::string type = take(clang_getTypeSpelling(clang_getCursorType(function)));
    std::string text = take(clang_getCursorPrettyPrinted(function, nullptr));
    std::string_view head = std::string_view(text).substr(0, text.find('{'));

    return type.ends_with("__attribute__((noreturn))") || head.find("_Noreturn") != std::string_view::npos ||
           head.find("[[noreturn]]") != std::string_view::npos;
}

// record:
        bool function = kind == CXCursor_FunctionDecl;
        out.values[name] = CName{convert(clang_getCursorType(cursor)), function && is_must_use(cursor),
                                 function && is_noreturn(cursor)};
```

The cache line of a name gets the flag after `must_use`, written and read in that order.

`src/sema/check.cpp`: `Checker::Checker(Program &program) : _program(program), _types(program.types), _impls(program.impls), _c_macros(program.c_macros) {}`, its comment "Create a checker of `program` that allocates types in its table, finds impl functions in its impls and leaves to C the struct members that its C macros name."; `check_types` makes `Checker checker(program);`. `check_expr.cpp` calls `check_mock(_program, *expr, _function);` after `note_call(expr);` and includes `sema/tests.h`.

---

## Addendum: std::test

The edits to `cove-test`'s `lib/std/test.cove`:

- After `static thread_local char details[DETAILS_MAX];`: `static thread_local Error stopped_by;`, then the two declarations of Public API, then:

  ```cove
  /** Whether two texts have the same bytes: not Str's equals, which a test may mock. */
  static bool same_bytes(Str a, Str b) {
      return a.len == b.len && (a.len == 0 || memcmp(a.data, b.data, a.len) == 0);
  }
  ```

- In `print_failure`, between the two `fflush` calls and `if (outcome == FATAL || expecting)`:

  ```cove
      // Last, as a test may mock what message calls: the failure is counted and printed by now.
      if (stopped_by.code != 0) {
          fprintf(stderr, "  error: ");
          fprintf(stderr, "%s\n", error::message(stopped_by) ?? "(null)");
      }
  ```

- `succeeded`: `if (!e.failed())` becomes `if (e.code == 0) {    // not failed(), which a test may mock`, and its `snprintf(details, …, error::message(e));` becomes `stopped_by = e;`, before `count_failure();`.
- `equal_text`: `got.equals(expected)` becomes `same_bytes(got, expected)`.
- `equal_c_text`: `equal_text(string::view(got), string::view(expected))` becomes `equal_text((Str){ got, strlen(got) }, (Str){ expected, strlen(expected) })`.
- `on_abort`'s body becomes `_Exit(failures != 0 ? EXIT_FAILURE : (int)pass_status);`, so an abort after a failed check, also inside a mocked function that `print_failure` calls, fails.

---

## Addendum: The feature's test

The whole of `tests/project/test_mocks.sh`, as tested with gcc 13 and clang 18. It takes about 13 seconds.

```sh
source "$(dirname "$0")/lib.sh"
ulimit -c 0

# Mocks and access to statics in cove test (spec 7.8, 7.9, docs/std/test.md). The totals are fixed. The last part
# removes the mocks from the same tests, so that a test that would pass without its mock fails here.
mkdir sensor
cat >sensor/sensor.h <<'C'
#pragma once
int sensor_read(int id);
int sensor_twice(int id);
int sensor_log(const char *format, ...);
__attribute__((const)) int sensor_scale(int x);
void sensor_fatal(void) __attribute__((noreturn));
_Noreturn void sensor_stop(void);
[[noreturn]] void sensor_halt(void);
#define SENSOR_READ(id) sensor_read(id)
static inline int sensor_peek(int id) { return sensor_read(id) + 1; }
C
cat >sensor/sensor.c <<'C'
#include "sensor.h"
#include <stdlib.h>
int sensor_read(int id) { return id; }
int sensor_twice(int id) { return sensor_read(id) * 2; }
int sensor_log(const char *format, ...) { (void)format; return 1; }
int sensor_version(void) { return 1; }    // declared only by dep.cove's binding
int sensor_scale(int x) { return x; }
void sensor_fatal(void) { exit(3); }
void sensor_stop(void) { exit(3); }
void sensor_halt(void) { exit(3); }
C
"${CC:-cc}" -std=c2x -c sensor/sensor.c -o sensor/sensor.o
cat >cove.project <<'TOML'
[project]
name = "app"
[build]
cflags = ["-Isensor"]
ldflags = ["sensor/sensor.o"]
TOML

cat >source/dep.cove <<'COVE'
import std::io;
import std::ops;
import std::vec;
import std::libc::varargs;
import c "sensor.h";
import c "stdio.h";
import c "stdlib.h";
import c "string.h";
import c "time.h";
import c "unistd.h";
import c "sys/stat.h";
import c "pthread.h" link "pthread";

struct Conn {
    int fd;
}

impl Conn {
    int send(int n) { return self.fd + n; }
    int send_twice(int n) { return self.send(n) + self.send(n); }
}

trait Read { int take() const; }
trait Peek { int take() const; }

impl Read for Conn { int take() const { return 1; } }
impl Peek for Conn { int take() const { return 2; } }
impl ops::Eq for Conn { bool equals(const Self *other) const { return self.fd == other.fd; } }

typedef const char *Text;

impl Text {
    int width() { return *self == nullptr ? 0 : 1; }
}

struct Box<T> {
    T value;
}

impl<T> Box<T> {
    T get() const { return self.value; }
    (T, bool) checked() const { return self.value, true; }
}

impl Box<char> {
    char get() const { return 'o'; }
}

int plain(int x) { return x + 1; }
inline int hinted(int x) { return x + 1; }
(int, bool) parse(int x) { return x, true; }
int unnamed(int) { return 1; }
int calls;
void effect(int n) { calls += n; }
T twice<T>(T x) { return x; }
(T, bool) pair<T>(T x) { return x, true; }
int read_of<T: Read>(const T *x) { return x.take(); }
T held<T>(const Box<T> *box) { return box.get(); }
(int, bool) maybe(int) { return 1, true; }
[[export("sensor_version")]] int version();

static int seen;
static int hidden(int x) { return x + 1; }
static inline int hidden_inline(int x) { return hidden(x); }
static int squared(int x) { return x * x; }
static (int, bool) hidden_pair(int x) { return x, true; }
static int hidden_count(const char *format, ...args) {
    (void)args;

    return (int)strlen(format);
}
static T hidden_same<T>(T x) {
    seen++;

    return x;
}
static int limit = 5;
static const int weights[] = { 1, 2, 3 };
static int grid[2][3] = { { 1, 2, 3 }, { 4, 5, 6 } };
static const int cap = 4;
static thread_local int depth = 1;
static int (*const table[])(int) = { plain };

int via_plain() { return plain(1); }
int via_hinted() { return hinted(14); }
int via_table() { return table[0](1); }
int via_pointer() {
    int (*f)(int) = &plain;

    return f(1);
}
int via_forced() {
    [[inline]] int a = plain(1);
    [[inline]] int b = squared(2);

    return a + b - 4;
}
int via_hidden() { return hidden(1); }
int via_hidden_inline() { return hidden_inline(1); }
int via_hidden_same() { return hidden_same<int>(3); }
bool in_limit(int n) { return n <= limit && n < cap * grid[1][2] && depth > 0 && n < weights[2] * 8; }
int via_method() {
    Conn c = { 3 };

    return c.send_twice(1);
}
int via_bound() {
    Conn c = { 3 };

    return read_of<Conn>(&c);
}
bool via_operator() {
    Conn a = { 1 };
    Conn b = { 1 };

    return a == b;
}
int via_text() {
    Text t = "x";

    return t.width();
}
int via_twice() { return twice<int>(7); }
int via_twice_forced() {
    [[inline]] int a = twice<int>(7);

    return a;
}
int via_box() {
    Box<int> b = { 4 };

    return b.get();
}
char via_box_char() {
    Box<char> b = { 'b' };

    return held<char>(&b);
}
int via_checked() {
    Box<int> b = { 4 };
    [[inline]] int v, bool ok = b.checked();

    return ok ? v : -1;
}
int via_parse() {
    int v, bool ok = parse(3);

    return ok ? v : -1;
}
int via_parse_forced() {
    [[inline]] int v, bool ok = parse(3);

    return ok ? v : -1;
}
int via_pair() {
    int v, bool ok = pair<int>(3);

    return ok ? v : -1;
}
int via_hidden_pair() {
    int v, bool ok = hidden_pair(3);

    return ok ? v : -1;
}
int via_unnamed() { return unnamed(0); }
int via_maybe() {
    int v, bool ok = maybe(0);

    return ok ? v : -1;
}
[[gnu::format(printf, 2, 0)]] int vformat(char *out, const char *format, va_list args) {
    return vsnprintf(out, 8, format, args);
}
[[gnu::format(printf, 2, 3)]] int formatted(char *out, const char *format, ...args) {
    return vformat(out, format, args);
}
int via_format() {
    char out[8];

    return formatted(out, "%d", 5);
}
int via_version() { return version(); }
int via_atoi() { return atoi("1"); }
inline int via_abs(int x) { return abs(x); }
long via_time() { return (long)time(nullptr); }
int via_write() { return (int)write(1, "", 0); }
int via_strlen(const char *s) { return (int)(strlen(s) + strlen(s)); }
int via_scale(int x) { return sensor_scale(x) + sensor_scale(x); }
int via_log() { return sensor_log("%d", 1); }
int via_peek() { return sensor_peek(1); }
int via_macro() { return SENSOR_READ(1); }
int via_library() { return sensor_twice(1); }
int via_stat() {
    struct stat info = {};

    return stat("/", &info);
}
int shadow(int time) { return time; }
bool can_open() {
    io::File *f, io::Error e = io::open_file("/dev/null", io::READ);

    if (e.failed()) {
        return false;
    }

    (void)f.close();

    return true;
}
bool can_push() {
    vec::Vec<int> v = {};
    bool pushed = !v.push(1).failed();
    v.free();

    return pushed;
}
static void *thread_body([[maybe_unused]] void *arg) {
    calls = plain(1);

    return nullptr;
}
int via_thread() {
    pthread_t thread;

    if (pthread_create(&thread, nullptr, thread_body, nullptr) != 0) {
        return -1;
    }

    pthread_join(thread, nullptr);

    return calls;
}
COVE

cat >source/names.cove <<'COVE'
import c "stdlib.h";
import c "time.h";
import c "unistd.h";

struct Reading {
    int time;
}

int atoi(const char *text) { return text[0] - '0'; }

int same_names() {
    enum { abs = 3 };
    int write = 1;
    Reading reading = { .time = 7 };

    return abs + write + reading.time + atoi("4");
}
COVE

cat >source/mocking.cove <<'COVE'
import dep;
import std::test;

static int eight([[maybe_unused]] int x) { return 8; }

// A helper module of the tests may mock too.
void mock_plain() { test::mock(dep::plain, eight); }
COVE

cat >source/untouched.cove <<'COVE'
static int step(int x) { return x * 3; }

int untouched(int x) { return step(x) + 1; }
COVE

cat >source/statics_test.cove <<'COVE'
import dep { hidden, hidden_pair };
import untouched;
import names;
import std::mem;
import std::test;

// Passes with and without hooks: the statics, and every function as it is when no test has mocked it.
[[test]] void statics() {
    test::equal<int>(hidden(41), 42);
    test::equal<int>(dep::hidden_inline(1), 2);
    test::equal<int>(dep::hidden_count("ab"), 2);
    int v, bool ok = hidden_pair(5);
    test::check(ok && v == 5);
    test::equal<int>(dep::squared(4), 16);
    int before = dep::seen;
    test::equal<int>(dep::hidden_same<int>(3), 3);
    test::equal<int>(dep::seen, before + 1);
    test::equal<int>(dep::weights[2] + dep::grid[1][0] + dep::cap + dep::depth, 12);
    dep::limit = 1;
    test::check(!dep::in_limit(2));
    test::equal<int>(untouched::untouched(1), 4);
    test::equal<int>(names::same_names(), 15);
    test::check(mem::heap_functions.allocate == mem::heap_allocate);
}

[[test]] void nothing_leaks() {
    test::equal<int>(dep::via_plain() + dep::via_method() + dep::via_twice() + dep::via_parse(), 20);
    test::equal<int>(dep::via_version() + dep::via_atoi() + dep::via_abs(-1), 3);
    test::equal<int>(dep::shadow(7), 7);
}
COVE

cat >source/mocks_test.cove <<'COVE'
import dep;
import mocking;
import names;
import std::test;
import std::error;
import std::io;
import c "stdarg.h";
import c "sensor.h";
import c "stdio.h";
import c "stdlib.h";
import c "string.h";
import c "time.h";
import c "unistd.h";
import c "sys/stat.h";

typedef const char *CText;

static int fake_calls;

static int no_format([[maybe_unused]] char *out, [[maybe_unused]] size_t n, [[maybe_unused]] const char *format, [[maybe_unused]] va_list args) { return 0; }
static int vformat_nine([[maybe_unused]] char *out, [[maybe_unused]] const char *format, [[maybe_unused]] va_list args) { return 9; }
static int nine([[maybe_unused]] int x) { return 9; }
static int nine_of_none() { return 9; }
static int counted([[maybe_unused]] int x) {
    fake_calls++;

    return 9;
}
static int hundred([[maybe_unused]] dep::Conn *c, [[maybe_unused]] int n) { return 100; }
static int forty([[maybe_unused]] const dep::Conn *c) { return 40; }
static bool never([[maybe_unused]] const dep::Conn *a, [[maybe_unused]] const dep::Conn *b) { return false; }
static int wide([[maybe_unused]] CText *text) { return 80; }
static int box_forty([[maybe_unused]] const dep::Box<int> *b) { return 40; }
static char box_x([[maybe_unused]] const dep::Box<char> *b) { return 'x'; }
static (int, bool) box_fake([[maybe_unused]] const dep::Box<int> *b) { return 40, true; }
static (int, bool) refuses([[maybe_unused]] int x) { return 0, false; }
static (io::File *, error::Error) no_file([[maybe_unused]] const char *path, [[maybe_unused]] io::Mode mode) {
    return nullptr, (error::Error){ error::UNKNOWN, error::STD };
}
static void record(int n) { fake_calls = n; }
static int text_nine([[maybe_unused]] const char *s) { return 9; }
static time_t at_100([[maybe_unused]] time_t *t) { return 100; }
static ssize_t no_write([[maybe_unused]] int fd, [[maybe_unused]] const void *p, [[maybe_unused]] size_t n) { return -1; }
static size_t counted_length([[maybe_unused]] const char *s) {
    fake_calls++;

    return 10;
}
static int log_nine([[maybe_unused]] const char *format, ...) { return 9; }
static int no_stat([[maybe_unused]] const char *path, [[maybe_unused]] struct stat *info) { return -1; }
static void *no_memory([[maybe_unused]] size_t size) { return nullptr; }
static void *no_resize([[maybe_unused]] void *p, [[maybe_unused]] size_t size) { return nullptr; }
static int plain_spy(int x) {
    test::unmock(dep::plain);
    int real = dep::plain(x);
    test::mock(dep::plain, plain_spy);

    return real + 100;
}

[[test]] void function() { test::mock(dep::plain, nine); test::equal<int>(dep::via_plain(), 9); }
[[test]] void inline_function() { test::mock(dep::hinted, nine); test::equal<int>(dep::via_hinted(), 9); }
[[test]] void forced() { test::mock(dep::plain, nine); test::equal<int>(dep::via_forced(), 9); }
[[test]] void forced_static() { test::mock(dep::squared, nine); test::equal<int>(dep::via_forced(), 7); }
[[test]] void pointer() { test::mock(dep::plain, nine); test::equal<int>(dep::via_pointer(), 9); }
[[test]] void table() { test::mock(dep::plain, nine); test::equal<int>(dep::via_table(), 9); }
[[test]] void thread() { test::mock(dep::plain, nine); test::equal<int>(dep::via_thread(), 9); }
[[test]] void void_function() {
    test::mock(dep::effect, record);
    dep::effect(4);
    test::check(fake_calls == 4 && dep::calls == 0);
}
[[test]] void static_function() { test::mock(dep::hidden, nine); test::equal<int>(dep::via_hidden(), 9); }
[[test]] void static_inline() { test::mock(dep::hidden_inline, nine); test::equal<int>(dep::via_hidden_inline(), 9); }
[[test]] void static_generic() { test::mock(dep::hidden_same<int>, nine); test::equal<int>(dep::via_hidden_same(), 9); }
[[test]] void unnamed() { test::mock(dep::unnamed, nine); test::equal<int>(dep::via_unnamed(), 9); }
[[test]] void method() { test::mock(dep::Conn::send, hundred); test::equal<int>(dep::via_method(), 200); }
[[test]] void trait_method() { test::mock(dep::Conn::dep::Read::take, forty); test::equal<int>(dep::via_bound(), 40); }
[[test]] void operator() { test::mock(dep::Conn::equals, never); test::check(!dep::via_operator()); }
[[test]] void pointer_method() { test::mock(CText::width, wide); test::equal<int>(dep::via_text(), 80); }
[[test]] void generic() { test::mock(dep::twice<int>, nine); test::equal<int>(dep::via_twice(), 9); }
[[test]] void forced_generic() { test::mock(dep::twice<int>, nine); test::equal<int>(dep::via_twice_forced(), 9); }
[[test]] void generic_method() { test::mock(dep::Box<int>::get, box_forty); test::equal<int>(dep::via_box(), 40); }
[[test]] void hiding_method() { test::mock(dep::Box<char>::get, box_x); test::equal<char>(dep::via_box_char(), 'x'); }
[[test]] void results() { test::mock(dep::parse, refuses); test::equal<int>(dep::via_parse(), -1); }
[[test]] void forced_results() { test::mock(dep::parse, refuses); test::equal<int>(dep::via_parse_forced(), -1); }
[[test]] void static_results() { test::mock(dep::hidden_pair, refuses); test::equal<int>(dep::via_hidden_pair(), -1); }
[[test]] void generic_results() { test::mock(dep::pair<int>, refuses); test::equal<int>(dep::via_pair(), -1); }
[[test]] void forced_generic_results() { test::mock(dep::Box<int>::checked, box_fake); test::equal<int>(dep::via_checked(), 40); }
[[test]] void std_results() { test::mock(io::open_file, no_file); test::check(!dep::can_open()); }
[[test]] void binding() { test::mock(dep::version, nine_of_none); test::equal<int>(dep::via_version(), 9); }
[[test]] void c_function() { test::mock(atoi, text_nine); test::equal<int>(dep::via_atoi(), 9); }
[[test]] void c_in_inline() { test::mock(abs, nine); test::equal<int>(dep::via_abs(-1), 9); }
[[test]] void c_clock() { test::mock(time, at_100); test::equal<long>(dep::via_time(), 100); }
[[test]] void c_syscall() { test::mock(write, no_write); test::equal<int>(dep::via_write(), -1); }
[[test]] void c_variadic() { test::mock(sensor_log, log_nine); test::equal<int>(dep::via_log(), 9); }
[[test]] void c_header_inline() { test::mock(sensor_peek, nine); test::equal<int>(dep::via_peek(), 9); }
[[test]] void c_and_struct_name() { test::mock(stat, no_stat); test::equal<int>(dep::via_stat(), -1); }
[[test]] void c_pure() {
    test::mock(strlen, counted_length);
    test::equal<int>(dep::via_strlen("xy"), 20);
    test::equal<int>(fake_calls, 2);
}
[[test]] void c_const() {
    test::mock(sensor_scale, counted);
    test::equal<int>(dep::via_scale(1), 18);
    test::equal<int>(fake_calls, 2);
}
[[test]] void no_allocation() {
    test::mock(malloc, no_memory);
    test::mock(realloc, no_resize);
    test::check(!dep::can_push());
}
[[test]] void c_format() { test::mock(vsnprintf, no_format); test::equal<int>(dep::via_format(), 0); }
[[test]] void format() { test::mock(dep::vformat, vformat_nine); test::equal<int>(dep::via_format(), 9); }
[[test]] void unnamed_results() { test::mock(dep::maybe, refuses); test::equal<int>(dep::via_maybe(), -1); }
[[test]] void in_helper_module() {
    mocking::mock_plain();
    test::equal<int>(dep::via_plain(), 8);
}
[[test]] void c_names_elsewhere() {
    test::mock(atoi, text_nine);
    test::mock(abs, nine);
    test::mock(write, no_write);
    test::equal<int>(dep::via_atoi() + names::same_names(), 24);
}
[[test]] void spy() {
    test::mock(dep::plain, plain_spy);
    test::equal<int>(dep::via_plain() + dep::via_plain(), 204);
}
[[test]] void unmocked() {
    test::mock(dep::plain, nine);
    test::check(dep::via_plain() == 9);
    test::unmock(dep::plain);
    test::equal<int>(dep::via_plain(), 2);
}
[[test]] void c_calls_c() {
    test::mock(sensor_read, nine);
    test::equal<int>(dep::via_macro() + dep::via_library(), 3);    // a limit: both still call the real one
    test::equal<int>(sensor_read(1), 9);
}
COVE

STRICT=(--cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra --cflag -Wstrict-prototypes
    --cflag -Wmissing-prototypes --cflag -Wmissing-declarations --cflag -Wold-style-definition
    --cflag -Wredundant-decls --cflag -Wcast-qual --cflag -Wwrite-strings --cflag -Wundef --cflag -Wformat=2)
probe='int main(void) { double d = 1; auto p = &d; return (int)*p - 1; }'

# expect TEXT: the last run's output contains TEXT.
expect() {
    [[ $out == *"$1"* ]] || { printf 'no "%s" in:\n%.5000s\n' "$1" "$out" >&2; return 1; }
}

mocked=$(grep -c '^\[\[test\]\]' source/mocks_test.cove)

for cc in gcc clang; do
    echo "$probe" | "$cc" -std=c2x -pedantic-errors -Werror -fsyntax-only -x c - 2>/dev/null || continue

    # The optimized debug build is linked with LTO, as clang needs the flag at the link too.
    for options in "" "--cflag -O2" "--release"; do
        cp cove.project project.keep

        if [ "$options" = "--cflag -O2" ]; then
            printf '[profile.debug]\nlto = true\n' >>cove.project
        fi

        # $options is unquoted on purpose: it holds zero or more separate options.
        out=$(timeout 90 "$COVE" test $options --timeout 5 --cc "$cc" "${STRICT[@]}" 2>&1 </dev/null) || true
        cp project.keep cove.project

        if [ "$options" = --release ]; then
            expect "2 passed, 0 failed, $mocked skipped"
            expect "skipped: mocks are off under --release"
            test "$(cat build/release-test/c/*.c build/release-test/c/*.h | grep -c '__mock__')" = 0
        else
            expect "$((mocked + 2)) passed, 0 failed, 0 skipped"
        fi
    done
done

# A module with no mocked function has the C it has without mocks, and a changed set of mocks rebuilds.
"$COVE" test >/dev/null
cp build/debug-test/c/untouched.c untouched.c
cp source/mocks_test.cove mocks.keep

# The same tests without their mocks: all fail.
sed -i 's/test::mock([^;]*);//; s/mocking::mock_plain();//' source/mocks_test.cove
out=$("$COVE" test 2>/dev/null) || true
expect "2 passed, $mocked failed, 0 skipped"
cmp untouched.c build/debug-test/c/untouched.c
cp mocks.keep source/mocks_test.cove
"$COVE" test >passing
grep -q "^$((mocked + 2)) passed" passing

# The example of docs/std/test.md.
mkdir -p example/source
printf '[project]\nname = "example"\n' >example/cove.project
cat >example/source/net.cove <<'COVE'
import c "time.h";

struct Conn {
    int fd;
}

impl Conn {
    int send(int n) { return self.fd + n; }
}

int send_twice() {
    Conn c = { 3 };

    return c.send(1) + c.send(2);
}

long uptime() { return time(nullptr) - 100; }

static int retries(int failures) { return failures + 1; }
COVE
cat >example/source/net_test.cove <<'COVE'
import net;
import std::test;
import c "time.h";

static int hundred([[maybe_unused]] net::Conn *c, [[maybe_unused]] int n) { return 100; }
static time_t at_200([[maybe_unused]] time_t *t) { return 200; }

[[test]] void sends_twice() {
    test::mock(net::Conn::send, hundred);    // a method
    test::equal<int>(net::send_twice(), 200);
}

[[test]] void reads_the_clock() {
    test::mock(time, at_200);                // a C function
    test::equal<long>(net::uptime(), 100);
}

[[test]] void white_box() {
    test::equal<int>(net::retries(41), 42);  // a static function
}
COVE
(cd example && "$COVE" test "${STRICT[@]}" | grep -q '^3 passed, 0 failed, 0 skipped$')
(cd example && "$COVE" test --release "${STRICT[@]}" | grep -q '^1 passed, 0 failed, 2 skipped$')

# std::test reports under mocks of what it and what it calls use.
mkdir -p runtime/source
cd runtime
printf '[project]\nname = "runtime"\n' >cove.project
cat >source/runtime_test.cove <<'COVE'
import std::test;
import std::error;
import c "stdio.h";
import c "stdlib.h";
import c "string.h";
import c "stdarg.h";
import c "unistd.h";

static int no_print([[maybe_unused]] FILE *f, [[maybe_unused]] const char *format, ...) { return 0; }
static int no_format([[maybe_unused]] char *out, [[maybe_unused]] size_t n, [[maybe_unused]] const char *format, ...) { return 0; }
static int no_vformat([[maybe_unused]] char *out, [[maybe_unused]] size_t n, [[maybe_unused]] const char *format, [[maybe_unused]] va_list args) { return 0; }
static size_t no_length([[maybe_unused]] const char *s) { return 0; }
static int all_equal([[maybe_unused]] const void *a, [[maybe_unused]] const void *b, [[maybe_unused]] size_t n) { return 0; }
static ssize_t no_write([[maybe_unused]] int fd, [[maybe_unused]] const void *p, [[maybe_unused]] size_t n) { return -1; }
static void *no_memory([[maybe_unused]] size_t size) { return nullptr; }
static char *no_text([[maybe_unused]] int code) { return nullptr; }
static bool succeeds([[maybe_unused]] const error::Error *e) { return false; }
static const char *no_message([[maybe_unused]] error::Error e) { return nullptr; }

static void mock_all() {
    test::mock(fprintf, no_print);
    test::mock(snprintf, no_format);
    test::mock(vsnprintf, no_vformat);
    test::mock(strlen, no_length);
    test::mock(memcmp, all_equal);
    test::mock(write, no_write);
    test::mock(malloc, no_memory);
    test::mock(strerror, no_text);
    test::mock(error::Error::failed, succeeds);
    test::mock(error::message, no_message);
}

[[test]] void check_fails() { mock_all(); test::check(test::opaque<int>(1) == 2); }
[[test]] void checkf_fails() { mock_all(); test::checkf(test::opaque<int>(1) == 2, "case %d", 7); }
[[test]] void equal_fails() { mock_all(); test::equal<int>(test::opaque<int>(250), 100); }
[[test]] void text_fails() { mock_all(); test::equal_text("a", "b"); }
[[test]] void c_text_fails() { mock_all(); test::equal_c_text("cd", "ef"); }
[[test]] void error_fails() { mock_all(); test::succeeded((error::Error){ 2, error::ERRNO }); }
COVE
out=$("$COVE" test 2>&1) || true
expect "0 passed, 6 failed, 0 skipped"
expect "case 7"
expect "got: 250"
expect 'got: "a" (1 bytes)'
expect 'got: "cd" (2 bytes)'
expect "error: (null)"
cd ..

# What cannot be mocked. The checker's errors come together, so one file holds them.
mkdir -p refused/source
cd refused
printf '[project]\nname = "refused"\n[build]\ncflags = ["-I../sensor"]\n' >cove.project
cat >source/lib.cove <<'COVE'
[[gnu::pure]] int pure_fn(int x) { return x; }
[[gnu::const]] int const_fn(int x) { return x; }
[[gnu::malloc]] void *malloc_fn() { return nullptr; }
[[noreturn]] void stops() { while (true) {} }
int count(const char *format, ...args) { (void)args; return format == nullptr; }
(int, bool) parse(int x) { return x, true; }
T twice<T>(T x) { return x; }
COVE
cat >source/refused_test.cove <<'COVE'
import lib;
import std::test;
import c "sensor.h";
import c "stdlib.h";

static int nine([[maybe_unused]] int x) { return 9; }
static (long, bool) other([[maybe_unused]] int x) { return 1, true; }

static void mock_copy<T>() { test::unmock(lib::twice<T>); }

[[test]] void refused() {
    int local = 0;
    test::mock(lib::pure_fn, nine);
    test::mock(lib::const_fn, nine);
    test::unmock(lib::malloc_fn);
    test::unmock(lib::stops);
    test::unmock(lib::count);
    test::unmock(exit);
    test::unmock(sensor_fatal);
    test::unmock(sensor_stop);
    test::unmock(sensor_halt);
    test::unmock(SENSOR_READ);
    test::unmock(__builtin_abs);
    test::unmock(local);
    test::mock(lib::parse, other);
    test::unmock(nine(1));
    mock_copy<int>();
}
COVE
out=$("$COVE" test 2>&1) && false

for name in pure_fn const_fn malloc_fn stops; do
    expect "cannot mock 'lib::$name': an attribute tells the C compiler"
done

for name in exit sensor_fatal sensor_stop sensor_halt; do
    expect "cannot mock '$name': it does not return"
done

expect "cannot mock 'lib::count': it takes a variable number of arguments"
expect "cannot mock 'SENSOR_READ': it is a macro"
expect "cannot mock '__builtin_abs': Cove sees no C function of that name"
expect "cannot mock 'local': Cove sees no C function of that name"

expect "a generic's copy is mocked only outside generic functions"
expect "must be the name of a function of type"
expect "work only in cove test"
cd ..

# A function that optimization makes a macro, as glibc does toupper, is still only skipped under --release.
mkdir -p optimized/source
printf '[project]\nname = "optimized"\n' >optimized/cove.project
printf 'int fast(int x);\n#ifdef __OPTIMIZE__\n#define fast(x) ((x) + 0)\n#endif\n' >optimized/source/fast.h
printf 'import std::test;\nimport c "fast.h";\n\n[[test]] void t() { test::unmock(fast); }\n' >optimized/source/fast_test.cove
(cd optimized && "$COVE" test --release | grep -q '^0 passed, 0 failed, 1 skipped$')

# case_fails TEXT LIBRARY TEST: cove test fails with TEXT for source/lib.cove and source/lib_test.cove of these texts.
case_fails() {
    rm -rf case
    mkdir -p case/source
    printf '[project]\nname = "case"\n' >case/cove.project
    printf '%b' "$2" >case/source/lib.cove
    printf 'import lib;\nimport std::test;\nimport c "stdlib.h";\n%b' "$3" >case/source/lib_test.cove
    (cd case && fails "$1" "$COVE" test --cc "${CC:-cc}")
}

case_fails "'atoi' is mocked by a test, and a static initializer cannot follow a mock" \
    'import c "stdlib.h";\nstatic int (*const parse)(const char *) = atoi;\nint f() { return parse("1"); }\n' \
    'static int g([[maybe_unused]] const char *s) { return 9; }\n[[test]] void t() { test::mock(atoi, g); }\n'
case_fails "which is static in its module" 'static int one() { return 1; }\ninline int f() { return one(); }\n' \
    '[[test]] void t() { test::equal<int>(lib::one(), 1); }\n'
case_fails "_Generic" 'int f(int x) { return x; }\n' \
    'static long g(long x) { return x; }\n[[test]] void t() { test::mock(lib::f, g); }\n'
case_fails "method 'take' of 'S' is defined by more than one trait" \
    'trait A { int take() const; }\ntrait B { int take() const; }\nstruct S { int v; }\nimpl A for S { int take() const { return 1; } }\nimpl B for S { int take() const { return 2; } }\n' \
    '[[test]] void t() { test::unmock(lib::S::take); }\n'

# A static constexpr object, which clang 18 compiles in no build.
if echo 'constexpr int n = 4;' | gcc -std=c2x -fsyntax-only -x c - 2>/dev/null; then
    mkdir -p fixed/source
    printf '[project]\nname = "fixed"\n' >fixed/cove.project
    printf 'static constexpr int CAP = 4;\n\nint cap() { return CAP; }\n' >fixed/source/lib.cove
    printf 'import lib;\nimport std::test;\n\n[[test]] void t() {\n    int room[lib::CAP] = {};\n    test::equal<int>(lib::cap() + room[3], lib::CAP);\n}\n' >fixed/source/lib_test.cove
    (cd fixed && "$COVE" test --cc gcc "${STRICT[@]}" >/dev/null)
fi

# Outside cove test there is no mock, and a module's statics stay its own.
printf 'import std::test;\n\nint f() { return 1; }\n\nint main() {\n    test::unmock(f);\n    return 0;\n}\n' >outside.cove
fails "work only in cove test" "$COVE" emit outside.cove -d c
printf 'static int hidden() { return 1; }\n' >lib.cove
printf 'import lib;\n\nint main() { return lib::hidden(); }\n' >reach.cove
fails "is static in module" "$COVE" emit reach.cove -d c
```

---

## Notes

[^prototype]: Prototyped on a copy of `cove-test`'s prototype on `46c1edd`, with the edits of `release-asserts` and `generic-inline` applied from their plans (341 tests passed there). With this design, `make test` passed 342, the feature's script included, and `make PROFILE=release` built. The C of all 58 run tests was identical to the base's, and `tests/std` gave identical C in debug and `--release`. Under `--release`, the fixture's C was identical to the same project's without its mocking test file, apart from the test files themselves. Removing the hook test from `hook_prologue`, or the `std::test` exception from `use_text`, made the script fail. With `-fsanitize=address,undefined,function` (clang) and `address,undefined` (gcc) the 47 tests passed. `cove-test`, `generic-inline` and `mkdocs-site` did not exist as code, so the prototype ran on their prototypes and plan texts; the site was not built and the documents were not written.

[^hook-shape]: A spike stored the fake in a `void (*)(void)` and cast it back to the function's exact type at the call, which C defines (C23 6.3.2.3). A hook per function keeps each module's C unchanged unless it holds a mocked function or uses a mocked C name, so adding a mock recompiles those modules and the types header's users. A shared table of hooks would change every module.

[^prologue]: Testing at each call site instead would miss calls through pointers saved earlier and every call in C. A wrapper function would need its own name and its own copies for inline and generic code. The prologue is on the line of `{`, so `#line` mapping and debug line numbers stay as they are, and no braces are added, so the body's scoping is unchanged.

[^const-pure]: Measured with gcc 13 and clang 18 at `-O0`, `-O2`, `-O2 -flto` and `-D_FORTIFY_SOURCE=2`: a fake that counts its calls behind glibc's `const` `abs`, `pure` `strlen` and a header's `const` function was called twice for two calls. The same programs compiled `stat`, `open`, `read`, `snprintf`, `memcpy`, `strcpy`, `fgets`, `printf`, `fopen`, `malloc`, `write` and `vsnprintf` through a hook without a diagnostic under the strict flags.

[^adapter]: Making the fake return the target's struct would tie one fake to one target. Calling through a pointer of another struct type is undefined, and clang's `-fsanitize=function` reports it. The checker's `matches_trait_type` compares the result lists, which the C conversions in the adapter could not. The numbering needs no guard, since each number is printed once per translation unit, and the adapter refers to a generic copy's struct under that copy's substitution.

[^type-args]: Without this, a method with type parameters of its own could not be named, since `<` after a qualified name starts type arguments only before `(` (spec 8.6). No C program has `>` directly before `,` or `)`, so the rule changes no valid program; it is limited to test files so that a normal build parses as before.

[^linkage]: Removing `static` changes no statement of the module, only linkage, so the code under test is the code that ships apart from what the C compiler may do with an internal function, such as inlining every call and dropping the original. Aliases (`gnu::alias`) would keep the linkage but need ELF, and an exported pointer per static would need the static's type in the test's translation unit. Making every static external in every test build would change modules no test reaches. A static generic's copy is printed in the test file and may use any static of its module, so all of them are reached; tracking which ones would cost about 15 lines.

[^main-return]: C23 5.1.2.2.3 makes reaching the `}` that ends `main` return 0. For any other function, using the value of a call that reached its `}` is undefined (C23 6.9.1). When the body ends with its own `return`, the added `return 0;` is never reached, and none of the strict flags warns about that. Renaming only in test builds keeps the settled rule that `main` is never mangled for every program that ships.

[^release]: The checker records nothing without hooks, so no hook, renamed parameter or adapter exists. The `_Generic` check and the fake's use remain, so a mocking test still compiles with `-Werror`.

---

## Implementation Notes

- **No drift from `cove-test`'s code.** Every place this plan names (`collect_tests`, `check_symbol`, `emit_test_main`, `test_project`, `load_tests`, `call_text`, `check_site_text`, `lib/std/test.cove`) was as the plan assumes, apart from line numbers; the code of the addenda went in as written, `src/backend/mocks.cpp` verbatim.
- **Budget.** 267 net code lines in `src/` (331 added, 64 removed, counted as lines that are neither blank nor comments against `37986a0`); 545 insertions and 94 deletions with blanks and comments (`git diff --shortstat 37986a0 -- src`).
- **Spec 3.6** said "`main` is never mangled", which the renamed `main` contradicts; it now ends "except outside a test file in a test build (7.8)", as the CLAUDE.md decision this plan rewrites says. The plan's new 7.8 bullet "A test file may mock functions …" goes before the **Checks** bullet rather than after it, so that the Checks example still follows its bullet.
- **`docs/std/test.md`'s example** is the `net` project of the feature's script, which checks it, written as two fragments introduced by their paths, since a whole-file block is compiled with `cove emit`, where `mock` is an error.
- **The `static constexpr` row** passed with gcc: a reached `constexpr` object is defined in the header, not declared `extern`, so the known bug of exported `constexpr` objects on main is not met.
- **Verification**, as run: `make` and `make PROFILE=release` are clean (clang-tidy's "2 warnings generated" on every file, as on the start point); `make test` gives 340 at the start point and 341 here without the website, 342 with it, and `make docs` builds 19 rationale tab sets; the C of all 52 run tests (cove-test moved the others to `tests/std`), emitted by the start point's compiler and this one on the start point's `lib/`, is identical; `tests/std`'s C under `cove test` and `cove test --release` is identical between the two compilers on that `lib/`; `tests/std` passes debug, `--release` and `--release --cflag -UNDEBUG` with `--cc gcc` and `--cc clang` (89, 86 and 3 skipped, 89); with `hook_prologue` returning early the feature's script fails in its first loop, and without the `unmocked` test in `use_text` in its `runtime` part; gcc 13 and clang 18 are both installed; the fixture's 49 tests (47 at first, before audit round 1 added two) pass with `-fsanitize=address,undefined,function -fno-sanitize-recover=all` under clang and `address,undefined` under gcc; a cold `cove emit` of a file importing `std::libc`, `pthread.h` and `sys/socket.h` takes 86 to 94 ms with both compilers' release builds.
- **Audit rounds 1 and 2: a reached static's declaration in the header.** Round 1 found that a reached static is declared in its module's header as written, so `static constexpr int CAP = BASE * 2;` or `static int buf[N];` fails there with `'lib__BASE' undeclared` when no test names `BASE`. Its fix reached every `constexpr` static of a module whenever a test file reached any of its statics, on the premise that a constant expression names only `constexpr` objects and enumerators; round 2 showed the premise wrong (`sizeof` and `typeof` operands name any object, and a `.cove` file's macros are not in the header) and the fix a regression: `static constexpr int COUNT = sizeof tbl / sizeof tbl[0];` or `= K` for a `#define K` broke every test of its module, also one naming only an unrelated static. Rule kept, the plan's: a test file reaches exactly the statics it names, and every static of a module only through a static generic, so a failure needs the test to name the declaration that fails, and naming what it names fixes it. The fix was reverted; the plan's gap sentence, which blamed only a static `const` that is not `constexpr`, now says that a reached static whose declaration names a static no test names, in its type, its initializer or a `sizeof` or `typeof`, compiles only when a test names that static too, and one using a macro of its `.cove` file not at all (CLAUDE.md's Mocks gaps, `docs/std/test.md`'s Limits). The gcc-only `fixed` project has `BASE`, `CAP`, `buf[N]` and `copy[sizeof table / sizeof table[0]]`, and its test names `BASE`, `N` and `table` too.
- **Audit round 1: coverage the plan's script lacked.** The script now mocks `dep::B<long>::conv<int>` and `dep::Conn::dep::Pick::pick<int>`, the `T::m<A>` targets that only the parser's `as_value` rule reaches, and the `refused` project asserts `it is not a function` for a Cove variable, an enumerator and a C variable (`sensor_count`, added to `sensor.h`), and the attribute refusal for `returns_nonnull`, `unsequenced` and `reproducible`. These passed before any change: coverage, not fixes. The fixture now has 49 tests, 2 of them passing without mocks.
- **Audit, final round (round 3), findings left to the user.** Two documentation statements the plan's Documentation Impact dictated are inaccurate: the rationale's Mocks section says a module without a mocked function "compiles as before" and rejects a hook in every function because "every module would compile again for every new mock", but every hook is declared in `cove_types.h`, which every module includes, so a change in the set of mocks recompiles every module (its C is unchanged); and spec 7.9 says `T` in `T::m` may be a typedef of a built-in or pointer type, which the resolver accepts only for a Cove typedef (`typedef size_t Size;` then `Size::doubled`), not a C one (`size_t::doubled` reports an unknown module). Both are origin `original` and were not fixed, as the audit hands final-round findings of that origin to the user.
- **After the audit, by the user's decision (2026-11-25): the budget raised from 267 to 275 lines for the cheap advisories, and both documentation findings fixed.** The code: `has_blocking` also refuses `leaf`, `alloc_size` and `assume_aligned`, and any refused attribute spelled `__name__` (C23 6.7.12.1); `mock_function` looks through parentheses, so `(test::mock)(f, g)` is checked and works; `check_mock` adds no "it is not a function" after `name_type`'s error for `Tr::m`; a mock target `T::m` that finds nothing reports "has no method or static function"; `is_noreturn` matches ` _Noreturn` after a space, since clang prints the keyword after the declarator (`void f(void) _Noreturn`), so a name holding it (`read_Noreturn_flag`) is no longer refused; the blank line after the two-line assignment in `declarator_entry_text`. 275 net code lines. The script adds the four attributes (one through `(test::unmock)`), `strlen` from a header the test file does not import, the single error for `lib::Tr::m`, the `spelled` project (a parenthesized mock and unmock of `read_Noreturn_flag`, run), a block-scope `static` initializer and the new wording through `case_fails`, and `withmain` checks that the mocked `parse` answered through `app::last`. The documents: spec 7.9 says a typedef written in Cove and lists the new attributes, as `docs/std/test.md`'s table does; the rationale's Mocks Cost says a module without a mocked function generates the same C and that a change in the set of mocks compiles every module again, and its Not-chosen bullet gives the run-time cost and C that differs from what ships; the tour defines `geo::uptime()` in the sentence before its fragment; CLAUDE.md's Mocks gaps and `docs/std/test.md`'s Limits add the recompilation and the parameter named like an `[[export]]` C name. Left as they are, by the same decision: a mocked C name in `static_assert` or another constant place outside an initializer, and a function-like macro target under `--release`, which the C compiler reports; the unqualified names in the ambiguity hint, which belong with NOTES.md's "Show, Show" bug; splitting `emit_declarations`. Not fixed and not tested: a `constexpr` initializer, whose only valid use of a function is inside `sizeof` or `typeof`, where the static-initializer error is stricter than C.
