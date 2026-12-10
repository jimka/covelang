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
#   README.md, docs/*.md, docs/std/*.md  every fence names its language, and each whole-file ```cove block compiles
#   mkdocs.yml   with MKDOCS set, `mkdocs build --strict` must succeed (make test sets it once `make docs` has run)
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

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# cove run keeps its builds under XDG_CACHE_HOME; the tests must not read or fill the developer's.
export XDG_CACHE_HOME="$TMP/cache"

pass=0
fail=0
skip=0

# The generated C must be free of diagnostics: C23 requires one for every constraint violation, and a warning counts.
# Beyond C23's own, the compiler's common warnings (-Wall -Wextra) and checks for declarations and qualifiers that
# generated C could get wrong. -Wshadow and -Wconversion are left out: tests shadow and convert on purpose.
STRICT_C=(--cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra --cflag -Wstrict-prototypes
    --cflag -Wmissing-prototypes --cflag -Wmissing-declarations --cflag -Wold-style-definition
    --cflag -Wredundant-decls --cflag -Wcast-qual --cflag -Wwrite-strings --cflag -Wundef --cflag -Wformat=2)

# Bash reports a process killed by a signal as status 128 plus the signal's number. An error test must not pass when an
# abort or a crash in cove follows the diagnostic it expects.
FIRST_SIGNAL_STATUS=128

report_failure() {
    fail=$((fail + 1))
    echo "FAIL $1"
    sed 's/^/    /' "$TMP/stderr"
}

# A check this machine cannot run is said, with why, and counted, never silent. $1 is its name, $2 the reason.
report_skip() {
    skip=$((skip + 1))
    echo "SKIP $1: $2"
}

