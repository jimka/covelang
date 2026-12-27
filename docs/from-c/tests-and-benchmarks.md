# Tests and benchmarks

The table shows how C programs are tested and timed, beside the Cove form. The last column links to the reasons.

| In C | In Cove | Why |
| --- | --- | --- |
| A `main` of `assert`s, or a test framework's `RUN_TEST(f)` list | `[[test]] void f()` in a `*_test.cove` file, run by `cove test` | [Tests](../rationale/tests.md) |
| A link-time `--wrap`, a function pointer kept only for tests, or `#include "x.c"` to reach statics | `test::mock(f, fake)` and `m::name` in a `*_test.cove` file | [Mocks](../rationale/mocks.md) |
| An `ASSERT_EQ` macro with a `_Generic` check of its operands, or `-Wconversion` around tests | `[[exact]]` parameters, as `test::equal` has | [Exact parameters](../rationale/exact-parameters.md) |
| A timing loop with `clock_gettime`, best-of-N repetitions and a `volatile` sink | `[[bench]]` with `std::bench`, run by `cove test --bench` | [Benchmarks](../rationale/benchmarks.md) |
