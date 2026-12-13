# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Checks the formatting rules of docs/conventions.md that a reading of the text can decide, in .cove files.
Usage: style_check.py [PATH ...], each a .cove file or a directory searched for them, lib by default. It prints one line
per finding, <path>:<line>: <id>: <message>, sorted by path and line, and exits 1 when there is one. Comments and the
contents of literals are blanked first, so only code is read.
"""

import re
import signal
import sys
from dataclasses import dataclass, field
from pathlib import Path

LINE_LIMIT: int = 120  # the page's limit, in code points
INDENT: int = 4  # spaces per level
COMMENT_GAP: int = 4  # spaces between code and its end-of-line comment
RULES: tuple[str, ...] = ("line-length", "braces", "one-statement", "block-lines", "indent", "return-blank",
                          "export-blank", "comment-gap", "multi-line-blank")

# A `case` or `default` label, its `:` not half of a `::`; group 1 is the label's keyword.
LABEL: re.Pattern[str] = re.compile(r"\s*(case\b(?:[^:]|::)*?|default\s*):(?!:)")
# A type or impl opening its block, after any attributes and `static` or `typedef`.
TYPE_BLOCK: re.Pattern[str] = re.compile(r"\s*(\[\[.*?\]\]\s*)*((static|typedef)\s+)?(struct|union|enum|impl|trait)\b")
# The keywords whose body takes braces: group 1 those with a condition, to its `(`, group 2 those without one.
KEYWORD: re.Pattern[str] = re.compile(r"\b(?:(if|for|while)\s*\(|(else|do)\b)")
# A file's findings, keyed by line and the rule's place in RULES, so they sort in that order.
Findings = dict[tuple[int, int], str]


@dataclass
class Brace:
    """
    An open `{`: its kind ("list", "type", "body" or "case"), the line it opens on, and the indentation level of the
    lines inside it.
    """

    kind: str
    line: int
    level: int


@dataclass
class Line:
    """
    A line as written and as code, with the state the brace walk leaves at its start and end.
    """

    raw: str
    code: str = ""
    text: str = ""  # the code without the spaces around it
    preprocessor: bool = False
    comment_at: int = -1  # the column of a `//` comment, -1 when none
    stack: list[Brace] = field(default_factory=list)  # the braces open at the line's start
    starts: bool = False  # starts a statement
    label: bool = False  # a `case` or `default` label, alone or opening its block
    ends: bool = False  # ends in `;`, a block's `{` or `}` that no `else` follows, or a label
    depth_after: int = 0  # the braces open at the line's end
    parens_after: int = 0


def blank(text: str) -> list[Line]:
    """
    Split a file into lines, with comments and the contents of literals blanked in each line's code.
    """
    lines = [Line(raw) for raw in text.split("\n")]
    in_block = False

    for line in lines:
        out = list(line.raw)
        i, quote = 0, ""

        while i < len(out):
            c, pair = out[i], line.raw[i:i + 2]

            if in_block:
                in_block = pair != "*/"
                out[i:i + 2 - in_block] = " " * (2 - in_block)  # both characters of the closing `*/`
                i += not in_block
            elif quote:
                if c == "\\":
                    out[i:i + 2] = "  "[:len(out) - i]
                    i += 1
                elif c == quote:
                    quote = ""
                else:
                    out[i] = " "
            elif pair == "//":
                line.comment_at = i
                out[i:] = " " * (len(out) - i)
            elif pair == "/*":
                in_block, out[i] = True, " "
            elif c == '"' or (c == "'" and not re.match(r"\d", re.findall(r"[\w']*$", line.raw[:i])[0] or "x")):
                quote = c  # a `'` inside a number is C23's digit separator

            i += 1

        line.code = "".join(out)
        line.text = line.code.strip()
        line.preprocessor = line.text.startswith("#")

    return lines


def walk(lines: list[Line], report: Findings) -> None:
    """
    Follow the braces and parentheses of every line, recording each line's state and reporting `block-lines`,
    `one-statement` and the braces' part of `indent`.
    """
    stack: list[Brace] = []
    parens, starts, previous, head = 0, True, Line(""), ""  # head: the statement's code before this character

    for number, line in enumerate(lines, 1):
        line.stack = list(stack)

        if not line.text or line.preprocessor:
            line.depth_after, line.parens_after = len(stack), parens
            continue

        if re.match(r"else\b", line.text):
            previous.ends = False  # the statement goes on past the `}` an `else` follows

        line.starts = starts and parens == 0
        found, statements, last = LABEL.match(line.code), 0, ""
        line.label = found is not None and line.code[found.end():].strip() in ("", "{")

        if found and not line.label:
            add(report, number, "one-statement", f"a statement after a {found.group(1).split()[0]} label")

        for at, c in enumerate(line.code):
            if c in "()":
                parens += 1 if c == "(" else -1
            elif c == ";" and parens == 0 and len(stack) == len(line.stack):
                statements += 1
            elif c == "{":
                last = open_brace(line, at, head.strip(), stack, number, report)
            elif c == "}" and stack:
                brace, before = stack.pop(), line.code[:at].rstrip()
                last = brace.kind

                if last != "list" and before and not (brace.line == number and before.endswith("{")):
                    add(report, number, "block-lines", "code before a block's '}' on its line")

            head = "" if (c in "{}" and last != "list") or (c == ";" and parens == 0) else head + c

        head += " "

        if statements > 1:
            add(report, number, "one-statement", "two statements on one line")

        end = line.code.rstrip()[-1:]
        starts = end == ";" or (end in "{}" and last != "list") or line.label
        line.ends, line.depth_after, line.parens_after = starts, len(stack), parens
        previous = line


def open_brace(line: Line, at: int, head: str, stack: list[Brace], number: int, report: Findings) -> str:
    """
    Push the `{` at column at by its kind, read from head, the code of its statement before it, report code after a
    block's `{` on its line, and return the kind. A `{` opens a body after a `)` that closes a function's parameters
    or a condition, after `else`, `do` or `defer`, or as a statement of its own; any other is a brace list.
    """
    level, label, flat = stack[-1].level if stack else 0, LABEL.match(head), re.sub(r"\s*\bconst$", "", head)

    while (inner := re.sub(r"\s*\([^()]*\)", "\0", flat)) != flat:
        flat = inner  # each parenthesized group, innermost first, becomes a NUL after what precedes it

    if stack and stack[-1].kind == "list":
        kind = "list"
    elif label and not head[label.end():].strip():
        kind, level = "case", level - 1
    elif TYPE_BLOCK.match(head) and not re.search(r"[=(]", re.sub(r"\[\[.*?\]\]", "", head)):
        kind = "type"
    elif not head or re.search(r"\b(else|do|defer)$", head) or re.search(r"(?<!\breturn)(?<=[\w>])\0$", flat):
        kind = "body"
    else:
        kind = "list"

    stack.append(Brace(kind, number, level + 1))

    if kind != "list" and line.code[at + 1:].strip() and not line.code[at + 1:].lstrip().startswith("}"):
        add(report, number, "block-lines", "code after a block's '{' on its line")

    return kind


def add(report: Findings, number: int, rule: str, message: str) -> None:
    """
    Record a finding of rule at line number, unless the line already has one of that rule.
    """
    report.setdefault((number, RULES.index(rule)), f"{number}: {rule}: {message}")


def check_braces(lines: list[Line], report: Findings) -> None:
    """
    Report an `if`, `else`, `for`, `while` or `do` whose body is not a `{` block, over the whole file's code, since a
    condition may span lines.
    """
    text = "\n".join("" if line.preprocessor else line.code for line in lines)

    for found in KEYWORD.finditer(text):
        keyword, after = found.group(1) or found.group(2), found.end()

        if found.group(1):
            depth = 1

            while depth and after < len(text):
                depth += {"(": 1, ")": -1}.get(text[after], 0)
                after += 1

        rest = text[after:].lstrip()
        line_start = text.rfind("\n", 0, found.start()) + 1

        if keyword == "while" and text[line_start:found.start()].strip() == "}":
            continue  # the `while` of a `do`

        if not rest.startswith("{") and not (keyword == "else" and re.match(r"if\b", rest)):
            add(report, text.count("\n", 0, found.start()) + 1, "braces", f"the body of '{keyword}' has no braces")


def check_lines(lines: list[Line], report: Findings) -> None:
    """
    Report the rules of one line: its length, its indentation, a `return` with no blank line above and the gap before
    an end-of-line comment.
    """
    for number, line in enumerate(lines, 1):
        indent = line.raw[:len(line.raw) - len(line.raw.lstrip())]

        if len(line.raw) > LINE_LIMIT:
            add(report, number, "line-length", f"{len(line.raw)} characters, more than {LINE_LIMIT}")

        if "\t" in indent:
            add(report, number, "indent", "a tab in the indentation")
        elif line.preprocessor and indent:
            add(report, number, "indent", "a preprocessor line not in column 1")
        elif line.starts and not (line.stack and line.stack[-1].kind == "list"):
            # A label stands one level left of its switch's statements, and a `}` at the level of the line that opened
            # its block.
            level = line.stack[-1].level if line.stack else 0
            expected = INDENT * (level - bool(LABEL.match(line.code) or line.text.startswith("}")))

            if len(indent) != expected:
                add(report, number, "indent", f"{len(indent)} spaces, {expected} expected")

        if re.match(r"(\[\[.*?\]\]\s*)*return\b", line.text) and not spaced(lines, number - 2, after=False):
            add(report, number, "return-blank", "no blank line before 'return'")

        code = line.code[:line.comment_at].rstrip()
        gap = line.comment_at - len(code)

        if line.comment_at >= 0 and code.strip() and gap < COMMENT_GAP:
            add(report, number, "comment-gap", f"{gap} spaces before the comment, fewer than {COMMENT_GAP}")


def spaced(lines: list[Line], index: int, after: bool) -> bool:
    """
    Whether the line at index (counting from 0), next to a statement, may stand there with no blank line between:
    blank, a label, or a line that opens (above) or closes (below) the scope. A `//` line above is skipped first, as it
    belongs to the statement; a preprocessor line above is allowed too.
    """
    while not after and index >= 0 and lines[index].raw.strip().startswith("//"):
        index -= 1

    if index < 0 or index >= len(lines) or not lines[index].raw.strip() or lines[index].label:
        return True

    text = lines[index].text

    return text.startswith("}") if after else text.endswith("{") or lines[index].preprocessor


def check_export_blank(lines: list[Line], report: Findings) -> None:
    """
    Report a file's first export line, with the `//` lines above it, when an import comes before it with no blank
    line between.
    """
    for index, line in enumerate(lines):
        if re.match(r"export\b", line.text) and not line.stack:
            imports, top = any(re.match(r"import\b", earlier.text) for earlier in lines[:index]), index

            while top > 0 and lines[top - 1].raw.strip().startswith("//"):
                top -= 1

            if imports and top > 0 and lines[top - 1].raw.strip():
                add(report, top + 1, "export-blank", "no blank line between the imports and the export lines")

            return


def check_multi_line(lines: list[Line], report: Findings) -> None:
    """
    Report a statement over several lines in a function body with no blank line before it, or after it. A statement
    runs to the line that ends it at its own depth, so not at a `{`: a `;`, or a block's `}` not followed by `else`.
    """
    for index, line in enumerate(lines):
        body = line.stack and line.stack[-1].kind in ("body", "case")

        if not body or not line.starts or line.label or line.text.startswith("}"):
            continue

        last = index

        while last < len(lines) - 1 and not (lines[last].ends and lines[last].depth_after <= len(line.stack)
                                              and lines[last].parens_after == 0):
            last += 1

        if last == index:
            continue

        if not spaced(lines, index - 1, after=False):
            add(report, index + 1, "multi-line-blank", "no blank line before this statement")

        if not spaced(lines, last + 1, after=True):
            add(report, last + 1, "multi-line-blank", "no blank line after this statement")


def check(path: Path, name: str) -> list[str]:
    """
    Return the findings of one file, named name in them.
    """
    lines = blank(path.read_text())
    report: Findings = {}
    walk(lines, report)
    check_braces(lines, report)
    check_lines(lines, report)
    check_export_blank(lines, report)
    check_multi_line(lines, report)

    return [f"{name}:{report[key]}" for key in sorted(report)]


def main() -> None:
    """
    Print the findings of the named files and directories, lib by default, and exit 1 when there is one.
    """
    signal.signal(signal.SIGPIPE, signal.SIG_DFL)
    arguments = sys.argv[1:] or ["lib"]
    files: list[Path] = []

    for argument in arguments:
        path = Path(argument)

        if path.is_dir():
            files += sorted(path.rglob("*.cove"))
        elif path.is_file():
            files.append(path)
        else:
            sys.exit(f"style_check: no such file or directory: {argument}")

    found = [finding for path in sorted(files) for finding in check(path, str(path))]
    print("\n".join(found), end="\n" if found else "")
    sys.exit(1 if found else 0)


if __name__ == "__main__":
    main()
