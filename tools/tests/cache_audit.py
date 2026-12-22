#!/usr/bin/env python3
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Lists the repository files each check of `make test` read outside the inputs its key names (tests/run.sh, start_check).
It reads an strace recording of a run on standard input, and from the file CACHE_AUDIT names, the paths the run stamp
holds, then the checks tests/run.sh started, one line each of its work directory, name and inputs:

    CACHE_AUDIT=$PWD/build/cache-audit.tsv strace -f -qq -y --seccomp-bpf -e trace=%file,%process,fchdir \\
        -o '|python3 tools/tests/cache_audit.py build/cache-audit.tsv' make test FRESH=1

A check's processes are found by the process tree: start_check's mkdir of the check's work directory is the last
process the main shell starts before the check's shell, so the next process that mkdir's parent starts is the check's
shell, and every process under it belongs to the check. A path a call names counts as read whether or not it exists.
Exits with status 1 when it printed a check.
"""

import codecs
import os
import re
import sys
from collections.abc import Iterable, Iterator
from dataclasses import dataclass, field
from pathlib import Path

ROOT: str = str(Path(__file__).resolve().parents[2])
# A finished call of `strace -f`: its pid, name, arguments and result, after any directories `-y` prints.
CALL: re.Pattern[str] = re.compile(r"(\d+) +(\w+)\((.*)\) += (-?\d+|\?)")
# The arguments' start: a directory descriptor as `-y` prints it, `AT_FDCWD</dir>` or `3</dir>`, and a quoted path.
ARGUMENT: re.Pattern[str] = re.compile(r'(?:(?:AT_FDCWD|\d+)<((?:[^>\\]|\\.)*)>(?:, |$))?(?:"((?:[^"\\]|\\.)*)")?')
RESUMED: re.Pattern[str] = re.compile(r"(\d+) +<\.\.\. \w+ resumed>(.*)")
UNFINISHED: str = " <unfinished ...>"
FORKS: set[str] = {"clone", "clone3", "fork", "vfork"}


@dataclass
class Process:
    """
    A traced process: its parent, working directory and check, None outside every check.
    """

    parent: int
    cwd: str
    check: str | None


@dataclass
class Audit:
    """
    The checks of the list, by work directory, the repository paths the run stamp holds, what each check's processes
    read, and the processes seen so far.
    """

    listing: str
    stamped: list[str] = field(default_factory=list)
    checks: dict[str, tuple[str, list[str]]] = field(default_factory=dict)
    reads: dict[str, set[str]] = field(default_factory=dict)
    processes: dict[int, Process] = field(default_factory=dict)
    waiting: dict[int, str] = field(default_factory=dict)  # a main shell's next child is the check of this work dir
    pending: dict[int, list[tuple]] = field(default_factory=dict)  # calls of a child before its parent's fork returned


def unquote(text: str) -> str:
    """
    Decode a string as strace prints it, with C's escapes.
    """
    return os.fsdecode(codecs.escape_decode(text.encode())[0])


def calls(lines: Iterable[str]) -> Iterator[tuple[int, str, str | None, str | None, str]]:
    """
    Yield each finished call of an `strace -f -y` recording as its pid, name, directory, path and result, joining a
    call cut by another process's into its `<unfinished ...>` and `resumed` lines.

    >>> list(calls(['7 openat(AT_FDCWD</r>, "a.cove", O_RDONLY) = 3</r/a.cove>']))
    [(7, 'openat', '/r', 'a.cove', '3')]
    >>> list(calls(['7 vfork( <unfinished ...>', '8 chdir("/r/t") = 0', '7 <... vfork resumed>) = 8']))
    [(8, 'chdir', None, '/r/t', '0'), (7, 'vfork', None, None, '8')]
    """
    unfinished: dict[str, str] = {}

    for line in lines:
        line = line.rstrip("\n")
        if line.endswith(UNFINISHED):
            unfinished[line.split(" ", 1)[0]] = line[:-len(UNFINISHED)]
            continue
        if resumed := RESUMED.match(line):
            line = unfinished.pop(resumed[1], "") + resumed[2]
        if call := CALL.match(line):
            directory, path = ARGUMENT.match(call[3]).groups()
            yield (int(call[1]), call[2], directory and unquote(directory), path and unquote(path), call[4])


def covered(path: str, inputs: list[str]) -> bool:
    """
    True when the repository path `path` is one of `inputs`, under one, or a directory above one, or names no file in
    the repository's root, whose names the run stamp holds.

    >>> covered("tests/run/a/main.cove", ["tests/run/a", "lib"])
    True
    >>> covered("tests/run/b/expected.txt", ["tests/run/a", "lib"])
    False
    >>> covered("tests", ["tests/run/a"])
    True
    >>> covered("build/release/cove", ["lib"])
    False
    >>> covered("-lc", [])
    True
    >>> covered("README.md", [])
    False
    """
    if "/" not in path and not os.path.lexists(os.path.join(ROOT, path)):
        return True
    return path == "" or any(path == known or path.startswith(known + "/") or known.startswith(path + "/")
                             for known in inputs)


def read_listing(audit: Audit) -> None:
    """
    Read the list tests/run.sh writes, which grows while the run goes on: the run stamp's paths, absolute, after two
    empty fields, then the checks it started.
    """
    for line in Path(audit.listing).read_text().splitlines():
        work, name, inputs = line.split("\t")
        if work:
            audit.checks[work] = (name, inputs.split())
        else:  # a path through a link counts as written and as its reads resolve it
            paths = [os.path.normpath(path) for path in inputs.split()]
            audit.stamped = [os.path.relpath(path, ROOT) for path in paths + [os.path.realpath(path) for path in paths]
                             if path.startswith(ROOT + "/")]


def follow(audit: Audit, pid: int, name: str, directory: str | None, path: str | None, result: str) -> None:
    """
    Follow one call: record a fork's child, a working directory, the start of a check, or a path a check read.
    """
    process = audit.processes.get(pid)
    if process is None:
        if audit.processes:  # a child whose parent's fork has not returned yet
            audit.pending.setdefault(pid, []).append((pid, name, directory, path, result))
            return
        process = audit.processes[pid] = Process(0, os.getcwd(), None)
    if name in FORKS and result.isdigit():
        child, work = int(result), audit.waiting.pop(pid, None)
        if work is not None:  # the check's shell: its check is seen, though it may read nothing of the repository
            audit.reads.setdefault(work, set())
        audit.processes[child] = Process(pid, process.cwd, work or process.check)
        for call in audit.pending.pop(child, []):
            follow(audit, *call)
        return
    if name in ("exit", "exit_group"):
        audit.processes.pop(pid, None)
        return
    target = os.path.join(directory or process.cwd, path or "")
    if name in ("chdir", "fchdir") and result == "0":
        process.cwd = target
    elif name in ("mkdir", "mkdirat") and re.fullmatch(r"check\d+", os.path.basename(target)):
        if target not in audit.checks:
            read_listing(audit)
        if target in audit.checks:
            audit.waiting[process.parent] = target
    if process.check is not None and path is not None:
        real = os.path.realpath(target)
        if real == ROOT or real.startswith(ROOT + "/"):
            relative = os.path.relpath(real, ROOT)
            audit.reads[process.check].add("" if relative == "." else relative)


def report(audit: Audit) -> int:
    """
    Print, in the list's order, each check that read a path outside its inputs or whose processes the trace does not
    show, then a summary line.

    Returns:
        1 when a check was printed, else 0.
    """
    read_listing(audit)
    outside = unseen = 0
    for work, (name, inputs) in audit.checks.items():
        if work not in audit.reads:
            print(f"{name}: cannot tell, the trace shows none of its processes")
            unseen += 1
            continue
        extra = sorted(path for path in audit.reads[work] if not covered(path, inputs + audit.stamped))
        for path in extra:
            print(f"{name}: read {path}, outside its inputs")
        outside += bool(extra)
    total = len(audit.checks)
    if outside + unseen == 0:
        print(f"cache_audit.py: each of the {total} checks read only its inputs")
        return 0
    print(f"cache_audit.py: {outside} of {total} checks read files outside their inputs"
          + (f", and the trace shows none of the processes of {unseen}" if unseen else ""))
    return 1


def main() -> None:
    """
    Audit the recording on standard input against the list of checks the first argument names.
    """
    audit = Audit(sys.argv[1])
    for call in calls(sys.stdin):
        follow(audit, *call)
    sys.exit(report(audit))


if __name__ == "__main__":
    main()
