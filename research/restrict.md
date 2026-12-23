# Where std would gain from `restrict`

Date: 2026-12-23. Scope: which of std's functions would run faster if their pointer parameters were `restrict`. Today
Cove passes `restrict` through when the source writes it, and adds it nowhere itself. `lib/std` writes it nowhere.

The benchmark programs and the copies of std they used were in the session's scratchpad,
`/tmp/claude-1000/s/907780015681/scratchpad/`, which a reboot clears. Their figures are quoted here.

## Summary

- **No std function measured faster with `restrict`.** Every candidate that a scan of the optimizer's reports
  pointed to was tried. Each ran the same instructions within 0.5%, and its time stayed within the noise.
- **Clang honours `restrict` only on function parameters.** On a local variable or a struct member it changes
  nothing. A `Slice<T>` parameter's pointer is a struct member, so it can never carry the fact. Copying `self._words`
  into a `restrict` local gains nothing either.
- **Cove cannot spell `restrict` on `self`.** The pattern the scan found most often is a method whose loop reloads
  `self`'s fields after a byte store or a `memcpy`. That would need `restrict` on `self`. Patched into the generated
  C of `Builder::printf`, it changed the code but not the instructions run.
- **std already removes the reloads that matter, by hand.** `_partition`, `_partition_stable` and `BitSet`'s set
  operations copy what the loop reads into locals, with comments saying why. That fix needs no contract.
- **The one clear effect is mixed.** `restrict` lets clang drop the overlap check of a vectorized loop. On
  `BitSet`'s word-wise OR, that saves about 1 cycle per call on 1 or 2 words. It costs 1.7 cycles more on 4 words,
  and nothing changes from 16 words on.
- **Recommendation: leave std without `restrict`.** It would add an unchecked contract to each function it touches,
  and undefined behaviour where a caller breaks it, for no measured gain.

### The measurements

Release profile (`-O2`, LTO), clang 20.1.2, AMD Ryzen 9 7900 under WSL 2, pinned to one core. Instructions and
cycles are user-mode counts from `perf stat -r 15`. The control sort's code is identical in both builds, and its
cycles moved by up to 1.9% between them. That is the noise floor.

| Work | Instructions, plain | Instructions, `restrict` | Change | Cycles (millions), plain / `restrict`, three runs |
| --- | --- | --- | --- | --- |
| `sort<int>`, 100,000, ×41 (control) | 798,612,043 | 798,611,805 | 0 | 201.1 / 197.5, 201.0 / 200.0, 195.4 / 199.1 |
| `sort_stable<int>`, 100,000, ×41 | 759,777,260 | 756,884,312 | −0.38% | 260.5 / 259.7 |
| `sort_stable`, 16-byte records, ×41 | 1,054,313,845 | 1,054,313,603 | 0 | 390.5 / 378.3, 385.4 / 390.0, 393.1 / 398.7 |
| `sort_stable`, 32-byte records, ×41 | 1,248,150,517 | 1,243,129,816 | −0.40% | 567.8 / 583.8, 575.6 / 600.4, 585.9 / 591.0 |
| `sort_stable<int>`, 30, ×2000, ×41 | 139,808,642 | 139,152,668 | −0.47% | 69.4 / 68.1 |
| `length_f`, `affine_f`, `length_d`, `affine_d` | the same machine code | | 0 | within noise |
| `Builder::printf`, ×2,000,000 | 2,166,466,675 | 2,166,466,698 | 0 | 381.2 / 378.8 |

The 32-byte stable sort was 1 to 4% slower with `restrict` in all three runs. Its instructions fell, so this is
probably a shift in code layout, not more work.

## 1. Method

1. **Find the loops that aliasing could hold back.** The scan built std's tests in the release profile. It then
   compiled every generated C file again with clang's reports of missed optimizations:
   `-Rpass-missed=licm -Rpass-analysis=loop-vectorize -Rpass=loop-vectorize`. Three reports can mean aliasing:
    - "failed to move load with loop-invariant address because the loop may invalidate its value": 4,842 reports.
    - "loop not vectorized: unsafe dependent memory operations": 49.
    - "loop not vectorized: cannot identify array bounds": 110.

    An inline function repeats in every file that uses it. One report per std source line leaves 117, in 80 functions.
