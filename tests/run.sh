#!/usr/bin/env bash
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Runs the compiler test suite: tests/run.sh path/to/cove
#
#   tests/run/<name>/     a program; `cove run` on main.cove must print expected.txt
#   tests/errors/<name>/  an invalid program; `cove emit` on main.cove, under MEMORY_CAP_KB, must fail, not by a signal, with the text in `expect` on stderr
#   tests/diagnostics/<name>/  `cove emit` (plus options in an optional `flags` file) must print exactly the diagnostic lines in expected.txt, paths relative to the test directory, and fail only if one is an error, never by a signal; `cove check` must print the same
#   tests/deps/<name>.expected   `cove deps` output for tests/run/<name>/main.cove
#   tests/format/<name>/  `cove fmt` must turn main.cove into expected.cove, printing exactly the diagnostic lines of an
#                         optional expected.txt, and `cove fmt --check expected.cove` must succeed and print nothing
#   fmt/std       `cove fmt --check --libraries` in a copy of tests/std must succeed and print nothing: std and its tests
#                 are formatted
#   tests/std/    std's behaviour tests, each configuration a check of its own in a copy of its own; `cove test` must
#                 pass in debug, in release and in release with asserts, and only release, which has no asserts,
#                 skipping some, other release runs only the tests that mock; and in debug once more in a copy built
#                 with UndefinedBehaviorSanitizer (std-ubsan), which needs clang's sanitizer runtime; and std's thread
#                 tests once more in debug in a copy built with ThreadSanitizer (std-tsan), a SKIP line instead where
#                 this machine cannot run its programs; and in release with asserts and the host's wider instruction
#                 sets, so the target files' #ifdef branches run,
#                 x86-64-v4 with VPCLMULQDQ and VPOPCNTDQ among them for CRC-32's constant 512-bit fold and the bit
#                 set's VPOPCNTDQ count, a SKIP line instead when the processor lacks them, "this processor lacks
#                 <features>", which for that set tells the developer that CRC-32's 512-bit fold and the VPOPCNTDQ count
#                 went untested as constant choices, and on x86-64 twice with COVE_STD_NO_RUNTIME_SIMD, so std's choices
#                 with run-time selection off run too; and for AArch64 (debug, release with asserts, and with its CRC32
#                 instructions) and RISC-V 64 (debug, release with asserts), other than the host's architecture, in
#                 copies built with --target=<triple> and run under QEMU's user mode, a SKIP line for each run instead,
#                 with the tool's first line, when the C compiler cannot build an empty program for the target or the
#                 machine cannot run it; a passing run's line ends with how many tests it ran. The runs with wider
#                 instruction sets, with COVE_STD_NO_RUNTIME_SIMD and for other architectures are std's target runs:
#                 with STD_TARGETS=0, as `make test` sets it, they start only where ONLY is given, and the first and
#                 last lines say they were left out.
#   std/counts    once every check has ended, every std run that passed must have run as many tests as std debug, as
#                 their lines say, a SKIP line instead when std debug did not pass or was not selected
#   tests/simdutf/  std::text::simdutf's tests; cove test in debug and release, a SKIP line instead when cove reports
#                   that pkg-config cannot give simdutf as std::text::simdutf::raw requires it
#   protoc-gen-cove  protoc's plugin, built with warnings as errors, must turn each recorded request of protoc,
#                    tests/protobuf/<set>.request, into the modules checked in beside its schemas, which are formatted
#                    and without warnings, and answer wrong requests with their errors (tests/protoc_gen_cove.sh)
#   protoc-gen-cove protoc, protoc-gen-cove editions  protoc itself must give the same modules, a SKIP line instead
#                    where it is not on PATH, or, for the schemas with an edition, older than 27
#   tests/gaps/<area>.txt  with python3, the known gaps of .agents/ssot/<area>.md: each case's commands must print what
#                          the case says (tests/gaps.py), so an entry that no longer holds fails; and gaps/names: the
#                          entries must name exactly the cases there are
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
#                          as a module of a project (--examples), as must the examples of src/lex/words.h in another
#                          (--word-examples), each a SKIP line instead
#                          when cove reports that pkg-config cannot give a package a module of lib/ requires, and pass
#                          its docstrings' examples (python3 -m doctest)
#   tools/tests/cache_audit.py  with python3, must pass its docstrings' examples (python3 -m doctest)
#   README.md, docs/*.md, docs/*/*.md  every fence names its language, and each whole-file ```cove block compiles
#   docs/book/*.md, docs/examples/*.md  also followed as a reader would: its files saved, its ```console commands run,
#                   their output compared; a SKIP line instead for the page on C libraries where pkg-config finds no zlib
#   docs/book/logstats  with python3, the log analyser of the book's Part 4, changed as the pages of Part 6 say, must
#                       build, pass its tests and print the same report after each step (tests/book_logstats.py)
#   mkdocs.yml   `mkdocs build --strict` must succeed, a SKIP line instead without MKDOCS (make test sets it once
#                `make docs` has run)
#
# `make test` runs this on the release cove, `make test-checked` on the debug_checked one; `make test` sets
# STD_TARGETS=0 and `make test-checked` STD_TARGETS=1, the default. Each check runs in a background shell with a
# directory of its own, $work, and starts once its class's expected peak of memory fits: the
# peaks of the checks running and its own within the memory free at the start less a reserve, and its own within the
# memory free now less the reserve (mem_headroom: MemAvailable, and under WSL MemFree too); with no check running, it
# starts anyway. JOBS, by default half the CPUs plus one,
# bounds how many run at once. ONLY='<pattern> ...' runs only the checks whose names match one of the bash globs, such
# as `run/*`, `project/test_query` or `std?debug`. Each check appends a line per result to one file, which the run
# prints as the lines come, so they are in the order the results end: `ok   <name> (<time>)`, `FAIL <name> (<time>)` or
# `SKIP <name> (<time>): <reason>`. A result's time runs from its check's start or its previous result, so the wait for
# a free slot is left out. A failure's output is printed at the end, in a Failures section before the totals, or under
# its line with FAILURES=now. The last line gives the counts and the run's time; a run ended early, by Ctrl-C for one,
# still prints the failures and counts it has, and says that it ended early.
#
# `make test` sets TEST_CACHE to build/release/test-results, the result cache: a check whose key, the run stamp (the
# compiler, this script and the machine) with the check's name, command and input files, is the same as when every
# one of its results last passed is not run, and its lines are printed again with (cached) in place of their times;
# the last line says how many passes came from earlier runs. The run keeps its passes at its end, unless a file they
# were keyed on changed while it ran. FRESH=1 runs every check and still keeps the passes. A run without TEST_CACHE,
# as `make test-checked` and the Docker image's test stage run, takes and keeps none.
#
# A report of the AddressSanitizer or UBSan that a debug_checked cove is built with ends cove by a signal, which every
# check here counts as a failure, so an error test or a skip no longer takes ASan's exit status 1 for the failure it
# expects; `fails` of tests/project/lib.sh, which a signal may satisfy, tells the report by its text. A cove without
# sanitizers, as `make test` runs, has no reports to give.

set -u

# The developer's own module search path, pkg-config program, UBSan, TSan and QEMU options must not change the results.
unset COVE_PATH COVE_HOME PKG_CONFIG UBSAN_OPTIONS TSAN_OPTIONS "${!QEMU_@}"
# ASan's abort_on_error=1 makes its report end cove by SIGABRT. It comes after the developer's own ASAN_OPTIONS, which
# stay, as a later option wins. Of the generated programs, only api/examples' are built with ASan: a report there ends
# the example's test by SIGABRT, which fails it.
export ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}abort_on_error=1"

