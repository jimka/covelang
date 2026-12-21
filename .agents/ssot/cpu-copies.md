# Copies per instruction set

`[[cpu("avx2")]]` compiles a function once per listed x86-64 set and once for the build's flags, and a chooser under its own name picks a copy per call (spec 7.18).

## Decisions

User decisions, 2026-12-20:

- Cove gets an attribute that compiles per-processor copies of a function and chooses one at run time, simpler than writing `[[gnu::target]]` copies and a `__builtin_cpu_supports` check by hand. The user's sketch was `[[arch("avx2", "default")]]`; the user then asked for it as `[[cpu(...)]]`.
- It works on `inline` functions too, lowered to a form clang accepts: clang rejects `target_clones` on Cove's inline and generic copies, which carry `[[maybe_unused]]`.
- The documents say exactly what happens when a marked function's logic cannot use the set, and when a developer marks every function (the rationale page's Cost).
- Where the copy clang made for a listed set uses nothing beyond the flags' set, Cove warns with that measured fact, as "`scale`: the AVX2 copy uses no AVX2 instruction; the marking gains nothing", and keeps the copy. The warning is its own plan, `cpu-gain-warning`, implemented after `cpu-attribute`.
- The macro that turns off the run-time choice is std's `COVE_STD_NO_RUNTIME_SIMD`, reused, so one `-D` turns off every run-time choice of a program; a more general name can come later.

## Plan choices

Plan `cpu-attribute`, not the user's, open to change:

- No written `"default"`: the flags' copy always exists. The order written decides which set is tested first; Cove does not rank sets by width.
- The chooser keeps the function's C name; copies are `<C name>__cpu_<set>__` and `<C name>__cpu__`, each with the function's storage class, `inline` and attributes, so an exported function's copies are external and declared in its header.
- A set's copy, prototype and test stand under an `#if` the preprocessor decides: x86-64, no `COVE_STD_NO_RUNTIME_SIMD`, and the flags lacking a macro of the set.
- A call in a copy goes straight to the callee's copy where the copy proves the chooser's choice (spec 7.18, Calls between copies); every other call runs the chooser.
- The 37 features and three levels Cove knows are those whose run-time test clang 20 and GCC 13's libgcc were checked to agree on, on a Ryzen 9 7900 (2026-12-20).
- The parser checks what the declaration's tokens decide (place, function definition, generic, variadic, unnamed parameters, the strings); the checker the non-const `static` local and the vectors of 32 bytes or more.
- std's hand-written choices (`popcount`, `crc32`, `scan`, `search`, `std::math::arrays`) stay as they are.

## Known gaps

- A feature outside the 37, as `avx512fp16` or `avxvnni`, needs its run-time test checked against libgcc on a processor that has it before it joins the list.
- `cove check` and the editor show nothing about which copies a build compiles.
- No test runs the AVX-512 copies on a machine without AVX-512.
