#!/usr/bin/env python3
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Usage: cove check --index | cove_index.py

Prints the rows of the index on stdin (docs/build/editor-index.md, Sections and lines): each line with its kind first,
then its section's file, each file's number as its path, and each field that the line leaves out; a `place` line as a
row per fact. gen_api.py and the tests read an index through `rows`.
"""

import sys
from collections.abc import Callable, Iterator

# The first line of the format this reads.
START = "index\t4"

# The fields of each kind of line after the kind, one letter each: `t` a text, `f` a file's number, `n` a number or a
# column, `0` where it is left out, `b` a flag, `1` or `0`. A kind in WHOLE is about no file.
RECORD = "nnntfnnttt"
KINDS = {
    "top": RECORD, "decl": RECORD, "use": RECORD, "made": "nnnfnnt", "word": "nnnt", "block": "nnnnt", "partial": "nn",
    "dot": "nnft", "argument": "nnttfnn", "member": "tttfnntnbtbt", "shadowed": "tftfnn", "module": "t", "test": "",
    "binding": "tf", "import": "ttfnnb", "export": "ttfnnb", "extends": "t", "passes": "f", "scope": "f", "tag": "ttfnn",
    "cname": "ttfnn", "cprivate": "ttfnn", "importstmt": "nnnnnnnnnnttnnt", "importentry": "nnnnnntnnnn",
    "exportstmt": "nnnnnnnnt", "unused": "nnnnttnnnnnnnn",
    "implements": "nnfnn", "impl": "nnfnnfnn", "alias": "nnfnntb",
    "unreached": "nnffnn", "static": "nntfnntb", "typeparam": "nnfnnfnn", "value": "nnfnntt", "number": "nntt",
    "doc": "nnnnnnt", "cdoc": "nntfnnnntt", "cdocentry": "nnntttt", "call": "nnttt", "list": "nnnnnnbb",
    "item": "nnnnnnntnn", "skip": "nn",
    "rewrite": "nnt", "header": "", "importable": "ttb", "spelling": "tt", "paused": "n", "limits": "tt",
    "keyword": "t", "worddoc": "tt", "reach": "ttnt", "unread": "tttt",
}
WHOLE = {"importable", "spelling", "paused", "limits", "keyword", "worddoc", "reach", "unread"}

# The facts of a `place` line after its line and column: each with its fields, and the letter of its mark, if a mark in
# the line's third field says it.
MARKS = {"cdecl": "c", "callable": "f", "qualifier": "q", "macrocall": "m"}
FACTS = {"type": "fnn", "span": "nnnnn", "takes": "nt", "exported": "t", "macrocall": "t",
         "untyped": "t", "designates": "fnnt"}


class IndexFormatError(Exception):
    """An index of another format."""


def rows(text: str) -> Iterator[list[str]]:
    """
    Yield the rows of the index `text`, none for an empty one.

    Raises:
        IndexFormatError: when the text starts with another format's line.
    """
    files: list[str] = []

    def values(kinds: str, fields: list[str]) -> list[str]:
        fields = fields + [""] * (len(kinds) - len(fields))

        # A number is in bytes, then after a `/` in UTF-16 units where they differ.
        return [files[int(field or 0)] if kind == "f" else field.split("/")[0] or "0" if kind == "n"
                else field or "0" if kind == "b" else field for kind, field in zip(kinds, fields, strict=True)]

    if text and text.split("\n", 1)[0] != START:
        raise IndexFormatError(f"the index is of another format than {START!r}")

    for line in text.split("\n")[1:-1]:
        kind, *fields = line.split("\t")

        if kind == "section":
            files = ["", fields[0] if fields else ""]
        elif kind == "path":
            files.append(fields[0])
        elif kind == "place":
            yield from facts(files[1], values, fields)
        else:
            yield [kind, *([] if kind in WHOLE else files[1:2]), *values(KINDS[kind], fields)]


def facts(file: str, values: Callable[[str, list[str]], list[str]], fields: list[str]) -> Iterator[list[str]]:
    """Yield a row for each fact of a `place` line of `file`, whose fields are `fields`, read by `values` of rows."""
    place = values("nn", fields[:2])
    marks = fields[2] if len(fields) > 2 else ""
    yield from ([kind, file, *place] for kind in ("cdecl", "callable", "qualifier") if MARKS[kind] in marks)
    at = 3

    for kind, letters in FACTS.items():
        held = fields[at:at + len(letters)]
        at += len(letters)

        if any(held) or (kind == "macrocall" and MARKS[kind] in marks):
            yield [kind, file, *place, *values(letters, held)]


if __name__ == "__main__":
    # A header's text may hold bytes that are no UTF-8.
    source = sys.stdin.buffer.read().decode(errors="surrogateescape")
    sys.stdout.buffer.write("".join("\t".join(row) + "\n" for row in rows(source)).encode(errors="surrogateescape"))
