# Hashing

`std::hash`: the trait `Hash` with a seed, one folded multiply for integer and pointer keys, rapidhash V3 for bytes, SipHash-1-3 for untrusted keys; zlib's CRC-32 in the leaf `std::hash::crc32`; outputs checked against the references.

## Decisions

Hashing (user decisions, 2026-11-26, ROADMAP.md's tier 1 row): rapidhash for byte strings, one folded multiply for integer and pointer keys, as foldhash does, SipHash-1-3 for keys from untrusted input, and CRC32 by slice-by-8 tables, with carry-less-multiply folding left to the SIMD pass; the 128-bit multiply is written with the built-in `uint128_t` (spec 7.10); zero cost, each function's cost stated; no SIMD before the SIMD pass over tier 1, whose CRC32 module is a leaf under `std::hash` with a `portable` submodule and the same signature; 64-bit targets only; std's naming and doc-comment rules, Cove-native tests in `tests/std/source/`; hash outputs checked against the references' published vectors. rapidhash publishes none, so it is checked against the outputs of the reference header at a pinned commit, and its MIT notice is kept as a `//` comment above the port in `lib/std/hash.cove` (user decisions, 2026-12-04).

## Plan choices

Plan choices, not the user's and open to change (plan `std-hash`): the trait is `uint64_t hash(uint64_t seed) const`, the container owning and passing the seed, 0 when it has none; `std::hash` holds the trait, its impls (`Str` and `String` included, which the orphan rule allows in the trait's module), `folded_multiply`, `word`, `rapidhash`, `SipKey` and `siphash13`, and `std::hash::crc32` holds `update` alone, so a program that only checksums holds no `std::string`; pointers have impls for `void *` and `const void *` only, as `std::test`'s `Show` does; `word` xors `FOLD_LOW` into the low operand and multiplies by `FOLD_HIGH`, rapidhash's first two secrets, and a 128-bit key folds its halves with both, so no natural key class hashes to 0; rapidhash's full V3 variant, not Micro or Nano, its unrolled lanes and tail steps written as loops; only the three published algorithms' outputs are stable, a `Hash` impl's may change between versions; bytes are read little-endian by shifts on every target, two fixed-width helpers that clang compiles to one load each; `crc32::update(crc, data, size)` in zlib's argument order and chaining, as `rapidhash` and `siphash13` keep their references' orders; the CRC-32 tables are a 274-line literal that the test recomputes bit by bit.

## Known gaps

- Pointer keys other than `void *` and `const void *` need a one-line impl each, since Cove has no impl over every pointer type (spec 8.6 allows generic impls on generic structs only); a map keyed by one without it is the bound error. A direct call `p.hash(seed)` on such a pointer is no error: method lookup finds no impl at the pointer's level and auto-derefs (spec 3.4), so it hashes the pointee, a `char *`'s first byte; the `void *` impl's doc comment and `docs/std/hash.md` say so. Making it a diagnostic would change auto-deref, a decided area, and is the user's decision.
- Enum keys: an impl cannot attach to an enum (spec 3.8), so an enum key is hashed through its integer type.
