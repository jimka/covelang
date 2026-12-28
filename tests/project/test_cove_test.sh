# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"
ulimit -c 0    # tests here crash on purpose; a core dump can take longer than their time limit

# cove test (spec 7.8, docs/build.md, docs/std/test.md). The totals are fixed, so a runner that passes everything, loses a
# test or miscounts one fails here. The totals tests abort with abort(), so they do not depend on NDEBUG.
cat >source/limits.cove <<'COVE'
struct Box<T> { T v; }

impl<T> Box<T> {
    int tag() { return 1; }
    int tag_twice() { return self.tag() * 2; }
}

trait Source { int next(); }

impl<T> Source for Box<T> { int next() { return 0; } }

int read_twice<S: Source>(S source) { return source.next() + source.next(); }

int clamp(int score) { return score > 100 ? 100 : score; }
COVE

cat >source/limits_test.cove <<'COVE'
import std::test;
import std::error;
import std::io;
import std::types;
import std::libc::stdlib;
import limits;

struct Fixed { int value; }

impl limits::Source for Fixed { int next() { return self.value; } }    // a fake of the test's own

impl limits::Box<int> { int doubled() { return self.v * 2; } }         // a helper: it replaces nothing

struct Own<T> { T v; }

impl<T> Own<T> { int tag() { return 1; } }

impl Own<int> { int tag() { return 2; } }                               // the test's own generic: it may be hidden

[[test]] void clamps() {
    test::equal<int>(limits::clamp(test::opaque<int>(250)), 100);
    test::equal<size_t>(sizeof(int), 4);
    test::equal<long double>(0.5L, 0.5L);
    test::equal_text("a", "a");
    test::equal_c_text(nullptr, nullptr);
    test::succeeded((error::Error){});
}

[[test]] void fakes() {
    test::equal<int>(limits::read_twice<Fixed>((Fixed){ 4 }), 8);
    limits::Box<int> box = { 3 };
    test::equal<int>(box.doubled(), 6);
    int n = 0;
    test::equal<const void *>(&n, &n);
    Own<int> own = {};
    test::equal<int>(own.tag(), 2);
}

[[test]] void aborts_as_expected() {
    test::expect_abort("stopping here");
    io::write_line("stopping here");
    abort();
}

[[test]] void aborts_anyhow() {
    test::expect_abort("");
    abort();
}

[[test]] void aborts_over_lines() {
    test::expect_abort("first\nsecond");
    io::write_line("first");
    io::write_line("second");
    abort();
}
COVE

mkdir -p source/runner
cat >source/runner/bad_test.cove <<'COVE'
import std::test;
import std::error;
import std::io;
import std::libc::stdlib;
import std::posix::signal;
import c "stdio.h";
import c "unistd.h";
import c "sys/wait.h";

[[test]] void fails_check() {
    test::check(test::opaque<int>(1) == 2);
    test::checkf(test::opaque<int>(3) == 4, "case %d", 7);
}

[[test]] void fails_equal() {
    test::equal<int>(test::opaque<int>(250), 100);
}

[[test]] void fails_text() {
    test::equal_text("a\"b", "ab");    // ??/ in a comment: the reported line holds it
    test::equal_c_text(nullptr, "(null)");
}

[[test]] void stops_at_require() {
    test::require(test::opaque<int>(1) == 2);
    io::write_line("after require");
}

[[test]] void stops_at_error() {
    test::succeeded((error::Error){ error::OUT_OF_MEMORY, error::STD });
    io::write_line("after succeeded");
}

[[test]] void crashes() {
    io::write_line("before the crash");
    raise(SIGSEGV);
}

[[test]] void aborts() { abort(); }

[[test]] void exits_early() { exit(0); }

[[test]] void fakes_a_pass() { _Exit(96); }

[[test]] void no_abort() { test::expect_abort(""); }

[[test]] void aborts_otherwise() {
    test::expect_abort("the expected abort");
    io::write_line("another abort");
    abort();
}

[[test]] void prints_before_expecting() {
    io::write_line("the expected abort");
    test::expect_abort("the expected abort");
    abort();
}

[[test]] void crashes_instead() {
    test::expect_abort("x");
    raise(SIGSEGV);
}

