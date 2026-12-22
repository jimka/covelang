# Test Result Cache — Implementation Plan

## Overview

After plan `test-tiers` (branch `feature/test-tiers`, tip d4c79b35, which this plan branches from), `make test` runs about 712 checks on `build/release/cove` in about 8 minutes, and every run starts each check again, even when nothing it reads has changed. This plan, the second of three, adds a **result cache** to [tests/run.sh](tests/run.sh): a check whose inputs are the same as when it last passed is not run, and its result lines are printed again, marked `(cached)`. It is the scheme Bazel uses for tests (report section 3.4).

- **Where.** The cache lives in `build/release/test-results/` of the checkout. Only `make test` uses it. `make test-checked`, the Docker image's test stage and any direct `tests/run.sh` call run every check and keep nothing, because the Makefile passes the cache's directory to `make test` alone.
- **The key.** Every check's key hashes the compiler binary, `tests/run.sh`, a stamp of the machine's tools and environment, the check's name and command, and the files of the check's inputs. Each `start_check` call names its check's inputs, a short list of paths, coarse by design: whole directories such as `lib`, never a list worked out per test.
- **What is kept.** Only a check whose every result line is `ok`. A `FAIL` or a `SKIP` always runs again.
- **What the run says.** Each result taken from the cache prints its own line with `(cached)` in place of its time. The last line adds how many passes came from earlier runs. `make test FRESH=1` runs every check and keeps the passes for the next run.
- **Checking the keys.** A new tool, `tools/tests/cache_audit.py`, reads an `strace` recording of a run and lists every repository file a check read outside its inputs.

The plan also moves each std run's test count onto its `ok` line, so that `std/counts` works with cached runs, and updates the documents that describe `make test`.

**Budget (hard):** `tests/run.sh` has 618 code lines today, counting non-blank lines that are not only a comment. It may grow to at most 718, and the diff may add at most 120 code lines. The Makefile may grow by at most 4 code lines. `tools/tests/cache_audit.py` may have at most 90 code lines, doctests excluded. With comments, `tests/run.sh` grows by about 170 lines. Documents are outside the budget.

---

## Architecture Decisions

### 1. The cache follows cove's own C header cache: a key of everything an answer depends on, the running binary included

