# std's tests on AArch64 and RISC-V 64 under QEMU — Implementation Plan

## Overview

`make test` gets five more runs of std's behaviour tests (`tests/std`), built for other 64-bit little-endian architectures and run on this x86-64 machine through QEMU's user mode. QEMU's user mode is an emulator that runs one Linux program of another architecture. The kernel's `binfmt_misc` starts it whenever such a program is executed, so `cove test` runs the tests' executables as it runs native ones. The runs are AArch64 (`aarch64-linux-gnu`), which has std's target files (`.aarch64.cove`), in debug, `--release --cflag -UNDEBUG` and that with `-march=armv8-a+crc`; and RISC-V 64 (`riscv64-linux-gnu`), which runs the portable code, in debug and `--release --cflag -UNDEBUG`. Today AArch64's code runs only on the Arm CI job after a push, and RISC-V's never.

The runs are entries of the existing std loop in [tests/run.sh:194-211](tests/run.sh#L194), each in a copy of `tests/std` whose `cove.project` gets `--target=<triple>` in `[build]`'s `cflags` and `ldflags`, judged by the loop's rules. They are added by a block shaped like the wider-instruction-set block at [tests/run.sh:163-192](tests/run.sh#L163). For each target, that block first builds and runs an empty program; where that fails, it prints a `SKIP std-<triple>:` line quoting the first line of the reason and adds no runs. The architecture of the host is left out, as the native runs test it. The Docker test stage installs the cross linkers, C libraries and libgcc of both targets, and CI registers QEMU with `docker/setup-qemu-action`, so CI runs RISC-V's tests on every push. `docs/build.md`, `CLAUDE.md`, the README, the header comment of `tests/run.sh` and three `.agents/ssot/` files record it. No compiler or `lib/std` code changes.

**Budget (hard):** 40 added lines of code in `tests/run.sh`, `Dockerfile` and `.github/workflows/ci.yml` together (diff lines starting with `+` that are neither blank nor only a comment). The estimate is 37: 32 in `tests/run.sh` (the cross block 28, the loop 3, the `unset` line 1), 4 in the Dockerfile, 1 in `ci.yml`. With comments, about 52 added lines. Documents are outside the budget. The five runs measured about 40 s together on this machine, alone, against a `make test` of about 21 minutes, so about 3% more.[^time]

---

## Architecture Decisions

### 1. Part of `make test`, with a SKIP line where the pieces are missing

The cross runs are in `tests/run.sh`, so every `make test` runs them, and a machine without the packages prints one `SKIP` line per target, counted in the last line, as `tests/simdutf` does ([tests/run.sh:213-236](tests/run.sh#L213)) and as the wider runs do. There is no opt-in mode and no `make` target.[^in-make-test]

### 2. The builds per architecture

| Copy | Runs | Why these |
|---|---|---|
| `std-aarch64-linux-gnu` | debug; `--release --cflag -UNDEBUG`; `--release --cflag -UNDEBUG --cflag -march=armv8-a+crc` | unoptimized and optimized Neon code with asserts, then the CRC32 instructions' `#ifdef` branch |
| `std-riscv64-linux-gnu` | debug; `--release --cflag -UNDEBUG` | the portable code, unoptimized and optimized, with asserts |

Plain `--release` and the UBSan run are not repeated.[^builds] Every run is judged as the `-UNDEBUG` run is: as many tests as the native debug run, which stays first, and none skipped.

### 3. A copy per target, named `std-<triple>`, with the target in `cove.project`

Each target gets `$TMP/std-<triple>`, a copy of `tests/std` whose `cove.project` gets this table appended, as `std-ubsan`'s gets its sanitizer flags at [tests/run.sh:160](tests/run.sh#L160):

```toml
[build]
cflags = ["--target=aarch64-linux-gnu"]
ldflags = ["--target=aarch64-linux-gnu"]
```

The target must be in `ldflags` as well, since a project's `--cflag` reaches only the compile commands.[^link] The loop names the runs `std-aarch64-linux-gnu debug`, `std-aarch64-linux-gnu --release --cflag -UNDEBUG` and so on, by its existing rule `"$dir ${options:-debug}"`.

### 4. The loop runs a cross copy with QEMU's two variables

In the loop, a copy whose name matches `std-*-linux-gnu` runs `cove test` with `QEMU_LD_PREFIX=/usr/<triple>` and `QEMU_CPU=max` in its environment, through `env`; other copies get no extra variables. `QEMU_LD_PREFIX` tells QEMU where the target's dynamic loader and C library are (without it, every executable fails with `Could not open '/lib/ld-linux-aarch64.so.1'`). `QEMU_CPU=max` turns on every optional instruction QEMU emulates, the CRC32 ones included. The variables reach each test's process because the runner passes its environment on.

`tests/run.sh` also unsets every `QEMU_*` variable of the developer's environment at its start, beside `UBSAN_OPTIONS`, with `"${!QEMU_@}"`, so that a `QEMU_CPU` or `QEMU_STRACE` of theirs cannot change the results.

### 5. An empty program decides between running and skipping

For each target other than the host's, the block builds `int main(void) { return 0; }` with `"$COVE" build --cflag --target=<triple>` (a single file's `--cflag` reaches the link) and runs the executable with the two QEMU variables:

- The build fails: `SKIP std-<triple>: cove cannot build an empty program for it: <first line of cove's output>; docs/build.md (Instruction sets) names the packages`.
- The run fails: `SKIP std-<triple>: this machine cannot run its programs (exit status <n>): <first line of the output>; docs/build.md (Instruction sets) names the packages`.
- Both succeed: the copy is made and its runs are added to `std_runs`.

The empty program imports nothing and has no target file, so neither std nor a Cove feature can make it fail. A failure means the linker, C library, libgcc or emulator for that target is missing or broken, and the quoted line is the tool's own words for it. Any failure of the std runs after a successful check is a `FAIL`.[^probe]

| What is missing | Where it fails | First line quoted (examples measured on this host) |
|---|---|---|
| the cross linker (`binutils-<triple>`) | build | `/usr/bin/ld: unrecognised emulation mode: elf64loongarch` |
| the C library or libgcc (`libc6-dev-<arch>-cross`, `libgcc-13-dev-<arch>-cross`) | build | `/usr/bin/aarch64-linux-gnu-ld: cannot find Scrt1.o: No such file or directory` |
| a `binfmt_misc` entry for QEMU | run, exit status 126 | `tests/run.sh: line <n>: <tmp>/empty: cannot execute binary file: Exec format error` |
| a QEMU without the `max` CPU | run, exit status 1 | `aarch64-binfmt-P: unable to find CPU model 'max'` |

### 6. The host's own architecture is left out, without a line

The block skips the entry whose triple begins with `uname -m`, with no output: on an AArch64 machine the native runs above already test AArch64 in more builds (UBSan included), so nothing goes untested.

### 7. The Docker test stage and CI run the cross tests too

The Docker test stage installs `binutils-aarch64-linux-gnu`, `binutils-riscv64-linux-gnu`, `libc6-dev-arm64-cross`, `libc6-dev-riscv64-cross`, `libgcc-13-dev-arm64-cross` and `libgcc-13-dev-riscv64-cross`; the runtime image, which users pull, gets nothing. The CI test job adds `docker/setup-qemu-action@v4` before Buildx, on both runners, which registers QEMU with `binfmt_misc`'s fix-binary flag, so the emulator works inside the build's containers. The x86-64 job then runs both targets, the Arm job RISC-V's. A local `docker build --target test .` on a machine whose QEMU registration lacks that flag prints the two `SKIP` lines.[^ci] This follows the precedent of the image holding simdutf and the sanitizer runtime so that the test stage runs every check.

---

## Implementation

The block goes after the `wide` loop ([tests/run.sh:192](tests/run.sh#L192)) and before the std loop. Its shape:

```bash
# Then on the other 64-bit architectures std supports, AArch64 with its target files and RISC-V 64 with the portable
# code, each in a copy built with --target=<triple> in cove.project, as a project's --cflag does not reach the link, and
# run through QEMU's user mode, which binfmt_misc starts for each test's executable, with QEMU_LD_PREFIX naming where the
# target's C library is and QEMU_CPU=max for its optional instructions. Each entry is a triple, a bar, and the flags of
# its wider run, if any (the AArch64 entry of the wide list above). The host's own architecture is left out, as the runs
# above test it. An empty program is built and run first: it uses nothing of std or the target files, so where either
# fails, the cross linker, C library, libgcc or emulator is missing, and a SKIP line quotes the tool's first line.
printf 'int main(void) {\n    return 0;\n}\n' >"$TMP/empty.cove"
cross=("aarch64-linux-gnu|-march=armv8-a+crc" "riscv64-linux-gnu|")
hint="docs/build.md (Instruction sets) names the packages"

for entry in "${cross[@]}"; do
    triple=${entry%%|*}
    flags=${entry#*|}
    [ "${triple%%-*}" == "$(uname -m)" ] && continue

    if ! "$COVE" build --cflag "--target=$triple" "$TMP/empty.cove" -d "$TMP/empty-c" -o "$TMP/empty" \
        </dev/null >"$TMP/stderr" 2>&1; then
        report_skip "std-$triple" "cove cannot build an empty program for it: $(head -n 1 "$TMP/stderr"); $hint"
        continue
    fi

    status=0
    QEMU_LD_PREFIX="/usr/$triple" QEMU_CPU=max "$TMP/empty" </dev/null >"$TMP/stderr" 2>&1 || status=$?

    if [ $status -ne 0 ]; then
        report_skip "std-$triple" \
            "this machine cannot run its programs (exit status $status): $(head -n 1 "$TMP/stderr"); $hint"
    else
        cp -r tests/std "$TMP/std-$triple"
        printf '\n[build]\ncflags = ["--target=%s"]\nldflags = ["--target=%s"]\n' "$triple" "$triple" \
            >>"$TMP/std-$triple/cove.project"
        std_runs+=("std-$triple" "std-$triple --release --cflag -UNDEBUG")
        # $flags is unquoted on purpose: each of its flags gets its own --cflag.
        [ -n "$flags" ] && std_runs+=("std-$triple --release --cflag -UNDEBUG$(printf ' --cflag %s' $flags)")
    fi
done
```

In the std loop, before its `if`:

```bash
    qemu=()    # a cross copy's executables run under QEMU (above)
    [[ $dir == std-*-linux-gnu ]] && qemu=("QEMU_LD_PREFIX=/usr/${dir#std-}" QEMU_CPU=max)
```

and the `if` at [tests/run.sh:203](tests/run.sh#L203) runs `env "${qemu[@]}" "$COVE" test $options …` in place of `"$COVE" test $options …`. Bash 5.2 (Ubuntu 24.04) expands an empty array to nothing under `set -u`, and `env` with no assignment runs the command unchanged.

`hint` is a new name, as the `wide` loop above already uses `needs`. Lines stay within the file's 120 columns. The prototype of this block, with this loop, passed on this host (Addendum).

---

## Ordered Implementation Steps

1. **`tests/run.sh`, the environment.** Line 31 becomes `unset COVE_PATH COVE_HOME PKG_CONFIG UBSAN_OPTIONS "${!QEMU_@}"`, and the comment above it adds QEMU's variables ("The developer's own module search path, pkg-config program, UBSan and QEMU options must not change the results."). Check: `QEMU_CPU=nonsense bash -c 'set -u; unset "${!QEMU_@}"; echo "${QEMU_CPU-unset}"'` prints `unset`, and `env -u QEMU_CPU bash -c 'set -u; unset X "${!QEMU_@}"; echo ok'` prints `ok`.
2. **`tests/run.sh`, the cross block.** Insert the block of Implementation after line 192, with a blank line before and after. Check: `bash -n tests/run.sh`.
3. **`tests/run.sh`, the loop.** Add the two `qemu` lines before the `if` at line 203 (after the `release` lines and the blank line, before the `$options` comment), and put `env "${qemu[@]}"` before `"$COVE" test` in that `if`. Check: `grep -n 'env "${qemu\[@\]}"' tests/run.sh` prints one line.
4. **`tests/run.sh`, the header comment** at lines 12-16: after "…a SKIP line instead when the processor lacks them", add "; and for AArch64 (debug, release with asserts, and with its CRC32 instructions) and RISC-V 64 (debug, release with asserts), other than the host's architecture, in copies built with --target=<triple> and run under QEMU's user mode, a SKIP line instead, with the tool's first line, when an empty program cannot be built or run for the target". Keep the comment's indentation and 120 columns.
5. **Run the std section alone** (see Verification, the first two bullets) before going on.
6. **`Dockerfile`.** In the test stage, after `FROM runtime AS test` (line 52) and before the `python3` comment (line 54), add:

    ```dockerfile
    # The cross linkers, C libraries and libgcc of AArch64 and RISC-V 64, so that tests/run.sh runs std's tests for them,
    # the host's architecture apart, under QEMU's user mode. That needs QEMU registered with binfmt_misc's fix-binary
    # flag on the host, as CI's docker/setup-qemu-action does; elsewhere tests/run.sh prints a SKIP line per target.
    RUN apt-get update \
        && apt-get install -y --no-install-recommends binutils-aarch64-linux-gnu binutils-riscv64-linux-gnu \
            libc6-dev-arm64-cross libc6-dev-riscv64-cross libgcc-13-dev-arm64-cross libgcc-13-dev-riscv64-cross \
        && rm -rf /var/lib/apt/lists/*
    ```

    The header comment of the Dockerfile needs no change. Check: `grep -c 'cross' Dockerfile` counts the new lines.
7. **`.github/workflows/ci.yml`.** In the `test` job, between `actions/checkout@v7` (line 23) and `docker/setup-buildx-action@v4` (line 24), add `- uses: docker/setup-qemu-action@v4` with the comment `# Registers QEMU's user mode, so the test stage runs std's tests for the other architectures (Dockerfile).` above it. Update the file's first comment (lines 1-3): "…on x86-64 and on Arm, so each architecture's target files are tested natively, and under QEMU the other's and RISC-V 64's…" — the x86-64 job runs AArch64 and RISC-V 64 under QEMU, the Arm job RISC-V 64. The `publish` job is unchanged.
8. **Documents**, as `## Documentation Impact` lists: `docs/build.md` (two places), `README.md`, `CLAUDE.md` (two bullets), `.agents/ssot/tests.md`, `.agents/ssot/simd-in-std.md`, `.agents/ssot/target-files.md`. Check: `grep -rn 'by hand, not in .make test.' .agents/ssot/` prints nothing.
9. **Verification**, as below, last `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `tests/run.sh` |
| Modify | `Dockerfile` |
| Modify | `.github/workflows/ci.yml` |
| Modify | `docs/build.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/simd-in-std.md` |
| Modify | `.agents/ssot/target-files.md` |

---

## Expected Behaviour

All of these are checked through `tests/run.sh`'s std section; the ones marked *manual* need a machine or state this host does not have.

| Situation | Output of the std section |
|---|---|
| x86-64 host with the packages and QEMU (this host) | five more passes: `std-aarch64-linux-gnu debug`, `std-aarch64-linux-gnu --release --cflag -UNDEBUG`, `std-aarch64-linux-gnu --release --cflag -UNDEBUG --cflag -march=armv8-a+crc`, `std-riscv64-linux-gnu debug`, `std-riscv64-linux-gnu --release --cflag -UNDEBUG`; no new line printed |
| a target without its cross linker (simulated by an extra entry `loongarch64-linux-gnu\|`) | `SKIP std-loongarch64-linux-gnu: cove cannot build an empty program for it: /usr/bin/ld: unrecognised emulation mode: elf64loongarch; docs/build.md (Instruction sets) names the packages`, no run added |
| QEMU cannot start the program (simulated by `QEMU_CPU=nonsense` in the empty program's run) | `SKIP std-aarch64-linux-gnu: this machine cannot run its programs (exit status 1): aarch64-binfmt-P: unable to find CPU model 'nonsense'; …`, no AArch64 run added, the RISC-V runs still added |
| no `binfmt_misc` entry (*manual*: a container without the fix-binary registration, or a machine without `qemu-user-binfmt`) | `SKIP std-<triple>: this machine cannot run its programs (exit status 126 or 127): <bash's line>; …` |
| AArch64 host (*manual*: the Arm CI job) | no `std-aarch64-linux-gnu` line of any kind; the two RISC-V runs pass, or their `SKIP` line |
| a std test that fails only on AArch64 (simulated by a test with `#ifdef __aarch64__` around a failing check) | `FAIL std-aarch64-linux-gnu debug`, and the two other AArch64 runs, each followed by `cove test`'s output; the native and RISC-V runs pass |
| the developer has `QEMU_CPU=cortex-a53` exported | the same results as without it |

---

## Verification

- `bash -n tests/run.sh`.
- **The std section alone, before the full suite.** Before it, run `pgrep -af "make|cove |clang|run.sh|qemu"` and read `MemAvailable` in `/proc/meminfo`; wait while anything heavy runs, and run under the shared `flock` the user's notes name. Copy `tests/run.sh` to an untracked `tests/std-only.sh` in the worktree and delete from the copy every section but the setup (to the `STRICT_C` and `report_*` definitions), the std section (from `cp -r tests/std` to the end of the std loop) and the last two lines. `bash tests/std-only.sh build/release/cove` (after `make PROFILE=release` in the worktree) ends with `11 passed, 0 failed, 0 skipped` on this host: the six native runs (debug, `--release`, `-UNDEBUG`, `std-ubsan`, the two wider runs) and the five cross runs, one pass per run, not per test.
- **The skip and failure paths**, each in that copy, undone afterwards:
    - add `"loongarch64-linux-gnu|"` to `cross`: the `SKIP std-loongarch64-linux-gnu: cove cannot build …` line of Expected Behaviour.
    - change the empty program's `QEMU_CPU=max` to `QEMU_CPU=nonsense`: `SKIP std-aarch64-linux-gnu: this machine cannot run its programs (exit status 1): aarch64-binfmt-P: unable to find CPU model 'nonsense'; …` and the same for RISC-V with `riscv64-binfmt-P`.
    - add to the worktree's `tests/std/source/types_test.cove` a test `fails_on_aarch64` holding `#ifdef __aarch64__`, `test::check(false);`, `#endif`: the three `FAIL std-aarch64-linux-gnu …` lines, nothing else failing. Remove the test.
    - `QEMU_CPU=cortex-a53 bash tests/std-only.sh build/release/cove`: all pass.
    - Delete `tests/std-only.sh`; `git -C <worktree> status --short` shows no untracked file.
- `make test`, only through the memory-guarded wrapper of the user's notes, one heavy run at a time: every run passes, the five cross runs included, and the last line has five passes more than the same suite before this plan.
- Size: `git diff <start point> -- tests/run.sh Dockerfile .github/workflows/ci.yml | grep '^+[^+]' | grep -vE '^\+\s*($|#)' | wc -l` prints at most 40. The start point is the commit this plan's branch starts from.
- The Docker test stage, when Docker is available and memory allows, under the lock: `docker build --target test .` passes; its log shows the six packages installing and, on this host, whose `binfmt_misc` entries lack the fix-binary flag, two `SKIP std-…: this machine cannot run its programs` lines. Without Docker, check by reading. CI's QEMU registration is verified once the user pushes, as the Arm job was.
- `mkdocs build --strict` with the main tree's venv (`docs/build.md` changes), or through `make test` once `make docs` has run.

---

## Documentation Impact

- **`docs/build.md`, Instruction sets** ([docs/build.md:811-842](docs/build.md#L811)): a paragraph at the end, with the `toml` block of Decision 3 (a fragment, not compiled). It says: to test a project for another 64-bit architecture on this machine, put `--target=<triple>` in `[build]`'s `cflags` and `ldflags` (`ldflags` because the target must reach the link), then `QEMU_LD_PREFIX=/usr/<triple> QEMU_CPU=max cove test` builds the tests with that architecture's target files and runs each executable under QEMU's user mode, which `binfmt_misc` starts; what the two variables do; on Debian and Ubuntu it needs `qemu-user-binfmt` and the target's `binutils-<triple>`, `libc6-dev-<arch>-cross` and `libgcc-13-dev-<arch>-cross` (`arm64` for `aarch64-linux-gnu`, `riscv64` for `riscv64-linux-gnu`); `-fsanitize` needs clang's runtime for the target, which those packages do not hold; QEMU's timings say nothing about real hardware, so this checks correctness, not speed. Last, that the repository's `make test` runs std's tests this way for AArch64 (debug, release with asserts, with `-march=armv8-a+crc`) and RISC-V 64 (debug, release with asserts), the host's architecture apart, and prints `SKIP std-<triple>:` with the tool's first line where it cannot build or run an empty program for the target.
- **`docs/build.md`, Container images** ([docs/build.md:946](docs/build.md#L946)): after "…as CI does, without the website check", add that std's tests for AArch64 and RISC-V 64 run only where the host registers QEMU with `binfmt_misc`'s fix-binary flag, as `docker/setup-qemu-action` does in CI, and print a `SKIP` line each otherwise.
- **`README.md`** ([README.md:116](README.md#L116)): after the sentence on the sanitizer runtime, "It also runs std's tests for AArch64 and RISC-V 64 under QEMU's user mode where `qemu-user-binfmt` and each target's cross linker, C library and libgcc are installed, and prints a `SKIP` line otherwise ([Instruction sets](docs/build.md#instruction-sets))."
- **`CLAUDE.md`**, Building and testing: in the `make test` bullet (line 17), after the wider-run clause ("…or a `SKIP` line naming the flags `/proc/cpuinfo` lacks"), add "; and for AArch64 (`aarch64-linux-gnu`: debug, `--release --cflag -UNDEBUG` and that with `-march=armv8-a+crc`) and RISC-V 64 (`riscv64-linux-gnu`: debug and `--release --cflag -UNDEBUG`), the host's architecture apart, in copies whose `cove.project` adds `--target=<triple>` to `[build]`'s `cflags` and `ldflags`, run under QEMU's user mode with `QEMU_LD_PREFIX=/usr/<triple>` and `QEMU_CPU=max` and the developer's `QEMU_*` unset, judged like the `-UNDEBUG` run, or a `SKIP std-<triple>:` line quoting the first line of the reason where cove cannot build an empty program for the target or the machine cannot run it". In the `Dockerfile` bullet (line 21), add that the test stage installs both targets' cross linkers, C libraries and libgcc, and that CI registers QEMU with `docker/setup-qemu-action` before building it.
- **`.agents/ssot/tests.md`**: in the summary line under the title, after "…runs std's tests under UBSan too", add "and on AArch64 and RISC-V 64 under QEMU". A new Plan choices paragraph after the `std-ubsan-tests` one (line 31): "From plan `cross-arch-std-tests` (2026-12-05): std's tests run in `make test` for AArch64 (debug, release with asserts, and with `-march=armv8-a+crc`) and RISC-V 64 (debug, release with asserts) under QEMU's user mode, chosen over an opt-in run as the five runs measured about 40 s of a 21-minute suite; entries of the std loop in copies `std-<triple>` with `--target` in `[build]`'s `cflags` and `ldflags`, `QEMU_LD_PREFIX=/usr/<triple>` and `QEMU_CPU=max`, judged like the `-UNDEBUG` run; an empty program built and run first, its failure a `SKIP` line with the tool's first line, as it uses nothing of std; the host's architecture left out without a line; the developer's `QEMU_*` unset; the Docker test stage installs both targets' packages and CI registers QEMU with `docker/setup-qemu-action`; no plain `--release` or UBSan run there." A Known gaps bullet: "The cross runs of std's tests: no sanitizer, as clang's runtimes are not installed for those targets; QEMU's user mode emulates the processor and passes system calls to the host kernel, so a difference in the target's kernel interface is not seen; RISC-V runs `rv64gc` code only, no vector extension; a defect of cove that breaks every cross build shows as the `SKIP` line, with cove's message, not as a `FAIL`."
- **`.agents/ssot/simd-in-std.md`**, known gap line 19: replace "(`--target=aarch64-linux-gnu`, by hand, not in `make test`)" with "(`--target=aarch64-linux-gnu`, in `make test` where the cross packages are installed, [tests.md](tests.md))".
- **`.agents/ssot/target-files.md`**, known gap line 16: "`make test` compiles the host's target files, and AArch64's under QEMU where the cross packages are installed (on an x86-64 host), so x86-64's are checked on an AArch64 host only when built for it."
- `ARCHITECTURE.md` does not describe `tests/run.sh`'s runs, so it needs no change; no spec, tour, rationale or `docs/std/` page covers the test suite.

---

## Potential Challenges

- **The native debug run must stay first.** It sets the count every later run is compared with; the cross entries are appended after the wider runs, so keep the block after the `wide` loop.
- **A test that exists only in some builds** (inside `#if` at file scope) breaks the "as many tests" rule for the cross runs as it does for the wider runs. Tests that prove a target file or `#ifdef` branch ran, such as those plan `constant-placement-and-simd-checks` adds, must exist in every build and choose their expectation inside the body, as `scan_test` does with `#if defined(__SSSE3__) || defined(__aarch64__)`.
- **Memory.** `cove test` runs one test per core at once, each under its own QEMU; the AArch64 `-UNDEBUG` run lowered `MemAvailable` by 363 MiB at most, with up to 11 emulators at once on this 24-thread machine.
- **The quoted first line is long** (a temporary path in bash's message). It stays on one `SKIP` line; do not trim it, since it names what failed.
- **`libgcc-13-dev` is versioned.** clang takes the newest GCC under `/usr/lib/gcc-cross/<triple>/`; a later Ubuntu needs the matching `libgcc-NN-dev-*-cross`, which the Dockerfile and documents then rename.
- **A wide AArch64 run on a QEMU whose `max` CPU lacks CRC32** would die with `SIGILL` and fail. Every QEMU with a `max` CPU for AArch64 emulates CRC32, so the block does not check for it.

---

## Critical Files

- [tests/run.sh:153-211](tests/run.sh#L153) — the std copies, the `wide` block (the precedent for the cross block's entries and skips) and the std loop the runs join.
- [tests/run.sh:213-236](tests/run.sh#L213) — simdutf's skip, which quotes the tool's line.
- [Dockerfile:52-76](Dockerfile#L52) — the test stage.
- [.github/workflows/ci.yml:16-31](.github/workflows/ci.yml#L16) — the test job's matrix.
- [docs/build.md:811-842](docs/build.md#L811) — Instruction sets, which gets the paragraph.
- [plans/implemented/std-ubsan-tests.md](plans/implemented/std-ubsan-tests.md) — the last plan that added std runs, for its shape and checks.
- [plans/implemented/std-simd-pass-text.md](plans/implemented/std-simd-pass-text.md) Implementation Notes, Verification — the hand-run under QEMU this plan automates.

---

## Non-Goals

- **UBSan, ASan or benchmarks under QEMU**: no sanitizer runtime for the targets here, and QEMU has no timing model.
- **Plain `--release` cross runs**: they differ from `-UNDEBUG` only by the asserts, whose removal does not depend on the architecture.
- **Other architectures**: big-endian ones (s390x) because std is little-endian only, 32-bit ones because std is 64-bit only, and ppc64le, whose C library is installed here but not its linker or libgcc; an entry of `cross` adds one later.
- **x86-64 under QEMU on an AArch64 host**: nothing here can check it, and the x86-64 CI job runs x86-64 natively.
- **RISC-V vector flags** (`-march=rv64gcv`): std has no RISC-V code; whether the portable vectors gain from them is a measuring question for a later plan.
- **`tests/simdutf` across architectures**: it needs simdutf built for each target.
- **`cove run` on a single file under `binfmt_misc`**: it fails with `No such file or directory`, because it starts the program with `fexecve` of a close-on-exec descriptor ([src/backend/cc.cpp:533-552](src/backend/cc.cpp#L533)), which the kernel cannot hand to an interpreter. A project's `cove run` and `cove test` start it with `execvp` and work. It is a bug of its own, reported to the user, not part of this plan.

---

## Addendum: Measurements

On this host (AMD Ryzen 9 7900, WSL2, Linux 6.18, QEMU 8.2.2, clang 20, main's release `cove` at `e56616d2`), each run alone under the shared lock, in fresh copies of `tests/std`, with `-Werror` and `STRICT_C`, through a prototype of the block and loop above. Every run: `191 passed, 0 failed, 0 skipped`.

| Run | Seconds, prototype in sequence | Seconds, run separately |
|---|---|---|
| `std debug` (native, for comparison) | 11.9 | 9.0 |
| `std-aarch64-linux-gnu debug` | 8.1 | 10.7 |
| `std-aarch64-linux-gnu --release --cflag -UNDEBUG` | 11.4 | 11.1 |
| `… --cflag -march=armv8-a+crc` | 11.5 | 8.3 |
| `std-riscv64-linux-gnu debug` | 2.2 | 5.0 |
| `std-riscv64-linux-gnu --release --cflag -UNDEBUG` | 7.0 | 7.0 |
| empty-program check, each target | 0.1 | |

The five cross runs: 40.2 s in sequence, 42.1 s separately. Plain `--release` measured 10.4 s (AArch64) and 5.6 s (RISC-V), with 4 tests skipped each, as natively. Most of each run is compiling; the tests themselves are short under QEMU.

---

## Notes

[^time]: The time of a whole `make test` is from `plans/implemented/std-ubsan-tests.md`, which measured "a suite that took about 21 minutes with the compiler's build"; the five runs' figures are in Addendum: Measurements.

[^in-make-test]: The brief's earlier proposal was an opt-in run, like `std::fmt`'s exhaustive check (`docs/std/fmt.md`). That check runs 2^32 floats and 2^30 doubles; these runs take about 40 s, 3% of the suite, so leaving them out of `make test` would buy little time and lose the coverage on every change, which is what the brief asked to weigh. A `make` target was rejected for the same reason, and because `make test`'s other optional checks (simdutf, the wider instruction sets) already live in `tests/run.sh` with a `SKIP` line.

[^builds]: AArch64's three runs are those the std-simd-pass-text worker ran by hand: debug, optimized with asserts (the default flags, which users' release builds have), and the CRC32 branch, which only `-march=armv8-a+crc` or later compiles. RISC-V has no target file or `#ifdef` branch, so it needs no wide run. Plain `--release` differs from `--release --cflag -UNDEBUG` only by `-DNDEBUG`, and its rule (skip the tests that need asserts) does not depend on the architecture; it would add about 16 s. UBSan needs clang's sanitizer runtime for the target, which is not installed (GCC's `libubsan1-*-cross` is not clang's).

[^link]: [tests/run.sh:153-156](tests/run.sh#L153) says so for the UBSan copy: "the flags go in cove.project, as a project's --cflag does not reach the link". The same holds for `--target`, which the link needs to pick the target's linker and C library.

[^probe]: The alternatives were checking files by name (`/usr/<triple>`, `/proc/sys/fs/binfmt_misc/qemu-<arch>`), which guesses at distribution layouts and binfmt entry names, and matching the std run's own errors against patterns of missing pieces, which the measured messages show are too varied (`unrecognised emulation mode`, `cannot find Scrt1.o`, a missing header, `Exec format error`) and which could turn a real std failure into a skip. Building and running a program that uses nothing target-specific asks the toolchain and the kernel themselves, and quoting their first line reports exactly what failed. The exit status is printed as well because a program killed by a signal can leave the captured output empty. A plain-C probe was not possible, as `tests/run.sh` does not know the path of the clang that `cove` compiles with.

[^ci]: `docker/setup-qemu-action` (latest major 4) installs QEMU through the `tonistiigi/binfmt` image, which registers each emulator with the fix-binary flag, so the kernel holds the emulator open and it runs inside any container, BuildKit's `RUN` steps included; the static QEMU it registers reads `QEMU_LD_PREFIX` and `QEMU_CPU` like Ubuntu's. Ubuntu 24.04 publishes `binutils-aarch64-linux-gnu` and `binutils-riscv64-linux-gnu` for arm64 as well as amd64 (packages.ubuntu.com), and the `-cross` libraries are architecture-independent, so one package list installs on both runners. Without this change the x86-64 job would print two `SKIP` lines and RISC-V would run only on developers' machines; the Arm job already covers AArch64 natively. The package list costs only the test image, which is never published.

---

## Implementation Notes

- **The std loop's `if` line.** With `env "${qemu[@]}"` before `"$COVE" test`, the line passed the file's 120 columns, which the plan asks to keep, so its redirections (`</dev/null >"$TMP/stderr" 2>&1 &&`) moved to a continuation line. One more code line than the estimate.
- **The Dockerfile's package list** puts the packages on their own lines after `--no-install-recommends \`, as the file's two other `apt-get install` lines do, rather than starting on that line as the plan's snippet does. One more code line than the estimate. Size, by the plan's command: 36 added code lines of the 40 budgeted, 30 in `tests/run.sh`, 5 in the Dockerfile and 1 in `ci.yml`.
- **Step 3's check** `grep -n 'env "${qemu\[@\]}"' tests/run.sh` prints nothing with GNU grep, as its pattern does not match itself as a basic regular expression; `grep -nF 'env "${qemu[@]}"' tests/run.sh` prints the one line.
- **`.agents/ssot/README.md`**, not in the plan's file table, gets the same words as `tests.md`'s summary line ("…and on AArch64 and RISC-V 64 under QEMU"), as the index repeats each area's key points and the UBSan plan changed it the same way.
- **The skip and failure paths** were checked in throwaway copies of `tests/std-only.sh`: the `loongarch64-linux-gnu|` entry and `QEMU_CPU=nonsense` in a copy that prints `std_runs` and stops before the std loop (both `SKIP` lines exactly as Expected Behaviour has them, and with `nonsense` only the native runs left), and the `fails_on_aarch64` test in a copy whose runs were the native debug run and the cross runs (`FAIL` for the three AArch64 runs, the native and two RISC-V runs passing, `3 passed, 3 failed, 0 skipped`). The full std section passed `11 passed, 0 failed, 0 skipped`, and the same with `QEMU_CPU=cortex-a53` exported.
- **Audit round 1, the empty program's build.** The plan skipped on any failure of `cove build`, so a crash or error of cove itself for a target would have printed a `SKIP` line naming missing packages, the wrong cause. Invariant restored: a `SKIP` line means that the C compiler, run by cove, refused the empty program, which a missing piece of the toolchain causes, and every other failure of cove is a `FAIL`, as simdutf's skip, which matches only cove's own report, already holds in `tests/run.sh`. The exit status is compared with `FIRST_SIGNAL_STATUS` in the same condition (the final audit round's finding), so a crash of cove after it printed the C compiler's failure is a `FAIL` too, as the error tests' rule at the top of `tests/run.sh` has it; after `if !`, `PIPESTATUS[0]` still holds cove's own status. To keep that condition on one line within 120 columns, the grep no longer anchors on `^cove: error: `; only `report_cc_failure` prints the phrase `C compiler '…' failed (exit status`, so it matches the same lines. The block now skips only when cove's output has its `C compiler '…' failed (exit status …)` line (`report_cc_failure`, `src/backend/cc.cpp`), that is, clang ran and refused; anything else, a signal or a clang killed by one included, is `report_failure`. Measured on this host, every missing piece reaches that line: no cross linker (`loongarch64`, `s390x`, `powerpc64le`), and also a triple LLVM does not know (`error: unknown target triple`), so no missing package becomes a `FAIL`. Readers of the rule: the cross block's comment, the header comment, `docs/build.md`, `CLAUDE.md` and `.agents/ssot/tests.md` (its plan-choices paragraph and known gap), all updated. Checked: the `loongarch64-linux-gnu|` entry still prints its `SKIP` line, `cove build --bogus` in the probe prints `FAIL std-aarch64-linux-gnu` and `FAIL std-riscv64-linux-gnu` with cove's message, and a wrapper that runs cove and then aborts itself after a failure prints `FAIL std-loongarch64-linux-gnu` with the linker's and cove's lines. Size: 40 added code lines, the budget exactly.
- **Audit round 1, `ci.yml`'s header** said "under QEMU the other's", which read as the Arm job testing x86-64; it now says AArch64's and RISC-V 64's on x86-64, RISC-V 64's on Arm.
- **Verification.** Before the audit, the guarded `make test` (with `make simdutf` from the local clone) ended `541 passed, 0 failed, 0 skipped`, the five cross runs among them; `mkdocs build --strict` with the main tree's venv passed, as the worktree has no `build/docs-venv` and `make test` therefore skipped the website check.
- **Final verification.** After the audit's last fix, the guarded `make test` (simdutf built) ended `541 passed, 0 failed, 0 skipped`; the std loop counts one pass per run, so that is the five cross runs more than the suite's 536 before this plan. The full Docker build was not run, as it compiles cove and runs the whole suite again inside the container on this memory-limited machine; instead, the test stage's `apt-get install` line ran in a plain `ubuntu:24.04` container under the lock and installed all six packages (binutils 2.42, the C libraries 2.39, libgcc 13.3), with `/usr/lib/gcc-cross/aarch64-linux-gnu` and `riscv64-linux-gnu` present. The two `SKIP` lines a local `docker build --target test .` should print, and CI's QEMU registration, are left to the first push, as the plan says.
- **Review fixes (2026-12-06).** One line per fix of the review notes, each folded into the commit it changes. The budget's count is still 40 added code lines, the budget exactly: the shared flag adds one and the run probe's status saves two.
    - *One spelling of the CRC flag:* `tests/run.sh` names `-march=armv8-a+crc` once, as `crc`, which the native AArch64 entry of `wide` and the cross entry use, so the two runs cannot drift apart.
    - *The run probe's status:* the empty program runs as the `if`'s condition, and the `SKIP` line reads its status from `PIPESTATUS`, as the build probe above does, in place of a `status` variable set by `||`.
    - *The cross comment* says the cross linker, C library, libgcc or emulator is *usually* what is missing when the empty program fails to build or run, since another failure of the C compiler or of QEMU gives the same `SKIP` line, which quotes the tool's first line so the reader can tell.
    - *`docs/build.md`'s paragraph* on `make test`'s cross runs is wrapped at the file's 120 columns, as its neighbours are.
    - *Time against the timeout:* every test of `tests/std` passed under QEMU on this host (Ryzen 9 7900, WSL2, QEMU 8.2), for both targets in each of `make test`'s modes, with the default `-j` and with `-j 1`. The slowest test took 2.91 s, `text::utf8::scan_test::each_valid_prefix_keeps_its_contract` in AArch64's debug run at the default `-j` (2.76 s at `-j 1`), against `cove test`'s 10 s timeout: a margin of 3.4 times. The slowest in each other run: AArch64 release with asserts 1.23 s, with `+crc` 1.46 s; RISC-V 64 debug 1.64 s, release with asserts 1.59 s.