[[test]] void fails_then_aborts() {
    test::check(test::opaque<int>(1) == 2);
    test::expect_abort("");
    abort();
}

[[test]] void checks_in_a_child() {
    pid_t child = fork();

    if (child == 0) {
        test::check(test::opaque<int>(1) == 2);
        _exit(0);
    }

    int status = 0;
    (void)waitpid(child, &status, 0);
}

[[test]] void checks_through_a_pointer() {
    test::Outcome (*f)(bool) = test::check;
    (void)f(test::opaque<int>(1) == 2);
}

[[test]] void requires_in_parentheses() {
    (test::require)(test::opaque<int>(1) == 2);
    io::write_line("after a require in parentheses");
}

static test::Outcome positive(int n) { return test::check(n > 0); }

[[test]] void checks_in_a_helper() { (void)positive(test::opaque<int>(-1)); }

[[test]] void skips_after_a_failure() {
    test::check(test::opaque<int>(1) == 2);
    test::skip("too late");
}

[[test]] void cancels_alarm() {
    alarm(0);

    while (true) {
        pause();
    }
}

[[test]] void ignores_alarm() {
    signal(SIGALRM, SIG_IGN);

    while (true) {
        pause();
    }
}

[[test]] void prints_forever() {
    while (true) {
        io::printf("%04000d\n", 1);
    }
}

[[test]] void reads_empty_stdin() {
    int c, io::Error e = io::stdin.read_byte();
    test::equal<int>(c, io::EOF);
    test::succeeded(e);
}

[[test]] void skips() { test::skip("not here"); }

static void leave() { _exit(3); }

[[test]] void exits_after_returning() { (void)atexit(leave); }

[[test]] void exits_instead() {
    test::expect_abort("x");
    exit(3);
}

[[test]] void expects_too_much() {
    char big[300];

    for (size_t i = 0; i < sizeof(big); i++) {
        big[i] = 'x';
    }

    test::expect_abort((test::Str){ big, sizeof(big) });
    abort();
}

[[test]] void points_stderr_elsewhere() {
    int ends[2] = {};

    if (pipe(ends) != 0) {
        exit(2);
    }

    (void)dup2(ends[1], STDERR_FILENO);
    test::expect_abort("x");
    abort();
}

[[test]] void reopens_stderr() {
    if (freopen("elsewhere.txt", "w", stderr) == nullptr) {
        exit(2);
    }

    test::expect_abort("x");
    abort();
}

[[test]] void reassigns_stderr() {
    fputs("x\n", stderr);
    stderr = fopen("elsewhere.txt", "w");

    if (stderr == nullptr) {
        exit(2);
    }

    test::expect_abort("x");
    abort();
}
COVE

STRICT=(--cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra --cflag -Wstrict-prototypes
    --cflag -Wmissing-prototypes --cflag -Wmissing-declarations --cflag -Wold-style-definition
    --cflag -Wredundant-decls --cflag -Wcast-qual --cflag -Wwrite-strings --cflag -Wundef --cflag -Wformat=2)

# expect TEXT: the last run's output contains TEXT.
expect() {
    [[ $out == *"$1"* ]] || { printf 'no "%s" in:\n%.4000s\n' "$1" "$out" >&2; return 1; }
}

# verdict NAME REASON: the last run failed the test runner::bad_test::NAME with REASON.
verdict() {
    sed -E 's/ \([0-9]+ ms\)//' <<<"$out" | grep -Fqx "FAIL runner::bad_test::$1: $2" ||
        { printf 'no "FAIL %s: %s" in:\n%.4000s\n' "$1" "$2" "$out" >&2; return 1; }
}

