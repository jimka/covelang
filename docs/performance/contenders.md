# Contenders

| Contender | Version | Where its code comes from | Chooses instructions at run time |
| --- | --- | --- | --- |
| glibc's `qsort`, `snprintf`, `strtoll`, `strtod`, `memmem`, `gmtime_r`, `sscanf` and `timegm` | glibc 2.39 | precompiled library | no: one implementation each, none an IFUNC |
| glibc's `strcspn` | glibc 2.39 | precompiled library | yes: an IFUNC, here its SSE4.2 version, `pcmpistri` over 16 bytes a step |
| glibc's `fwrite`, `fputs`, `fputc` and `fprintf` over a stream with a 64 KiB `setvbuf` buffer | glibc 2.39 | precompiled library | their copies into the buffer call `memcpy`, which glibc picks at run time, as it does for std's `FileWriter` |
| glibc's `pthread_mutex_lock`, `pthread_mutex_unlock`, `pthread_create` and `pthread_join` | glibc 2.39 | precompiled library | no |
| zlib's `crc32` | zlib 1.3 | precompiled library | no: a table, with no PCLMULQDQ code in Ubuntu's `libz.so.1.3` |
| `libdeflate_crc32` | libdeflate 1.19 | precompiled library | yes: PCLMULQDQ, or VPCLMULQDQ on 128-bit registers; Ubuntu's `libdeflate.so.0` has no wider code |
| `rapidhash_withSeed` | `rapidhash.h` at commit `1ae7842f` | header compiled as C by cove's build, with the run's flags | no |
| a bump allocator, an offset and a capacity over one `malloc` of 1 MiB | `bench/compare/source/bump.h` | header compiled as C by cove's build, with the run's flags | no |
| a ring buffer, the classic power-of-two ring with head and tail counters, grown by `realloc` | `bench/compare/source/c_ring.h` | header compiled as C by cove's build, with the run's flags | no |
| PCG64 DXSM, NumPy's `PCG64DXSM`, seeded by SplitMix64 | `bench/compare/source/c_pcg.h` | header compiled as C by cove's build, with the run's flags | no |
| cglm's `glm_mat4_mul`, `glm_mat4_inv`, `glm_quat_mul`, `glm_vec3_normalize_to`, `glm_lookat_rh`, `glm_perspective_rh_zo` and the rest of the math works, with `glm_mat4_mulv3`, `glm_mat3_mulv` and `glm_scale` in the whole-array works | cglm 0.9.6 | C headers compiled by cove's build, with the run's flags; `float` only | no: SSE2, AVX with the flags, as its headers choose at compile time |
| `std::sort`, `std::stable_sort`, `std::unordered_map`, `std::hash`, `std::string_view::find`, `rfind` and `find_first_of`, `std::string` with `std::to_string`, `std::pmr::monotonic_buffer_resource` over a 1 MiB buffer, `std::vector` with `insert` and `erase`, `std::priority_queue` by `std::greater` or a `>` on the key over a reserved `std::vector`, `std::deque`, `std::map` with `find` and `lower_bound`, `std::mt19937_64` with `uniform_int_distribution`, `uniform_real_distribution` and `std::shuffle`, `std::mutex` with `std::lock_guard`, and `std::thread` with `join` | libstdc++ 13 | headers compiled with the run's flags; `monotonic_buffer_resource`'s `release` precompiled in `libstdc++.so` | no |
| `std::bitset<N>` with `_Find_first` and `_Find_next` | libstdc++ 13 | header compiled with the run's flags | no |
| `std::ofstream` with `<<`, over a 64 KiB buffer given by `pubsetbuf` | libstdc++ 13 | precompiled in `libstdc++.so` (`basic_filebuf<char>`, `__ostream_insert`) | its copies call glibc's `memcpy` |
| `std::to_chars` and `std::from_chars` | libstdc++ 13 | precompiled in `libstdc++.so` for floating point; headers for integers | no |
| `std::format_to_n` of a `std::chrono::sys_time<nanoseconds>` with `{:%FT%TZ}` | libstdc++ 13 | headers compiled with the run's flags | no |
| `absl::flat_hash_map` with `absl::Hash` | Abseil 20220623 | header template compiled with the run's flags, over Ubuntu's precompiled hash and table libraries | no |
| `absl::btree_map` with `find` and `lower_bound` | Abseil 20220623 | header template compiled with the run's flags | no |
| `absl::BytesToHexString`, `absl::Base64Escape` and `absl::Base64Unescape` | Abseil 20220623 | precompiled in Ubuntu's `absl_strings`; the results are `std::string`s | no |
| `absl::StrAppend` | Abseil 20220623 | header compiled with the run's flags, over Ubuntu's precompiled `absl_strings` | no |
| {fmt}'s `format_to` and `memory_buffer`, and `fmt::print` to a `FILE *` with a 64 KiB `setvbuf` buffer, standing in for C++23's `std::print`, which libstdc++ 13 lacks | {fmt} 9.1.0 | header-only (`FMT_HEADER_ONLY`), compiled with the run's flags | no |
| glm's `mat4`, `mat3`, `quat`, `vec3` and `vec4` and their `d` forms, with `inverse`, `affineInverse`, `lookAtRH`, `perspectiveRH_ZO`, `slerp` and the rest | glm 1.0.1, default configuration | headers compiled with the run's flags and `NDEBUG` | no |
| the same, glm SIMD | glm 1.0.1 with `GLM_FORCE_INTRINSICS` and `GLM_FORCE_DEFAULT_ALIGNED_GENTYPES` | the same file compiled again with `-Dglm=glm_simd`, which renames glm's namespace so both configurations link into one program | no: SSE intrinsics as the flags allow, at compile time |
| DirectXMath's `XMMatrixMultiply`, `XMMatrixInverse`, `XMQuaternionSlerp`, `XMVector3Normalize`, `XMMatrixLookAtRH`, `XMMatrixPerspectiveFovRH`, `XMVectorSinCos`, `XMVectorSinCosEst` and the rest, with `XMVector3TransformStream`, `XMVector3TransformNormalStream`, `XMVector4TransformStream` and `XMMatrixAffineTransformation` in the whole-array works | DirectXMath `oct2024` | vendored headers in `bench/compare/cxx/third_party/DirectXMath`, compiled with the run's flags and `NDEBUG`; `float` only | no: SSE or AVX by the flags |
| yyjson's `yyjson_read`, `yyjson_obj_get` and `yyjson_write` | yyjson 0.13.0 | one C file compiled by clang at `-O2` with the run's flags (`make bench-deps`) | no: no SIMD code |
| zsv's `zsv_parse_more` with a row handler, `zsv_cell_count` and `zsv_get_cell`, with its fast engine | zsv at commit `ad23296a` | one C file compiled by clang at `-O3` with the run's flags (`make bench-deps`) | no: SSE2 or AVX2 by the flags |
| tomlc17's `toml_parse`, not on `tables`, which has more keys in one table than it allows | tomlc17 at commit `93f6a3ee` | one C file compiled by clang at `-O2` with the run's flags (`make bench-deps`) | no: no SIMD code |
| inih's `ini_parse_string_length` with a handler, set to read `std::ini`'s default dialect | inih at commit `611ab51f`, its release 63 | one C file compiled by clang at `-O2` with the run's flags (`make bench-deps`) | no: no SIMD code |
| expat's `XML_Parse`, with a handler of start tags and one of text, and without namespaces | expat 2.6.1 | precompiled library | no: no SIMD code |
| pugixml's `load_buffer`, which builds a tree, with `parse_default` and `parse_ws_pcdata` | pugixml 1.15 | one C++ file compiled at `-O2` with the run's flags (`make bench-deps`) | no: no SIMD code |
| protozero's `pbf_reader`, with `next`, its `get_` functions, `get_packed_uint32` and `skip`, and `pbf_writer` into a `std::string` | protozero 1.8.2 | headers compiled with the run's flags (`make bench-deps`) | no: no SIMD code |
| upb's `upb_Decode`, with its fast decoder and with texts as views of the input, and `upb_Encode`, each into an arena over one block; its tables are built once from a schema in binary form | protobuf 37.1 | C files compiled by clang at `-O3` with the run's flags and `UPB_ENABLE_FASTTABLE` (`make bench-deps`) | no: SSE4.1 by the flags, for texts |
| simdutf's validation, counting and base64 | simdutf 9.5.1 | precompiled static library (`make simdutf`) | yes: the widest of its kernels the processor runs |
| `sort_unstable`, `sort`, `HashMap`, `DefaultHasher`, `Display`, `Debug`, `str::parse`, `str::from_utf8`, `chars().count()`, `str::find`, `str::rfind`, `iter().position` over a `[bool; 256]` table, `String` with `push_str` and `write!`, `Vec` with `insert`, `remove`, `extend_from_slice`, `push`, checked indexing and `iter()`, `BinaryHeap::with_capacity` of `Reverse` or of a reversed `Ord`, `VecDeque`, `BTreeMap` with `get` and `range`, `BufWriter::with_capacity(65536, …)` over a `File` with `write_all` and `write!`, `std::sync::Mutex`, `std::thread::spawn` with `join`, and `std::thread::scope` | the standard library of rustc 1.97.1, or of 1.89.0 in the `Rust LLVM 20` columns | the bitcode the toolchain ships, compiled again by fat LTO with the run's flags | no |
| `itoa`, `zmij`, `foldhash`, `memchr::memmem`, `memchr::memmem::rfind`, `memchr::memchr3`, bumpalo's `Bump` with `alloc` and `alloc_str` | crates of `Cargo.lock` | compiled with the run's flags | `memchr::memmem` and `memchr::memchr3`: yes, SSE2 or AVX2; `memmem::rfind`: no, its reverse finder runs Rabin–Karp or Two-Way |
| `bit_set::BitSet<u64>` | bit-set 0.8.0, over bit-vec 0.8.0 | compiled with the run's flags | no |
| `hex::encode_to_slice` and `decode_to_slice`; base64's `STANDARD` with `encode_slice` and `decode_slice`; `percent_encode`, keeping the characters `URL_COMPONENT` keeps, and `percent_decode` | hex 0.4.3, base64 0.22.1, percent-encoding 2.3.2 | compiled with the run's flags | no |
| `crc32fast` | crc32fast 1.5.2 | compiled with the run's flags | yes: AVX-512 VPCLMULQDQ, PCLMULQDQ or a table |
| `zlib_rs::crc32::crc32` | zlib-rs 0.6.8 | compiled with the run's flags, its default features | yes: PCLMULQDQ or a table |
| `jiff::Timestamp` with `from_nanosecond` and `Display`, and `FromStr` with `as_nanosecond` | jiff 0.2.37, over jiff-core 0.1.1, with no default features but `std` | compiled with the run's flags | no |
| `rand::rngs::SmallRng` (xoshiro256++) with `next_u64`, `random_range`, `random::<f64>`, `fill_bytes` and `SliceRandom::shuffle` | rand 0.10.2, over rand_core 0.10.1 | compiled with the run's flags | no |
| glam's `Mat4`, `Mat3A`, `Affine3A`, `Quat`, `Vec3A` and their `f64` forms `DMat4`, `DMat3`, `DAffine3`, `DQuat`, `DVec3`, with `glam::camera` and `glam::dcamera` for look-at and perspective; `Vec3`, `Vec3A` and `DVec3` in the whole-array works | glam 0.34.3 | compiled with the run's flags | no |
| `serde_json::from_slice` into a `Value` | serde_json 1.0.151 with `float_roundtrip`, which reads each number as the nearest `double` as the others do | compiled with the run's flags | no |
| `csv`'s `read_byte_record` into one `ByteRecord`, with `parse::<f64>` for the numbers, and `write_byte_record` | csv 1.4.0, over csv-core 0.1.13 | compiled with the run's flags | no |
| The `toml` crate's `parse::<Table>()` | toml 1.1.5, with no default features but `parse`, `serde` and `std` | compiled with the run's flags | no |
| prost's `decode` into structs with its derived `Message`, which own their texts, and `encode` into one cleared `Vec` | prost 0.14.6, over bytes 1.12.2 | compiled with the run's flags | no |
| quick-xml's `read_event`, with each tag's `attributes()`, whose check for repeated names is off | quick-xml 0.41.0, over memchr 2.8.3 | compiled with the run's flags | yes, in memchr: SSE2 or AVX2 |
| `mem.sortUnstable`, `mem.sort`, `StringHashMap`, `AutoArrayHashMapUnmanaged`, `fmt.printInt`, `fmt.float.render`, `fmt.parseInt`, `fmt.parseFloat`, `hash.XxHash3`, `hash.Wyhash`, `SipHash64(1, 3)`, `hash.Crc32`, `unicode.utf8ValidateSlice`, `unicode.utf8CountCodepoints`, `fmt.hexToBytes`, `base64.standard` with `Encoder` and `Decoder`, `Uri.percentDecodeBackwards`, `mem.find`, `mem.findLast`, `mem.findAny`, `ArrayList(u8)` with `ensureUnusedCapacity`, `appendSliceBounded`, `fmt.printInt` and `print`, and over a buffer by `initBuffer`, `heap.FixedBufferAllocator` over 1 MiB, with `create` and `dupe`, `ArrayList(i32)` with `insert`, `orderedRemove` and `appendSlice`, `PriorityQueue` with `ensureTotalCapacityPrecise`, `push` and `pop`, `Deque` with `pushBack`, `pushFront`, `popFront` and `at`, `bit_set.DynamicBitSet` with `set`, `isSet`, `setUnion`, `count` and `iterator`, `Treap` with `getEntryFor`, `inorderIterator` and `next`, its nodes allocated one by one, `Io.File.Writer` over a 64 KiB buffer, streaming, with `writeAll`, `writeByte` and `print`, on `Io.Threaded`'s single-threaded `Io`, `Random.DefaultPrng` (`Xoshiro256`) with `next` and `fill`, and through `random()` `uintLessThan`, `float` and `shuffle`, `Io.Mutex` with `lockUncancelable` and `unlock` over an `Io.Threaded`, `Thread.spawn` with `join`, and `json.parseFromSlice` into a `Value` | the standard library of Zig 0.17.1 | compiled from source with the loops, with the run's `-mcpu` | no: `utf8ValidateSlice` and `mem.find` take their vector width from `-mcpu` at compile time; `hash.Crc32` reads a table one byte at a time |

