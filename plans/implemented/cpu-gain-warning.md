---
depends-on: [cpu-attribute]
---

# The Gain Warning of `[[cpu]]` — Implementation Plan

## Overview

After a release build links a program, Cove reads each `[[cpu]]` copy from the program and warns where a set's copy uses nothing that the copy for the build's flags lacks:

```text
source/geo.cove:9:1: warning: 'half': the "avx2" copy uses no instruction or register that the copy for the build's flags lacks (VEX re-encoding apart); the marking gains nothing for "avx2" (spec 7.18)
```

The copy stays in the program. `[[cpu]]` itself, the chooser and the copies come from plan `cpu-attribute` ([plans/cpu-attribute.md](cpu-attribute.md)), which this plan follows. This plan adds three things. In a release build on x86-64, the backend marks every copy `[[gnu::used]]` and records it in `Program::cpu_copies`. After the link, `check_cpu_gains` in [src/backend/cc.cpp](../src/backend/cc.cpp) runs the `llvm-objdump` of clang's LLVM installation over the program and compares each set's copy with the flags' copy. The driver turns the check on in `build_project` and `test_project` ([src/main.cpp:942](../src/main.cpp#L942), [src/main.cpp:1043](../src/main.cpp#L1043)). The container image gains `llvm-20`, which holds `llvm-objdump`.