for profile in "" --release; do
    # $profile is unquoted on purpose: it is one option or none.
    out=$(timeout 60 "$COVE" test $profile --timeout 1 "${STRICT[@]}" </dev/null | cut -c1-300 | uniq)
    expect "6 passed, 28 failed, 1 skipped"
    expect "source/runner/bad_test.cove:11: check failed: test::check(test::opaque<int>(1) == 2);"
    expect "case 7"
    expect "       got: 250"
    expect "  expected: 100"
    expect 'got: "a"b" (3 bytes)'
    expect "// ??/ in a comment"
    expect "got: (null)"
    expect "  error: out of memory"
    expect "before the crash"
    verdict crashes "Segmentation fault"
    verdict aborts "Aborted"
    verdict exits_early "exit status 0 before the test returned"
    verdict fakes_a_pass "exit status 96 before the test returned"
    verdict no_abort "expected an abort, but the test returned"
    verdict aborts_otherwise 'aborted, but printed no "the expected abort" after expect_abort'
    verdict prints_before_expecting 'aborted, but printed no "the expected abort" after expect_abort'
    verdict crashes_instead "expected an abort, got Segmentation fault"
    verdict fails_then_aborts "a check failed"
    verdict skips_after_a_failure "a check failed"
    verdict checks_in_a_child "a check failed"
    expect "source/runner/bad_test.cove:74: check failed: test::check(test::opaque<int>(1) == 2);"
    verdict checks_through_a_pointer "a check failed"
    expect "source/runner/bad_test.cove:84: check failed: (void)f(test::opaque<int>(1) == 2);"
    verdict requires_in_parentheses "a check failed"
    expect "source/runner/bad_test.cove:88: check failed: (test::require)(test::opaque<int>(1) == 2);"
    verdict exits_after_returning "exit status 3 after the test returned"
    verdict exits_instead "expected an abort, got exit status 3"
    verdict expects_too_much "expect_abort's text is longer than 256 bytes"
    verdict points_stderr_elsewhere \
        "expect_abort cannot tell where the test's output stands: descriptor 2 is not the log cove's runner opened"
    verdict reopens_stderr \
        "expect_abort cannot tell where the test's output stands: descriptor 2 is not the log cove's runner opened"
    verdict reassigns_stderr \
        "expect_abort cannot tell where the test's output stands: the stderr stream does not write to descriptor 2"
    verdict checks_in_a_helper "a check failed"
    test "$(grep -c 'bad_test.cove:92: check failed: static test::Outcome positive' <<<"$out")" = 1
    test "$(grep -c 'bad_test.cove:94: check failed' <<<"$out")" = 0
    verdict cancels_alarm "timed out after 1 s"
    verdict ignores_alarm "timed out after 1 s"
    verdict prints_forever "printed more than 1 MiB"
    expect "skipped: not here"
    [[ $out != *"after a require in parentheses"* ]]
    [[ $out != *"after require"* ]]
    [[ $out != *"after succeeded"* ]]
done

# The exit status, and one test: an exact name wins over the longer ones that contain it, as skips_after_a_failure
# contains skips. Dot-files, such as an editor's lock link, and dot-directories are not test files.
fails "" "$COVE" test --timeout 1 --filter fails_
ln -s nobody@host.1 source/.#limits_test.cove
mkdir source/.hidden
echo 'this is not Cove (' >source/.hidden/broken_test.cove
"$COVE" test --filter limits_test >passing
grep -q '^5 passed, 0 failed, 0 skipped$' passing
rm -r source/.#limits_test.cove source/.hidden
"$COVE" test --filter runner::bad_test::skips | grep -q '^0 passed, 0 failed, 1 skipped$'

# Directly, as under gdb: 0 for a pass, 1 for a failure, 2 with the list for no such test, and an expected abort
# ends by SIGABRT. No results file is left behind by a run of cove test.
build/debug-test/app limits_test::clamps
fails "got: 250" build/debug-test/app runner::bad_test::fails_equal
test "$status" = 1
fails "expected an abort, but the test returned" build/debug-test/app runner::bad_test::no_abort
test "$status" = 1
fails "" build/debug-test/app limits_test::aborts_anyhow
test "$status" = 134
fails "expect_abort's text is longer than 256 bytes" build/debug-test/app runner::bad_test::expects_too_much
test "$status" = 1
fails "limits_test::fakes" build/debug-test/app nothing
test "$status" = 2
"$COVE" test --filter runner::bad_test::fakes_a_pass >/dev/null || true
test -z "$(find build/debug-test -name '*.results')"

