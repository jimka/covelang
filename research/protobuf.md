# Protocol Buffers in Cove: whether tier 3 can build its own

Date: 2026-12-22. Scope: whether Cove's standard library can implement Protocol Buffers itself, as a tier 3 format written in Cove, instead of binding a C library. It covers:

- what protobuf consists of, and which parts are large;
- what existing implementations do, and how big they are;
- how fast Cove code can decode the wire format;
- what Cove's language and build lack;
- how big the work is, and the questions for the user. It follows a question from the user on the same day, "Is it viable to build our own protobuf implementation in tier 3?", and a first answer that this report checks and measures.

Section 1 states what is already decided. Section 2 splits protobuf into its parts. Section 3 surveys prior art, with sizes measured from the sources. Section 4 applies ROADMAP.md's build-or-bind rule. Section 5 reports four probes, the decoder benchmark among them. Section 6 proposes a design and section 7 goes through its open choices. Sections 8 to 10 give the size, the testing and what the design cannot give, and section 11 the questions for the user.

The probes ran in the session's scratchpad (`/tmp/claude-1000/s/350402651484/scratchpad/probes/`), which a reboot clears; their key code and their output are quoted here. They ran on `build/release/cove`, built from main at 2d88aa0f, with clang 20.1.2, on an AMD Ryzen 9 7900 under WSL2 (Linux 6.18). The sources measured were shallow clones taken on 2026-12-22: protobuf at c42023b8 (main, 2026-12-22, protoc 39-dev), nanopb at main (2026-12-21), protobuf-c at main (v1.5.2) and prost at main (v0.14.6). Line counts are `wc -l`, comments included, tests, benchmarks, fuzzers and generated files excluded.

## Summary

- **It is viable, and building fits better than binding.**
    - The binary format is small and stable, so principle 2's reasons to bind do not apply: protobuf is neither a huge specification nor dangerous like cryptography.
    - The C libraries are poor binding targets:
        - upb is fast but has "no releases" and an unstable C API.
        - protobuf-c's generator is C++ and lacks editions.
        - nanopb is built for fixed-size embedded use.
- **Cove code reaches upb's speed class.** A 441-line probe decodes a 99 KiB message in two decoder shapes. With UTF-8 checks, it runs at 2.2 to 2.5 GB/s. upb, built from source with its tail-call fast path, decodes the same bytes at 1.3 to 1.4 GB/s (section 5.3).
    - The probe handles one schema and skips work that upb does, such as keeping unknown fields and handling every field type.
    - So the probe shows what is possible, not that a complete runtime would be 1.6 times as fast as upb.
- **The language carries the fast design.** `[[clang::musttail]]` and `[[clang::preserve_none]]` pass through Cove unchanged, and handler tables with tail calls compile and run (sections 5.1 and 5.2). Cove has no macros, closures or reflection, so it needs no new language feature here, but each schema needs generated code.
- **Two findings for the compiler:**
    - Cove's parser rejects an attribute after a function declarator's parameter list (`typedef long (*F)(long) [[clang::preserve_none]];`), which C23 and clang accept. The attribute on the declarator's name works.
    - A wrong `musttail` call is reported by clang, in C names, with a note in the generated C.
- **The work is two jobs of different size.**
    - The runtime: a pull reader and writer that need no schema, and a decoder and encoder for generated messages. This is the size of a tier 3 module.
    - The schema side, a code generator: the larger job.
- **Start the generator as a protoc plugin written in Cove.** protoc parses `.proto` files, resolves imports and checks the schema. The plugin turns the descriptors into Cove. A parser of our own, which drops protoc, can come later or never.
- **The build has no generation step.** `cove.project` cannot run a generator, so generated `.cove` files would be checked in until a decision adds one.
- **Size, roughly:** the binary core is 7,000 to 11,000 lines of Cove with doc comments: wire layer, runtime, plugin, editions features and conformance testee. JSON mapping, text format and an own `.proto` parser would add 9,000 to 15,000. std is 45,521 lines today.
- **Exact testing exists:** Google's conformance suite runs any program that speaks its pipe protocol and lists every failure, which suits Cove's accuracy rule.
- **What it cannot give:** gRPC, which needs HTTP/2 and belongs with tier 4's networking; and, without a later reflection layer, generic tools that read any message.

