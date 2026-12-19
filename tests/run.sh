#!/usr/bin/env bash
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Runs the compiler test suite: tests/run.sh path/to/cove
#
#   tests/run/<name>/     a program; `cove run` on main.cove must print expected.txt
#   tests/errors/<name>/  an invalid program; `cove emit` on main.cove must fail, not by a signal, with the text in `expect` on stderr
#   tests/diagnostics/<name>/  `cove emit` (plus options in an optional `flags` file) must print exactly the diagnostic lines in expected.txt, paths relative to the test directory, and fail only if one is an error, never by a signal
#   tests/deps/<name>.expected   `cove deps` output for tests/run/<name>/main.cove
#   tests/format/<name>/  `cove fmt` must turn main.cove into expected.cove, printing exactly the diagnostic lines of an
#                         optional expected.txt, and `cove fmt --check expected.cove` must succeed and print nothing
#   fmt/std       `cove fmt --check --libraries` in a copy of tests/std must succeed and print nothing: std and its tests
#                 are formatted
#   tests/std/    std's behaviour tests; `cove test` must pass in debug, in release and in release with asserts, each
#                 running every test, and only release, which has no asserts, skipping some; and in debug once more in a
#                 copy built with UndefinedBehaviorSanitizer (std-ubsan), which needs clang's sanitizer runtime; and in
#                 release with asserts and the host's wider instruction sets, so the target files' #ifdef branches run,
#                 x86-64-v4 with VPCLMULQDQ and VPOPCNTDQ among them for CRC-32's constant 512-bit fold and the bit
#                 set's VPOPCNTDQ count, a SKIP line instead when the processor lacks them, "this processor lacks
#                 <features>", which for that set tells the developer that CRC-32's 512-bit fold and the VPOPCNTDQ count
#                 went untested as constant choices, and on x86-64 twice with COVE_STD_NO_RUNTIME_SIMD, so std's
#                 choices with run-time selection off run too; and for AArch64 (debug, release with asserts, and with its
#                 CRC32 instructions) and RISC-V 64 (debug, release with asserts), other than the host's architecture,
#                 in copies built with --target=<triple> and run under QEMU's user mode, a SKIP line instead, with the
#                 tool's first line, when the C compiler cannot build an empty program for the target or the machine
#                 cannot run it
#   tests/simdutf/  std::text::simdutf's tests; cove test in debug and release, a SKIP line instead when cove reports
#                   that pkg-config cannot give simdutf as std::text::simdutf::raw requires it
#   tests/project/test_<name>.sh  a bash script run with `bash -e` and $COVE set, in a fresh copy of tests/project/fixture
#   tests/profile/  with python3, tools/perf2cpuprofile.py must turn perf-script.txt into expected.cpuprofile and
#                   flat-script.txt (perf record without --call-graph) into flat.cpuprofile, with hello.cove-names
#                   beside the recorded executable's path; keep C names and say so without that file, or without
#                   dso fields; and find no samples in no input or in default-script.txt (perf script without -F)
#   tools/fmt/gen_pow10.py  with python3, must write lib/std/fmt/pow10.cove as it is committed
#   tools/docs/prose_check.py  with python3, must print tests/docs/expected.txt for before.md and after.md, lost.txt
#                              with --before, and keep everything of a file compared with itself
#   tools/style_check.py  with python3, must print tests/style/expected.txt for bad.cove, nothing for good.cove or lib/
#   tools/docs/gen_api.py  with python3, must find every doc comment of lib/ in its layout (--doc-format) and write
#                          docs/api/ as it is committed, and every Example: block of lib/'s doc comments must build
#                          as a module of one project (--examples), each a SKIP line instead
#                          when cove reports that pkg-config cannot give a package a module of lib/ requires, and pass
#                          its docstrings' examples (python3 -m doctest)
#   README.md, docs/*.md, docs/*/*.md  every fence names its language, and each whole-file ```cove block compiles
#   mkdocs.yml   with MKDOCS set, `mkdocs build --strict` must succeed (make test sets it once `make docs` has run)
#
# The checks run JOBS at a time (default: the CPU count, at most 4), each in a background shell with a directory of its
# own, $work. Each check appends a line per result to one file, which the run prints as the lines come, so they are in
# the order the results end: `ok   <name> (<time>)`, `FAIL <name> (<time>)` or `SKIP <name> (<time>): <reason>`.
# A result's time runs from its check's start or its previous result, so the wait for a free slot is left out, and
# each of std's runs, one check started first, shows its own. A failure's output is printed at the end, in a Failures
# section before the totals, or under its line with FAILURES=now. The last line gives the counts and the run's time;
# a run ended early, by Ctrl-C for one, still prints the failures and counts it has, and says that it ended early.
#
# A report of the AddressSanitizer that a debug_checked cove is built with ends cove by a signal, which every check here
# counts as a failure, so an error test or a skip no longer takes ASan's exit status 1 for the failure it expects;
# `fails` of tests/project/lib.sh, which a signal may satisfy, tells the report by its text.

set -u

# The developer's own module search path, pkg-config program, UBSan and QEMU options must not change the results.
unset COVE_PATH COVE_HOME PKG_CONFIG UBSAN_OPTIONS "${!QEMU_@}"
# ASan's abort_on_error=1 makes its report end cove by SIGABRT. It comes after the developer's own ASAN_OPTIONS, which
# stay, as a later option wins; the generated programs are not built with ASan and do not read it.
export ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}abort_on_error=1"