The precedent is the cache of `import c` headers. [src/sema/c_headers.cpp:3038](src/sema/c_headers.cpp#L3038) keys it on the running cove's content ([c_headers.cpp:48](src/sema/c_headers.cpp#L48), `/proc/self/exe`), libclang's identity and the flags. It turns itself off when a part of the key cannot be read. The result cache does the same in `tests/run.sh`:

- Its key holds the **cove binary's own hash**, not a hash of `src/`. The release binary holds no path of its checkout, so a rebuild of the same sources keeps every key.[^binary-key]
- When a part of the key cannot be read, the run keeps no cache and says so in a line of its own (decision 3).

No shell code in the repository caches results today; the search for `cache` in `tests/` and the Makefile found only `cove run`'s cache under `XDG_CACHE_HOME`, which `tests/run.sh` empties each run. So this is a new pattern in the shell, modelled on the C++ one.

### 2. One directory per tier, under `build/`, passed by the Makefile

The Makefile gives `make test` the variable `TEST_CACHE`, the absolute path of `build/release/test-results`, and gives `make test-checked` an empty one. `tests/run.sh` uses a cache only when `TEST_CACHE` is set and not empty. So a release result never stands for a sanitized one, `make test-checked` always runs every check, and the Docker test stage, which calls `tests/run.sh` directly, is unchanged.[^per-checkout]

Inside `TEST_CACHE`, entries live in a subdirectory named after the **run stamp** (decision 3), one file per key: `build/release/test-results/<run stamp>/<key>`. The file holds the check's result lines as they are printed from the cache.

### 3. The run stamp: the compiler, the runner and the machine

The run stamp is one hash, computed once at the start, of:

- `sha256sum "$COVE" tests/run.sh`: the compiler and the runner, whose functions and `STRICT_C` decide every check;
- `uname -srm`, and the first `flags` or `Features` line of `/proc/cpuinfo`, which decide the std runs' instruction sets;
- every line of `/proc/sys/fs/binfmt_misc/`, which decides whether QEMU runs the cross targets' programs;
- `sha256sum /var/lib/dpkg/status`, which dpkg rewrites on every install, upgrade or removal, so it stands for clang, libclang, the C library and its headers, QEMU, the cross sysroots, Python, gdb and the rest of the system's packages;[^dpkg]
- the listing, with modes, sizes and times, of every directory of `PATH` and `PKG_CONFIG_PATH` (`ls -lLA --time-style=+%s`), and of every file under `/usr/local` (`find /usr/local -printf '%p %s %T@\n'`), which covers tools and packages installed outside dpkg, such as nvm's `node` and `make simdutf`'s build;
- with `MKDOCS` set, the names of its venv's packages (`ls <venv>/lib/python3*/site-packages`), whose `*.dist-info` names carry each version;
- the environment (`env`, sorted), without the variables of a fixed list, `VOLATILE`, that differ between runs and sessions and change no result.[^environment]

Where `/var/lib/dpkg/status` does not exist, the run cannot tell which system packages a pass was keyed on. It then uses no cache, keeps nothing, and prints:

```text
tests/run.sh: no result cache: its key stands for the system's packages by /var/lib/dpkg/status, which this machine lacks, so every check runs
```

### 4. Each check names its inputs at its `start_check` call; a check's key hashes them

`start_check` takes one more argument, the inputs, before the function: `start_check <class> <name> <inputs> <function> <args…>`. The inputs are paths relative to the repository root, separated by spaces, without a trailing `/`. The key of a check is the hash of these lines: the run stamp, the check's name, its function and arguments, and for each input its path and `hash_path`'s hash of it. `hash_path` hashes the mode, name and content of every file at or under the path, following links, without `__pycache__` directories.[^hash-path]

| Check | Inputs |
|---|---|
| a std run (`std debug`, `std-ubsan debug`, `std-aarch64-linux-gnu --release --cflag -UNDEBUG`, …), `fmt/std` | `tests/std/cove.project tests/std/source lib` |
| `simdutf` | `tests/simdutf/cove.project tests/simdutf/source lib` |
| `api-docs`, `api/posix-gnu`, `api/examples` | `lib tools/docs docs` |
| `run/<n>` | `tests/run/<n> lib` |
| `errors/<n>`, `diagnostics/<n>`, `format/<n>` | `tests/errors/<n> lib`, and the same for the others |
| `deps/<n>` | `tests/deps/<n>.expected tests/run/<n> lib` |
| `project/test_<n>` | `tests/project/test_<n>.sh tests/project/lib.sh tests/project/fixture tests/run tests/diagnostics lib tools editors src/lex/lexer.cpp LICENSE` |
| a document, such as `docs/tour.md` | `docs/tour.md lib` |
| `tools` | `tests/profile tests/docs tests/style tools lib` |
| `site` | `mkdocs.yml README.md docs tools/mkdocs` |

`lib` is whole in every check that runs cove on Cove code.[^coarse-lib] A project script's inputs hold its own script, not `tests/project/`, so a fix to one script reruns that script alone; they hold all of `tests/run` and `tests/diagnostics`, which several scripts copy from.[^project-inputs] The API checks hold all of `docs`, as `gen_api.py` looks up the guide pages there.

With the cache in use, an input path that does not exist is an error of `tests/run.sh`: it prints `tests/run.sh: the input <path> of <check> does not exist` and exits with status 2.

The key of each check is computed in the main shell, before it waits for a slot, and each input's hash is computed once per run (`input_hashes`, keyed by path).

### 5. Only passes are kept, and only at the end of the run

A check's shell copies the lines it prints, through `tee`, into `$work.lines`. When the function returns, and every line there starts with `ok   `, the shell writes them, each time replaced by `(cached)`, to `$TMP/passed/<key>`. A check with a `FAIL` or a `SKIP` line, or with any other line, such as an error of `cp`, writes nothing.[^no-failures]

The main shell moves the passes into the cache in `finish`, at every exit, through a new function `keep_passes`, before the summary is printed. It keeps them only when nothing they were keyed on changed while the run went on:

- the run stamp, computed again, is the same;
- no file or directory at or under an input path has a status change time after `$TMP/stamped`, a file touched before the first key was computed (`find -L … -cnewer`).

Otherwise it keeps nothing, and the last line says so.[^keep-at-end] `tests/run.sh` exports `PYTHONDONTWRITEBYTECODE=1`, so the Python tools that checks run write no `__pycache__` into the inputs.

When it keeps them, `keep_passes` removes every subdirectory of `TEST_CACHE` with another run stamp, since no key can match them again. A run that ended normally (`finished` is 1) without `ONLY` then **replaces** the current stamp's directory with this run's passes. A run with `ONLY`, or one ended early, **adds** its passes to it. A pass taken from the cache counts as one of this run's passes, so it is copied into `$TMP/passed` when it is used.[^replace]

### 6. Results from the cache print their lines, marked `(cached)`, and the last line counts them

A check found in the cache is still selected and counted (`started` grows), takes no slot and starts no shell. Its stored lines are appended to `$TMP/results`, where `print_results` prints them like any other:

```text
ok   run/auto_deref (cached)
ok   docs/tour.md:42 (cached)
ok   std debug (cached): ran 633 tests
```

`print_results` counts each `ok` line that contains ` (cached)` in `cached`. The last line then adds, after the counts and the time and before the `ONLY` part, `; <cached> passes taken from earlier runs (FRESH=1 runs every check)` when `cached` is above 0, and `; files it reads changed while it ran, so it kept no pass for later runs` when `keep_passes` kept nothing for that reason:

```text
712 passed, 0 failed, 0 skipped in 9.6 s; 708 passes taken from earlier runs (FRESH=1 runs every check)
```

A line per cached result keeps the rule that the run prints a line for every result, so a reader sees which results ran and which did not.[^cached-lines]

### 7. `FRESH=1` runs every check and still keeps the passes

`FRESH` takes `0` (the default) or `1`; any other value is an error with status 2, as `FAILURES` checks its values. With `FRESH=1`, `start_check` computes the key but never reads the cache, and `keep_passes` keeps the passes as usual. `make test FRESH=1` is the clean run of `make test`. `make test-checked` needs no flag, as it has no cache.

### 8. A std run's test count is part of its `ok` line

A passing std run reports `ok   <name> (<time>): ran <n> tests`, through an optional second argument of `report_pass`. `check_std_counts` reads the counts from these lines in `$TMP/results`, which the cached lines carry too, instead of from `$TMP/std-counts`, which goes. The rule of `std/counts` does not change.[^count-on-line]

### 9. `tools/tests/cache_audit.py` checks the keys against what checks read

The audit runs `make test FRESH=1` under `strace`, with `CACHE_AUDIT` naming a file in which `tests/run.sh` lists each check it starts: its work directory, name and inputs, one tab-separated line. `tests/run.sh` empties that file at the start. The tool reads the trace on standard input and prints, per check, every repository file the check's processes opened, probed or listed outside its inputs:

```sh
CACHE_AUDIT=$PWD/build/cache-audit.tsv strace -f -qq -y --seccomp-bpf -e trace=%file,%process,fchdir \
    -o '|python3 tools/tests/cache_audit.py build/cache-audit.tsv' make test FRESH=1
```

```text
project/test_example: read tests/errors/foo/main.cove, outside its inputs
cache_audit.py: 2 of 712 checks read files outside their inputs
```

or, when every key holds what its check read, `cache_audit.py: each of the 712 checks read only its inputs`. A check of the list whose processes the trace does not show is reported as `<name>: cannot tell, the trace shows none of its processes`. Its exit status is 1 when it printed any such line.

The tool finds a check's processes by the process tree: `start_check`'s external `mkdir "$work"` is the last process the main shell starts before the check's shell, so the next `clone` of that `mkdir`'s parent is the check's shell, and every process under it belongs to the check. A path counts as read when a syscall of `%file` names it, whether or not the file exists, since a missing file a check probes for is also an input. A path is covered when it is one of the check's inputs, lies under one, or is a directory above one; paths under `.git/` and the top `build/`, and `tests/run.sh`, are covered by the run stamp.[^audit]

The doctests of the tool run in the `tools` check as the result `cache-audit/doctest`, as `gen_api.py`'s run as `api/doctest`.

---

## Internal Structure

The settings, after the `FAILURES` check ([tests/run.sh:121-127](tests/run.sh#L121)):

```sh
FRESH=${FRESH:-0}
if [ "$FRESH" != 0 ] && [ "$FRESH" != 1 ]; then
    echo "tests/run.sh: FRESH must be 0 or 1, not '$FRESH'" >&2
    exit 2
fi
```

and, before `cd` ([tests/run.sh:75-76](tests/run.sh#L75)), `CACHE_AUDIT=${CACHE_AUDIT:+$(realpath -m "$CACHE_AUDIT")}`; after it, `[ -z "${CACHE_AUDIT:-}" ] || : >"$CACHE_AUDIT"` and `export PYTHONDONTWRITEBYTECODE=1`.

The run stamp and the cache's setup, after `TMP` and `XDG_CACHE_HOME` are set ([tests/run.sh:154-159](tests/run.sh#L154)):

```sh
VOLATILE='^(_|PWD|OLDPWD|SHLVL|MAKEFLAGS|MFLAGS|MAKELEVEL|MAKE_TERMOUT|MAKE_TERMERR|JOBS|ONLY|FAILURES|FRESH|TEST_CACHE|CACHE_AUDIT|XDG_CACHE_HOME|TERM|COLORTERM|LS_COLORS|DISPLAY|PULSE_SERVER|XDG_RUNTIME_DIR|WSL_INTEROP|AI_AGENT|DBUS_[A-Z_]*|SSH_[A-Z_]*|VSCODE_[A-Z_]*|CLAUDE[A-Z_]*)='

environment_stamp() {
    local dir dirs
    uname -srm
    grep -m 1 -E '^(flags|Features)[[:space:]]*:' /proc/cpuinfo
    grep -r . /proc/sys/fs/binfmt_misc 2>/dev/null
    sha256sum /var/lib/dpkg/status
    env | grep -vE "$VOLATILE" | LC_ALL=C sort
    IFS=: read -ra dirs <<<"$PATH:${PKG_CONFIG_PATH:-}"
    for dir in "${dirs[@]}"; do
        [ -d "$dir" ] && ls -lLA --time-style=+%s "$dir" 2>/dev/null
    done
    find /usr/local -printf '%p %s %T@\n' 2>/dev/null | LC_ALL=C sort
    [ -z "${MKDOCS:-}" ] || ls "$(dirname "$MKDOCS")"/../lib/python3*/site-packages
}

run_stamp() {
    local stamp
    stamp=$({ sha256sum "$COVE" tests/run.sh; environment_stamp; } | sha256sum)
    echo "${stamp%% *}"
}

cache_dir=""    # this run stamp's directory of TEST_CACHE, empty when the run uses no cache
cached=0        # results printed from the cache
cache_note=""   # why keep_passes kept nothing, for the last line
declare -A input_hashes    # hash_path's hash of each input path, computed once
if [ -n "${TEST_CACHE:-}" ] && [ ! -f /var/lib/dpkg/status ]; then
    echo "tests/run.sh: no result cache: …"    # decision 3's line
elif [ -n "${TEST_CACHE:-}" ]; then
    mkdir "$TMP/passed" && touch "$TMP/stamped"
    run_hash=$(run_stamp)
    cache_dir="$TEST_CACHE/$run_hash"
fi
```

The key, before `start_check`:

```sh
hash_path() {
    {
        find -L "$1" -name __pycache__ -prune -o -type f -printf '%m %p\n' | LC_ALL=C sort
        find -L "$1" -name __pycache__ -prune -o -type f -print0 | LC_ALL=C sort -z | xargs -0r sha256sum
    } | sha256sum
}

# Sets $key from the run stamp, $check, the command $@ and the files of $inputs.
cache_key() {
    local path parts="$run_hash"$'\n'"$check"$'\n'"$*"

    for path in $inputs; do
        if [ -z "${input_hashes[$path]:-}" ]; then
            [ -e "$path" ] || { echo "tests/run.sh: the input $path of $check does not exist" >&2; exit 2; }
            input_hashes[$path]=$(hash_path "$path")
        fi
        parts+=$'\n'"$path ${input_hashes[$path]}"
    done
    key=$(sha256sum <<<"$parts")
    key=${key%% *}
}
```

`start_check`, replacing [tests/run.sh:755-775](tests/run.sh#L755). The lines marked `# new` are the change; the admission loop is today's:

```sh
start_check() {
    local peak=${PEAK_MB[$1]} running inputs=$3 key=""    # new: inputs, key
    check=$2
    shift 3                                                 # new: 3
    considered=$((considered + 1))
    selected "$check" || return 0
    started=$((started + 1))                                # moved up: a cached check is selected too

    if [ -n "$cache_dir" ]; then                            # new block
        cache_key "$@"
        if ((!FRESH)) && [ -f "$cache_dir/$key" ]; then
            cp "$cache_dir/$key" "$TMP/passed/" && cat "$cache_dir/$key" >>"$TMP/results"
            return 0
        fi
    fi

    while …; do wait -n; print_results; done                # today's admission loop
    print_results
    work="$TMP/check$started"
    [ -z "${CACHE_AUDIT:-}" ] || printf '%s\t%s\t%s\n' "$work" "$check" "$inputs" >>"$CACHE_AUDIT"    # new
    mkdir "$work"
    echo "$check" >"$work.running"
    {
        trap - INT
        mark=$(clock)
        "$@" 2>&1 </dev/null | tee -a "$TMP/results" >"$work.lines"                                   # new: tee
        [ -n "$key" ] && [ -s "$work.lines" ] && ! grep -qv '^ok   ' "$work.lines" &&                 # new
            sed -E 's/^(ok   .*) \([^()]*\)/\1 (cached)/' "$work.lines" >"$TMP/passed/$key"
        rm "$work.running" "$work.lines"
        rm -rf "$work"
    } &
    peak_of[$!]=$peak
}
```

Nothing that starts a process may stand between `mkdir "$work"` and the `{ … } &`: the audit relies on it (decision 9). `echo` and `printf` are builtins.

`sed`'s rewrite, shown on the three kinds of `ok` line:

| Printed by the check | Stored |
|---|---|
| `ok   run/auto_deref (0.4 s)` | `ok   run/auto_deref (cached)` |
| `ok   std debug (2 min 5 s): ran 633 tests` | `ok   std debug (cached): ran 633 tests` |
| `ok   docs/tour.md:42 (1.1 s)` | `ok   docs/tour.md:42 (cached)` |

`keep_passes`, called in `finish` ([tests/run.sh:832-839](tests/run.sh#L832)) after the checks are ended and before `(print_results; print_summary)`:

```sh
keep_passes() {
    [ -n "$cache_dir" ] && [ -n "$(ls -A "$TMP/passed")" ] || return 0
    if [ "$(run_stamp)" != "$run_hash" ] || [ -n "$(find -L "${!input_hashes[@]}" -name __pycache__ -prune -o \
        -cnewer "$TMP/stamped" -print -quit)" ]; then
        cache_note="; files it reads changed while it ran, so it kept no pass for later runs"
        return 0
    fi
    find "$TEST_CACHE" -mindepth 1 -maxdepth 1 ! -name "$run_hash" -exec rm -rf {} + 2>/dev/null
    ((finished)) && [ -z "${ONLY:-}" ] && rm -rf "$cache_dir"
    mkdir -p "$cache_dir" && find "$TMP/passed" -type f -exec mv -t "$cache_dir" {} +
}
```

`check_std_counts`, replacing [tests/run.sh:335-355](tests/run.sh#L335): it starts with

```sh
sed -nE 's/^ok   (std[^ ]* .*) \([^()]*\): ran ([0-9]+) tests$/\1\t\2/p' "$TMP/results" >"$work/counts"
grep -qv $'^std debug\t' "$work/counts" || return 0    # no run but std debug passed: nothing to compare
```

and reads `$work/counts` where it read `$TMP/std-counts`. The block at [tests/run.sh:982-986](tests/run.sh#L982) loses its condition and always runs `check_std_counts` in its own directory, which then prints no line when nothing is compared, as today.

The Makefile, in the rule at [Makefile:145-151](Makefile#L145):

```make
test: TEST_CACHE := $(abspath $(ROOT_BUILDDIR)/release/test-results)
test-checked: TEST_CACHE :=
test test-checked:
	$(Q)$(MAKE) --no-print-directory PROFILE=$(TEST_PROFILE) $(ROOT_BUILDDIR)/$(TEST_PROFILE)/cove
	$(Q)TEST_CACHE=$(TEST_CACHE) MKDOCS=… PKG_CONFIG_PATH=… ./tests/run.sh $(ROOT_BUILDDIR)/$(TEST_PROFILE)/cove
```

`FRESH` and `CACHE_AUDIT` reach `tests/run.sh` as `JOBS` does, through make's environment.

The audit tool's core, `tools/tests/cache_audit.py` (Python standard library only, the license header, a module docstring with the usage of decision 9):

```python
ROOT = Path(__file__).resolve().parents[2]

def covered(path: str, inputs: list[str]) -> bool:
    """True when the repository path `path` is one of `inputs`, under one, a directory above one, or in the stamp.

    >>> covered("tests/run/a/main.cove", ["tests/run/a", "lib"])
    True
    >>> covered("tests/run/b/expected.txt", ["tests/run/a", "lib"])
    False
    >>> covered("tests", ["tests/run/a"])
    True
    >>> covered("build/release/cove", [])
    True
    """
```

The rest, in `main`, reads the trace line by line (`<pid> <syscall>(<args>) = <result>`):

- joins a line ending `<unfinished ...>` with the same pid's later `<... name resumed>` line;
- on `clone`, `clone3`, `fork` or `vfork` returning a pid: records the child's parent and gives it its parent's working directory; the child gets the check the parent is waiting to start, if any, else the parent's check;
- on `chdir` or `fchdir` returning 0: sets the pid's working directory;
- on `mkdir` or `mkdirat` of a path whose last part is `check<n>` and which is a work directory of the list (reading the list again when the path is new): marks the `mkdir` process's parent as waiting to start that check;
- for every other syscall of a pid that has a check, takes the first path argument. With a directory before it, `AT_FDCWD</dir>` or `3</dir>` as `strace -y` prints them, the path is joined to that directory, else to the pid's working directory. The joined path goes through `os.path.realpath`, which also resolves `build/lib/cove` to `lib`, and when it lies in `ROOT`, its path relative to `ROOT` is added to the check's reads.

At the end of input, it reads the list and prints decision 9's lines in the list's order.

---

## Ordered Implementation Steps

1. **Makefile.** Add the two target-specific `TEST_CACHE` lines and `TEST_CACHE=$(TEST_CACHE)` to the recipe, as `## Internal Structure` shows. Extend the rule's comment ([Makefile:139-144](Makefile#L139)): `make test` takes a check's pass from earlier runs while nothing it reads has changed, `make test FRESH=1` runs every check, and `make test-checked` keeps no cache. Check: `make -n test | grep -c 'TEST_CACHE=/.*/build/release/test-results'` prints 1, and `make -n test-checked | grep -c 'TEST_CACHE= '` prints 1.
2. **`tests/run.sh`: settings.** Add `FRESH`'s check, `CACHE_AUDIT`'s absolute path and emptying, and `export PYTHONDONTWRITEBYTECODE=1`, as `## Internal Structure` shows. Check: `FRESH=2 bash tests/run.sh build/release/cove` prints the `FRESH must be 0 or 1` line and exits with status 2 (it starts no check).
3. **`tests/run.sh`: the run stamp and the setup.** Add `VOLATILE`, `environment_stamp`, `run_stamp` and the setup block after [tests/run.sh:159](tests/run.sh#L159). Check: `bash -n tests/run.sh`; then in a shell at the repository root, `source <(sed -n '/^VOLATILE=/,/^}/p;/^run_stamp()/,/^}/p' tests/run.sh); COVE=build/release/cove; run_stamp; run_stamp` prints the same hash twice.
4. **`tests/run.sh`: `hash_path` and `cache_key`.** Add both before `start_check`. Check: `bash -n tests/run.sh`.
5. **`tests/run.sh`: `start_check`.** Rewrite it as `## Internal Structure` shows, and its comment: the new `inputs` argument, the cache lookup, the `tee` into `$work.lines`, the stored pass, and the rule that nothing starting a process stands between `mkdir "$work"` and the shell. Check: `grep -c 'start_check ' tests/run.sh` is unchanged from before the step.
6. **`tests/run.sh`: the inputs at each call.** Give every `start_check` call ([tests/run.sh:907-954](tests/run.sh#L907)) its inputs from decision 4's table. Define three variables beside the calls that share a list, with a comment on each: `STD_INPUTS` (std runs and `fmt/std`), `API_INPUTS` (the three API checks) and `PROJECT_INPUTS` (everything of a project script's list but the script). The loops pass `${dir%/}`, so no input ends in `/`. Check: `ONLY=nothing bash tests/run.sh build/release/cove` still exits with status 2, and `grep -n 'start_check [a-z]* [^ ]* check_' tests/run.sh` prints nothing (no call without inputs).
7. **`tests/run.sh`: the std counts.** Give `report_pass` ([tests/run.sh:195-198](tests/run.sh#L195)) an optional second argument, printed after `: `. In `check_std_run`, report `report_pass "$check" "ran $ran tests"` and delete the `printf` into `$TMP/std-counts` (line 327). Rewrite `check_std_counts` and the block at the end as `## Internal Structure` shows, and the comments that named `$TMP/std-counts` (lines 277-281, 333-334, 982-983). Check: `grep -n 'std-counts' tests/run.sh` prints only the `std-counts.d` directory.
8. **`tests/run.sh`: counting and keeping.** In `print_results`' `ok` case, count `cached`. In `print_summary`, print decision 6's two clauses, before the `ONLY` one. Add `keep_passes` and call it in `finish`. Check: `bash -n tests/run.sh`.
9. **`tools/tests/cache_audit.py`.** Write the tool as decision 9 and `## Internal Structure` describe, executable, with the license header and doctests of `covered` and of the function that parses a trace line (one `openat` line with `AT_FDCWD</dir>`, one `<unfinished ...>` and `resumed` pair). In `check_profile`, after `api/doctest` ([tests/run.sh:645-649](tests/run.sh#L645)), run `python3 -B -m doctest tools/tests/cache_audit.py` as `cache-audit/doctest`. Check: `python3 -B -m doctest tools/tests/cache_audit.py` prints nothing.
10. **`tests/run.sh`: the header comment.** In the paragraph at lines 50-60, add the cache: what `make test` keeps and where, the `(cached)` lines and the last line's count, `FRESH=1`, and that a run without `TEST_CACHE` keeps none. In the tests/std entry (lines 16-30), say that a passing run's line gives how many tests it ran, which `std/counts` compares. Add a line for `tools/tests/cache_audit.py`'s doctests to the tools entries (lines 38-46).
11. **Documents.** Make the edits of `## Documentation Impact`. Check: `grep -rn 'FRESH=1' CLAUDE.md tests/CLAUDE.md README.md .agents/ssot/tests.md` prints a line in each.
12. **Verify** as `## Verification` lists, and record the times, the audit's result and the cache's size in the plan's `## Implementation Notes`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `tests/run.sh` |
| Modify | `Makefile` |
| Create | `tools/tests/cache_audit.py` |
| Modify | `CLAUDE.md` |
| Modify | `tests/CLAUDE.md` |
| Modify | `README.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All rows are manual checks through `make test`, as the suite has no harness that runs `tests/run.sh` against itself. Times are estimates from the release run of `test-tiers` (8 min 17 s); step 12 measures them.

**What a second `make test` runs**, after a first one in which every check passed:

| Change since the first run | Runs again | Taken from the cache | About |
|---|---|---|---|
| none | nothing | every check | 10 s, the keys' hashing |
| `docs/tour.md` | `docs/tour.md`, `site`, `api-docs`, `api/posix-gnu`, `api/examples` | the rest | the site's build, under a minute |
| `tests/errors/foo/expect` | `errors/foo` | the rest | 15 s |
| `tests/project/test_query.sh` | `project/test_query` | the rest | that script's time |
| `tests/run/foo/main.cove` | `run/foo`, `deps/foo` if it exists, every `project/test_*` | the rest | `test_vscode.sh`'s 66 s, about 1.5 min |
| a file under `tests/std/source` | every std run, `fmt/std` | the rest | most of a full run: the five cross runs alone take 3 to 4 min |
| a file under `lib/` | every check but `site` | `site` | a full run |
| a file under `src/`, then the rebuild | every check | nothing | a full run |
| `apt upgrade`, or `nvm use` of another node | every check | nothing | a full run |
| nothing, `make test FRESH=1` | every check | nothing | a full run |
| nothing, `make test-checked` | every check | nothing | 33 min, as today |

**Lines of a run** (the first run passed everything, then `tests/errors/foo/expect` changed):

```text
ok   std debug (cached): ran 633 tests
ok   run/auto_deref (cached)
ok   errors/foo (0.1 s)
ok   std/counts (0.0 s)
712 passed, 0 failed, 0 skipped in 11.2 s; 711 passes taken from earlier runs (FRESH=1 runs every check)
```

The cached lines come first in the order the checks are listed, as they print without waiting for a slot; the lines of checks that run follow as they end.

**What is kept** (`build/release/test-results/<run stamp>/` after the run):

| Run | Kept afterwards |
|---|---|
| full run, all pass | one file per check, this run's 712 or so |
| full run, `errors/foo` fails | every check's file but `errors/foo`'s; the next run runs `errors/foo` again |
| `ONLY='run/*'` | the earlier files and `run/*`'s, together |
| a full run ended by Ctrl-C | the earlier files and the passes that ended before Ctrl-C, together |
| a file of `lib/` edited while the run went on | the earlier files only, and the last line's `files it reads changed while it ran` clause |
| `src/` changed and cove rebuilt | only the new run stamp's directory; the old one is removed |
| `std-ubsan debug` printed `SKIP` | no file for it; it runs again next time |
| `simdutf` printed `ok simdutf debug` and `SKIP simdutf …` | no file for it |
| `make test-checked`, any outcome | nothing; `build/release/test-results/` is untouched |

**The key** (unit-level, by step 3's sourcing trick): running `run_stamp` twice gives the same hash; after `touch` on any file of `/usr/local`, or with `PATH` extended by an existing directory, it differs; with `CLAUDE_CODE_SESSION_ID` or `MAKEFLAGS` changed, it does not.

**`FRESH`:** `FRESH=1` gives no `(cached)` line and no clause; `FRESH=yes` prints `tests/run.sh: FRESH must be 0 or 1, not 'yes'` and exits with status 2.

**The audit** (step 12): a run whose keys are complete prints `cache_audit.py: each of the <n> checks read only its inputs`. Removing `tests/run` from `PROJECT_INPUTS` makes it print, among others, `project/test_builtin_impls: read tests/run/builtin_impls/main.cove, outside its inputs`.

---

## Verification

Run every full run through the guard, one at a time, as the user's rules require.

1. `bash -n tests/run.sh`, the step checks, and `python3 -B -m doctest tools/tests/cache_audit.py`.
2. Code size: `grep -cvE '^\s*(#.*)?$' tests/run.sh` prints at most 718. `git diff feature/test-tiers -- tests/run.sh | grep '^+[^+]' | grep -vcE '^\+\s*(#.*)?$'` prints at most 120. `grep -cvE '^\s*(#.*)?$' tools/tests/cache_audit.py`, less its doctest lines, is at most 90.
3. Targeted, on release: `make test ONLY='run/auto_deref errors/alignof_expression'` passes; run it again and both lines say `(cached)`, the last line `2 passes taken from earlier runs`. Append a blank line to `tests/errors/alignof_expression/expect`, run again: only `run/auto_deref` is cached. Undo the edit.
4. `make test ONLY='run/auto_deref' FRESH=1` runs it; `make test-checked ONLY='run/auto_deref'` runs it and `ls build/debug_checked` shows no `test-results`.
5. A change during the run: start `make test ONLY='std?debug'`, and while it runs, `touch lib/std/io.cove`. The last line has the `files it reads changed` clause, and the next run runs `std debug` again.
6. Counts: `make test ONLY='std?debug std?--release'` twice; the second run prints both std lines `(cached)` with their counts and `ok std/counts`.
7. Full `make test` through the guard, twice. The second run takes the keys' time only, about 10 s, with every result `(cached)`; record both times. Then the docs-only case of `## Expected Behaviour`: change a sentence of `docs/tour.md`, run, and record the time; undo it.
8. Hits across sessions: run `make test` from two different agent sessions with no change between them, and check that the second takes every result from the cache. If it does not, compare `environment_stamp`'s output of the two (step 3's trick), add the variable that differs to `VOLATILE` if it changes no result, and record it.
9. The audit, through the guard, once over the whole suite with decision 9's command. Every line it prints is fixed in this change, by adding the path to that check's inputs or a shared list; run it again until it prints `each of the … checks read only its inputs`. Record the run's time under `strace` and the result.
10. `make docs` passes.

---

## Documentation Impact

- **`CLAUDE.md`, Building and testing** ([CLAUDE.md:17](CLAUDE.md#L17)): after the sentence on `ONLY`, add: `make test` takes a check's pass from its earlier runs while nothing the check reads has changed (the compiler binary, `tests/run.sh`, the machine's packages and tools, the check's own files and `lib/`), printing such a result `(cached)` and their count in the last line; `make test FRESH=1` runs every check; `make test-checked` keeps no cache. Keep the process sentence as it is.
- **`tests/CLAUDE.md`** ([tests/CLAUDE.md:7](tests/CLAUDE.md#L7)): after the `ONLY` sentence, the cache in two sentences: where it lives, what a key holds (decision 3's list in short, and that each check names its inputs at its `start_check`), that only checks whose every result passed are kept, at the run's end and only when nothing they read changed during it, the `(cached)` lines and the last line's clause, and `FRESH=1`. In the std part, say that a passing run's line gives the count of tests it ran, which `std/counts` compares. Add a sentence on the audit: decision 9's command, run after a change that makes a check read a path it did not, or adds a kind of check.
- **`README.md`** ([README.md:130](README.md#L130)): change the `make test` comment to `# runs tests/run.sh on build/release/cove, reusing passes whose inputs did not change`, and add after it `make test FRESH=1               # the same, running every check`.
- **`.agents/ssot/tests.md`**:
    - Add a decision paragraph after "Test tiers" (line 23): "Result cache (user decisions, 2026-12-21)": caches between runs where they make sense; `make test` is what workers run while iterating and `make test-checked` runs once on a stack's tip after a restack; a cache that skips a check must be sound for its inputs, and a run says how many results came from it.
    - Add a plan-choices paragraph after "From plan `test-tiers`" (line 41): "From plan `test-result-cache`": the key's parts (the binary's hash, the run stamp's parts with `VOLATILE`, inputs per check and their table's coarse choices, `lib` whole rather than by `cove deps`); `build/release/test-results/<run stamp>/<key>`, set only by `make test`; passes only, kept at the end when no input changed, replacing or adding by `ONLY` and `finished`; `(cached)` lines and the last line's clause; `FRESH`; the std count on the `ok` line; the audit tool and its process-tree rule; `PYTHONDONTWRITEBYTECODE`.
    - Add three known gaps after line 57: (1) a file a check's tools read outside the run stamp's parts, such as a Python package under `~/.local`, a header in a directory `CPATH` names, or a configuration file under `/etc`, is not in the key, and `make test FRESH=1` or `make test-checked` runs every check; (2) the inputs are checked against what checks read only when the audit runs; (3) a check that passes by chance once stays passed while its inputs stay the same, until `FRESH=1`, a change of an input or `make test-checked`.
    - Update the summary line (line 3): "`make test` reuses passes whose inputs did not change, `FRESH=1` runs every check".
- **`.agents/ssot/README.md`** ([.agents/ssot/README.md:81](.agents/ssot/README.md#L81)): in the Tests line, after "`ONLY` for targeted runs", add "passes reused while their inputs are unchanged (`(cached)`, `FRESH=1`)".

---

## Potential Challenges

- **A key misses an input.** A project script that reads a repository path outside `PROJECT_INPUTS` gives a stale pass. Verification step 9 runs the audit over the whole suite before the change is done, and `tests/CLAUDE.md` says when to run it again.
- **Hits never come across agent sessions.** An environment variable that differs per session and is not in `VOLATILE` changes every key. Verification step 8 finds it, and the fix is one name in `VOLATILE`.
- **The keys' hashing time.** `hash_path` started about 11.5 ms per input directory on this machine (105 directories of `tests/run` in 1.2 s), so about 7 s for a full run's 700 or so paths, before the first cached line. If step 7 measures much more, hash the inputs of the loops' directories in one `find` per loop instead, inside the 120-line budget.
- **`tee` and the results file.** Each result line is one `write` of under 4 KB, so `tee -a` writes whole lines, and lines of checks running at once still never mix.
- **The cross runs' wait.** With `JOBS=1`, a cached cross run starts no shell, so it does not wait for the running checks; only the cross runs that run wait their turn.
- **`strace` over the whole suite is slow.** A traced run may take two or three times as long. The audit reads the trace through a pipe, so no trace file grows on disk; if the run is too slow, audit by kinds with `ONLY`, one kind per run, and record which.

---

## Critical Files

- [tests/run.sh](tests/run.sh): `report_pass` (195–198), `check_std_run` (282–331), `check_std_counts` (335–355), `check_profile`'s `api/doctest` (645–649), `start_check` (755–775), `print_results` (781–808), `print_summary` (812–827), `finish` (832–839), the start list (846–957) and the end (982–990).
- [Makefile](Makefile): the `test` rule (139–151).
- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `cache_key` (3038) and `SELF_EXE` (48), the precedent of decision 1.
- [plans/implemented/test-tiers.md](plans/implemented/test-tiers.md): the plan this one builds on, with its `## Implementation Notes`.
- [.agents/ssot/tests.md](.agents/ssot/tests.md): the decisions and gaps this plan extends.
- [tests/CLAUDE.md](tests/CLAUDE.md): what every check requires.
- [tests/project/test_c_header_cache.sh](tests/project/test_c_header_cache.sh), [tests/project/test_vscode.sh](tests/project/test_vscode.sh), [tests/project/test_query.sh](tests/project/test_query.sh) and [tests/project/test_api_docs.sh](tests/project/test_api_docs.sh): the project scripts that read repository paths outside the fixture, which `PROJECT_INPUTS` covers.

---

## Non-Goals

- **Seeding the C header cache once per run, and keeping std copies' build directories between runs** (plan 3). This plan's run stamp and `TEST_CACHE` are where those caches can be keyed and kept.
- **Selecting checks by which parts of `src/` they cover.** Rejected in the report (section 3.6); a change of the binary reruns every check.
- **Narrowing a program's `lib` input to the modules `cove deps` lists.**[^coarse-lib]
- **A cache for `make test-checked`.** The user's rule runs it once, on a stack's tip, as the run without the cache that bounds what a missed input can hide.
- **Sharing the cache between worktrees.** Each checkout keeps its own under its `build/`.[^per-checkout]
- **Running the audit in every `make test` or in CI.** It needs `strace` and makes a run several times slower. Whether it should run on a schedule, such as once per stack, is an open question for the user.
- **Fixing `check_project`'s `cp -r` of the whole fixture.** It copies whatever lies in `tests/project/fixture`, an ignored `build/` included; the fixture has none, and its whole directory is an input, so the key covers what is copied.

---

## Notes

[^binary-key]: On 2026-12-22, `strings build/release/cove | grep -c /home/jika` printed 0 in the main tree: the release build, at `-O2` without `-g`, holds no path of its checkout. The report's remark that the binary embeds worktree paths holds for debug_checked, built with `-g`, which never uses the cache. Hashing the 3.8 MB binary takes a few milliseconds. A key on `src/` and the Makefile, with `git rev-parse HEAD:src` and the uncommitted diff, was considered and rejected: it is a second copy of what the build decides, it misses a change of the compiler's flags or of clang that the Makefile picks up, and it can disagree with the binary that actually runs, for example when the build failed. The binary is the thing that runs.

[^per-checkout]: The brief puts the cache under `build/`, per tier. Each worktree has its own `build/`, so workers never share or race on one cache, and `make clean` empties it. Two runs in one checkout at the same time are not guarded; the worst outcome is that one run's `keep_passes` removes or replaces the other's files, which costs hits, never a wrong pass, since every file is a pass for its own key and arrives by `mv`.

[^dpkg]: `/var/lib/dpkg/status` was 1.8 MB on 2026-12-22, and its hash takes milliseconds. The development machine and the Docker image are Ubuntu; apt.llvm.org's clang 20 and libclang, which `ldd build/release/cove` shows under `/usr/lib/llvm-20/lib`, are packages too. Listing the versions of a fixed set of tools (`clang --version`, `python3 --version`, …) was rejected: the list would need updating whenever a script starts another tool, and it would miss a header or a library that changes without the tool's version.

[^environment]: An allow-list of variables that matter was rejected, as it would be unsound wherever it is incomplete: clang alone reads `CPATH`, `C_INCLUDE_PATH`, `LIBRARY_PATH`, `CCC_OVERRIDE_OPTIONS` and others. A variable the deny-list misses only costs hits. The list holds make's own (`MAKEFLAGS` carries the jobserver's descriptors), the run's options (`JOBS`, `ONLY`, `FAILURES`, `FRESH`, `TEST_CACHE`, `CACHE_AUDIT`), `XDG_CACHE_HOME`, which `tests/run.sh` sets to a new directory each run, the shell's (`_`, `PWD`, `OLDPWD`, `SHLVL`), the terminal's and the desktop's, and the agents' session variables seen in a worker's shell on 2026-12-22 (`CLAUDE_CODE_SESSION_ID`, `CLAUDE_PID`, `CLAUDE_CODE_MESSAGING_TOKEN`, …, all `CLAUDE*`, and `AI_AGENT`). Checks redirect their output, so `TERM` and `LS_COLORS` change no result.

[^hash-path]: Modes are hashed because a fixture file's executable bit can matter; names, because a new or removed file changes what cove's module search or a `for` loop sees. `find -L` follows links, so a link's target is hashed (the inputs held no links on 2026-12-22). `__pycache__` is left out because Python writes it again from the sources, which are hashed; with `PYTHONDONTWRITEBYTECODE=1` the checks no longer write it at all. Hashing reads the working tree, not git, so uncommitted and untracked files count, and the key does not need git.

[^coarse-lib]: The report proposed narrowing a program's `lib` input to the modules `cove deps` lists. Rejected for two reasons. It trusts the compiler under test to name its own inputs, and `cove deps` is itself one of the checked features (`tests/deps`), so a bug there would hide a stale pass. And it saves little wall time: after a change to `lib/`, std's runs rerun anyway, and the five cross runs alone at the end take 3 to 4 minutes, so the run's length barely changes. Only the light checks' CPU time would be saved.

[^project-inputs]: `test_builtin_impls.sh`, `test_c_header_cache.sh`, `test_const_methods.sh`, `test_generic_*.sh`, `test_inlining.sh`, `test_matrix_types.sh`, `test_named_varargs.sh`, `test_typedef_statics.sh` and `test_vector_types.sh` copy directories of `tests/run` or `tests/diagnostics`; `test_api_docs.sh` runs `tools/docs/gen_api.py`; `test_query.sh` runs `tools/cove_mcp.py`; `test_vscode.sh` reads `editors/vscode`, `src/lex/lexer.cpp`, `LICENSE` and `tools/` (from `grep` of the scripts on 2026-12-22; the audit confirms it). One shared list keeps the rule simple at the cost of rerunning every script when a file of `tests/run` changes, about 1.5 minutes on release, bounded by `test_vscode.sh`'s 66 s. A list per script was rejected as the kind of precise key a missed copy would make unsound.

[^no-failures]: A `FAIL` must show on every run until it is fixed, so it is never kept. A `SKIP` depends on the machine's state, a missing instruction set, cross tool or simdutf, and costs little to run again, so it is not kept either; a check with a pass and a skip, such as `simdutf`'s, is kept only as a whole, which it then is not.

[^keep-at-end]: A key is computed when its check starts, from the files as they are then. If a file changes before the check reads it, the check tested other content than its key names. The checks' own shells cannot tell this cheaply, so the main shell keeps the passes once, at the end, after one `find -cnewer` over every input, about 0.1 s. A change that lands between the stamp file and a key's hashing makes the run keep nothing although its keys were right; this only costs hits. The status change time is used rather than the modification time because no tool can set it back.

[^replace]: Replacing the directory after a full run keeps the cache at one file per check, about 712 files of under 100 bytes each, instead of a file per edit of every input. A run with `ONLY`, or one ended early, saw only some checks, so replacing would drop the others' passes.

[^cached-lines]: `tests/CLAUDE.md` promises a line for each result. A count alone would leave the reader to work out which results ran from which lines are missing. The time is replaced, not kept, since it was another run's.

[^count-on-line]: Today a passing std run appends its count to `$TMP/std-counts`, which a run taken from the cache would not do, so `std/counts` would compare too few runs. Storing the count in the cache file beside the lines was considered; putting it on the `ok` line instead gives one place for it, needs no second file per entry, and shows the count in every log.

[^audit]: The report proposed recording each check's reads once under `strace -f -e trace=openat`. The tool generalizes it to every syscall of `strace`'s `%file` class, so that `stat` and `access` probes of missing files count, and makes it repeatable. A check's processes are found by the process tree rather than by time, so the audit works with checks running at once. The directory decoding of `strace -y` (`AT_FDCWD</dir>`) was checked with strace 6.8 on 2026-12-22. `--seccomp-bpf` makes strace stop only on traced syscalls. Paths under `build/` are left out because they are the compiler binary, its link to `lib/`, which `realpath` resolves to `lib`, `make simdutf`'s build and the docs venv, all in the run stamp. A directory above an input counts as covered, as cove and bash `stat` the directories on the way to a file. A sandbox that hides every path but a check's inputs would enforce the keys on every run; it was rejected as it needs mount namespaces, which the Docker test stage and WSL do not give a user by default.

---

## Implementation Notes

- **Tests of a shell script.** As for plan `test-tiers`, the suite has no harness that runs `tests/run.sh` against itself, so the step checks and the tables of `## Expected Behaviour` served as the tests, run by hand as `## Verification` lists; the results are below.
- **binfmt_misc in no fixed order.** `run_stamp` printed two hashes in a row at first: `grep -r . /proc/sys/fs/binfmt_misc` lists the entries in a different order from one call to the next. Its output is sorted (`LC_ALL=C sort`), after which the stamp is stable.
- **The repository root's names in the run stamp.** The plan's key left out what the checks' tools find when they probe their working directory, which is the repository root: the audit showed the C compiler and linker probing `-lc`, `-lgcc`, `-lgcc_s`, `-lm`, `cove-target.c` and `libgcc_s.so.1` there, and Python's doctest `.pdbrc`, none of which exist. They cannot be inputs, since an input must exist. `run_stamp` now hashes `ls -A` of the root as well, and the audit counts a missing name in the root as covered by it (one line in each, with a doctest). Pending user review: a missing file the checks probe for in the repository root was in no key — chose to add the root's names to the run stamp, because that is where the information lives and it covers every such probe at once; the cost is that adding or removing a file in the root reruns every check.
- **`ASAN_OPTIONS` in `VOLATILE`.** The memory guard that runs full runs sets `ASAN_OPTIONS=hard_rss_limit_mb=3000`, and a targeted run without the guard does not, so the two had different run stamps, and each `keep_passes` removed the other's directory. Only a sanitized cove reads it (the generated programs are not built with ASan), and `make test` runs the release cove, so it changes no result; it joined `VOLATILE` (verification step 8's rule). Checked: `ASAN_OPTIONS=hard_rss_limit_mb=3000 make test ONLY='run/auto_deref'`, then `make test ONLY='run/auto_deref'` printed `ok   run/auto_deref (cached)`.
- **Hits across Claude Code sessions (verification step 8).** Not measured from a second session; this worker has one. The environment shows why they will not come: each top-level session puts a directory of its own, `~/.claude/rm-guard/<id>`, first on `PATH`, holding an `rm` wrapper, and its sub-agents share it. `PATH` and that directory's listing are in the stamp, and must be, as the directory changes which `rm` the checks run. So two top-level sessions in one checkout do not share passes, and the second session's `keep_passes` removes the first's directory; sub-agents of one session, and the user's own terminal from run to run, do share. Each worktree has its own cache, so workers in their own worktrees are not affected. Pending user review: hits do not come across top-level Claude Code sessions in one checkout — chose to leave the stamp as it is, as dropping a `PATH` entry by name would be a special case that hides a real difference in the tools a check runs.
- **Hits across Claude Code sessions, after the user's answer (2026-12-22).** `PATH` joined `VOLATILE`: its directories' listings, in its order, stay in the stamp and decide which `rm` and other tools a check finds, while its text, which names each session's own wrapper directory, no longer counts. Checked: a copy of the wrapper directory at another path gives the same environment stamp, where the earlier stamp differed; not yet measured from a second top-level session.
- **A pass is written whole before it is named.** The check's shell writes the `(cached)` lines to `$work.pass` and then moves it to `$TMP/passed/<key>`, so a check ended by Ctrl-C while writing leaves no partial pass, which would print fewer results than the check has.
- **Inputs the audit added** to decision 4's table: `docs` and `README.md` to `tools` (`gen_api.py`'s doctests look up guide pages in `docs/`, and `prose_check.py`'s default documents are `README.md` and `docs/`), and `docs/spec` to `PROJECT_INPUTS` (`test_vscode.sh` reads the spec pages that hover texts link). `PROJECT_INPUTS` is built on two lines with `+=`, as a newline inside it would break the audit's tab-separated list.
- **Size.** `tests/run.sh` has 727 code lines (budget 718) and the diff adds 137 (budget 120); the Makefile grows by 2 net, 3 added (budget 4). Before audit round 1 it was 709 and 119: audit round 1's fixes added 14 (`stamped_trees` and its use, the `.returned` marker, the narrowed removal and the audit list's head) and round 2's 4 (each `.pc` file's directories). To fit at first, `run_stamp` is short, `print_results`' `ok` case and `print_summary`'s clause are one line each, and the check's shell removes its files in one `rm`. `tools/tests/cache_audit.py` has 112 code lines without its docstrings and doctests (173 by verification step 2's count, which also counts the docstrings that the conventions require on every function), against a budget of 90. Pending user review: `tests/run.sh` is 9 code lines over its size and 17 over its diff budget, and the audit tool 22 over — chose to keep audit round 1's fixes whole, as each closes a false pass or a false claim, and in the tool the replay of calls a child makes before its parent's `fork` returns (`pending`, which `strace` shows in that order for every `vfork` and often for `clone`) and the forgetting of exited processes, without which a check's first calls, or a reused process id, would be counted against the wrong check or none.
- **Audit round 1 fixes.**
    - *A check whose function did not return* (BLOCKING 1). The plan's `tee` put the check function in a pipeline's subshell, so its `{ }` shell went on after the function's shell ended early (an unbound variable under `set -u`, or a kill) and removed `$work.running`, so the run printed no failure and could store the `ok` lines printed so far as the whole pass. Invariant: `$work.running` goes, and a pass is stored, only when the function returned, which `{ "$@"; : >"$work.returned"; }` records; read by the end-of-run loop that turns a remaining `.running` into `FAIL <name>: its shell ended before its result`, and by nothing else. Checked by hand: with `: "$undefined_variable"` and then `kill -9 $BASHPID` added after `check_run`'s `report_pass`, `make test FRESH=1 ONLY='run/auto_deref'` printed `FAIL run/auto_deref: its shell ended before its result` and the next run printed no `(cached)` line.
    - *Removing the cache's other directories* (BLOCKING 2). `keep_passes` removed every entry of `TEST_CACHE` but the current stamp's, and `make test TEST_CACHE=build` overrode the Makefile's value. Invariant: only names of 64 hexadecimal digits, run stamps, are removed, and the Makefile sets `TEST_CACHE` with `override`, so the command line cannot point `make test` at another directory or give `make test-checked` a cache. Checked: a file `keepme` and a directory of 64 zeros in `build/release/test-results`, then a run: the zeros went and `keepme` stayed; `make -n test TEST_CACHE=build` shows the Makefile's path.
    - *What the audit counts as stamped* (BLOCKING 3). The audit counted every path under `.git/` and `build/` as covered by the run stamp, which held neither beyond the cove binary, a listing of simdutf's `pkgconfig` directory and the venv's package names. Invariant: the run stamp lists every file of each tree `stamped_trees` names, `/usr/local`, the docs venv and (after round 2) the `includedir` and `libdir` of each `.pc` file in a `PKG_CONFIG_PATH` directory, with its size and time, and the `PKG_CONFIG_PATH` directories themselves as `PATH`'s are, plus the listing of cove's own `../lib` (its link to `lib/`); `tests/run.sh` writes the cove binary, itself, that `lib` directory and those trees at the head of the audit's list, and the audit counts exactly those as covered, so the stamp and the audit read one list. A sample of ten checks without the old exemptions showed reads of `build/release/cove`, `build/release`, `build/lib` and `build`, and none of `.git`; with the fix, `run/auto_deref`, `errors/alignof_expression`, `simdutf`, `site`, `tools` and `project/test_c_header_cache` printed `each of the 6 checks read only its inputs`.
- **The audit (verification step 9).** The whole suite under `strace`, through a copy of the guard running decision 9's command: 29 min 45 s against about 8 min, `strace` itself at 100% of one CPU; lowest MemAvailable 6489 MB. The first audit, of six checks, found the root's probes and `tools`' reads of `docs`; the whole-suite audit, after those fixes, printed `project/test_vscode`'s 19 pages of `docs/spec` and `tools`' `README.md` (`2 of 738 checks read files outside their inputs`). After adding them, `make test FRESH=1 ONLY='project/test_vscode tools'` under the audit printed `cache_audit.py: each of the 2 checks read only its inputs`. `test_vscode.sh` fails under `strace` at its gdb step (line 3415), as gdb cannot trace a process `strace` already traces; its 36 lines after that run only gdb and lldb on `editors/vscode/debugger/`, which `PROJECT_INPUTS` holds. With `tests/run` removed from `PROJECT_INPUTS`, the audit of `project/test_builtin_impls` printed its three files of `tests/run/builtin_impls`, as `## Expected Behaviour` says.
- **Measured runs** (guard on the 24-thread, 16 GB machine, release cove, simdutf linked):
    - Step 3: `ONLY='run/auto_deref errors/alignof_expression'` passed in 2.2 s, then both `(cached)` in 1.1 s with `2 passes taken from earlier runs`; with a blank line appended to the `expect` file, only `run/auto_deref` was cached.
    - Step 4: `FRESH=1` ran the check, `FRESH=yes` printed the `must be 0 or 1` line and exited 2, and `tests/run.sh` without `TEST_CACHE` ran it and kept nothing. `make test-checked` was not run, as this run's rules leave it to the chain's tip; `make -n test-checked` shows `TEST_CACHE=` empty (step 1).
    - Step 5: `touch lib/std/io.cove` during `ONLY='std?debug'` gave `files it reads changed while it ran, so it kept no pass for later runs`.
    - Step 6: `ONLY='std?debug std?--release'` twice: the second printed both runs `(cached): ran 633 tests` and `ok   std/counts`, in 1.1 s.
    - Step 7: full `make test`, 713 passed, 0 failed, 0 skipped in 7 min 48 s, lowest MemAvailable 6799 MB, 664 files kept; the second, nothing changed: 713 passed in 9.1 s, `712 passes taken from earlier runs` (`std/counts` always runs). A sentence of `docs/tour.md` changed: 51.9 s, `681 passes taken from earlier runs`; the tour's blocks, `site`, `tools` and the three API checks ran, `api/examples` the longest at 51 s.
    - Step 10: `site`, the strict MkDocs build, passed in each full run.
- **Audit round 2 fixes.**
    - *The pkg-config trees* (round 2 BLOCKING A). Round 1's `stamped_trees` took each `PKG_CONFIG_PATH` directory's prefix as `<dir>/../..`, which holds for `make simdutf`'s `lib/pkgconfig` only: a multiarch or `share/pkgconfig` directory named the wrong tree, and `~/.local/lib/pkgconfig` named `~/.local`, which other programs write during a run. Invariant: the trees are the `includedir` and `libdir` each `.pc` file names, asked of `pkg-config`, deduplicated before they are listed, and the `PKG_CONFIG_PATH` directories are listed as `PATH`'s are; the run stamp and the audit's list read `stamped_trees`, so both follow. Checked: with simdutf's directory and `/usr/share/pkgconfig`, `stamped_trees` named `build/simdutf/include`, `build/simdutf/lib`, `/usr/include` and `/usr/lib`; an audit of `run/auto_deref`, `simdutf` and `tools` printed `each of the 3 checks read only its inputs`, and a second run took all 18 results from the cache in 1.4 s. A developer's system directory in `PKG_CONFIG_PATH` makes the stamp list `/usr/include` or `/usr/lib`, about a second each.
    - *A direct call with `TEST_CACHE` set* (round 2, the rest of round 1's BLOCKING 2). `tests/CLAUDE.md` and the ssot said a direct `tests/run.sh` call keeps no cache, which holds only without `TEST_CACHE` in its environment; both now say so.
- **After the audit** (three rounds; the third found no BLOCKING item), on the final tree, which is also the rebase-clean checkpoint's run, as the branch starts at `feature/test-tiers` d4c79b35: full `make test` through the guard, 713 passed, 0 failed, 0 skipped in 8 min 30 s, lowest MemAvailable 6678 MB; the second, nothing changed, 713 passed in 9.6 s with `712 passes taken from earlier runs`.
- **The user's answers (2026-12-22).** The size overrun of `tests/run.sh` and of the audit tool is accepted. The repository root's names stay in the run stamp. `PATH`'s text leaves the stamp, as the note above records, so that sessions share the cache.
