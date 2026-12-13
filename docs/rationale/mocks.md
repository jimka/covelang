# Mocks

A test replaces a function with `test::mock(f, fake)`, a method as `T::m`, and reaches any module's statics as `m::name`. Rules: [spec 7.9](../spec/7-9-mocks-and-statics-in-tests.md).

```cove
static time_t at_200([[maybe_unused]] time_t *t) {
    return 200;
}

[[test]] void reads_the_clock() {
    test::mock(time, at_200);
    test::equal<long>(net::uptime(), 100);
}
```
```c
// generated C, abridged
void net_test__reads_the_clock(void) {
    ((void)(time__mock__ = (void (*)(void))_Generic((net_test__at_200), typeof(time) *: (net_test__at_200))));
    std__test__report__inline__(std__test__equal__long(net__uptime(), 100), …);
}
// net.c
long net__uptime(void) {
    return (*(time__mock__ != nullptr ? (typeof(time) *)time__mock__ : &time))(nullptr) - 100;
}
```

**Why.** A unit test needs to replace what its code calls: the clock, the file system, a method of another module. Seams alone reach only the calls a design passes in, so most calls could not be tested. The compiler knows every call and every definition, so it gives a mocked function a hook that the function tests first. The hook covers calls through pointers, inline copies and generic copies. The linker's wrapping misses those under inlining and link-time optimization. A test can read a module's statics because the test build gives them external linkage; the code the test calls is unchanged. A fake of another type is a Cove error that names both types. The `_Generic` keeps C's check only for the types Cove cannot tell.

**Cost.** None in a normal build or under `cove test --release`. Neither has hooks, so release tests test what ships. In a debug test build, a mocked function tests a pointer on each call. A module without a mocked function generates the same C. The hooks are declared in the shared types header, so a change in the set of mocks compiles every module again.

**Not chosen.**

- Mocks under `--release` too: the shipped code would be tested with hooks in it.
- Only `x_test.cove` reaching the statics of `x.cove`: a test of one module often needs another's.
- A hook in every function of every test build: every module's C would differ from what ships, and calls through hooks would slow every test.
- Wrapping at the link (`--wrap`): an inlined, generic or same-file call never reaches the linker.
