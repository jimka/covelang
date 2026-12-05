# Impl Calls in Type Definitions, Reached Constants' Copies, SIMD Path Tests and Interpreted `cove run` — Implementation Plan

## Overview

Four fixes, three found at the end of the tier 1 follow-up run and one from the cross-architecture plan. The user decided all four on 2026-12-05.

1. **An impl call in a type definition is reported by Cove.** `struct X { char c[sizeof((V){ 1 } + (V){ 2 })]; }`, with `impl ops::Add for V`, reaches clang today as `use of undeclared identifier 'main__V__std__ops__Add__add'`, because the types header defines `X` before any function is declared. The same happens to a bound's method called in a generic struct's definition. `TypeOrder` in [src/backend/emit_c.cpp:391](src/backend/emit_c.cpp#L391) gets one more report beside `report_use`, and the known gap at [.agents/ssot/generated-c.md:21](.agents/ssot/generated-c.md#L21) goes.
2. **A module header keeps its generic copies' includes and prototypes.** When a header defines copies only for a reached constant (an in-place constant that a test file names), [emit_module_header](src/backend/emit_c.cpp#L1023) drops the `#include` lines and prototypes those copies need, so a copy that calls another copy or another module's function fails in clang. The condition at [src/backend/emit_c.cpp:1034](src/backend/emit_c.cpp#L1034) asks whether the header prints any copy.
3. **std's tests prove that the wider builds run their target-file and `#ifdef` code.** The map groups get a test of a behaviour only the SSE2 and Neon groups have. The two CRC-32 target files put both versions of `update` into one `#ifdef … #else … #endif` each, and the test names something that only the wider branch defines. `scan_test` names a helper that only the AVX2 branch defines. Every test exists in every build and on every architecture, as plan `cross-arch-std-tests` requires.
4. **`cove run` on a file starts a program the kernel hands to an interpreter.** Such a program can be a cross-built binary that QEMU's user mode runs through `binfmt_misc`, or a `#!` script. [exec_program](src/backend/cc.cpp#L533) starts the program with `fexecve` on a descriptor closed at the exec. The kernel refuses such a descriptor to an interpreter with `ENOENT`, so today the user sees `cannot run '…': No such file or directory` for a file that exists. The fix retries with the descriptor left open. An `ENOENT` that remains after that gets an exact message.

**Budget (hard):** in `src/`, 22 lines of code (non-blank lines that are not only a comment, brace-only lines included) and 45 lines in all. In `lib/std`, 4 lines of code and 22 in all. Tests and documents are outside the budget. The estimate: item 1 is 15 code lines (the call site 3, `report_bound_call` 9, `report_object` 4 less the 2 it saves in `report_use`, one `#include`). Item 2 is 1 code line, and item 4 is 4. In `lib/std`, the AArch64 file gains 3 code lines and the x86-64 file none. Doc comments bring `src/` to about 36 lines in all and `lib/std` to about 18.

---

## Architecture Decisions

### 1. `TypeOrder` reports an operator or bound call by the printer's own rule

In `collect_expr_deps`, beside the existing `Expr::method` branch, an expression with `Expr::bound_trait` set goes to a new `report_bound_call`. That function asks `Instances::bound_callee` for the callee, with the same arguments as `binary_text` and `call_text` in [src/backend/c_printer.cpp:402-475](src/backend/c_printer.cpp#L402). When the answer is not empty, the expression calls an impl function, and it reports `'<Trait>::<method>' is a function, which a type definition cannot name: …`. That is the message `report_use` gives for a function. The precedent is `report_use` itself ([src/backend/emit_c.cpp:425](src/backend/emit_c.cpp#L425)), which reports a method called through `.`, `->` or its trait at the same place, for the same reason.[^why-backend]

`TypeOrder` visits each instance of a generic struct with its type arguments bound (`visit_instance`, [src/backend/emit_c.cpp:225](src/backend/emit_c.cpp#L225)), so `bound_callee` answers for the instance:

| Type definition | Instance | Printed C | Reported |
| --- | --- | --- | --- |
| `struct Summed { char c[sizeof((V){ 1 } + (V){ 2 })]; }` | none | a call of `main__V__std__ops__Add__add` | yes, at `+`: `'Add::add' is a function, …` |
| `struct Sum<T: ops::Add> { char c[sizeof((T){} + (T){})]; }` | `Sum<V>` | a call of V's `add` | yes, at the generic's `+` |
| the same | `Sum<int>` | `(int){} + (int){}` | no |
| `struct Show<T: Shown> { char c[sizeof(((T){}).show())]; }` | `Show<V>` | a call of V's `show` | yes, at `show`: `'Shown::show' is a function, …` |

The spelling `Trait::method` is the one `note_constant_call` already records for a constant that holds such a call ([src/sema/check_impl.cpp:655](src/sema/check_impl.cpp#L655)), so `'K' cannot be used in a type definition: it depends on 'Add::add', …` and the new error name the function alike. A constant that holds the operator is already placed in its `.c` by `place_constants`, so it never reaches `TypeOrder` and is not reported twice.

Every instance that `TypeOrder` visits is checked, including one that only a function body spells, whose definition the `.c` would print after the impl function's declaration. This follows spec 7.4's rule that a type definition names no function. A method call in a generic struct's definition is already reported that way today.[^instances-everywhere]

### 2. A module header prints its copies' includes and prototypes whenever it prints a copy

`emit_module_header` prints `generic.includes + generic.prototypes + generic.adapters` when it prints any copy: an exported function's inline copy (`copies`) or a generic copy (`generic.definitions`). Today it asks only about the first kind. A generic copy that a reached constant's definition calls is the second kind, and it then lost both the include of `other.cove.h` and the prototype of the copy it calls. The precedent is `emit_module_source` ([src/backend/emit_c.cpp:1190-1198](src/backend/emit_c.cpp#L1190)), which always prints `copies.includes` and `copies.prototypes` before its copies. Spec 7.5 already says that "a header that holds copies includes the headers of its module's imports after its prototypes", so the spec needs no change.

### 3. Each wider path has a test that fails when the path does not run

The test chosen for each path is the simplest exact one. Each is a check in a test body, chosen by `#if`, as `scan_test` already does ([tests/std/source/text/utf8/scan_test.cove:66-71](tests/std/source/text/utf8/scan_test.cove#L66)). No test is compiled out or skipped in any build.[^cross-runs] Mocks are not used, as they would skip in the release runs.[^no-mocks]

| Path | Proof | Fails when |
| --- | --- | --- |
| `std::map::group`'s target files (SSE2 on x86-64, Neon on AArch64) | on control bytes `5, 4, EMPTY…`, `group::match(…, 5)` marks slot 0 alone; the portable SWAR group also marks slot 1, as 4 is 5 ^ 1 | the target file is not picked, as the portable group's two marks show |
| `crc32.x86_64.cove`'s `#ifdef __PCLMUL__` | the test calls `crc32::fold_blocks`, defined only in that branch, against the portable tables | the macro is misspelt or the target file is not picked: the test does not compile |
| `crc32.aarch64.cove`'s `#ifdef __ARM_FEATURE_CRC32` | the test names `crc32::WORD`, defined only in that branch | the same |
| `scan.x86_64.cove`'s AVX2 branch | the test takes `sizeof(scan::table(…))`, 32; `table` exists only in the AVX2 branch | the AVX2 macro is misspelt or the target file is not picked |

On RISC-V and any other target without target files, the `#else` of each test expects the portable answer, or has nothing more to check.

The CRC-32 proof is exact only if the branch that defines the named helper also defines the `update` that uses it. So each CRC target file gets one `#ifdef` that defines the wider `update` with its helpers, and an `#else` that defines the `update` calling the portable tables. Today the x86-64 file has two `#ifdef __PCLMUL__` lines, and a misspelling of only the one inside `update` would leave `fold_blocks` unused but still defined.[^one-region] The precedent is `scan.x86_64.cove`, whose `check` is defined in both the `#if defined(__AVX2__)` and the `#elif defined(__SSSE3__)` branch, each with its own doc comment ([lib/std/text/utf8/scan.x86_64.cove:17-68](lib/std/text/utf8/scan.x86_64.cove#L17)). AArch64's new name is a file-own enumerator, `WORD`, the bytes one `__crc32d` reads, which replaces the literal `8` of the loop. That follows `group.aarch64.cove`'s `HIGH_BITS` ("this file's own, not part of the leaf's API").

The scan proof needs no change to the library. `scan.x86_64.cove` puts its helpers in a file-scope `#if defined(__AVX2__)` / `#elif defined(__SSSE3__)`. If only the inner `#if` of `blocks` were misspelt, it would call `load`, which the AVX2 build does not define, and the build fails. If both were misspelt, `table` would be missing, and the test fails.

### 4. `exec_program` retries `fexecve` with the descriptor left open

`fexecve` stays, so that `cove run` still removes a temporary build directory before the program starts and still replaces itself with the program, in the cached and the temporary case alike. Those are the properties [plans/implemented/shebang-scripts.md](plans/implemented/shebang-scripts.md) chose it for (its `[^fexecve]` and `[^exec]` notes; `.agents/ssot/scripts.md`'s plan choice "cove replaces itself with the program by `fexecve`"). The first `fexecve` keeps `O_CLOEXEC`, so a native program inherits no descriptor. When it fails with `ENOENT`, `exec_program` clears `FD_CLOEXEC` and calls `fexecve` again. The kernel refuses a close-on-exec descriptor to an interpreter exactly because the interpreter could not open `/dev/fd/<fd>` once the exec closed it; with the flag cleared, the interpreter reads the program through it.[^kernel-rule] When the second call still fails with `ENOENT`, the program itself is open, so the missing file is the one it needs to start: its dynamic loader, its `#!` line's interpreter, or the interpreter of a `binfmt_misc` entry. The error says so: `cannot run '<exe>': its dynamic loader or interpreter does not exist`.

| Program | First `fexecve` | Second | User sees |
| --- | --- | --- | --- |
| native executable | runs | — | the program, no inherited descriptor |
| AArch64 executable, QEMU registered with `binfmt_misc` | `ENOENT` | runs | the program, under QEMU, with the descriptor open |
| a `#!/bin/sh` script | `ENOENT` | runs | the script's output |
| native, linked with `--dynamic-linker=/nonexistent/ld.so` | `ENOENT` | `ENOENT` | `cannot run '<exe>': its dynamic loader or interpreter does not exist` |
| a `#!/nonexistent/sh` script | `ENOENT` | `ENOENT` | the same |

The descriptor that an interpreted program inherits is the cost of this fix. It is documented in `docs/build.md` and `scripts.md`.[^leak]

---

## Implementation

### Item 1: `TypeOrder` ([src/backend/emit_c.cpp](src/backend/emit_c.cpp))

After the `Expr::method` branch of `collect_expr_deps` (lines 401-405):

```cpp
        if (expr->bound_trait != nullptr) {
            report_bound_call(*expr);
        }
```

`report_use`'s function-or-variable message moves into a static helper, which `report_use` calls with `function ? "function" : "variable"`:

```cpp
    /** Report `spelling`, a function or variable as `kind` says, which a type definition cannot name (spec 7.4). */
    static void report_object(const Loc &loc, const std::string &spelling, const std::string &kind) {
        error(loc, "'" + spelling + "' is a " + kind + ", which a type definition cannot name: the types header " +
                       "defines types before any function or variable is declared (spec 7.4)");
    }

    /**
     * Report an operator of std::ops or a bound's method that calls an impl function, as Instances::bound_callee finds
     * the callee for the printer: on structs, and in an instance by the type argument bound (spec 7.4, 8.7, 8.8).
     */
    void report_bound_call(const Expr &expr) {
        static const std::vector<const SemType *> NO_ARGS;
        bool op = expr.kind == ExprKind::Binary;  // else a call of a bound's method, `x.m()`
        std::string method = op ? std::string(find_operator(expr.op)->method) : expr.lhs->member.name;

        if (!_instances.bound_callee(expr.receiver_type, *expr.bound_trait, method,
                                     op ? NO_ARGS : expr.lhs->name.type_arg_types).empty()) {
            report_object(op ? expr.loc : expr.lhs->member.loc, expr.bound_trait->name + "::" + method, "function");
        }
    }
```

`find_operator` is declared in `sema/impls.h`. Add `#include "sema/impls.h"` to the includes at [src/backend/emit_c.cpp:17-20](src/backend/emit_c.cpp#L17), unless `backend/instances.h` already brings it (`grep -n impls.h src/backend/instances.h`). `bound_callee` registers a copy only for a generic impl function, and only when it returns a name, which is then an error, so the registration has no effect on the build.

### Item 2: `emit_module_header` ([src/backend/emit_c.cpp:1034](src/backend/emit_c.cpp#L1034))

```cpp
    bool copied = !copies.text().empty() || !generic.definitions.empty();
    body += copied ? "\n" + generic.includes + generic.prototypes + generic.adapters : "";
```

The doc comment's "and the generic copies those call" becomes "and the generic copies those and its declarations call (a reached constant's, spec 7.9)".

### Item 4: `exec_program` ([src/backend/cc.cpp:533-553](src/backend/cc.cpp#L533))

The comment at line 534 becomes "Opened first, so the program still runs once its directory is removed. Not inherited by a program the kernel starts itself (below)." After line 551's `fexecve`:

```cpp
    // The kernel starts a program through an interpreter, as a `#!` line or binfmt_misc's QEMU asks, only from a path the
    // interpreter can open, which a descriptor the exec closes is not, and says ENOENT; then the descriptor stays open.
    if (errno == ENOENT && fcntl(fd, F_SETFD, 0) == 0) {
        fexecve(fd, args.data(), environ);
    }

    // The program is open, so a file still missing is one it needs to start.
    error_general("cannot run '" + exe + "': " +
                  (errno == ENOENT ? "its dynamic loader or interpreter does not exist" : std::strerror(errno)));
```

`<fcntl.h>` is already included for `open`.

### Item 3: the CRC-32 target files

`lib/std/hash/crc32.x86_64.cove`: delete the `#endif` at line 67 and the `#ifdef __PCLMUL__` and `#endif` inside `update` (lines 76 and 84). In `update`'s doc comment, "folded with carry-less multiplication from 64 bytes when the build's flags enable it" becomes "folded with carry-less multiplication from 64 bytes, as the build's flags enable it". After `update`'s closing brace:

```cove
#else
/**
 * The CRC-32 of `size` bytes at `data`, continued from `crc`: zlib's `crc32(crc, data, size)`. Start with 0; passing
 * the previous result chains, so `update(update(0, a, n), b, m)` is the CRC of `a` followed by `b`. `data` may be null
 * when `size` is 0. std::hash::crc32::portable's, as the build's flags do not enable carry-less multiplication.
 */
uint32_t update(uint32_t crc, const void *data, size_t size) { return portable::update(crc, data, size); }
#endif
```

`lib/std/hash/crc32.aarch64.cove`: replace everything from `update`'s doc comment (line 16) to the end with:

```cove
#ifdef __ARM_FEATURE_CRC32
enum : size_t {
    WORD = 8,    // the bytes one __crc32d reads; this branch's own, not part of the leaf's API
};

/**
 * The CRC-32 of `size` bytes at `data`, continued from `crc`: zlib's `crc32(crc, data, size)`. Start with 0; passing
 * the previous result chains, so `update(update(0, a, n), b, m)` is the CRC of `a` followed by `b`. `data` may be null
 * when `size` is 0. The same as std::hash::crc32::portable's, by the CRC32 instructions, as the build's flags enable
 * them.
 */
uint32_t update(uint32_t crc, const void *data, size_t size) {
    const unsigned char *p = data;
    crc = ~crc;

    for (; size >= WORD; p += WORD, size -= WORD) {
        uint64_t word;
        memcpy(&word, p, sizeof(word));    // little-endian, as the instruction reads it
        crc = __crc32d(crc, word);
    }

    for (; size > 0; p++, size--) {
        crc = __crc32b(crc, *p);
    }

    return ~crc;
}
#else
/**
 * The CRC-32 of `size` bytes at `data`, continued from `crc`: zlib's `crc32(crc, data, size)`. Start with 0; passing
 * the previous result chains, so `update(update(0, a, n), b, m)` is the CRC of `a` followed by `b`. `data` may be null
 * when `size` is 0. std::hash::crc32::portable's, as the build's flags do not enable the CRC32 instructions.
 */
uint32_t update(uint32_t crc, const void *data, size_t size) { return portable::update(crc, data, size); }
#endif
```

Both layouts were checked by hand in a copy of `lib/std` (`COVE_HOME`); see `## Verification`.

### The tests

**`tests/std/source/hash/crc32_test.cove`**, at the end of `update_agrees_with_the_portable_one`, after line 122:

```cove

#if defined(__PCLMUL__)
    // crc32.x86_64.cove defines fold_blocks only in the #ifdef __PCLMUL__ branch that defines the update that folds, so
    // this compiles only where update folds: a misspelt macro or a target file not picked fails the build.
    for (size_t n = 64; n < SHORT_MAX; n += 16) {
        if (crc32::fold_blocks(SEED, data, n) != portable::update(SEED, data, n)) {
            test::checkf(false, "fold_blocks of %zu bytes", n);

            return;
        }
    }
#elif defined(__ARM_FEATURE_CRC32)
    // crc32.aarch64.cove defines WORD only in the #ifdef branch whose update runs the CRC32 instructions.
    test::equal<size_t>(crc32::WORD, 8);
#endif
```

`fold_blocks` takes a multiple of 16 bytes from 64 up. The loop covers 64 to 992.

**`tests/std/source/map/group_test.cove`**, a new test at the end:

```cove

/**
 * The build's group is its target file's where it has one: on the control bytes 5 and 4, then EMPTY, the portable SWAR
 * group's borrow marks the 4 too, as 4 is 5 ^ 1, while the SSE2 and Neon groups compare each byte and mark the 5
 * alone. A target file the build did not pick gives the portable marks and fails here; a target without one, as
 * RISC-V, expects them.
 */
[[test]] void the_builds_group_marks_only_the_tag() {
    uint8_t ctrl[BYTES] = { 5, 4 };

    for (size_t i = 2; i < BYTES; i++) {
        ctrl[i] = group::EMPTY;
    }

    uint64_t ours = group::match(group::load(ctrl), 5);
    uint64_t theirs = portable::match(portable::load(ctrl), 5);
    test::equal<size_t>(portable::lowest(theirs & (theirs - 1)), 1);    // the portable group's second mark: slot 1
#if defined(__x86_64__) || defined(__aarch64__)
    test::check(ours != 0 && (ours & (ours - 1)) == 0);    // one mark
    test::equal<size_t>(group::lowest(ours), 0);
#else
    test::equal<uint64_t>(ours, theirs);
#endif
}
```

**`tests/std/source/text/utf8/scan_test.cove`**, in `each_valid_prefix_keeps_its_contract`, after the `#endif` at line 71:

```cove
#if defined(__AVX2__)
    // With AVX2 the blocks above are the AVX2 branch's: scan.x86_64.cove defines `table`, a 32-byte register of a
    // table, only there, and a build's blocks can call only its own branch's helpers.
    test::equal<size_t>(sizeof(scan::table(portable::FIRST_HIGH)), 32);
#endif
```

**`tests/diagnostics/types_header_calls/main.cove`** (new; 48 lines, checked to pass `cove emit` on main without a diagnostic):

```cove
// An operator of std::ops on structs and a bound's method call an impl's function, which a type definition cannot
// name; in an instance, only where its type argument makes the operator such a call (spec 7.4, 8.8).
import std::ops;

struct V {
    int x;
}

impl ops::Add for V {
    V add(const V *other) const {
        return (V){ self.x + other.x };
    }
}

struct Summed {
    char c[sizeof((V){ 1 } + (V){ 2 })];
}

struct Sum<T: ops::Add> {
    char c[sizeof((T){} + (T){})];
}

struct Kept<T: ops::Add> {
    char c[sizeof((T){} + (T){})];
}

struct Sums {
    Sum<V> v;
    Kept<int> i;
}

trait Shown {
    int show() const;
}

impl Shown for V {
    int show() const {
        return self.x;
    }
}

struct Show<T: Shown> {
    char c[sizeof(((T){}).show())];
}

struct Shows {
    Show<V> v;
}
```

and its `expected.txt`:

```text
main.cove:16:28: error: 'Add::add' is a function, which a type definition cannot name: the types header defines types before any function or variable is declared (spec 7.4)
main.cove:20:25: error: 'Add::add' is a function, which a type definition cannot name: the types header defines types before any function or variable is declared (spec 7.4)
main.cove:43:27: error: 'Shown::show' is a function, which a type definition cannot name: the types header defines types before any function or variable is declared (spec 7.4)
```

`Kept` differs from `Sum` only by its instance, `Kept<int>`. So no line for 24 shows that an instance whose argument keeps C's `+` is not reported. A line 24 cannot be hidden by deduplication, as only `Kept<int>` reaches it.

**`tests/project/test_mocks.sh`**: replace lines 857-862, the `copied` project, with:

```sh
# A reached constant defined in place is defined in its module's header, after the prototype of the copy it calls; the
# header then includes the modules its copies need and declares the copies they call.
mkdir -p copied/source
printf '[project]\nname = "copied"\n' >copied/cove.project
printf 'int f(void) { return 3; }\n' >copied/source/other.cove
printf 'import other;\n\nint one<T>(void) { return (int)sizeof(T); }\nint two<T>(void) { return one<T>() * other::f(); }\nint table[4];\nstatic constexpr int K = (int)(sizeof table + sizeof(two<long>()));\n' >copied/source/lib.cove
printf 'import lib;\nimport std::test;\n\n[[test]] void t() { test::equal<int>(lib::K, 20); }\n' >copied/source/lib_test.cove
(cd copied && "$COVE" test "${STRICT[@]}" >/dev/null)
```

On main this project fails with `use of undeclared identifier 'lib__one__long'` and `'other__f'`. With the fix it passes. Adding `#include "other.cove.h"` and `one<long>`'s guarded prototype by hand to the generated `lib.cove.h`, after `lib__K`, made `lib.c` and `lib_test.c` compile with `-Wall -Wextra -Werror -pedantic-errors -Wredundant-decls -Wmissing-prototypes`.

**`tests/project/test_scripts.sh`**, at the end:

```sh

# A program the kernel starts through an interpreter runs, from the cache and from a temporary directory: here a shell
# script that a linker of the test's writes in place of the executable, as QEMU's user mode starts one built for another
# architecture through binfmt_misc. A dynamic loader that does not exist is an error saying so.
cat >fake-ld <<'SH'
#!/bin/sh
# Writes a shell script where a linker would write the executable.
while [ $# -gt 0 ]; do
    [ "$1" = -o ] && out=$2
    shift
done
printf '#!/bin/sh\necho "interpreted $*"\n' >"$out"
chmod +x "$out"
SH
chmod +x fake-ld
printf 'int main(void) {\n    return 0;\n}\n' >interpreted.cove
linked=(--cflag -Qunused-arguments --cflag "--ld-path=$PWD/fake-ld")
prints 'interpreted a b' "$COVE" run "${linked[@]}" interpreted.cove a b
prints 'interpreted a b' env -u XDG_CACHE_HOME HOME=/dev/null TMPDIR="$PWD/tmp" "$COVE" run "${linked[@]}" \
    interpreted.cove a b
test -z "$(ls -A tmp)"
fails "': its dynamic loader or interpreter does not exist" \
    "$COVE" run --cflag -Qunused-arguments --cflag -Wl,--dynamic-linker=/nonexistent/ld.so interpreted.cove
```

The `tmp` directory is the one line 152 made, empty again after line 154. The `--cflag`s reach the link of `cove run` on a file ([src/main.cpp:874](src/main.cpp#L874)). On main, both runs of the fake-linked program and the missing loader give `cannot run '…/bin/interpreted': No such file or directory`. That reproduces the `binfmt_misc` failure without QEMU: a `#!` script and a QEMU-run binary meet the same kernel rule.

---

## Ordered Implementation Steps

1. **Item 2's test first.** In `tests/project/test_mocks.sh`, replace the `copied` project as `## Implementation` shows. Check: `bash -e` of the script through `tests/run.sh`'s harness, or the project alone in a scratch copy, fails with `use of undeclared identifier 'lib__one__long'`.
2. **Item 2's fix.** In `emit_module_header`, add `copied` and use it; update the doc comment. Check: the `copied` project passes; `grep -n 'copies.text().empty() ?' src/backend/emit_c.cpp` finds nothing.
3. **Item 1's test.** Create `tests/diagnostics/types_header_calls/main.cove` and `expected.txt` as shown. Check: on the unchanged compiler, `cove emit` prints no diagnostic, so the test fails.
4. **Item 1's fix.** In `TypeOrder`, add `report_object`, make `report_use` call it, add `report_bound_call` and its call in `collect_expr_deps`, and the include if needed. Check: the new diagnostics test and `tests/diagnostics/types_header_names` pass; the struct `X` of `## Overview` with `impl ops::Add for V` gives the error at `+` under `cove run`, not clang's.
5. **Item 4's test.** Append the block to `tests/project/test_scripts.sh`. Check: it fails on the unchanged compiler at the first `prints`.
6. **Item 4's fix.** In `exec_program`, add the retry and the message, and update the comment at line 534. Check: `test_scripts.sh` passes; the QEMU check of `## Verification` prints `hi`.
7. **Item 3's library change.** Restructure `crc32.x86_64.cove` and `crc32.aarch64.cove` as shown. Check: `grep -c '^#' lib/std/hash/crc32.x86_64.cove` gives 3 (`#ifdef`, `#else`, `#endif`), and the same for `crc32.aarch64.cove`.
8. **Item 3's tests.** Add the three test pieces to `crc32_test.cove`, `group_test.cove` and `scan_test.cove`. Check: `cove test` in a copy of `tests/std` passes in debug, `--release --cflag -UNDEBUG` and `--release --cflag -UNDEBUG --cflag -march=x86-64-v3 --cflag -mpclmul`, and runs one more test than before (the group test).
9. **Documents**, as `## Documentation Impact` lists.
10. **Full verification**, as `## Verification` lists.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/cc.cpp` |
| Modify | `lib/std/hash/crc32.x86_64.cove` |
| Modify | `lib/std/hash/crc32.aarch64.cove` |
| Modify | `tests/std/source/hash/crc32_test.cove` |
| Modify | `tests/std/source/map/group_test.cove` |
| Modify | `tests/std/source/text/utf8/scan_test.cove` |
| Create | `tests/diagnostics/types_header_calls/main.cove` |
| Create | `tests/diagnostics/types_header_calls/expected.txt` |
| Modify | `tests/project/test_mocks.sh` |
| Modify | `tests/project/test_scripts.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generated-c.md` |
| Modify | `.agents/ssot/simd-in-std.md` |
| Modify | `.agents/ssot/scripts.md` |

---

## Expected Behaviour

**Item 1** (diagnostics test, unit-testable):

- The four rows of Decision 1's table. The diagnostics test pins `Summed`, `Sum<V>`, `Kept<int>` (no line) and `Show<V>`.
- A constant over the operator, `constexpr size_t K = sizeof((V){ 1 } + (V){ 2 });`, is unchanged: defined in place, no error (`tests/run/file_scope_later_constants` keeps passing).
- `tests/diagnostics/types_header_names` is unchanged, as its function, variable and method lines come from `report_use` with the same message.

**Item 2** (`test_mocks.sh`, unit-testable): the `copied` project's test passes with the strict flags, and `lib.cove.h` holds, after `lib__K`'s definition, `#include "other.cove.h"`, then the guarded prototype of `lib__one__long`, then the definitions of `lib__two__long` and `lib__one__long`.

**Item 3** (std's tests, unit-testable in each build; the negative cases by hand):

| Build | `the_builds_group_marks_only_the_tag` | crc32 witness | scan witness |
| --- | --- | --- | --- |
| x86-64, default flags | one mark, slot 0 | none | none |
| x86-64, `-march=x86-64-v3 -mpclmul` | one mark | `fold_blocks` agrees for 64 to 992 bytes | `table` is 32 bytes |
| AArch64, default flags | one mark | none | none |
| AArch64, `-march=armv8-a+crc` | one mark | `WORD` is 8 | none |
| RISC-V 64 | the portable marks, slots 0 and 1 | none | none |
| x86-64 v3 with `group.x86_64.cove` removed from a copy of std | fails: `test::check(ours != 0 && …)` | — | — |
| x86-64 v3 with `__PCLMUL__` misspelt in a copy | — | build fails: `module 'std::hash::crc32' has no declaration named 'fold_blocks'` | — |
| AArch64 `+crc` with `__ARM_FEATURE_CRC32` misspelt | — | build fails: `… has no declaration named 'WORD'` | — |
| x86-64 v3 with `__AVX2__` misspelt in `scan.x86_64.cove` | — | — | build fails: `module 'std::text::utf8::scan' has no declaration named 'table'` |

Every case in the table was run on this host with a scratch project holding these tests, against main's `cove` and copies of `lib/std`. The AArch64 and RISC-V cases ran under QEMU.

**Item 4** (`test_scripts.sh`, unit-testable; QEMU by hand): Decision 4's table. A native program still inherits no descriptor: a cached run of a script printing `ls /proc/self/fd` lists 0, 1, 2 and the `ls`'s own, as before.

---

## Verification

- `make` (clang-tidy gate, ASan, UBSan), `make PROFILE=release`, and `make test` through the user's guard script and under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`, which run the diagnostics, project and std tests, the wider std runs included. Check memory first (`MemAvailable` in `/proc/meminfo`, and `pgrep -af "make|cove |clang|qemu"`).
- `make docs` (`mkdocs build --strict`).
- **QEMU, by hand**, with `QEMU_LD_PREFIX=/usr/aarch64-linux-gnu QEMU_CPU=max` (the memory note `arm-qemu-testing.md`), each under the lock:
    - A copy of `tests/std` with `--target=aarch64-linux-gnu` in `[build]`'s `cflags` and `ldflags` passes `cove test` in debug, `--release --cflag -UNDEBUG` and `--release --cflag -UNDEBUG --cflag -march=armv8-a+crc`, each with as many tests as the native debug run and none skipped. The same with `riscv64-linux-gnu` and `QEMU_LD_PREFIX=/usr/riscv64-linux-gnu`, in debug and `--release --cflag -UNDEBUG`.
    - `cove run --cflag --target=aarch64-linux-gnu hello.cove`, for a `hello.cove` that prints `hi` and returns 3, prints `hi` and exits 3; with `env -u XDG_CACHE_HOME HOME=/dev/null` too (the temporary directory). Without `QEMU_LD_PREFIX`, QEMU's own message about `/lib/ld-linux-aarch64.so.1` appears, not cove's.
- **The negative cases of Item 3** in copies of `lib/std` given as `COVE_HOME`, as the table says, then the copies removed.
- **Size formula**, against the budget, on the branch's commits, once for `src` and once for `lib/std`:

    ```sh
    for dir in src lib/std; do
        git diff --numstat main...feature/constant-placement-and-simd-checks -- $dir | awk -v d=$dir '{a+=$1; r+=$2} END {print d, "net", a-r}'
        added=$(git diff -U0 main...feature/constant-placement-and-simd-checks -- $dir | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)')
        removed=$(git diff -U0 main...feature/constant-placement-and-simd-checks -- $dir | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)')
        echo "$dir net code $((added - removed))"
    done
    ```

---

## Documentation Impact

- **`docs/spec.md` 7.4** ([:820](docs/spec.md#L820)): after "…`'table' is a variable, which a type definition cannot name: the types header defines types before any function or variable is declared`.", add: "An operator of `std::ops` on structs and a bound's method call an impl's function (8.7, 8.8), so a type definition holds neither: beside `impl ops::Add for V`, `struct Summed { char c[sizeof((V){ 1 } + (V){ 2 })]; }` is an error, `'Add::add' is a function, which a type definition cannot name: …`. An instance of a generic struct is a type definition too, so the operator on a type parameter is an error for an instance whose argument is such a struct, `Sum<V>`, and not for one whose argument keeps C's operator, `Sum<int>`."
- **`docs/build.md`, Scripts** ([:220](docs/build.md#L220)): after "…its standard input and its process ID are what the caller sees.", add: "A program that the kernel starts through an interpreter, as QEMU's user mode runs one built for another architecture, also keeps open the descriptor `cove` read it through, which the interpreter reads it from. When the program's dynamic loader or interpreter does not exist, `cove run` says so: `cannot run '<executable>': its dynamic loader or interpreter does not exist`."
- **`ARCHITECTURE.md`**, Backend paragraph (line 9): "and reports a function, a method called through a member or its trait, a variable or a constant defined in place that a type definition names (`report_use`)" gains ", and an operator of `std::ops` or a bound's method that calls an impl function, which `Instances::bound_callee` tells as it does for the printer, in an instance with its arguments bound (`report_bound_call`)". "for a `.c` file and for a header whose inline copies call generics" becomes "for a `.c` file and for a header that prints any copy, an inline copy's or a reached constant's". Driver paragraph (line 11): after "(`src/backend/cc.cpp`, `fexecve`)", add ", again with the descriptor left open when the kernel refuses a closed one to an interpreter, `ENOENT` after that naming the program's loader or interpreter".
- **`.agents/ssot/generated-c.md`**: delete the known-gap bullet at line 21 ("An operator of `std::ops` on structs (spec 8.8) under `sizeof` or `typeof` …"). In the constexpr plan-choices paragraph, after "A type definition that names a function, a variable or an in-place constant is an error", add "and so is one that calls an impl function through an operator of `std::ops` or a bound's method, in an instance only where its type argument makes it such a call (constant-placement-and-simd-checks plan, 2026-12-05; user decision to fix, 2026-12-05)".
- **`.agents/ssot/simd-in-std.md`**: a new Plan choices paragraph after the `std-simd-pass-text` one: "From plan `constant-placement-and-simd-checks` (2026-12-05; the user decided the tests that day): each wider path has a test that fails when the path does not run, in every build and on every architecture, its expectation chosen by `#if` in the test's body, as plan `cross-arch-std-tests`' runs count every test: the target groups mark only true matches where the portable SWAR group's borrow marks the byte above (`the_builds_group_marks_only_the_tag`); each CRC-32 target file defines both its `update`s in one `#ifdef … #else … #endif`, the wider branch holding a name the test reaches, `fold_blocks` on x86-64 and the file-own enumerator `WORD` on AArch64; `scan_test` takes the size of `scan::table`, the AVX2 branch's own; no mocks, which the release runs skip." In the known-gap bullet on doc comments, "and the `#ifdef __PCLMUL__` region of `crc32.x86_64.cove`" becomes "the `#ifdef __PCLMUL__` region of `crc32.x86_64.cove`, and the `#ifdef __ARM_FEATURE_CRC32` region of `crc32.aarch64.cove`".
- **`.agents/ssot/scripts.md`**: in Plan choices, "cove replaces itself with the program by `fexecve`" becomes "cove replaces itself with the program by `fexecve`, with the descriptor closed at the exec, and again with it left open when the kernel refuses that to an interpreter (a `#!` line, `binfmt_misc`'s QEMU), so such a program inherits it; an `ENOENT` after that names the program's dynamic loader or interpreter (constant-placement-and-simd-checks plan, 2026-12-05)".

---

## Potential Challenges

- **`report_bound_call`'s `NO_ARGS` and `type_arg_types` in one conditional**: both are `const std::vector<const SemType *>` lvalues, so the conditional yields a reference; if clang-tidy objects, use two calls of `bound_callee` under `if (op)`.
- **The diagnostics order**: the three errors come from `TypeOrder`'s visits in source order (`Summed`, then `Sums`'s instances, then `Shows`'s), so `expected.txt` lists them by line; compare with the actual output if the order differs and keep the test's file unchanged.
- **clang's warnings in `test_scripts.sh`**: `-Qunused-arguments` keeps the compile commands quiet about `--ld-path` and `-Wl,…`; `prints` reads stdout only, so a warning on stderr would not fail it either.
- **A `cove` built without the fix but run with fixed std tests** is irrelevant: the tests and the library change together in this branch.

---

## Critical Files

- [src/backend/emit_c.cpp:117-475](src/backend/emit_c.cpp#L117) — `TypeOrder`, `report_use` (the precedent of Decision 1), `visit_instance`'s substitution.
- [src/backend/c_printer.cpp:397-480](src/backend/c_printer.cpp#L397) — `call_text` and `binary_text`, whose `bound_callee` calls `report_bound_call` copies.
- [src/backend/instances.cpp:271-287](src/backend/instances.cpp#L271) — `bound_callee`.
- [src/backend/emit_c.cpp:1017-1037](src/backend/emit_c.cpp#L1017) and [:1162-1199](src/backend/emit_c.cpp#L1162) — `emit_module_header`, and `emit_module_source`, the precedent of Decision 2.
- [src/backend/cc.cpp:533-553](src/backend/cc.cpp#L533) — `exec_program`.
- [lib/std/text/utf8/scan.x86_64.cove](lib/std/text/utf8/scan.x86_64.cove) — branches defining one name each (Decision 3's precedent); [lib/std/map/group.aarch64.cove](lib/std/map/group.aarch64.cove) — the file-own `HIGH_BITS`.
- [plans/cross-arch-std-tests.md](plans/cross-arch-std-tests.md) — the runs these tests join, and its rule that every test exists in every build.
- [plans/implemented/shebang-scripts.md](plans/implemented/shebang-scripts.md) — why `fexecve`.

---

## Non-Goals

- **Running the generated C against clang to place an instance**: an instance that only a function body spells is reported, as spec 7.4's rule and today's method calls have it (Decision 1).
- **A test of `fold_blocks`' threshold in `update`**: the existing test compares `update` with the tables at every length below 1,000, so a wrong threshold gives a correct result, only a slower one; the tests prove which code is compiled into `update`, as asked.
- **Mocks in the wider runs**: they would skip in `--release` builds, which the cross runs and the wider runs use (Decision 3).
- **`cove run` in a project, `cove test`**: they start the program with `execvp` by path and work already.

---

## Notes

[^why-backend]: Only the backend knows which definitions go into the types header: `TypeOrder` visits exactly those, and the instances. The checker's `note_constant_call` already records every impl call while a constant is checked, but checking a type definition does not tell whether the definition lands in the types header (a struct type defined in a variable's declaration does not), and an instance's call depends on its type argument, which only the printing phase binds. Reporting where the printer decides the callee uses the one rule that decides what clang sees.

[^instances-everywhere]: `TypeOrder` visits every instance registered while the modules printed, and `InstanceDefinitions` prints each into every file that spells it. An instance that only a `.c` spells comes after the module header, which declares the impl function, so its C would compile. Deciding per file would make the error depend on where else the instance is spelled. `struct G<T> { char c[sizeof(((P){ 1 }).norm())]; }` with `G<int>` used only in `main` is already `'norm' is a function, …` on main.

[^cross-runs]: Plan `cross-arch-std-tests` adds runs of `tests/std` for AArch64 (debug, `--release --cflag -UNDEBUG`, and that with `-march=armv8-a+crc`) and RISC-V 64, each judged by the rule of `tests/run.sh`'s std loop: as many tests as the native debug run, and none skipped (outside plain `--release`). A test inside a file-scope `#if` would change the count, so each check is in a body that exists everywhere.

[^no-mocks]: A mock of `portable::update` would show which path `update` took, by the sizes it is called with: 16 and 8 for 1,000 bytes when folding, none with the CRC32 instructions. It was prototyped and worked in debug. But `test::mock` skips its test under `--release`, and the wider runs and the cross runs are `--release --cflag -UNDEBUG` builds, which must skip none. Moving those runs to debug with `--cflag -O2` was considered and rejected, as it would change the cross plan's runs too.

[^one-region]: With the helpers under one `#ifdef __PCLMUL__` and `update`'s use of them under another, a test that names `fold_blocks` proves the first is compiled, not the second. A misspelling of only the second leaves `fold_blocks` unused; in a test build a static name a test file reaches gets external linkage, so not even `-Wunused-function` reports it. One region per file makes "`fold_blocks` exists" mean "`update` folds".

[^kernel-rule]: Linux sets `BINPRM_FLAGS_PATH_INACCESSIBLE` when `execveat` runs a descriptor marked close-on-exec, and the `#!` and `binfmt_misc` handlers return `ENOENT` for it, as the interpreter gets the path `/dev/fd/<fd>`, which the exec closes. Checked on this host (QEMU's entry has the flags `PO`): `strace` of `cove run --cflag --target=aarch64-linux-gnu hello.cove` shows `execveat(4, "", …, AT_EMPTY_PATH) = -1 ENOENT`, and a C prototype that clears `FD_CLOEXEC` and calls `fexecve` again runs the AArch64 program and a `#!/bin/sh` script; for `#!/nonexistent/sh` both calls fail with `ENOENT`. Executing by path in the cached case was not chosen: the interpreter would open the path after the exec released the build lock, so a concurrent run's relink could swap or remove the file in between, and the temporary case would still need the descriptor.

[^leak]: Only a program that needs an interpreter inherits the descriptor, read-only, on its own executable (already unlinked in the temporary case). The interpreter needs it for as long as it reads the program, and cove is gone after the exec, so nothing can close it later.

---

## Implementation Notes

- **No deviation from the plan's code.** Every snippet went in as written; the size is 20 code lines and 36 in all in `src/`, 3 and 13 in `lib/std`. The comment above `exec_program`'s retry is wrapped to 120 columns, so it takes three lines.
- **Audit round 1: a test that a native program inherits no descriptor.** Expected Behaviour states it for Item 4, but the plan's test block left it out. Invariant: the first `fexecve` runs with `O_CLOEXEC` set, and only the retry after `ENOENT` clears it, so only a program the kernel starts through an interpreter holds a descriptor on its own executable. Readers: `exec_program` alone. `test_scripts.sh` runs `fds.cove`, whose shell lists the program's `/proc/<pid>/fd`, cached and from a temporary directory. It checks that no entry points at the program's `bin/fds`, rather than counting descriptors, as the harness or make's jobserver may pass on unrelated ones. Checked against an interpreted program, which does inherit one: its listing shows `bin/fds`.
- **Audit round 1, two advisories folded with it:** a comment in `crc32_test.cove` saying what the loop's 64 and 16 are, and why (the code conventions' rule on magic numbers); a missing comma in `.agents/ssot/simd-in-std.md`'s doc-comment gap, which the plan's replacement text had dropped.
- **Verification:** see `## Verification`. The std runs gave 192 tests natively in debug, `--release` (4 skipped), `--release --cflag -UNDEBUG`, `-march=x86-64-v2` and `-march=x86-64-v3 -mpclmul`. Under QEMU they gave the same 192 for AArch64 in debug, `--release --cflag -UNDEBUG` and `+crc`, and for RISC-V 64 in debug and `--release --cflag -UNDEBUG`, none skipped. The four negative cases failed as the table says, the AArch64 one also against main's library. `cove run --cflag --target=aarch64-linux-gnu` printed `hi` and exited 3, cached and from a temporary directory; without `QEMU_LD_PREFIX`, QEMU's own message about `/lib/ld-linux-aarch64.so.1` appeared.
- **Coordinator's extension (2026-12-05): three bugs found while implementing, fixed on this branch.** The extension allows up to 15 more code lines in `src/`, so the budget is 37 code lines. Those three used exactly 37.
    - **A reached constant naming another module.** A module header defined its in-place constants, the reached ones, among its declarations, before its imports' includes. A constant that named another module's variable or called its impl's function failed in clang. Moving the includes up would break import cycles, as Decision 2's precedent says. Now `emit_declarations` defers, for the header, each constant it defines in place, and each declaration whose type names one, into `later`. `emit_module_header` prints `later` after the includes, and it prints the includes when `later` is not empty. Invariant: a header's in-place constants, and every declaration whose type names one, come after its includes; its other declarations stay before them, as before. Readers: `emit_module_header` alone; the `.c` passes no `later` and prints as before. The follow-up audit found a base bug this did not cover, which the user decided to fix on this branch (next item). Every in-place header constant is deferred, not only those whose `declaration_uses` name another module, because impl calls through operators and methods are not in `declaration_uses`. The user's extension below supersedes this and the invariant above: once a constant's impl calls are in `declaration_uses`, the one rule defers a constant only when it names another module's function or variable or something deferred, and one that names neither stays before the includes. The residual limit, a cycle whose two headers' deferred parts name each other, is recorded as a gap in `.agents/ssot/generated-c.md`. Test: the `crossed` project of `test_mocks.sh`, with an import cycle, a variable, an impl call and an exported array whose length the constant gives. It failed first with `use of undeclared identifier 'other__table'`.
    - **The spurious `cannot write '…/cove-c-macros.cache'`.** `save_cache` made the generated C's directory only when the run parsed a C file. `save_answers` wrote into it regardless, so a file that imports nothing and whose program has an error, which asks libclang about an undeclared name, failed to write. Both now call `make_c_dir`, which keeps the existing rule: the caches only save time, so a directory that cannot be made turns both off silently. A write that still fails is reported as before. Test: the end of `test_scripts.sh`.
    - **The wrong cause from `start_process`.** An `ENOENT` from `execvp` for a program that exists (`find_on_path`, then `access`) now gives `MISSING_LOADER`, the wording `exec_program` uses. A program that does not exist keeps `No such file or directory`. Test: the `loaderless` project of `test_scripts.sh`, `cove run` and `cove test` with `--dynamic-linker=/nonexistent/ld.so`. `--watch` goes through the same `start_failure`.
- **User's extension (2026-12-05): header declarations that name another module.** The decision adds up to 12 more code lines in `src/`, so the budget is 49. The branch uses 41 code lines and 76 in all. The bug was found by the follow-up audit of the coordinator's extension. A header declaration whose own type named another module's function or variable, such as `int arr[sizeof other::table];` or `typeof(other::table) mine;`, was printed before the include that declares it, and clang reported it. The same happened to any impl function called in a declaration's type, even its own module's, which came before that function's prototype.
    - **The checker** now records each impl function that a declaration printed in its module's header calls in the declaration's `declaration_uses`, in `note_constant_call` while `_in_header` is set. This covers `.`, `->`, a trait name and an operator of `std::ops`, as it already did for a constant's `object_use`. The operator's impl comes from `find_type_trait_impl`, as `bound_callee` finds it. `DeclarationUse::sym` became `const Symbol *`, since nothing writes through it.
    - **Pass 1 of `emit_declarations`** defers a header declaration that names another module's function or variable, an impl's function among them, and one that names a deferred declaration. The blanket deferral of every in-place constant is removed, as the follow-up audit asked, since this rule now covers them. Own-module uses are declared first, as before, so an impl function of the module now gets its prototype before the declaration that calls it.
    - **Invariant:** what a header prints before its includes names only its own module's declarations, types and the copies whose prototypes come before it. Readers: `emit_module_header` alone. The `.c` passes no `later`, and the impl uses recorded only for header declarations change its order only by declaring an own impl function before the declaration, which at most moves a prototype earlier.
    - **Test:** the `crossed` project of `test_mocks.sh` gains `int arr[sizeof other::table];`, `typeof(other::table) mine;`, a declaration whose type calls another module's impl through `+`, and one calling its own module's. After the follow-up audit it also gains a method call on another module's struct and on its own, a call through the trait name `ops::Add::add`, and a function whose parameter type is `typeof(other::table[0])`. It failed first with `use of undeclared identifier 'other__table'`, `'other__V__std__ops__Add__add'` and `'lib__W__std__ops__Add__add'`.
    - The ssot gap line is removed. The import-cycle limit between two headers' deferred parts stays recorded, as the user decided.
- **Review fixes (2026-12-06).** One line per fix of the review notes, each folded into the commit it changes. `src/` now has 49 code lines, the budget exactly, and 90 lines in all; the 45 lines in all of the plan's budget were never restated by the two extensions, which raised only the code lines.
    - *An instance named in its error:* an operator or bound call that only an instance makes is reported at the generic's line as `'Add::add' is a function, which the instance 'struct Sum<struct V>' cannot name: …`, so two instances give two lines; `TypeOrder` keeps the instance being collected (`_instance`), and the diagnostics test gains `Sum<W>`.
    - *One spelling per call:* `report_bound_call` spells a bound's method call as written, `'show'`, as `report_use` and `note_impl_call` do, and an operator as its trait's function, `'Add::add'`.
    - *`crc32::WORD` private:* AArch64's file-own constant is `static constexpr size_t WORD = 8;`, which the test still reaches, as a test file reaches every static, and which `{ * }` no longer binds; `lib/std` now has 1 code line of the 4.
    - *`$run` quoted:* `test_scripts.sh` runs `fds.cove` by two explicit commands with `"$COVE"` and `"$PWD/tmp"` quoted, prints the listing when the check fails, and comes before the interpreted-program block rather than inside it.
    - *The unused import under `warn_unused_imports`:* not changed. A library module's imports are never judged, only a source-root module's, and the words of a line the build skips count by spelling (`.agents/ssot/unused-imports.md`), so `memcpy` in the dropped branch keeps the import; checked with a source-root module that imports `std::libc::string` and calls `memcpy` only under `#ifdef __ARM_FEATURE_CRC32`, which `cove check --warn-unused-imports` does not report, while it reports the import once the call is gone.
    - *`note_constant_call` renamed `note_impl_call`*, as it records impl calls for every header declaration, not only constants; `ARCHITECTURE.md` follows.
    - *The operator's impl looked up once:* `struct_operator_type` passes the impl it found to `record_operator`, which no longer calls `find_type_trait_impl`; the bounded path passes none.
    - *The use flag:* the checker records an impl call in a header declaration's initializer as `{function, true}`, by `Checker::_in_initializer`, set while `check_group` checks the initializer, rather than always `{function, false}`; the order printed is the same, as only a definition's initializer records one.
