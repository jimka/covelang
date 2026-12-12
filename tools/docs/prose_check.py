# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Checks the prose of the user documents against WRITING.md, the writing guide.

Usage: prose_check.py [FILE ...]
       prose_check.py --before OLD NEW

The first lists each FILE's totals (README.md, docs/*.md and docs/*/*.md but docs/api/ by default) and its text over
the limits. The second lists, and exits 1 for, what NEW lacks of OLD: headings and code blocks in order, links, code
spans and numbers.
"""

import re
import signal
import sys
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

USAGE: str = "usage: prose_check.py [FILE ...]\n       prose_check.py --before OLD NEW"
ROOT: Path = Path(__file__).resolve().parents[2]
DOCUMENTS: tuple[str, ...] = ("README.md", "docs/*.md", "docs/*/*.md")
# The API reference, which tools/docs/gen_api.py writes from lib/'s doc comments: its text is fixed there, not here.
GENERATED: Path = ROOT / "docs" / "api"
PARAGRAPH_LIMIT: int = 150  # the user's limit for make test once every page is rewritten (WRITING.md)
SENTENCE_LIMIT: int = 40  # the length research/docs-readability.md counted as too long
QUOTED_WORDS: int = 10  # enough of the text to find it in an editor, short enough for one line

# A fence that opens or closes a code block, indented when the block is inside a list item.
FENCE: re.Pattern[str] = re.compile(r"^\s*```")
# A line that is not prose and ends a paragraph: a blank line, a table row or a heading.
NOT_PROSE: re.Pattern[str] = re.compile(r"^\s*(?:$|\||#)")
# A heading line, which --before compares in order.
HEADING: re.Pattern[str] = re.compile(r"^#+ ")
# A list item's marker, which starts a paragraph and is not a word.
LIST_ITEM: re.Pattern[str] = re.compile(r"^\s*(?:[-*+]|\d+\.)\s+")
# A blockquote's markers, removed from each line before anything else, so a quoted line reads like any other.
QUOTE: re.Pattern[str] = re.compile(r"^\s*(?:>\s?)+")
# A link's target after its text; group 1 is the target.
LINK_TARGET: re.Pattern[str] = re.compile(r"\]\(([^)]*)\)")
# A code span in backticks.
CODE_SPAN: re.Pattern[str] = re.compile(r"`[^`]+`")
# A number: digit runs joined by `.`, `,`, `:`, `/` or `-`, so a date, a time and a figure are one number each.
NUMBER: re.Pattern[str] = re.compile(r"\d+(?:[.,:/-]\d+)*")
# The space after a sentence's end; a new sentence starts there at an upper-case letter or one of SENTENCE_START.
SENTENCE_END: re.Pattern[str] = re.compile(r"(?<=[.!?])\)?\s+(?=\S)")
SENTENCE_START: str = "`*[("  # a code span, emphasis, a link or a parenthesis


@dataclass
class Text:
    """
    A paragraph or a sentence: the line its paragraph starts on and its words.
    """

    line: int
    words: list[str]


def paragraphs(lines: list[str]) -> list[Text]:
    """
    Split a document's lines into its paragraphs of prose, each list item one without its marker.
    """
    found: list[Text] = []
    current: Text | None = None
    in_code = False

    for number, raw in enumerate(lines, 1):
        line = QUOTE.sub("", raw)

        if FENCE.match(line):
            in_code = not in_code
            current = None
        elif in_code or NOT_PROSE.match(line):
            current = None
        else:
            item = LIST_ITEM.match(line)

            if item or current is None:
                current = Text(number, [])
                found.append(current)

            current.words += LINK_TARGET.sub("]", line[item.end() if item else 0 :]).split()

    return found


def sentences(paragraph: Text) -> list[Text]:
    """
    Split a paragraph into its sentences, each reporting the paragraph's line.
    """
    text = " ".join(paragraph.words)
    ends = [end.end() for end in SENTENCE_END.finditer(text)]
    starts = [0] + [at for at in ends if text[at].isupper() or text[at] in SENTENCE_START]  # isupper takes Ż too

    return [Text(paragraph.line, text[a:b].split()) for a, b in zip(starts, starts[1:] + [len(text)])]


def report(name: str, text: str) -> None:
    """
    Print the line of totals of the document named name, then its paragraphs and sentences over the limits.
    """
    found = paragraphs(text.splitlines())
    split = [sentence for paragraph in found for sentence in sentences(paragraph)]
    longest = max(found, key=lambda paragraph: len(paragraph.words), default=Text(0, []))
    long_paragraphs = [paragraph for paragraph in found if len(paragraph.words) > PARAGRAPH_LIMIT]
    long_sentences = [sentence for sentence in split if len(sentence.words) > SENTENCE_LIMIT]
    words = sum(len(paragraph.words) for paragraph in found)
    longest_at = f"longest {len(longest.words)} at line {longest.line}"
    print(f"{name}: {words} words; {len(found)} paragraphs, {len(long_paragraphs)} over {PARAGRAPH_LIMIT} words, "
          f"{longest_at}; {len(split)} sentences, {len(long_sentences)} over {SENTENCE_LIMIT} words")

    for kind, texts in (("paragraph", long_paragraphs), ("sentence", long_sentences)):
        for item in sorted(texts, key=lambda text: -len(text.words)):
            quoted = " ".join(item.words[:QUOTED_WORDS])
            print(f"  {item.line:5}  {kind:9}  {len(item.words):4} words  {quoted} …")


def parts(text: str) -> tuple[list[str], list[tuple[int, str]], str]:
    """
    Split a document into its heading lines, its code blocks with the line of their opening fence, and the rest.
    """
    headings: list[str] = []
    blocks: list[tuple[int, str]] = []
    rest: list[str] = []
    block: list[str] | None = None

    for number, raw in enumerate(text.splitlines(), 1):
        line = QUOTE.sub("", raw)

        if block is not None:
            block.append(line)

            if FENCE.match(line):
                blocks.append((number - len(block) + 1, "\n".join(block)))
                block = None
        elif FENCE.match(line):
            block = [line]
        elif HEADING.match(line):
            headings.append(line)
        else:
            rest.append(line)

    return headings, blocks, "\n".join(rest)


def missing_in_order(old: list[str], new: list[str]) -> list[int]:
    """
    Return the indices of the items of old that new lacks in old's order, new items between them allowed.
    """
    missing: list[int] = []
    at = 0

    for index, item in enumerate(old):
        try:
            at = new.index(item, at) + 1
        except ValueError:
            missing.append(index)

    return missing


def missing_counted(pattern: re.Pattern[str], old: str, new: str) -> list[tuple[str, int, int]]:
    """
    Return each match of pattern that new holds fewer times than old, in old's order, with both counts.
    """
    after = Counter(pattern.findall(new))

    return [(item, count, after[item]) for item, count in Counter(pattern.findall(old)).items() if after[item] < count]


def compare(old: Path, new: Path) -> int:
    """
    Print what new lacks of old, and return the exit status: 1 when anything is missing, else 0.
    """
    old_headings, old_blocks, old_rest = parts(old.read_text())
    new_headings, new_blocks, new_rest = parts(new.read_text())
    lost = [("heading", old_headings[index]) for index in missing_in_order(old_headings, new_headings)]

    for index in missing_in_order([block for _, block in old_blocks], [block for _, block in new_blocks]):
        line, block = old_blocks[index]
        lost.append(("code block", f"line {line}: {block.splitlines()[1]}"))

    old_text, new_text = LINK_TARGET.sub("]", old_rest), LINK_TARGET.sub("]", new_rest)  # a target's digits: no number
    counted = [("link", LINK_TARGET, old_rest, new_rest), ("code span", CODE_SPAN, old_text, new_text)]

    for kind, pattern, before, after in counted + [("number", NUMBER, old_text, new_text)]:
        lost += [(kind, f"{item} ({b} before, {a} after)") for item, b, a in missing_counted(pattern, before, after)]

    if not lost:
        print(f"{new} keeps every heading, code block, link, code span and number of {old}")

        return 0

    print(f"{new} lacks, of {old}:")

    for kind, detail in lost:
        print(f"  {kind:<10}  {detail}")

    return 1


def main() -> None:
    """
    Print the worklist of the named documents, or with --before what the new version lacks of the old.
    """
    signal.signal(signal.SIGPIPE, signal.SIG_DFL)
    arguments = sys.argv[1:]
    before = arguments[:1] == ["--before"]
    files = arguments[1:] if before else arguments

    if (before and len(files) != 2) or any(file.startswith("-") for file in files):
        sys.exit(USAGE)

    paths = [path for pattern in DOCUMENTS for path in sorted(ROOT.glob(pattern)) if not path.is_relative_to(GENERATED)]
    named = [(file, Path(file)) for file in files] or [(str(path.relative_to(ROOT)), path) for path in paths]

    for name, path in named:
        if not path.is_file():
            sys.exit(f"prose_check: no such file: {name}")

    if before:
        sys.exit(compare(named[0][1], named[1][1]))

    for name, path in named:
        report(name, path.read_text())


if __name__ == "__main__":
    main()