COVE=$(realpath "$1")
# The file in which the cache's audit (tools/tests/cache_audit.py) lists each check started, its path made absolute
# before the cd.
CACHE_AUDIT=${CACHE_AUDIT:+$(realpath -m "$CACHE_AUDIT")}
cd "$(dirname "$0")/.."
ROOT=$PWD
# The Python tools that checks run write no __pycache__ into the inputs a key hashes.
export PYTHONDONTWRITEBYTECODE=1

# A cove built with ASan prints its runtime's flags when ASAN_OPTIONS asks; one without prints nothing there. `help`
# builds nothing, where a bare cove would build a cove.project found here.
if ASAN_OPTIONS=help=1 "$COVE" help 2>&1 >/dev/null | grep -q '^Available flags for AddressSanitizer:'; then
    kind="with sanitizers"
    # The memory in MB a check of each class is expected to reach at most, cove and all it starts together, without the
    # pages of files, which processes share: measured over a full run on 2026-12-26, with the private memory of each
    # check's processes summed every 0.05 s. `largest` is test_vscode.sh (release 990, sanitized 1970) and
    # test_extract.sh (280, 2260); `heavy` std's test runs (720, 1770) and the checks of the API reference, `cove fmt`
    # on std and simdutf (300, 1690); `wide` the other project scripts, the documents of std (290, 1280, a median of
    # 650) and the known gaps, measured apart the same way (200, 1190); `light` the rest (300, 800, and 90 of
    # 100 below 470). A few go beyond their class's for a moment, on a sanitized cove: docs/std/bitset.md takes 1560,
    # diagnostics/std_sse_headers 1310.
    declare -A PEAK_MB=([largest]=2300 [heavy]=1800 [wide]=1300 [light]=700)
    # The virtual memory a check's cove may take, in KB, so a check whose memory runs away fails in seconds: 1 GiB,
    # where a release cove takes under 400 MB on every tests/errors row (measured 2026-12-24); none for a sanitized
    # cove, whose AddressSanitizer reserves terabytes of virtual memory.
    export MEMORY_CAP_KB=
else
    kind="without sanitizers"
    declare -A PEAK_MB=([largest]=1000 [heavy]=750 [wide]=300 [light]=300)
    export MEMORY_CAP_KB=1048576
fi

