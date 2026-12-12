# Hashing and checksums

**Why.** `std::hash`'s trait `Hash` has one `inline` method, so a monomorphized map's copy calls its key type's hash, and can inline it. An integer or pointer hashes with one folded multiply. That is the cheapest hash whose low and high bits are both well mixed, as a Swiss table's bucket and tag need.

`Str` keys take foldhash's string hash: one folded multiply up to 16 bytes, and its long path above. It hashed faster than rapidhash at every length measured, 17 to 65,536 bytes. `hash::rapidhash` stays for stored hashes, since its outputs are published. SipHash, which resists keys chosen to collide, is opt-in through the key type, since it costs every lookup.

`crc32::update`'s portable code braids three lanes of 8-byte words, each through its own chain of table loads, where slice-by-8 had one chain. That made it 2.1 times as fast as slice-by-8 at 1 KiB and above, in plan `std-crc32-speed`'s measurements (2026-12-05, Ryzen 9 7900). On x86-64 it folds with carry-less multiplies 512, 256 or 128 bits wide, the widest the processor runs. It asks the processor at each call, unless the build's flags fix the fold. No `-march=x86-64-vN` level enables even PCLMULQDQ, so with compile-time choice alone a default build would run the tables. On AArch64 it runs the CRC32 instructions when the flags enable them.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| a checksum of 4 KiB | 71.69 ns | crc32fast: 89.09 | [How std compares](../performance.md#results), default flags, each pair together |
| a checksum of 4 KiB | 71.36 ns | libdeflate: 256.76 | the same |

The portable braid took 743.72 ns in std's `checksums_4_kib` benchmark (2026-12-06, Ryzen 9 7900).

**Cost.** An integer's or pointer's hash is two XORs and a folded multiply. A `Str`'s hash is inline, with one multiply, a shift and an XOR up to 16 bytes, and a call above. `rapidhash` is inline with two multiplies up to 16 bytes under a constant seed, and a call above with one more multiply per 16 bytes. `crc32::update` is a call, with 24 table loads in three chains per 24 bytes and 16 KiB of tables. On x86-64 its fold runs two carry-less multiply instructions per register of the fold's width. Choosing the fold at run time adds two costs, which a build whose flags enable VPCLMULQDQ and AVX-512 does not pay, nor one that defines `COVE_STD_NO_RUNTIME_SIMD`, which runs the fold its flags enable:

- a test of the processor's features per call, about 0.4 ns below 64 bytes and nothing measurable above, in plan `std-crc32-speed`'s measurements (2026-12-05, Ryzen 9 7900);
- libgcc's `__cpu_indicator_init`, 4.3 KiB of code that runs up to 13 `CPUID` or `XGETBV` instructions once at startup.

**Not chosen.**

- SipHash as the default hash, as Rust has it: every lookup would pay for resistance to chosen keys that most maps do not need.
- rapidhash for `Str` keys: two multiplies in a chain up to 16 bytes where foldhash has one, and slower above at every length measured. It spreads keys that differ only in their last bytes as well as the chosen hash does with its last xor-shift (plan `std-short-str-hash`, 2026-12-09).
- foldhash's one multiply without a last step: keys that differ only in their last bytes, such as `user_0001` to `user_9999`, crowded into few groups for some prefixes. A lookup took up to 78% longer.
- A second multiply to spread such keys: what the plan saves. `h ^ h >> 48` spreads them for a shift and an XOR.
- The identity hash for integers, as C++'s `std::hash<int>` is: a Swiss table takes its bucket from the low bits and its tag from the top bits. Consecutive integers would share tags in consecutive buckets.
- CRC-32 inside `std::hash` itself: it has target files, so a leaf of its own, `std::hash::crc32`, keeps them small. A program that only checksums holds no `std::string`.
- Slice-by-16 for CRC-32's portable code, crc32fast's fallback: 16 KiB of tables like the braid, and 1.7 times as slow at 4 KiB in plan `std-crc32-speed`'s measurements (2026-12-05, Ryzen 9 7900).
- A function pointer to CRC-32's fold, set at the first call: no faster than the test per call from 32 bytes up, and a mutable global.
- An `ifunc` resolver for CRC-32's fold: the attribute's string is not mangled, so the resolver would need an `[[export]]` name, a global C name in every program that imports the leaf. Every call would go through the PLT, and musl has no `ifunc`.