`boost::dynamic_bitset` is not installed and Rust's `fixedbitset` and `bitvec` are not in cargo's cache, so they are not
measured.

The last column comes from each library as built here: its disassembly, and for a choice made at run time the source
that makes it. crc32fast compiles its AVX-512 VPCLMULQDQ path on rustc 1.89 and later, and both flag sets' archives hold
it; this Ryzen 9 7900 has the features, so `crc32fast` runs it in both sets. zlib-rs compiles its VPCLMULQDQ path only
when AVX-512 is enabled at compile time, which neither set does, so it runs PCLMULQDQ. std's `crc32::update` chooses at
run time too: the widest carry-less-multiply fold the processor runs, here the 512-bit one in both sets. So do
`utf8::validate`, `utf8::count`, `Str::find`, `Str::rfind` and `Str::find_any`, here with their AVX2 kernels in both
sets, and `BitSet::count`, here with `vpopcntq` in both sets. So do `std::math`'s whole-array functions, here with their
AVX2 copy in the default set. `find_any` also has a `pcmpestri` path for texts below 32 bytes, which no row measures.
std's other code is chosen at compile time, so the `x86-64-v3` table is where both sides
may use the same instructions. Rust's `str::from_utf8` is scalar code, a word at a time, in the `x86-64-v3` archive
too: its disassembly there holds no vector register. Zig's `utf8CountCodepoints` skips ASCII a word at a time, then
steps one sequence at a time by its lead byte; its source also decodes each sequence, only to report an error, and the
loop's `catch unreachable` lets ReleaseFast drop that decoding, so like the other counts the row checks nothing.
`mem.find` builds a Boyer–Moore–Horspool table of 256 entries on each call.

