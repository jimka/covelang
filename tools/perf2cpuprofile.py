#!/usr/bin/env python3
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Converts the text of `perf script` into a Chrome/V8 .cpuprofile for VS Code's built-in profile viewer, with a node for
each sampled line (docs/profiling.md). A function shows its Cove name and stands at its definition line when the names
file beside its frame's executable, `<executable>.cove-names`, lists it; else it keeps its C name and has no line.
Installed as cove-perf2cpuprofile; needs Python 3.9 or later and only its standard library.
"""

import functools
import json
import pathlib
import re
import sys
from typing import Any, TextIO

USAGE: str = (
    "usage: perf script -F time,ip,sym,dso,srcline --full-source-path -i perf.data | cove-perf2cpuprofile "
    "> out.cpuprofile"
)
# A sample's first line: perf prints the time as `%5lu.%06lu: `, after any other fields; group 1 is the time. Without
# a call graph, the sample's one frame follows: a space, the address right-aligned in 16 columns, which tells it from
# the period and event name perf prints without -F, then the function and the dso in parentheses, the executable or
# library the frame belongs to; group 2 is the function, group 3 the dso.
HEADER: re.Pattern[str] = re.compile(
    r"^[^\t]*?(\d+\.\d+):(?: *| (?=[ 0-9a-f]{17} ) *[0-9a-f]+ (.+?)(?: \(([^()]*)\))?)$"
)
# A frame, innermost first: a tab, the address, the function and the dso in parentheses; group 1 is the function,
# group 2 the dso. Only a final `(...)` with no parenthesis inside is the dso, so a symbol never loses text.
FRAME: re.Pattern[str] = re.compile(r"^\t *[0-9a-f]+ (.+?)(?: \(([^()]*)\))?$")
# The frame's source line, when perf found one: two spaces, the path, `:` and the line; group 1 the path, 2 the line.
SRCLINE: re.Pattern[str] = re.compile(r"^  (.*):(\d+)(?: \(inlined\))?$")
# A C name followed by a compiler clone's suffix, such as `.constprop.0` or `.cold`; group 1 is the name.
CLONE: re.Pattern[str] = re.compile(r"^([A-Za-z_]\w*)\.")
MICROSECONDS: int = 1_000_000  # per second: perf prints seconds, a .cpuprofile counts microseconds

Function = tuple[str, str, int]  # a function's shown name, its file's URL ("" when unknown), its definition line (0)
Frame = tuple[Function, int]  # a frame's function and its line, 0 when unknown
RawFrame = list[Any]  # a frame as perf printed it: its symbol, dso, source path and line, "" and 0 when it printed none


@functools.lru_cache(maxsize=None)
def _names(dso: str) -> dict[str, tuple[str, int]]:
    """
    Each function's Cove name and definition line by its C name, from the names file beside `dso`.

    Returns:
        The file's `function` lines; empty when `dso` is no absolute path or has no readable names file.
    """
    names: dict[str, tuple[str, int]] = {}

    if not dso.startswith("/"):
        return names  # `[unknown]`, `[kernel.kallsyms]`: no file, and no path to read one beside

    try:
        with open(f"{dso}.cove-names", encoding="utf-8") as lines:
            for line in lines:
                kind, c_name, cove, definition = line.rstrip("\n").split("\t")

                if kind == "function":
                    names[c_name] = (cove, int(definition))
    except OSError:
        pass

    return names


def _frame(symbol: str, dso: str, path: str, line: int) -> Frame:
    """
    Name a frame as the profile shows it, and give it a URL and lines when its path is absolute.

    Args:
        symbol: the function's name in the executable.
        dso: the executable or library that holds the frame's code, "" when perf printed none.
        path: the frame's source file as perf printed it, "" when perf printed none.
        line: the frame's line in that file, 0 when perf printed none.

    Returns:
        The frame, with its function's Cove name and definition line where the names file beside `dso` lists it, else
        its C name, and no URL or lines for a path that is not absolute.
    """
    if clone := CLONE.match(symbol):
        symbol = clone[1]

    name, definition = _names(dso).get(symbol, (symbol, 0))

    if not path.startswith("/"):
        return (name, "", 0), 0

    return (name, pathlib.PurePosixPath(path).as_uri(), definition), line


def _read_samples(text: TextIO) -> list[tuple[float, list[RawFrame]]]:
    """
    Read the samples of a `perf script` text, ignoring every line that is not part of one.

    Returns:
        Each sample's time in seconds and its frames as perf printed them, innermost first.
    """
    samples: list[tuple[float, list[RawFrame]]] = []

    for line in text.read().split("\n"):
        if header := HEADER.match(line):
            samples.append((float(header[1]), [[header[2], header[3] or "", "", 0]] if header[2] else []))
        elif samples and (frame := FRAME.match(line)):
            samples[-1][1].append([frame[1], frame[2] or "", "", 0])
        elif samples and samples[-1][1] and (source := SRCLINE.match(line)):
            samples[-1][1][-1][2:] = [source[1], int(source[2])]

    return samples


def _notes(raw: list[tuple[float, list[RawFrame]]], samples: list[tuple[float, list[Frame]]]) -> list[str]:
    """
    What the conversion could not do, from the frames as perf printed them and as they were converted.

    Returns:
        A note when no frame names its dso; one per dso whose frames have a .cove source line, which only a build by
        Cove gives, but that has no names file, sorted; and one when no frame has an absolute source path.
    """
    frames = [frame for _, sample in raw for frame in sample]
    dso_note = "no frame names its executable: run perf script with -F time,ip,sym,dso,srcline --full-source-path"
    notes = [] if any(dso for _, dso, _, _ in frames) else [dso_note]
    unnamed = {dso for _, dso, path, _ in frames if dso and path.endswith(".cove") and not _names(dso)}
    notes += [f"{dso}: no names file {dso}.cove-names, so its functions keep their C names" for dso in sorted(unnamed)]

    if not any(function[1] for _, sample in samples for function, _ in sample):
        notes.append("no frame has a source path: run perf script with --full-source-path")

    return notes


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

    def add_sample(self, frames: list[Frame]) -> int:
        """
        Add a sample's call path to the tree, each function at its definition line, and count the sample on its last
        node.

        Args:
            frames: the sample's frames, innermost first.

        Returns:
            The id of the node the sample counts on: the innermost function's, or that of the line it ended on when
            that is not the function's definition line.
        """
        node = 1

        for function, _ in reversed(frames):
            node = self._child(node, *function)

        if frames and frames[0][1] and frames[0][1] != frames[0][0][2]:
            (name, url, _), line = frames[0]
            node = self._child(node, f"{name}:{line}", url, line)

        self.nodes[node - 1]["hitCount"] += 1

        return node


def main() -> None:
    """
    Convert the `perf script` text on standard input to a .cpuprofile on standard output.
    """
    if len(sys.argv) > 1:
        sys.exit(USAGE)

    raw = _read_samples(sys.stdin)

    if not raw:
        sys.exit(f"no samples in the input\n{USAGE}")

    samples = [(time, [_frame(*frame) for frame in frames]) for time, frames in raw]
    tree = _Tree()
    ids = [tree.add_sample(frames) for _, frames in samples]

    # Each sample counts as the mean interval, so times share the run's length as perf report shares its samples;
    # at least 1 µs, the format's unit, so that no sample counts as no time.
    step = max(1, round((samples[-1][0] - samples[0][0]) * MICROSECONDS / max(1, len(ids) - 1)))
    start = round(samples[0][0] * MICROSECONDS)
    end = start + step * len(ids)
    deltas = [0] + [step] * (len(ids) - 1)
    profile = {"nodes": tree.nodes, "startTime": start, "endTime": end, "samples": ids, "timeDeltas": deltas}
    json.dump(profile, sys.stdout, separators=(",", ":"))

    for note in _notes(raw, samples):
        print(note, file=sys.stderr)


if __name__ == "__main__":
    main()