## 1. What is already decided

- **Tier 3's rules** (ROADMAP.md, Tier 3):
    - Tier 3 modules depend on nothing outside std.
    - Each parser has a pull layer that never allocates.
    - Building a tree is an opt-in layer on top of it, allocated from the caller's allocator.
    - Protobuf is not listed. The tier holds `std::json`, `std::csv`, `std::toml`, `std::ini`, `std::encoding` and `std::xml`.
- **Build or bind** (principle 2): Cove writes a module when it can match the best C implementation at a reasonable size. It binds when a library is faster than anything Cove would reasonably write, when the specification is huge, or when a mistake would be dangerous.
- **C libraries only** (principle 4): a C++ library is a candidate only through a C API. That rules out libprotobuf.
- **Allocation and errors** (principles 5 and 6): a module that allocates takes an allocator, null meaning the heap, and reports errors through `std::error`'s `Error`. `std::mem::arena` already has a bump allocator, `Arena`, which matches protobuf's arena model.
- **Clang only** (decided 2026-12-04): the C compiler of every build is LLVM 20's clang. Clang-only attributes such as `musttail` are therefore always available.
- **64-bit only** (decided 2026-11-26): std may assume 64-bit pointers, as upb's fast path does.
- **When formats come:** item 9 of the recommended order, after the compiler port (item 7) and terminal interfaces (item 8). `std::json` comes first.

## 2. What protobuf consists of

Protobuf is several layers, and their sizes differ by an order of magnitude.

| Layer | What it is | Size of the job |
| --- | --- | --- |
| Wire format | Varints, zigzag, fixed 32- and 64-bit values, length-delimited fields, tags of field number and wire type | Small |
| Messages | Generated structs, presence, repeated fields, maps, oneofs, unknown fields, closed and open enums, decode and encode | Medium |
| Schema language | `.proto` files: proto2, proto3 and editions, imports, options, packages, well-known types | Large |
| Descriptors | `descriptor.proto`: 35 messages and 177 fields that describe a schema; what protoc gives a plugin | Medium |
| Editions features | Per-file and per-field features resolved against an edition's defaults | Small, but exact |
| JSON mapping | Field names in lowerCamelCase, well-known types with special JSON forms | Medium |
| Text format | A human-readable form, used in configs and tests | Medium |
| RPC | Services and gRPC over HTTP/2 | Out of scope |

Several rules mark the line between a toy and a conforming runtime:

- **Unknown fields:** "Proto3 messages preserve unknown fields and include them during parsing and in the serialized output" ([protobuf.dev, proto3 guide](https://protobuf.dev/programming-guides/proto3/)).
- **Enums:** an open enum stores an unknown value in the field. A closed enum stores it in the unknown field set. proto2 enums are closed and proto3 enums open, and the page notes that "many implementations are out of conformance", C++, Java and Go among them ([protobuf.dev, enum behavior](https://protobuf.dev/programming-guides/enum/)).
- **Presence:** implicit presence treats the default value as not present. Explicit presence also records whether the field was set. Editions default to explicit ([protobuf.dev, field presence](https://protobuf.dev/programming-guides/field_presence/)).
- **Editions:** the feature defaults of editions 2023, 2024 and 2026 are explicit presence, open enums, packed repeated fields and verified UTF-8. Edition 2026 needs protoc 36.0 or later ([protobuf.dev, features](https://protobuf.dev/editions/features/), [version support](https://protobuf.dev/support/version-support/)).
- **Feature resolution is the plugin's job.** Serialized descriptors keep their features unresolved. Protobuf's guide says: "Any non-C++ code that needs to implement editions support will need to reimplement our feature resolution algorithm" ([protobuf.dev, implementing editions](https://protobuf.dev/editions/implementation/)). protoc can write the defaults with `--edition_defaults_out`, for the plugin to embed.

The latest stable release is v37.1 (2026-12-18), and protobuf releases quarterly.

## 3. Prior art

### 3.1 Implementations

| Implementation | Language | Design | Status |
| --- | --- | --- | --- |
| upb | C | Table-driven: a "MiniTable" per message, a generic decoder, and a fast path of tail-called handlers | Runtime of Python, Ruby, PHP and one of Rust's kernels; "no releases", C API and ABI "not stable" |
| protobuf C++ `TcParser` | C++ | Generated tables and `musttail` handlers, falling back to `MiniParse` | Default since v24.0 (2023-08-08); first committed 2021-05-14 |
| protobuf-c | C, generator C++ | Generated descriptors, a generic runtime | v1.5.2 (2025-04-06); editions issue open since 2025-01-10 |
| nanopb | C, generator Python | Fixed-size fields or callbacks, no allocation needed | 0.4.9.3 (2026-11-19); for memory-restricted systems |
| prost | Rust | Plain generated structs, no reflection | v0.14.6 (2026-11-12), "passively-maintained"; needs protoc |
| quick-protobuf | Rust | Borrowed strings (`Cow`); its generator needs no protoc | Last push 2024-02-14 |
| Go, Opaque API | Go | Accessors, presence in bits, opt-in lazy decoding | 2024-12-16: allocations down 46 to 58% on Google's benchmarks |
| hyperpb | Go | A dynamic, table-driven parser built at run time, credited to upb | Experimental, v0.1.3; claims 3 times as fast as generated Go code (vendor figure) |

Sources: [upb README](https://github.com/protocolbuffers/protobuf/tree/main/upb), [upb design](https://github.com/protocolbuffers/protobuf/blob/main/docs/upb/design.md), [protobuf releases](https://github.com/protocolbuffers/protobuf/releases), [protobuf-c](https://github.com/protobuf-c/protobuf-c), [nanopb](https://github.com/nanopb/nanopb), [prost](https://github.com/tokio-rs/prost), [quick-protobuf](https://github.com/tafia/quick-protobuf), [Go blog](https://go.dev/blog/protobuf-opaque), [hyperpb](https://buf.build/blog/hyperpb).

Two of these designs matter most for Cove.

**upb's fast path.** Josh Haberman reported parsing "at over 2GB/s", "more than double the previous state of the art" ([blog, 2021-04-21](https://blog.reverberate.org/2021/04/21/musttail-efficient-interpreters.html)). He warns that "tail calls == 2x speedup" is the wrong lesson. The gain comes from control over register allocation and from keeping slow paths out of the fast functions. A 2025 update recommends `preserve_none`, a calling convention that leaves more registers to the handlers. upb enables the fast path only on x86-64 and little-endian AArch64, with both attributes. Elsewhere its tables fall back to the generic decoder.

**upb's code size.** On a test binary of `descriptor.proto`, upb's `.text` is 26 KiB. C++ lite is 187 KiB and full C++ 983 KiB ([upb vs C++](https://github.com/protocolbuffers/protobuf/blob/main/docs/upb/vs-cpp-protos.md)). Tables are data, so a schema of many messages costs little code.

### 3.2 Generators and parsers

- **protoc plugins** read a `CodeGeneratorRequest` from stdin and write a `CodeGeneratorResponse` to stdout ([plugin.proto](https://github.com/protocolbuffers/protobuf/blob/main/src/google/protobuf/compiler/plugin.proto)). The request lists every file in topological order. A plugin declares editions support with `FEATURE_SUPPORTS_EDITIONS` and a minimum and maximum edition. protoc rejects an editions file for a plugin that lacks the flag.
- **Pure `.proto` compilers** exist:
    - Buf's protocompile (Go), "the guts for a pure Go replacement of protoc". Its stages are parse, link, interpret options, then source info. Its repository holds about 2.9 MB of Go, tests included.
    - protox, a pure Rust replacement for prost-build's protoc, at about 313 KB of Rust.

    Both name standard imports and option interpretation, which needs linking first, as the hard parts.
- **protobuf-es** parses no `.proto` itself: it runs as a plugin and claims to be fully conformant.

### 3.3 Sizes measured

| Component | Lines | Language |
| --- | --- | --- |
| upb `wire/` (decoder, encoder, fast path) | 8,463 | C |
| — `decode.c` | 1,418 | C |
| — `internal/encoder.c` | 876 | C |
| — `decode_fast/` | about 3,300 | C |
| upb `message/` | 9,480 | C |
| upb `reflection/` (own code) | 7,256 | C |
| upb `mini_table/` and `mini_descriptor/` | 4,810 | C |
| upb `mem/` and `hash/` | 3,797 | C |
| upb `json/` | 2,601 | C |
| upb `text/` (encoding only) | 1,003 | C |
| `upb_generator/` | 4,540 | C++ |
| protoc `compiler/parser.cc` and `io/tokenizer.cc` | 4,040 | C++ |
| protoc `descriptor.cc` (linking, validation, more) | 9,331 | C++ |
| protoc `feature_resolver.cc` | 641 | C++ |
| protobuf-c runtime (`protobuf-c.c`, `.h`) | 4,785 | C |
| protobuf-c generator (`protoc-gen-c/`) | 4,898 | C++ |
| nanopb runtime (`src/*.c`) | 5,042 | C |
| nanopb generator (`nanopb_generator.py`) | 3,152 | Python |
| prost runtime (`prost/src`) | 2,954 | Rust |
| prost generator (`prost-build/src`) | 5,408 | Rust |

The runtimes span about 3,000 to 18,000 lines. They differ mostly in how much they do: reflection, every field kind, the fast path. The generators cluster at 3,000 to 5,500 lines.

## 4. Build or bind

Principle 2 names three reasons to bind. None holds for the binary format:

- **Faster than we could write:** the probe in section 5.3 reaches upb's speed class in Cove, and the techniques are published.
- **A huge specification:** the wire format fits on one page. The schema language is larger, but protoc can carry it (section 7.2).
- **Dangerous when wrong:** a decoder reads untrusted bytes, so it must be bounds-checked and fuzzed, as `std::fmt`'s parsing and `std::text`'s validation are. A mistake does not break a security guarantee the way a TLS mistake does.

The bind candidates are also weak:

- **upb** is the fastest C runtime, but "is not generally offered as a C library for direct consumption, and there are no releases". Its build is Bazel, and its generated code is tied to the protoc version. Debian packages a 2020 snapshot. A binding would vendor a moving target.
- **protobuf-c** needs its C++ generator, so building it needs libprotobuf. It has no editions support yet, and no published speed comparison.
- **nanopb** is designed for static allocation. Its unbounded fields use callbacks, which Cove has no closures for.

Protobuf Rust uses upb and has no pure-Rust kernel because the existing parsers "have been heavily fuzzed" ([Rust design decisions](https://protobuf.dev/reference/rust/rust-design-decisions/)). That is the strongest argument for binding. Section 9 answers it with fuzzing and the conformance suite.

## 5. Probes

### 5.1 `musttail` passes through Cove

A chain of two functions that tail-call each other over 100 bytes:

```cove
static long dispatch(const unsigned char *p, const unsigned char *end, long acc) {
    if (p == end) {
        return acc;
    }
    [[clang::musttail]] return step_add(p, end, acc);
}

static long step_add(const unsigned char *p, const unsigned char *end, long acc) {
    [[clang::musttail]] return dispatch(p + 1, end, acc + *p);
}
```

It prints `4950`, and the generated C keeps `[[clang::musttail]] return main__step_add(p, end, acc);`. Cove does not check the attribute itself. With a fourth parameter added to `dispatch` only, clang reports the error at the `.cove` line, but in C names, with a note in the generated C:

```text
bad.cove:10:25: error: cannot perform a tail call to function 'bad__step_add' because its signature is incompatible with the calling function
/home/jika/.cache/cove/run/77925125098752998/c/bad.c:11:1: note: target function has different number of parameters (expected 4 but has 3)
```

A runtime in std would rely on every handler having one signature. A typedef for the handler type and a test that compiles every handler keep that true. A check by Cove would improve the message, but nothing depends on it.

### 5.2 `preserve_none`, and an attribute Cove's parser rejects

`[[clang::preserve_none]]` on functions passes through. A function pointer type needs the attribute too, or clang rejects the assignment as `-Wincompatible-function-pointer-types`. Two placements were tried:

- `typedef long (*Step)(…) [[clang::preserve_none]];`, C23's place for an attribute of the function type. Cove's parser fails with `expected ';' after declaration, found '['`. clang accepts the same line in C with `-std=c23`.
- `typedef long (*Step [[clang::preserve_none]])(…);`, the attribute on the declarator's name. Cove accepts it, and clang applies the calling convention to the pointer type: a `musttail` call through the pointer from a `preserve_none` function compiles, and the probe prints `4950`.

So the fast design needs no compiler change. The first placement is a parser gap against spec 7.1's "C23's standard attributes in C23's places", if that rule covers a prefixed attribute in that place. It should be checked against the spec and recorded or fixed, apart from this work.

A small finding on the side: Cove rejects a forward declaration of a `static` function followed by its definition, `'step_add' is declared again here`, since a name may be used before its declaration (spec 2.3). Generated code must not emit prototypes.

### 5.3 Decoding speed

**Method.** A Python script, `gen.py`, writes a `Catalog` message by hand, with no protobuf library. It holds 2,000 `Item`s, 101,582 bytes in all:

```text
syntax = "proto3"; package bench;
message Item { int32 id = 1; string name = 2; double price = 3; repeated int32 tags = 4;
               bool in_stock = 5; int64 updated = 6; }
message Catalog { repeated Item items = 1; }
```

Names are 6 to 29 letters, tags 0 to 8 packed values under 300, and `updated` a 41-bit varint. The script also writes the matching `FileDescriptorProto`, by hand, for upb.

Four decoders read the same bytes into a tree:

- **Cove switch:** the shape of generated code in protobuf-c, nanopb and prost: per message, a loop with a `switch` on the tag.
- **Cove table:** the shape of upb's fast path and `TcParser`: a 32-entry table per message, indexed by the field number in the first tag byte. Each field kind is a handler, and handlers chain by `[[clang::musttail]]`. A handler checks the tag byte and falls back to a generic handler on a mismatch.
- **upb, generic decoder:** upb's MiniTable decoder, with tables built at run time from the descriptor, as Python's and Ruby's upb build them.
- **upb, fast path:** upb built from its sources with `-DUPB_ENABLE_FASTTABLE`. Run-time MiniTables then get fast-path entries too, which upb's source shows (`upb_DecodeFast_BuildTable` in the MiniTable builder).

The Cove table decoder's dispatch and one handler:

```cove
static inline const unsigned char *dispatch(Ctx *c, const unsigned char *p, char *msg, const void *table, uint64_t data) {
    (void)data;
    if (__builtin_expect(p >= c->end, 0)) {
        return p == c->end ? p : nullptr;
    }
    const Table *t = table;
    const Entry *e = &t->entries[(p[0] >> 3) & 31];
    [[clang::musttail]] return e->fn(c, p, msg, table, e->data);
}

static const unsigned char *h_varint64(Ctx *c, const unsigned char *p, char *msg, const void *table, uint64_t data) {
    if (__builtin_expect(p[0] != (data & 0xFF), 0)) {
        [[clang::musttail]] return h_generic(c, p, msg, table, data);
    }
    uint64_t v = 0;
    p = varint(p + 1, &v);
    if (!p) {
        return nullptr;
    }
    memcpy(msg + ((data >> 8) & 0xFFFF), &v, 8);
    set_has(msg, data);
    [[clang::musttail]] return dispatch(c, p, msg, table, 0);
}
```

Each decoder decodes the message 2,000 times per round, into an arena reset each time, and the best of 7 rounds counts. Only the decoding is timed. A checksum over every decoded field is taken once, outside the timing, and every decoder gives 3401085592045352, the value the script computed. All were built at `-O2 -DNDEBUG` with clang 20.1.2. The generic upb rows come from two builds, the amalgamated `php-upb.c` that protobuf ships for PHP and the source build; the copied-strings row comes from the amalgamation only. The message fits in the L2 cache. Each row gives the range of two runs.

| Decoder | µs per decode | MB/s |
| --- | --- | --- |
| Cove switch, strings not checked | 33.0 to 33.5 | 3,029 to 3,078 |
| Cove table, strings not checked | 36.2 to 36.9 | 2,756 to 2,808 |
| Cove switch, strings checked as UTF-8 | 40.9 to 41.0 | 2,477 to 2,481 |
| Cove table, strings checked as UTF-8 | 44.1 to 46.1 | 2,204 to 2,301 |
| upb, fast path, strings aliased | 72.0 to 75.6 | 1,344 to 1,411 |
| upb, generic decoder, strings aliased | 119.7 to 126.8 | 801 to 849 |
| upb, generic decoder, strings copied | 140.3 | 724 |

Proto3 requires `string` fields to be valid UTF-8, and upb checks them. The rows with checked strings are therefore the ones to compare with upb. They use `std::text::utf8::validate`. All Cove rows alias strings into the input, as upb does with `kUpb_DecodeOption_AliasString`.

**What the numbers show:**

- Cove's generated C reaches the speed class of upb's own fast path, and tail-called handler tables work in Cove.
- The checked Cove decoders take 54 to 64% of the time of upb's fast path.
- On this one-message schema, the switch takes 8 to 12% less time than the table. Haberman's argument for tables concerns register allocation under many fields, and code size over many messages, which this probe does not exercise.

**What they do not show.** The probe does less than upb, so the gap is not what a complete runtime would keep:

- It knows one schema. upb's handlers serve every field type and cardinality.
- It skips unknown fields; upb keeps them.
- It sets no recursion limit; upb limits depth to 100 by default.
- It stores the `Item`s inline in one array that grows by copying. upb allocates each submessage on its own and keeps an array of pointers.
- upb's arena keeps its own block bookkeeping. The probe's arena is a bare bump pointer over 64 MiB.

### 5.4 What the build lacks

`cove.project` has the sections `[project]`, `[build]`, `[profile.debug]`, `[profile.release]` and `[pkg.<name>]` ([docs/build/projects.md](../docs/build/projects.md)). None runs a command before compiling. A program that uses generated code would check the `.cove` files in, regenerated by a script, until a decision adds a generation step.

## 6. A proposed design

### 6.1 Layers

1. **`std::protobuf::wire`, the pull layer.**
    - A reader that yields a tag, a wire type and a value, skips fields and walks packed runs. It needs no schema and never allocates, as tier 3 requires.
    - A writer that writes the same items into a buffer or a `String`.
    - The varint fast paths of section 7.6.

    It is useful on its own, for example to read a field from bytes without a schema, or to bootstrap the generator.
2. **`std::protobuf`, the runtime for generated messages.**
    - Decoding into a tree allocated from the caller's allocator; an `Arena` is the natural one.
    - Encoding, with a size pass, as upb and C++ do.
    - Unknown fields, kept as byte ranges.
    - Recursion limits and UTF-8 checks by the resolved features.
    - Errors as `Error`.
3. **`protoc-gen-cove`, the generator.** A protoc plugin written in Cove and installed beside `cove`, as `cove-mcp` is. It reads the descriptors and resolves editions features. It writes one `.cove` module per `.proto` file: structs, enums, accessors and the tables or code that layer 2 runs. Doc comments come from the descriptors' `SourceCodeInfo`.
4. **Later, each on its own decision:**
    - JSON mapping over `std::json`.
    - Text format.
    - A reflection layer for generic tools.
    - A `.proto` parser of our own.

### 6.2 Mapping to Cove

| Protobuf | Cove |
| --- | --- |
| message | a struct, its fields private where invariants need it (`_has`) |
| explicit presence | presence bits in a `uint32_t` or wider word, read by `has_<field>()` |
| `string`, `bytes` | `Str`, aliasing the input or copied into the arena (section 7.4) |
| repeated scalar | `Slice<T>` in the arena |
| repeated message | `Slice<T>` of structs, or of pointers (section 7.5) |
| `map<K, V>` | `std::map`'s `Map<K, V>` with the arena's allocator, or a slice of entries |
| `oneof` | a case enum and a C union, read through accessors |
| open enum | an enum with a fixed underlying type, `enum Color : int32_t { … }`, which holds every `int32_t` |
| closed enum | the same type; an unknown value goes to the unknown fields |
| unknown fields | a list of byte ranges in the arena |
| `int64`, `uint64` | `int64_t`, `uint64_t` |
| errors | `(T *, Error)` from `decode`, as std's convention has it |

A sketch of generated code, not compiled. The names are the proposal's:

```cove
/** An item of the catalog: from bench.proto, message `bench.Item`. */
struct Item {
    uint32_t _has;     // presence bits, one per field with explicit presence
    int32_t id;        // field 1
    Str name;          // field 2, valid UTF-8, aliasing the decoded bytes
    double price;      // field 3
    Slice<int32_t> tags;    // field 4
    bool in_stock;     // field 5
    int64_t updated;   // field 6
}

impl Item {
    inline bool has_price() const {
        return (self._has & 4) != 0;
    }
}

Allocator alloc = arena.allocator();
Item *item, Error e = protobuf::decode<Item>(bytes, &alloc);
```

Cove's generics give the runtime one generic `decode<T>` and `encode<T>`, bounded by a trait that the generated code implements. Generics cannot read a struct's fields, so the generator still writes the per-message part.

## 7. Design questions

### 7.1 Generated code or tables

- **Switch per message:** the simplest generator, and the fastest on the probe's small schema. Code grows with every message and field.
- **Tables and tail calls:** the hot loop lives in std, where SIMD target files and benchmarks improve every program at once. The generated code is mostly data, so code size stays small, 26 KiB against 983 KiB in upb's comparison with C++. The fast path needs x86-64 or AArch64. RISC-V 64, which std's tests run under QEMU, would take a portable path, as upb's tables do. Whether clang's `musttail` and `preserve_none` work on RISC-V 64 was not checked.

Recommendation: tables, because they put the speed in std and keep generated code small. The choice should be confirmed by a benchmark on a large schema before it is fixed, such as `descriptor.proto` itself or Google's benchmark data sets.

### 7.2 protoc plugin or own parser

- **Plugin (recommended first):**
    - protoc handles parsing, imports, options and validation. The generator starts from checked descriptors.
    - Its first input, `CodeGeneratorRequest`, is itself protobuf. It is decoded by a hand-written decoder over `std::protobuf::wire`, or by code the plugin once generated for `descriptor.proto` and `plugin.proto`, checked in.
    - The cost is a build-time dependency on protoc, a C++ program, which most distributions package. Programs never need protoc to run.
- **Own parser:**
    - It removes protoc, as quick-protobuf's and protox's do.
    - It means 6,000 to 10,000 more lines, mainly linking and options.
    - It must track protoc's validation rules edition by edition.

### 7.3 Editions

The generator must resolve features exactly: per file, message, field and enum, against the edition's defaults. protoc's resolver is 641 lines of C++. Embedding the defaults that `protoc --edition_defaults_out` writes keeps the plugin honest across protoc versions. The plugin declares its maximum edition, so protoc refuses a newer file with a clear message rather than the plugin guessing.

### 7.4 Strings: alias or copy

Aliasing makes decoding faster: upb's generic decoder above takes 15% less time with it. But the tree then points into the input, which must outlive it. Copying into the arena is safe by default. Recommendation: copy by default, and alias as an opt-in parameter of `decode`, documented with that lifetime rule. That follows principle 1's "pay only for what you opt into" in the safe direction.

### 7.5 Repeated messages: values or pointers

- **Values in one array** (the probe's choice): contiguous and cache-friendly, but growing copies the elements. That matters when a repeated field's elements arrive interleaved with other fields, as protobuf allows.
- **Pointers** (upb's choice): no copying, one allocation per element.

`std::mem::arena`'s `Builder` builds a vector at the arena's top without copying, but nothing else may allocate from the arena until it finishes. Decoding an element allocates, for its strings and repeated fields, so `Builder` does not fit as it stands. The choice needs a measurement on messages with nested repeated fields.

### 7.6 Varint decoding

- **Slop bytes:** upb and C++ assume 10 or 16 readable bytes past the current position, guaranteed by a slop region at buffer ends. That removes per-byte bounds checks, as the probe did.
- **Branch-light decoding:** C++'s `ShiftMixParseVarint` (2023) is branch-light, with partial results combined by AND, which on x86-64 compiles to one `shld`.
- **SIMD:** SIMD decoding (varint-simd, SSSE3) pays on long packed runs.

These are candidates for `std::protobuf::wire`'s target files, measured as the SIMD pass measured tier 1.

### 7.7 Where the modules live

The generator is a program and the generated code depends on the runtime. That suggests that `std::protobuf` ships with std and `protoc-gen-cove` is installed with `cove`. The other option is a package outside std, like tier 4's open question. This is the user's choice (section 11).

## 8. Size

Lines of Cove with doc comments, tests excluded, estimated from section 3.3 and the probe. These are rough figures, for scale.

| Part | Basis | Estimate |
| --- | --- | --- |
| `std::protobuf::wire` | probe's reader: 60 lines; upb's reader and input stream: about 900 | 600 to 1,000 |
| Runtime: every field kind, encoder, unknown fields, limits | upb `wire/` 8,463 and `message/` 9,480; protobuf-c 4,785; nanopb 5,042 | 3,000 to 5,000 |
| `protoc-gen-cove` | upb 4,540; protobuf-c 4,898; nanopb 3,152; prost 5,408 | 3,000 to 5,000 |
| Editions feature resolution | protoc 641 | 300 to 600 |
| Conformance testee | C++ testee "only 150 lines" | 200 to 400 |
| **Binary core** | | **7,000 to 11,000** |
| JSON mapping | upb 2,601 | 2,000 to 3,000 |
| Text format | upb 1,003, encoding only | 1,000 to 2,000 |
| Own `.proto` parser and linker | protoc 4,040 plus much of `descriptor.cc`'s 9,331 | 6,000 to 10,000 |

For comparison, std is 45,521 lines today, and `std::fmt` with its tables 3,620. The binary core is larger than any single tier 1 module. It is comparable to the C runtimes plus a generator.

## 9. Testing

- **Conformance suite:**
    - The runner forks the testee and sends a 4-byte little-endian length, then a `ConformanceRequest`. The testee answers the same way with a `ConformanceResponse` ([conformance_test_runner.cc](https://github.com/protocolbuffers/protobuf/blob/main/conformance/conformance_test_runner.cc)).
    - A testee may answer `skipped` for formats it lacks, such as JSON.
    - The runner takes a failure list, so known failures are listed exactly rather than hidden.
    - The suite's source has about 860 test call sites; the total number of tests was not verified. The runner does not work on Windows, which Cove does not target yet either.
- **Fuzzing:** clang's libFuzzer with ASan and UBSan over `decode`, as `make test-checked` already runs std under sanitizers. The fuzz target needs only the runtime and one generated schema.
- **Round trips:** decode, encode and compare against bytes written by protoc's `--encode` in a test fixture, if protoc is installed, skipped otherwise as simdutf's tests are.
- **Targets:** std's runs with wider instruction sets, with `COVE_STD_NO_RUNTIME_SIMD`, and under QEMU for AArch64 and RISC-V 64 cover the fast and portable paths.
- **Speed:** `make bench-compare` against upb (C), protobuf C++ and prost (Rust), on Google's benchmark data sets and a large schema.

## 10. What this cannot give

- **gRPC:** it needs HTTP/2, TLS and a networking stack, which belong with tier 4's `std::http` and `std::tls` at the earliest.
- **Dynamic messages and generic tools,** such as a converter of any message to JSON, until a reflection layer exists. Tables make that layer cheaper, since a table already describes a message.
- **Generation without protoc,** until a parser of our own exists.
- **Exact behaviour on Windows:** the conformance runner does not run there, and Cove is POSIX-only for now.

## 11. Questions for the user

1. **protoc at build time:** is a build-time dependency on protoc acceptable for the first version, with a parser of our own later or never?
2. **Where it lives:** `std::protobuf` in std with `protoc-gen-cove` installed beside `cove`, or a package shipped apart from std?
3. **Generated files in a project:** check them in and regenerate by a script, or add a generation step to `cove.project`? The second changes the driver, incremental builds and the editor index.
4. **First slice:** binary format only, proto3 and editions 2023 to 2026, with proto2 extensions, JSON, text format and reflection later?
5. **Order:** after `std::json` within item 9, as JSON mapping needs it, or earlier, as demand decides?
6. **The parser gap of section 5.2:** record it in `.agents/ssot/` as a known gap, or fix it on its own?
