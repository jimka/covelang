# Tests

A `[[test]]` function in a `*_test.cove` file beside the code is a test, and `cove test` runs each in a process of its own. Rules: [spec 7.8](../spec/7-8-tests.md).

```cove
// clamp_test.cove
import std::test;

static int clamp(int score) {
    return score > 100 ? 100 : score;
}

[[test]] void clamps() {
    test::check(clamp(250) == 100);
}
```
```c
// generated C, abridged
void clamp_test__clamps(void) {
    std__test__report__inline__(std__test__check__inline__(clamp_test__clamp(250) == 100), "source/clamp_test.cove", 9, "test::check(clamp(250) == 100);");
}
// cove-test-main.c
static const struct std__test__Case cases[] = {
    { "clamp_test::clamps", clamp_test__clamps },
};
int main(int argc, char **argv) {
    return std__test__run(argc, argv, cases, sizeof(cases) / sizeof(cases[0]));
}
```

**Why.** C has no test runner, so each project picks a framework and registers every test a second time, or finds them with macros and linker tricks. The compiler already knows every function, so it writes the table. It also knows where each check is written, so a check needs no macro to report its file, line and text. A process per test keeps a crash, a hang or changed global state in that one test. Starting the process by exec leaves the test a clean process for threads and debuggers.

The runner judges each test from what the test wrote to its results file. The file holds a line per fact (a failed check, a skip, an expected abort with its text, the test's return). Every process of the test appends to it, so no exit status, forked child or `_Exit` can fake or hide a result. The runner tells an expected abort from another by what it prints. The checks are not `assert`, so a release run still checks.

**Cost.** None in a normal build: test files and `std::test` are not read. A test build is one program, so one test file that does not compile stops all tests. With optimization, a passing check is a compare and a branch where the C compiler inlines it. Each test costs one process: 1,000 trivial tests ran in under two seconds.

**Not chosen.**

- One program per test file: each file would be compiled and linked as an executable of its own.
- Exit statuses as the protocol, such as 96 for a pass: one number from one process cannot say whether a forked child failed a check, or whether an abort was the expected one. And any code can exit with any number.
- A `SIGABRT` handler for `expect_abort` that exits with the pass status: the runner could not tell an abort from an exit. With the default action, the kernel reports the signal, which only a real abort produces.
- A pipe to the runner in place of the results file: the runner would have to drain it while the test runs, and it would lose what a killed process had not flushed.
- `fork` without exec: the child inherits the runner's state, and gdb cannot start one test.
- Registration by constructors or linker sections: a static library loses them.
- Tests inside the module they test: every build would read them.
- Test files in a single file's build, run by `cove test x_test.cove`: a test build gathers every test file under a project's `source/`, and a single file has no such set. So a `*_test` module there is an ordinary one.
- A text form for every type: `equal` prints built-in types until std has formatting.