# Nothing selected, and what cove test does not take.
fails "no test matches 'nothing'" "$COVE" test --filter nothing
fails "'test' takes no file" "$COVE" test source/limits_test.cove
# A project's test file checked alone is an ordinary module: only a project has test files (spec 7.8).
fails "source/limits_test.cove:20:3: error: [[test]] marks an exported function 'void name()' with a body, at \
the file scope of a *_test.cove file in a project's source root (spec 7.8): 'source/limits_test.cove' is not a \
test file, as the build is of a single file named on the command line, and only a project's build has test files" \
    "$COVE" check source/limits_test.cove
fails "'--' belongs to 'cove run'" "$COVE" test -- x
fails "'--filter' belongs to 'cove test'" "$COVE" build --filter x
fails "needs a positive number" "$COVE" test --timeout 0

# Two runs in one project: the second waits, and each shows every failure's output.
"$COVE" test --filter fails_ >first 2>&1 &
first=$!
"$COVE" test --filter fails_ >second 2>&1 || true
wait "$first" || true

for run in first second; do
    test "$(grep -c 'check failed: ' "$run")" = 6
done

# A process a test leaves behind holds neither the run nor the lock: a run that waited for it would take 30 s or more.
# The timeout leaves a run that builds the new file room on a loaded machine.
cat >source/child_test.cove <<'COVE'
import std::test;
import c "unistd.h";

[[test]] void leaves_child() {
    if (fork() == 0) {
        sleep(30);    // longer than the timeout of the runs below
        _exit(0);
    }
}
COVE
timeout 20 "$COVE" test --filter child_test >child
timeout 20 "$COVE" test --filter child_test >child
rm source/child_test.cove

# A timeout so large that it and the child's grace period would wrap around: the test still gets its time.
cat >source/slow_test.cove <<'COVE'
import std::test;
import c "unistd.h";

[[test]] void sleeps() { sleep(2); }
COVE
"$COVE" test --timeout 4294967292 --filter slow_test | grep -q '^1 passed, 0 failed, 0 skipped$'
rm source/slow_test.cove

# Under the runner a test's process has its alarm, the timeout plus 5 s, and a soft core limit of 0, and stays dumpable,
# so it reads its own /proc/self files, until it expects an abort: then it is not dumpable, so the abort leaves no core
# file even where the user's limit allows one; so is a forked child that expects its abort, which the test judges by
# the child's status. A direct run sets up none of it.
cat >source/process_test.cove <<'COVE'
import std::test;
import std::libc::stdlib;
import c "unistd.h";
import c "sys/resource.h";
import c "sys/prctl.h";
import c "linux/prctl.h";
import c "fcntl.h";
import c "sys/wait.h";

[[test]] void runs_under_the_runner() {
    unsigned left = alarm(0);
    struct rlimit core = {};
    test::check(left > 7 && left <= 12);
    test::check(getrlimit(RLIMIT_CORE, &core) == 0 && core.rlim_cur == 0);
    test::check(prctl(PR_GET_DUMPABLE, 0UL, 0UL, 0UL, 0UL) == 1);
    int own = open("/proc/self/environ", O_RDONLY);
    test::check(own >= 0);
    close(own);
}

[[test]] void aborts_without_a_core() {
    test::expect_abort("");
    test::check(prctl(PR_GET_DUMPABLE, 0UL, 0UL, 0UL, 0UL) == 0);
    abort();
}

