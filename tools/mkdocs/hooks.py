# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
MkDocs hooks for the documentation website (mkdocs.yml).

The Markdown stays as GitHub renders it; these hooks adapt it while the site is built: `on_config` gives a heading that
starts with a raw `<a id="…"></a>`, as the API reference's do, that id, `on_files` adds README.md as the front page,
`on_page_markdown` points links to the README at that page and shows each Cove example of the rationale beside its
generated C as two content tabs, and `on_page_content` warns about a list run into a paragraph.
"""

import logging
import re
import xml.etree.ElementTree as etree
from pathlib import Path

from markdown import Markdown
from markdown.extensions import Extension
from markdown.treeprocessors import Treeprocessor
from markdown.util import HTML_PLACEHOLDER
from mkdocs.config.defaults import MkDocsConfig
from mkdocs.structure.files import File, Files
from mkdocs.structure.pages import Page

log: logging.Logger = logging.getLogger("mkdocs.plugins.cove")  # under "mkdocs.", so strict mode counts its warnings

# A ```cove block directly followed by a ```c block whose first line starts with `// generated C, abridged`, which
# may go on to say what the C shows; the Cove code cannot cross a fence, so a ```cove block with no such partner stays
# as it is.
PAIR: re.Pattern[str] = re.compile(
    r"^```cove\n((?:(?!^```).)*?)^```\n```c\n(// generated C, abridged[^\n]*\n.*?)^```$", re.MULTILINE | re.DOTALL
)
# A link from a page in docs/ to the README; group 1 is the `../` of the page's own depth below docs/.
README_LINK: re.Pattern[str] = re.compile(r"\]\(\.\./((?:\.\./)*)README\.md")
# A paragraph holding a line that starts like a list item which GitHub lets interrupt a paragraph (an ordered one
# only from 1); group 1 is that line.
MERGED_LIST: re.Pattern[str] = re.compile(r"<p>(?:(?!</p>).)*?\n((?:[-*+]|1\.) [^\n]*)", re.DOTALL)
# The README's logo, which GitHub shows; the website has it in the header of every page.
README_LOGO: re.Pattern[str] = re.compile(r"\A<picture>.*?</picture>\n+", re.DOTALL)
QUOTED_LENGTH: int = 40  # how much of the line the warning quotes: enough to find it, short enough for one line
TAB_INDENT: str = "    "  # pymdownx.tabbed takes a tab's content indented by Python-Markdown's tab length
# The two placeholders Python-Markdown leaves for `<a id="…">` and `</a>` at a heading's start, with each tag's index
# in its stash of raw HTML.
ANCHOR_START: re.Pattern[str] = re.compile(re.escape(HTML_PLACEHOLDER).replace("%s", r"(\d+)") * 2)
ANCHOR_TAG: re.Pattern[str] = re.compile(r'<a id="([^"]+)">')
HEADING_IDS_PRIORITY: int = 6  # after the inline patterns (20), which stash the tags, and before `toc` (5)


class _HeadingIds(Treeprocessor):
    """
    Give a heading that starts with `<a id="…"></a>` that id in place of the anchor, so that `toc` keeps the id, the
    table of contents and the heading's permalink use it, and no id `toc` makes from another heading's text, which it
    lowercases, can equal it: `#write` must not reach the heading `WRITE`.
    """

    def run(self, root: etree.Element) -> None:
        """
        Move each heading's leading anchor id onto the heading.
        """
        for heading in root.iter():
            start = ANCHOR_START.match(heading.text or "") if re.fullmatch(r"h[1-6]", str(heading.tag)) else None
            tag = ANCHOR_TAG.fullmatch(self.md.htmlStash.rawHtmlBlocks[int(start[1])]) if start else None

            if tag:
                heading.set("id", tag[1])
                heading.text = heading.text[start.end():]


class _HeadingIdsExtension(Extension):
    """
    Registers _HeadingIds.
    """

    def extendMarkdown(self, md: Markdown) -> None:
        """
        Run _HeadingIds between the inline patterns and `toc`.
        """
        md.treeprocessors.register(_HeadingIds(md), "cove_heading_ids", HEADING_IDS_PRIORITY)


def _indent(code: str) -> str:
    """
    Indent each line of a code block that is not blank by one tab level.
    """
    return "".join(TAB_INDENT + line if line.strip() else line for line in code.splitlines(keepends=True))


def _tabs(pair: re.Match[str]) -> str:
    """
    Write a Cove and generated-C pair as the content tabs "Cove" and "Generated C".

    Args:
        pair: a match of PAIR, the Cove code in group 1 and the C code in group 2.

    Returns:
        The two tabs, each holding its code block unchanged.
    """
    cove = f'=== "Cove"\n\n{TAB_INDENT}```cove\n{_indent(pair[1])}{TAB_INDENT}```\n\n'
    c = f'=== "Generated C"\n\n{TAB_INDENT}```c\n{_indent(pair[2])}{TAB_INDENT}```'

    return cove + c


def on_config(config: MkDocsConfig) -> MkDocsConfig:
    """
    Add the extension that gives a heading the id of its leading anchor.
    """
    config.markdown_extensions.append(_HeadingIdsExtension())

    return config


def on_files(files: Files, config: MkDocsConfig) -> Files:
    """
    Add README.md as the page index.md, without its logo and with its links into docs/ made relative to the site's root.
    """
    readme = Path(config.config_file_path).parent / "README.md"
    text = README_LOGO.sub("", readme.read_text(encoding="utf-8")).replace("](docs/", "](")
    files.append(File.generated(config, "index.md", content=text))

    return files


def on_page_markdown(markdown: str, page: Page, config: MkDocsConfig, files: Files) -> str:
    """
    Point links to the README at index.md, and turn each Cove and generated-C pair into tabs.
    """
    markdown = README_LINK.sub(r"](\1index.md", markdown)

    return PAIR.sub(_tabs, markdown)


def on_page_content(html: str, page: Page, config: MkDocsConfig, files: Files) -> str:
    """
    Warn about each paragraph that holds a line starting like a list item: Python-Markdown starts a list only after a
    blank line, so the list ran into the paragraph.
    """
    for item in MERGED_LIST.finditer(html):
        start = re.sub(r"<[^>]+>", "", item[1])[:QUOTED_LENGTH]
        log.warning(f"{page.file.src_uri}: add a blank line before the list item '{start}'")

    return html