2. **Sort them by cause.** Each function was read to see whether `restrict` could remove the cause (section 2).
3. **Measure what was left.** A copy of `lib/std` got `restrict` on the candidates, and `COVE_HOME` pointed the
   compiler at it. The same benchmark was built against both copies. Time alone could not tell them apart: the
   identical control sort moved 8 to 50% between runs. So the figures are counts of instructions and cycles.
4. **Check what clang honours.** A C file compared `restrict` on parameters, on locals and on struct members
   (section 3).

## 2. The candidates by cause

| Cause | Where | Can `restrict` help? |
| --- | --- | --- |
| A loop that calls a function clang does not inline | `io`, `net`, `fs`, `os`, `thread`, `test`, `bench`, `time`, `path`, `text::utf8::validate`, `hash::_fold_long` | No: the call may change anything, and a system call or a target file's kernel costs far more than the reload |
| A real dependence, not possible overlap | `string::search::find_any` (bits set at indexes the data picks); `fmt::exact_bits`, a `gnu::cold` path of float parsing, whose loops are a carry chain and a shift within one array | No. `big_mul_add` also reloads `b.len` after each limb store, as both are `uint64_t`, but only on that cold path |
| Copies between two buffers that never overlap | `sort`'s stable routines: `_bidirectional_merge`, `_sort4_stable`, `_sort8_stable`, `_insert_from`, `_merge_runs`, `_partition_stable`, `_small_sort_stable`, `_driftsort`, `_quicksort_stable` | Legal; measured in 4.1 |
| Whole-array functions whose contract forbids overlap | `math::arrays::length_f`, `length_d`, `affine_f`, `affine_d` | Legal; measured in 4.2 |
| Whole-array functions that allow `out == in` | `math::arrays::normalize_f`, `normalize_d`, `transform_f`, `transform_d` | No: `restrict` would make the documented in-place call undefined |
| A method's loop reloading `self`'s fields after a byte store or a `memcpy` | `Builder::printf`, `map`'s `rehash`, `ordered`'s `grow` and `rebalance`, `fmt`'s big-number steps | Only on `self`, which Cove cannot spell; measured in 4.3 |
| A vectorized loop behind a runtime overlap check | `BitSet`'s `union_with`, `intersect_with`, `difference_with`, `deque`, `text::utf8::scan`, `string::search` | Removes the check; measured in 4.4 |
| `sort::heapsort`, `_quicksort` and `Heap::sort` | the unstable sort | No: `_merge_halves` merges through a stack buffer, which clang already knows is separate, and `_partition` copies the pivot into a local |

The scan covers what std's tests instantiate, on baseline x86-64. A generic instance the tests do not create was not
compiled, and neither were the AArch64 and RISC-V target files.

## 3. Where clang honours `restrict`

One loop, `w[k] |= o[k]`, compiled four ways by clang 20 at `-O2`:

| How the pointers arrive | Instructions in the function | Overlap check |
| --- | --- | --- |
| Two `restrict` parameters | 27 | none |
| Two plain parameters | 55 | yes |
| Plain struct fields, copied into `restrict` locals | 58 | yes |
| `restrict` members of structs passed by value | 55 | yes |

Only a parameter becomes LLVM's `noalias`. On a local or a member, clang drops the qualifier. For std that rules out
three idioms:

- A `Slice<T>` parameter: its pointer is a member of a struct passed by value.
- `uint64_t *restrict w = self._words;`, the form `BitSet` would need.
- A `restrict` field in `Str`, `String`, `List` or `Builder`.

A function inlined into its caller keeps its parameters' facts as scoped metadata. Those facts end where the inlined
body ends, so a short method inlined into a caller's loop gives that loop nothing.

## 4. The measurements

### 4.1 The stable sort

`restrict` went on the `src`, `dst`, `tmp`, `v`, `data` and `scratch` parameters of eleven stable-sort routines. Their
documentation already says the buffers never overlap, so no contract changed. Five of the 21 sort symbols in the
binary changed size, by 1 to 8%. `_driftsort` itself did not change.

The summary's table has the counts. Instructions fell by at most 0.47%. Cycles stayed within noise, except that the
32-byte records were slower in all three runs.

