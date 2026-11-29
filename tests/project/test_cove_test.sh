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
    test::expect_abort();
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
import c "unistd.h";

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

[[test]] void no_abort() { test::expect_abort(); }

[[test]] void fails_then_aborts() {
    test::check(test::opaque<int>(1) == 2);
    test::expect_abort();
    abort();
}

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
    int c, io::Error e = io::stdin.getc();
    test::equal<int>(c, io::EOF);
    test::succeeded(e);
}

[[test]] void skips() { test::skip("not here"); }
COVE

STRICT=(--cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra --cflag -Wstrict-prototypes
    --cflag -Wmissing-prototypes --cflag -Wmissing-declarations --cflag -Wold-style-definition
    --cflag -Wredundant-decls --cflag -Wcast-qual --cflag -Wwrite-strings --cflag -Wundef --cflag -Wformat=2)
probe='int main(void) { double d = 1; auto p = &d; return (int)*p - 1; }'

# expect TEXT: the last run's output contains TEXT.
expect() {
    [[ $out == *"$1"* ]] || { printf 'no "%s" in:\n%.4000s\n' "$1" "$out" >&2; return 1; }
}

for cc in gcc clang; do
    echo "$probe" | "$cc" -std=c2x -pedantic-errors -Werror -fsyntax-only -x c - 2>/dev/null || continue

    for profile in "" --release; do
        # $profile is unquoted on purpose: it is one option or none.
        out=$(timeout 60 "$COVE" test $profile --timeout 1 --cc "$cc" "${STRICT[@]}" </dev/null | cut -c1-300 | uniq)
        expect "4 passed, 14 failed, 1 skipped"
        expect "source/runner/bad_test.cove:9: check failed: test::check(test::opaque<int>(1) == 2);"
        expect "case 7"
        expect "       got: 250"
        expect "  expected: 100"
        expect 'got: "a"b" (3 bytes)'
        expect "// ??/ in a comment"
        expect "got: (null)"
        expect "  error: out of memory"
        expect "before the crash"
        expect "runner::bad_test::exits_early ("
        expect "exited before the test finished"
        expect "no_abort: expected an abort, but the test returned"
        expect "runner::bad_test::cancels_alarm ("
        expect "timed out after 1 s"
        expect "printed more than 1 MiB"
        expect "skipped: not here"
        [[ $out != *"after require"* ]]
        [[ $out != *"after succeeded"* ]]
    done
done

# The exit status, and one test: an exact name wins over the longer ones that contain it, as skips_after_a_failure
# contains skips. Dot-files, such as an editor's lock link, and dot-directories are not test files.
fails "" "$COVE" test --timeout 1 --filter fails_
ln -s nobody@host.1 source/.#limits_test.cove
mkdir source/.hidden
echo 'this is not Cove (' >source/.hidden/broken_test.cove
"$COVE" test --filter limits_test >passing
grep -q '^3 passed, 0 failed, 0 skipped$' passing
rm -r source/.#limits_test.cove source/.hidden
"$COVE" test --filter runner::bad_test::skips | grep -q '^0 passed, 0 failed, 1 skipped$'

# Directly, as under gdb: 0 for a pass, 1 for a failure, 2 with the list for no such test.
build/debug-test/app limits_test::clamps
fails "got: 250" build/debug-test/app runner::bad_test::fails_equal
test "$status" = 1
fails "limits_test::fakes" build/debug-test/app nothing
test "$status" = 2

# Nothing selected, and what cove test does not take.
fails "no test matches 'nothing'" "$COVE" test --filter nothing
fails "'test' takes no file" "$COVE" test source/limits_test.cove
fails "nothing may follow --" "$COVE" test -- x
fails "belong to 'cove test'" "$COVE" build --filter x
fails "needs a positive number" "$COVE" test --timeout 0

# Two runs in one project: the second waits, and each shows every failure's output.
"$COVE" test --filter fails_ >first 2>&1 &
first=$!
"$COVE" test --filter fails_ >second 2>&1 || true
wait "$first" || true

for run in first second; do
    test "$(grep -c 'check failed' "$run")" = 6
done

# A process a test leaves behind holds neither the run nor the lock.
cat >source/child_test.cove <<'COVE'
import std::test;
import c "unistd.h";

[[test]] void leaves_child() {
    if (fork() == 0) {
        sleep(8);    // longer than the timeout of the runs below
        _exit(0);
    }
}
COVE
timeout 6 "$COVE" test --filter child_test >child
timeout 6 "$COVE" test --filter child_test >child
rm source/child_test.cove

# A timeout so large that it and the child's grace period would wrap around: the test still gets its time.
cat >source/slow_test.cove <<'COVE'
import std::test;
import c "unistd.h";

[[test]] void sleeps() { sleep(2); }
COVE
"$COVE" test --timeout 4294967292 --filter slow_test | grep -q '^1 passed, 0 failed, 0 skipped$'
rm source/slow_test.cove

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
    (cd case && fails "$1" "$COVE" test --cc "${CC:-cc}")
}

case_fails "no *_test.cove files" other.cove 'int x;\n'
case_fails "no [[test]] functions found" a_test.cove 'int x;\n'
case_fails "[[test]] marks" a_test.cove '[[test]] void t(int x) { (void)x; }\n'
case_fails "[[test]] marks" a_test.cove '[[test]] static void t() {}\n'
case_fails "[[test]] marks" a_test.cove '[[test]] int t() { return 0; }\n'
case_fails "[[test]] marks" a_test.cove '[[test]] void t<T>(T x) { (void)x; }\n'
case_fails "[[test]] marks" a_test.cove 'struct S { int x; }\nimpl S { [[test]] void t() {} }\n'
case_fails "[[test]] marks" a_test.cove '[[test("slow")]] void t() {}\n'
case_fails "cove test supplies main" a_test.cove '[[test]] void t() {}\nint main() { return 0; }\n'
case_fails "takes no [[export]]" a_test.cove '[[export("time")]] long fake() { return 100; }\n[[test]] void t() {}\n'
case_fails "takes no [[export]]" a_test.cove '[[export("seconds")]] long now = 100;\n[[test]] void t() {}\n'
case_fails "cannot replace 'tag'" a_test.cove \
    'import limits;\nimpl limits::Box<int> { int tag() { return 2; } }\n[[test]] void t() {}\n'
# A test's trait impl on a production instance needs no rule of its own: it is an orphan (spec 3.5).
case_fails "orphan rule" a_test.cove \
    'import limits;\nimpl limits::Source for limits::Box<int> { int next() { return 2; } }\n[[test]] void t() {}\n'
case_fails "this test file has no [[test]] function" a_test.cove 'int x;\n'
case_fails "conversion" a_test.cove \
    'import std::test;\n[[test]] void t() { test::equal<int>(test::opaque<unsigned long>(4294967296UL), 0); }\n'
case_fails "conversion" a_test.cove \
    'import std::test;\n[[test]] void t() { test::equal<int>(test::opaque<double>(3.9), 3); }\n'
case_fails "does not" a_test.cove \
    'import std::test;\n[[test]] void t() { char *p = nullptr; test::equal<char *>(p, p); }\n'

# [[test]] in a file that is no test file is an error in a normal build too.
printf '[[test]] void never() {}\n' >stray.cove
fails "[[test]] marks" "$COVE" emit stray.cove -d c
