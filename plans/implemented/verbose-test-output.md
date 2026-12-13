# Verbose make test output — Implementation Plan

## Overview

`make test` runs [tests/run.sh](tests/run.sh), which runs about 620 checks, `JOBS` at a time, each in a background shell. Today each check prints into a report of its own. The script prints the reports in the order the checks started, leaves out the `PASS` lines, and prints std's report last ([tests/run.sh:602-706](tests/run.sh#L602)). This plan makes the output follow the run instead. Each result gets a line as it ends, in the order the results end, with the time it took. Each of std's runs shows as soon as it ends. A failure's output goes into a Failures section at the end, before the totals. `make test FAILURES=now` prints it under its line, as today. A run stopped by Ctrl-C still prints the failures and counts it has. The last line gives the run's wall-clock time.

The change is confined to the reporting part of `tests/run.sh`. Every check appends its result lines to one shared file, `$TMP/results`, and the main shell prints the lines it has not printed yet. A check's own logic and its calls of `report_pass`, `report_failure` and `report_skip` stay as they are. The Makefile changes only in a comment. `CLAUDE.md`, two `docs/build/` pages and four `.agents/ssot/` files describe the new output.

**Budget (hard):** `tests/run.sh` grows from 448 to at most 503 code lines (non-blank lines that are not only a comment), and its diff adds at most 95 code lines. With comments the file grows by about 85 lines. The Makefile adds no code line. A prototype of this design measured 498 code lines and 85 added.[^prototype] Documents are outside the budget.

---

## Architecture Decisions

### 1. Every check appends its results to one file; the main shell prints its new lines

`start_check` sends a check's standard output and error to `$TMP/results` with `>>`, the same file for every check. Each result is one line, written by one `echo` or `printf`. A line is one write, and `>>` opens the file for appending, so every line lands whole at the file's end.[^one-write] The file therefore holds the results in the order they ended. `print_results`, in the main shell, prints the lines after the last one it printed, counting them as it goes.

