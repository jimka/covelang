---
depends-on: [std-licence-notes]
---

# Faster find_any of a Few Bytes — Implementation Plan

## Overview

`Str::find_any` of the three bytes "xyz" in 64 KiB of words reads 0.924 of the speed of Rust's `memchr::memchr3` at default flags and 0.902 with `x86-64-v3` ([docs/performance.md:261](docs/performance.md#L261), [line 498](docs/performance.md#L498)). The work is in the AVX2 kernel `find_any_avx2`, in its loop of 128 bytes a step ([lib/std/string/search.x86_64.cove:313-320](lib/std/string/search.x86_64.cove#L313)). That loop calls `set_lanes`, which tests `s.few` on every call, and clang does not move the test out of the loop. So each step runs two taken branches instead of one. The loop's test `any != 0` also compiles to a shift before the `vpmovmskb`.

This plan writes the 128-byte loop twice, once under `if (s.few)` and once under `else`, and tests `lane_bits32(any) != 0` in both. The user decided on this fix on 2026-12-09, from the study of the rows where std trails. In that study it took 4 to 7% off the row, to 0.97 to 0.98 of memchr3's speed, and left the 8-byte row where it was. Gains below 7% are within the code-layout noise the study measured, so the plan includes a measurement protocol that tells a real gain from a moved loop ([Addendum: Measurement Protocol](#addendum-measurement-protocol)).

The plan is written against `e25d0d90`, the tip of the unmerged stack (branch `feature/std-licence-notes`), whose code differs from `main`'s; every line number below is that commit's. **Budget: at most 18 lines added and 5 removed in `lib/std/string/search.x86_64.cove`** by `git diff --numstat`, 2 of the added lines a comment. Tests: at most 3 changed lines in `tests/std/source/string/search_test.cove`. Documents: one paragraph in `.agents/ssot/simd-in-std.md`.

---

## Architecture Decisions

### The 128-byte loop is written once per kind of set

`find_any_avx2` keeps its structure: the set is prepared, then a loop of 128 bytes a step runs while nothing matches, then the 64-byte, 32-byte and overlapping last steps find the first match. Only the 128-byte loop changes. It becomes an `if (s.few) { loop } else { loop }`, with the two loop bodies identical. Inside each copy, clang knows the value of `s.few` and drops `set_lanes`' test of it, so a step ends in one branch, the loop's own.[^unswitch-shape]

