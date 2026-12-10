# Binding at Start-up (`-z now`), Not `-fno-plt` — Implementation Plan

## Overview

By default a call to a shared-library function, such as the C library's `memcpy`, jumps to a small stub in the procedure linkage table (PLT). The stub jumps on through the function's slot in the global offset table (GOT), which the dynamic loader fills at the first call (lazy binding). `-Wl,-z,now` makes the loader fill every slot at start-up, after which it makes the GOT read-only (full RELRO, short for relocation read-only). `-fno-plt` makes each call load the slot itself and skip the stub.

The user asked for a plan that measures both flags and makes them the default if they pay (user decision, 2026-12-06). This plan's investigation ran the measurement ([Addendum: Measurements](#addendum-measurements)): neither made any benchmark of `tests/std` faster beyond its run-to-run spread, and start-up did not change. The user then decided (2026-12-06) to make `-Wl,-z,now` the default for the protection it gives, and to leave `-fno-plt` out, as measured.

The change adds `-Wl,-z,now` to every link command Cove runs, in every profile, for every target and for a single file, before the user's own link flags, in `make_cc_command` ([src/main.cpp:563](src/main.cpp#L563)). A single file's `--cflag`s move behind Cove's link flags, so that `--cflag -Wl,-z,lazy` can win there too. The change also adds a `tests/project/` check, updates the link lines that two tests expect, and updates `docs/build.md`, `ARCHITECTURE.md` and the C compiler's ssot file.

Size budget: **at most 16 added and 6 removed lines of source code** in `src/main.cpp`, comments included, blank lines not counted. The test script (about 30 lines) and the documents are outside the budget.

---

## Architecture Decisions

### `-Wl,-z,now` in every link, before the user's flags

