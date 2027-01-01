# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Helpers for the tables of tests/project/test_index_*.sh, which check the `fix` lines of cove check --index on stderr
(docs/build/editor-index.md, Fixes) and the `rewrite` lines on stdout: for each file, the titles of a diagnostic's fixes
in order, and for each fix that the file with its edits applied has neither the diagnostic nor, but for those the row
names, another. The function fixes of lib.sh runs a table in a directory of its own, which importing this module fills
with SUPPORT, the modules beside the table's files.
"""

import os
import re
import subprocess

COVE = os.environ["COVE"]
UNESCAPED = {"\\\\": "\\", "\\n": "\n", "\\t": "\t"}
SUPPORT = {
    "low.h": "int low_value(void);\n",
    "low.cove": 'import c "low.h";\nexport c "low.h";\n',
    "mid.cove": "import low;\n",
    "shape.cove": "struct P {\n    int x;\n}\n",
    "tr.cove": "trait Tr {\n    int m() const;\n    static int s();\n}\n",
    "area.cove": """import shape { P };

impl P {
    int area() const {
        return self.x;
    }

    static P unit() {
        return (P){ 1 };
    }
}
""",
    "own.cove": """import std::deque { Deque };
import std::list { List };
import std::slice { Slice };
import std::string { AsStr, Str };
import tr;

struct O {
    int x;
}

Slice<int> slice(int *at) {
    return (Slice<int>){ at, 1 };
}

Str text() {
    return "o";
}

List<int> numbers() {
    return (List<int>){};
}

Deque<int> waiting() {
    return (Deque<int>){};
}

impl AsStr for O {
    Str as_str() const {
        return "o";
    }
}

impl int {
    int twice() const {
        return 2 * *self;
    }
}

impl tr::Tr for O {
    int m() const {
        return self.x;
    }

    static int s() {
        return 1;
    }
}
""",
    "hub.cove": "import area;\nimport own;\n\ntypedef own::O O;\n",
    "macros.h": "#define area(x) x\n#define TWICE(x) ((x) + (x))\n",
    "sum.cove": """import std::types { size_t };

struct Unit {
    int n;
}

trait Area {
    static Unit unit(size_t n, const Self *like);
    (int, Unit) split<U: Area>(U (*f)(int a), int k) const;
    int log(const char *format, ...args) const;
    int name() const;
}
""",
    "unlisted.cove": """trait Tr {
    int m() const;
}

T twice<T>(T x) {
    return x;
}
""",
    "lib/bad.cove": "int bad() {\n    return io::printf(\"\");\n}\n",
}

# color.cove, a module of the tables of the code the actions write.
COLOR_FILE = """enum Color { RED, BLUE }

struct Box<T> {
    T item;
}

struct Q {
    int n;
}

trait Show {
    int show(Color c) const;
}

trait Into<T> {
    T into(const Box<T> *b) const;
}

int need<T: Show>(const T *t) {
    return t.show(RED);
}

int need_into<T: Into<long>>(const T *t) {
    Box<long> b = {};

    return (int)t.into(&b);
}
"""

# Texts that several tables use: files' parts, errors' messages and fixes' titles.
STRUCT = "struct P {\n    int x;\n}\n\n"
BODY = "int main() {\n    %s\n\n    return 0;\n}\n"
IO_IMPORT = "import std::io;\n\n"
IMPORT_COLOR = "import color;\n\n"
TIME = 'import c "time.h";\n\n'
NO = "'%s' is not declared"
NO_TYPE = "'%s' is not a declared type"
NO_STR = NO_TYPE % "Str"
NO_METHOD = "struct P' has no member named '%s'"
FROM = "Import '%s' from '%s'"
CREATE = "Create the function '%s'"
CREATE_METHOD = "Create the method '%s'"


def write(path, text):
    """Write `text` as the file `path`."""
    with open(path, "w") as out:
        out.write(text)


def check(text, *options, **env):
    """The diagnostics of `text` as main.cove, each `(line, fixes)`, a fix `(title, edits)`, and the whole stderr."""
    write("main.cove", text)
    run = subprocess.run([COVE, "check", "--no-warn-missing-docs", *options, "main.cove"], capture_output=True, text=True,
                         env={**os.environ, **env})
    found = []

    for line in run.stderr.splitlines():
        if line.startswith("fix\t"):
            title, *rest = [re.sub(r"\\[\\nt]", lambda m: UNESCAPED[m[0]], each) for each in line.split("\t")[1:]]
            found[-1][1].append((title, [(int(a), int(b), new) for a, b, new in zip(*[iter(rest)] * 3)]))
        elif re.match(r"[^\s:][^:]*:\d+:\d+: (error|warning): ", line):
            found.append((line, []))

    return found, run.stderr


def apply(text, edits):
    """`text` with a fix's edits, whose offsets count bytes; insertions at one offset stand in the order given."""
    data, at, out = text.encode(), 0, b""

    for start, end, new in sorted(edits, key=lambda edit: edit[0]):
        assert at <= start <= end <= len(data), edits
        out += data[at:start] + new.encode()
        at = end

    return (out + data[at:]).decode()


def row(text, message, *titles, expect=None, leaves=(), checked=None):
    """
    Check one file.

    Args:
        text: the file.
        message: a part of the diagnostic's line, which the last such diagnostic is taken by.
        titles: the titles of its fixes, in order.
        expect: by title, text the fixed file holds.
        leaves: parts of the lines of other diagnostics the fixed file may have.
        checked: what check gives for the file with --index, where the caller has run it.

    Returns:
        The fixed files, by title.
    """
    found, stderr = checked or check(text, "--index")
    fixes = [each for line, each in found if message in line]
    assert fixes, (message, stderr)
    assert [title for title, _ in fixes[-1]] == list(titles), (titles, stderr)
    assert not re.search("^fix\t", check(text)[1], re.M), text
    fixed = {title: apply(text, edits) for title, edits in fixes[-1]}

    for title, after in fixed.items():
        found, stderr = check(after, "--index")
        lines = [line for line, _ in found if not any(known in line for known in leaves)]
        assert not lines and all(message not in line for line, _ in found), (title, after, stderr)
        assert (expect or {}).get(title, "") in after, (title, after)

    return fixed


def formatted(text):
    """`text` as cove fmt lays it out."""
    write("main.cove", text)

    return subprocess.run([COVE, "fmt", "--print", "main.cove", "main.cove"], capture_output=True, text=True, check=True).stdout


def written(text, message, title, *codes, leaves=()):
    """As row, for a lone fix `title` that writes `codes`, laid out as cove fmt does."""
    fixed = row(formatted(text), message, title, leaves=leaves)[title]
    assert all(code in fixed for code in codes), (codes, fixed)
    assert formatted(fixed) == fixed, fixed

    return fixed


for name, content in SUPPORT.items():
    write(name, content)