The reason is the processor. Each merge step loads, compares and stores one element. Without `restrict`, the compiler
must keep each load after the store before it. A Zen 4 core predicts that the two do not overlap and runs the load
early anyway. Out-of-order hardware does at run time what `restrict` would let the compiler do in advance.

### 4.2 The whole-array math functions

`length_f`, `length_d`, `affine_f` and `affine_d` already document that their output overlaps no input, so
`restrict` adds no new promise. With it, all four AVX2 forms compile to the same machine code, byte for byte. Their
loops move whole blocks with `memcpy` and shuffles, and no load waits on an earlier store. Nothing is left to reorder.

### 4.3 `restrict` on `self`

Cove has no syntax for it, so the test patched the generated C. `std__string__Builder__printf__va__` got
`struct std__string__Builder *restrict self`, and the whole program was compiled again with cove's flags
(`-std=c2x -D_DEFAULT_SOURCE -flto=auto -DNDEBUG -O2`). The function grew from 2,912 to 2,948 bytes, with different
register choices. The instructions run stayed the same, and the cycles fell 0.6%, within noise.

`printf` reloads `self._len`, `self._cap` and `self._error` once per piece of the format, not once per byte. A byte
loop, the literal run, ends at `%` or the end, so the vectorizer skips it with or without `restrict`.

`map`'s `rehash` reloads `self.cap`, `self.ctrl` and `self.slots` per entry. Each entry also costs a hash, a probe and
a `memcpy`, so three loads from L1 are noise. `rehash` runs once per doubling.

### 4.4 The overlap check of `BitSet`'s word loops

The loop of `union_with`, as a C function called 400 million / (n + 8) times, with and without `restrict`:

| Words | Cycles per call, plain | Cycles per call, `restrict` | Change |
| --- | --- | --- | --- |
| 1 | 6.28 | 5.06 | −19% |
| 2 | 7.21 | 6.22 | −14% |
| 4 | 8.51 | 10.20 | +20% |
| 16 | 12.42 | 12.57 | +1% |
| 64 | 40.77 | 40.44 | −1% |
| 1,024 | 655.9 | 657.3 | 0 |

The check costs about one cycle, which shows only on sets of one or two words. On four words, `restrict` changes which
vector path runs, and it is slower. Even where it helps, std could get it only through a helper function with
`restrict` parameters, since `self` and locals cannot carry it (section 3). It would also change the contract:
`a.union_with(&a)` is valid today, and with `restrict` it would be undefined.

## 5. What `restrict` would cost std

- **An unchecked contract.** A caller who breaks it gets undefined behaviour. Cove cannot check it, and neither can
  the sanitizers std's tests run under. That goes against the rule that Cove's answers are exact or say they cannot
  tell.
- **Contracts that exist today would break.** `normalize_f` and `transform_f` allow `out == in`, and
  `BitSet::union_with` accepts the set itself.
- **The doc comments would have to state it** in every function that takes it, as `docs/conventions.md` requires of a
  declaration's facts.

## 6. Recommendation

1. **Do not add `restrict` to std.** No candidate measured faster, and the one effect (4.4) is about one cycle, in both
   directions.
2. **Keep the locals idiom.** Where a store could change something a loop reads, copy it into a local before the loop,
   as `_partition` and `BitSet` do. It costs no contract, and clang sees through it.
3. **Do not make Cove add `restrict` itself.** Cove cannot prove two pointers apart, and on modern cores the gain is
   gone even where it can be proved.
4. **Look again only for a new kernel** whose loop clang vectorizes behind an overlap check, and whose calls are
   mostly very short. Measure it first.

## 7. Questions for the user

1. Should `.agents/ssot/` record "std does not use `restrict`; copy into locals instead", so that later work does not
   repeat this research?
2. Should `docs/conventions.md` describe the locals idiom? Today only comments in `sort.cove` and `bitset.cove` explain
   it.

## 8. Not measured

- `-O3` and `x86-64-v3`. `make bench-compare` uses both, the release profile neither. Wider vectors make an overlap
  check rarer per element, not more costly.
- AArch64 and RISC-V. Their cores also predict memory dependences. QEMU gives no timing, so the targets would need
  real hardware.
- gcc. Cove compiles only with clang.
- Generic instances that std's tests do not create, such as a stable sort of a type larger than 32 bytes.
