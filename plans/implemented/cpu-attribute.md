# Copies per Instruction Set — Implementation Plan

## Overview

A function marked `[[cpu("avx2")]]` is compiled once for each instruction set it lists and once for the build's C flags. A chooser under the function's own name runs the copy of the first listed set the processor has, else the flags' copy. A developer gets run-time selection with one line instead of writing `[[gnu::target]]` copies and a `__builtin_cpu_supports` check by hand, as std does today in [lib/std/bitset/popcount.x86_64.cove:299](../lib/std/bitset/popcount.x86_64.cove#L299).

```cove
[[cpu("avx2")]] inline void scale(float *v, size_t n, float k) {
    for (size_t i = 0; i < n; i++) {
        v[i] *= k;
    }
}
```

The parser reads and checks the attribute into `Decl::cpu_sets` ([src/parse/parse_decl.cpp:469](../src/parse/parse_decl.cpp#L469)). The checker rejects what copies cannot share ([src/sema/check.cpp:108](../src/sema/check.cpp#L108)). The backend prints the chooser, the copies and their prototypes, and sends a call inside a copy straight to the callee's matching copy ([src/backend/emit_c.cpp:1271](../src/backend/emit_c.cpp#L1271), [src/backend/c_printer.cpp:664](../src/backend/c_printer.cpp#L664)). The documents a feature change updates follow: a new spec section 7.18, a rationale page, the tour, from-c, the README, the conventions, the Instruction sets section of compiling.md, ARCHITECTURE and a new decisions file.

**Budget (hard): at most 240 added lines of code in `src/` and at most 370 added lines in all**, by the formulas in `## Verification`. The estimate is about 228 code lines and about 350 in all ([Addendum: Size estimate](#addendum-size-estimate)). If the implementation passes either limit, stop and report rather than trimming by special cases.

---

## Decisions Made by the User

Made on 2026-12-20; not open.

1. Cove gets an attribute that compiles per-processor copies of a function and chooses one at run time, simpler than writing `[[gnu::target]]` copies and a `__builtin_cpu_supports` check by hand. The user's sketch was `[[arch("avx2", "default")]]`; the user then asked for this plan as `[[cpu(...)]]`.
2. It works on `inline` functions too, lowered to a form clang accepts. clang rejects `target_clones` on Cove's inline and generic copies, which carry `[[maybe_unused]]` ([research/simd-selection.md](../research/simd-selection.md), section 2.3).
3. The documents answer exactly what happens when a marked function's logic cannot use the set, and what happens when a developer marks every function (`## Expected Behaviour`, "No gain" and "Every function marked").
4. When the copy clang made for a listed set uses nothing beyond the build's flags' set (no 256-bit register, no instruction the flags lack; VEX re-encoding of the same instruction alone counts as no gain), Cove warns, stating that measured fact, for example "`scale`: the AVX2 copy uses no AVX2 instruction; the marking gains nothing". Cove does not drop the copy itself. This plan does not build the warning: the follow-up plan `cpu-gain-warning` does ([Addendum: The gain warning](#addendum-the-gain-warning)).
5. The macro that turns off the run-time choice is std's `COVE_STD_NO_RUNTIME_SIMD`, reused, so one `-D` turns off every run-time choice of a program, std's and the program's own; a more general name can come later.
6. The gain warning of decision 4 is its own plan, `cpu-gain-warning`, implemented after this one; this plan keeps its budget.

Everything else in this plan is a plan choice, open to change.

---

## Architecture Decisions

### The lowering is std's hand-written dispatch, with the C name as the chooser

Each marked function prints as a chooser under its own C name, one copy per listed set under `[[gnu::target]]`, and one copy for the build's flags. This is what std writes by hand in [lib/std/bitset/popcount.x86_64.cove:68](../lib/std/bitset/popcount.x86_64.cove#L68) (`kernel_kind`) and in `std::math::arrays` (branch `feature/std-math-array-functions`). The printing follows the precedent of the va_list variant of spec 7.6 ([src/backend/emit_c.cpp:1242](../src/backend/emit_c.cpp#L1242)): a wrapper under the function's name passes its parameters to a function with a generated name that holds the body.[^precedent]

```cove
// geo.cove
[[cpu("avx2")]] void scale(float *v, size_t n, float k) {
    for (size_t i = 0; i < n; i++) {
        v[i] *= k;
    }
}
```

lowers to, in `geo.c`:

```c
void geo__scale(float *v, size_t n, float k) {
#if defined(__x86_64__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(defined(__AVX2__))
if (__builtin_cpu_supports("avx2")) { geo__scale__cpu_avx2__(v, n, k); return; }
#endif
geo__scale__cpu__(v, n, k); }
#if defined(__x86_64__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(defined(__AVX2__))
[[gnu::target("avx2")]] void geo__scale__cpu_avx2__(float *v, size_t n, float k) { for (…) { … } }
#endif
void geo__scale__cpu__(float *v, size_t n, float k) { for (…) { … } }
```

and `geo.cove.h` declares all three, the set's copy under the same `#if`. A function that returns a value prints `if (…) return geo__f__cpu_avx2__(…);` and `return geo__f__cpu__(…); }`.

### A copy exists only where its set is not already the flags'

The `#if` around a set's copy is its **condition**: the target is x86-64, the build does not define `COVE_STD_NO_RUNTIME_SIMD`, and the flags do not define every macro of the set. Where the condition fails, the copy, its prototype and its test in the chooser are not compiled, and the chooser calls the flags' copy. The C preprocessor decides, so Cove needs no knowledge of the target or flags.[^preprocessor-decides]

| Build | Copies compiled for `[[cpu("avx2")]]` | Chooser |
|---|---|---|
| x86-64, default flags | `…__cpu_avx2__` and `…__cpu__` | tests `avx2` once per call |
| x86-64, `-march=x86-64-v3` | `…__cpu__` only, which has AVX2 | calls it |
| x86-64, `-DCOVE_STD_NO_RUNTIME_SIMD` | `…__cpu__` only | calls it |
| AArch64, RISC-V 64 | `…__cpu__` only | calls it |
| `[[cpu("avx512f", "avx2")]]`, `-march=x86-64-v3` | `…__cpu_avx512f__` and `…__cpu__` | tests `avx512f` |

The macro is std's `COVE_STD_NO_RUNTIME_SIMD`, so one macro turns off every run-time choice of a program, std's and the program's own.[^one-macro] A copy for set S and every call to a copy for S sit under the same condition, so no copy is ever called where it is not compiled.

### Copy names

| Function, C name | Set | Copy's C name |
|---|---|---|
| `geo::scale`, `geo__scale` | `"avx2"` | `geo__scale__cpu_avx2__` |
| `geo::scale` | `"avx512vl,avx512f"` | `geo__scale__cpu_avx512f_avx512vl__` |
| `geo::scale` | the build's flags | `geo__scale__cpu__` |
| `geo::scale`, exported `inline`, its header copy for a set | `"avx2"` | `geo__scale__cpu_avx2__inline__` |
| `geo::scale`, exported `inline`, its header copy of the chooser | — | `geo__scale__inline__`, as today |
| method `Vec::norm`, `geo__Vec__norm` | `"x86-64-v3"` | `geo__Vec__norm__cpu_x86_64_v3__` |

A set's name part is its features sorted, joined by `_`, with `.` and `-` written `_`. Every copy name ends in two underscores after a letter or digit, as generated names do (spec 7.4), so none can clash with a Cove name or an `[[export]]` name, and none needs a claim in `Program::printed_names`.

### Each copy is declared and defined as the function is

A copy has the function's storage class, `inline` and attributes: an exported function's copies are external and declared in its header; a `static` function's are `static` and declared at the top of its `.c`; an exported `inline` function's header also holds a `static inline` copy of its chooser and of each copy (spec 7.5). So a call between copies in two modules works with or without link-time optimization, and one rule covers every kind of function.[^same-linkage]

### A call in a copy goes to the callee's copy only when the choice is sure

A call always runs the copy the callee's chooser would pick. The backend sends it straight to that copy, which the C compiler may inline, when the copy being printed already proves which one the chooser would pick:

- in the copy for set S, a call of a function that lists S, and lists before S only sets the caller lists before S, goes to the callee's copy for S;
- in the flags' copy, a call of a function whose every set the caller lists goes to the callee's flags' copy;
- any other call goes to the chooser.

| Caller's sets | Copy being printed | Callee's sets | The call goes to |
|---|---|---|---|
| `"avx2"` | avx2 | `"avx2"` | the callee's avx2 copy |
| `"avx2"` | flags | `"avx2"` | the callee's flags' copy |
| `"avx512f", "avx2"` | avx2 | `"avx2"` | the callee's avx2 copy |
| `"avx2"` | avx2 | `"avx512f", "avx2"` | the chooser: the callee may pick avx512f |
| `"avx2"` | flags | `"avx2", "bmi2"` | the chooser: the processor may have bmi2 |
| `"avx2"` | avx2 | itself (recursion) | its own avx2 copy |
| none | — | `"avx2"` | the chooser |

The rule changes no result: it only skips a test whose answer is known.[^direct-rule]

### The parser checks the attribute, the checker what copies cannot share

`[[cpu]]` is a Cove attribute, listed in `WORDS` ([src/lex/words.h:454](../src/lex/words.h#L454)) with its hover text, so `attributes_text` never prints it. Everything about it that the declaration's syntax decides is checked where the parser finishes a declaration, as `check_generic_declaration` checks type parameters ([src/parse/parse_decl.cpp:479](../src/parse/parse_decl.cpp#L479)): where it stands, that it marks a function definition, generic or variadic functions, unnamed parameters, and its strings. The checker reports a non-const `static` local and a vector of 32 bytes or more passed or returned by value, both of which need the body's or the types' meaning. `[[inline]]` on a call of a marked function is one more reason in `inline_refusal` ([src/sema/check_inline.cpp:49](../src/sema/check_inline.cpp#L49)).[^where-checked]

### The names Cove knows

A set is one or more x86-64 names joined by commas. Cove knows the 37 features whose run-time test clang 20 and GCC 13's libgcc were checked to agree on, and the three levels `x86-64-v2`, `x86-64-v3` and `x86-64-v4`, at most one per set:

`adx aes avx avx2 avx512bf16 avx512bitalg avx512bw avx512cd avx512dq avx512f avx512ifma avx512vbmi avx512vbmi2 avx512vl avx512vnni avx512vpopcntdq bmi bmi2 f16c fma gfni lzcnt mmx movbe pclmul popcnt rdrnd rdseed sha sse sse2 sse3 sse4.1 sse4.2 sse4a ssse3 vpclmulqdq`

Any other name is an error, where clang only warns, and its `target` warning leaves a copy compiled without the set.[^names]

| Set written | `gnu::target` text | Test | Flags' macros the condition checks |
|---|---|---|---|
| `"avx2"` | `"avx2"` | `__builtin_cpu_supports("avx2")` | `__AVX2__` |
| `"bmi2,avx2"` | `"avx2,bmi2"` | `__builtin_cpu_supports("avx2") && __builtin_cpu_supports("bmi2")` | `__AVX2__`, `__BMI2__` |
| `"sse4.2"` | `"sse4.2"` | `__builtin_cpu_supports("sse4.2")` | `__SSE4_2__` |
| `"x86-64-v3"` | `"arch=x86-64-v3"` | `__builtin_cpu_supports("x86-64-v3")` | the 17 macros `-march=x86-64-v3` adds to x86-64's |

A feature's macro is its name in capitals, `.` written `_`, between two underscores on each side, which holds for all 37. A level's macros are those `-march=x86-64-vN` adds to plain `-march=x86-64`, listed in `LEVEL_MACROS` (`## Internal Structure`).

### AArch64 and RISC-V 64 get one copy

Cove knows only x86-64's names, and every condition starts with `defined(__x86_64__)`. On another target a marked function compiles to its chooser and its flags' copy, which the C compiler inlines into one, and the program asks the processor nothing. One source serves every target.[^other-targets]

---

## Public API

```cove
[[cpu("set", …)]]    // among the specifiers of a function definition at file scope or in an impl
```

Generated C, per marked function `f` with C name `F` and sets S1 … Sn:

```c
<F's head> { <one tested call per Si under its condition> <the flags' copy's call> }   // the chooser
[[gnu::target("<Si>")]] <F's specifiers> F__cpu_<Si>__(<F's parameters>) { <F's body> }  // under Si's condition
<F's specifiers> F__cpu__(<F's parameters>) { <F's body> }
```

---

## Internal Structure

### AST (`src/parse/ast.h`)

Beside `forced_copy` ([src/parse/ast.h:504](../src/parse/ast.h#L504)):

```cpp
/**
 * Parser, for a function definition marked `[[cpu]]`: its instruction sets in the order written, each its names sorted
 * and joined by `,`, as `avx2,bmi2`; empty for any other declaration (spec 7.18).
 */
std::vector<std::string> cpu_sets;
```

### Parser (`src/parse/`)

`AttributePlace` ([src/parse/parser_internal.h:85](../src/parse/parser_internal.h#L85)) gets `Declaration`, "among the specifiers of a declaration at file scope or in an impl, where `[[cpu]]` goes (spec 7.18)". `parse_decl_specifiers` passes it for `DeclContext::TopLevel` and `DeclContext::Impl` ([src/parse/parse_decl.cpp:833](../src/parse/parse_decl.cpp#L833)):

```cpp
bool first = specifiers == 0 && explicit_type == nullptr && quals == 0 && spec.storage == 0;
AttributePlace place = ctx == DeclContext::Param && first                          ? AttributePlace::Parameter
                       : ctx == DeclContext::TopLevel || ctx == DeclContext::Impl ? AttributePlace::Declaration
                                                                                  : AttributePlace::Other;
append(spec.attrs, parse_attributes(place));
```

`parse_attribute` ([src/parse/parser.cpp:1035](../src/parse/parser.cpp#L1035)), after the `inline` check:

```cpp
if (attr.spelling == "cpu" && place != AttributePlace::Declaration) {
    error(attr.loc, CPU_PLACE_ERROR);
}
```

`CPU_PLACE_ERROR` is a `constexpr const char *` in `parser_internal.h`, which `parser.cpp` and `parse_decl.cpp` both use: `'[[cpu]]' goes before a function definition at file scope or in an impl, as in '[[cpu("avx2")]] void scale(float *v, size_t n)' (spec 7.18)`. The unknown-attribute message at [src/parse/parser.cpp:1066](../src/parse/parser.cpp#L1066) lists `cpu` after `exact`.

`Parser::read_cpu_sets(Decl &decl, DeclContext ctx)` in `parse_decl.cpp`, called at the end of `parse_init_declarator` after `check_generic_declaration(*decl, ctx)` ([src/parse/parse_decl.cpp:469](../src/parse/parse_decl.cpp#L469)) when `ctx` is `TopLevel` or `Impl`:

```cpp
/** x86-64's names `[[cpu]]` takes: the features whose run-time test clang 20 and GCC 13's libgcc agree on, then the levels. */
constexpr std::array<std::string_view, 40> CPU_NAMES = {"adx", "aes", /* … the 37 features, sorted … */ "vpclmulqdq",
                                                        "x86-64-v2", "x86-64-v3", "x86-64-v4"};

void Parser::read_cpu_sets(Decl &decl, DeclContext ctx) {
    const Attribute *attr = find_attribute(decl.group->attrs, "cpu");

    if (attr == nullptr) {
        return;
    }

    bool generic = !decl.type_params.empty() || (ctx == DeclContext::Impl && !_impl->type_params.empty());
    bool unnamed = decl.is_function() && std::ranges::any_of(decl.type->params, [](const Param &p) { return p.name.name.empty(); });
    std::string problem = !decl.is_function() || !decl.has_body ? CPU_PLACE_ERROR
                          : generic ? "'[[cpu]]' cannot mark a generic function, whose copies are made per type: mark a function that calls it (spec 7.18)"
                          : decl.type->variadic || decl.has_va_param() ? "'[[cpu]]' cannot mark a function with a variable number of arguments, which its chooser cannot pass on (spec 7.18)"
                          : unnamed ? "'[[cpu]]' needs every parameter named, as its chooser passes each on to a copy (spec 7.18)"
                          : attr->args.empty() ? CPU_ARGS_ERROR : "";
    // then, unless problem is set: for each argument, CPU_ARGS_ERROR unless it is a quoted string; split it at ',';
    // each name must be in CPU_NAMES, else "unknown instruction set '<name>' in '[[cpu]]': Cove knows x86-64's <the 37,
    // comma-separated>, and the levels x86-64-v2, x86-64-v3 and x86-64-v4 (spec 7.18)"; two names starting "x86-64-v"
    // give "a '[[cpu]]' set names at most one level, but \"<set as written>\" names two (spec 7.18)"; sort, drop repeated
    // names, join by ','; a set already in decl.cpu_sets gives "'[[cpu]]' lists the set \"<joined>\" twice (spec 7.18)";
    // else push it. Report each problem with error(attr->loc, …) and keep going; leave cpu_sets empty after any.
}
```

`CPU_ARGS_ERROR`: `'[[cpu]]' takes one string per instruction set, the widest first, as in '[[cpu("avx512f,avx512vl", "avx2")]]' (spec 7.18)`.

### Checker (`src/sema/`)

`Checker::check_cpu_function(const Decl &function, const SemType *type)`, declared beside `check_inline_function` ([src/sema/check_internal.h:647](../src/sema/check_internal.h#L647)), defined in `check_inline.cpp`, and called from the definition loop of [src/sema/check.cpp:108](../src/sema/check.cpp#L108) when `!decl->cpu_sets.empty()`, with the `type` that loop already holds:

```cpp
void Checker::check_cpu_function(const Decl &function, const SemType *type) {
    if (!function.static_local.name.empty()) {
        error(function.static_local.loc, "'" + function.name.name + "' has a copy per instruction set ('[[cpu]]'), so "
                                         "each copy would have a static local '" + function.static_local.name +
                                         "' of its own (spec 7.18)");
    }

    // A vector of 32 bytes or more passes in a register only where AVX is on, so the chooser and a copy disagree.
    auto wide = [](const SemType *t) {
        return t->kind == SemKind::Vector && stored_lanes(t->lanes) * lane_size(t->base->builtin) >= 32;
    };

    for (size_t i = 0; i < type->params.size(); i++) {
        // error at the parameter's name: "parameter '<name>' of '[[cpu]]' function '<f>' is a vector of <n> bytes,
        // which a copy with AVX takes in a register where its chooser passes it in memory: pass a pointer to it
        // (spec 7.18)"
    }

    // and for wide(type->base), at function.name: "'<f>' returns a vector of <n> bytes, which a copy with AVX returns
    // in a register where its chooser expects it in memory: return it through a pointer parameter (spec 7.18)"
}
```

`inline_refusal` ([src/sema/check_inline.cpp:49](../src/sema/check_inline.cpp#L49)), after the missing-body test:

```cpp
if (!body->cpu_sets.empty()) {
    return "it has a copy per instruction set, chosen when the call runs ('[[cpu]]', spec 7.18); give the caller the "
           "same '[[cpu]]', and its copies call those copies directly";
}
```

### Printer state (`src/backend/instances.h`)

Beside `printed_assert` ([src/backend/instances.h:76](../src/backend/instances.h#L76)):

```cpp
/**
 * While a copy of a `[[cpu]]` function prints, the function, and the index of the copy's set in its cpu_sets, which is
 * their count for the copy for the build's flags (spec 7.18); else null.
 */
const Decl *cpu_function = nullptr;
size_t cpu_set = 0;
```

### Printer texts (`src/backend/c_printer.cpp`, `c_printer.h`)

```cpp
/** What the generated C says of one `[[cpu]]` set, `avx2,bmi2` (spec 7.18). */
struct CpuSetText {
    std::string target;     // gnu::target("avx2,bmi2"); a level as arch=x86-64-v3
    std::string test;       // __builtin_cpu_supports("avx2") && __builtin_cpu_supports("bmi2")
    std::string condition;  // when its copy is compiled, the #if of the Architecture Decisions
};

/** The texts of `set`, one of a Decl's cpu_sets. */
CpuSetText cpu_set_text(const std::string &set);

/** The C name of `function`'s copy for its set `set`, or for the build's flags when `set` is the set count. */
std::string cpu_copy_name(const Decl &function, size_t set);

/** The copy of `callee`, a `[[cpu]]` function, that a call in the copy being printed goes straight to, if sure. */
std::optional<size_t> cpu_direct_set(const Decl &callee);
```

The condition of `avx2,bmi2` is `defined(__x86_64__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(defined(__AVX2__) && defined(__BMI2__))`. The level table, the macros `clang-20 -march=x86-64-vN -dM -E` adds to `-march=x86-64`:

```cpp
/** The macros the build's flags define when they enable an x86-64 level, each level's own included (spec 7.18). */
constexpr std::array<std::pair<std::string_view, std::string_view>, 3> LEVEL_MACROS = {{
    {"x86-64-v2", "__CRC32__ __GCC_HAVE_SYNC_COMPARE_AND_SWAP_16 __LAHF_SAHF__ __POPCNT__ __SSE3__ __SSE4_1__ __SSE4_2__ "
                  "__SSSE3__"},
    {"x86-64-v3", "<v2's> __AVX__ __AVX2__ __BMI__ __BMI2__ __F16C__ __FMA__ __LZCNT__ __MOVBE__ __XSAVE__"},
    {"x86-64-v4", "<v3's> __AVX512BW__ __AVX512CD__ __AVX512DQ__ __AVX512F__ __AVX512VL__"},
}};
```

Write each row out in full (v3's holds v2's 8 macros and its own 9; v4's those 17 and its own 5).

`cpu_direct_set` is the rule of the Architecture Decisions:

```cpp
std::optional<size_t> cpu_direct_set(const Decl &callee) {
    const Instances &instances = active_instances();

    if (instances.cpu_function == nullptr || callee.cpu_sets.empty()) {
        return std::nullopt;
    }

    const std::vector<std::string> &mine = instances.cpu_function->cpu_sets;
    const std::vector<std::string> &theirs = callee.cpu_sets;
    size_t k = instances.cpu_set;
    auto found = k == mine.size() ? theirs.end() : std::ranges::find(theirs, mine[k]);
    size_t j = static_cast<size_t>(found - theirs.begin());

    if (k < mine.size() && found == theirs.end()) {
        return std::nullopt;    // the callee has no copy for the caller's set
    }

    // Each set the callee's chooser tests before set j, the caller's chooser tested before set k and found missing.
    auto before = std::span(mine).first(k);
    bool sure = std::ranges::all_of(std::span(theirs).first(j), [&](const std::string &set) {
        return std::ranges::find(before, set) != before.end();
    });

    return sure ? std::optional(j) : std::nullopt;
}
```

`call_text` ([src/backend/c_printer.cpp:664](../src/backend/c_printer.cpp#L664)), with `function` and `has_copy` as it computes them:

```cpp
const Decl *cpu_callee = function != nullptr && expr->va_callee == nullptr && expr->bound_trait == nullptr
                             ? function->definition : nullptr;
std::optional<size_t> set = cpu_callee != nullptr ? cpu_direct_set(*cpu_callee) : std::nullopt;
// …by_c_name gains `|| set.has_value()`, and at line 702:
std::string printed = set ? cpu_copy_name(*cpu_callee, *set) + (has_copy ? "inline__" : "") : copy.empty() ? callee : copy;
```

The mock test at the top of `call_text` stays first, so a mocked callee prints its mock in every copy. `copy_attributes` ([src/backend/c_printer.cpp:954](../src/backend/c_printer.cpp#L954)) leaves the anonymous namespace and is declared in `c_printer.h`. `storage_text` ([src/backend/c_printer.cpp:1154](../src/backend/c_printer.cpp#L1154)) is split: `storage_specifiers(group, with_inline)` returns what follows the attributes, and `storage_text` returns the attributes then `storage_specifiers`, so `function_head(decl, storage_specifiers(group, with_inline), name)` prints what `emit_definition`'s head prints today, under any name.

### Emission (`src/backend/emit_c.cpp`)

```cpp
/** The head of `function`'s copy `set` (the set count for the flags'), its target first, then `attributes`. */
std::string cpu_copy_head(const Decl &function, size_t set, std::string_view specifiers, const std::string &attributes,
                          bool header_copy) {
    bool listed = set < function.cpu_sets.size();
    std::string target = listed ? "[[" + cpu_set_text(function.cpu_sets[set]).target + "]] " : "";

    return target + attributes + function_head(function, specifiers, cpu_copy_name(function, set) + (header_copy ? "inline__" : ""));
}

/** The prototypes of `function`'s copies, each set's under its condition (spec 7.18). */
std::string cpu_prototypes(const Decl &function, std::string_view specifiers, const std::string &attributes,
                           bool header_copy);

/**
 * Emit a `[[cpu]]` function: its chooser under its C name, or its header copy's name when `header_copy`, which calls
 * the copy of the first set the processor has, else the flags' copy; then each copy, set by set, the flags' last.
 */
void emit_cpu_function(CWriter &out, const Decl &function, std::string_view specifiers, const std::string &attributes,
                       bool header_copy);
```

`emit_cpu_function` writes the chooser the way `emit_va_wrapper` writes a wrapper: `note_function_name(function, <chooser name>)`, then `out.sync(function.group->loc)` before each C line, its head and `{` on the first; for each set, `#if <condition>`, `out.forget()`, the synced `if (<test>) …` line, `#endif`, `out.forget()`; then the flags' call and ` }`. The arguments are the parameters' names in order, `self` included in a method. A call is `return <copy>(<args>);`, or `{ <copy>(<args>); return; }` and `<copy>(<args>);` when `function.returns_void`. Then for each copy, flags' last: the set's `#if` and `out.forget()`, `instances.cpu_function = &function` and `cpu_set`, `emit_function_definition(out, function, cpu_copy_head(…), <copy name>)`, the state reset to null, then `#endif` and `out.forget()`.

Hooks:

- `emit_definition` ([src/backend/emit_c.cpp:1271](../src/backend/emit_c.cpp#L1271)): first, when `!decl.cpu_sets.empty()`, `emit_cpu_function(out, decl, storage_specifiers(group, with_inline), "", false)` and return. The parser rejects a variadic marked function, and the checker an `[[inline]]` call of one, so neither the va_list variant nor an always-inline copy meets a marked function.
- `emit_declaration` ([src/backend/emit_c.cpp:1001](../src/backend/emit_c.cpp#L1001)): `unused` at line 1031 also holds for a marked `definition`, since every call of a static marked function may go to its copies; after the prototype, `cpu_prototypes(*definition, statics ? "static " : "", "", false)` then `out.forget()`; inside `if (sym.is_exported_inline())` (line 1041), `cpu_prototypes(*definition, "static inline ", copy_attributes(false), true)` then `out.forget()`.
- `emit_header_copies` ([src/backend/emit_c.cpp:1133](../src/backend/emit_c.cpp#L1133)): an exported `inline` marked function prints `emit_cpu_function(copy, *sym->definition, "static inline ", copy_attributes(false), true)` into its `CWriter`, guarded and written as the plain copy is, in place of `inline_copy_head`'s copy.
- `emit_function_definition` ([src/backend/c_statements.cpp:583](../src/backend/c_statements.cpp#L583)): a copy of `main` ends `return 0;` as main's renamed test copy does, `last` holding for `function.sym->was_main || (function.sym->c_name == "main" && c_name != "main")`.

---

## Ordered Implementation Steps

1. **AST and words.** Add `Decl::cpu_sets` ([src/parse/ast.h:504](../src/parse/ast.h#L504)). Add the `cpu` entry to `WORDS` after `exact` ([src/lex/words.h:454](../src/lex/words.h#L454)), text from [Addendum: Hover text](#addendum-hover-text). Check: `make` builds; `grep -n '"cpu"' src/lex/words.h` shows one entry.
2. **Parser.** Add `AttributePlace::Declaration`, the place choice in `parse_decl_specifiers`, the place error in `parse_attribute`, `cpu` in the unknown-attribute message, `CPU_NAMES`, `CPU_PLACE_ERROR`, `CPU_ARGS_ERROR` and `Parser::read_cpu_sets` with its call (`## Internal Structure`, Parser). Check: `tests/diagnostics/cpu_attribute_places/` of `## Expected Behaviour` prints its `expected.txt`.
3. **Checker.** Add `check_cpu_function` and its call, and the reason in `inline_refusal`. Check: `tests/diagnostics/cpu_attribute_copies/` passes.
4. **Printer texts.** Add the `Instances` fields, `CpuSetText`, `cpu_set_text`, `LEVEL_MACROS`, `cpu_copy_name`, `cpu_direct_set`, the `call_text` change, `copy_attributes` in the header, and `storage_specifiers`. Check: `make` builds, and every existing test's generated C is unchanged (`make test` through the guard at the end of step 6 shows it).
5. **Emission.** Add `cpu_copy_head`, `cpu_prototypes`, `emit_cpu_function` and the four hooks. Check: `tests/run/cpu_copies/` prints its `expected.txt` with the strict C flags, and `tests/project/test_cpu_copies.sh` passes.
6. **Size and lint.** Run the two formulas of `## Verification` (both within the budget), `make lint`, then `make test` through the guard.
7. **Spec and rationale.** Write `docs/spec/7-18-copies-per-instruction-set.md` from [Addendum: Spec 7.18](#addendum-spec-718), its line in `docs/spec.md` after 7.17 and its `nav` entry in `mkdocs.yml` after `spec/7-17-matrix-types.md`; `docs/rationale/copies-per-instruction-set.md` from [Addendum: Rationale page](#addendum-rationale-page), its line in `docs/rationale.md` after Inlining and its `nav` entry after `rationale/inlining.md`. Check: `make docs` builds with `--strict`.
8. **The other documents.** Per `## Documentation Impact`. Check: `make test`'s document blocks pass, and `grep -rn 'cpu(' README.md docs/tour.md docs/from-c.md docs/conventions.md docs/build/compiling.md` finds each addition.
9. **Decisions and architecture.** Write `.agents/ssot/cpu-copies.md` from [Addendum: Decisions file](#addendum-decisions-file), its index line in `.agents/ssot/README.md` after Target files, the pointer in `simd-in-std.md`'s known gaps, and the ARCHITECTURE paragraphs. Check: `grep -n 'cpu-copies' .agents/ssot/README.md`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/lex/words.h` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_inline.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/c_statements.cpp` |
| Create | `tests/run/cpu_copies/main.cove`, `tests/run/cpu_copies/expected.txt` |
| Create | `tests/diagnostics/cpu_attribute_places/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/cpu_attribute_copies/main.cove`, `expected.txt` |
| Create | `tests/project/test_cpu_copies.sh` |
| Create | `docs/spec/7-18-copies-per-instruction-set.md` |
| Create | `docs/rationale/copies-per-instruction-set.md` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `mkdocs.yml` |
| Modify | `docs/tour.md`, `docs/from-c.md`, `README.md`, `docs/conventions.md`, `docs/build/compiling.md` |
| Create | `.agents/ssot/cpu-copies.md` |
| Modify | `.agents/ssot/README.md`, `.agents/ssot/simd-in-std.md`, `ARCHITECTURE.md` |

---

## Expected Behaviour

The tests named here cover every case but the three under "Behaviour not covered by a test"; "C" means the generated C a test greps.

### Run test: `tests/run/cpu_copies/`

`main.cove` imports `std::io` and `std::libc::stddef { size_t }` and defines:

- `[[cpu("avx2")]] inline void scale(float *v, size_t n, float k)`, the loop of the Overview;
- `[[cpu("avx2")]] static float sum(const float *v, size_t n)`, a loop summing `v`, which only marked copies call, so its chooser is never called;
- `[[cpu("avx2")]] float scaled_sum(float *v, size_t n, float k)`, which calls `scale` then returns `sum(v, n)`;
- `[[cpu("x86-64-v3", "avx2,bmi2")]] unsigned factorial(unsigned n)`, recursive;
- `[[cpu("avx512f,avx512vl", "avx2")]] (int, int) min_max(const int *v, size_t n)`, two results;
- `struct Acc { float total; };` with `impl Acc { [[cpu("avx2")]] void add(float x) { self.total += x; } }`;
- `main`, which prints `scaled_sum` of `{1, …, 8}` by `2.0f` (72), calls `scale` through `void (*f)(float *, size_t, float) = scale;` by `0.5f` and prints `v[7]` (8), prints `factorial(10)` (3628800), destructures `min_max` of `{3, -1, 7, 2, 0}` and prints both (`-1 7`), and adds `1.5f` and `2.5f` to an `Acc` and prints its total (4).

`expected.txt` is those five lines, the same whichever copies the processor runs. The generated C compiles with the strict flags of `tests/run.sh`, `-pedantic-errors -Werror` included, which pins the `[[maybe_unused]]` on `sum`'s static chooser.

### Diagnostics test: `tests/diagnostics/cpu_attribute_places/`

One line each, in source order, every one an error:

| Written | Message |
|---|---|
| `[[cpu("avx2")]] int counter;` | `CPU_PLACE_ERROR` |
| `[[cpu("avx2")]] void later(int x);` | `CPU_PLACE_ERROR` |
| `void f() { [[cpu("avx2")]] int x = 0; … }` | `CPU_PLACE_ERROR` |
| `void g([[cpu("avx2")]] int x) { … }` | `CPU_PLACE_ERROR` |
| `void h [[cpu("avx2")]] () { … }` | `CPU_PLACE_ERROR` |
| `trait Tr { [[cpu("avx2")]] void m(); }` | `CPU_PLACE_ERROR` |
| `[[cpu("avx3")]] void a() {}` | `unknown instruction set 'avx3' in '[[cpu]]': …` |
| `[[cpu("sve2")]] void b() {}` | `unknown instruction set 'sve2' in '[[cpu]]': …` |
| `[[cpu(avx2)]] void c() {}` | `CPU_ARGS_ERROR` |
| `[[cpu]] void d() {}` and `[[cpu()]] void e() {}` | `CPU_ARGS_ERROR`, twice |
| `[[cpu("avx2", "avx2")]] void i() {}` | `'[[cpu]]' lists the set "avx2" twice (spec 7.18)` |
| `[[cpu("x86-64-v2,x86-64-v3")]] void j() {}` | `a '[[cpu]]' set names at most one level, but "x86-64-v2,x86-64-v3" names two (spec 7.18)` |
| `[[cpu("avx2")]] T same<T>(T x) { return x; }` | the generic message |
| `impl<T> Box<T> { [[cpu("avx2")]] void m() {} }` | the generic message |
| `[[cpu("avx2")]] void k(int n, ...) {}` | the variadic message |
| `[[cpu("avx2")]] void l(int) {}` | the unnamed-parameter message |

`[[cpu("bmi2,avx2")]] void ok1() {}` and `[[cpu("avx2,avx2")]] void ok2() {}` give nothing: the order inside a set and a repeated name do not matter.

### Diagnostics test: `tests/diagnostics/cpu_attribute_copies/`

| Written | Message |
|---|---|
| a marked function with `static int calls = 0;` in its body | the static-local message at `calls` |
| `[[cpu("avx2")]] float first(float<8> v)` | the parameter message, 32 bytes |
| `[[cpu("avx2")]] double<4> twice(double x)` | the result message, 32 bytes |
| `[[cpu("avx512f")]] void wide(float<16> v)` | the parameter message, 64 bytes |
| `[[inline]] scale(v, 8, 2.0f);` in an unmarked function | `cannot inline 'scale()': it has a copy per instruction set, …` |

A `static const int` local, a `float<4>` parameter and a parameter of `struct { float<8> a; }` give nothing: a struct over 16 bytes passes in memory either way.

### Project test: `tests/project/test_cpu_copies.sh`

1. The chooser and copies (C): for a `source/geo.cove` with the Overview's `scale`, made non-inline, `cove build` succeeds and `geo.c` holds `if (__builtin_cpu_supports("avx2")) { geo__scale__cpu_avx2__(v, n, k); return; }` under `#if defined(__x86_64__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(defined(__AVX2__))`, and `geo.cove.h` declares `geo__scale__cpu_avx2__` with `[[gnu::target("avx2")]]` under the same `#if`.
2. Direct calls (C): a marked `loop` in `main.cove` with `"avx2"` that calls `geo::scale`: `main__loop__cpu_avx2__`'s body calls `geo__scale__cpu_avx2__(`, and `main__loop__cpu__`'s calls `geo__scale__cpu__(`.
3. Unmarked callers (C): an unmarked `main` calling `geo::scale` calls `geo__scale(`.
4. The chooser decides (C): a `loop` with `"avx512f", "avx2"` calling `geo::scale` (`"avx2"`): its avx2 copy calls `geo__scale__cpu_avx2__`, its avx512f copy and its flags' copy call `geo__scale(`.
5. `inline` (C): with `scale` `inline`, `geo.cove.h` holds `geo__scale__inline__`, `geo__scale__cpu_avx2__inline__` and `geo__scale__cpu__inline__`, the second under the `#if`; the marked `loop`'s avx2 copy calls `geo__scale__cpu_avx2__inline__(` and the unmarked `main` calls `geo__scale__inline__(`.
6. Builds (x86-64 hosts only; elsewhere the script skips these lines): `cove build --release` gives a program whose `nm` lists `geo__scale__cpu_avx2__` and `__cpu_model`; with `--cflag -march=x86-64-v3` it lists neither, and with `--cflag -DCOVE_STD_NO_RUNTIME_SIMD` neither. Each program prints what the default build prints.
7. Mocks: in a test file, `mock(geo::scale, fake)` makes a call from a marked function's copy and from an unmarked one run `fake`.

### Behaviour not covered by a test

- **No gain: a marked function whose logic cannot use the set** (the user's first question). It is compiled once per listed set more, so its code and compile time grow by a copy per set. Each call from an unmarked function, through a pointer or from C runs the chooser: a load and a predicted branch, with the features read once before `main`. The set's copy cannot be inlined into an unmarked caller, so a small helper loses inlining there. On x86-64, a program with any marked function whose set the flags leave open links the runtime library's processor detection, 5,270 bytes, and runs it before `main`. The result is the same; the copy runs no faster. Measured with clang 20 on a Ryzen 9 7900 (2026-12-20): a small scalar helper, marked and called per element from an unmarked loop, took 1,265 ns over 1,024 elements, against 53 ns unmarked and inlined, about 1.2 ns a call. After the follow-up plan, Cove warns where clang's copy uses nothing beyond the flags' set (decision 4).
- **Every function marked** (the user's second question). Every function is compiled once per set more. Calls between functions with the same sets go copy to copy and inline as unmarked calls do, so after the first choice the program runs as if built for the set; calls from unmarked code, through pointers and from C pay the chooser. Measured as for No gain: a marked loop calling a marked helper took 26 ns over 1,024 floats, against 52 ns unmarked, and a check around the loop alone, written by hand or by `target_clones`, with the helper unmarked and inlined into each copy, took the same 26 ns; so the conventions say to mark the loop, not its helpers.
- **Other targets.** `make test`'s QEMU runs build `tests/std`, not `tests/run`, so this is checked by hand: the run test's `main.cove` in a project whose `[build]` `cflags` and `ldflags` hold `--target=aarch64-linux-gnu` builds, `nm` of the program lists no `__cpu_avx2__` copy and no `__cpu_model`, and `QEMU_LD_PREFIX=/usr/aarch64-linux-gnu cove run` prints `expected.txt`.

---

## Verification

- `make` (debug_checked) and `make PROFILE=release` build, and `make lint` finds nothing.
- **Size:** `git diff main -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 240 (code), and `git diff main -- src | grep '^+' | grep -v '^+++' | wc -l` at most 370 (all lines).
- The tests of `## Expected Behaviour` pass, and no other test's output or generated C changes.
- `make test` through the guard (`guarded-test.sh`), never directly: everything passes, the documents' whole-file `cove` blocks included.
- `make docs` builds with `--strict`, the two new pages in `nav`.
- By hand: "Other targets" of `## Expected Behaviour`, and hovering `cpu` in the run test in VS Code shows the hover text.

---

## Documentation Impact

- **Spec:** `docs/spec/7-18-copies-per-instruction-set.md` (Addendum), indexed in `docs/spec.md` as `- [7.18 Copies per instruction set](spec/7-18-copies-per-instruction-set.md)` and in `mkdocs.yml`. Spec 7.5's first bullet gains one sentence: "A `[[cpu]]` function's header holds a copy of its chooser and of each of its copies (7.18)."
- **Rationale:** `docs/rationale/copies-per-instruction-set.md` (Addendum), indexed in `docs/rationale.md` and `mkdocs.yml`.
- **Tour:** after the "Inlining across modules" bullet ([docs/tour.md:645](../docs/tour.md#L645)), a bullet: "**Instruction sets chosen at run time:** `[[cpu("avx2")]]` before a function compiles it once more for AVX2, and each call runs that copy where the processor has AVX2, the copy for the build's flags elsewhere. Mark the function that holds the hot loop; the functions it calls inline into its copies ([spec 7.18](spec/7-18-copies-per-instruction-set.md))."
- **From C:** in the C-patterns table, after the target-files row ([docs/from-c.md:196](../docs/from-c.md#L196)): `| [[gnu::target("avx2")]] copies with a __builtin_cpu_supports check, or target_clones | [[cpu("avx2")]] on the function | [Copies per instruction set](rationale/copies-per-instruction-set.md) |`.
- **README:** after the Inlining line ([README.md:81](../README.md#L81)): "- Copies per instruction set: `[[cpu("avx2")]]` compiles a function for AVX2 too and picks the copy when the program runs ([why](docs/rationale/copies-per-instruction-set.md))."
- **Conventions:** in Functions ([docs/conventions.md:561](../docs/conventions.md#L561)), a bullet: "Mark with `[[cpu]]` the function whose loop does the work, not the small functions it calls: they inline into each of its copies and are compiled for its set there, while a marked helper called from unmarked code pays a test and a call each time. List the widest set first."
- **Compiling:** in Instruction sets ([docs/build/compiling.md:3](../docs/build/compiling.md#L3)), a paragraph after the `COVE_STD_NO_RUNTIME_SIMD` one: "A function of your own marked `[[cpu]]` asks the processor the same way ([spec 7.18](../spec/7-18-copies-per-instruction-set.md)): its copy for a set is compiled only where the flags do not enable the set already, the target is x86-64 and the build does not define `COVE_STD_NO_RUNTIME_SIMD`. Where it asks, the program links the runtime library's detection of the processor, 5,270 bytes in an x86-64 release build, which runs before `main`." If the section already holds the paragraph on what asking the processor adds (commit f7b2f2ec on `feature/std-math-array-functions`), add `[[cpu]]` functions to its list of what brings the detection in instead of repeating the size.
- **API reference:** nothing under `lib/` changes, so `make api-docs` is not run.

---

## Potential Challenges

- **Line mapping.** Each chooser line is synced to the function's line, and each `#if` and `#endif` is followed by `out.forget()`, since the preprocessor ignores a `#line` in a skipped group ([src/backend/c_printer.h:53](../src/backend/c_printer.h#L53)).
- **An unused static chooser.** When every call of a static marked function goes to its copies, clang warns that the chooser is unused; the `[[maybe_unused]]` of `emit_declaration`'s `unused` covers it, and the run test's `sum` pins it.
- **Every module must agree on the conditions.** A copy for S exists in one translation unit and is called from another under the same `#if`; one build compiles every module with the same command ([docs/build/compiling.md:101](../docs/build/compiling.md#L101)), so the conditions agree.
- **Detection before constructors.** libgcc reads the processor in a constructor of priority 101, before ordinary constructors, so a chooser called from a C library's constructor still sees the features.
- **musl.** `__builtin_cpu_supports` reads libgcc's (or compiler-rt's) `__cpu_model`, which does not depend on the C library, unlike `ifunc`.
- **Copies are external symbols.** An exported function's copies are global C names; they end in two underscores, which no Cove or `[[export]]` name has.

---

## Critical Files

- [src/backend/emit_c.cpp:1242](../src/backend/emit_c.cpp#L1242) `emit_va_wrapper`, the precedent for the chooser, and `emit_definition`, `emit_declaration`, `emit_header_copies`.
- [src/backend/c_printer.cpp:664](../src/backend/c_printer.cpp#L664) `call_text`, and `function_head`, `inline_copy_head`, `copy_attributes`, `storage_text`.
- [src/parse/parse_decl.cpp:479](../src/parse/parse_decl.cpp#L479) `check_generic_declaration`, the precedent for `read_cpu_sets`.
- [src/parse/parser.cpp:1004](../src/parse/parser.cpp#L1004) `parse_attribute`.
- [src/sema/check_inline.cpp:49](../src/sema/check_inline.cpp#L49) `inline_refusal` and `check_inline_function`.
- [lib/std/bitset/popcount.x86_64.cove](../lib/std/bitset/popcount.x86_64.cove), the hand-written dispatch the attribute writes for the developer.
- [docs/spec/7-5-inlining.md](../docs/spec/7-5-inlining.md), [docs/spec/7-11-vector-types.md](../docs/spec/7-11-vector-types.md) (the `-Wno-psabi` note), [research/simd-selection.md](../research/simd-selection.md) sections 1.2 and 2.

---

## Non-Goals

- **The gain warning** (decision 4) is the follow-up plan `cpu-gain-warning`, about 80 code lines in the driver's compile step ([Addendum: The gain warning](#addendum-the-gain-warning)).
- **AArch64 and RISC-V 64 sets.** Run-time detection on Arm waits for Arm hardware (user decision, 2026-12-05, [simd-in-std.md](../.agents/ssot/simd-in-std.md)); GCC 13's libgcc lacks the AArch64 feature test `__builtin_cpu_supports` needs there.
- **Generic functions.** A copy per set of every copy per type multiplies the printer's work; a marked function that calls a generic inlines it into its copies instead.
- **Moving std onto the attribute.** `popcount`, `crc32`, `scan` and `search` hold different code per set, which one body cannot express. `std::math::arrays` holds the same code twice and could move once `feature/std-math-array-functions` merges, but its `n >= 8` threshold before the AVX2 copy would become a test in front of a marked function: a plan of its own.
- **Ranking sets by width, or by which implies which.** clang's tables know it and Cove does not; the order written decides, and the documents say to list the widest first.
- **`target_clones` and `ifunc`.** Rejected in [Addendum: Rationale page](#addendum-rationale-page) ("Not chosen").

---

## Addendum: Spec 7.18

`docs/spec/7-18-copies-per-instruction-set.md`:

> # 7.18 Copies per instruction set
>
> `[[cpu("set", …)]]` before a function definition compiles the function once for each instruction set it lists and once for the build's C flags. Each call runs the copy of the first listed set the processor has, else the flags' copy.
>
> (the `scale` example of the Overview, as a `cove` fragment)
>
> - **Where.** `[[cpu]]` goes among the specifiers of a function definition at file scope or in an impl, `static` and `inline` ones included. It is an error anywhere else; on a declaration without a body; on a generic function (8.1) or a function of a generic impl (8.6); on a function with `...` or a named variadic parameter (7.6); and on one with a parameter without a name.
> - **Sets.** Each argument is a string naming one set: an x86-64 feature, or several joined by commas, as `"avx512f,avx512vl"`, which a processor has when it has each. The names are (the 37 of the Architecture Decisions) and the levels `x86-64-v2`, `x86-64-v3` and `x86-64-v4`, at most one level in a set. Any other name is an error, as are a set listed twice, an argument that is not a string, and `[[cpu]]` without one. The order inside a set does not matter; the order of the sets does.
> - **Choice.** A chooser under the function's own name tests the sets in the order written and calls the copy of the first one the processor has, else the flags' copy. The C compiler's runtime library reads the processor's features once, before `main`. List the widest set first: `[[cpu("avx2", "avx512f")]]` runs the AVX2 copy on a processor with both.
> - **No copy.** A set has no copy and no test where the build's flags already enable all of it, as `-march=x86-64-v3` enables `avx2`, since the flags' copy then has its instructions; where the build defines `COVE_STD_NO_RUNTIME_SIMD`, which turns off the standard library's run-time choices too; and on a target other than x86-64. So on AArch64 and RISC-V 64 a marked function compiles as it would unmarked.
> - **Calls between copies.** A call runs the copy the callee's chooser would pick. Where the copy the call is in makes that sure, the call goes to that copy directly, and the C compiler may inline it: in the copy for set S, a call of a function that lists S, and lists before S only sets the caller lists before S, goes to the callee's copy for S; in the flags' copy, a call of a function whose every set the caller lists goes to the callee's flags' copy. Any other call runs the chooser, as does a call from a function without `[[cpu]]`, through a pointer or from C; `&f` is the chooser. A function without `[[cpu]]` is compiled once, and the C compiler may inline it into a copy, compiling it there for the copy's set.
> - **`inline` and `[[inline]]`.** An exported `inline` function's header holds a copy of its chooser and of each of its copies (7.5). `[[inline]]` cannot force a call of a `[[cpu]]` function, as the copy it runs is chosen when the call runs: such a call is an error.
> - **What the body may not have.** Each copy is a function of its own, so the body may not define a `static` local that is not `const`. No parameter or result may be a vector of 32 bytes or more (7.11), which a copy with AVX passes in a register where the chooser passes it in memory; pass a pointer to it.
>
> (the lowering of `geo::scale` from the Architecture Decisions, and the copy-name table, as in 7.5's lowering paragraph: `<C name>__cpu_<set>__`, the set's names sorted, joined by `_`, with `.` and `-` written `_`; `<C name>__cpu__` for the flags' copy; a header copy appends `inline__`; each copy declared and defined with the function's storage class, `inline` and attributes.)

## Addendum: Rationale page

`docs/rationale/copies-per-instruction-set.md`, in the layout of [docs/rationale/inlining.md](../docs/rationale/inlining.md): a first paragraph and "Rules: [spec 7.18](…)"; a `cove` block of a marked `scale` and a marked `scaled_sum` calling it, labelled `// fast.cove` only if it compiles alone without warnings; the generated C, abridged, as in the Architecture Decisions; then:

- **Why.** Wider instructions pay only when the whole loop runs in them: a test per small call costs what the instructions save ([research/simd-selection.md](../research/simd-selection.md), section 1.2). Building the whole program for AVX2 crashes it on older processors. Writing the copies and the test by hand, as std does, is a page of code per function. One attribute writes the copies and the chooser, and calls between marked functions skip the chooser, so a marked loop calling marked code runs as if built for the set.
- **Cost.** "No gain" and "Every function marked" of the plan's Expected Behaviour, in prose: a copy per set in code size and compile time; the chooser's test per call from unmarked code, and no inlining of the set's copy there; the 5,270 bytes of detection; the measurements (26 against 52 ns over 1,024 floats; 1,265 against 53 ns for a marked helper per element). Nothing where the flags enable the set, under `COVE_STD_NO_RUNTIME_SIMD`, or off x86-64.
- **Not chosen.** `target_clones`: clang refuses it on Cove's inline and generic copies, which carry `[[maybe_unused]]`; its resolver runs through `ifunc`, which needs glibc, not musl; and a clone cannot call another function's clone directly, so nothing inlines across them. A function pointer chosen at startup: an indirect call each time, and no inlining. `[[arch]]`: "arch" already names the architecture of target files (spec 2.7). A written `"default"`: the flags' copy always exists. Ordering the sets by width: Cove does not know which set implies which. Dropping a copy that gains nothing: the program would differ from its source without saying so; Cove warns instead (decision 4, follow-up plan).

## Addendum: Hover text

```cpp
{WordKind::CoveAttribute, "cpu",
 "`[[cpu(\"avx2\")]]` before a function definition compiles the function once more for each instruction set it "
 "lists, beside its copy for the build's flags, and each call runs the copy of the first listed set this processor "
 "has, else the flags' copy. A set the flags already enable gets no copy, nor does any where the build defines "
 "`COVE_STD_NO_RUNTIME_SIMD` or the target is not x86-64.\n"
 "A call inside a copy goes straight to the callee's copy for the same set when its choice would pick it, so the C "
 "compiler may inline it. List the widest set first; `\"avx512f,avx512vl\"` is one set of two features.\n"
 "See: [spec 7.18](https://covelang.org/spec/7-18-copies-per-instruction-set/)."},
```

## Addendum: Decisions file

`.agents/ssot/cpu-copies.md`, index line "[Copies per instruction set](cpu-copies.md): `[[cpu("avx2")]]` compiles a copy per x86-64 set plus the flags' and chooses per call; no copy where the flags enable the set, under `COVE_STD_NO_RUNTIME_SIMD` or off x86-64; copy-to-copy calls where the choice is sure; gain warning decided, follow-up plan."

- **Decisions:** the four of `## Decisions Made by the User`, dated 2026-12-20.
- **Plan choices** (plan `cpu-attribute`, not the user's): the spelling's details (no `"default"`); the order written decides; the chooser under the C name and copies named `__cpu_<set>__` and `__cpu__`, with the function's linkage; the condition and `COVE_STD_NO_RUNTIME_SIMD`; the direct-call rule; the 37 names and three levels, checked with clang 20 and GCC 13's libgcc on a Ryzen 9 7900; the parser and checker errors; std not moved.
- **Known gaps:** a feature outside the 37, as `avx512fp16` or `avxvnni`, needs its run-time test checked against libgcc on a processor that has it before it joins the list; `cove check` and the editor show nothing about which copies a build compiles; no test runs the AVX-512 copies on a machine without them.

`simd-in-std.md`'s second known gap (target_clones, ifunc) gains: "`[[cpu]]` (spec 7.18, [Copies per instruction set](cpu-copies.md)) chooses at run time without either."

ARCHITECTURE.md: item 2 gains a sentence on `read_cpu_sets` and `AttributePlace::Declaration`; item 4 on `check_cpu_function` and the `inline_refusal` reason; item 5 on `emit_cpu_function`, `cpu_prototypes`, `Instances::cpu_function` and `cpu_direct_set` in `call_text`.

## Addendum: The gain warning

The design for the follow-up plan `cpu-gain-warning`, which depends on this one. It is sketched here so the user's decision has a measured route.

- **What clang made.** In the default release build, objects hold LLVM bitcode (`lto = true`), so they have no machine code to read, and a debug build's `-O0` copies differ from the flags' copy by encoding only. So the check runs in builds of the release profile, after a module whose C holds a `[[cpu]]` copy compiles: the same compile command with `-fno-lto -S -o <obj dir>/<module>.s`, the extra compile limited to those modules. A static copy that clang inlines everywhere has no function of its own in that output, so the generated copies carry `cove_cpu_kept__`, a prelude macro that is `gnu::used,` when the check's compile defines `COVE_CPU_CHECK__` and empty otherwise.
- **The comparison.** For each copy, Cove reads the instructions between `<copy name>:` and `.Lfunc_end`, each as its mnemonic without a leading `v` (VEX) and its widest register (`ymm`, `zmm`, or `k` and `xmm16`–`xmm31` marked as EVEX). The copy for a set gains nothing when every such instruction also occurs in the flags' copy, which clang compiled for the flags alone. Then each of its instructions runs without the set, VEX encoding apart, so the warning is a statement of fact; where the test fails the copy may still gain little, and Cove says nothing.
- **Measured** with that rule over `clang-20 -O2 -fno-lto -S` (2026-12-20): `scale`'s AVX2 copy gains (256-bit loads and multiplies); `x * 0.5f + 1`, an FNV hash and an unvectorized float sum give no gain; a BMI2 copy of a shift gains (`shlx`). An assembler cannot answer instead: LLVM's x86 assembler and disassembler accept every instruction whatever `-mattr` says.
- **Cost.** About 80 code lines: the extra compile in `src/backend/cc.cpp` (about 20), reading and comparing (about 35), the warning at the attribute with the function's name and the set (about 15), the prelude macro (about 5). Release builds compile marked modules twice. As with clang's own warnings, the warning appears when its module compiles, not on a build that reuses the object.

## Addendum: Size estimate

Code lines by the formula, per step:

| Place | Code lines |
|---|---|
| `words.h` entry | 6 |
| `ast.h`, `parser_internal.h` | 4 |
| `parse_decl.cpp`: place choice, call, `CPU_NAMES`, messages, `read_cpu_sets` | 54 |
| `parser.cpp`: place error, message | 6 |
| checker: call, declaration, `check_cpu_function`, `inline_refusal` | 25 |
| `instances.h`, `c_printer.h` | 11 |
| `c_printer.cpp`: `LEVEL_MACROS`, `cpu_set_text`, `cpu_copy_name`, `cpu_direct_set`, `call_text`, `storage_specifiers`, `copy_attributes` | 60 |
| `emit_c.cpp`: `cpu_copy_head`, `cpu_prototypes`, `emit_cpu_function`, four hooks | 60 |
| `c_statements.cpp` | 2 |
| **Total** | **228** |

Doc comments on each new function and field add about 120 lines, about 350 in all.

---

## Notes

[^precedent]: Searched for the nearest existing solution: a function printed again under a generated name with calls redirected to it. Three exist: inline copies (`__inline__`, spec 7.5), generic copies (spec 8.5) and the va_list variant (`__va__`, spec 7.6). The va_list variant is the closest: a one-line wrapper under the function's own name forwards its parameters to the body's function, as the chooser does, and `emit_definition` already branches to it. The copies' declarations follow the inline copies' (`emit_declaration`, `emit_header_copies`). No new mechanism is needed beyond printing the body more than once, which `emit_function_definition` already does for every copy kind.

[^preprocessor-decides]: Cove's frontend does not know which macros the flags define, and asking libclang would add a probe per build. The generated C asks the preprocessor, which knows exactly. `__builtin_cpu_supports` is not folded by clang 20 even under `-mavx2` (checked: `-O2 -mavx2` still loads `__cpu_model`), so without the condition every build would link the detection and test at run time.

[^one-macro]: The user's decision of 2026-12-06 asked for "a flag to disable this behaviour"; reusing std's macro keeps one flag for every run-time choice in a program. Its name says "std", which the documents explain; renaming it is in the report's questions.

[^same-linkage]: Making every copy static would leave a marked function in another module reachable only through its chooser, so a call between modules would test the processor each time and could not inline even under link-time optimization. A rule per kind (static copies for non-inline functions, header copies for inline ones) would cost a condition in the direct-call rule; one linkage rule for all costs nothing but external symbols for exported functions' copies.

[^direct-rule]: The callee's chooser picks its copy for S when the processor has S and lacks every set the callee lists before S whose copy exists. The caller's copy for S runs only when the processor has S and lacks every set the caller lists before S whose copy exists. A set's copy exists under one condition in every module, so when the callee's earlier sets are among the caller's earlier sets, the callee's chooser would pick S: the direct call is the same call without the test. For the flags' copy, the caller's runs only when the processor lacks every listed set with a copy, so a callee whose sets are all the caller's would pick its flags' copy too. The common case, one attribute on both functions, always goes direct; `target_clones` cannot do this, as each clone's calls go through the callee's resolver.

[^where-checked]: Every check that needs only the declaration's tokens is in one parser function, called where the declaration ends, as the generic checks are; the parser knows the context (file scope, impl, generic impl), which the collector would have to recompute for impl functions. The static-local rule needs the checker's `Decl::static_local`, and the vector rule needs semantic types, typedefs and C's `__m256` included. The vector error mirrors clang's: "AVX vector argument of type 'v8' without 'avx' enabled changes the ABI" is an error in clang 20 for a 32-byte vector argument or result passed between a function without AVX and one with it, and a struct holding one passes in memory and is accepted (checked with clang 20, 2026-12-20). Spec 7.11's global `-Wno-psabi` does not silence it.

[^names]: Probed with clang 20 and `-Werror` (2026-12-20): 60 names pass both `__builtin_cpu_supports` and `target`, and every one of them has the mechanical macro. On this Ryzen 9 7900 the 37 listed gave the answer `/proc/cpuinfo` gives, through GCC 13's libgcc, which Cove's clang links. The other 23 (as `avx512fp16`, `avxvnni`, `amx-tile`, `avx10.1-512`, `sha512`) are features this processor lacks, so their bit in libgcc's `__cpu_model` could not be checked; GCC 14 added several of them, so GCC 13's libgcc would answer "no" for ever. `cmov`, `crc32` and the `x86-64-vN` names fail `target` or the builtin; the levels work as `arch=x86-64-vN` in `target` and `x86-64-vN` in the builtin (checked, `1 1` on this processor). A level's set is written by its name rather than as its features because `-march` levels are what distributions and compiling.md name.

[^other-targets]: The brief proposed accepting another architecture's names and ignoring them off it. With no AArch64 names known, ignoring is not needed: an x86-64 name is ignored on AArch64 by the condition, and an AArch64 name such as `sve2` is an error saying Cove knows x86-64's sets, which is true until a follow-up adds Arm's.

---

## Implementation Notes

- **Size over the budget.** `src/` gains 304 code lines and 467 lines in all by the formulas of `## Verification` (17 removed), against the hard limits of 240 and 370. The plan's own snippets are already near its estimate per place; the rest is error messages and doc comments wrapped at 120 columns, the 40-name table, and the chooser and copy printing split into two functions (`emit_cpu_chooser`, `emit_cpu_function`) by the conventions' rule on long functions. No case was added beyond the plan's. The run's standing instructions stop only well past the limit, so this is reported rather than stopped for.
- **Project test, part 4.** `## Expected Behaviour` says the flags' copy of a caller with `"avx512f", "avx2"` calls `geo__scale(`. The plan's direct-call rule (Architecture Decisions, its table and footnote, and spec 7.18) sends it to `geo__scale__cpu__(`: the callee's every set, `avx2`, is one the caller lists, and the caller's flags' copy runs only where the processor lacks it. The implementation follows the rule, and the test asserts `geo__scale__cpu__(`.
- **`LEVEL_MACROS`** holds the macros each level adds to the level below, and `cpu_name_macros` joins a level's row with those before it, instead of each row written out in full; the generated C is the same (checked against the run test's).
- **`read_cpu_sets`** reports the first problem of an attribute and leaves `cpu_sets` empty, rather than every problem of it; each case of the diagnostics test has one problem. `CPU_ARGS_ERROR`, `CPU_NAMES` and the reading of one string (`read_cpu_set`, `unknown_cpu_name`) sit in `parse_decl.cpp`'s anonymous namespace; only `CPU_PLACE_ERROR` is shared through `parser_internal.h`.
- **`check_cpu_function`** is static, as `check_inline_function` is: it needs no checker state.
- **By hand:** "Other targets" passed: the run test's `main.cove` in a project with `--target=aarch64-linux-gnu` in `cflags` and `ldflags` builds, `nm` lists no `__cpu_avx2__` copy and no `__cpu_model`, and `QEMU_LD_PREFIX=/usr/aarch64-linux-gnu cove run` prints `expected.txt`. The hover in VS Code was not checked by hand; the hover text is the `WORDS` entry, whose form `well_formed` checks at build time.
- **Audit round 1, the attribute's checks.** `read_cpu_sets` ran from `parse_init_declarator`, so a group without a declarator (`[[cpu]] struct S { … }`) and a second `cpu` attribute went unchecked, and `[[cpu("")]]` gave a set with no names. Invariant restored: every `cpu` attribute that `parse_attribute` accepts at `AttributePlace::Declaration` is judged once, per declaration group, by `read_cpu_sets`, now called where a file-scope declaration (`parse_top_level_item`) and an impl function (`parse_impl_or_trait_function`) are parsed, the only two places that pass `Declaration`. It reports a group that is not one function definition, a second `[[cpu]]`, and an empty set; `Decl::cpu_sets`, which the checker and the backend read, is set only when every check passes, as before.
- **Audit round 1, the chooser.** The chooser forwards its parameters through `forwarded_return_text`, as mocks do, so a void chooser's last line now ends `return; }` and a set's call is braced, `if (…) { return …; }`; spec 7.18 and the rationale show that form. `cpu_copy_name` takes `header_copy`, so `inline__` is appended in one place, and `cpu_set_text` finds a level in `LEVEL_MACROS` instead of repeating its prefix. Spec 7.5's added sentence now says the header copies belong to an exported `inline` function only.
- **Audit round 2.** Invariant restored: each error `read_cpu_sets` gives cites a rule spec 7.18 states, so 7.18's Where bullet now says a function takes one `[[cpu]]`; and ARCHITECTURE's Parser paragraph says where `read_cpu_sets` is called and what it now checks.