The precedent is the file itself. `set_mask16` ([line 233](lib/std/string/search.x86_64.cove#L233)) and `set_lanes` ([line 204](lib/std/string/search.x86_64.cove#L204)) already branch on `s.few` once per call. This change moves that same branch out of the hot loop by hand, where clang does not move it.

The 64-byte loop, the 32-byte step and the last step stay as they are. They run at most a few times per call, once the 128-byte loop has stopped or fewer than 128 bytes remain.[^other-steps]

### The loop tests the OR of its masks through `lane_bits32`

Each copy of the loop tests `__builtin_expect(lane_bits32(any) != 0, 0)` instead of `__builtin_expect(any != 0, 0)`. `lane_bits32` ([line 225](lib/std/string/search.x86_64.cove#L225)) takes bit 7 of each lane with `vpmovmskb`. That gives the same answer as `any != 0` here, because every lane of `any` is 0 or all ones: it is an OR of lane-equality masks.[^lane-bits-exact] The 64-byte loop already turns its masks into bits the same way ([line 327](lib/std/string/search.x86_64.cove#L327)).

### The loop keeps its 128-byte step for three bytes

memchr3 steps 64 bytes. A 64-byte step for the three-byte loop measured no clearer gain than the unswitched loop alone, so both copies keep 128 bytes.[^step-64]

### Nothing else moves

The run-time choice of kernel stays as it is: `kernel_kind()`, `FLAGS_KERNEL`, `has_sse42()` and `COVE_STD_NO_RUNTIME_SIMD` ([simd-in-std.md](.agents/ssot/simd-in-std.md)). So do the portable `find_any`, the `pcmpestri` path for short texts and every signature. No row is added to `docs/performance.md`. The stack ends with one full refresh of its tables.

---

## Internal Structure

The new 128-byte loop, replacing [lines 313-320](lib/std/string/search.x86_64.cove#L313). The two lines before it (`size_t i = 0;` and its blank line) stay.

```cove
    // The 128-byte loop twice, once per kind of set, so that a step takes one branch, not set_lanes' test of s.few too;
    // lane_bits32 tests the four masks' OR by movemask alone, where `any != 0` shifts each lane first.
    if (s.few) {
        for (; len - i >= 128; i += 128) {
            Vec32i8 any = set_lanes(&s, text + i) | set_lanes(&s, text + i + 32) | set_lanes(&s, text + i + 64) |
                          set_lanes(&s, text + i + 96);

            if (__builtin_expect(lane_bits32(any) != 0, 0)) {
                break;
            }
        }
    } else {
        for (; len - i >= 128; i += 128) {
            Vec32i8 any = set_lanes(&s, text + i) | set_lanes(&s, text + i + 32) | set_lanes(&s, text + i + 64) |
                          set_lanes(&s, text + i + 96);

            if (__builtin_expect(lane_bits32(any) != 0, 0)) {
                break;
            }
        }
    }
```

This is 18 lines added and 5 removed by `git diff --numstat`, the budget exactly.

---

## Ordered Implementation Steps

1. **`lib/std/string/search.x86_64.cove`.** Replace lines 313-320 with the block of [Internal Structure](#internal-structure). Leave `set_lanes`, `lane_bits32`, the 64-byte loop and the rest of the file untouched. `find_any_avx2`'s doc comment ([lines 259-262](lib/std/string/search.x86_64.cove#L259)) stays: "128 bytes a step while nothing matches, then 64, then 32" is still true. Check: `git diff --numstat lib/std/string/search.x86_64.cove` prints at most `18 5`.
2. **`tests/std/source/string/search_test.cove`, `find_any_finds_a_byte_at_every_place` ([line 359](tests/std/source/string/search_test.cove#L359)).** Add `255, 256, 257, 300` to `lengths` (line 361). Change `static char text[200];    // 200: the longest length` (line 363) to 300, in the comment too. A match then lies in the second 128-byte step, and after two clean steps, for sets of 2 and 3 bytes and for one of 6, in every build. Check: `flock … cove test --filter search_test` passes in `tests/std`, in debug and with `--release --cflag -UNDEBUG --cflag -march=x86-64-v3 --cflag -mpclmul`.
3. **Set up the measurement.** Build the release cove (`flock $L make PROFILE=release` in the worktree), then steps 1 to 3 of [Addendum: Measurement Protocol](#addendum-measurement-protocol). The `base` copy of `lib/` comes from `e25d0d90` by `git archive`, so it does not matter that the edit is already made.
4. **Codegen check.** Protocol step 4, after protocol step 3 has built the copies. Both copies of the 128-byte loop must have the shape stated there, at both flag sets.
5. **Measure and judge.** Protocol steps 5 to 7. `base` and `new` run in the same session, alternating, never on different days.
6. **The other test runs.** The `tests/std` runs of [Verification](#verification), one at a time under the lock.
7. **`.agents/ssot/simd-in-std.md`.** Add the paragraph of [Documentation Impact](#documentation-impact) after the `std-bit-set` paragraph (line 33), with the figures of step 5.
8. **Check the documents' figures.** Run the grep of [Verification](#verification): no document other than the tables quotes the "find any" rows, and `docs/std/string.md:83` still reads true.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/string/search.x86_64.cove` |
| Modify | `tests/std/source/string/search_test.cove` |
| Modify | `.agents/ssot/simd-in-std.md` |

---

## Expected Behaviour

`find_any`'s answers do not change. All of these are unit-testable in `tests/std` and already covered, except the new lengths of the first case.

- A `;` at each place of texts of 1 to 300 bytes, among them 255, 256, 257 and 300, is found at that place by `Str::find_any` of `";,"`, `";,!"` and `";,!?{}"`; with no `;`, the answer is `NOT_FOUND`. For 300 bytes: places 0 to 127 stop the first 128-byte step, 128 to 255 the second, and 256 to 299 are found by the 32-byte and last steps.
- The random cases of `find_any_agrees_with_a_naive_search` (texts up to 300 bytes, sets of 2 to 6 bytes and one in seven up to 259) give the naive search's answer through `search::find_any`, `portable::find_any` and, on a processor with AVX2, `search::find_any_avx2`.
- `search::FLAGS_SSE42` and `search::has_sse42()` keep the values the test computes from the macros and the processor.

**Manual (step 5):** the three-byte row gets faster at both flag sets and the eight-byte row does not get slower, judged as protocol step 7 says.

---

## Verification

- `git diff --numstat e25d0d90 -- lib/` prints one line, `18	5	lib/std/string/search.x86_64.cove`, or fewer lines added.
- `flock … cove test` in `tests/std` passes in debug, `--release`, and `--release --cflag -UNDEBUG` with each of `-march=x86-64-v2`, `-march=x86-64-v3 -mpclmul`, `-march=x86-64-v4 -mvpclmulqdq -mavx512vpopcntdq`, `-DCOVE_STD_NO_RUNTIME_SIMD` and `-march=x86-64-v2 -mpclmul -DCOVE_STD_NO_RUNTIME_SIMD`. The x86-64-v3 and v4 runs take the AVX2 kernel as the flags' constant, the default runs ask the processor, and the `COVE_STD_NO_RUNTIME_SIMD` run takes the portable code. Run them one at a time under the lock, filtered to `search_test` and `string_test`; leave the full `make test` to the stack's final run.
- `cove test --release` in each `new` bench copy, at its flag set, passes: `text_test`'s same-answer tests compare `find_any` with strcspn, C++, memchr3, Rust's table and Zig.
- The codegen check of protocol step 4.
- The timing judgement of protocol step 7.
- `grep -rn -i 'find any\|find_any' docs/ README.md ROADMAP.md | grep -v '^docs/performance.md:[0-9]*:|'` lists only lines that name the function or its kernels (as at `e25d0d90`: `docs/from-c.md:194`, `docs/performance.md:541`, `542` and `590`, `docs/build.md`'s Instruction sets, `docs/std/string.md:83`, `94` and `187`, `docs/rationale.md:1513-1514`). None of them quotes a figure of the rows this plan changes, so none changes. `docs/std/string.md:83`'s "16 to 128 bytes a step" stays true.

---

## Documentation Impact

- **[.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md), Plan choices:** a paragraph after the `std-bit-set` paragraph:

    > Plan choices, not the user's and open to change (plan `std-find-any-speed`, 2026-12-09, planned on the user's decision of that day from the study of the rows where std trails): `find_any_avx2`'s 128-byte loop is written twice, under `if (s.few)` and `else`, so that a step takes one taken branch, as clang does not move `set_lanes`' test of `s.few` out of the loop; both copies test the four masks' OR by `lane_bits32`, a `vpmovmskb`, exact since every lane is 0 or all ones, where `any != 0` compiled to a shift first; three bytes keep the 128-byte step, since memchr3's 64 measured no clearer gain. Measured <figures of protocol step 6: the three-byte and eight-byte rows, before and after, at both flag sets, with the date and the machine>.

- No change to the spec, the tour, `docs/from-c.md`, `docs/rationale.md`, the README, `docs/std/string.md` or `docs/build.md`: no rule, signature, kernel choice or documented step size moves.
- **[docs/performance.md](docs/performance.md):** no change. Its tables are one run, refreshed whole at the end of the stack.
- The ssot index line for SIMD in std ([.agents/ssot/README.md](.agents/ssot/README.md)) does not change: its key points stay true.

---

## Potential Challenges

- **clang does not fold `s.few` in a copy.** If protocol step 4 finds the `cmp $0x3` test of the set's size left inside a copy of the loop, stop and report it with the disassembly. Do not add a helper or an attribute to force it; the measured form is the one above.
- **Layout noise.** A loop's address alone moved a row by up to 8% in the study. Protocol step 7's aligned-loop build is the control for that; judge by it as well as by the two flag sets.
- **Other planners on the machine.** Every build and timing runs under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`, one at a time. Never run `make test` or the full `make bench-compare`. To wait, wait on a PID or on a file, never on `pgrep -f` in a loop, which matches its own shell.

---

## Critical Files

- [lib/std/string/search.x86_64.cove:177-348](lib/std/string/search.x86_64.cove#L177): `_ByteSet`, `set_lanes`, `lane_bits32`, `set_mask16` and `find_any_avx2`, the precedent and the subject.
- [tests/std/source/string/search_test.cove:256-400](tests/std/source/string/search_test.cove#L256): `anys_agree` and the `find_any` tests.
- [bench/compare/source/text_test.cove:174-241](bench/compare/source/text_test.cove#L174): the two "find any" benchmarks.
- [bench/compare/run.py:169-191](bench/compare/run.py#L169): `build_foreign`, which the protocol calls for one flag set.
- [docs/performance.md:560-606](docs/performance.md#L560): how bench/compare measures.
- [.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md): the run-time selection rules and the `std-string-additions` plan choices for `find_any`.

---

## Non-Goals

- **The other gaps of the study.** `parse_digits`, `Arena::copy_str`, the map walk, `write_digits`, FileWriter and `rehash` have plans or decisions of their own.
- **`find_pair_avx2`'s and `rfind_pair_avx2`'s `(e0 | e1) != 0` tests** ([lines 108](lib/std/string/search.x86_64.cove#L108) and [151](lib/std/string/search.x86_64.cove#L151)). Their rows are not behind, and the study did not measure them.
- **The 64-byte, 32-byte and last steps of `find_any_avx2`.** They run at most a few times per call.
- **Loop alignment as a build default.** The study measured it moving rows either way; the protocol uses it only as a control.
- **New rows in `docs/performance.md`.** One full refresh at the end of the stack.

---

## Addendum: Measurement Protocol

The study measured gains below 7% as within code-layout noise, up to 8% from a loop's address alone. So one run of one build cannot confirm this change. The protocol compares `base` (std at `e25d0d90`) with `new` (the worktree's std) in three builds whose layouts differ: default flags, `x86-64-v3`, and default flags with every loop aligned to 64 bytes. Each build is run three times, alternating the variants. The machine is shared, so every command that builds or times runs under the lock.

Names used below:

```sh
W=/home/jika/cpp/covelang/.worktrees/std-find-any-speed     # the worktree
S=<a scratch directory of your own>
L=/tmp/claude-1000/s/900594461387/scratchpad/heavy.lock
COVE=$W/build/release/cove                                  # built by flock $L make PROFILE=release in $W
V3="--cflag -march=x86-64-v3 --cflag -mpclmul"
```

1. **The two copies of std.** `mkdir -p $S/base && git -C $W archive e25d0d90 lib | tar -x -C $S/base`. `base` runs with `COVE_HOME=$S/base/lib`, `new` with `COVE_HOME=$W/lib`.
2. **The foreign archives, once per flag set.** In `$W/bench/compare`, for `set` in `default` and `x86-64-v3`:

    ```sh
    flock $L python3 -c "import run; s = {f.name: f for f in run.flag_sets()[0]}['$set']; run.build_foreign(s, '/usr/lib/llvm-20/bin/clang++')"
    cp -r build/foreign $S/foreign-$set
    ```

    `ZIG` names the Zig 0.17.1 binary if it is not on `PATH`, as for `make bench-compare`.
3. **Six project copies.** For `v` in `base` and `new` and `b` in `default`, `v3` and `al64`: copy `$W/bench/compare/source` to `$S/proj-$v-$b/source` and write its `cove.project`. All three name `-L$S/foreign-default` in `[build]`'s `ldflags`, except `v3`, which names `-L$S/foreign-x86-64-v3`. `al64` adds the study's aligned-loop profile:

    ```toml
    [profile.release]
    cflags = ["-O2", "-falign-loops=64"]
    ldflags = ["-O2", "-Wl,-plugin-opt=-align-loops=64"]
    ```

    Then, in each copy, `flock $L $COVE test --release` with its `COVE_HOME` (and `$V3` in the `v3` copies) must pass, which builds the copy once and runs the same-answer tests.
4. **Codegen check, `base` and `new`.** In each `default` and `v3` copy, disassemble `build/release-test/compare` with `objdump -d --no-show-raw-insn`. The kernel is `std__string__search__find_any_avx2` at default flags and is inlined into `std__string__search__find_any` with `x86-64-v3`; if LTO placed it elsewhere, find it by its loops. A 128-byte loop ends in `sub $0xffffffffffffff80,%rcx` (the index plus 128), `add $0xffffffffffffff80,…` (the bytes left), `cmp $0x7f,…` and a `ja` back to its start. A scratch build of a program calling `find_any` with run-time sets and lengths, made for this plan, showed these shapes (2026-12-09, the worktree's release cove):

    | | `base` | `new` |
    | --- | --- | --- |
    | 128-byte loops | one, shared by both kinds of set | two |
    | at the loop's start | `cmp $0x3,%rdx; ja` to the table code, taken for 4 bytes or more | nothing but loads |
    | three-byte path | `jmp` from its body to the shared tail, taken every step | falls through to its own tail |
    | before `vpmovmskb` | `vpsllw $0x7` | nothing |
    | instructions per step | not counted | 34 for three bytes, 54 for the table |

    The `new` loops must have the `new` column's shape at both flag sets: per step, `vpmovmskb`, `test`, a `jne` out of the loop that is not taken while nothing matches, then the index update and the `ja` back, with no `cmp $0x3` and no `jmp` inside. Record the loops' instruction counts in `## Implementation Notes`.
5. **Runs.** Three rounds. In each round, for `b` in `default`, `v3` and `al64`, run `base`, then `new`:

    ```sh
    (cd $S/proj-$v-$b && COVE_HOME=<its std> flock $L $COVE test --bench --filter text_test::finds_any_of_ <$V3 for v3>) > $S/out/$v-$b-$round.txt
    ```

    That is 18 runs, a few seconds each once every copy is built. Each prints std's time in four pairs for each of the two rows ("find any of \"xyz\" 64 KiB" and "find any of 8 bytes 64 KiB") and the contenders' times.
6. **Tabulate.** For each build, variant and row, take std's 12 figures (four pairs, three runs): their median and range, and the memchr3 ratio's range. Keep the files of `$S/out` until the plan is done.
7. **Judge.** The change is confirmed when all of these hold:

    - Three-byte row, in each of `default`, `v3` and `al64`: the `new` median is at least 3% below the `base` median, and the highest of `new`'s three per-run medians is below the lowest of `base`'s.
    - Eight-byte row, in each build: the `new` median is at most 2% above the `base` median.
    - The codegen check of step 4 holds.

    If the three-byte row fails in one build only, run three more rounds of that build and judge again. If it still fails, or if the eight-byte row gets slower, keep the change uncommitted, write the figures and the disassembly into `## Implementation Notes`, and put the result to the user as a question. Do not tune the code to pass.

The study's figures, for comparison (one to three runs each, Ryzen 9 7900, 2026-12-09, at commit 5f60820b, whose search code is `e25d0d90`'s): three bytes at default 701 to 720 ns before and 649 to 684 after (memchr3 658, ratio 0.973); with `x86-64-v3` 692 to 696 before and 657 to 670 after (memchr3 635, ratio 0.971 and 0.982); eight bytes 1,343 to 1,427 ns before and 1,354 to 1,365 after.

---

## Notes

[^unswitch-shape]: The study read the kernel's disassembly in the bench binary at 5f60820b. Each 128-byte step ran `cmp r8,3; ja`, the inlined `set_lanes`' test of `s.few` (clang compares the set's size with 3 again rather than load the field), then a taken `jmp` back to the loop's tail: two taken branches a step. memchr3's loop takes one. Clang's own loop unswitching did not move the test in this function. Writing the loop under `if (s.few)` by hand needs no compiler option, and the study measured this exact form. A `static inline` helper holding the loop, called once per kind of set, was considered: it relies on the same folding of `s.few` after inlining, costs a doc comment and a signature more than the second copy, and was not measured.

[^other-steps]: After the 128-byte loop stops, the 64-byte loop runs at most twice before it returns or falls through, then at most one 32-byte step and one last step. On the benchmark's 64 KiB with no match they read nothing, since 65,536 bytes are a whole number of 128-byte steps. Unswitching them would add about 20 lines for no measured gain.

[^lane-bits-exact]: `set_lanes` returns lane-equality masks, `(v <= x) & (v >= x)` and `(kept <= bit) & (kept >= bit)`, whose lanes are 0 or -1 (spec 7.11), and an OR of such masks keeps that property. `vpmovmskb` takes bit 7 of each byte, which is set exactly where the lane is -1, so `lane_bits32(any) != 0` and `any != 0` agree on every input. `any != 0` lowers to an OR of the 32 lanes' tests (plan `vector-equality-reduction`), which clang compiled to `vpsllw ymm,7` and then `vpmovmskb`, one instruction more a step.

[^step-64]: The study's variant `lib-fa` stepped 64 bytes in the three-byte loop, as memchr3 does: 654 to 657 ns at default (0.962 and 0.986 against memchr3), no clear gain over the unswitched 128-byte loop's 649 to 684. Keeping one step size for both kinds of set keeps the two copies identical.

---

## Implementation Notes

- **Size.** `git diff --numstat e25d0d90 -- lib/` gives `18 5 lib/std/string/search.x86_64.cove`, the budget
  exactly; the test changes 2 lines, the ssot adds one paragraph. The code is the block of Internal Structure as written.
- **Test first.** The four new lengths of `find_any_finds_a_byte_at_every_place` pin behaviour that does not change, so
  the extended test passed before the kernel's edit (debug, and `--release --cflag -UNDEBUG` with x86-64-v3) as after;
  it guards the edit rather than failing first.
- **Setup the protocol did not name.** The bench copies need simdutf: each ran with the worktree's
  `build/simdutf/lib/pkgconfig` first on `PKG_CONFIG_PATH`. Zig 0.17.1 was `ZIG=/opt/zig/build/stage3/bin/zig`.
  `tests/std`'s runs were filtered as `--filter string::` (the seven tests of `string::search_test`) and
  `--filter string_test::`, since one `--filter` takes one text.
- **Codegen check (protocol step 4),** in each copy's `build/release-test/compare`. At default flags the kernel is
  `std__string__search__find_any_avx2`; with `x86-64-v3` it is inlined into `text_test__std_find_any`. `base` has one
  128-byte loop, 84 instructions in its body at default and 86 with `x86-64-v3`, both kinds of set's paths
  together (a step runs only one of them), starting with `cmp $0x3,%r8; ja` to the table
  code, a `jmp` from the three-byte body to the shared tail and `vpsllw $0x7` before `vpmovmskb`. `new` has two loops at
  both flag sets, each with only `jne` (out, not taken while nothing matches) and `ja` (back), no `cmp $0x3`, no `jmp`,
  no `vpsllw`: 34 instructions a step for three bytes at both flag sets, 54 for the table at default and 55 with
  `x86-64-v3`, where clang rematerialises one constant by a `vpbroadcastb` inside the loop.
- **Timings (protocol steps 5 to 7),** 2026-12-09, Ryzen 9 7900, release cove of this worktree (clang 20), three rounds
  alternating `base` and `new` per build, 12 figures each (median, range, per-run medians; memchr3's ratio is its time
  over std's):

    | build | row | `base` | `new` | change |
    | --- | --- | --- | --- | --- |
    | default | "xyz" | 707.8 (698.8-721.7; 701.9 706.3 714.2), memchr3 0.907-0.913 | 669.1 (663.5-688.4; 665.5 671.3 676.0), memchr3 0.960-0.983 | -5.5% |
    | default | 8 bytes | 1339.7 (1327.0-1381.2) | 1338.0 (1316.0-1479.5) | -0.1% |
    | v3 | "xyz" | 700.3 (694.3-710.1; 708.0 696.0 699.1), memchr3 0.914-0.935 | 661.9 (657.8-673.2; 660.3 664.4 661.7), memchr3 0.965-0.969 | -5.5% |
    | v3 | 8 bytes | 1356.8 (1346.5-1382.9) | 1314.5 (1295.7-1331.8) | -3.1% |
    | al64 | "xyz" | 713.2 (700.7-727.4; 702.8 717.5 712.2), memchr3 0.895-0.920 | 671.2 (664.2-685.0; 669.5 675.2 671.0), memchr3 0.966-0.973 | -5.9% |
    | al64 | 8 bytes | 1342.3 (1326.4-1368.7) | 1333.3 (1319.9-1377.6) | -0.7% |

    Every judgement of step 7 holds: the three-byte median falls 5.5 to 5.9% in each build and `new`'s highest per-run
    median lies below `base`'s lowest in each; the eight-byte median does not rise in any build. One default `new` run's
    eight-byte figures (median 1414.6) were high, against 1327.9 and 1325.4 in the other two, which the machine's other
    work explains; the median of 12 is unmoved. The change was committed after this judgement.
- **Documents (step 8).** The grep lists, besides the lines the plan names, `docs/build.md:816`, `828`, `829`, `849`,
  `859` and `862` and `ROADMAP.md:57`; none quotes a figure of these rows. `docs/std/string.md:83` and
  `docs/build.md:826` ("32 to 128 bytes a step") stay true. `docs/performance.md`'s "find any" rows (259-266, 496-503)
  will read slow until the stack's refresh, as the plan says.
- **Test runs (step 6).** `string::search_test` (7 tests) and `string_test` (53) pass in debug, `--release`, and
  `--release --cflag -UNDEBUG` with each of `-march=x86-64-v2`, `-march=x86-64-v3 -mpclmul`,
  `-march=x86-64-v4 -mvpclmulqdq -mavx512vpopcntdq`, `-DCOVE_STD_NO_RUNTIME_SIMD` and
  `-march=x86-64-v2 -mpclmul -DCOVE_STD_NO_RUNTIME_SIMD`, skipping none; `cove test --release` passes in all six bench
  copies (35 tests each). As the plan's Verification says, the full `make test` is left to the stack's final run.
- **Audit.** One round, no BLOCKING finding. Of its advisories, the first, that `base`'s 84 and 86 counted both paths
  of the shared loop rather than one step, is fixed in the codegen bullet above, a wording change to these notes only;
  the others (the aligned-loop eight-byte figure left out of the ssot paragraph, as the plan's template asks only for
  both flag sets; the `vpbroadcastb` in the v3 table loop; the 64-byte loop's own test of `s.few`, a non-goal) need no
  change.