`make_cc_command` starts every link command with a new constant `BIND_NOW_FLAG`, `"-Wl,-z,now"`, declared beside `COMPRESS_DEBUG_FLAG` ([src/main.cpp:129](src/main.cpp#L129)). The precedent is that flag, which `make_cc_command` also adds to the link before the user's flags ([src/main.cpp:575-584](src/main.cpp#L575-L584)). It is added in both profiles, for a single file and for every target. There is no profile key: the linker takes the last of `-z now` and `-z lazy`, so a user's `-Wl,-z,lazy` in `[build]`'s or a profile's `ldflags` restores lazy binding.[^no-key]

The link flags come out in this order:

| Build | Link flags, before the objects' libraries and `-lm` |
| --- | --- |
| debug, no user flags | `-Wl,--compress-debug-sections=zlib -Wl,-z,now` |
| release, `[build] ldflags = ["-L."]`, `[profile.release] ldflags = ["-Lsource"]` | `-flto=auto -Wl,--compress-debug-sections=zlib -Wl,-z,now -L. -Lsource` |
| release, `[build] ldflags = ["-Wl,-z,lazy"]` | `-flto=auto -Wl,--compress-debug-sections=zlib -Wl,-z,now -Wl,-z,lazy` (lazy binding) |
| single file, `--cflag -Wl,-z,lazy` | `-Wl,--compress-debug-sections=zlib -Wl,-z,now -Wl,-z,lazy` (lazy binding) |

`-Wl,-z,now` goes in the link command only. In the compile command clang would warn at each file that a linker input is unused.

### A single file's `--cflag`s join the link inside `make_cc_command`

Today a single file's two callers, `build` ([src/main.cpp:781-782](src/main.cpp#L781-L782)) and `build_and_run` ([src/main.cpp:874-875](src/main.cpp#L874-L875)), each insert the `--cflag`s at the *front* of the link flags, ahead of every flag Cove adds. Left like that, `--cflag -Wl,-z,lazy` would come before `-Wl,-z,now` and lose.

`make_cc_command` instead takes the user's link flags in one place. They are `[build]`'s `ldflags` in a project, or the `--cflag`s for a single file, which `opts.entry` being non-empty marks (the rule `main` uses for `project_mode`, [src/main.cpp:1607](src/main.cpp#L1607)). They follow Cove's own link flags, and the two inserts at the call sites are deleted.[^single-file] As a side effect, a single file's `--cflag`s now also come after the compression flag, so `--cflag -Wl,--compress-debug-sections=none` wins as it does in a project.

### `-fno-plt` stays out

No benchmark row got faster with it beyond noise. The most it saved was about 0.2 ns a call, in a loop doing nothing but 8-byte `memcpy` calls. For RISC-V 64, clang 20 ignores it and warns at every compile.[^criterion] The ssot records it as measured and not adopted.

### Effects on other builds

All of these follow from the linker and the loader, so Cove handles none of them itself. The docs paragraph states the first two.

- **A missing symbol** stops the program when it loads, rather than at the first call. An example is a shared library at run time that lacks a function the program was linked against.
- **A static executable that is not a PIE** (`-static`) has no dynamic section, so the flag has no effect: `readelf -d` prints `There is no dynamic section in this file.`
- `-static-pie`, ASan, UBSan, and the AArch64 and RISC-V 64 builds that `make test` runs under QEMU all built and ran with the flag ([Addendum: Measurements](#addendum-measurements)). QEMU's user mode runs the target's own dynamic loader, which reads `BIND_NOW` as it would on hardware.
- `cove test`'s mocks are hooks printed into the C, not symbol interposition, so they are unaffected. `LD_PRELOAD` keeps working, since the loader still fills each GOT slot through its normal symbol search.

### Record the decision in the C compiler's area

[.agents/ssot/c-compiler.md](.agents/ssot/c-compiler.md) gets a decision bullet with the user's decision and the reasons, and a second one recording `-fno-plt` as measured and not adopted. Its index line in [.agents/ssot/README.md:20](.agents/ssot/README.md#L20) gets a short clause. No new area file is made.[^area]

---

## Public API

None in code. The user-visible change is the default link flags. A project restores lazy binding with:

```toml
[build]
ldflags = ["-Wl,-z,lazy"]
```

---

## Ordered Implementation Steps

1. **Add the constant.** In [src/main.cpp](src/main.cpp), after `COMPRESS_DEBUG_FLAG` (line 129), add:

    ```cpp
    /**
     * Binds every shared-library function when the program loads, so the loader makes the GOT read-only (full RELRO)
     * and a missing function stops the program at load; a later `-Wl,-z,lazy` of the user's wins.
     */
    constexpr const char *BIND_NOW_FLAG = "-Wl,-z,now";
    ```

2. **Start each link with it and take the user's link flags in one place.** In `make_cc_command`, replace the first lines of the body ([src/main.cpp:565-568](src/main.cpp#L565-L568)):

    ```cpp
    cmd = {.cc = {CLANG},
           .cflags = {C_STANDARD_FLAG, PSABI_FLAG, "-I", c_dir},
           .ldflags = project.ldflags};
    cmd.ldflags.insert(cmd.ldflags.end(), profile.ldflags.begin(), profile.ldflags.end());
    ```

    with:

    ```cpp
    cmd = {.cc = {CLANG}, .cflags = {C_STANDARD_FLAG, PSABI_FLAG, "-I", c_dir}, .ldflags = {BIND_NOW_FLAG}};

    // A single file has no cove.project, and its --cflags reach the link, such as -L or -fsanitize=address.
    const std::vector<std::string> &user_ldflags = opts.entry.empty() ? project.ldflags : opts.cflags;
    cmd.ldflags.insert(cmd.ldflags.end(), user_ldflags.begin(), user_ldflags.end());
    cmd.ldflags.insert(cmd.ldflags.end(), profile.ldflags.begin(), profile.ldflags.end());
    ```

    The compression flag and `-flto=auto` are still inserted at the front afterwards, so the order is the one in the table above. In the doc comment above the function ([src/main.cpp:552-562](src/main.cpp#L552-L562)), add a sentence after the `@param profile` text: `Every link starts with -Wl,-z,now, after -flto=auto and the compression flag and before the user's link flags: [build]'s and the profile's ldflags, or for a single file (opts.entry set) the --cflags.`

3. **Delete the two call-site inserts.** In `build` ([src/main.cpp:781-782](src/main.cpp#L781-L782)) and in `build_and_run` ([src/main.cpp:874-875](src/main.cpp#L874-L875)), delete the comment `// As in … the --cflags reach the link too, …` and the line `cmd.ldflags.insert(cmd.ldflags.begin(), opts.cflags.begin(), opts.cflags.end());` below it. Check: `grep -n 'opts.cflags.begin(), opts.cflags.end());' src/main.cpp` prints only the line in `user_cflags` (line 526) and none in `build` or `build_and_run`.

4. **Update the expected link lines.** Each of these greps gains ` -Wl,-z,now` after the compression flag:

    | File:line | Becomes |
    | --- | --- |
    | [tests/project/test_debug_info.sh:33](tests/project/test_debug_info.sh#L33) | `" -Wl,--compress-debug-sections=zlib -Wl,-z,now -lm\$"` |
    | [tests/project/test_debug_info.sh:45](tests/project/test_debug_info.sh#L45) | `" -flto=auto -Wl,--compress-debug-sections=zlib -Wl,-z,now -lm\$"` |
    | [tests/project/test_lto.sh:18](tests/project/test_lto.sh#L18) | `' -flto=auto -Wl,--compress-debug-sections=zlib -Wl,-z,now -lm$'` |
    | [tests/project/test_lto.sh:33](tests/project/test_lto.sh#L33) | `' -flto=auto -Wl,--compress-debug-sections=zlib -Wl,-z,now -L\. -Lsource -lm$'` |

    Check: `grep -rn 'compress-debug-sections=zlib -l\|compress-debug-sections=zlib -L' tests/` prints nothing.

5. **Add `tests/project/test_bind_now.sh`**, with the license header and `source "$(dirname "$0")/lib.sh"` as [tests/project/test_lto.sh](tests/project/test_lto.sh) has, and these checks, each under a one-line comment:

    ```sh
    # bind_now FILE: 1 if the executable FILE binds every function at start-up, else 0.
    bind_now() {
        readelf -d "$1" | grep -c 'FLAGS_1).*NOW' || true
    }
    ```

    - `prints "hello from greet" "$COVE" run`, then `[ "$(bind_now build/debug/app)" -eq 1 ]` and `grep -q -- ' -Wl,-z,now -lm$' build/debug/obj/command`.
    - `"$COVE" build --release`, then `[ "$(bind_now build/release/app)" -eq 1 ]`.
    - A single file: `"$COVE" build source/main.cove -o one`, then `[ "$(bind_now one)" -eq 1 ]`; and `"$COVE" build source/main.cove -o lazy --cflag -Wl,-z,lazy`, then `[ "$(bind_now lazy)" -eq 0 ]`. clang warns at each compile that `-Wl,-z,lazy` is unused there; the test does not read stderr.
    - `printf '[build]\nldflags = ["-Wl,-z,lazy"]\n' >>cove.project`, then `prints "hello from greet" "$COVE" run` and `[ "$(bind_now build/debug/app)" -eq 0 ]`.

    `readelf` is binutils', which [tests/project/test_debug_info.sh](tests/project/test_debug_info.sh) already uses.

6. **Update `ARCHITECTURE.md`.** In item 7 ([ARCHITECTURE.md:11](ARCHITECTURE.md#L11)), after the sentence ``make_cc_command` passes `-Wno-psabi` after `-std=c2x` (spec 7.11).``, add: ``Every link command starts with `-Wl,-z,now` (`BIND_NOW_FLAG`), after `-flto=auto` and the compression flag and before the user's link flags, which are `[build]`'s and the profile's `ldflags`, or for a single file (`Options::entry` set) the `--cflag`s.``

7. **Update `docs/build.md`.**
    - In [docs/build.md:882](docs/build.md#L882), the `<ldflags>` list, replace

        ```text
        then `-Wl,--compress-debug-sections=zlib` when debug information is on, then `[build] ldflags`
        ```

        with

        ```text
        then `-Wl,--compress-debug-sections=zlib` when debug information is on, then `-Wl,-z,now`, then `[build] ldflags`
        ```

    - In [docs/build.md:886](docs/build.md#L886), replace

        ```text
        and its `<ldflags>` the `--cflag`s, so that `--cflag -L<dir>` or `--cflag -fsanitize=address` reaches the link, then the compression flag, then
        ```

        with

        ```text
        and its `<ldflags>` the compression flag (unless `--no-debug-info` is given), `-Wl,-z,now`, then the `--cflag`s, so that `--cflag -L<dir>` or `--cflag -fsanitize=address` reaches the link, then
        ```

    - Insert this paragraph after the paragraph at line 886, before `## Incremental builds`:

        ```text
        `-Wl,-z,now` makes the dynamic loader bind every function a program calls in a shared library, such as the C library's `memcpy`, when the program starts, rather than at each function's first call. The loader can then make the global offset table (GOT), the table of those functions' addresses, read-only (full RELRO), so a bug that writes over memory cannot redirect a call by overwriting an entry. Ubuntu's own programs and those rustc builds are linked the same way. Start-up was unchanged in plan `release-no-plt`'s measurements (2026-12-06, clang 20, AMD Ryzen 9 7900, WSL2): 550 µs a run with it and `-fno-plt` against 557 µs without either, for a hello world started 6,200 times each. A function the libraries present at run time lack now stops the program when it loads rather than when it is first called. `-Wl,-z,lazy` in `[build]`'s or a profile's `ldflags`, or `--cflag -Wl,-z,lazy` for a single file, comes later and restores lazy binding; clang then warns at each compile that a single file's `-Wl,-z,lazy` is unused there. A static executable (`-static`) binds nothing at run time, so the flag changes nothing in it. Cove does not add `-fno-plt`, which calls those functions through the GOT directly: in the same measurements, no benchmark of std's tests got faster with it beyond its run-to-run spread, a loop doing nothing but copy 8 bytes with `memcpy` saved about 0.2 ns a call, and for RISC-V 64 clang 20 ignores it with a warning. A project may still add it to `cflags`.
        ```

    Check: `grep -c 'z,now' docs/build.md` prints at least `3`; the new text holds no code fence.

8. **Record the decisions.** In [.agents/ssot/c-compiler.md](.agents/ssot/c-compiler.md), append two bullets to the end of `## Decisions`, after the bullet that starts `- A constant of an enum whose type Cove cannot tell` (line 14):

    ```text
    - Every link binds at start-up (user decision, 2026-12-06): `-Wl,-z,now` in the link command of every profile, every target and a single file, before the user's link flags, so `-Wl,-z,lazy` in `ldflags`, or a single file's `--cflag`, restores lazy binding; no profile key. It gives full RELRO, a GOT the loader makes read-only, so overwriting an entry cannot redirect a call; start-up was unchanged in plan `release-no-plt`'s measurements (2026-12-06, clang 20.1.2, glibc 2.39, AMD Ryzen 9 7900, WSL2); a missing function stops the program at load rather than at its first call; Ubuntu's programs and rustc's are linked the same way. A static non-PIE executable has nothing to bind.
    - `-fno-plt` measured and not adopted (user decision, 2026-12-06: measure it, and make it the default only if it pays): in the same measurements, no benchmark of `tests/std` got faster beyond its run-to-run spread (every run with it faster than every run without), a loop of nothing but 8-byte `memcpy` calls saved about 0.2 ns a call, and clang 20 ignores it for RISC-V 64 with a warning. A project may add it to `cflags`.
    ```

    In [.agents/ssot/README.md:20](.agents/ssot/README.md#L20), replace the final `libclang answers every C question.` with:

    ```text
    libclang answers every C question; every link `-Wl,-z,now` (full RELRO), `-fno-plt` measured and not adopted.
    ```

    Check: `grep -c 'z,now\|fno-plt' .agents/ssot/c-compiler.md` prints `2`.

9. **Run the checks** in `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/main.cpp` |
| Create | `tests/project/test_bind_now.sh` |
| Modify | `tests/project/test_debug_info.sh` |
| Modify | `tests/project/test_lto.sh` |
| Modify | `ARCHITECTURE.md` |
| Modify | `docs/build.md` |
| Modify | `.agents/ssot/c-compiler.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All are checked by `tests/project/test_bind_now.sh` except where marked.

| Build | `readelf -d` | Link command |
| --- | --- | --- |
| `cove run` in a project, debug | `FLAGS_1` holds `NOW` | ends ` -Wl,--compress-debug-sections=zlib -Wl,-z,now -lm` |
| `cove build --release` | `FLAGS_1` holds `NOW` | ends ` -flto=auto -Wl,--compress-debug-sections=zlib -Wl,-z,now -lm` (`test_lto.sh`) |
| `[build] ldflags = ["-Wl,-z,lazy"]` | no `NOW` | `-Wl,-z,now` then `-Wl,-z,lazy` |
| single file | `FLAGS_1` holds `NOW` | — |
| single file, `--cflag -Wl,-z,lazy` | no `NOW` | — |
| `--cflag -static` on a single file | `There is no dynamic section in this file.` | manual only |
| `cove test` in a project | `NOW`, as the test build goes through `make_cc_command` | manual only (`make test`'s std runs exercise it, QEMU runs included) |

---

## Verification

- `make` (clang-tidy gate), then `make PROFILE=release`.
- `git diff --numstat main -- src/` is within the budget: at most 16 added and 6 removed lines in `src/main.cpp`, blank lines not counted.
- `grep -n 'BIND_NOW_FLAG' src/main.cpp` prints the constant and its one use in `make_cc_command`.
- `make test`, through the guard script only. It runs `test_bind_now.sh` and the updated `test_debug_info.sh` and `test_lto.sh`. Its `tests/std` runs, the UBSan run and the AArch64 and RISC-V 64 runs under QEMU now link with `-Wl,-z,now` and must pass as before. Its document checks and `mkdocs build --strict` cover the new paragraph.
- Manually, on a single file with `--cflag -static`: `readelf -d` prints `There is no dynamic section in this file.`, and the program runs.

---

## Documentation Impact

- [docs/build.md](docs/build.md), "The compile commands": the `<ldflags>` order of a project and of a single file, and the new paragraph (step 7).
- [ARCHITECTURE.md](ARCHITECTURE.md), item 7 (step 6).
- The spec does not list the build's flags, and neither do the tour, `docs/from-c.md`, `docs/rationale.md` or the README, so none changes. No anchor or `nav` entry of `mkdocs.yml` changes.

---

## Potential Challenges

- **Another test expects the old single-file link order.** None was found (`grep -rn 'obj/command' tests/` shows only project builds), but `make test` will show one if it exists. Update its expected text to the order in step 7.
- **`opts.entry` is set for a project.** `main` treats an empty `entry` as project mode for every command but `clean` ([src/main.cpp:1607](src/main.cpp#L1607)), and `clean` builds nothing, so `make_cc_command` never sees that case.

---

## Critical Files

- [src/main.cpp:563](src/main.cpp#L563): `make_cc_command`. Its handling of `COMPRESS_DEBUG_FLAG` and `LTO_FLAG` is the precedent for a flag Cove puts before the user's.
- [src/main.cpp:772](src/main.cpp#L772) and [src/main.cpp:855](src/main.cpp#L855): `build` and `build_and_run`, the single-file paths, whose `--cflag` inserts are deleted.
- [tests/project/test_lto.sh](tests/project/test_lto.sh) and [tests/project/test_debug_info.sh](tests/project/test_debug_info.sh): the shape of a flag test, and the link lines that change.
- [docs/build.md:873](docs/build.md#L873): "The compile commands".
- [.agents/ssot/c-compiler.md](.agents/ssot/c-compiler.md) and [.agents/ssot/debug-information.md](.agents/ssot/debug-information.md): the shape of a decision bullet that cites a measurement.

---

## Non-Goals

- **A profile key, such as `bind_now = false`.** `-Wl,-z,lazy` in `ldflags` already turns it off (user decision).
- **`-fno-plt`.** Measured and not adopted.
- **A `-fno-plt` column in `bench/compare/run.py`.** It would measure the same std code on the same work again.[^bench-compare]
- **Measuring on other processors or AArch64 hardware.** QEMU's timings say nothing about real hardware ([docs/build.md](docs/build.md), Instruction sets). A later measurement there can reopen the `-fno-plt` decision, with [Addendum: Adopting `-fno-plt`](#addendum-adopting--fno-plt).

---

## Addendum: Measurements

All on 2026-12-06: AMD Ryzen 9 7900, Linux 6.18.58.1-microsoft-standard-WSL2, Ubuntu clang 20.1.2 (0ubuntu1~24.04.3), glibc 2.39, `build/release/cove` at commit 41b94f21. Each benchmark ran alone, under a lock that kept other heavy work off the machine.

**Defaults.** A Cove executable is a PIE with partial RELRO and lazy binding: `readelf -d` shows `FLAGS_1: PIE` and no `BIND_NOW`, and clang 20's link line holds `-z relro -pie` but no `-z now`. Ubuntu's `/usr/bin/ls` and the cargo-installed tools in `~/.cargo/bin` all show `FLAGS: BIND_NOW` and `FLAGS_1: NOW PIE`. With `-Wl,-z,now -Wl,-z,lazy` the linker writes neither: the last flag wins.

**`-fno-plt` under LTO.** In the release test build of `tests/std` (`-O2`, `-flto=auto`), the default executable has 639 calls through the PLT, led by `snprintf` (154), `memcpy` (100), `memset` (42), `strlen` (34), `__errno_location` (32), `bcmp` (29) and `qsort` (23). With `cflags = ["-fno-plt"]` and `ldflags = ["-fno-plt", "-Wl,-z,now"]` in `[build]` it has 1, `__cxa_finalize` from the C runtime's own startup file, and 417 calls through the GOT, with `FLAGS: BIND_NOW`. A separate LTO test showed that `-fno-plt` is needed only in the compile command: the bitcode carries it to the link, also for the `memset` calls the optimizer creates. After inlining, only a few std functions still call libc: `Map::get`, `put` and `remove` with string keys (`bcmp`), `Str::find` (`memchr`, `bcmp`), sorting and searching `Str`s (`memcmp`), `List` and `String` growth and the heap allocator (`memcpy`, `aligned_alloc`, `free`), map rehashing (`memset`), and `fmt::write_shortest` (`memmove`).

**Benchmarks.** Two copies of `tests/std`, one with the flags above in `[build]`. Each copy ran the 14 benchmarks of `cove test --bench` one at a time by exact name, leaving out the opt-in `fmt_test::check_every_float` and `check_random_doubles`. The runs alternated: default, flags, default, flags, default, flags. The table gives each row's median of its three runs, the change, and each side's range. Every row's two ranges overlap except `format_double`, which runs 0.6% *slower* with the flags.

| Row | Default | Flags | Change | Default range | Flags range |
| --- | --- | --- | --- | --- | --- |
| find "the zebra" 64 KiB | 5506.64 | 5392.85 | -2.1% | 5389.49–5598.78 | 5357.41–5443.55 |
| find "zebra" 64 KiB | 411.70 | 410.49 | -0.3% | 410.46–422.93 | 409.65–413.89 |
| format_int | 4.90 | 4.94 | +0.8% | 4.88–5.00 | 4.87–4.99 |
| snprintf %lld | 26.08 | 26.64 | +2.1% | 25.75–26.98 | 26.15–26.96 |
| format_double | 15.97 | 16.07 | +0.6% | 15.96–16.00 | 16.07–16.11 |
| snprintf %.17g | 315.30 | 315.65 | +0.1% | 307.76–318.93 | 313.09–331.83 |
| parse_double | 18.88 | 19.48 | +3.2% | 18.71–19.64 | 18.72–19.92 |
| strtod | 90.22 | 91.38 | +1.3% | 89.16–104.02 | 91.18–95.41 |
| parse_double 781 digits | 478.05 | 481.34 | +0.7% | 468.81–489.04 | 472.43–486.49 |
| strtod 781 digits | 1004.98 | 1009.31 | +0.4% | 990.32–1052.00 | 1000.87–1024.67 |
| parse_int | 9.77 | 9.69 | -0.8% | 9.66–9.88 | 9.60–9.97 |
| strtoll | 12.35 | 12.21 | -1.1% | 12.03–12.39 | 11.81–12.32 |
| get, 10000 hits | 5.37 | 5.49 | +2.2% | 5.37–5.48 | 5.43–6.02 |
| get, 10000 misses | 3.02 | 3.02 | +0.0% | 2.96–3.03 | 2.96–3.14 |
| get, 10000 integer hits | 2.47 | 2.54 | +2.8% | 2.45–2.56 | 2.47–2.58 |
| get, 10000 integer misses | 1.69 | 1.72 | +1.8% | 1.68–1.70 | 1.70–1.75 |
| rapidhash 16 bytes | 0.76 | 0.77 | +1.3% | 0.76–0.81 | 0.77–0.82 |
| rapidhash 4 KiB | 104.89 | 108.57 | +3.5% | 104.18–107.56 | 106.60–110.80 |
| siphash13 16 bytes | 6.58 | 6.61 | +0.5% | 6.55–6.72 | 6.60–6.78 |
| sort::sort<int>, 100000 ints | 932615.44 | 890106.94 | -4.6% | 897886.19–940993.44 | 885992.69–926855.00 |
| qsort, 100000 ints | 7012652.00 | 6763870.50 | -3.5% | 6847245.50–7108992.00 | 6741324.50–6944329.50 |
| sort::sort<int>, 30 ints | 60.94 | 63.22 | +3.7% | 60.89–62.98 | 61.15–63.75 |
| qsort, 30 ints | 603.80 | 609.23 | +0.9% | 600.60–605.59 | 603.80–612.99 |

**The most a call can save.** A C loop doing nothing but `memcpy(dst + (i & 7), src, n)` with `n` = 8 read from a `volatile`, compiled `-O2 -flto=auto` with and without the flags. Each build ran three times; each run's figure is the best of 15 passes of 5·10^7 calls. By the PLT: 2.17, 2.17 and 2.18 ns a call. By the GOT: 1.99, 1.96 and 1.97 ns, about 0.2 ns (one cycle) saved. The same loop over `strlen` of a short string took 1.77 to 1.79 ns either way.

**Start-up.** A hello world with `std::io`, a single file in the debug profile, built with and without `-fno-plt -Wl,-z,now`. Each build was started 200 times per round by `posix_spawn`, for 31 rounds, alternating the two builds. Median 557.3 µs a run (quartiles 544.5–585.8) without the flags and 550.2 µs (539.8–567.0) with them. With `-z now` the dynamic loader binds 139 relocations at start-up, against 117 without, which is too little to show.

**Other builds**, each a hello world with both flags added through `--cflag`, run and inspected:

| Build | Result |
| --- | --- |
| `-fsanitize=address` | runs, `BIND_NOW`; ASan still catches a `memcpy` overflow, through its interceptor, which is linked into the executable |
| `-fsanitize=undefined` | runs, `BIND_NOW` |
| `-static` | runs; `There is no dynamic section in this file.`, so neither flag has an effect |
| `-static-pie` | runs, `BIND_NOW`, no PLT calls left |
| `--target=aarch64-linux-gnu` | runs under QEMU, `BIND_NOW`; clang loads the GOT slot (`adrp`/`ldr`/`br`) |
| `--target=riscv64-linux-gnu` | runs under QEMU, `BIND_NOW`; clang 20 warns `argument unused during compilation: '-fno-plt'` and keeps the PLT call |

**What does not depend on the PLT.** `cove test`'s mocks are hooks that Cove prints into the C (`hook_prologue` and `use_text` in [src/backend/mocks.cpp:60](src/backend/mocks.cpp#L60)), not symbol interposition. `editors/vscode/debugger/` and `tools/perf2cpuprofile.py` never mention the PLT.

---

## Addendum: Adopting `-fno-plt`

This records what adopting `-fno-plt` would take, so that a later measurement on other hardware or a later clang can reopen the decision without redoing the investigation.

- A constant beside `BIND_NOW_FLAG`, added to the compile command only, before the package and user flags, so that a user's `-fplt` wins. Under LTO the bitcode carries it to the link.
- Only where `Program::target_arch` is `x86_64` or `aarch64`. For RISC-V 64, clang 20 warns at every compile that the flag is unused, and `-Werror` would make that warning an error.
- A check of `build/<profile>/obj/command` in `tests/project/test_bind_now.sh`, and the docs and ssot text changed to say it is adopted.

---

## Notes

[^no-key]: A key would be code and a table row for a choice that one `ldflags` entry already makes. The user decided against a key (2026-12-06).

[^single-file]: The alternative, inserting the `--cflag`s at the call sites after Cove's own link flags, would need both callers to know how many flags Cove put first. Taking every user link flag in `make_cc_command` gives one rule for a project and a single file: Cove's flags first, then the user's. It also deletes the two duplicated inserts.

[^criterion]: The rule for "faster beyond noise" was that every run with the flags is faster than every run without them. It is the simplest rule that the benchmark's own spread cannot meet by chance. With three runs a side, two runs of the same build already differ by up to 4.8% (`sort::sort<int>` over 100,000 ints, whose loop calls no library function). A rule by medians alone would have called the -4.6% of that row a gain and the +3.7% of the 30-int row a loss, though the flags cannot change either.

[^bench-compare]: `make bench-compare` (`bench/compare/run.py`) runs the same std functions on the same work as `tests/std`'s benchmarks: format and parse, rapidhash and SipHash, map lookups, sorting and finding. Its other std rows, `crc32::update`, `Map::put` of `u64` keys, `utf8::validate` and `utf8::count`, call no library function in their loops (objdump, [Addendum: Measurements](#addendum-measurements)), so the flags cannot change them. Its contenders would gain from the flags as std does, so its ratios would not move either. It also needs clang 22, cargo and the Rust toolchains.

[^area]: [.agents/ssot/c-compiler.md](.agents/ssot/c-compiler.md) already holds the decisions about how clang compiles and links, and these are two more. A file of its own would add an index line that says less than the clause does.

---

## Implementation Notes

- **Removed lines over the budget by two.** The steps as written remove 8 source lines of `src/main.cpp`, blank lines not counted, against the budget's 6: the three-line initializer of `cmd` (step 2), the two comments and two inserts at the call sites (step 3), and the last line of the `@param profile` text, which gains the new sentence (step 2). The code is the plan's, line for line; the budget miscounted. Added lines are 11 of 16.
- **Manual checks.** A single file built with `--cflag -static` prints `There is no dynamic section in this file.` under `readelf -d` and runs; one built without it shows `FLAGS: BIND_NOW` and `FLAGS_1: NOW PIE`, and its stored link command ends `-Wl,--compress-debug-sections=zlib -Wl,-z,now -lm`; `cove run` of it with `--cflag -fsanitize=address` runs.
