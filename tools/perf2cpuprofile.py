#!/usr/bin/env python3
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Converts the text of `perf script` into a Chrome/V8 .cpuprofile for VS Code's built-in profile viewer, with Cove's
names for the functions of .cove files and a node for each sampled line (docs/profiling.md). Installed as
cove-perf2cpuprofile; needs Python 3.9 or later and only its standard library.
"""

import json
import pathlib
import re
import sys
from typing import Any, TextIO

USAGE: str = (
    "usage: perf script -F time,ip,sym,srcline --full-source-path -i perf.data | cove-perf2cpuprofile > out.cpuprofile"
)
# A sample's first line: perf prints the time as `%5lu.%06lu: `, after any other fields; group 1 is the time. Without
# a call graph, the sample's one frame follows: a space, the address right-aligned in 16 columns, which tells it from
# the period and event name perf prints without -F, then the function; group 2 is the function.
HEADER: re.Pattern[str] = re.compile(r"^[^\t]*?(\d+\.\d+):(?: *| (?=[ 0-9a-f]{17} ) *[0-9a-f]+ (.+))$")
# A frame, innermost first: a tab, the address and the function; group 1 is the function.
FRAME: re.Pattern[str] = re.compile(r"^\t *[0-9a-f]+ (.+)$")
# The frame's source line, when perf found one: two spaces, the path, `:` and the line; group 1 the path, 2 the line.
SRCLINE: re.Pattern[str] = re.compile(r"^  (.*):(\d+)(?: \(inlined\))?$")
# The suffix of an inline copy, an always-inline copy or a va_list variant (spec 7.5, 7.6).
COPY_SUFFIX: re.Pattern[str] = re.compile(r"__(?:inline|always_inline|va)__$")
# A C name followed by a compiler clone's suffix, such as `.constprop.0` or `.cold`; group 1 is the name.
CLONE: re.Pattern[str] = re.compile(r"^([A-Za-z_]\w*)\.")
MICROSECONDS: int = 1_000_000  # per second: perf prints seconds, a .cpuprofile counts microseconds

Function = tuple[str, str]  # a function's shown name and its file's URL, "" when unknown
Frame = tuple[Function, int]  # a frame's function and its line, 0 when unknown


def _frame(symbol: str, path: str, line: int) -> Frame:
    """
    Name a frame as the profile shows it, and give it a URL and a line when its path is absolute.

    Args:
        symbol: the function's name in the executable.
        path: the frame's source file as perf printed it, "" when perf printed none.
        line: the frame's line in that file, 0 when perf printed none.

    Returns:
        The frame, with a Cove name for a function of a .cove file, and no URL or line for a path that is not absolute.
    """
    if clone := CLONE.match(symbol):
        symbol = clone[1]

    if path.endswith(".cove"):
        symbol = COPY_SUFFIX.sub("", symbol).replace("__", "::")

    if not path.startswith("/"):
        return (symbol, ""), 0

    return (symbol, pathlib.PurePosixPath(path).as_uri()), line


def _read_samples(text: TextIO) -> list[tuple[float, list[Frame]]]:
    """
    Read the samples of a `perf script` text, ignoring every line that is not part of one.

    Returns:
        Each sample's time in seconds and its frames, innermost first.
    """
    samples: list[tuple[float, list[list[Any]]]] = []

    for line in text.read().split("\n"):
        if header := HEADER.match(line):
            samples.append((float(header[1]), [[header[2], "", 0]] if header[2] else []))
        elif samples and (frame := FRAME.match(line)):
            samples[-1][1].append([frame[1], "", 0])
        elif samples and samples[-1][1] and (source := SRCLINE.match(line)):
            samples[-1][1][-1][1:] = [source[1], int(source[2])]

    return [(time, [_frame(*frame) for frame in frames]) for time, frames in samples]


def _first_lines(samples: list[tuple[float, list[Frame]]]) -> dict[Function, int]:
    """
    Find each function's first line, which stands in for the definition line that perf does not print.

    Returns:
        Each function that has a line in the samples, and the smallest line any of its frames reports.
    """
    first: dict[Function, int] = {}

    for _, frames in samples:
        for function, line in frames:
            if line and line < first.get(function, line + 1):
                first[function] = line

    return first


class _Tree:
    """
    The profile's nodes: one per function per call path, and one per other line a sample ended on.
    """

    nodes: list[dict[str, Any]]
    _ids: dict[tuple[int, str, str, int], int]  # each node's id by its parent's id, name, URL and line
    _scripts: dict[str, str]  # each URL's script id, as a .cpuprofile numbers its scripts

    def __init__(self) -> None:
        """
        Start the tree with its root, node 1.
        """
        self.nodes = []
        self._ids = {}
        self._scripts = {"": "0"}
        self._child(0, "(root)", "", 0)

    def _child(self, parent: int, name: str, url: str, line: int) -> int:
        """
        Find a node's child, or make it.

        Args:
            parent: the parent's id, 0 for none, which makes the root.
            name: the function name the child shows.
            url: its file's URL, "" when unknown.
            line: its line, counted from 1, 0 when unknown.

        Returns:
            The child's id.
        """
        key = (parent, name, url, line)

        if key not in self._ids:
            self._ids[key] = len(self.nodes) + 1
            script = self._scripts.setdefault(url, str(len(self._scripts)))
            # A .cpuprofile counts lines from 0, and -1 means unknown.
            frame = {"functionName": name, "scriptId": script, "url": url, "lineNumber": line - 1, "columnNumber": 0}
            self.nodes.append({"id": self._ids[key], "callFrame": frame, "hitCount": 0, "children": []})

            if parent:
                self.nodes[parent - 1]["children"].append(self._ids[key])

        return self._ids[key]

    def add_sample(self, frames: list[Frame], first: dict[Function, int]) -> int:
        """
        Add a sample's call path to the tree and count the sample on its last node.

        Args:
            frames: the sample's frames, innermost first.
            first: each function's first line, from _first_lines.

        Returns:
            The id of the node the sample counts on: the innermost function's, or that of the line it ended on.
        """
        node = 1

        for function, _ in reversed(frames):
            node = self._child(node, *function, first.get(function, 0))

        if frames and frames[0][1] and frames[0][1] != first[frames[0][0]]:
            (name, url), line = frames[0]
            node = self._child(node, f"{name}:{line}", url, line)

        self.nodes[node - 1]["hitCount"] += 1

        return node


def main() -> None:
    """
    Convert the `perf script` text on standard input to a .cpuprofile on standard output.
    """
    if len(sys.argv) > 1:
        sys.exit(USAGE)

    samples = _read_samples(sys.stdin)

    if not samples:
        sys.exit(f"no samples in the input\n{USAGE}")

    first = _first_lines(samples)
    tree = _Tree()
    ids = [tree.add_sample(frames, first) for _, frames in samples]

    # Each sample counts as the mean interval, so times share the run's length as perf report shares its samples;
    # at least 1 µs, the format's unit, so that no sample counts as no time.
    step = max(1, round((samples[-1][0] - samples[0][0]) * MICROSECONDS / max(1, len(ids) - 1)))
    start = round(samples[0][0] * MICROSECONDS)
    end = start + step * len(ids)
    deltas = [0] + [step] * (len(ids) - 1)
    profile = {"nodes": tree.nodes, "startTime": start, "endTime": end, "samples": ids, "timeDeltas": deltas}
    json.dump(profile, sys.stdout, separators=(",", ":"))

    if not any(url for _, url in first):
        print("no frame has a source path: run perf script with --full-source-path", file=sys.stderr)


if __name__ == "__main__":
    main()
