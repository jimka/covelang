# Tests and benchmarks

A test is a function marked `[[test]]` in a `*_test.cove` file beside the code. In a project with `geo.cove` in `source/`, this is `source/geo_test.cove`:

```cove
// geo_test.cove
import geo { Vec2, distance };
import std::test;

[[test]] void distance_of_a_3_4_5_triangle() {
    Vec2 a = { 0, 0 };
    Vec2 b = { 3, 4 };
    test::equal<float>(distance(a, b), 5);
}
```

`cove test` runs each test in a process of its own and shows a failed check's file, line, text and values ([std::test](../std/test.md), [Testing](../build/testing.md#testing)).

A test can replace a function for the rest of its process, and reach a module's statics. If `geo.cove` has
`long uptime() { return time(nullptr) - 100; }`, this test fixes the clock:

```cove
static time_t at_200([[maybe_unused]] time_t *t) {
    return 200;
}

[[test]] void reads_the_clock() {
    test::mock(time, at_200);    // every call of time in Cove code calls at_200
    test::equal<long>(geo::uptime(), 100);
}
```

Under `cove test --release` such a test is skipped ([std::test](../std/test.md#mocks)).

A `[[bench]]` function in the same file is a benchmark: `cove test` only compiles it, and `cove test --bench` runs it
optimized and prints how long its loop takes per iteration ([std::bench](../std/bench.md)).

## Where next

- [From C to Cove](../from-c.md): adopting Cove in a C project, calling C and being called from it, and tables of C patterns with their Cove form.
- [The design rationale](../rationale.md): why each feature is shaped as it is, with the C it lowers to and what it costs.
- [Example programs](../examples.md): small, complete tools that combine modules of `std`.
- [The specification](../spec.md): the rules, exactly.
- [The standard library](../std/README.md): `std::libc`, `std::math`, `std::io`, `std::cli`, `std::string`, `std::text`, `std::encoding`, `std::error`, `std::mem`, `std::slice`, `std::list`, `std::pool`, `std::heap`, `std::deque`, `std::hash`, `std::sort`, `std::map`, `std::set`, `std::ordered`, `std::bitset`, `std::fmt`, `std::json`, `std::toml`, `std::ini`, `std::xml`, `std::protobuf` and `std::test`.
- [Building programs](../build.md): projects, `cove.project`, packages and the commands.
- [Editors and debugging](../editors.md): the VS Code extension, diagnostics as you type, navigation, and debugging in gdb and LLDB.