The reference `rapidhash.h` declares its functions always inlined, so its loop holds the whole hash with no call. std's
`hash::rapidhash` is `inline` up to 16 bytes, a hint, and calls an out-of-line function above.

Every arena contender reuses one region of 1 MiB, freed where std's loop resets: the C bump allocator over one `malloc`,
`monotonic_buffer_resource` over a static buffer with no upstream memory, bumpalo's `Bump` made once per thread with
that capacity, and Zig's `FixedBufferAllocator` over a static buffer, called through `std.mem.Allocator`, its
allocator interface, as Zig code calls it. Zig's `ArenaAllocator` over the page allocator is not compared: Zig 0.17.1's
is thread-safe, pays an atomic add and a compare-and-swap per allocation, and took 1.5 to 3 times
`FixedBufferAllocator`'s time in plan `std-arena-additions`'s measurements.

The whole-array works, `Vec3 normalize_all` to `Mat4d affine_all`, compare one call of a `std::math` function over
1,024 elements with a loop over the library's own call. In the rows over 3-vectors each contender reads an array of its
own 3-vector type, and writes one except for lengths:

| Contender | 3-vectors it reads | 3-vectors it writes |
| --- | --- | --- |
| std's `Vec3f` and `Vec3d` | four lanes each | four lanes each |
| cglm's `vec3`, glm's `vec3` and `dvec3`, glam's `Vec3` and `DVec3` | three lanes, packed | three lanes, packed |
| glm SIMD's `vec3` and `dvec3`, glam's `Vec3A` | four lanes each | four lanes each |
| DirectXMath's `XMVector3TransformNormalStream` | `XMFLOAT3`, packed | `XMFLOAT3`, packed |
| DirectXMath's `XMVector3TransformStream` | `XMFLOAT3`, packed | `XMFLOAT4` |
| DirectXMath's `XMVector3Normalize`, the loop of the `Vec3 normalize` row | four lanes each | four lanes each |
| DirectXMath's `XMVector3Length` | `XMFLOAT3`, packed | – |

Each contender's loop copies the matrix to a local first and goes through plain arrays, as a caller's loop does, so the
compiler may compute several items at once. The loops of the row `Mat4 transform 1,024 points` read the matrix from memory for
every point, std's too, so the contenders' times there differ from those of `Mat4 transform_all`.

In `Mat4 transform_all`, DirectXMath runs its own function over arrays, `XMVector4TransformStream`.
`transform_matrices` multiplies one matrix with 1,024 affine ones. `affine_all` builds each matrix from a quaternion and
a point, which serves as translation and as scale factors.