[[test]] void marks_a_forked_child() {
    pid_t child = fork();
    int status = 0;

    if (child == 0) {
        test::expect_abort("");
        _exit(prctl(PR_GET_DUMPABLE, 0UL, 0UL, 0UL, 0UL) == 0 ? 0 : 1);    // exit 1 if still dumpable
    }

    test::check(prctl(PR_GET_DUMPABLE, 0UL, 0UL, 0UL, 0UL) == 1);
    test::check(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
COVE
(ulimit -c "$(ulimit -Hc)" && "$COVE" test --timeout 7 --filter process_test) | grep -q '^3 passed, 0 failed, 0 skipped$'
test -z "$(find . -maxdepth 1 \( -name 'core*' -o -name 'qemu_*.core' \))"
fails "check failed" build/debug-test/app process_test::runs_under_the_runner
rm source/process_test.cove

# A normal build neither reads a test file nor needs std::test.
mkdir sys
cp -rL "$(dirname "$(readlink -f "$COVE")")/../lib/cove/." sys/
rm sys/std/test.cove
echo 'this is not Cove (' >source/broken_test.cove
COVE_HOME=$PWD/sys "$COVE" build
fails "cannot find module 'std::test'" env COVE_HOME="$PWD/sys" "$COVE" test
rm source/broken_test.cove

# What a test build rejects. Each case is a project of its own.
# case_fails TEXT FILE CONTENT: cove test fails with TEXT when source/FILE holds CONTENT beside limits.cove.
case_fails() {
    rm -rf case
    mkdir -p case/source
    cp source/limits.cove case/source/
    printf '[project]\nname = "case"\n' >case/cove.project
    printf '%b' "$3" >"case/source/$2"
    (cd case && fails "$1" "$COVE" test)
}

case_fails "no *_test.cove files" other.cove 'int x;\n'
case_fails "no [[test]] functions found" a_test.cove 'int x;\n'
# A mark's error names the first condition its symbol fails (spec 7.8).
marks="a *_test.cove file in a project's source root (spec 7.8)"
case_fails "$marks: 't' takes parameters" a_test.cove '[[test]] void t(int x) { (void)x; }\n'
case_fails "$marks: 't' takes parameters" a_test.cove '[[test]] void t(...) {}\n'
case_fails "$marks: 't' is static" a_test.cove '[[test]] static void t() {}\n'
case_fails "$marks: 't' does not return void" a_test.cove '[[test]] int t() { return 0; }\n'
case_fails "$marks: 't' is generic" a_test.cove '[[test]] void t<T>(T x) { (void)x; }\n'
case_fails "$marks: 't' is in an impl" a_test.cove 'struct S { int x; }\nimpl S { [[test]] void t() {} }\n'
case_fails "$marks: the mark takes no arguments" a_test.cove '[[test("slow")]] void t() {}\n'
case_fails "$marks: 'x' is not a function" a_test.cove '[[test]] int x;\n[[test]] void t() {}\n'
case_fails "$marks: 'u' has no body" a_test.cove '[[test]] void u(void);\n[[test]] void t() {}\n'
printf '[[test]] void f() {}\n' >case/source/util.cove
printf 'import util;\n[[test]] void t() {}\n' >case/source/a_test.cove
# A project's build gives no reason beyond the file's: the single file's reason is not its.
(cd case && fails "source/util.cove:1:3: error: [[test]] marks an exported function 'void name()' with a body, at the \
file scope of $marks: 'source/util.cove' is not a test file" "$COVE" test &&
    [[ $stderr != *"single file"* ]])

# A mark's error stops no later check, and cove check --tests still prints the index.
printf 'struct S { int x; }\n[[test]] static void f(void) {}\n[[test]] void t() { struct S s = {}; (void)s.y; }\n' \
    >case/source/a_test.cove
rm case/source/util.cove
err=$(cd case && "$COVE" test 2>&1 >/dev/null) && exit 1
[[ $err == *"$marks: 'f' is static"* && $err == *"a_test.cove:3:"*"no member named 'y'"* ]]
out=$(cd case && "$COVE" check --tests --index 2>/dev/null) || true
[[ $out == *"source/a_test.cove"* ]]
case_fails "cove test supplies main" a_test.cove '[[test]] void t() {}\nint main() { return 0; }\n'
case_fails "takes no [[export]]" a_test.cove '[[export("time")]] long fake() { return 100; }\n[[test]] void t() {}\n'
case_fails "takes no [[export]]" a_test.cove '[[export("seconds")]] long now = 100;\n[[test]] void t() {}\n'
case_fails "cannot replace 'tag'" a_test.cove \
    'import limits;\nimpl limits::Box<int> { int tag() { return 2; } }\n[[test]] void t() {}\n'
# A test's trait impl on a production instance needs no rule of its own: it is an orphan (spec 3.5).
case_fails "orphan rule" a_test.cove \
    'import limits;\nimpl limits::Source for limits::Box<int> { int next() { return 2; } }\n[[test]] void t() {}\n'
case_fails "this test file has no [[test]] function" a_test.cove 'int x;\n'
# The checks' arguments take no conversion, judged by type, or by value for a constant (spec 7.13).
case_fails "takes no conversion" a_test.cove \
    'import std::test;\n[[test]] void t() { test::equal<int>(test::opaque<unsigned long>(4294967296UL), 0); }\n'
case_fails "takes no conversion" a_test.cove \
    'import std::test;\n[[test]] void t() { test::equal<int>(test::opaque<double>(3.9), 3); }\n'
case_fails "does not hold exactly" a_test.cove \
    'import std::test;\nimport std::libc::stdint;\n[[test]] void t() { test::equal<uint8_t>(test::opaque<uint8_t>(1), UINT8_MAX + 1); }\n'
case_fails "takes no conversion" a_test.cove \
    'import std::test;\n[[test]] void t() { test::equal<bool>(test::opaque<int>(2) != 0, true); }\n'

# Test code otherwise converts as C does, and a constant passes when the type holds it.
printf '%s\n' 'import std::test;' 'import std::libc::stdint;' 'import std::list { List };' '[[test]] void t() {' \
    '    int narrow = test::opaque<long>(5);' '    test::check(narrow == 5);' \
    '    test::equal<uint8_t>(test::opaque<uint8_t>(255), UINT8_MAX);' '    List<int> v = {};' \
    '    test::succeeded(v.push(narrow));' '    test::equal<size_t>(v.len(), 1);' \
    '    test::equal<const void *>(&narrow, &narrow);' '    v.free();' '}' >case/source/a_test.cove
(cd case && "$COVE" test | grep -q '^1 passed, 0 failed, 0 skipped$')
case_fails "does not" a_test.cove \
    'import std::test;\n[[test]] void t() { char *p = nullptr; test::equal<char *>(p, p); }\n'

# An attribute without a prefix is C23's or Cove's.
case_fails "unknown attribute 'tset'" a_test.cove '[[tset]] void u() {}\n[[test]] void t() {}\n'
printf '[[__maybe_unused__]] static int x;\n[[test]] void t() {}\n' >case/source/a_test.cove
(cd case && "$COVE" test | grep -q '^1 passed, 0 failed, 0 skipped$')

# Every [[test]] and [[bench]] mark that no valid test takes is an error at the mark.
valid='\n[[test]] void t() {}\n'
case_fails "[[test]] marks" a_test.cove "void f() { [[test]] int x = 0; (void)x; }$valid"
case_fails "[[test]] marks" a_test.cove "struct [[test]] S { int x; }$valid"
case_fails "[[bench]] marks" a_test.cove "trait T { [[bench]] void m(); }$valid"

# cove test reads every .cove file of the source root that it does not load: a mark there is an error, on the lines
# the C compiler keeps there with the file's own imports, and a file that does not lex fails the run.
printf '[[test]] void t() {}\n' >case/source/a_test.cove
printf '[[test]] void t() {}\n' >case/source/a_tests.cove
err=$(cd case && "$COVE" test 2>&1 >/dev/null) && exit 1
[[ $err == *"source/a_tests.cove:1:3: error: [[test]] marks"*"$marks: 'source/a_tests.cove' is not a test file"* ]]
rm case/source/a_tests.cove
printf '"unterminated\n' >case/source/draft.cove
(cd case && fails "unterminated string literal" "$COVE" test)
rm case/source/draft.cove

# scratch_test CONTENT [OPTIONS]: cove test, with OPTIONS, when source/scratch.cove, which no test imports, holds
# CONTENT; prints its stderr and fails if cove test does.
scratch_test() {
    printf '%b' "$1" >case/source/scratch.cove
    shift
    (cd case && "$COVE" test "$@" 2>&1 >/dev/null)
}
skipped='#if 0\n[[test]] void t() {}\n#endif\n'
scratch_test "$skipped"
if out=$(scratch_test '[[test]] void t() {}\n'); then exit 1; fi
[[ $out == *"source/scratch.cove:1:3: error: [[test]] marks"*"$marks: 'source/scratch.cove' is not a test file"* ]]
if out=$(scratch_test '#ifdef X\n[[test]] void t() {}\n#endif\n' --cflag -DX); then exit 1; fi
[[ $out == *"source/scratch.cove:2:3: error: [[test]] marks"* ]]
scratch_test '#ifdef X\n[[test]] void t() {}\n#endif\n'
if out=$(scratch_test "import missing;\n$skipped"); then exit 1; fi
[[ $out == *"cannot find module 'missing'"* ]]
[[ $out == *"cove test cannot tell whether the [[test]] and [[bench]] marks of 'source/scratch.cove' are compiled"* ]]
scratch_test 'import missing;\nint x;\n'

# A file that does not lex hides no other file's mark, and an error in a module both the test build and the scan load
# is reported once.
printf '"unterminated\n' >case/source/draft.cove
if out=$(scratch_test '[[test]] void t() {}\n'); then exit 1; fi
[[ $out == *"unterminated string literal"* && $out == *"'source/scratch.cove' is not a test file"* ]]
rm case/source/draft.cove
printf '#if 1\n#error shared\n#endif\nint shared_value;\n' >case/source/shared.cove
printf 'import shared;\n[[test]] void t() {}\n' >case/source/a_test.cove
if out=$(scratch_test 'import shared;\n[[test]] void s() {}\n'); then exit 1; fi
[ "$(grep -c 'error: shared' <<<"$out")" -eq 1 ]
rm case/source/scratch.cove case/source/shared.cove
printf '[[test]] void t() {}\n' >case/source/a_test.cove

# A test whose log cannot be written is not started, and cove test says why.
mkdir -p case/build/debug-test/case.0.log
(cd case && fails "cannot start test 'a_test::t': cannot write 'build/debug-test/case.0.log': Is a directory" \
    "$COVE" test)
rmdir case/build/debug-test/case.0.log

# A helper module for tests is a test file without tests: no warning while a test file imports it, and the rules of
# a test file apply to it.
printf 'int seven() { return 7; }\n' >case/source/fixtures_test.cove
printf 'import std::test;\nimport fixtures_test;\n[[test]] void t() { test::equal<int>(fixtures_test::seven(), 7); }\n' \
    >case/source/a_test.cove
(cd case && "$COVE" test >run 2>&1 && grep -q '^1 passed, 0 failed, 0 skipped$' run)
test "$(grep -c 'has no \[\[test\]\] function' case/run)" = 0
printf '[[export("seven")]] int seven() { return 7; }\n' >case/source/fixtures_test.cove
(cd case && fails "takes no [[export]]" "$COVE" test)
printf '[[test]] void t() {}\n' >case/source/a_test.cove
printf 'int seven() { return 7; }\n' >case/source/fixtures_test.cove
(cd case && "$COVE" test 2>&1 | grep -q "fixtures_test.cove:1:1: warning: this test file has no \[\[test\]\] function")

# Test files in a linked directory are found; a link to a directory inside the source root is not followed, and one
# directory reached through two links is an error.
rm -rf case
mkdir -p case/source/runner case/ext
printf '[project]\nname = "case"\n' >case/cove.project
printf 'import std::test;\n[[test]] void t() { test::check(true); }\n' >case/source/runner/a_test.cove
cp case/source/runner/a_test.cove case/ext/linked_test.cove
ln -s ../ext case/source/ext
ln -s runner case/source/again
(cd case && "$COVE" test >run)
grep -q '^ok   ext::linked_test::t ' case/run
grep -q '^2 passed, 0 failed, 0 skipped$' case/run
ln -s ../ext case/source/ext2
(cd case && fails "/case/ext' a second time; link a directory once" "$COVE" test)
rm case/source/ext2
mkdir case/ext/sub
ln -s ../ext/sub case/source/sub
(cd case && fails "/case/ext/sub' a second time; link a directory once" "$COVE" test)

# UBSan's first report ends the test, unless the user's own UBSAN_OPTIONS say otherwise; where clang has its runtime,
# which a build of the project's program tells.
rm -rf case
mkdir -p case/source
printf '[project]\nname = "case"\n[profile.debug]\ncflags = ["-fsanitize=undefined"]\nldflags = ["-fsanitize=undefined"]\n' \
    >case/cove.project
printf 'int main() {\n    return 0;\n}\n' >case/source/main.cove

if (cd case && "$COVE" build >/dev/null 2>&1); then
    rm case/source/main.cove
    printf 'import std::test;\nimport c "limits.h";\n[[test]] void t() {\n    int x = test::opaque<int>(INT_MAX);\n    test::equal<int>(x + 1, 0);\n}\n' \
        >case/source/a_test.cove
    (cd case && fails "" "$COVE" test)
    (cd case && "$COVE" test >run) || true
    grep -q 'FAIL a_test::t (.*): exit status 1 before the test returned' case/run
    grep -q 'runtime error' case/run
    (cd case && UBSAN_OPTIONS=halt_on_error=0 "$COVE" test >run) || true
    grep -q 'FAIL a_test::t (.*): a check failed' case/run
fi

# A header a test file imports compiles as in any build, its narrowing conversion included, while a check's argument
# that would convert still fails.
rm -rf case
mkdir -p case/source
printf '[project]\nname = "case"\n' >case/cove.project
printf 'static inline int narrow(long x) { return x; }\n' >case/source/narrow.h
printf 'import std::test;\nimport c "narrow.h";\nstatic int one() {\n    return 1;\n}\n[[test]] void t() { test::equal<int>(narrow(1), one()); }\n' \
    >case/source/a_test.cove
(cd case && "$COVE" test | grep -q '^1 passed, 0 failed, 0 skipped$')
printf '[[test]] void u() { test::equal<int>(test::opaque<unsigned long>(4294967296UL), 0); }\n' >>case/source/a_test.cove
(cd case && fails "takes no conversion" "$COVE" test)

# A constructor that points descriptor 2 at another file before main: the runner, which made the log, sees that the
# file of expect_abort's offset is not the log, so an "x" printed before the call cannot pass.
rm -rf case
mkdir -p case/source
printf '[project]\nname = "case"\n' >case/cove.project
cat >case/source/a_test.cove <<'COVE'
import std::test;
import c "stdio.h";
import c "stdlib.h";

[[gnu::constructor]] static void early() {
    if (freopen("early.txt", "w", stderr) == nullptr) {
        exit(2);
    }
}

[[test]] void t() {
    printf("x\n");
    test::expect_abort("x");
    abort();
}
COVE
(cd case && "$COVE" test >run) || true
grep -q "^FAIL a_test::t (.*): expect_abort cannot tell where the test's output stands: descriptor 2 is not the log" case/run

# A test that removes its log before it aborts: the runner says it cannot read the log, not that nothing was printed.
cat >case/source/a_test.cove <<'COVE'
import std::test;
import c "stdio.h";
import c "stdlib.h";

[[test]] void t() {
    if (remove("build/debug-test/case.0.log") != 0) {
        exit(2);
    }

    test::expect_abort("x");
    abort();
}
COVE
(cd case && "$COVE" test >run) || true
grep -q "^FAIL a_test::t (.*): cannot read the test's log '.*case.0.log': No such file or directory$" case/run

# [[test]] in a file that is no test file is an error in a normal build too.
printf '[[test]] void never() {}\n' >stray.cove
fails "[[test]] marks" "$COVE" emit stray.cove -d c

# So is an attribute without a prefix that is neither C23's nor Cove's.
printf '[[tset]] void never() {}\n' >stray.cove
fails "unknown attribute" "$COVE" emit stray.cove -d c

# A constant that measures an array of its module, both in the module's header as a test names the constant, whose
# declaration there has the length that only the initializer gives (spec 7.4, 7.9).
rm -rf case
mkdir -p case/source
printf '[project]\nname = "case"\n' >case/cove.project
printf 'int primes[] = { 2, 3, 5 };\nstatic int odd[] = { 1, 3 };\nconstexpr int COUNT = sizeof(primes) / sizeof(primes[0]);\n' \
    >case/source/lib.cove
printf 'import lib;\nimport std::test;\n\n[[test]] void counts() {\n    test::equal<int>(lib::COUNT, 3);\n    test::equal<size_t>(sizeof(lib::odd), 8);\n}\n' \
    >case/source/lib_test.cove
(cd case && "$COVE" test | grep -q '^1 passed, 0 failed, 0 skipped$')