The precedent is `report_test` in [src/project/test_runner.cpp:283](src/project/test_runner.cpp#L283), how `cove test` reports. It prints each test as it ends, in the order the tests end, as `ok   <name> (<ms> ms)`, `FAIL <name> (<ms> ms): <reason>` or `skip …`, and ends with `<n> passed, <m> failed, <k> skipped` ([test_runner.cpp:497](src/project/test_runner.cpp#L497)). This plan follows its order and line shapes. It deviates in two ways: a failure's output waits for the end by default (the user's decision 2), and the totals add the run's time (decision 3).[^shared-file]

### 2. Result lines

| Result | Line |
|---|---|
| passed | `ok   run/shapes (1.2 s)` |
| failed | `FAIL run/shapes (1.2 s)` |
| skipped | `SKIP simdutf (0.4 s): std::text::simdutf is not tested: …` |
| a check's shell ended before its function returned | `FAIL check_run tests/run/shapes/: its shell ended before its result` (no time: it is not known) |

`ok` is followed by three spaces, so the names line up under `FAIL` and `SKIP`, as in `cove test`. A skip's reason moves after the time, as a failure's reason does in `cove test`.[^skip-time]

A line printed by a check's commands outside `report_*`, such as an error of `cp`, is printed as it is and not counted, as today.

### 3. A result's time runs from its check's start or its previous result

The background shell of a check sets `mark` to the current time in microseconds as its first action, so the wait for a free slot is left out. Each `report_*` call takes the time since `mark` and moves `mark` to now. So a check of one result reports its whole time, and each result of a check of several reports its own piece: each of std's runs, each block of a document, each step of `check_profile`.[^time-rule]

Time comes from bash's `EPOCHREALTIME` (bash 5.0 and later), a number of seconds with six decimals. Its decimal separator follows the locale, so `${EPOCHREALTIME/[.,]/}` removes the `.` or `,` and leaves microseconds.

`format_time` prints a time in microseconds:

| Time taken | Printed |
|---|---|
| 0.04 s | `0.0 s` |
| 3.456 s | `3.5 s` |
| 59.96 s | `1 min 0 s` |
| 125.4 s | `2 min 5 s` |
| 1051.2 s | `17 min 31 s` |

Below a minute it rounds to the nearest tenth of a second; from a minute up, to the nearest second. A time that rounds to 60.0 s counts as a minute.

### 4. A failure's output goes to the end, or under its line with `FAILURES=now`

`report_failure` writes `$work/stderr`, indented by four spaces as today, into a file of its own, `$TMP/failure.XXXXXX` (from `mktemp`). It then prints `FAIL <name> (<time>)`, a tab and that file's path, in one line. `print_results` prints the line without the tab and the path. With `FAILURES=end`, the default, it appends the `FAIL` line and the file's text to `$TMP/failures`. With `FAILURES=now` it prints the file's text right under the line.

At the end, when `$TMP/failures` is not empty, `print_summary` prints a blank line, `Failures:`, and the file. Every `FAIL` line appears there, including one without output (the "shell ended" line).

`FAILURES` takes `end` or `now`; unset or empty means `end`. Any other value stops the script before any check, as a bad `JOBS` does: exit status 2 and the line `tests/run.sh: FAILURES must be end or now, not '<value>'` on standard error. `make test FAILURES=now` needs no Makefile change, as make passes a variable set on its command line to the recipe's environment, as it does for `JOBS`.[^make-env]

### 5. The last line gives the counts and the run's time, and says when the run ended early

`run_start` holds the time the script started. The last line is `<n> passed, <m> failed, <k> skipped in <time>`, with `<time>` from `format_time`. A run that did not reach its end adds `; the run ended early, so not every check reported`. The flag `finished`, set to 1 just before the script's last `exit`, tells the two apart.

### 6. Every end of the run goes through one EXIT trap, `finish`

`finish` ignores `INT` and `TERM`, ends the checks still running with `end_tree` (as today's trap does), prints the results not yet printed and the summary in a subshell, then removes `$TMP`. A second trap, `trap 'trap "" INT TERM; exit 130' INT TERM`, turns Ctrl-C and `SIGTERM` into a normal exit with status 130, so `finish` runs once.[^signals]

| How the run ends | What is printed | Exit status |
|---|---|---|
| every check reported, none failed | the results, the totals | 0 |
| every check reported, some failed | the results, the Failures section, the totals | 1 |
| Ctrl-C (`SIGINT` to the whole process group) | the results so far, the Failures section if any, the totals with "ended early" | 130 |
| `SIGINT` or `SIGTERM` to the script alone | as Ctrl-C | 130 |
| the reader went away (`make test \| head`) | what the reader took; `$TMP` is removed | 141, by `SIGPIPE` |
| `SIGKILL` (the guard's kill) | nothing more | killed |

### 7. Results are read after each check starts, and each second once the last checks run

`start_check` calls `print_results` before it starts a check, as it calls `print_reports` today. While every slot is busy it waits with `wait -n`, which returns when a check ends, so a result waits at most until some check ends. After the last `start_check`, the loop that waits for the remaining checks sleeps one second, then calls `print_results`. std's check runs alone for its last minutes, so without the sleep its later runs would print only when it ends.[^poll]

### 8. A check's directory goes when its function returns; `$work.running` marks a check still running

`start_check` writes the check's function and arguments to `$TMP/check<n>.running`, beside its directory `$TMP/check<n>`. The background shell removes the `.running` file once the function returns, then the directory. After the final `wait`, every `.running` file left gives the line `FAIL <function and arguments>: its shell ended before its result`, appended to `$TMP/results`. A shell killed while it removes its directory has already reported, and its `.running` file is gone, so it gets no such line.

This replaces the `done` files and `print_report`'s removal of the directory. The failure files live in `$TMP`, not in `$work`, so they outlive the directory.

### 9. The progress line goes; `JOBS` stays as it is

The line of counts so far on standard error goes. Every result now prints as it ends, so the stream itself shows the progress.[^progress] `JOBS`, its default and its check are unchanged.

---

## Internal Structure

The new and changed functions. Comments follow the file's style: a comment above each function saying what it does and what `$1` and the others are.

```bash
# Prints $1, a time in microseconds, as a result line shows it: tenths of a second under a minute, else minutes and
# seconds, each rounded to the nearest. 100000 microseconds are a tenth of a second, 600 tenths a minute.
format_time() {
    local tenths=$((($1 + 50000) / 100000)) seconds=$((($1 + 500000) / 1000000))

    if ((tenths < 600)); then
        printf '%d.%d s' $((tenths / 10)) $((tenths % 10))
    else
        printf '%d min %d s' $((seconds / 60)) $((seconds % 60))
    fi
}

# Sets $took to the time since $mark, when the running check started or gave its previous result, and moves $mark to
# now, so each result of a check of several gets the time of its own piece.
take_time() {
    local now=${EPOCHREALTIME/[.,]/}

    took=$(format_time $((now - mark)))
    mark=$now
}

report_pass() {
    take_time
    echo "ok   $1 ($took)"
}

report_failure() {
    local output

    take_time
    output=$(mktemp "$TMP/failure.XXXXXX")
    sed -e 's/^/    /' -e '$a\' "$work/stderr" >"$output"
    printf 'FAIL %s (%s)\t%s\n' "$1" "$took" "$output"
}

report_skip() {
    take_time
    echo "SKIP $1 ($took): $2"
}
```

`start_check`'s last line becomes:

```bash
    echo "$*" >"$work.running"
    { trap - INT; mark=${EPOCHREALTIME/[.,]/}; "$@" >>"$TMP/results" 2>&1 </dev/null; rm "$work.running"; rm -rf "$work"; } &
```

`print_results` replaces `print_report` and `print_reports`:

```bash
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
```

`read` returns false for a last line without its newline, so a line still being written is not counted, and the next call reads it again from the start.

```bash
print_summary() {
    if [ -s "$TMP/failures" ]; then
        printf '\nFailures:\n'
        cat "$TMP/failures"
    fi

    printf '%d passed, %d failed, %d skipped in %s' "$pass" "$fail" "$skip" \
        "$(format_time $((${EPOCHREALTIME/[.,]/} - run_start)))"
    if ((!finished)); then
        printf '; the run ended early, so not every check reported'
    fi

    echo
}

finish() {
    trap '' INT TERM
    for job in $(jobs -p); do
        end_tree "$job"
    done
    (print_results; print_summary)
    rm -rf "$TMP"
}

trap 'trap "" INT TERM; exit 130' INT TERM
trap finish EXIT
```

The end of the script:

```bash
# The last checks' results as they end. std's runs, the longest, go on alone at the end, so the results are read
# each second, not only when a check ends.
while (($(jobs -rp | wc -l) > 0)); do
    sleep 1
    print_results
done
wait

for running in "$TMP"/check*.running; do
    if [ -e "$running" ]; then
        echo "FAIL $(cat "$running"): its shell ended before its result" >>"$TMP/results"
    fi
done

print_results
finished=1
exit $((fail > 0))
```

---

## Ordered Implementation Steps

All paths are in the worktree. Line numbers are of `main` at e4fcdfb9.

1. **`tests/run.sh`: settings.** After `JOBS=$((10#$JOBS))` ([tests/run.sh:77](tests/run.sh#L77)) add the `FAILURES` default and check of decision 4, then `run_start=${EPOCHREALTIME/[.,]/}` with a comment (microseconds: `EPOCHREALTIME` without its point, a comma in some locales) and `finished=0` with a comment (1 once every check has reported, so the totals can say when the run ended early). Check: `FAILURES=bad bash tests/run.sh build/debug_checked/cove; echo $?` prints the message and `2`.

2. **`tests/run.sh`: the temporary directory.** Remove the `trap … EXIT` line at [tests/run.sh:92](tests/run.sh#L92) and its comment at line 90; the traps move to step 5. After `TMP=$(mktemp -d)` add `: >"$TMP/results"`, so `tail` finds the file before any check writes. Check: `grep -n '^trap' tests/run.sh` finds nothing until step 5.

3. **`tests/run.sh`: the report functions.** Replace `report_pass`, `report_failure` and `report_skip` ([tests/run.sh:109-125](tests/run.sh#L109)) with `format_time`, `take_time` and the three new functions of Internal Structure. Keep the comment on `report_pass` that a check reports by printing, never by counting, naming `print_results` instead of `print_reports`. `report_failure`'s comment says it prints the `FAIL` line with, after a tab, the file holding `$work/stderr` indented, and keeps the `$a\` explanation. Check: `grep -n 'PASS' tests/run.sh` finds nothing.

4. **`tests/run.sh`: `start_check`.** In [tests/run.sh:602-622](tests/run.sh#L602): `started`'s comment says check `<n>` has the directory `$TMP/check<n>` and, until its function returns, `$TMP/check<n>.running`; `printed`'s comment says it counts the lines of `$TMP/results` printed. In `start_check`, call `print_results` where it calls `print_reports`, write `"$*"` to `$work.running` where it writes `$work/check`, and use the background line of Internal Structure. Its comment says the output is appended to `$TMP/results`, which every check shares; that each line is one write, so lines of checks running at once never mix and come in the order the results end; that `$work.running` goes when the function returns and `$work` after it; and keeps the `SIGINT` sentence.

5. **`tests/run.sh`: printing and the end of the run.** Replace `print_report` and `print_reports` ([tests/run.sh:624-650](tests/run.sh#L624)) with `print_results`, `print_summary` and `finish` of Internal Structure, each with a comment. `finish`'s comment says it runs at every exit, whole or early (Ctrl-C, or a signal to this shell alone such as `make test | head`'s); that it ends the checks still running and the processes under them, prints what they reported and the summary, then removes `$TMP`; and that the printing is a subshell, so a reader that has gone ends only it. Then put the two `trap` lines, with the comment that a signal makes a normal exit with status 130, ignoring the same signals while the run ends, so a second Ctrl-C cannot cut the summary short. Check: `bash -n tests/run.sh`.

6. **`tests/run.sh`: the end.** Replace [tests/run.sh:687-706](tests/run.sh#L687), from `# The last checks' reports as they end` to `[ "$fail" -eq 0 ]`, with the end of Internal Structure. Its first comment line must read `# The last checks' results as they end.` exactly: the verification harness finds it. Keep the comment above the `.running` loop (a check whose shell ended before its function returned, killed by the out-of-memory killer for one, is a failure, never nothing). Check: `grep -n 'done"\|print_report\|so far' tests/run.sh` finds nothing.

7. **`tests/run.sh`: the header comment.** Replace the paragraph at [tests/run.sh:44-48](tests/run.sh#L44) with:

    ```text
    # The checks run JOBS at a time (default: the CPU count, at most 4), each in a background shell with a directory of its
    # own, $work. Each check appends a line per result to one file, which the run prints as the lines come, so they are in
    # the order the results end: `ok   <name> (<time>)`, `FAIL <name> (<time>)` or `SKIP <name> (<time>): <reason>`.
    # A result's time runs from its check's start or its previous result, so the wait for a free slot is left out, and
    # each of std's runs, one check started first, shows its own. A failure's output is printed at the end, in a Failures
    # section before the totals, or under its line with FAILURES=now. The last line gives the counts and the run's time;
    # a run ended early, by Ctrl-C for one, still prints the failures and counts it has, and says that it ended early.
    ```

    Check: `awk 'NR >= 44 && NR <= 52 && length > 120' tests/run.sh` prints nothing (the new paragraph keeps the file's 120-column comments).

8. **`Makefile`.** After the comment line ``# `make test JOBS=n` runs n of tests/run.sh's checks at once (default: the CPU count, at most 4).`` ([Makefile:125](Makefile#L125)), add ``# `make test FAILURES=now` prints a failing check's output under its line instead of at the end.`` Check: `git diff --stat Makefile` shows one line added.

9. **Size check.** `grep -cvE '^\s*(#|$)' tests/run.sh` prints at most 503, and `diff <(git show main:tests/run.sh | grep -vE '^\s*(#|$)') <(grep -vE '^\s*(#|$)' tests/run.sh) | grep -c '^>'` at most 95.

10. **Verification harness.** Run the checks of `## Verification`, items 2 to 4. Delete `tests/run-sample.sh` afterwards; it is never committed.

11. **Documents.** Make the edits of `## Documentation Impact`.

12. **Full run.** Item 5 of `## Verification`, through the guard.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `tests/run.sh` |
| Modify | `Makefile` (one comment line) |
| Modify | `CLAUDE.md` |
| Modify | `docs/build/compiling.md` |
| Modify | `docs/build/projects.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/api-reference.md` |
| Modify | `.agents/ssot/std-simdutf.md` |

---

## Expected Behaviour

All rows but the last can be checked with the harness of `## Verification`. Its sample checks are: `check_pieces`, which reports `pieces 1` to `pieces 3` two seconds apart and then skips `pieces wide`; `check_failing 1` and `check_failing 3`, which fail after one and three seconds with two lines of output; `check_dies`, whose shell kills itself after a second; and the real `check_run tests/run/auto_deref/`. With `JOBS=3`, the output is, times aside from a tenth:

```text
FAIL failing 1 (1.0 s)
ok   pieces 1 (2.0 s)
ok   pieces 2 (2.0 s)
FAIL failing 3 (3.0 s)
ok   run/auto_deref (4.5 s)
ok   pieces 3 (2.0 s)
SKIP pieces wide (0.0 s): this processor lacks avx-pretend
FAIL check_dies: its shell ended before its result

Failures:
FAIL failing 1 (1.0 s)
    first line of output
    second line
FAIL failing 3 (3.0 s)
    first line of output
    second line
FAIL check_dies: its shell ended before its result
4 passed, 3 failed, 1 skipped in 8.6 s
```

The exit status is 1. Bash also prints a `Killed` notice for `check_dies` on standard error, as it does today.

| Case | Expected |
|---|---|
| the run above | lines in the order the results end; `pieces 2` comes before `failing 3`, though `check_pieces` started first and is still running |
| `FAILURES=now` | each `FAIL` line followed by its two indented lines; no `Failures:` section; same totals |
| `FAILURES=` (empty) | as the default, `end` |
| `FAILURES=bad` or `FAILURES=NOW` | `tests/run.sh: FAILURES must be end or now, not 'bad'` on standard error, exit status 2, no check started |
| only passing checks | no `Failures:` section; exit status 0 |
| Ctrl-C after 3.5 s | `FAIL failing 1 (1.0 s)`, `ok   pieces 1 (2.0 s)`, then `Failures:` with `failing 1`'s output, then `1 passed, 1 failed, 0 skipped in 3.5 s; the run ended early, so not every check reported`; exit status 130; no process of the run left; the temporary directory removed |
| two `SIGINT`s at once (`timeout -s INT`, which signals the script and then its group) | as Ctrl-C |
| `SIGINT` to the script alone (`timeout --foreground -s INT`) | as Ctrl-C |
| `\| head -3` | three lines, exit status 141, no process of the run left, the temporary directory removed |
| a check of several results (`check_profile`, `check_doc README.md`) | one line per result, each with its own time |
| the full run (manual, through the guard) | std's debug run's line appears among the other checks' lines, not after them; every result line has a time; the last line matches `<n> passed, <m> failed, <k> skipped in <time>` |

---

## Verification

1. **Syntax and size.** `bash -n tests/run.sh`, and step 9's counts.

2. **The harness.** In the worktree, write the sample checks to the scratchpad and build `tests/run-sample.sh` from the new `tests/run.sh`, replacing everything from the line `# std's check first, check 1` up to the line `# The last checks' results as they end.` with them:

    ```sh
    S=<scratchpad>
    cat >"$S/sample.sh" <<'EOF'
    check_pieces() {
        local i

        for i in 1 2 3; do
            sleep 2
            report_pass "pieces $i"
        done

        report_skip "pieces wide" "this processor lacks avx-pretend"
    }

    check_failing() {
        sleep "$1"
        printf 'first line of output\nsecond line' >"$work/stderr"
        report_failure "failing $1"
    }

    check_dies() {
        sleep 1
        kill -9 $BASHPID
    }

    start_check check_pieces
    start_check check_failing 1
    start_check check_run tests/run/auto_deref/
    start_check check_failing 3
    start_check check_dies

    EOF
    awk -v sample="$S/sample.sh" '
        /^# std.s check first, check 1/ { while ((getline line < sample) > 0) print line; skip = 1 }
        /^# The last checks. results as they end\./ { skip = 0 }
        !skip
    ' tests/run.sh >tests/run-sample.sh
    mkdir -p "$S/tmp"
    COVE=/home/jika/cpp/covelang/build/debug_checked/cove    # any built cove; run.sh's changes do not touch cove
    TMPDIR="$S/tmp" JOBS=3 bash tests/run-sample.sh "$COVE"; echo "status $?"; ls -A "$S/tmp"
    ```

    Expect the output of `## Expected Behaviour`, `status 1`, and nothing from `ls`. Then run it with `FAILURES=now`, `FAILURES=`, `FAILURES=bad` and `FAILURES=NOW`, and compare with the table.

3. **Interrupts.** Save this helper to `$S/killpg.py`. It runs a command in a process group of its own and signals the whole group, as Ctrl-C does:

    ```sh
    cat >"$S/killpg.py" <<'EOF'
    import os, signal, subprocess, sys, time
    p = subprocess.Popen(sys.argv[3:], start_new_session=True)
    time.sleep(float(sys.argv[1]))
    os.killpg(p.pid, getattr(signal, sys.argv[2]))
    print("status", p.wait(timeout=30), flush=True)
    time.sleep(0.5)
    try:
        os.killpg(p.pid, 0)
        print("processes left")
    except ProcessLookupError:
        print("no process left")
    EOF
    TMPDIR="$S/tmp" JOBS=3 python3 -I "$S/killpg.py" 3.5 SIGINT bash tests/run-sample.sh "$COVE"; ls -A "$S/tmp"
    TMPDIR="$S/tmp" JOBS=3 timeout -s INT 3.5 bash tests/run-sample.sh "$COVE"; ls -A "$S/tmp"
    TMPDIR="$S/tmp" JOBS=3 timeout --foreground -s INT 3.5 bash tests/run-sample.sh "$COVE"; ls -A "$S/tmp"
    TMPDIR="$S/tmp" JOBS=3 bash tests/run-sample.sh "$COVE" | head -3; echo "status ${PIPESTATUS[0]}"; sleep 8; ls -A "$S/tmp"
    ```

    Expect the Ctrl-C row of `## Expected Behaviour` for the first three (`status 130` and `no process left` from the helper; `timeout` itself exits 124), the `| head -3` row for the last, and an empty `$S/tmp` after each. Do not use `pgrep -f run-sample` to look for processes left: it also matches the shell that runs it.

4. **Real checks of several results.** Add `start_check check_profile` and `start_check check_doc README.md` to `$S/sample.sh`, build the harness again and run it: `check_profile`'s fifteen results and README's blocks each print a line with its own time.

5. **The full run (manual).** Through the guarded wrapper only, one heavy run at a time: `make test`, then in the log:
    - `grep -cE '^(ok   |FAIL |SKIP )' <log>` equals the sum of the last line's three counts;
    - `grep -nE '^ok   std debug ' <log>` gives a line number smaller than that of the last `^ok   (run|errors|project)/` line;
    - `grep -E '^(ok   |FAIL )' <log> | grep -vcE '\(([0-9]+\.[0-9] s|[0-9]+ min [0-9]+ s)\)'` prints 0, except for "shell ended" lines;
    - the last line matches `^[0-9]+ passed, [0-9]+ failed, [0-9]+ skipped in ([0-9]+\.[0-9] s|[0-9]+ min [0-9]+ s)$`.

    `make test FAILURES=now` needs no full run: the harness of item 2 shows that the variable reaches the script, and step 8's comment is the only Makefile change.

---

## Documentation Impact

- **`CLAUDE.md`**, Building and testing, the `make test` item (line 17):
    - Replace "and prints their `FAIL` and `SKIP` lines in the order the checks start, std's runs, started first, printed last, so the output does not depend on `JOBS` and the other checks' failures show while std's run, with a line of the counts so far on a terminal:" with "and prints a line for each result as it ends, `ok`, `FAIL` or `SKIP` with the time its piece of the check took, each of std's runs on its own line; a failure's output follows in a Failures section at the end (`make test FAILURES=now` prints it under its line), and the last line gives the counts and the run's time, also after Ctrl-C:".
    - "a `SKIP std-<triple>:` line" becomes "a `SKIP std-<triple>` line"; "a `SKIP simdutf:` line" becomes "a `SKIP simdutf` line"; "(`<n> passed, <m> failed, <k> skipped`)" becomes "(`<n> passed, <m> failed, <k> skipped in <time>`)"; "a `SKIP api-docs:` line" becomes "a `SKIP api-docs` line"; "a `SKIP api/examples:` line" becomes "a `SKIP api/examples` line".
- **`docs/build/compiling.md`** ([line 85](docs/build/compiling.md#L85)): "it prints `SKIP std-<triple>:` with the first line of the tool's message instead" becomes "it prints a `SKIP std-<triple>` line with the first line of the tool's message instead".
- **`docs/build/projects.md`** ([line 139](docs/build/projects.md#L139)): "`SKIP simdutf:`", "`SKIP api-docs:`" and "`SKIP api/examples:`" lose their colons.
- **`.agents/ssot/tests.md`**:
    - The summary line (line 3): add, before the final period, "; `make test` prints each result with its time as it ends, failures' output at the end unless `FAILURES=now`".
    - The `parallel-make-test` paragraph (line 37): add at its end "The start-order printing, std's report printed last and the progress line were replaced on 2026-12-13 (below)."
    - After it, a new paragraph: "Verbose `make test` output (user decisions, 2026-12-13, as the user asked to see more while `make test` runs): every result prints a line as it ends, in the order results end, which drops the output that did not depend on `JOBS`; std's runs print as each ends; a failure's output goes into a Failures section at the end, before the totals, and `FAILURES=now` prints it under its line; a run ended early, by Ctrl-C for one, still prints the failures it has; each result line carries its time, measured inside the check, so the wait for a slot is left out, a piece's time for a check of several results; the last line gives the run's time. Plan choices (plan `verbose-test-output`), open to change: every check appends its result lines to one file, `$TMP/results`, one write per line, which the main shell prints after each start and each second once the last checks run; lines `ok   <name> (<time>)`, `FAIL <name> (<time>)` and `SKIP <name> (<time>): <reason>`, after `cove test`'s; a result's time runs from its check's start or previous result; tenths of a second under a minute, `N min S s` from a minute; `FAILURES` takes `end` (the default) or `now`, any other value an error like `JOBS`'s; the totals end `in <time>`, and `; the run ended early, so not every check reported` when the run did not reach its end; Ctrl-C and `SIGTERM` exit with status 130 through one EXIT trap; the progress line on standard error is gone."
    - Known gaps, two bullets after the last: "Verbose `make test` output: a run ended by `SIGKILL`, as the guard's kill, prints nothing more, no Failures section or totals, since no process of the run can act on it." and "Verbose `make test` output: the `FAIL` line of a check whose shell ended before its result has no time, as the shell that measured it is gone."
- **`.agents/ssot/README.md`**:
    - The Tests line (line 73): "; `make test` runs its checks `JOBS` at a time, printed in a fixed order." becomes "; `make test` runs its checks `JOBS` at a time and prints each result with its time as it ends, failures' output at the end unless `FAILURES=now`."
    - The API reference line (line 93): "(a `SKIP api-docs:` line without simdutf)" becomes "(a `SKIP api-docs` line without simdutf)".
- **`.agents/ssot/api-reference.md`** (line 17): "or prints `SKIP api-docs:` with cove's error" becomes "or prints a `SKIP api-docs` line with cove's error".
- **`.agents/ssot/std-simdutf.md`** (line 11): "prints `SKIP simdutf: <why>`" becomes "prints `SKIP simdutf (<time>): <why>`".

`ARCHITECTURE.md`, `docs/build/testing.md`, `docs/build/container-images.md`, the README, the Dockerfile and `.github/workflows/ci.yml` need no change: none describes the lines of `tests/run.sh`, and the Dockerfile and CI read only its exit status. Check: `grep -rn 'SKIP [a-z/<-]*>*:' CLAUDE.md docs/build .agents/ssot` finds nothing.

---

## Potential Challenges

- **`set -u` and `mark`.** `mark` and `took` exist only in a check's shell; `report_*` is never called in the main shell, so `set -u` cannot trip on them. Do not call `take_time` from `print_results`.
- **A long `SKIP` line.** A line is one write only while it fits bash's output buffer of at least 4 KiB; the longest reasons, the cross-target ones, are a few hundred bytes. Do not print a failure's output through `$TMP/results`.
- **The trap's place.** `trap finish EXIT` must come after `finish` is defined and before the first `start_check`. Nothing between `TMP=$(mktemp -d)` and the trap can fail, as it only defines functions and variables.
- **`wait -n` and the sleep.** Keep `wait -n` in `start_check`: a sleep there would delay every start. The one-second sleep is only in the final loop.
- **The harness file.** `tests/run-sample.sh` sits in `tests/` so that its `cd "$(dirname "$0")/.."` reaches the worktree; delete it before committing. `git status --short tests/` shows only `tests/run.sh` modified.

---

## Critical Files

- [tests/run.sh](tests/run.sh) — the whole reporting part, lines 79-125 and 602-706.
- [src/project/test_runner.cpp:283](src/project/test_runner.cpp#L283) and [:497](src/project/test_runner.cpp#L497) — `cove test`'s result and totals lines, the precedent.
- [plans/implemented/parallel-make-test.md](plans/implemented/parallel-make-test.md) — the design this plan changes: decisions 3 and 6, and its footnotes on signals.
- [Makefile:124-129](Makefile#L124) — the `test` target and its comment.
- [.agents/ssot/tests.md](.agents/ssot/tests.md) — the decision this plan supersedes.
- `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md` — the guard that the full run goes through; it reads only the log's last three lines and the exit status.

---

## Non-Goals

- **Running a subset of checks.** No filter variable; the harness of `## Verification` is a throwaway copy.
- **Output that is the same for every `JOBS`.** The user chose the order results end in.
- **A line for a document without whole files.** `check_doc` reports one result per whole-file block or unlabelled fence, so a document without either prints no line, and counts nothing, as today.
- **A summary after `SIGKILL`.** Nothing can catch it; the guard's kill ends the run without a summary (a known gap in `tests.md`).
- **Colour, or a count of checks left.** Not asked for.

---

## Notes

[^prototype]: A prototype of this design in the scratchpad (2026-12-13) measured 498 code lines against today's 448, 85 code lines added and 35 removed. It produced the output of `## Expected Behaviour` with the harness of `## Verification`, `FAILURES=now`, `FAILURES=bad`, a Ctrl-C to the process group, two `SIGINT`s through `timeout`, a `SIGINT` to the script alone, and `| head -3`, with no process or temporary directory left after any of them.

[^one-write]: Bash's `echo` and `printf` builtins buffer their output and write it when the builtin ends, so a line of a few hundred bytes is one `write`. A file opened with `>>` has `O_APPEND`, so the kernel moves to the end and writes in one step, and two checks' lines never overwrite or split each other. `print_results` reads only whole lines, so a reader that catches a line half copied waits for the next call.

[^shared-file]: Two other designs were tried and rejected. A printer process fed through a pipe (a process substitution) prints with no delay, but needs its own signal handling, an end marker, and a way to wait for it from the EXIT trap: in the prototype, `wait` on a process substitution failed inside the trap after `SIGINT` ("not a child of this shell"), and a process holding the pipe open could stop it from ever ending. Per-check reports read line by line as they grow would need an offset per running check, and lines of two checks ending close together would print in the order the main shell visits the reports, not the order they ended. One shared file gives the exact order with one counter.

[^skip-time]: The user decided that each result line carries its time; a skip is a result, counted in the last line. Putting the time after the name for all three kinds keeps the lines aligned and matches `cove test`'s `FAIL <name> (<ms> ms): <reason>`. The cost is that documents quoting `SKIP simdutf:` and the like drop the colon (`## Documentation Impact`).

[^time-rule]: One rule for every check: no check needs a call at the start of each piece. The work before a check's first result counts toward it: for std's debug run, the copies of `tests/std` and, when the cross tools are present, the two empty-program probes, a few seconds of a run of minutes. A call before each piece was considered and rejected: it needs a line in each loop of `check_std`, `check_simdutf` and `check_doc`, and before each step of `check_profile`.

[^make-env]: GNU make puts a variable set on its command line into the environment of every recipe. Checked on 2026-12-13 with a one-rule Makefile whose recipe printed `$FAILURES`: `make -f mk t FAILURES=now` printed `now`. The guard runs `make test` with the environment it was given, so `FAILURES=now` set before the guard reaches the script too.

[^signals]: Measured in the prototype. Bash runs the EXIT trap after a `SIGINT`, a `SIGTERM` or a `SIGPIPE` that kills it. `timeout -s INT` sends `SIGINT` to the script and then to its whole group, so the script gets two. Without the `trap ""` in the `INT` trap, the second arrived as the EXIT trap started and ended the script before the summary and before `rm -rf "$TMP"`. The summary is printed in a subshell because after a `SIGPIPE` (`make test | head`) the trap's own printing gets `SIGPIPE` again: in the main shell that would end it before `rm -rf "$TMP"`; in a subshell it ends only the subshell.

[^poll]: `wait -n` has no timeout in bash 5.2, and the checks end every few seconds while many run, so in that phase a line waits at most until the next check ends. Once only std's check and a few long scripts run, a check may run for minutes; reading each second bounds the delay at a second. A shorter sleep costs more processes for no visible gain.

[^progress]: The progress line existed because the start-order output held results back, std's for the whole run. With every result printed as it ends, it would only repeat counts the reader can see, and clearing it before each printed line is code that the new output does not need.

---

## Implementation Notes

- **The clock is `/proc/uptime`, not `EPOCHREALTIME`.** The plan read times from `${EPOCHREALTIME/[.,]/}`, in microseconds. With the harness of `## Verification`, item 4, `pieces 1` came out as `0.8 s` and `0.9 s` in two of three runs, after a `sleep 2`. A probe comparing Python's `time.time()` with `time.monotonic()` showed this machine's wall clock stepping back about 1.2 s every half minute or so (WSL's time sync), and `EPOCHREALTIME` follows the wall clock, so a piece that spans a step is reported short, or negative. `tests/run.sh` now has `clock`, which prints `/proc/uptime`'s first field without its point: hundredths of a second since boot, a clock no change of the date moves, read by the `read` builtin and the same in every locale. `run_start`, `mark`, `take_time` and `print_summary` call it as `$(clock)`, and `format_time` takes hundredths (`tenths = ($1 + 5) / 10`, `seconds = ($1 + 50) / 100`). Six runs of item 4 with two clock steps during them then gave `2.0 s` for every piece. The cost is a `$(clock)` subshell per result and per start, and Linux's `/proc`, which `tests/run.sh` already reads for `/proc/cpuinfo`. The ssot's plan-choices paragraph records it.
- **Size.** `tests/run.sh` has 502 code lines (budget 503) and its diff adds 89 (budget 95).
- **The `started` comment** sits on the line above `started=0`, as the plan's text would pass the file's 120 columns beside it.
- **Verification on the final code.** After the clock change, items 2 to 4 of `## Verification` ran again: the default run gave the output of `## Expected Behaviour` (6.1 s in all, its times otherwise as listed) and status 1; `FAILURES=now`, `FAILURES=`, `FAILURES=bad` and `FAILURES=NOW` matched the table; the process-group `SIGINT`, `timeout -s INT` and `timeout --foreground -s INT` each printed the Ctrl-C row (status 130, no process left, the temporary directory removed); `| head -3` gave status 141 with nothing left.