# Prints "<line> <path>" per whole file of a Markdown document: a ```cove block starting `// <path>.cove`.
# Writes the block, without the indentation of its fence, to $TMP/block<line>. Prints "<line> -" for an opening fence
# without a known language. $1 is the document.
extract_whole_files() {
    awk -v tmp="$TMP" '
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

for dir in tests/run/*/; do
    name="run/$(basename "$dir")"
    actual=$("$COVE" run "${STRICT_C[@]}" "$dir/main.cove" 2>"$TMP/stderr")

    if [ $? -eq 0 ] && [ "$actual" == "$(cat "$dir/expected.txt")" ]; then
        pass=$((pass + 1))
    else
        diff <(echo "$actual") "$dir/expected.txt" >>"$TMP/stderr"
        report_failure "$name"
    fi
done

for dir in tests/errors/*/; do
    name="errors/$(basename "$dir")"
    "$COVE" emit "$dir/main.cove" -d "$TMP/out" >/dev/null 2>"$TMP/stderr"
    status=$?

    if [ $status -ne 0 ] && [ $status -lt $FIRST_SIGNAL_STATUS ] &&
        grep -qF -- "$(cat "$dir/expect")" "$TMP/stderr"; then
        pass=$((pass + 1))
    else
        echo "expected failure containing: $(cat "$dir/expect")" >>"$TMP/stderr"
        report_failure "$name"
    fi
done

for dir in tests/diagnostics/*/; do
    [ -d "$dir" ] || continue
    name="diagnostics/$(basename "$dir")"
    flags=$(cat "$dir/flags" 2>/dev/null)

    # $flags is unquoted on purpose: it holds zero or more separate options.
    "$COVE" emit "$dir/main.cove" -d "$TMP/out" $flags >/dev/null 2>"$TMP/stderr"
    status=$?
    actual=$(grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' "$TMP/stderr" | sed "s|^$dir||")
    should_fail=0
    grep -q ': error: ' "$dir/expected.txt" && should_fail=1

    if [ "$actual" == "$(cat "$dir/expected.txt")" ] && [ $((status != 0)) -eq $should_fail ] &&
        [ $status -lt $FIRST_SIGNAL_STATUS ]; then
        pass=$((pass + 1))
    else
        diff <(echo "$actual") "$dir/expected.txt" >>"$TMP/stderr"
        report_failure "$name"
    fi
done

for expected in tests/deps/*.expected; do
    name="deps/$(basename "$expected" .expected)"
    if "$COVE" deps "tests/run/$(basename "$expected" .expected)/main.cove" >"$TMP/actual" 2>"$TMP/stderr" &&
        diff "$TMP/actual" "$expected" >>"$TMP/stderr"; then
        pass=$((pass + 1))
    else
        report_failure "$name"
    fi
done

# Copies, so cove test writes its build directory and its tests their files outside the tree. -UNDEBUG: optimized code
# with the asserts that release leaves out. std-ubsan compiles and links every module, std's included, with
# UndefinedBehaviorSanitizer, so that its first report fails the test (docs/build.md, Testing); the flags go in
# cove.project, as a project's --cflag does not reach the link.
cp -r tests/std "$TMP/std"
cp -r tests/std "$TMP/std-ubsan"
printf '\n[build]\ncflags = ["-fsanitize=undefined"]\nldflags = ["-fsanitize=undefined"]\n' >>"$TMP/std-ubsan/cove.project"
std_tests=""    # how many tests the debug run, the first, ran; each later run must run as many
std_runs=("std" "std --release" "std --release --cflag -UNDEBUG" "std-ubsan")

# Then as release with asserts once per wider instruction set level the host has, so the #ifdef branches of std's target
# files run (.agents/ssot/simd-in-std.md), judged like the -UNDEBUG run. Each entry is the /proc/cpuinfo flags it needs,
# a bar, and the C flags. The flags needed are every feature the C flags let the compiler use: on x86-64, the x86-64-v2
# level's (the SSSE3 branches) and the x86-64-v3 level's (the AVX2 ones) as the psABI lists them, in /proc/cpuinfo's
# names (pni is SSE3, abm LZCNT), and PCLMULQDQ; and x86-64-v4's AVX-512 features with VPCLMULQDQ, which make CRC-32's
# fold_kind the constant 512-bit fold, and VPOPCNTDQ, which makes the bit set's popcount kernel the constant vpopcntq
# one. CRC-32's and the popcount's tests run every kernel the processor has whatever the flags, so the SKIP line of that
# entry, which prints "this processor lacks <features>" like the others, tells the developer that CRC-32's 512-bit fold
# and the popcount's vpopcntq kernel went untested on this processor. The last two entries define
# COVE_STD_NO_RUNTIME_SIMD, so that the choices std makes with run-time selection off run too: with no flags, the
# portable code and SSE2 everywhere; with x86-64-v2 and PCLMULQDQ, the SSSE3 UTF-8 kernel and the 128-bit fold as
# constants. An empty needs list checks nothing.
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
# code, each in a copy built with --target=<triple> in cove.project, as a project's --cflag does not reach the link, and
# run through QEMU's user mode, which binfmt_misc starts for each test's executable, with QEMU_LD_PREFIX naming where
# the target's C library is and QEMU_CPU=max for its optional instructions. Each entry is a triple, a bar, and the flags
# of its wider run, if any ($crc, as natively above). The host's own architecture is left out, as the runs above test
# it. An empty program is built and run first: it uses neither std nor a target file, so where the C compiler fails to
# build it or it fails to run, the cross linker, C library, libgcc or emulator is usually missing, and a SKIP line
# quotes the tool's first line; any other failure of cove to build it is a FAIL.
printf 'int main(void) {\n    return 0;\n}\n' >"$TMP/empty.cove"
cross=("aarch64-linux-gnu|$crc" "riscv64-linux-gnu|")
hint="docs/build.md (Instruction sets) names the packages"

for entry in "${cross[@]}"; do
    triple=${entry%%|*}
    flags=${entry#*|}
    [ "${triple%%-*}" == "$(uname -m)" ] && continue

    if ! "$COVE" build --cflag "--target=$triple" "$TMP/empty.cove" -d "$TMP/empty-c" -o "$TMP/empty" \
        </dev/null >"$TMP/stderr" 2>&1; then
        # Only the C compiler's own failure, as cove reports it, means a missing piece; any other failure of cove, a
        # crash after that report included, is one. PIPESTATUS still holds cove's status, which the ! does not change.
        if ((PIPESTATUS[0] < FIRST_SIGNAL_STATUS)) && grep -q "C compiler '.*' failed (exit status" "$TMP/stderr"; then
            report_skip "std-$triple" "cove cannot build an empty program for it: $(head -n 1 "$TMP/stderr"); $hint"
        else
            report_failure "std-$triple"
        fi
        continue
    fi

    # PIPESTATUS holds the program's status, as above.
    if ! QEMU_LD_PREFIX="/usr/$triple" QEMU_CPU=max "$TMP/empty" </dev/null >"$TMP/stderr" 2>&1; then
        report_skip "std-$triple" \
            "this machine cannot run its programs (exit status ${PIPESTATUS[0]}): $(head -n 1 "$TMP/stderr"); $hint"
    else
        cp -r tests/std "$TMP/std-$triple"
        printf '\n[build]\ncflags = ["--target=%s"]\nldflags = ["--target=%s"]\n' "$triple" "$triple" \
            >>"$TMP/std-$triple/cove.project"
        std_runs+=("std-$triple" "std-$triple --release --cflag -UNDEBUG")
        # $flags is unquoted on purpose: each of its flags gets its own --cflag.
        [ -n "$flags" ] && std_runs+=("std-$triple --release --cflag -UNDEBUG$(printf ' --cflag %s' $flags)")
    fi
done

for run in "${std_runs[@]}"; do
    read -r dir options <<<"$run"    # the copy to test in, then zero or more options
    name="$dir ${options:-debug}"
    # Only plain --release removes the asserts, so only it skips the tests that need them, and it must skip some and
    # pass the rest.
    release=0
    [ "$options" == "--release" ] && release=1
    qemu=()    # a cross copy's executables run under QEMU (above)
    [[ $dir == std-*-linux-gnu ]] && qemu=("QEMU_LD_PREFIX=/usr/${dir#std-}" QEMU_CPU=max)

    # $options is unquoted on purpose: it holds zero or more separate options.
    if (cd "$TMP/$dir" && env "${qemu[@]}" "$COVE" test $options -Werror "${STRICT_C[@]}") \
        </dev/null >"$TMP/stderr" 2>&1 &&
        [[ $(tail -n 1 "$TMP/stderr") =~ ^([0-9]+)\ passed,\ 0\ failed,\ ([0-9]+)\ skipped$ ]] &&
        ran=$((BASH_REMATCH[1] + BASH_REMATCH[2])) && std_tests=${std_tests:-$ran} &&
        ((BASH_REMATCH[1] > 0 && ran == std_tests && (BASH_REMATCH[2] > 0) == release)); then
        pass=$((pass + 1))
    else
        report_failure "$name"
    fi
done

# std::text::simdutf's tests are a project of their own: cove test builds a project's test files into one program, which
# needs the flags of every package it imports, so in tests/std they would fail all of std's tests where simdutf is
# missing. The binding has no asserts, so it runs in debug and release only, and neither run skips a test. The version
# it needs lives in raw's import line only: where cove reports that pkg-config cannot give simdutf as that line
# requires it, the tests are skipped with cove's line; any other failure is one.
cp -r tests/simdutf "$TMP/simdutf"
simdutf_tests=""    # how many tests the debug run, the first, passed; the release run must pass as many

for options in "" "--release"; do
    name="simdutf ${options:-debug}"

    # $options is unquoted on purpose: it holds zero or more separate options.
    (cd "$TMP/simdutf" && "$COVE" test $options -Werror "${STRICT_C[@]}") </dev/null >"$TMP/stderr" 2>&1
    status=$?

    if [ $status -eq 0 ] && [[ $(tail -n 1 "$TMP/stderr") =~ ^([1-9][0-9]*)\ passed,\ 0\ failed,\ 0\ skipped$ ]] &&
        simdutf_tests=${simdutf_tests:-${BASH_REMATCH[1]}} && ((BASH_REMATCH[1] == simdutf_tests)); then
        pass=$((pass + 1))
    # The debug run, the first, fails this way where pkg-config finds no simdutf that meets raw's import line; a crash
    # after that report is a failure.
    elif [ -z "$options" ] && [ $status -lt $FIRST_SIGNAL_STATUS ] &&
        grep -q "cannot get the flags of package 'simdutf'" "$TMP/stderr"; then
        report_skip simdutf "std::text::simdutf is not tested: $(sed -n "s/^cove: error: \(cannot get the flags of package 'simdutf'.*\)/\1/p" "$TMP/stderr"); 'make simdutf' builds it (docs/build.md)"
        break
    else
        report_failure "$name"
    fi
done

for script in tests/project/test_*.sh; do
    name="project/$(basename "$script" .sh)"
    path="$PWD/$script"
    rm -rf "$TMP/project"
    cp -r tests/project/fixture "$TMP/project"

    if (cd "$TMP/project" && COVE="$COVE" bash -e "$path") >"$TMP/stderr" 2>&1; then
        pass=$((pass + 1))
    else
        report_failure "$name"
    fi
done

# Whole files go in order into one directory per document, so a later one imports an earlier one; a test file is
# checked in a project's test build, one with main is built, any other is only emitted, all with -Werror.
for doc in README.md docs/*.md docs/std/*.md; do
    tree="$TMP/doc-trees/$doc"

    # A file, not a process substitution, so a failing awk fails the run.
    if ! extract_whole_files "$doc" >"$TMP/blocks" 2>"$TMP/stderr"; then
        report_failure "$doc"
        continue
    fi

    while read -r line path; do
        name="$doc:$line"

        if [ "$path" == "-" ]; then
            echo "a code block needs a language after the backticks: cove, c, sh, console, toml, text, yaml, dockerfile or json" >"$TMP/stderr"
            report_failure "$name"
            continue
        fi

        file="$tree/$path"
        mkdir -p "$(dirname "$file")"
        cp "$TMP/block$line" "$file"

        # Only a project has test files (spec 7.8): a test file is checked in a project whose source root holds the
        # document's files so far, in its test build.
        if [[ $path == *_test.cove ]]; then
            rm -rf "$TMP/doc-project" && mkdir -p "$TMP/doc-project/source" && cp -r "$tree/." "$TMP/doc-project/source"
            printf '[project]\nname = "doc"\n' >"$TMP/doc-project/cove.project"
            (cd "$TMP/doc-project" && "$COVE" check --tests -Werror) </dev/null >/dev/null 2>"$TMP/stderr"
        elif grep -q '^int main(' "$file"; then
            "$COVE" build "$file" --root "$tree" -d "$TMP/doc-c" -o "$TMP/doc-exe" -Werror "${STRICT_C[@]}" </dev/null >/dev/null 2>"$TMP/stderr"
        else
            "$COVE" emit "$file" --root "$tree" -d "$TMP/doc-c" -Werror </dev/null >/dev/null 2>"$TMP/stderr"
        fi

        if [ $? -eq 0 ]; then
            pass=$((pass + 1))
        else
            report_failure "$name"
        fi
    done <"$TMP/blocks"
done

# The profile converter (docs/profiling.md) on a recorded `perf script` text, so it needs no perf; with python3 only,
# as the converter is Python. The recorded executable's path becomes $TMP/bin/hello, beside which its names file is.
if command -v python3 >/dev/null; then
    mkdir -p "$TMP/bin"
    cp tests/profile/hello.cove-names "$TMP/bin/hello.cove-names"
    recorded='s|(/work/hello/build/release/hello)$|('"$TMP"'/bin/hello)|'

    if sed "$recorded" tests/profile/perf-script.txt | python3 tools/perf2cpuprofile.py >"$TMP/profile" 2>"$TMP/stderr" &&
        diff <(python3 -m json.tool "$TMP/profile") tests/profile/expected.cpuprofile >>"$TMP/stderr"; then
        pass=$((pass + 1))
    else
        report_failure profile/convert
    fi

    if sed "$recorded" tests/profile/flat-script.txt | python3 tools/perf2cpuprofile.py >"$TMP/profile" 2>"$TMP/stderr" &&
        diff <(python3 -m json.tool "$TMP/profile") tests/profile/flat.cpuprofile >>"$TMP/stderr"; then
        pass=$((pass + 1))
    else
        report_failure profile/flat
    fi

    # Without a names file beside the executable, and without the dso field, frames keep their C names, and a note says
    # why.
    if python3 tools/perf2cpuprofile.py <tests/profile/perf-script.txt >"$TMP/profile" 2>"$TMP/stderr" &&
        grep -qF '"functionName":"geo__Vec__weight"' "$TMP/profile" &&
        grep -qxF '/work/hello/build/release/hello: no names file /work/hello/build/release/hello.cove-names, so its functions keep their C names' "$TMP/stderr"; then
        pass=$((pass + 1))
    else
        report_failure profile/unnamed
    fi

    if sed 's/ ([^()]*)$//' tests/profile/perf-script.txt | python3 tools/perf2cpuprofile.py >"$TMP/profile" 2>"$TMP/stderr" &&
        grep -qF '"functionName":"geo__Vec__weight"' "$TMP/profile" &&
        grep -qxF 'no frame names its executable: run perf script with -F time,ip,sym,dso,srcline --full-source-path' "$TMP/stderr"; then
        pass=$((pass + 1))
    else
        report_failure profile/no-dso
    fi

    if ! python3 tools/perf2cpuprofile.py </dev/null >/dev/null 2>"$TMP/stderr" && grep -q 'no samples' "$TMP/stderr"; then
        pass=$((pass + 1))
    else
        report_failure profile/no-samples
    fi

    if ! python3 tools/perf2cpuprofile.py <tests/profile/default-script.txt >/dev/null 2>"$TMP/stderr" &&
        grep -q 'no samples' "$TMP/stderr"; then
        pass=$((pass + 1))
    else
        report_failure profile/default
    fi

    # std::fmt's table of powers of ten is what its generator writes.
    if { python3 tools/fmt/gen_pow10.py | cmp - lib/std/fmt/pow10.cove; } >"$TMP/stderr" 2>&1; then
        pass=$((pass + 1))
    else
        report_failure "fmt pow10 table"
    fi
fi

# The website builds with no warning (mkdocs.yml) when MKDOCS names an mkdocs, as `make test` does once `make docs` has
# installed one. Never --quiet: it drops the warnings that --strict counts.
if [ -n "${MKDOCS:-}" ]; then
    if NO_MKDOCS_2_WARNING=1 "$MKDOCS" build --strict --site-dir "$TMP/site" </dev/null >"$TMP/stderr" 2>&1; then
        pass=$((pass + 1))
    else
        report_failure site
    fi
fi

echo "$pass passed, $fail failed, $skip skipped"
[ "$fail" -eq 0 ]
