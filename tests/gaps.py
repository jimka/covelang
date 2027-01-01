# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Checks that the known gaps of .agents/ssot/ still behave as their entries say.

    python3 tests/gaps.py COVE tests/gaps/<area>.txt [--write]
    python3 tests/gaps.py --names

A file of cases, tests/gaps/<area>.txt, shows the gaps of .agents/ssot/<area>.md, whose entries name the cases, each as
`gap:<case>` in backticks. The text before the first case is a comment. A case is:

    == <case>
    -- <file>
    <the file's lines, up to the next line that starts with `-- `, `$ ` or `== `>
    $ <command>
    <the lines it prints>
    [<its exit status, when it is not 0>]

Each command runs in bash in the case's directory, which holds its files, with `cove` the compiler under test and $ROOT
the repository. What it prints on stdout and stderr is compared whole, without what `shown` leaves out; `...` in an
expected line stands for any text, and a line `...` for any lines. With --write, a command that prints something else
gets that as its expected text, with what `stable` finds unstable in it as `...`.
With --names, the names that the entries and the files of cases give are compared instead, in both directions."""

import difflib
import os
import pathlib
import re
import shlex
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
CASES = ROOT / "tests" / "gaps"
ENTRIES = ROOT / ".agents" / "ssot"
# The most seconds a command may take: far above any case's, so only a hang reaches it.
TIMEOUT = "120"
# Clang's count of its warnings and cove's line about a failed C compiler, which tells no more than the exit status, and
# the source lines under a diagnostic.
LEFT_OUT = re.compile(r"\d+ (warnings?|errors?)( and \d+ errors?)? generated\.$|cove: error: C compiler '")
EXCERPT = re.compile(r" *\d* \| ")
# What --write replaces by `...`: directories outside the case with the line numbers of their files, which other
# changes and machines move, a test's time, and in a command that runs the C compiler a diagnostic's column.
UNSTABLE = re.compile(r"(?<![\w.])/(?:[\w.+-]+/){2,}(?=[\w.+-]*)|(?<=\()\d+ ms(?=\))")
OUTSIDE_LINE = re.compile(r"(\.\.\.[\w.+-]+):\d+(:\d+)?")
BUILDS = re.compile(r"\bcove (build|run|test)\b")
C_COLUMN = re.compile(r"^(\S+:\d+:)\d+(?=: (?:error|warning|note): )", re.M)


def read_cases(text):
    """The text before the first case and the cases of a file, each {name, files: {path: text}, steps: [[command, output]]}."""
    head, cases, target = [], [], None

    for line in text.splitlines(keepends=True):
        if line.startswith("== "):
            cases.append({"name": line[3:].strip(), "files": {}, "steps": []})
            target = None
        elif not cases:
            head.append(line)
        elif line.startswith("-- "):
            target = cases[-1]["files"].setdefault(line[3:].strip(), [])
        elif line.startswith("$ "):
            target = []
            cases[-1]["steps"].append([line[2:].rstrip("\n"), target])
        elif target is not None:
            target.append(line)
        elif line.strip():
            sys.exit(f"gaps.py: {cases[-1]['name']}: a line before the first file or command: {line.strip()}")

    for case in cases:
        case["files"] = {path: "".join(lines).rstrip("\n") + "\n" for path, lines in case["files"].items()}
        case["steps"] = [[command, "".join(lines).strip("\n")] for command, lines in case["steps"]]
    return "".join(head), cases


def write_cases(head, cases):
    """The text of a file that read_cases reads as `head` and `cases`."""
    parts = [head]

    for case in cases:
        parts.append(f"== {case['name']}\n")
        parts += [f"-- {path}\n{text}" for path, text in case["files"].items()]
        parts += [f"$ {command}\n{output}\n" if output else f"$ {command}\n" for command, output in case["steps"]]
        parts.append("\n")
    return "".join(parts).rstrip("\n") + "\n"


def shown(output, status):
    """What a case compares of a command: its output without empty and LEFT_OUT's lines and the source lines under a
    diagnostic, and its status when it is not 0."""
    lines, under_diagnostic = [], False

    for line in output.splitlines():
        excerpt = EXCERPT.match(line) is not None
        if line.strip() and not LEFT_OUT.match(line) and not (excerpt and under_diagnostic):
            lines.append(line.rstrip())
        if not excerpt:
            under_diagnostic = re.search(r": (error|warning|note): ", line) is not None
    return "\n".join(lines + [f"[{status}]"] * (status != 0))


def stable(command, printed):
    """What --write expects of a command that printed `printed`."""
    text = OUTSIDE_LINE.sub(r"\1:...", UNSTABLE.sub("...", printed))
    return C_COLUMN.sub(r"\1...", text) if BUILDS.search(command) else text


def matches(expected, actual):
    """Whether `actual` is the expected text, in which `...` stands for any text and a line `...` for any lines."""
    pattern = "".join(
        r"(?:.*\n)*" if line == "..." else r".*".join(map(re.escape, line.split("..."))) + "\n"
        for line in expected.splitlines()
    )
    return re.fullmatch(pattern, actual + "\n" if actual else "") is not None


def run_case(case, env):
    """Runs a case's commands in a new directory and returns what each printed, as `shown` gives it."""
    with tempfile.TemporaryDirectory() as directory:
        for path, text in case["files"].items():
            file = pathlib.Path(directory, path)
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_text(text)

        printed = []
        for command, _ in case["steps"]:
            done = subprocess.run(["timeout", TIMEOUT, "bash", "-c", command], cwd=directory, env=env,
                                  stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            printed.append(shown(done.stdout.decode(errors="replace"), done.returncode))
    return printed


def entry_of(area, name):
    """The line of the area's file that names the case, shortened to its words around the name."""
    path = ENTRIES / f"{area}.md"
    for number, line in enumerate(path.read_text().splitlines() if path.exists() else [], 1):
        place = line.find(f"`gap:{name}`")
        if place >= 0:
            return f".agents/ssot/{area}.md:{number}: …{line[max(0, place - 300):place]}`gap:{name}`"
    return f".agents/ssot/{area}.md, which does not name it"


def check_area(cove, path, write):
    """Runs the cases of one file; prints each that differs and returns whether none does."""
    head, cases = read_cases(path.read_text())
    failed = []

    with tempfile.TemporaryDirectory() as tools:
        # No gap is about the doc comments its case leaves out, which cove check warns about.
        wrapper = pathlib.Path(tools, "cove")
        wrapper.write_text('#!/bin/bash\n[ "$1" != check ] || set -- check --no-warn-missing-docs "${@:2}"\n'
                           f'exec {shlex.quote(os.path.realpath(cove))} "$@"\n')
        wrapper.chmod(0o755)
        env = {**os.environ, "PATH": f"{tools}:{os.environ['PATH']}", "LC_ALL": "C", "ROOT": str(ROOT)}

        for case in cases:
            for step, actual in zip(case["steps"], run_case(case, env)):
                if matches(step[1], actual):
                    continue
                failed.append(case["name"])
                difference = difflib.unified_diff(step[1].splitlines(), actual.splitlines(), "expected", "printed",
                                                  lineterm="", n=99)
                print(f"{path.name}: {case['name']}: `{step[0]}` no longer prints what its case says.\n"
                      f"The gap is recorded at {entry_of(path.stem, case['name'])}\n"
                      "If it is closed, remove it from that entry, with this case, and test the right behaviour where\n"
                      "its kind is tested. If only the words changed, `python3 tests/gaps.py COVE FILE --write` "
                      "writes them.\n" + "\n".join(difference) + "\n")
                step[1] = stable(step[0], actual)

    if write and failed:
        path.write_text(write_cases(head, cases))
    return not failed


def check_names():
    """Whether the entries name exactly the cases there are; prints each name that only one side has."""
    right = True

    for area in sorted({path.stem for path in [*ENTRIES.glob("*.md"), *CASES.glob("*.txt")]}):
        entries, cases = ENTRIES / f"{area}.md", CASES / f"{area}.txt"
        named = re.findall(r"`gap:([a-z0-9-]+)`", entries.read_text()) if entries.exists() else []
        written = [case["name"] for case in read_cases(cases.read_text())[1]] if cases.exists() else []

        for name in sorted(set(named) ^ set(written)) + sorted({name for name in written if written.count(name) > 1}):
            right = False
            if name not in named:
                print(f"tests/gaps/{area}.txt: no entry of .agents/ssot/{area}.md names the case {name}: remove the case, "
                      f"or name it in its entry as `gap:{name}`")
            elif name not in written:
                print(f".agents/ssot/{area}.md: tests/gaps/{area}.txt has no case {name}: remove `gap:{name}`, with the "
                      "gap it shows if that is closed")
            else:
                print(f"tests/gaps/{area}.txt: two cases are named {name}")
    return right


if __name__ == "__main__":
    arguments = [argument for argument in sys.argv[1:] if argument != "--write"]
    if arguments == ["--names"]:
        sys.exit(not check_names())
    if len(arguments) != 2:
        sys.exit(__doc__)
    sys.exit(not check_area(arguments[0], pathlib.Path(arguments[1]), "--write" in sys.argv))