**Budget (hard): at most 100 added lines of code in `src/` and at most 180 added lines in all**, by the formulas in `## Verification`. The estimate is about 92 code lines and about 165 in all ([Addendum: Size estimate](#addendum-size-estimate)). If the implementation passes either limit, stop and report rather than trimming by special cases.

---

## Decisions Made by the User

Made on 2026-12-20; not open.

1. When the copy clang made for a listed set uses nothing beyond the build's flags' set (no 256-bit register, no instruction the flags lack; VEX re-encoding of the same instruction alone counts as no gain), Cove warns, stating that measured fact, for example "`scale`: the AVX2 copy uses no AVX2 instruction; the marking gains nothing". Cove does not drop the copy itself.
2. The warning is its own plan, this one, implemented after `cpu-attribute`.
3. `COVE_STD_NO_RUNTIME_SIMD` turns off every run-time choice; no copy then exists to check (from `cpu-attribute`).

Everything else in this plan is a plan choice, open to change. The sketch in `cpu-attribute`'s "Addendum: The gain warning" proposed a second compile of each marked module with `-fno-lto -S`; this plan reads the linked program instead, with no second compile.[^read-the-program]


The user asked (2026-12-20) that open questions be decided as recommended and shown at the end, so these are plan choices decided that way, not user decisions: the linked program is read, keeping every copy with `[[gnu::used]]` in release builds on x86-64; the container image gets `llvm-20` for `llvm-objdump`; the "cannot tell" warning stays a warning that `-Werror` turns into an error; and the missed warning described under known gaps is accepted as a gap.

---

## Architecture Decisions

### Cove reads the copies from the program it linked

The check reads the machine code of the program the build just linked, so what it states is what the program holds. With link-time optimization, on by default in release builds, the copies only take their final form at the link: the objects hold LLVM bitcode, and the link may inline another module's function into a copy.[^read-the-program]

The precedent is the names file: the backend records what it printed in a `Program` field (`Program::debug_names`, [src/program.h:398](../src/program.h#L398), filled from `Instances::debug_names`, [src/backend/emit_c.cpp:1472](../src/backend/emit_c.cpp#L1472)), and the driver acts on it after the link (`write_debug_names`). `Program::cpu_copies` follows the same path, and `check_cpu_gains` runs beside `write_debug_names`.

### A release build on x86-64 keeps every copy whole

`Program::keep_cpu_copies` is true for a project build or test build of the release profile whose target is x86-64. Only then does the backend print `[[gnu::used]]` on each copy and record each set's copy, and only then is there anything to check. `[[gnu::used]]` keeps a function's own body in the program even where the C compiler also inlines it, so both copies of every marked function can be found by name.[^keep-copies]

The debug profile, single files, `cove check` and the editor check nothing.[^which-builds]

### The rule: every instruction of the set's copy occurs in the flags' copy

Cove reads each instruction of the two copies as a **key**: its mnemonic with any prefixes, a leading `v` dropped from the mnemonic, then `/ymm` when an operand is a 256-bit register, or `/evex` when one is a 512-bit register, a mask register, `xmm16` to `xmm31`, or a `{…}` decoration. Padding (`nop…`, `int3`) is left out. The set's copy gains nothing when every key it holds is also a key of the flags' copy.[^rule-exact]

| Instruction, as llvm-objdump prints it | Key |
|---|---|
| `mulss %xmm1, %xmm0` | `mulss` |
| `vmulss %xmm1, %xmm0, %xmm0` | `mulss`: same as above, VEX encoding apart |
| `vmulps %ymm1, %ymm0, %ymm0` | `mulps/ymm` |
| `vaddps %zmm2, %zmm1, %zmm0 {%k1}` | `addps/evex` |
| `shlxq %rsi, %rdi, %rax` | `shlxq` |
| `lock cmpxchg16b (%rdi)` | `lock cmpxchg16b` |
| `nopw %cs:(%rax,%rax)` | none: padding |

Measured on clang 20's output, with and without LTO ([Addendum: Measurements](#addendum-measurements)):

| Function | Set | Keys of the set's copy missing from the flags' copy | Warning |
|---|---|---|---|
| `scale`: `v[i] *= k` over an array | `avx2` | `mulps/ymm`, `movups/ymm`, `broadcastss/ymm`, `zeroupper`, … | none |
| `half`: `return x * 0.5f + 1;` | `avx2` | none | yes |
| `fnv`: an FNV-1a hash of bytes | `avx2` | none | yes |
| `sum`: `s += v[i]` over floats, unvectorized | `avx2` | none | yes |
| `shift`: `return x << n;` | `bmi2` | `shlxq` | none |

### Where Cove cannot read the copies, it says once that it cannot tell

A set's copy that the program does not hold was never compiled: its condition failed, as when the flags enable the set or the build defines `COVE_STD_NO_RUNTIME_SIMD` (spec 7.18). Cove says nothing about it, which is exact, since that set has no copy. The flags' copy is always compiled and kept, so when it is missing, Cove cannot read the program. Cove then warns once, without a place, and checks nothing more:

```text
warning: cannot tell whether the copies of '[[cpu]]' functions gain anything: 'build/release/app' lists no symbol 'geo__scale__cpu__', which Cove had the C compiler keep (spec 7.18)
```

The same warning, with its own reason, covers an `llvm-objdump` that cannot start or that fails: `'/usr/lib/llvm-20/bin/llvm-objdump' could not be started: No such file or directory`, or `… failed (exit status 1)` after its own output.[^cannot-tell]

### Both warnings follow `-Werror`, on every build

Both are Cove warnings, so `-Werror` makes them errors (`warning`, [src/support/diag.h:20](../src/support/diag.h#L20)), and the build then fails after the link, leaving the program in place. The check runs on every release build that links or reuses the program, as Cove's own warnings appear on every build, so a build under `-Werror` keeps failing until the marking changes.[^every-build]

### `llvm-objdump` is found beside clang

Its path is `llvm-objdump` in the directory of `CcCommand::cc[0]`, the clang of libclang's own installation, whose path is fixed when cove is built. The container image's runtime stage installs `llvm-20`, which holds it; `clang-20` does not bring it.[^objdump]

---

## Public API

The warning and the generated C are the user-visible surface; no Cove syntax changes.

Generated C in a release build on x86-64, per copy (heads from `cpu-attribute`'s `cpu_copy_head`):

```c
[[gnu::target("avx2")]] [[gnu::used]] void geo__scale__cpu_avx2__(float *v, size_t n, float k) { … }
[[gnu::used]] void geo__scale__cpu__(float *v, size_t n, float k) { … }
```

Compiler interfaces:

```cpp
// src/program.h, beside debug_names
struct CpuCopy {
    Loc loc;                 // the `[[cpu]]` attribute's place
    std::string function;    // the function's name as written, `scale`
    std::string set;         // the set as Decl::cpu_sets holds it, `avx2,bmi2`
    std::string copy;        // the set's copy's C name, `geo__scale__cpu_avx2__`
    std::string flags_copy;  // the flags' copy's C name, `geo__scale__cpu__`
};
// in struct Program
bool keep_cpu_copies = false;
std::vector<CpuCopy> cpu_copies;

// src/backend/cc.h
struct CpuCopy;
bool check_cpu_gains(const CcCommand &cmd, const std::vector<CpuCopy> &copies, const std::string &exe);
```

---

## Internal Structure

### Recording (`src/backend/`)

`Instances` gets `bool keep_cpu_copies = false;` and `std::vector<CpuCopy> cpu_copies;` beside `debug_names` ([src/backend/instances.h:79](../src/backend/instances.h#L79)). `emit_program` sets the first from `program.keep_cpu_copies` after constructing `instances` ([src/backend/emit_c.cpp:1449](../src/backend/emit_c.cpp#L1449)) and moves the second into `program.cpu_copies` beside `debug_names` ([src/backend/emit_c.cpp:1472](../src/backend/emit_c.cpp#L1472)).

In `cpu_copy_head` (`cpu-attribute`, `src/backend/emit_c.cpp`):

```cpp
std::string kept = active_instances().keep_cpu_copies && !header_copy ? "[[gnu::used]] " : "";

return target + kept + attributes + function_head(…as in cpu-attribute…);
```

In `emit_cpu_function` (`cpu-attribute`), before its copies print, when `instances.keep_cpu_copies && !header_copy`, one record per listed set:

```cpp
for (size_t set = 0; set < function.cpu_sets.size(); set++) {
    instances.cpu_copies.push_back({.loc = find_attribute(function.group->attrs, "cpu")->loc,
                                    .function = function.name.name, .set = function.cpu_sets[set],
                                    .copy = cpu_copy_name(function, set),
                                    .flags_copy = cpu_copy_name(function, function.cpu_sets.size())});
}
```

An exported `inline` function's header copies (`header_copy`, names ending `inline__`) get neither: the check reads the copies in the function's own module, whose `.c` always defines them.

### Reading (`src/backend/cc.cpp`)

In the anonymous namespace:

```cpp
/**
 * The keys of the instructions of each function in `text`, llvm-objdump's disassembly, by function name: the rule of
 * spec 7.18's gain warning.
 */
std::map<std::string, std::set<std::string>> instruction_keys(const std::string &text);
```

Its loop, line by line over `text`:

- A line `<name>:` starts the function `name`; a line of only whitespace ends it. Lines outside a function are skipped ("Disassembly of section …", the file-format line).
- Inside one, drop everything from `#` (llvm-objdump's comments, as `# imm = 0x…` and `# xmm1 = xmm1[0,0],…`), then split the rest into words at spaces and tabs.
- The mnemonic is the words before the first word starting with one of `%$(*-0123456789`; the operands are the words from there on. Skip the line when the mnemonic is empty, or its last word starts with `nop` or is `int3`.
- Drop a leading `v` from the mnemonic's last word.
- Append `/evex` when the operands contain `%zmm`, `%k` or `{`, or a `%xmm` followed by a number of 16 or more (read with `std::atoi` after each `%xmm`); else `/ymm` when they contain `%ymm`.
- Insert the mnemonic's words, joined by one space, plus that suffix, into the function's set.

Then the public function:

```cpp
bool check_cpu_gains(const CcCommand &cmd, const std::vector<CpuCopy> &copies, const std::string &exe) {
    if (copies.empty()) {
        return true;
    }

    std::string objdump = (fs::path(cmd.cc[0]).parent_path() / "llvm-objdump").string();
    std::vector<std::string> names;  // a function with several sets names its flags' copy more than once, which is harmless

    for (const CpuCopy &copy : copies) {
        names.insert(names.end(), {copy.copy, copy.flags_copy});
    }

    std::string out;
    std::string err;  // llvm-objdump warns here of each set's copy the program lacks, which needs no answer
    int status = run_captured({objdump, "-d", "--no-show-raw-insn", "--no-leading-addr",
                               "--disassemble-symbols=" + join_path(names, ","), exe}, out, err);
    std::map<std::string, std::set<std::string>> keys = instruction_keys(out);
    auto unread = std::ranges::find_if(copies, [&](const CpuCopy &copy) { return !keys.contains(copy.flags_copy); });
    int errors = error_count();  // the warnings below are errors under -Werror

    if (status > 0) {
        std::fputs(err.c_str(), stderr);
    }

    if (status != 0 || unread != copies.end()) {
        std::string why = status == -1 ? "'" + objdump + "' could not be started: " + err
                          : status != 0 ? "'" + objdump + "' failed (" + ending_text(status) + ")"
                                        : "'" + exe + "' lists no symbol '" + unread->flags_copy +
                                              "', which Cove had the C compiler keep";
        warning(Loc{}, "cannot tell whether the copies of '[[cpu]]' functions gain anything: " + why + " (spec 7.18)");

        return error_count() == errors;
    }

    for (const CpuCopy &copy : copies) {
        auto found = keys.find(copy.copy);  // missing: the set's copy was not compiled, so there is nothing to check

        if (found != keys.end() && std::ranges::includes(keys[copy.flags_copy], found->second)) {
            warning(copy.loc, "'" + copy.function + "': the \"" + copy.set + "\" copy uses no instruction or register "
                              "that the copy for the build's flags lacks (VEX re-encoding apart); the marking gains "
                              "nothing for \"" + copy.set + "\" (spec 7.18)");
        }
    }

    return error_count() == errors;
}
```

`run_captured` returns -1 with `err` saying why when the program cannot start, else the wait status ([src/backend/cc.cpp:524](../src/backend/cc.cpp#L524)). cc.cpp adds `#include <set>`, `#include <sstream>` (for the line loop, if it uses `std::istringstream`) and `#include "program.h"`.

### Driver (`src/main.cpp`)

`constexpr std::string_view X86_64 = "x86_64";` beside `AARCH64` ([src/main.cpp:155](../src/main.cpp#L155)), with the same kind of comment.

- `build_project`: before `make_cc_command`, `program.keep_cpu_copies = opts.release && program.target_arch == X86_64;`. The condition at [src/main.cpp:960](../src/main.cpp#L960) gains `|| !cove::check_cpu_gains(cmd, program.cpu_copies, exe)` after `write_debug_names`.
- `test_project`: the same assignment after `program.mocks.hooks = !opts.release;` ([src/main.cpp:1050](../src/main.cpp#L1050)), and `built` ([src/main.cpp:1081](../src/main.cpp#L1081)) gains `&& cove::check_cpu_gains(cmd, program.cpu_copies, exe)`.

The single-file paths (`build`, `build_and_run`) are unchanged: a single file has no profiles.

---

## Ordered Implementation Steps

1. **Data.** Add `CpuCopy`, `Program::keep_cpu_copies` and `Program::cpu_copies` to `src/program.h` beside `debug_names`, each with a doc comment. Add the two `Instances` fields. Check: `make` builds.
2. **Backend.** In `emit_program`, set `instances.keep_cpu_copies` and move `instances.cpu_copies` into the program. In `cpu_copy_head`, print `[[gnu::used]] ` after the target; in `emit_cpu_function`, record each set's copy (`## Internal Structure`). Check: in a scratch project holding the Overview's `scale`, `cove emit --release` writes `[[gnu::used]]` before both copies' heads in `build/release/c/geo.c`, and `cove emit` writes none in `build/debug/c/geo.c`.
3. **Reading.** Add `instruction_keys` and `check_cpu_gains` to `src/backend/cc.cpp` and the declarations to `src/backend/cc.h`. Check: `make` builds.
4. **Driver.** Add `X86_64`, the two assignments and the two calls in `src/main.cpp`. Check: `tests/project/test_cpu_gain.sh` of `## Expected Behaviour` passes (write it now), and `tests/project/test_cpu_copies.sh` still passes.
5. **Size and lint.** Run the two formulas of `## Verification` (both within the budget), `make lint`, then `make test` through the guard.
6. **Container image.** Add `llvm-20` to the runtime stage's `apt-get install` in the `Dockerfile` (line 45), and say why in the stage's comment: `llvm-objdump` reads a release build's `[[cpu]]` copies. Check: `grep -n 'llvm-20' Dockerfile` shows the runtime stage.
7. **Documents.** Per `## Documentation Impact`. Check: `make docs` builds with `--strict`, and `grep -rn 'follow-up plan' docs .agents/ssot/cpu-copies.md` finds nothing about the warning.
8. **Decisions and architecture.** Update `.agents/ssot/cpu-copies.md`, `.agents/ssot/c-compiler.md` and ARCHITECTURE items 5 and 7, per `## Documentation Impact`. Check: `grep -n 'check_cpu_gains' ARCHITECTURE.md .agents/ssot/cpu-copies.md` finds both.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/cc.h` |
| Modify | `src/backend/cc.cpp` |
| Modify | `src/main.cpp` |
| Create | `tests/project/test_cpu_gain.sh` |
| Modify | `Dockerfile` |
| Modify | `docs/spec/7-18-copies-per-instruction-set.md`, `docs/rationale/copies-per-instruction-set.md` |
| Modify | `docs/build/compiling.md`, `docs/build/container-images.md`, `docs/tour.md`, `docs/conventions.md`, `README.md` |
| Modify | `.agents/ssot/cpu-copies.md`, `.agents/ssot/c-compiler.md`, `ARCHITECTURE.md` |

---

## Expected Behaviour

### Project test: `tests/project/test_cpu_gain.sh`

Every case below runs on an x86-64 host, whatever its processor has, since Cove reads the copies and runs none of them; on any other host the script ends at once with status 0, as `test_matrix_types.sh` guards its x86-64 part. The script writes `source/geo.cove`, each attribute on its own line:

```cove
// source/geo.cove
import std::libc::stddef { size_t };
import std::libc::stdint { uint64_t };

[[cpu("avx2")]]
void scale(float *v, size_t n, float k) {
    for (size_t i = 0; i < n; i++) {
        v[i] *= k;
    }
}

[[cpu("avx2")]]
float half(float x) {
    return x * 0.5f + 1;
}

[[cpu("avx2")]]
uint64_t fnv(const unsigned char *p, size_t n) {
    uint64_t h = 1469598103934665603u;

    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211u;
    }

    return h;
}

[[cpu("avx2")]]
float sum(const float *v, size_t n) {
    float s = 0;

    for (size_t i = 0; i < n; i++) {
        s += v[i];
    }

    return s;
}

[[cpu("bmi2")]]
uint64_t shift(uint64_t x, unsigned n) {
    return x << n;
}
```

and a `source/main.cove` that calls each with values from `argc`, so none folds to a constant, and prints the results. The cases:

1. **Gain and no gain.** `cove build --release` succeeds. Its stderr holds exactly three warnings, at the lines of the `[[cpu` of `half`, `fnv` and `sum`, each `'<name>': the "avx2" copy uses no instruction or register that the copy for the build's flags lacks (VEX re-encoding apart); the marking gains nothing for "avx2" (spec 7.18)`, and none naming `scale` or `shift`.
2. **Every build.** A second `cove build --release`, which compiles and links nothing, prints the same three warnings.
3. **Without LTO.** With `[profile.release]` and `lto = false` appended to a copy of the fixture's `cove.project` (the script saves the original first), `cove build --release` prints the same three warnings.
4. **`-Werror`.** `cove build --release -Werror` fails (`fails`), its stderr holding `error: 'half': the "avx2" copy uses no instruction`.
5. **No copy, no check.** `cove build --release --cflag -march=x86-64-v3` and `cove build --release --cflag -DCOVE_STD_NO_RUNTIME_SIMD` each succeed with no warning: no set's copy was compiled.
6. **Debug builds and `cove check`.** `cove build` and `cove check` succeed with no warning, and `build/debug/c/geo.c` holds no `[[gnu::used]]`, where `build/release/c/geo.c` holds ten, one per copy.
7. **Cannot tell.** With `cove.project` back to the fixture's, then `[profile.release]` and `ldflags = ["-s"]` appended (a stripped program), `cove build --release` succeeds with one warning, `cannot tell whether the copies of '[[cpu]]' functions gain anything: '<program>' lists no symbol 'geo__scale__cpu__', which Cove had the C compiler keep (spec 7.18)` with `<program>` `build/release/app`, and no other.

### Behaviour not covered by a test

- **`llvm-objdump` missing.** Cove's path to it cannot be changed from a test. By hand: with `/usr/lib/llvm-20/bin/llvm-objdump` renamed, `cove build --release` of the test's project warns `cannot tell … '/usr/lib/llvm-20/bin/llvm-objdump' could not be started: No such file or directory (spec 7.18)` once.
- **AArch64.** `keep_cpu_copies` is false for a target other than x86-64, so nothing is recorded and `check_cpu_gains` returns at once; `cove emit --release --cflag --target=aarch64-linux-gnu` of the test's project writes no `[[gnu::used]]`, checked by hand.
- **Editors.** The VS Code extension shows what `cove check` reports, so the warning never appears there; only a release build's output shows it.

---

## Verification

- `make` (debug_checked) and `make PROFILE=release` build, and `make lint` finds nothing.
- **Size:** `git diff main -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 100 (code), and `git diff main -- src | grep '^+' | grep -v '^+++' | wc -l` at most 180 (all lines), measured against the `main` that holds `cpu-attribute`.
- `tests/project/test_cpu_gain.sh` passes, and no other test's output or generated C changes: a debug build's C and every single file's are unchanged.
- `make test` through the guard (`guarded-test.sh`), never directly.
- `make docs` builds with `--strict`.
- By hand: the two cases of "Behaviour not covered by a test" that name a command.

---

## Documentation Impact

- **Spec 7.18** (`docs/spec/7-18-copies-per-instruction-set.md`, written by `cpu-attribute`): a bullet after "Calls between copies":

    > - **Gain warning.** A project's build of the release profile for x86-64 reads each set's copy from the program it links, with the `llvm-objdump` of clang's LLVM installation, and warns at the attribute when the copy holds no instruction that the flags' copy lacks: an instruction is compared by its mnemonic without a VEX `v`, and by whether it uses a 256-bit register, or a 512-bit register, a mask register, `xmm16` to `xmm31` or an EVEX decoration. The copy stays. So that both copies can be read, such a build keeps each copy as a function of its own, also where the C compiler inlines it. A set without a copy has nothing to check. Where Cove cannot read the program, as when its symbols are stripped or `llvm-objdump` is missing, it warns once that it cannot tell. Other builds, `cove check` and the editor check nothing. `-Werror` makes both warnings errors.

- **Rationale** (`docs/rationale/copies-per-instruction-set.md`): in **Cost**, the sentences "No gain" ends with become: a release build on x86-64 warns where a copy gains nothing, measured as in this plan's table; such a build keeps each copy whole, 514 bytes of code more for `scale` and `fnv` together with LTO, and runs `llvm-objdump` once, about 0.1 s. In **Not chosen**, replace "Cove warns instead (decision 4, follow-up plan)" with "Cove warns instead (spec 7.18)", and add: "Checking a second compile of each marked module without LTO: with LTO, the release default, the link can inline another module's function into a copy, so that compile can show no gain where the program has one. Checking debug builds: without optimization every copy differs from the flags' copy only in encoding, so each would warn."
- **Compiling** (`docs/build/compiling.md`, Instruction sets): after `cpu-attribute`'s paragraph on `[[cpu]]`, one paragraph: a release build warns where a set's copy gains nothing over the flags' copy (spec 7.18); to read the copies it keeps each one whole and needs `llvm-objdump` of the same LLVM installation (Debian and Ubuntu: `llvm-20`); a stripped program (`-s` in `ldflags`) gives the cannot-tell warning, which `-Werror` makes an error, so strip after the build instead.
- **Container images** (`docs/build/container-images.md:7`): the image's row gains "llvm-objdump" after "libclang 20".
- **README** (`README.md:138`): the last sentence gains: "and `llvm-20`, whose `llvm-objdump` reads a release build's `[[cpu]]` copies for the gain warning ([spec 7.18](docs/spec/7-18-copies-per-instruction-set.md))."
- **Tour** (`docs/tour.md`, `cpu-attribute`'s "Instruction sets chosen at run time" bullet): one sentence before the spec link: "A release build warns where a copy gains nothing."
- **Conventions** (`docs/conventions.md`, `cpu-attribute`'s `[[cpu]]` bullet): one sentence: "Where a release build warns that a set's copy gains nothing, drop that set, or the attribute."
- **Decisions file** (`.agents/ssot/cpu-copies.md`): the index line's "gain warning decided, follow-up plan" becomes "gain warning in release builds on x86-64, read from the linked program". Decisions: this plan's three, dated 2026-12-20. Plan choices (plan `cpu-gain-warning`): reading the linked program, `[[gnu::used]]` on copies in those builds, `llvm-objdump` from clang's directory, the key rule, the once-only cannot-tell warning, the check on every release build. Known gaps: a copy that gains nothing can go unwarned when clang picks a baseline instruction for it that the flags' copy lacks (`ja` against `jae` in the measurements); identical-code folding by the linker (`--icf`) can leave one of two folded copies without its name, which gives the cannot-tell warning.
- **C compiler** (`.agents/ssot/c-compiler.md`, Plan choices): "`llvm-objdump` of the same installation, found beside clang, reads release programs for the `[[cpu]]` gain warning (plan `cpu-gain-warning`); the runtime image installs `llvm-20` for it."
- **ARCHITECTURE.md**: item 5 gains a sentence on `Instances::keep_cpu_copies`, `[[gnu::used]]` in `cpu_copy_head` and `Instances::cpu_copies`, moved to `Program::cpu_copies` as `debug_names` is; item 7 gains one on `Program::keep_cpu_copies` in `build_project` and `test_project` and `check_cpu_gains` (`instruction_keys`, `src/backend/cc.cpp`) after the link, beside `write_debug_names`.
- **API reference:** nothing under `lib/` changes.

---

## Potential Challenges

- **Function names in the disassembly.** With full LTO (`-flto=auto`), a kept copy keeps its C name as a local symbol, as measured; `--disassemble-symbols` finds local symbols too.
- **Missing-symbol warnings.** llvm-objdump writes `failed to disassemble missing symbol …` to stderr and exits 0 for each set's copy that was not compiled; `check_cpu_gains` prints its stderr only when it fails.
- **Header copies.** An exported `inline` function's header copies carry no `[[gnu::used]]`, so they cost nothing more in other modules; the check reads the module's own copies, compiled from the same body with the same flags.
- **Order in `test_project`.** `keep_cpu_copies` must be set before `generate_c`, which prints the copies; the assignment goes beside `mocks.hooks`, which has the same need.

---

## Critical Files

- [plans/cpu-attribute.md](cpu-attribute.md): `cpu_copy_head`, `emit_cpu_function`, `cpu_copy_name` and the copy conditions this plan builds on.
- [src/backend/cc.cpp:639](../src/backend/cc.cpp#L639) `compile_incrementally` (its `error_count` pattern for `-Werror`), `run_captured`, `ending_text`.
- [src/main.cpp:804](../src/main.cpp#L804) `write_debug_names`, the precedent for acting on a program field after the link; `build_project`, `test_project`.
- [src/backend/emit_c.cpp:1447](../src/backend/emit_c.cpp#L1447) `emit_program`, which moves `debug_names` into the program.
- [src/backend/c_statements.cpp:570](../src/backend/c_statements.cpp#L570) `note_function_name`, the recording precedent.
- [tests/project/test_lto.sh](../tests/project/test_lto.sh) and [tests/project/test_matrix_types.sh](../tests/project/test_matrix_types.sh), the shapes for the test script.

---

## Non-Goals

- **Dropping a copy that gains nothing.** The user decided Cove warns and keeps it.
- **Checking debug builds and single files.** Without optimization every copy gains nothing, so each would warn; a single file has no release profile.[^which-builds]
- **Showing the warning in the editor.** `cove check` writes no C and links nothing, so it has no copies to read.
- **Checking header copies of exported `inline` functions.** They hold the same body as the module's own copies, which are checked.

---

## Addendum: Measurements

clang 20.1.2, Ryzen 9 7900, 2026-12-20, scratch C in `cpu-attribute`'s lowering with `[[gnu::used]]` on every copy, two translation units (`geo.c` with the five functions, `main.c` calling them), `-O2`, with and without `-flto=auto`, read with `llvm-objdump -d --no-show-raw-insn --no-leading-addr --disassemble-symbols=…` and compared by this plan's rule:

| Function | Without LTO | With LTO | At `-O0` |
|---|---|---|---|
| `scale` | gain: `broadcastss/ymm`, `mulps/ymm`, `movups/ymm`, `zeroupper`, `broadcastss`, `ja`, `testb` | gain, the same keys, `jae` for `ja` | no gain |
| `half` | no gain | no gain | no gain |
| `fnv` | no gain | no gain | no gain |
| `sum` | no gain | no gain | no gain |
| `shift` (`bmi2`) | gain: `shlxq` | gain: `shlxq` | no gain |

Without `[[gnu::used]]` and with LTO, the program held only the two `avx2` copies of `scale` and `fnv`: their choosers and flags' copies were inlined into `main`, leaving nothing to compare against. With it, all four copies were there, and the program's code grew from 7,735 to 8,249 bytes (`size`). `llvm-objdump` over a 3.5 MB program took 0.1 s.

## Addendum: Size estimate

| Place | Code lines |
|---|---|
| `program.h`: `CpuCopy`, two fields | 9 |
| `instances.h`: two fields | 2 |
| `emit_c.cpp`: `emit_program` (2), `cpu_copy_head` (1), recording in `emit_cpu_function` (8) | 11 |
| `cc.h`: forward declaration, declaration | 3 |
| `cc.cpp`: includes (3), `instruction_keys` (28), `check_cpu_gains` (32) | 63 |
| `main.cpp`: `X86_64`, two assignments, two calls | 5 |
| **Total** | **93** |

Doc comments on `CpuCopy`, its fields, the four new fields and the two functions, comments in the code and blank lines add about 70, about 165 in all.

---

## Notes

[^read-the-program]: The sketch compiled each marked module a second time with `-fno-lto -S` and read the assembly. That compile is not what a release build runs: with `lto = true`, the default, the objects hold LLVM bitcode and the copies get their machine code at the link, after the link has inlined functions across modules. A marked loop calling another module's non-inline function per element calls it in the `-fno-lto` compile, which then shows no gain, while the link can inline the function into the AVX2 copy and vectorize it there. The warning would then claim no gain where the program has one, which the accuracy rule forbids; the only exact use of that compile would be to stay silent in LTO builds, so by default. Reading the linked program is exact in every build, needs no second compile, no prelude macro and no `-S` files, and costs the kept copies' bytes instead.

[^keep-copies]: Measured (Addendum: Measurements): with LTO, the choosers and the flags' copies of `scale` and `fnv` were inlined into `main` and no longer existed as functions, so the flags' copy could not be found. A set's copy cannot be inlined into the chooser (its target features exceed the chooser's), but it can be inlined into the same set's copy of a marked caller. `[[gnu::used]]` on every copy keeps each one as a function, so a copy that the program lacks is exactly one that was not compiled. It costs bytes only: in the measurement, 514 bytes of code for two functions. The keep is tied to the check, so a debug build, a single file and a build for another target pay nothing.

[^which-builds]: Without optimization each copy differs from the flags' copy only in encoding: at `-O0`, all five measured functions, `scale` and `shift` included, read as no gain. A debug build would warn at every marked function, though the same marking gains in a release build. The release profile is what Cove knows to be the optimized build; a debug profile given `-O2` is not checked, and the documents say which builds are. A single file has no profiles and builds without `-O`. `cove check` writes no C and links nothing.

[^rule-exact]: Every key of the flags' copy belongs to code clang compiled for the flags alone, so each runs without the set. If every key of the set's copy is among them, each instruction of the set's copy is one the flags' copy runs, on registers no wider, apart from its VEX or EVEX encoding, which the user decided counts as no gain. So the warning never claims no gain where the copy uses an instruction or register width the flags lack. The other direction is not exact and needs not be: clang can pick a baseline instruction for the set's copy that the flags' copy happens not to use (`ja` against `jae`), and then Cove says nothing, which claims nothing. Prefixes stay in the key, so `lock cmpxchg16b` is not taken for a `lock xadd` of the flags' copy. LLVM's x86 disassembler and assembler accept every instruction whatever the target, so neither can say which set an instruction needs; the flags' copy is the witness clang gives. Inline assembly in the body is the same in both copies. `rep bsf`, which clang emits without BMI where a zero input cannot occur, decodes as `tzcnt`, the same bytes as the BMI copy's, so the two count as one instruction.

[^cannot-tell]: The user's rule is that diagnostics are exact or say plainly that they cannot tell. A missing flags' copy means the program's symbols cannot be read (stripped with `-s`, or removed by the linker), and a missing or failing `llvm-objdump` means nothing can be read; saying nothing there would leave a developer who relies on the warning believing every copy gains. One warning per build, not one per function, since the cause is the program's or the machine's, not a function's. A set's copy that is missing while the flags' copy is present was not compiled (its condition failed), since `[[gnu::used]]` keeps every compiled copy, so silence there is exact.

[^every-build]: Cove's own warnings come from the front end, which runs on every build, so a warning about Cove code appears on every build; the C compiler's appear only when an object is compiled. Running the check on every release build matches Cove's, costs one `llvm-objdump` run (0.1 s over a 3.5 MB program), and keeps a build under `-Werror` failing on a build that reuses the program, so CI's `cove build --release -Werror` (docs/build/container-images.md) cannot pass by accident. Checking only after a link would need `compile_incrementally` to report whether it linked.

[^objdump]: The C compiler rule (`.agents/ssot/c-compiler.md`) fixes every tool to libclang's own LLVM installation, its path fixed when cove is built; `llvm-objdump` beside `CcCommand::cc[0]` follows it without a second build-time path. Ubuntu's `clang-20` depends on binutils, so GNU `objdump` would be present without `llvm-20`, but it would be found on `PATH`, its version would not follow clang's, and its output differs. `llvm-20` adds about 90 MB installed to the image; the build stage already has it through `llvm-20-dev`.

---

## Implementation Notes

- **Size over the budget.** `src/` gains 110 code lines and 173 in all by the formulas of `## Verification`, against the hard limits of 100 and 180. `cc.cpp` holds 83 of them where the plan estimated 63: the operand kinds of audit round 1 and the folded names of round 2 (below), and the error branches as the conventions lay them out. No case was added beyond the plan's and the audits'.
- **Names and heads as `cpu-attribute` built them.** `cpu_copy_head` and `cpu_copy_name` take `header_copy` (the audit of `cpu-attribute` moved `inline__` into `cpu_copy_name`), so the copies' attributes are printed where `!header_copy`, and the record names the module's own copies with `cpu_copy_name(function, set, false)`. Otherwise the plan's steps applied as written.
- **Registers numbered 16 to 31.** The plan's key took `/evex` for `%xmm16` to `%xmm31` only. `%ymm16` to `%ymm31` are EVEX-only too (AVX-512VL): with flags that enable AVX2 and a set `avx512vl`, a copy using `%ymm17` would have read as a 256-bit instruction the flags' copy may hold, and the warning would claim no gain where the copy uses registers the flags lack. `instruction_keys` takes `evex` for any `%xmm`, `%ymm` or `%zmm` register numbered 16 or more; spec 7.18 and the decisions file say "a register numbered 16 to 31".
- **Decisions file.** `.agents/ssot/cpu-copies.md` already held this plan's three user decisions, written by `cpu-attribute`; the gain-warning one gained the plan's parenthesis on VEX re-encoding rather than being listed twice.
- **`Instances::cpu_copies` is a pointer.** The plan gave `Instances` a `bool keep_cpu_copies` and a `std::vector<CpuCopy>`, moved into the program as `debug_names` is. `instances.h` only forward-declares `CpuCopy` (it does not include `program.h`), and `Instances`'s inline constructor instantiates a member vector's destructor, which needs the complete type. So `Instances::cpu_copies` is a `std::vector<CpuCopy> *`, pointing at `Program::cpu_copies` where `Program::keep_cpu_copies` is set and null otherwise: one field for both, and no move, as `Instances::mocks` already refers to the program's `Mocks`.
- **The cannot-tell warning's prefix.** A warning without a place prints as `cove: warning: …`, so the test matches that, where the plan's text shows `warning: …`.
- **By hand.** `cove emit --release --cflag --target=aarch64-linux-gnu` of the test's project writes no `[[gnu::used]]`. An `llvm-objdump` that cannot start was checked by bind-mounting a file without execute permission over it in a user namespace (`unshare -rm`), which gives `cannot tell … '/usr/lib/llvm-20/bin/llvm-objdump' could not be started: Permission denied (spec 7.18)` once; renaming it, as the plan says, needs root. A program that `llvm-objdump` cannot read (overwritten with text) gives `… failed (exit status 1)` after `llvm-objdump`'s own error.
- **Audit round 1, the key.** The plan's key, a mnemonic and a register width, could claim no gain where the set's copy uses an instruction form the flags lack under the same mnemonic: SSE4.1's `pextrw` to memory against SSE2's to a register, AVX-512VL's `vpbroadcastq` from a general register against AVX2's from `%xmm`. The plan's footnote on the rule's exactness did not hold. Invariant restored: two instructions share a key only when they share the mnemonic (VEX `v` apart) and the set of operand kinds, an immediate, memory or an address, a decoration, a general register or a named register class, with `evex` where an operand only EVEX encodes; every key of the flags' copy is one that runs without the set, so a set's copy whose keys all occur there uses no form the flags lack. The kinds are a set, so VEX's added operand of the same kind still counts as no gain, as the user decided. `instruction_keys` is the only reader of the operands, and `check_cpu_gains` only compares keys, so nothing else changed; the `/ymm` key is now the `%ymm` kind. The test gained the `pextrw` case, which the old key warned on (checked by disassembling both copies).
- **Audit round 1, `--gc-sections`.** `[[gnu::used]]` keeps a copy from the C compiler but not from the linker's `--gc-sections`, so a size-tuned release build lost the flags' copies and got the cannot-tell warning, and a set's copy the linker dropped went unchecked in silence. Invariant restored: every copy of a release build for x86-64 is in the linked program, so a missing set's copy is one that was not compiled. The copies now carry `[[gnu::used]] [[gnu::retain]]`; only `cpu_copy_head` prints them and only the check depends on them. The test gained a build with `-ffunction-sections` and `--gc-sections`.
- **Audit round 1, the rest.** `link_objects`'s doc comment, which `instruction_keys` had been inserted under, is back above it. The test checks `cove test --release` too, whose path through `test_project` no case had run.
- **Audit round 2, folded copies.** Where the linker folds two copies into one (`--icf`), llvm-objdump prints both names on consecutive lines and the instructions under the last, so the first name got no keys and the check stayed silent on byte-identical copies. Invariant restored: every name of an address gets the keys of the code at it. `instruction_keys` keeps the names since the last empty line, which llvm-objdump prints before each function, and inserts each key into each of their sets. `check_cpu_gains` reads the sets as before, and the known gap on identical-code folding is gone from the decisions file. The test gained a gold `--icf=all` build, run where `ld.gold` exists. Spec 7.18's list of operand kinds now names the decoration, as the code and the decisions file do. Case 8 (`--gc-sections`) now runs with LTO, the release default; case 3 covers a build without LTO, but no case now runs `--gc-sections` without it.
- **Audit round 3.** Spec 7.18 and the decisions file say which decorations are a kind of their own: one that stands as an operand, as `{%k1}`; a broadcast `{1toN}`, which llvm-objdump prints on the memory operand, makes it EVEX but no kind of its own, as the code does.
