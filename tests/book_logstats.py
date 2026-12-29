# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Follows the book's pages that change the log analyser: python3 tests/book_logstats.py COVE DIR FLAG...

The program of FIRST is made in DIR/logstats. Each cove block of NEXT's pages goes where the sentence before it says
(STEP). At each text block that begins with a cove command, and at a page's end, the program must build with the FLAGs,
pass its tests and print the first program's report. A change `For a moment` only has to build, and is taken back."""

import pathlib
import re
import subprocess
import sys

FIRST = "docs/book/a-log-analyser.md"
NEXT = ["docs/book/finding-the-slow-part.md", "docs/book/a-faster-log-analyser.md"]
STEP = re.compile(r"""
    (?P<moment>For\ a\ moment,\ i|I)n\ `(?P<file>\S+)`,\ (?:
        change\ this:\n\n```cove\n(?P<old>[^`]*)```\n\nto\ this:\n\n```cove\n(?P<new>[^`]*)```\n
        | add\ this\ above\ `(?P<line>[^`]+)`:\n\n```cove\n(?P<added>[^`]*)```\n)
    | Save\ this\ as\ `(?P<path>\S+)`:\n\n```cove\n(?P<whole>[^`]*)```\n
    | (?P<lost>```cove\n.*?\n) | ```text\n\$\ cove\  | \Z""", re.S | re.X)
# Many visitors and pages, some pages visited equally often, and lines that can't be read.
LOG = "".join(f"08:{i % 60:02} user{i % 37} /page/{i * i % 23} {500 if i % 9 == 0 else 200} {i * 7 % 100}\n"
              + "hello\n" * (i % 50 == 0) for i in range(400))

cove, project, flags = sys.argv[1], pathlib.Path(sys.argv[2]) / "logstats", sys.argv[3:]
place, changes = FIRST, []    # the step now, and the changes since the last one that passed


def since():
    """Names the changes that a failure can come from."""
    return "".join(f"\n  after the change at {change}" for change in changes)


def run(*command):
    """Runs a command in the project and returns its output; one that fails ends the check."""
    result = subprocess.run(command, cwd=project, capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(f"{place}: {' '.join(command[:2])} fails{since()}:\n{result.stdout}{result.stderr}")
    return result.stdout


def report():
    """Builds the program and returns what it prints for LOG."""
    run(cove, "build", *flags)
    return run("build/debug/logstats", "small.log")


project.mkdir()
run(cove, "init", ".")
(project / "small.log").write_text(LOG)
for name, text in re.findall(r"```cove\n// (\S+)\n(.*?)```", pathlib.Path(FIRST).read_text(), re.S):
    (project / "source" / name).write_text(text)
first_report = report()

for page in NEXT:
    text = pathlib.Path(page).read_text()
    for step in STEP.finditer(text):
        place = f"{page}:{text.count(chr(10), 0, step.start()) + 1}"
        if step["lost"]:
            sys.exit(f"{place}: the words before this block don't say where it goes (STEP):\n{step['lost']}")
        if not (step["whole"] or step["file"]):
            run(cove, "test", *flags)
            if report() != first_report:
                sys.exit(f"{place}: the report is not the first program's{since()}")
            changes = []
            continue
        changes.append(place)
        file = project / (step["path"] or step["file"])
        if step["whole"]:
            file.write_text(step["whole"])
            continue
        before = file.read_text()
        old = step["old"] or "".join(re.findall(rf"^ *{re.escape(step['line'])}\n", before, re.M))
        if not old or before.count(old) != 1:
            sys.exit(f"{place}: {step['file']} doesn't hold this exactly once:\n{step['old'] or step['line']}")
        file.write_text(before.replace(old, step["new"] or step["added"] + old))
        if step["moment"].startswith("For"):
            run(cove, "build", *flags)
            file.write_text(before)
            changes.pop()