COVE=$(realpath "$1")
cd "$(dirname "$0")/.."

# How many checks run at once unless JOBS says: the CPU count, at most this. With four, a run on a 24-CPU, 16 GB machine
# took 17.5 minutes and peaked at 3.1 GB, std's check alone taking about 17, so more checks at once cannot end the run
# sooner and only use more memory (plans/implemented/parallel-make-test.md, Addendum).
MAX_DEFAULT_JOBS=4
JOBS=${JOBS:-$(($(nproc) < MAX_DEFAULT_JOBS ? $(nproc) : MAX_DEFAULT_JOBS))}

# 10# reads a leading zero as decimal, not octal.
if ! [[ $JOBS =~ ^[0-9]+$ ]] || ((10#$JOBS == 0)); then
    echo "tests/run.sh: JOBS must be a positive whole number, not '$JOBS'" >&2
    exit 2
fi

JOBS=$((10#$JOBS))

# Where a failing check's output goes: at the end, in a Failures section before the totals, or now, under its line.
FAILURES=${FAILURES:-end}

if [ "$FAILURES" != end ] && [ "$FAILURES" != now ]; then
    echo "tests/run.sh: FAILURES must be end or now, not '$FAILURES'" >&2
    exit 2
fi

# Prints the time since the machine started in hundredths of a second, /proc/uptime's first field without its point
# (10# reads the leading zeros of the first second as decimal): a clock that a change of the date cannot move, unlike
# EPOCHREALTIME, which WSL steps back by a second at a time.
clock() {
    local uptime _

    read -r uptime _ </proc/uptime
    echo $((10#${uptime/./}))
}

run_start=$(clock)    # the time the run started
# 1 once every check has reported, so the totals can say when the run ended early.
finished=0

# Ends the process $1 and every process under it: a check's shell, its cove and what cove runs.
end_tree() {
    local children child

    children=$(pgrep -P "$1")
    kill "$1" 2>/dev/null
    for child in $children; do
        end_tree "$child"
    done
}

TMP=$(mktemp -d)
: >"$TMP/results"

# cove run keeps its builds under XDG_CACHE_HOME; the tests must not read or fill the developer's. It is the one
# directory the checks share: cove run keeps a build directory per entry file, and no two checks run the same one.
export XDG_CACHE_HOME="$TMP/cache"

# The generated C must be free of diagnostics: C23 requires one for every constraint violation, and a warning counts.
# Beyond C23's own, the compiler's common warnings (-Wall -Wextra) and checks for declarations and qualifiers that
# generated C could get wrong. -Wshadow and -Wconversion are left out: tests shadow and convert on purpose.
STRICT_C=(--cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra --cflag -Wstrict-prototypes
    --cflag -Wmissing-prototypes --cflag -Wmissing-declarations --cflag -Wold-style-definition
    --cflag -Wredundant-decls --cflag -Wcast-qual --cflag -Wwrite-strings --cflag -Wundef --cflag -Wformat=2)

# Bash reports a process killed by a signal as status 128 plus the signal's number. An error test must not pass when an
# abort or a crash in cove follows the diagnostic it expects.
FIRST_SIGNAL_STATUS=128

# Prints $1, a time in hundredths of a second, as a result line shows it: tenths of a second under a minute, else
# minutes and seconds, each rounded to the nearest. 600 tenths are a minute.
format_time() {
    local tenths=$((($1 + 5) / 10)) seconds=$((($1 + 50) / 100))

    if ((tenths < 600)); then
        printf '%d.%d s' $((tenths / 10)) $((tenths % 10))
    else
        printf '%d min %d s' $((seconds / 60)) $((seconds % 60))
    fi
}

# Sets $took to the time since $mark, when the running check started or gave its previous result, and moves $mark to
# now, so each result of a check of several gets the time of its own piece.
take_time() {
    local now=$(clock)

    took=$(format_time $((now - mark)))
    mark=$now
}

# A check reports by printing a line per result, never by counting, as it runs in a shell of its own; print_results
# counts them. $1 is the passing check's name.
report_pass() {
    take_time
    echo "ok   $1 ($took)"
}

# Prints the failing check's name, $1, with its time and, after a tab, the file holding $work/stderr, indented, which
# print_results prints at the end or under the line. The file ends with a newline even where $work/stderr does not
# ($a\), so the next result starts a line of its own.
report_failure() {
    local output

    take_time
    output=$(mktemp "$TMP/failure.XXXXXX")
    sed -e 's/^/    /' -e '$a\' "$work/stderr" >"$output"
    printf 'FAIL %s (%s)\t%s\n' "$1" "$took" "$output"
}

# A check this machine cannot run is said, with why, and counted, never silent. $1 is its name, $2 the reason.
report_skip() {
    take_time
    echo "SKIP $1 ($took): $2"
}

# Prints "<line> <path>" per whole file of a Markdown document: a ```cove block starting `// <path>.cove`.
# Writes the block, without the indentation of its fence, to $work/block<line>. Prints "<line> -" for an opening fence
# without a known language. $1 is the document.
extract_whole_files() {
    awk -v tmp="$work" '
        !fence && match($0, /^ *```/) {
            fence = 1
            indent = RLENGTH - 3    # the fence is its indentation and three backticks
            start = NR
            lang = substr($0, RLENGTH + 1)
            path = ""
            if (lang !~ /^(cove|c|sh|console|toml|text|yaml|dockerfile|json)$/) print NR " -"
            next
        }
        fence && /^ *```$/ { fence = 0; if (path != "") { close(file); print start " " path }; next }
        fence {
            line = $0
            for (i = 0; i < indent && substr(line, 1, 1) == " "; i++) line = substr(line, 2)
            if (NR == start + 1 && lang == "cove" && line ~ /^\/\/ [A-Za-z0-9_\/]+\.cove$/) {
                path = substr(line, 4)    # after "// ", three characters
                file = tmp "/block" start
            }
            if (path != "") print line > file
        }
    ' "$1"
}

# std's behaviour tests, every run of them one after another, as they share copies and the later runs are judged by
# the count of the first.
check_std() {
    local std_tests std_runs wide crc v2 v3 v4 entry needs flags missing flag cross hint triple run dir options name
    local release qemu ran

    # Copies, so cove test writes its build directory and its tests their files outside the tree. -UNDEBUG: optimized
    # code with the asserts that release leaves out. std-ubsan compiles and links every module, std's included, with
    # UndefinedBehaviorSanitizer, so that its first report fails the test (docs/build/testing.md, Testing); the flags go
    # in cove.project, as a project's --cflag does not reach the link.
    cp -r tests/std "$work/std"
    cp -r tests/std "$work/std-ubsan"
    printf '\n[build]\ncflags = ["-fsanitize=undefined"]\nldflags = ["-fsanitize=undefined"]\n' >>"$work/std-ubsan/cove.project"
    std_tests=""    # how many tests the debug run, the first, ran; each later run must run as many
    std_runs=("std" "std --release" "std --release --cflag -UNDEBUG" "std-ubsan")

    # Then as release with asserts once per wider instruction set level the host has, so the #ifdef branches of std's
    # target files run (.agents/ssot/simd-in-std.md), judged like the -UNDEBUG run. Each entry is the /proc/cpuinfo flags
    # it needs, a bar, and the C flags. The flags needed are every feature the C flags let the compiler use: on x86-64,
    # the x86-64-v2 level's (the SSSE3 branches) and the x86-64-v3 level's (the AVX2 ones) as the psABI lists them, in
    # /proc/cpuinfo's names (pni is SSE3, abm LZCNT), and PCLMULQDQ; and x86-64-v4's AVX-512 features with VPCLMULQDQ,
    # which make CRC-32's fold_kind the constant 512-bit fold, and VPOPCNTDQ, which makes the bit set's popcount kernel
    # the constant vpopcntq one. CRC-32's and the popcount's tests run every kernel the processor has whatever the flags,
    # so the SKIP line of that entry, which prints "this processor lacks <features>" like the others, tells the
    # developer that CRC-32's 512-bit fold and the popcount's vpopcntq kernel went untested on this processor. The last
    # two entries define COVE_STD_NO_RUNTIME_SIMD, so that the choices std makes with run-time selection off run too:
    # with no flags, the portable code and SSE2 everywhere; with x86-64-v2 and PCLMULQDQ, the SSSE3 UTF-8 kernel and the
    # 128-bit fold as constants. An empty needs list checks nothing.
    wide=()
    crc="-march=armv8-a+crc"    # AArch64's CRC32 instructions, in the native run here and the cross run below
    v2="cx16 lahf_lm popcnt pni sse4_1 sse4_2 ssse3"
    v3="$v2 avx avx2 bmi1 bmi2 f16c fma abm movbe xsave"
    v4="$v3 pclmulqdq vpclmulqdq avx512f avx512bw avx512cd avx512dq avx512vl avx512_vpopcntdq"
    case "$(uname -m)" in
        x86_64)
            wide=("$v2|-march=x86-64-v2" "$v3 pclmulqdq|-march=x86-64-v3 -mpclmul"
                "$v4|-march=x86-64-v4 -mvpclmulqdq -mavx512vpopcntdq"
                "|-DCOVE_STD_NO_RUNTIME_SIMD" "$v2 pclmulqdq|-march=x86-64-v2 -mpclmul -DCOVE_STD_NO_RUNTIME_SIMD")
            ;;
        aarch64) wide=("crc32|$crc") ;;
    esac

    for entry in "${wide[@]}"; do
        needs=${entry%%|*}
        flags=${entry#*|}
        missing=""

        for flag in $needs; do
            grep -E '^(flags|Features)[[:space:]]*:' /proc/cpuinfo | grep -qw -- "$flag" || missing+=" $flag"
        done

        if [ -n "$missing" ]; then
            report_skip "std $flags" "this processor lacks$missing"
        else
            # $flags is unquoted on purpose: each of its flags gets its own --cflag.
            std_runs+=("std --release --cflag -UNDEBUG$(printf ' --cflag %s' $flags)")
        fi
    done

    # Then on the other 64-bit architectures std supports, AArch64 with its target files and RISC-V 64 with the portable
    # code, each in a copy built with --target=<triple> in cove.project, as a project's --cflag does not reach the link,
    # and run through QEMU's user mode, which binfmt_misc starts for each test's executable, with QEMU_LD_PREFIX naming
    # where the target's C library is and QEMU_CPU=max for its optional instructions. Each entry is a triple, a bar, and
    # the flags of its wider run, if any ($crc, as natively above). The host's own architecture is left out, as the runs
    # above test it. An empty program is built and run first: it uses neither std nor a target file, so where the C
    # compiler fails to build it or it fails to run, the cross linker, C library, libgcc or emulator is usually missing,
    # and a SKIP line quotes the tool's first line; any other failure of cove to build it is a FAIL.
    printf 'int main(void) {\n    return 0;\n}\n' >"$work/empty.cove"
    cross=("aarch64-linux-gnu|$crc" "riscv64-linux-gnu|")
    hint="docs/build/compiling.md (Instruction sets) names the packages"

    for entry in "${cross[@]}"; do
        triple=${entry%%|*}
        flags=${entry#*|}
        [ "${triple%%-*}" == "$(uname -m)" ] && continue

        if ! "$COVE" build --cflag "--target=$triple" "$work/empty.cove" -d "$work/empty-c" -o "$work/empty" \
            </dev/null >"$work/stderr" 2>&1; then
            # Only the C compiler's own failure, as cove reports it, means a missing piece; any other failure of cove, a
            # crash after that report included, is one. PIPESTATUS still holds cove's status, which the ! does not
            # change.
            if ((PIPESTATUS[0] < FIRST_SIGNAL_STATUS)) && grep -q "C compiler '.*' failed (exit status" "$work/stderr"; then
                report_skip "std-$triple" "cove cannot build an empty program for it: $(head -n 1 "$work/stderr"); $hint"
            else
                report_failure "std-$triple"
            fi
            continue
        fi

        # PIPESTATUS holds the program's status, as above.
        if ! QEMU_LD_PREFIX="/usr/$triple" QEMU_CPU=max "$work/empty" </dev/null >"$work/stderr" 2>&1; then
            report_skip "std-$triple" \
                "this machine cannot run its programs (exit status ${PIPESTATUS[0]}): $(head -n 1 "$work/stderr"); $hint"
        else
            cp -r tests/std "$work/std-$triple"
            printf '\n[build]\ncflags = ["--target=%s"]\nldflags = ["--target=%s"]\n' "$triple" "$triple" \
                >>"$work/std-$triple/cove.project"
            std_runs+=("std-$triple" "std-$triple --release --cflag -UNDEBUG")
            # $flags is unquoted on purpose: each of its flags gets its own --cflag.
            [ -n "$flags" ] && std_runs+=("std-$triple --release --cflag -UNDEBUG$(printf ' --cflag %s' $flags)")
        fi
    done

    for run in "${std_runs[@]}"; do
        read -r dir options <<<"$run"    # the copy to test in, then zero or more options
        name="$dir ${options:-debug}"
        # Only plain --release removes the asserts, so only it skips the tests that need them, and it must skip some
        # and pass the rest.
        release=0
        [ "$options" == "--release" ] && release=1
        qemu=()    # a cross copy's executables run under QEMU (above)
        limit=()
        # An emulated test runs several times slower, beside the other checks' on a loaded machine, so a cross copy's
        # tests get 60 s each rather than cove's default 10.
        [[ $dir == std-*-linux-gnu ]] && qemu=("QEMU_LD_PREFIX=/usr/${dir#std-}" QEMU_CPU=max) && limit=(--timeout 60)

        # $options is unquoted on purpose: it holds zero or more separate options.
        if (cd "$work/$dir" && env "${qemu[@]}" "$COVE" test $options "${limit[@]}" -Werror "${STRICT_C[@]}") \
            </dev/null >"$work/stderr" 2>&1 &&
            [[ $(tail -n 1 "$work/stderr") =~ ^([0-9]+)\ passed,\ 0\ failed,\ ([0-9]+)\ skipped$ ]] &&
            ran=$((BASH_REMATCH[1] + BASH_REMATCH[2])) && std_tests=${std_tests:-$ran} &&
            ((BASH_REMATCH[1] > 0 && ran == std_tests && (BASH_REMATCH[2] > 0) == release)); then
            report_pass "$name"
        else
            report_failure "$name"
        fi
    done
}

# std::text::simdutf's tests are a project of their own: cove test builds a project's test files into one program,
# which needs the flags of every package it imports, so in tests/std they would fail all of std's tests where simdutf
# is missing. The binding has no asserts, so it runs in debug and release only, and neither run skips a test. The
# version it needs lives in raw's import line only: where cove reports that pkg-config cannot give simdutf as that line
# requires it, the tests are skipped with cove's line; any other failure is one.
check_simdutf() {
    local simdutf_tests options name status

    cp -r tests/simdutf "$work/simdutf"
    simdutf_tests=""    # how many tests the debug run, the first, passed; the release run must pass as many

    for options in "" "--release"; do
        name="simdutf ${options:-debug}"

        # $options is unquoted on purpose: it holds zero or more separate options.
        (cd "$work/simdutf" && "$COVE" test $options -Werror "${STRICT_C[@]}") </dev/null >"$work/stderr" 2>&1
        status=$?

        if [ $status -eq 0 ] && [[ $(tail -n 1 "$work/stderr") =~ ^([1-9][0-9]*)\ passed,\ 0\ failed,\ 0\ skipped$ ]] &&
            simdutf_tests=${simdutf_tests:-${BASH_REMATCH[1]}} && ((BASH_REMATCH[1] == simdutf_tests)); then
            report_pass "$name"
        # The debug run, the first, fails this way where pkg-config finds no simdutf that meets raw's import line; a
        # crash after that report is a failure.
        elif [ -z "$options" ] && [ $status -lt $FIRST_SIGNAL_STATUS ] &&
            grep -q "cannot get the flags of package 'simdutf'" "$work/stderr"; then
            report_skip simdutf "std::text::simdutf is not tested: $(sed -n "s/^cove: error: \(cannot get the flags of package 'simdutf'.*\)/\1/p" "$work/stderr"); 'make simdutf' builds it (docs/build/projects.md)"
            break
        else
            report_failure "$name"
        fi
    done
}

# A program of tests/run: `cove run` must print its expected.txt. $1 is its directory.
check_run() {
    local dir=$1 actual
    local name="run/$(basename "$dir")"
    actual=$("$COVE" run "${STRICT_C[@]}" "$dir/main.cove" 2>"$work/stderr")

    if [ $? -eq 0 ] && [ "$actual" == "$(cat "$dir/expected.txt")" ]; then
        report_pass "$name"
    else
        diff <(echo "$actual") "$dir/expected.txt" >>"$work/stderr"
        report_failure "$name"
    fi
}

# An invalid program of tests/errors: `cove emit` must fail, not by a signal, with the text in its expect file. $1 is
# its directory.
check_error() {
    local dir=$1 status
    local name="errors/$(basename "$dir")"
    "$COVE" emit "$dir/main.cove" -d "$work/out" >/dev/null 2>"$work/stderr"
    status=$?

    if [ $status -ne 0 ] && [ $status -lt $FIRST_SIGNAL_STATUS ] &&
        grep -qF -- "$(cat "$dir/expect")" "$work/stderr"; then
        report_pass "$name"
    else
        echo "expected failure containing: $(cat "$dir/expect")" >>"$work/stderr"
        report_failure "$name"
    fi
}

# A program of tests/diagnostics: `cove emit` must print exactly the diagnostic lines of its expected.txt. $1 is its
# directory.
check_diagnostic() {
    local dir=$1 flags status actual should_fail
    local name="diagnostics/$(basename "$dir")"
    flags=$(cat "$dir/flags" 2>/dev/null)

    # $flags is unquoted on purpose: it holds zero or more separate options.
    "$COVE" emit "$dir/main.cove" -d "$work/out" $flags >/dev/null 2>"$work/stderr"
    status=$?
    actual=$(grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' "$work/stderr" | sed "s|^$dir||")
    should_fail=0
    grep -q ': error: ' "$dir/expected.txt" && should_fail=1

    if [ "$actual" == "$(cat "$dir/expected.txt")" ] && [ $((status != 0)) -eq $should_fail ] &&
        [ $status -lt $FIRST_SIGNAL_STATUS ]; then
        report_pass "$name"
    else
        diff <(echo "$actual") "$dir/expected.txt" >>"$work/stderr"
        report_failure "$name"
    fi
}

# A fixture of tests/format: `cove fmt` must turn main.cove into expected.cove with the diagnostic lines of its optional
# expected.txt, and leave expected.cove as it is, which `--check` tells by printing nothing. $1 is its directory.
check_format() {
    local dir=$1 actual
    local name="format/$(basename "$dir")"
    cp -r "$dir" "$work/fixture"
    (cd "$work/fixture" && "$COVE" fmt main.cove) >/dev/null 2>"$work/stderr"
    actual=$(grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' "$work/stderr")

    if [ "$actual" == "$(cat "$dir/expected.txt" 2>/dev/null)" ] &&
        diff "$work/fixture/main.cove" "$dir/expected.cove" >>"$work/stderr" &&
        (cd "$work/fixture" && "$COVE" fmt --check expected.cove) >"$work/out" 2>>"$work/stderr" &&
        [ ! -s "$work/out" ]; then
        report_pass "$name"
    else
        cat "$work/out" >>"$work/stderr" 2>/dev/null
        report_failure "$name"
    fi
}

# std and its tests are formatted: `cove fmt --check --libraries` in a copy of tests/std, which reads every module of
# lib/std that a test imports, must succeed and print nothing.
check_fmt_std() {
    cp -r tests/std "$work/std"

    if (cd "$work/std" && "$COVE" fmt --check --libraries) >"$work/out" 2>"$work/stderr" && [ ! -s "$work/out" ]; then
        report_pass fmt/std
    else
        cat "$work/out" >>"$work/stderr"
        report_failure fmt/std
    fi
}

# `cove deps` of a tests/run program must print its tests/deps file, $1.
check_deps() {
    local expected=$1
    local name="deps/$(basename "$expected" .expected)"

    if "$COVE" deps "tests/run/$(basename "$expected" .expected)/main.cove" >"$work/actual" 2>"$work/stderr" &&
        diff "$work/actual" "$expected" >>"$work/stderr"; then
        report_pass "$name"
    else
        report_failure "$name"
    fi
}

# A project script, $1, must succeed with `bash -e` in a copy of the fixture of its own, $work/project.
check_project() {
    local script=$1
    local name="project/$(basename "$script" .sh)" path="$PWD/$script"
    cp -r tests/project/fixture "$work/project"

    if (cd "$work/project" && COVE="$COVE" bash -e "$path") >"$work/stderr" 2>&1; then
        report_pass "$name"
    else
        report_failure "$name"
    fi
}

# Every fence of a document, $1, names its language, and each whole file in it compiles. Whole files go in order into
# one directory, $work/tree, so a later one imports an earlier one; a test file is checked in a project's test build,
# one with main is built, any other is only emitted, all with -Werror.
check_doc() {
    local doc=$1 tree="$work/tree" line path name file

    # A file, not a process substitution, so a failing awk fails the run.
    if ! extract_whole_files "$doc" >"$work/blocks" 2>"$work/stderr"; then
        report_failure "$doc"
        return
    fi

    while read -r line path; do
        name="$doc:$line"

        if [ "$path" == "-" ]; then
            echo "a code block needs a language after the backticks: cove, c, sh, console, toml, text, yaml, dockerfile or json" >"$work/stderr"
            report_failure "$name"
            continue
        fi

        file="$tree/$path"
        mkdir -p "$(dirname "$file")"
        cp "$work/block$line" "$file"

        # Only a project has test files (spec 7.8): a test file is checked in a project whose source root holds the
        # document's files so far, in its test build.
        if [[ $path == *_test.cove ]]; then
            rm -rf "$work/doc-project" && mkdir -p "$work/doc-project/source" && cp -r "$tree/." "$work/doc-project/source"
            printf '[project]\nname = "doc"\n' >"$work/doc-project/cove.project"
            (cd "$work/doc-project" && "$COVE" check --tests -Werror) </dev/null >/dev/null 2>"$work/stderr"
        elif grep -q '^int main(' "$file"; then
            "$COVE" build "$file" --root "$tree" -d "$work/doc-c" -o "$work/doc-exe" -Werror "${STRICT_C[@]}" </dev/null >/dev/null 2>"$work/stderr"
        else
            "$COVE" emit "$file" --root "$tree" -d "$work/doc-c" -Werror </dev/null >/dev/null 2>"$work/stderr"
        fi

        if [ $? -eq 0 ]; then
            report_pass "$name"
        else
            report_failure "$name"
        fi
    done <"$work/blocks"
}

# The profile converter (docs/profiling.md) on a recorded `perf script` text, so it needs no perf; started with python3
# only, as the converter is Python. The recorded executable's path becomes $work/bin/hello, beside which its names file
# is. Then std::fmt's table of powers of ten, also written by Python, the documents' prose checker on its fixtures,
# the code conventions' style checker on its fixtures and lib/, and the examples in the docstrings of the API
# reference's generator.
check_profile() {
    local recorded subject

    mkdir -p "$work/bin"
    cp tests/profile/hello.cove-names "$work/bin/hello.cove-names"
    recorded='s|(/work/hello/build/release/hello)$|('"$work"'/bin/hello)|'

    if sed "$recorded" tests/profile/perf-script.txt | python3 tools/perf2cpuprofile.py >"$work/profile" 2>"$work/stderr" &&
        diff <(python3 -m json.tool "$work/profile") tests/profile/expected.cpuprofile >>"$work/stderr"; then
        report_pass profile/convert
    else
        report_failure profile/convert
    fi

    if sed "$recorded" tests/profile/flat-script.txt | python3 tools/perf2cpuprofile.py >"$work/profile" 2>"$work/stderr" &&
        diff <(python3 -m json.tool "$work/profile") tests/profile/flat.cpuprofile >>"$work/stderr"; then
        report_pass profile/flat
    else
        report_failure profile/flat
    fi

    # Without a names file beside the executable, and without the dso field, frames keep their C names, and a note says
    # why.
    if python3 tools/perf2cpuprofile.py <tests/profile/perf-script.txt >"$work/profile" 2>"$work/stderr" &&
        grep -qF '"functionName":"geo__Vec__weight"' "$work/profile" &&
        grep -qxF '/work/hello/build/release/hello: no names file /work/hello/build/release/hello.cove-names, so its functions keep their C names' "$work/stderr"; then
        report_pass profile/unnamed
    else
        report_failure profile/unnamed
    fi

    if sed 's/ ([^()]*)$//' tests/profile/perf-script.txt | python3 tools/perf2cpuprofile.py >"$work/profile" 2>"$work/stderr" &&
        grep -qF '"functionName":"geo__Vec__weight"' "$work/profile" &&
        grep -qxF 'no frame names its executable: run perf script with -F time,ip,sym,dso,srcline --full-source-path' "$work/stderr"; then
        report_pass profile/no-dso
    else
        report_failure profile/no-dso
    fi

    if ! python3 tools/perf2cpuprofile.py </dev/null >/dev/null 2>"$work/stderr" && grep -q 'no samples' "$work/stderr"; then
        report_pass profile/no-samples
    else
        report_failure profile/no-samples
    fi

    if ! python3 tools/perf2cpuprofile.py <tests/profile/default-script.txt >/dev/null 2>"$work/stderr" &&
        grep -q 'no samples' "$work/stderr"; then
        report_pass profile/default
    else
        report_failure profile/default
    fi

    # std::fmt's table of powers of ten is what its generator writes.
    if { python3 tools/fmt/gen_pow10.py | cmp - lib/std/fmt/pow10.cove; } >"$work/stderr" 2>&1; then
        report_pass "fmt pow10 table"
    else
        report_failure "fmt pow10 table"
    fi

    # The documents' prose checker (WRITING.md): its worklist of two fixtures, what the second lacks of the first,
    # and a file compared with itself.
    if python3 tools/docs/prose_check.py tests/docs/before.md tests/docs/after.md >"$work/prose" 2>"$work/stderr" &&
        diff "$work/prose" tests/docs/expected.txt >>"$work/stderr"; then
        report_pass prose/worklist
    else
        report_failure prose/worklist
    fi

    if ! python3 tools/docs/prose_check.py --before tests/docs/before.md tests/docs/after.md >"$work/prose" 2>"$work/stderr" &&
        diff "$work/prose" tests/docs/lost.txt >>"$work/stderr"; then
        report_pass prose/lost
    else
        report_failure prose/lost
    fi

    if python3 tools/docs/prose_check.py --before tests/docs/before.md tests/docs/before.md >"$work/prose" 2>"$work/stderr" &&
        grep -qxF 'tests/docs/before.md keeps every heading, code block, link, code span and number of tests/docs/before.md' "$work/prose"; then
        report_pass prose/kept
    else
        report_failure prose/kept
    fi

    # The style checker (docs/conventions.md): a finding of each rule, none among the exceptions, and none in lib/.
    if ! python3 tools/style_check.py tests/style/bad.cove >"$work/style" 2>"$work/stderr" &&
        diff "$work/style" tests/style/expected.txt >>"$work/stderr"; then
        report_pass style/fixture
    else
        report_failure style/fixture
    fi

    for subject in good:tests/style/good.cove lib:lib; do
        if python3 tools/style_check.py "${subject#*:}" >"$work/stderr" 2>&1; then
            report_pass "style/${subject%%:*}"
        else
            report_failure "style/${subject%%:*}"
        fi
    done

    if python3 -B -m doctest tools/docs/gen_api.py >"$work/stderr" 2>&1; then
        report_pass api/doctest
    else
        report_failure api/doctest
    fi
}

# Reports the check $1, whose run of tools/docs/gen_api.py failed with $work/stderr. The generator's program imports
# every module, std::text::simdutf's too, so where cove reports that pkg-config cannot give a package that a module
# requires, the check is skipped with cove's line, as simdutf's tests are, saying $2, what is not done; any other
# failure, a crash of cove's included, is one.
report_gen_api_failure() {
    if grep -q "^cove: error: cannot get the flags of package" "$work/stderr" &&
        ! grep -q "^cove ended by signal" "$work/stderr"; then
        report_skip "$1" "$2: $(sed -n "s/^cove: error: \(cannot get the flags of package .*\)/\1/p" "$work/stderr" | head -n 1)"
    else
        report_failure "$1"
    fi
}

# The API reference, docs/api/, is what tools/docs/gen_api.py writes from lib/, after it finds every doc comment there
# in its layout.
check_api_docs() {
    if python3 tools/docs/gen_api.py --check "$COVE" </dev/null >"$work/stderr" 2>&1; then
        report_pass api-docs
    else
        report_gen_api_failure api-docs "the API reference is not checked"
    fi
}

# The doc statements of std::posix marked `optional` hold their layouts in a build whose flags declare their names:
# `-D_GNU_SOURCE` declares every name that Cove's default flags leave out, those of one architecture apart, which the
# default build of their own architecture checks.
check_api_posix_gnu() {
    if python3 tools/docs/gen_api.py --doc-format --cflag -D_GNU_SOURCE "$COVE" std::posix \
        </dev/null >"$work/stderr" 2>&1; then
        report_pass api/posix-gnu
    else
        report_gen_api_failure api/posix-gnu "std::posix's optional doc statements are not checked"
    fi
}

# Every Example: block of lib/'s doc comments compiles (docs/conventions.md, Examples and Markdown): gen_api.py writes
# each into a module of one project, built with the strict C flags as a document's whole file with main is. A failure
# names the doc comment of each example cove's diagnostics name, from the example's first line.
check_api_examples() {
    local example

    if ! python3 tools/docs/gen_api.py --examples "$COVE" "$work/examples" </dev/null >"$work/stderr" 2>&1; then
        report_gen_api_failure api/examples "lib/'s examples are not built"
    elif (cd "$work/examples" && "$COVE" build -Werror "${STRICT_C[@]}") </dev/null >/dev/null 2>"$work/stderr"; then
        report_pass api/examples
    else
        for example in $(grep -o 'example_[0-9]*\.cove' "$work/stderr" | sort -u); do
            echo "$example is the example whose fence opens at $(head -n 1 "$work/examples/source/$example" | cut -c4-)"
        done >>"$work/stderr"
        report_failure api/examples
    fi
}

# The website builds with no warning (mkdocs.yml), started when MKDOCS names an mkdocs, as `make test` does once
# `make docs` has installed one. Never --quiet: it drops the warnings that --strict counts.
check_site() {
    if NO_MKDOCS_2_WARNING=1 "$MKDOCS" build --strict --site-dir "$work/site" </dev/null >"$work/stderr" 2>&1; then
        report_pass site
    else
        report_failure site
    fi
}

# Check <n> has the directory $TMP/check<n> and, until its function returns, $TMP/check<n>.running.
started=0    # checks started
printed=0    # lines of $TMP/results printed
pass=0
fail=0
skip=0

# Starts a check once fewer than JOBS run: the function $1 with the arguments after it, in a background shell with the
# directory $work, its output appended to $TMP/results, which every check shares. Each line is one write, so lines of
# checks running at once never mix, and they come in the order the results end. $work.running goes when the function
# returns, and $work after it. The shell takes SIGINT's default action back, which bash sets to ignored in a background
# shell, so Ctrl-C ends every check.
start_check() {
    while (($(jobs -rp | wc -l) >= JOBS)); do
        wait -n
    done

    print_results
    started=$((started + 1))
    work="$TMP/check$started"
    mkdir "$work"
    echo "$*" >"$work.running"
    { trap - INT; mark=$(clock); "$@" >>"$TMP/results" 2>&1 </dev/null; rm "$work.running"; rm -rf "$work"; } &
}

# Prints the lines of $TMP/results after the last one printed, counting the ok, FAIL and SKIP lines. A FAIL line's
# output, the file named after its tab, is kept for the Failures section, or printed under it with FAILURES=now. Other
# lines, such as an error of a check's cp, are printed as they are and not counted. read returns false for a last line
# without its newline, so a line still being written is left for the next call.
print_results() {
    local line output

    while IFS= read -r line; do
        printed=$((printed + 1))
        output=""

        if [[ $line == "FAIL "*$'\t'* ]]; then
            output=${line#*$'\t'}
            line=${line%%$'\t'*}
        fi

        echo "$line"
        case $line in
            "ok   "*) pass=$((pass + 1)) ;;
            "SKIP "*) skip=$((skip + 1)) ;;
            "FAIL "*)
                fail=$((fail + 1))
                if [ "$FAILURES" == end ]; then
                    echo "$line" >>"$TMP/failures"
                    [ -n "$output" ] && cat "$output" >>"$TMP/failures"
                elif [ -n "$output" ]; then
                    cat "$output"
                fi
                ;;
        esac
    done < <(tail -n "+$((printed + 1))" "$TMP/results")
}

# Prints the Failures section, when a check failed, then the counts and the run's time, saying when the run ended
# before every check reported.
print_summary() {
    if [ -s "$TMP/failures" ]; then
        printf '\nFailures:\n'
        cat "$TMP/failures"
    fi

    printf '%d passed, %d failed, %d skipped in %s' "$pass" "$fail" "$skip" "$(format_time $(($(clock) - run_start)))"
    if ((!finished)); then
        printf '; the run ended early, so not every check reported'
    fi

    echo
}

# Runs at every exit, whole or early (Ctrl-C, or a signal to this shell alone such as `make test | head`'s): ends the
# checks still running and the processes under them, prints what they reported and the summary, then removes $TMP. The
# printing is a subshell, so a reader that has gone ends only it.
finish() {
    trap '' INT TERM
    for job in $(jobs -p); do
        end_tree "$job"
    done
    (print_results; print_summary)
    rm -rf "$TMP"
}

# A signal makes a normal exit with status 130, ignoring the same signals while the run ends, so a second Ctrl-C cannot
# cut the summary short.
trap 'trap "" INT TERM; exit 130' INT TERM
trap finish EXIT

# std's check first, check 1, as it takes longest, and simdutf's, the API reference's and lib/'s examples', the next
# longest of one piece, after it.
start_check check_std
start_check check_fmt_std
start_check check_simdutf
command -v python3 >/dev/null && start_check check_api_docs
command -v python3 >/dev/null && start_check check_api_posix_gnu
command -v python3 >/dev/null && start_check check_api_examples

for dir in tests/run/*/; do
    start_check check_run "$dir"
done

for dir in tests/errors/*/; do
    start_check check_error "$dir"
done

for dir in tests/diagnostics/*/; do
    [ -d "$dir" ] || continue
    start_check check_diagnostic "$dir"
done

for dir in tests/format/*/; do
    start_check check_format "$dir"
done

for expected in tests/deps/*.expected; do
    start_check check_deps "$expected"
done

for script in tests/project/test_*.sh; do
    start_check check_project "$script"
done

for doc in README.md docs/*.md docs/*/*.md; do
    start_check check_doc "$doc"
done

command -v python3 >/dev/null && start_check check_profile
[ -n "${MKDOCS:-}" ] && start_check check_site

# The last checks' results as they end. std's runs, the longest, go on alone at the end, so the results are read
# each second, not only when a check ends.
while (($(jobs -rp | wc -l) > 0)); do
    sleep 1
    print_results
done
wait

# A check whose shell ended before its function returned, killed by the out-of-memory killer for one, is a failure,
# never nothing.
for running in "$TMP"/check*.running; do
    if [ -e "$running" ]; then
        echo "FAIL $(cat "$running"): its shell ended before its result" >>"$TMP/results"
    fi
done

print_results
finished=1
exit $((fail > 0))