# The memory checks may take: MemAvailable less a 5 GB reserve, as the guard that runs full runs on the development
# machine kills one below 4 GB of MemAvailable, and this keeps 1 GB above that for editors and other sessions. Under WSL
# the page cache is memory of the Windows host, which runs short while Linux still counts the cache as available, and
# the guard also kills a run when MemTotal less MemFree passes 15 GB of its 16 GB after it drops the cache: there the
# cache counts as taken, and the headroom is at most MemFree less a 2 GB reserve, 1 GB above that line.
if grep -qi microsoft /proc/sys/kernel/osrelease; then
    memory_basis="MemAvailable less 5120 MB, at most MemFree less 2048 MB under WSL"
    mem_headroom() { awk '/^MemAvailable:/ { a = $2 } /^MemFree:/ { f = $2 }
        END { a = int(a / 1024) - 5120; f = int(f / 1024) - 2048; print (f < a ? f : a) }' /proc/meminfo; }
else
    memory_basis="MemAvailable less 5120 MB"
    mem_headroom() { awk '/^MemAvailable:/ { print int($2 / 1024) - 5120 }' /proc/meminfo; }
fi
memory_budget=$(mem_headroom)    # the MB the peaks of the checks running at once may add up to

# How many checks run at once at most unless JOBS says: one per core plus one on a processor with two threads a core,
# the Makefile's rule for builds, as a check is mostly one process and the scripts that wait fixed times need a core.
JOBS=${JOBS:-$(($(nproc) / 2 + 1))}

# 10# reads a leading zero as decimal, not octal.
if ! [[ $JOBS =~ ^[0-9]+$ ]] || ((10#$JOBS == 0)); then
    echo "tests/run.sh: JOBS must be a positive whole number, not '$JOBS'" >&2
    exit 2
fi

JOBS=$((10#$JOBS))

# 1, the default, starts every std run; 0, as `make test` sets it, leaves out std's target runs, those that only change
# which target files and #if branches std compiles, unless ONLY is given (start_std_runs).
STD_TARGETS=${STD_TARGETS:-1}

if [ "$STD_TARGETS" != 0 ] && [ "$STD_TARGETS" != 1 ]; then
    echo "tests/run.sh: STD_TARGETS must be 0 or 1, not '$STD_TARGETS'" >&2
    exit 2
fi

targets_left_out=0    # 1 when std's target runs are not started: STD_TARGETS=0 and no ONLY
((STD_TARGETS)) || [ -n "${ONLY:-}" ] || targets_left_out=1
left_out_runs=0       # how many target runs were left out, for the last line
std_set=""            # what the first line says of std's runs
((targets_left_out)) && std_set="; std's target runs left out (STD_TARGETS=0; ONLY='std*' runs them)"

if ((memory_budget < PEAK_MB[light])); then
    admission="one check at a time: $memory_budget MB ($memory_basis) is less than a light check's peak"
else
    admission="up to $JOBS checks at once, within $memory_budget MB ($memory_basis)"
fi

echo "tests/run.sh: $COVE, $kind$std_set; $admission"

# Where a failing check's output goes: at the end, in a Failures section before the totals, or now, under its line.
FAILURES=${FAILURES:-end}

if [ "$FAILURES" != end ] && [ "$FAILURES" != now ]; then
    echo "tests/run.sh: FAILURES must be end or now, not '$FAILURES'" >&2
    exit 2
fi

# 1 runs every check, never taking a pass from the result cache, which still keeps this run's passes.
FRESH=${FRESH:-0}

if [ "$FRESH" != 0 ] && [ "$FRESH" != 1 ]; then
    echo "tests/run.sh: FRESH must be 0 or 1, not '$FRESH'" >&2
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

# cove run keeps its builds under XDG_CACHE_HOME, and every cove its C header cache; the tests must not read or fill
# the developer's. It is the one directory the checks share: cove run keeps a build directory per entry file, and no two
# checks run the same one, and the header cache, which each check reads what the others wrote from, is written by
# renames, so that parallel checks never see half a file.
export XDG_CACHE_HOME="$TMP/cache"

# The result cache: with TEST_CACHE set, as `make test` sets it, a check whose key is the same as when it last passed
# is not run, and its stored lines are printed marked (cached). The key of every check starts with the run stamp, one
# hash of what decides every check: the compiler, this script, and the machine's processor, emulators, packages, tools
# and environment. dpkg rewrites /var/lib/dpkg/status on every install, upgrade or removal, so its hash stands for
# clang, libclang, the C library, QEMU, Python and the other packages; the listings of PATH's and PKG_CONFIG_PATH's
# directories and of stamped_trees' files stand for what is installed outside dpkg. The environment counts whole but
# for VOLATILE, the variables that differ between runs and sessions and change no result: make's own, this script's
# options, which std runs start among them, the shell's, the terminal's and the agents' session variables, and
# ASAN_OPTIONS, which only a sanitized cove reads, never the release one of `make test`, which keeps the cache. PATH
# counts by its directories' listings, in its order, which decide what tools a check finds, not by its text, which
# names each Claude Code session's own directory of an rm wrapper, so that two sessions in one checkout share the cache.
VOLATILE='^(_|PATH|PWD|OLDPWD|SHLVL|MAKEFLAGS|MFLAGS|MAKELEVEL|MAKE_TERMOUT|MAKE_TERMERR|JOBS|ONLY|FAILURES|FRESH|STD_TARGETS|TEST_CACHE|CACHE_AUDIT|XDG_CACHE_HOME|ASAN_OPTIONS|TERM|COLORTERM|LS_COLORS|DISPLAY|PULSE_SERVER|XDG_RUNTIME_DIR|WSL_INTEROP|AI_AGENT|DBUS_[A-Z_]*|SSH_[A-Z_]*|VSCODE_[A-Z_]*|CLAUDE[A-Z_]*)='

# Prints the trees whose every file the run stamp lists with its size and time: /usr/local, the docs venv, and the
# header and library directories that each package of a PKG_CONFIG_PATH directory names, such as `make simdutf`'s.
stamped_trees() {
    local dir dirs pc

    echo /usr/local
    [ -z "${MKDOCS:-}" ] || echo "$(dirname "$MKDOCS")/.."
    IFS=: read -ra dirs <<<"${PKG_CONFIG_PATH:-}"
    for dir in "${dirs[@]}"; do
        for pc in "$dir"/*.pc; do
            pkg-config --variable=includedir "$pc" 2>/dev/null
            pkg-config --variable=libdir "$pc" 2>/dev/null
        done
    done
}

# Prints what the run stamp holds of the machine.
environment_stamp() {
    local dir dirs

    uname -srm
    grep -m 1 -E '^(flags|Features)[[:space:]]*:' /proc/cpuinfo
    # binfmt_misc lists its entries in no fixed order.
    grep -r . /proc/sys/fs/binfmt_misc 2>/dev/null | LC_ALL=C sort
    sha256sum /var/lib/dpkg/status
    env | grep -vE "$VOLATILE" | LC_ALL=C sort
    IFS=: read -ra dirs <<<"$PATH:${PKG_CONFIG_PATH:-}"
    for dir in "${dirs[@]}"; do
        [ -d "$dir" ] && ls -lLA --time-style=+%s "$dir" 2>/dev/null
    done
    mapfile -t dirs < <(stamped_trees | LC_ALL=C sort -u)
    find -H "${dirs[@]}" -printf '%p %s %T@\n' 2>/dev/null | LC_ALL=C sort
}

# Prints the run stamp: the compiler with the lib directory beside its own, where it finds std (build/lib/cove, a link
# to lib/), this script, the names in the repository's root, which decide what the checks' tools find when they probe
# for a file in their working directory, the root, such as Python's .pdbrc or a linker's library, and the machine.
run_stamp() {
    { sha256sum "$COVE" tests/run.sh; ls -lA "$(dirname "$COVE")/../lib"; ls -A; environment_stamp; } | sha256sum | cut -d ' ' -f 1
}

# The audit's list starts with what the run stamp holds of the repository, after two empty fields.
[ -z "${CACHE_AUDIT:-}" ] ||
    printf '\t\t%s\n' "$COVE $PWD/tests/run.sh $(dirname "$COVE")/../lib ${PKG_CONFIG_PATH//:/ } ${TEST_CACHE:-} $(
        stamped_trees | tr '\n' ' ')" >"$CACHE_AUDIT"

cache_dir=""    # this run stamp's directory of TEST_CACHE, one file per kept pass, empty when the run uses no cache
cached=0        # results printed from the cache
cache_note=""   # why keep_passes kept nothing, for the last line
declare -A input_hashes    # hash_path's hash of each input path, computed once
if [ -n "${TEST_CACHE:-}" ] && [ ! -f /var/lib/dpkg/status ]; then
    echo "tests/run.sh: no result cache: its key stands for the system's packages by /var/lib/dpkg/status, which this machine lacks, so every check runs"
elif [ -n "${TEST_CACHE:-}" ]; then
    # $TMP/passed collects this run's passes, which keep_passes moves into the cache at the end; $TMP/stamped is older
    # than every key, so an input changed after it can be found then.
    mkdir "$TMP/passed" && touch "$TMP/stamped"
    run_hash=$(run_stamp)
    cache_dir="$TEST_CACHE/$run_hash"
fi

# With the result cache, the C header cache is kept for the next run with the same run stamp, in
# $TEST_CACHE/c-headers-<run stamp>: the stamp holds what a section's own checks leave out, the cove binary and the
# headers installed in the system's directories, so a run after a change to lib/ or the tests alone starts with what
# the last one read. The run stamp keys that directory, so the audit counts it with the stamp's parts. Without the
# result cache, as in make test-checked and the Docker image, the header cache is the run's own.
if [ -n "$cache_dir" ]; then
    find "$TEST_CACHE" -mindepth 1 -maxdepth 1 -name 'c-headers-*' ! -name "c-headers-$run_hash" -exec rm -rf {} +
    mkdir -p "$TEST_CACHE/c-headers-$run_hash" "$XDG_CACHE_HOME/cove"
    ln -s "$TEST_CACHE/c-headers-$run_hash" "$XDG_CACHE_HOME/cove/c-headers"
fi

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
# counts them. $1 is the passing check's name, and $2, when given, what the line adds after a colon.
report_pass() {
    take_time
    echo "ok   $1 ($took)${2:+: $2}"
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
# Writes the block, without the indentation of its fence, to $work/block<line>, and each line of a ```console block,
# after "<line> ", to $work/console. Prints "<line> -" for an opening fence without a known language. $1 is the document.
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
            if (lang == "console") print NR " " line > (tmp "/console")
        }
    ' "$1"
}

# Copies the project $1, its cove.project and source/, to $2. Its build/, ignored, stays behind: in the main tree it
# holds header caches, in a worktree a worker's objects, and every run starts from the same files without it.
copy_project() { mkdir "$2" && cp -r "$1/cove.project" "$1/source" "$2/"; }

# For a cross target, $1: builds and runs an empty program, which uses neither std nor a target file, so where the C
# compiler fails to build it or it fails to run, the cross linker, C library, libgcc or emulator is usually missing,
# and a SKIP line quotes the tool's first line; any other failure of cove to build it is a FAIL. Returns false when it
# reported.
probe_cross_target() {
    local triple=$1 hint="docs/build/compiling.md (Instruction sets) names the packages"

    printf 'int main(void) {\n    return 0;\n}\n' >"$work/empty.cove"
    if ! "$COVE" build --cflag "--target=$triple" "$work/empty.cove" -d "$work/empty-c" -o "$work/empty" \
        </dev/null >"$work/stderr" 2>&1; then
        # Only the C compiler's own failure, as cove reports it, means a missing piece; any other failure of cove, a
        # crash after that report included, is one. PIPESTATUS still holds cove's status, which the ! does not change.
        if ((PIPESTATUS[0] < FIRST_SIGNAL_STATUS)) && grep -q "C compiler '.*' failed (exit status" "$work/stderr"; then
            report_skip "$check" "cove cannot build an empty program for it: $(head -n 1 "$work/stderr"); $hint"
        else
            report_failure "$check"
        fi
        return 1
    fi

    # PIPESTATUS holds the program's status, as above.
    if ! QEMU_LD_PREFIX="/usr/$triple" QEMU_CPU=max "$work/empty" </dev/null >"$work/stderr" 2>&1; then
        report_skip "$check" \
            "this machine cannot run its programs (exit status ${PIPESTATUS[0]}): $(head -n 1 "$work/stderr"); $hint"
        return 1
    fi
}

# For std-tsan: builds and runs an empty program with ThreadSanitizer. TSan needs a memory layout that some kernels and
# containers refuse, which is the machine's, not std's, so where the program fails to run, a SKIP line quotes TSan's
# first line; the sanitizer runtime itself is required, as for std-ubsan, so a failure to build it is a FAIL. Returns
# false when it reported.
probe_tsan() {
    printf 'int main(void) {\n    return 0;\n}\n' >"$work/empty.cove"
    if ! "$COVE" build --cflag -fsanitize=thread "$work/empty.cove" -d "$work/empty-c" -o "$work/empty" \
        </dev/null >"$work/stderr" 2>&1; then
        report_failure "$check"
        return 1
    fi

    # PIPESTATUS holds the program's status, which the ! does not change.
    if ! "$work/empty" </dev/null >"$work/stderr" 2>&1; then
        local status=${PIPESTATUS[0]}
        report_skip "$check" \
            "this machine cannot run ThreadSanitizer's programs (exit status $status): $(head -n 1 "$work/stderr")"
        return 1
    fi
}

# One run of std's behaviour tests in a copy of its own, $work/$1: std, std-ubsan, std-tsan or std-<triple>. $2 lists
# the /proc/cpuinfo flags the run needs, a SKIP line naming those missing instead; the arguments after them are cove
# test's options. The run passes when every test it runs passes, at least one, and it skips some exactly when it is
# plain --release, which removes the asserts some tests need; any other run skips only the tests that mock, as every
# --release build has no mocks (spec 7.9). A passing run's line ends with how many tests it ran, which std/counts
# compares once every check has ended, from the lines of runs taken from the result cache too.
check_std_run() {
    local copy=$1 needs=$2 flag missing="" qemu=() limit=() filter=() release=0 ran skipped mocked
    shift 2

    for flag in $needs; do
        grep -E '^(flags|Features)[[:space:]]*:' /proc/cpuinfo | grep -qw -- "$flag" || missing+=" $flag"
    done

    if [ -n "$missing" ]; then
        report_skip "$check" "this processor lacks$missing"
        return
    fi

    copy_project tests/std "$work/$copy"
    case $copy in
        # std-ubsan compiles and links every module, std's included, with UndefinedBehaviorSanitizer, so that its first
        # report fails the test (docs/build/testing.md, Testing); the flags go in cove.project, where a
        # project that always builds with them puts them.
        std-ubsan)
            printf '\n[build]\ncflags = ["-fsanitize=undefined"]\nldflags = ["-fsanitize=undefined"]\n' \
                >>"$work/$copy/cove.project"
            ;;
        # std-tsan runs only std's thread tests, as only they start threads, in a copy built with ThreadSanitizer: a
        # race's report makes TSan's exit status 66 at the test's end, which fails it.
        std-tsan)
            probe_tsan || return
            printf '\n[build]\ncflags = ["-fsanitize=thread"]\nldflags = ["-fsanitize=thread"]\n' \
                >>"$work/$copy/cove.project"
            filter=(--filter thread_test::)
            ;;
        # A cross copy is built with --target=<triple> in cove.project, for the same reason, and its executables run
        # under QEMU's user mode, which binfmt_misc starts, with QEMU_LD_PREFIX naming where the target's C library is
        # and QEMU_CPU=max for its optional instructions. An emulated test runs several times slower, beside the other
        # checks' on a loaded machine, so it gets 60 s rather than cove's default 10.
        std-*-linux-gnu)
            probe_cross_target "${copy#std-}" || return
            printf '\n[build]\ncflags = ["--target=%s"]\nldflags = ["--target=%s"]\n' "${copy#std-}" "${copy#std-}" \
                >>"$work/$copy/cove.project"
            qemu=("QEMU_LD_PREFIX=/usr/${copy#std-}" QEMU_CPU=max)
            limit=(--timeout 60)
            ;;
    esac
    [ "$*" == "--release" ] && release=1

    if (cd "$work/$copy" && env "${qemu[@]}" "$COVE" test "$@" "${limit[@]}" "${filter[@]}" -Werror "${STRICT_C[@]}") \
        </dev/null >"$work/stderr" 2>&1 &&
        [[ $(tail -n 1 "$work/stderr") =~ ^([0-9]+)\ passed,\ 0\ failed,\ ([0-9]+)\ skipped$ ]] &&
        ran=$((BASH_REMATCH[1] + BASH_REMATCH[2])) && skipped=${BASH_REMATCH[2]} &&
        mocked=$(grep -cx 'skipped: mocks are off under --release' "$work/stderr" || true) &&
        ((BASH_REMATCH[1] > 0 && (release ? skipped > 0 : skipped == mocked))); then
        report_pass "$check" "ran $ran tests"
    else
        report_failure "$check"
    fi
}

# Every std run that passed ran as many tests as std debug, so no configuration leaves a test out unseen; run once
# every check has ended, as nothing orders std's runs, and only once a run other than std debug passed, so the result
# never stands for a comparison of nothing. Reads the counts from the runs' ok lines. Lists each run that differs.
# std-tsan is left out, as it runs only thread_test's tests.
check_std_counts() {
    local debug name count

    sed -nE '/^ok   std-tsan /d; s/^ok   (std[^ ]* .*) \([^()]*\): ran ([0-9]+) tests$/\1\t\2/p' "$TMP/results" \
        >"$work/counts"
    grep -qv $'^std debug\t' "$work/counts" || return 0
    : >"$work/stderr"
    debug=$(awk -F '\t' '$1 == "std debug" { print $2 }' "$work/counts")
    if [ -z "$debug" ]; then
        report_skip std/counts \
            "std debug did not pass or was not selected, so the other runs' test counts are not compared"
        return
    fi

    while IFS=$'\t' read -r name count; do
        ((count != debug)) && echo "$name ran $count tests, std debug $debug" >>"$work/stderr"
    done <"$work/counts"

    if [ -s "$work/stderr" ]; then
        report_failure std/counts
    else
        report_pass std/counts
    fi
}

# std::text::simdutf's tests are a project of their own: cove test builds a project's test files into one program,
# which needs the flags of every package it imports, so in tests/std they would fail all of std's tests where simdutf
# is missing. The binding has no asserts, so it runs in debug and release only, and neither run skips a test. The
# version it needs lives in raw's import line only: where cove reports that pkg-config cannot give simdutf as that line
# requires it, the tests are skipped with cove's line; any other failure is one.
check_simdutf() {
    local simdutf_tests options name status

    copy_project tests/simdutf "$work/simdutf"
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

# protoc's plugin, part of the installed tools, on the requests recorded from protoc (tests/protoc_gen_cove.sh).
check_protoc_gen_cove() {
    if bash tests/protoc_gen_cove.sh "$COVE" "$work" recordings "${STRICT_C[@]}" >"$work/stderr" 2>&1; then
        report_pass "$check"
    else
        report_failure "$check"
    fi
}

# protoc itself with the plugin, which finds a .proto file that was changed without its module. $1 is the oldest major
# version of protoc that reads the schemas, the rest their sets in tools/protoc-gen-cove/generate.sh.
check_protoc() {
    local oldest=$1 version
    shift

    if ! version=$(protoc --version 2>&1); then
        report_skip "$check" "protoc is not installed here, so only its recorded requests are tested"
    elif version=${version#libprotoc }; ((${version%%.*} < oldest)); then
        report_skip "$check" "protoc $version knows no editions, which came with protoc $oldest"
    elif bash tests/protoc_gen_cove.sh "$COVE" "$work" "$*" "${STRICT_C[@]}" >"$work/stderr" 2>&1; then
        report_pass "$check"
    else
        report_failure "$check"
    fi
}

# A program of tests/run: `cove run` must print its expected.txt. $1 is its directory.
check_run() {
    local dir=$1 actual
    actual=$("$COVE" run "${STRICT_C[@]}" "$dir/main.cove" 2>"$work/stderr")

    if [ $? -eq 0 ] && [ "$actual" == "$(cat "$dir/expected.txt")" ]; then
        report_pass "$check"
    else
        diff <(echo "$actual") "$dir/expected.txt" >>"$work/stderr"
        report_failure "$check"
    fi
}

# An invalid program of tests/errors: `cove emit`, under MEMORY_CAP_KB and writing no core file, as one that runs out
# of memory aborts, must fail, not by a signal, with the text in its expect file. $1 is its directory.
check_error() {
    local dir=$1 status
    (
        ulimit -Sc 0
        [ -z "$MEMORY_CAP_KB" ] || ulimit -Sv "$MEMORY_CAP_KB"
        exec "$COVE" emit "$dir/main.cove" -d "$work/out"
    ) >/dev/null 2>"$work/stderr"
    status=$?

    if [ $status -ne 0 ] && [ $status -lt $FIRST_SIGNAL_STATUS ] &&
        grep -qF -- "$(cat "$dir/expect")" "$work/stderr"; then
        report_pass "$check"
    else
        echo "expected failure containing: $(cat "$dir/expect")" >>"$work/stderr"
        report_failure "$check"
    fi
}

# A program of tests/diagnostics: `cove emit` must print exactly the diagnostic lines of its expected.txt, and
# `cove check` the same, without the warnings at functions without a doc comment, which it alone gives
# (tests/project/test_missing_docs.sh). $1 is its directory.
check_diagnostic() {
    local dir=$1 flags status actual should_fail
    flags=$(cat "$dir/flags" 2>/dev/null)

    # $flags is unquoted on purpose: it holds zero or more separate options.
    "$COVE" emit "$dir/main.cove" -d "$work/out" $flags >/dev/null 2>"$work/stderr"
    status=$?
    actual=$(grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' "$work/stderr" | sed "s|$dir||g")
    should_fail=0
    grep -q ': error: ' "$dir/expected.txt" && should_fail=1

    # `cove check` prints no C, so what printing finds is found another way (settle_macro_calls).
    "$COVE" check --no-warn-missing-docs "$dir/main.cove" $flags >/dev/null 2>"$work/checked"

    if [ "$actual" == "$(cat "$dir/expected.txt")" ] && [ $((status != 0)) -eq $should_fail ] &&
        [ $status -lt $FIRST_SIGNAL_STATUS ] && cmp -s "$work/stderr" "$work/checked"; then
        report_pass "$check"
    else
        diff "$work/checked" "$work/stderr" >"$work/difference"
        diff <(echo "$actual") "$dir/expected.txt" >>"$work/stderr"
        sed 's/^/cove check: /' "$work/difference" >>"$work/stderr"
        report_failure "$check"
    fi
}

# A fixture of tests/format: `cove fmt` must turn main.cove into expected.cove with the diagnostic lines of its optional
# expected.txt, and leave expected.cove as it is, which `--check` tells by printing nothing. $1 is its directory.
check_format() {
    local dir=$1 actual
    cp -r "$dir" "$work/fixture"
    (cd "$work/fixture" && "$COVE" fmt main.cove) >/dev/null 2>"$work/stderr"
    actual=$(grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' "$work/stderr")

    if [ "$actual" == "$(cat "$dir/expected.txt" 2>/dev/null)" ] &&
        diff "$work/fixture/main.cove" "$dir/expected.cove" >>"$work/stderr" &&
        (cd "$work/fixture" && "$COVE" fmt --check expected.cove) >"$work/out" 2>>"$work/stderr" &&
        [ ! -s "$work/out" ]; then
        report_pass "$check"
    else
        cat "$work/out" >>"$work/stderr" 2>/dev/null
        report_failure "$check"
    fi
}

# std and its tests are formatted: `cove fmt --check --libraries` in a copy of tests/std, which reads every module of
# lib/std that a test imports, must succeed and print nothing.
check_fmt_std() {
    copy_project tests/std "$work/std"

    if (cd "$work/std" && "$COVE" fmt --check --libraries) >"$work/out" 2>"$work/stderr" && [ ! -s "$work/out" ]; then
        report_pass "$check"
    else
        cat "$work/out" >>"$work/stderr"
        report_failure "$check"
    fi
}

# `cove deps` of a tests/run program must print its tests/deps file, $1.
check_deps() {
    local expected=$1

    if "$COVE" deps "tests/run/$(basename "$expected" .expected)/main.cove" >"$work/actual" 2>"$work/stderr" &&
        diff "$work/actual" "$expected" >>"$work/stderr"; then
        report_pass "$check"
    else
        report_failure "$check"
    fi
}

# A project script, $1, must succeed with `bash -e` in a copy of the fixture of its own, $work/project.
check_project() {
    local script=$1 path="$PWD/$script"
    cp -r tests/project/fixture "$work/project"

    if (cd "$work/project" && COVE="$COVE" bash -e "$path") >"$work/stderr" 2>&1; then
        report_pass "$check"
    else
        report_failure "$check"
    fi
}

# The known gaps of one area, or, with --names, the names their entries and cases give, must be as tests/gaps.py checks;
# the arguments are the script's.
check_gaps() {
    if python3 tests/gaps.py "$@" >"$work/stderr" 2>&1; then
        report_pass "$check"
    else
        report_failure "$check"
    fi
}

# Every fence of a document, $1, names its language, and each whole file in it compiles. Whole files go in order into
# one directory, $work/tree, so a later one imports an earlier one; a test file is checked in a project's test build,
# one with main is built, any other is only emitted, all with -Werror. $2, if given, is another document, whose whole
# files are put there first.
check_doc() {
    local doc=$1 base=${2:-} tree="$work/tree" line path name file

    if [ -n "$base" ]; then
        extract_whole_files "$base" | while read -r line path; do
            mkdir -p "$(dirname "$tree/$path")"
            cp "$work/block$line" "$tree/$path"
        done
    fi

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
            (cd "$work/doc-project" && "$COVE" check --tests -Werror --no-warn-missing-docs) </dev/null >/dev/null 2>"$work/stderr"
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

# What a page of the book or of the example programs, $1, shows is what a reader who follows it gets: in order, each file
# is saved, into source/ inside a project, and each ```console command runs, and prints the block's lines. A test's time,
# and a time in milliseconds with decimals, may differ. A block that is not to be run is a ```text one.
check_transcript() {
    local doc=$1 line step times='s/\([0-9]+ ms\)$| *[0-9]+\.[0-9]+ ms/(time)/g'

    mkdir "$work/reader"
    : >"$work/console"

    # A file, not a process substitution, so a failing awk fails the run.
    if ! extract_whole_files "$doc" >"$work/blocks" 2>"$work/stderr"; then
        report_failure "$check"
        return
    fi

    (
        cove() { "$COVE" "$@"; }
        cd "$work/reader" || exit

        while read -r line step; do
            if [[ $step == '$ '* ]]; then
                echo "$step"
                eval "${step#??}" </dev/null
            else
                [ ! -f cove.project ] || step=source/$step
                cp "$work/block$line" "$step"
            fi
        done < <(grep '^[0-9]* \$ ' "$work/console" | sort -n "$work/blocks" -)
    ) >"$work/actual" 2>&1

    if diff <(sed -E "s/^[0-9]+ //; $times" "$work/console") <(sed -E "$times" "$work/actual") >"$work/stderr"; then
        report_pass "$check"
    else
        report_failure "$check"
    fi
}

# The log analyser of the book, changed as its later pages say (tests/book_logstats.py), keeps working.
check_book_logstats() {
    if python3 tests/book_logstats.py "$COVE" "$work" -Werror "${STRICT_C[@]}" >"$work/stderr" 2>&1; then
        report_pass "$check"
    else
        report_failure "$check"
    fi
}

# The profile converter (docs/profiling.md) on a recorded `perf script` text, so it needs no perf; started with python3
# only, as the converter is Python. The recorded executable's path becomes $work/bin/hello, beside which its names file
# is. Then std::fmt's table of powers of ten, also written by Python, the documents' prose checker on its fixtures,
# the code conventions' style checker on its fixtures and lib/, and the examples in the docstrings of the API
# reference's generator and of the result cache's audit.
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

    if python3 -B -m doctest tools/tests/cache_audit.py >"$work/stderr" 2>&1; then
        report_pass cache-audit/doctest
    else
        report_failure cache-audit/doctest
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
        report_pass "$check"
    else
        report_gen_api_failure "$check" "the API reference is not checked"
    fi
}

# The doc statements of std::posix marked `optional` hold their layouts in a build whose flags declare their names:
# `-D_GNU_SOURCE` declares every name that Cove's default flags leave out, those of one architecture apart, which the
# default build of their own architecture checks.
check_api_posix_gnu() {
    if python3 tools/docs/gen_api.py --doc-format --cflag -D_GNU_SOURCE "$COVE" std::posix \
        </dev/null >"$work/stderr" 2>&1; then
        report_pass "$check"
    else
        report_gen_api_failure "$check" "std::posix's optional doc statements are not checked"
    fi
}

# Whether each example of the project in the working directory uses its word: `words` names an example's file and its
# word's key on a line, and the project's index has a `word` line for each use. Prints the lines of those that do not.
word_uses() {
    "$COVE" check --index --tests | python3 "$ROOT/tools/docs/cove_index.py" >index &&
        awk -F'\t' 'NR == FNR { if ($1 == "word") used[$2 "\t" $6]; next } !($0 in used)' index words >unused &&
        { ! grep . unused || ! echo "the examples named above do not use their word"; }
}

# Every example of lib/'s doc comments is formatted, compiles and, but for a module's, a trait's and one labelled
# `Example (not run):`, runs (docs/conventions.md, Examples and Markdown): gen_api.py writes each into a module of a
# project of at most 400, or of one, gnu, for the names that only -D_GNU_SOURCE declares, and example_project checks the
# projects one after another, which bounds cove's memory. With the mode $1 `--word-examples` in place of `--examples`,
# so are the examples of src/lex/words.h, each of which must use its word (word_uses).
check_api_examples() {
    local project failed=0

    if ! python3 tools/docs/gen_api.py "$1" "$COVE" "$work/examples" </dev/null >"$work/stderr" 2>&1; then
        report_gen_api_failure "$check" "the examples are not built"
        return
    fi

    : >"$work/stderr"

    for project in "$work"/examples/{,*/}cove.project; do
        [ ! -f "$project" ] || example_project "$(dirname "$project")" || failed=1
    done

    if ((failed)); then report_failure "$check"; else report_pass "$check"; fi
}

# Whether the examples of the project $1 pass, each a test for each that runs, built with the strict C flags as a
# document's whole file with main is, and with ASan and UBSan; clang's warning that a C function is deprecated fails
# none, as std documents those too. An example starts in an empty directory of its own and leaves it empty. cove fmt
# takes the test's C flags, as the header cache keeps one reading of the C headers for each set of flags. Else
# $work/stderr gains the output, and the place of each example that it names, from the example's first line.
example_project() {
    local example flags=("${STRICT_C[@]}" --cflag -Wno-error=deprecated-declarations)

    (cd "$1" &&
        { "$COVE" fmt --check "${flags[@]}" ||
            ! echo "cove fmt would change the examples named above, or cannot parse them"; } &&
        "$COVE" test -Werror -j "$JOBS" "${flags[@]}" &&
        find scratch -mindepth 2 >left && { ! grep . left || ! echo "the examples left the files named above behind"; } &&
        { [ ! -f words ] || word_uses; }
    ) </dev/null >"$work/output" 2>&1 && return 0

    grep -v '^ok ' "$work/output" >>"$work/stderr"

    for example in $(grep -v '^ok ' "$work/output" | grep -oE '(example|run)_[0-9]+' | sed 's/run/example/' | sort -u); do
        echo "$example is the example of $(head -qn 1 "$1/source/$example"{,_test}.cove 2>/dev/null | cut -c4-)"
    done >>"$work/stderr"
    return 1
}

# The website builds with no warning (mkdocs.yml), skipped unless MKDOCS names an mkdocs, as `make test` does once
# `make docs` has installed one. Never --quiet: it drops the warnings that --strict counts.
check_site() {
    if [ -z "${MKDOCS:-}" ]; then
        report_skip "$check" "the website is not built: MkDocs is not installed here; run make docs once"
    elif NO_MKDOCS_2_WARNING=1 "$MKDOCS" build --strict --site-dir "$work/site" </dev/null >"$work/stderr" 2>&1; then
        report_pass "$check"
    else
        report_failure "$check"
    fi
}

# Check <n> has the directory $TMP/check<n> and, until its function returns, $TMP/check<n>.running.
started=0       # checks started
considered=0    # checks started or left out by ONLY
printed=0       # lines of $TMP/results printed
pass=0
fail=0
skip=0
declare -a peak_of    # the expected peak in MB of each check's shell, by its process id
# ONLY's patterns, read once with read -ra, so the shell never expands them against files; without ONLY, `*`.
read -ra only_patterns <<<"${ONLY:-*}"

# True when the check named $1 is to run: one of ONLY's patterns, a bash glob, matches the whole name.
selected() {
    local pattern

    for pattern in "${only_patterns[@]}"; do
        # $pattern is unquoted on purpose: it is a glob.
        [[ $1 == $pattern ]] && return 0
    done
    return 1
}

# Prints the MB the checks still running are expected to reach at most, together.
claimed_mb() {
    local pid sum=0

    for pid in $(jobs -rp); do
        sum=$((sum + peak_of[pid]))
    done
    echo "$sum"
}

# Prints a hash of the mode, name and content of every file at or under the path $1, following links, without
# __pycache__ directories, which Python writes again from the sources.
hash_path() {
    {
        find -L "$1" -name __pycache__ -prune -o -type f -printf '%m %p\n' | LC_ALL=C sort
        find -L "$1" -name __pycache__ -prune -o -type f -print0 | LC_ALL=C sort -z | xargs -0r sha256sum
    } | sha256sum
}

# Sets $key, the result cache's key of the check $check, from the run stamp, the check's name, the command $@ and the
# files of each path of $inputs, each path hashed once per run. An input that does not exist ends the run with status
# 2, as the key could not stand for what the check reads.
cache_key() {
    local path parts="$run_hash"$'\n'"$check"$'\n'"$*"

    for path in $inputs; do
        if [ -z "${input_hashes[$path]:-}" ]; then
            [ -e "$path" ] || { echo "tests/run.sh: the input $path of $check does not exist" >&2; exit 2; }
            input_hashes[$path]=$(hash_path "$path")
        fi
        parts+=$'\n'"$path ${input_hashes[$path]}"
    done
    key=$(sha256sum <<<"$parts" | cut -d ' ' -f 1)
}

# Starts the check named $2, of the class $1, unless ONLY leaves it out: the function $4 with the arguments after it,
# in a background shell with the directory $work and $check set to its name, its output appended to $TMP/results,
# which every check shares. $3 lists the check's inputs, the paths relative to the repository root that it reads,
# separated by spaces; with the result cache in use, a check whose key (cache_key) has a stored pass is not run, and its
# stored lines go to $TMP/results, unless FRESH is 1. Otherwise it waits for a check to end until none runs, or until
# fewer than JOBS run, the peaks of those running and its own fit in memory_budget, and its own fits in mem_headroom
# now; so the admission plans for every check reaching its peak and still adapts when other
# programs take memory. Each line is one write, so lines of checks running at once never mix, and they come in the
# order the results end. The shell also copies its lines to $work.lines, and when every one is a pass, stores them, each
# time replaced by (cached), as $TMP/passed/<key>, which keep_passes keeps at the end. $work.running, which holds the
# name, goes when the function returns, and $work after it. The shell takes SIGINT's default action back, which bash
# sets to ignored in a background shell, so Ctrl-C ends every check. Nothing that starts a process stands between
# `mkdir "$work"` and the shell: the cache's audit takes the next process the main shell starts after that mkdir for
# the check's shell.
start_check() {
    local peak=${PEAK_MB[$1]} running inputs=$3 key=""
    check=$2
    shift 3
    considered=$((considered + 1))
    selected "$check" || return 0
    started=$((started + 1))

    if [ -n "$cache_dir" ]; then
        cache_key "$@"
        if ((!FRESH)) && [ -f "$cache_dir/$key" ]; then
            cp "$cache_dir/$key" "$TMP/passed/" && cat "$cache_dir/$key" >>"$TMP/results"
            return 0
        fi
    fi

    while running=$(jobs -rp | wc -l); ((running > 0)) && ((running >= JOBS ||
        $(claimed_mb) + peak > memory_budget || $(mem_headroom) < peak)); do
        wait -n
        print_results
    done

    print_results
    work="$TMP/check$started"
    [ -z "${CACHE_AUDIT:-}" ] || printf '%s\t%s\t%s\n' "$work" "$check" "$inputs" >>"$CACHE_AUDIT"
    mkdir "$work"
    echo "$check" >"$work.running"
    {
        trap - INT
        mark=$(clock)
        { "$@"; : >"$work.returned"; } 2>&1 </dev/null | tee -a "$TMP/results" >"$work.lines"
        # Only a function that returned has reported every result: one whose shell ended early keeps $work.running, so
        # the run reports it as a failure, and stores no pass. A pass is written whole before it is named by its key,
        # so a check ended meanwhile leaves no part of one.
        [ -e "$work.returned" ] && rm "$work.running" && [ -n "$key" ] && [ -s "$work.lines" ] &&
            ! grep -qv '^ok   ' "$work.lines" && sed -E 's/^(ok   .*) \([^()]*\)/\1 (cached)/' "$work.lines" >"$work.pass" &&
            mv "$work.pass" "$TMP/passed/$key"
        rm -rf "$work.returned" "$work.lines" "$work.pass" "$work"
    } &
    peak_of[$!]=$peak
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
            "ok   "*) pass=$((pass + 1)) && [[ $line == *" (cached)"* ]] && cached=$((cached + 1)) ;;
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
    ((cached > 0)) && printf '; %d passes taken from earlier runs (FRESH=1 runs every check)' "$cached"
    printf '%s' "$cache_note"
    ((left_out_runs > 0)) && printf "; std's %d target runs left out (STD_TARGETS=0)" "$left_out_runs"
    if [ -n "${ONLY:-}" ]; then
        printf '; ONLY selected %d of %d checks' "$started" "$considered"
    fi
    if ((!finished)); then
        printf '; the run ended early, so not every check reported'
    fi

    echo
}

# Moves this run's passes, $TMP/passed, into the result cache, when nothing they were keyed on changed while the run
# went on: the run stamp is the same, and no file or directory at or under an input has a status change time after
# $TMP/stamped, which no tool can set back. Else it keeps nothing and says so in the last line. It removes the
# directories of other run stamps, named by their hashes, which no key can match again, and nothing else of
# TEST_CACHE; a whole run without ONLY then replaces this stamp's directory with its passes, so it holds one file per
# check, and a run with ONLY or one ended early adds to it.
keep_passes() {
    [ -n "$cache_dir" ] && [ -n "$(ls -A "$TMP/passed")" ] || return 0
    if [ "$(run_stamp)" != "$run_hash" ] || [ -n "$(find -L "${!input_hashes[@]}" -name __pycache__ -prune -o \
        -cnewer "$TMP/stamped" -print -quit)" ]; then
        cache_note="; files it reads changed while it ran, so it kept no pass for later runs"
        return 0
    fi
    find "$TEST_CACHE" -mindepth 1 -maxdepth 1 -regextype egrep -regex '.*/[0-9a-f]{64}' ! -name "$run_hash" \
        -exec rm -rf {} + 2>/dev/null
    ((finished)) && [ -z "${ONLY:-}" ] && rm -rf "$cache_dir"
    mkdir -p "$cache_dir" && find "$TMP/passed" -type f -exec mv -t "$cache_dir" {} +
}

# Runs at every exit, whole or early (Ctrl-C, or a signal to this shell alone such as `make test | head`'s): ends the
# checks still running and the processes under them, keeps the passes for later runs, prints what they reported and
# the summary, then removes $TMP. The printing is a subshell, so a reader that has gone ends only it.
finish() {
    trap '' INT TERM
    for job in $(jobs -p); do
        end_tree "$job"
    done
    keep_passes
    (print_results; print_summary)
    rm -rf "$TMP"
}

# A signal makes a normal exit with status 130, ignoring the same signals while the run ends, so a second Ctrl-C cannot
# cut the summary short.
trap 'trap "" INT TERM; exit 130' INT TERM
trap finish EXIT

# A check of a name nothing declares reads what every module of std declares and keeps it (docs/build/editor-index.md,
# Names), with the C headers of all of std in the header cache: once here, not by many checks at once.
mkdir "$TMP/names"
printf 'int main() {\n    return not_declared();\n}\n' >"$TMP/names/main.cove"
"$COVE" check "$TMP/names/main.cove" >/dev/null 2>&1

# lib/'s examples first, as they take longest, then std's native runs, each a check of its own; then fmt/std,
# simdutf's and the API reference's, the next longest of one piece. A heavy check that does not fit holds back the light
# ones behind it only until the heavy ones have started. Each std run is its copy, the /proc/cpuinfo flags it needs and
# cove test's options, between bars. -UNDEBUG: optimized code with the asserts that release leaves out.
std_runs=("std||" "std||--release" "std||--release --cflag -UNDEBUG" "std-ubsan||" "std-tsan||")

# Then std's target runs, which STD_TARGETS=0 leaves out unless ONLY is given (start_std_runs): first as release with
# asserts once per wider instruction set level the host has, so the #ifdef branches of std's target files run
# (.agents/ssot/simd-in-std.md), judged like the -UNDEBUG run. Each entry is the /proc/cpuinfo flags it needs, a bar,
# and the C flags. The flags needed are every feature the C flags let the compiler use: on x86-64, the x86-64-v2 level's
# (the SSSE3 branches) and the x86-64-v3 level's (the AVX2 ones) as the psABI lists them, in /proc/cpuinfo's names (pni
# is SSE3, abm LZCNT), and PCLMULQDQ; and x86-64-v4's AVX-512 features with VPCLMULQDQ, which make CRC-32's fold_kind
# the constant 512-bit fold, and VPOPCNTDQ, which makes the bit set's popcount kernel the constant vpopcntq one.
# CRC-32's and the popcount's tests run every kernel the processor has whatever the flags, so the SKIP line of that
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

target_runs=()
for entry in "${wide[@]}"; do
    # The flags are unquoted on purpose: each gets its own --cflag.
    target_runs+=("std|${entry%%|*}|--release --cflag -UNDEBUG$(printf ' --cflag %s' ${entry#*|})")
done

# Then on the other 64-bit architectures std supports, AArch64 with its target files and RISC-V 64 with the portable
# code, each in a copy built for the target and run under QEMU (check_std_run), also target runs, started with the
# others. Each entry is a triple, a bar, and the flags of its wider run, if any ($crc, as natively above). The host's
# own architecture is left out, as the runs above test it.
cross=("aarch64-linux-gnu|$crc" "riscv64-linux-gnu|")

for entry in "${cross[@]}"; do
    triple=${entry%%|*}
    flags=${entry#*|}
    [ "${triple%%-*}" == "$(uname -m)" ] && continue
    target_runs+=("std-$triple||" "std-$triple||--release --cflag -UNDEBUG")
    # $flags is unquoted on purpose: each of its flags gets its own --cflag.
    [ -n "$flags" ] && target_runs+=("std-$triple||--release --cflag -UNDEBUG$(printf ' --cflag %s' $flags)")
done

# The inputs of every std run and of fmt/std: std's tests and all of lib/, as a test may import any module.
STD_INPUTS="tests/std/cove.project tests/std/source lib"

# Starts a std run for each argument after the first, <copy>|<needs>|<options>. $1 is 1 when they are target runs,
# which are left out, and counted for the last line, when targets_left_out is 1.
start_std_runs() {
    local target=$1 entry copy needs options
    shift

    if ((target && targets_left_out)); then
        left_out_runs=$((left_out_runs + $#))
        return
    fi

    for entry; do
        IFS='|' read -r copy needs options <<<"$entry"
        # $options is unquoted on purpose: it holds zero or more separate options.
        start_check heavy "$copy ${options:-debug}" "$STD_INPUTS" check_std_run "$copy" "$needs" $options
    done
}

# The inputs of the API reference's checks: gen_api.py reads lib/'s doc comments and looks up the guide pages in docs/.
API_INPUTS="lib tools/docs docs"

command -v python3 >/dev/null && start_check heavy api/examples "$API_INPUTS" check_api_examples --examples
start_std_runs 0 "${std_runs[@]}"
start_std_runs 1 "${target_runs[@]}"

start_check heavy fmt/std "$STD_INPUTS" check_fmt_std
start_check heavy simdutf "tests/simdutf/cove.project tests/simdutf/source lib" check_simdutf

# What protoc-gen-cove's checks read beside their own files: the schemas, and the lexer's keywords.
PLUGIN_INPUTS="tests/protoc_gen_cove.sh tools/protoc-gen-cove/cove.project tools/protoc-gen-cove/generate.sh"
PLUGIN_INPUTS+=" tools/protoc-gen-cove/source tests/protobuf tests/std/source/protobuf src/lex/lexer.cpp lib"
start_check wide protoc-gen-cove "$PLUGIN_INPUTS" check_protoc_gen_cove
start_check wide "protoc-gen-cove protoc" "$PLUGIN_INPUTS" check_protoc 3 schema fixtures
start_check wide "protoc-gen-cove editions" "$PLUGIN_INPUTS" check_protoc 27 editions
command -v python3 >/dev/null && start_check heavy api-docs "$API_INPUTS" check_api_docs
command -v python3 >/dev/null && start_check heavy api/posix-gnu "$API_INPUTS" check_api_posix_gnu
command -v python3 >/dev/null && start_check heavy api/word-examples "$API_INPUTS" check_api_examples --word-examples

# A single file's inputs are its test's directory and all of lib/, which its imports search.
for dir in tests/run/*/; do
    start_check light "run/$(basename "$dir")" "${dir%/} lib" check_run "$dir"
done

for dir in tests/errors/*/; do
    start_check light "errors/$(basename "$dir")" "${dir%/} lib" check_error "$dir"
done

for dir in tests/diagnostics/*/; do
    [ -d "$dir" ] || continue
    start_check light "diagnostics/$(basename "$dir")" "${dir%/} lib" check_diagnostic "$dir"
done

for dir in tests/format/*/; do
    start_check light "format/$(basename "$dir")" "${dir%/} lib" check_format "$dir"
done

for expected in tests/deps/*.expected; do
    start_check light "deps/$(basename "$expected" .expected)" "$expected tests/run/$(basename "$expected" .expected) lib" \
        check_deps "$expected"
done

# The cases of the known gaps, a check per area of .agents/ssot, and the names both sides give.
if command -v python3 >/dev/null; then
    start_check light gaps/names "tests/gaps.py tests/gaps .agents/ssot" check_gaps --names
    for cases in tests/gaps/*.txt; do
        area=$(basename "$cases" .txt)
        start_check wide "gaps/$area" "tests/gaps.py $cases .agents/ssot/$area.md lib tools/docs" check_gaps "$COVE" "$cases"
    done
fi

# The inputs of every project script but its own file: the fixture and the helpers, of the scripts and of the tables in
# test_index_*.sh, the tests of tests/run, tests/diagnostics and tests/errors that several scripts read, lib/, the tools
# that test_api_docs.sh, test_index_missing.sh and test_query.sh run, and what test_vscode.sh reads of the extension, the
# lexer's keywords, the license and the spec pages hover texts link.
PROJECT_INPUTS="tests/project/lib.sh tests/project/fixes.py tests/project/fixture tests/run tests/diagnostics"
PROJECT_INPUTS+=" tests/errors lib tools editors src/lex/lexer.cpp LICENSE docs/spec"

for script in tests/project/test_*.sh; do
    class=wide
    # test_vscode.sh reads all of std to check its doc comments, test_extract.sh runs many coves at once.
    [[ $script == */test_vscode.sh || $script == */test_extract.sh ]] && class=largest
    start_check "$class" "project/$(basename "$script" .sh)" "$script $PROJECT_INPUTS" check_project "$script"
done

for doc in README.md docs/*.md docs/*/*.md; do
    class=light
    [[ $doc == docs/std/* ]] && class=wide
    base=

    if [[ $doc == docs/book/a-c-library.md ]] && ! pkg-config --exists zlib; then
        for name in "$doc" "$doc:console"; do
            start_check light "$name" "$doc" report_skip "$name" "pkg-config finds no zlib; its package is zlib1g-dev"
        done
        continue
    fi

    # The tour's pages build one program, whose geo.cove the page Modules shows.
    [[ $doc == docs/tour/* && $doc != docs/tour/modules.md ]] && base=docs/tour/modules.md
    start_check "$class" "$doc" "$doc $base lib" check_doc "$doc" $base
    [[ $doc != docs/book/* && $doc != docs/examples/* ]] || start_check light "$doc:console" "$doc lib" check_transcript "$doc"
done

command -v python3 >/dev/null && start_check light docs/book/logstats "tests/book_logstats.py docs/book/a-log-analyser.md \
    docs/book/finding-the-slow-part.md docs/book/a-faster-log-analyser.md lib" check_book_logstats

# gen_api.py's doctests look up the guide pages in docs/, and prose_check.py's documents are README.md and docs/.
command -v python3 >/dev/null && start_check light tools "tests/profile tests/docs tests/style tools lib docs README.md" \
    check_profile
start_check light site "mkdocs.yml README.md docs tools/mkdocs" check_site

# A typo in ONLY must not look like a passing run.
if [ -n "${ONLY:-}" ] && ((started == 0)); then
    echo "tests/run.sh: ONLY='$ONLY' selects none of the $considered checks" >&2
    finished=1
    exit 2
fi

# The last checks' results as they end. The longest go on at the end, so the results are read each second, not only
# when a check ends.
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

# Every std run that passed ran as many tests as std debug.
work="$TMP/std-counts.d" && mkdir "$work" && mark=$(clock) && check_std_counts >>"$TMP/results"

print_results
finished=1
exit $((fail > 0))
