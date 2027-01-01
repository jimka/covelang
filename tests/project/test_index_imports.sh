# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The fixes of cove check --index (docs/build/editor-index.md, Fixes) that add or change an import, put braces around a
# brace list's items, cast an unused result to (void) and write the element `(*p)[i]` for the list `p[i]`; fixes.py says
# what each row requires.

fixes <<'PY'
import os

from fixes import NO, NO_STR, SUPPORT, apply, check, row, write

# Modules whose path ends as the name's; the note on the missing index stays the last line.
MAIN = 'int main() {\n    (void)io::printf("é\\n");\n\n    return 0;\n}\n'
NO_IO = "unknown module 'io' in 'io::printf'"
NO_STD = "unknown module 'std' in "
IO = ["Import 'std::io'", "Import 'std::libc::io'"]
row(MAIN, NO_IO, *IO, expect={IO[0]: "import std::io;\n\n" + MAIN})
assert check(MAIN, "--index")[1].splitlines()[-1].startswith("cove: note: no index: main.cove:2:11: unknown module")
row("import std::io as sio;\n\n" + MAIN, NO_IO, "Write 'sio::'", IO[1], expect={"Write 'sio::'": "(void)sio::printf("},
    leaves=["imported but never used"])
STR = 'int main() {\n    std::string::Str s = "a";\n\n    return (int)s.len;\n}\n'
row(STR, NO_STD, "Import 'std::string'",
    expect={"Import 'std::string'": "import std::string;\n\nint main() {\n    string::Str s"})
row("import std::string;\n\n" + STR, NO_STD, "Write 'string::'")
row("int main() {\n    return std::nope::x;\n}\n", NO_STD)

# The place of an added import: above the last one, else above the first token or the comment on it.
for before, after in [
        ("#!/usr/bin/env -S cove run\n// A licence.\n\n", ""),
        ("/**\n * The module.\n */\n\n", "/** Its main. */\n"),
        ("// A licence.\n\n", "#if 1\n#endif\n\n"),
        ("", "import std::types; /* its\n types */\n\ntypes::size_t n = 1;\n\n"),
        ("import std::types;\n", "import low;\nexport low;\n\ntypes::size_t n = 1;\n\n")]:
    row(before + after + MAIN, NO_IO, *IO, expect={IO[0]: before + "import std::io;\n"})

# A name taken by another module's import, beside which the added one binds the last two segments, and a module of a
# COVE_PATH directory, which is not the user's to edit.
os.mkdir("x")
with open("x/io.cove", "w") as out:
    out.write("int other() {\n    return 1;\n}\n")

row('import x::io;\n\nint main() {\n    (void)std::io::printf("");\n\n    return io::other();\n}\n', NO_STD,
    "Import 'std::io'", expect={"Import 'std::io'": "import std::io as std_io;\nimport x::io;"})
os.remove("x/io.cove")
lines, stderr = check("import bad;\n\nint main() {\n    return bad::bad();\n}\n", "--index", COVE_PATH="lib")
assert len(lines) == 1 and NO_IO in lines[0][0] and not lines[0][1], stderr

# A name each of two imports declares, in each form of an import list.
ADD = "Add 'Str' to the import of 'std::string'"
WRITE = "Write 'string::Str'"
USE_STR = '\nint main() {\n    Str s = "a";\n\n    return (int)s.len;\n}\n'
LISTED = {ADD: "import std::string { Str };"}
row("import std::string;\n" + USE_STR, NO_STR, ADD, WRITE, expect={**LISTED, WRITE: "    string::Str s"})
row("import std::string { };\n" + USE_STR, NO_STR, ADD, WRITE, expect=LISTED)
row("import std::string as s;\n" + USE_STR, NO_STR, ADD, "Write 's::Str'",
    expect={ADD: "import std::string as s { Str };"})
with open("again.cove", "w") as out:
    out.write("import std::string;\nexport std::string;\n")
row("import std::string { String as Text, };\nimport again;\n" + USE_STR + "\nvoid f(const Text *t) {\n}\n", NO_STR,
    ADD, WRITE, "Add 'Str' to the import of 'again'", "Write 'again::Str'",
    expect={ADD: "import std::string { String as Text, Str, };"}, leaves=["imported but never used"])

# A slice without its module.
row("int main() {\n    int a[3] = { 1, 2, 3 };\n\n    return a[0:2][1];\n}\n", "'[a:b]' needs", "Import 'std::slice'")
row("import own;\n\nint main() {\n    int a = 1;\n\n    return own::slice(&a)[0];\n}\n",
    "'[]' on 'struct Slice<int>' needs", "Import 'std::slice'", leaves=["imported but never used"])
row("import own;\n\nint main() {\n    return own::text()[0];\n}\n", "'[]' on 'struct Str' needs", "Import 'std::string'",
    leaves=["imported but never used"])
row("import own;\n\nint main() {\n    return (int)own::text()[0:1].len;\n}\n", "'[a:b]' needs", "Import 'std::string'",
    leaves=["imported but never used"])
row("import own;\n\nint main() {\n    return own::numbers()[0];\n}\n", "'[]' on 'struct List<int>' needs",
    "Import 'std::list'", leaves=["imported but never used"])
row("import own;\n\nint main() {\n    return (int)own::numbers()[0:1].len;\n}\n", "'[a:b]' needs",
    "Import 'std::list'", leaves=["imported but never used"])
row("import own;\n\nint main() {\n    return own::waiting()[0];\n}\n", "'[]' on 'struct Deque<int>' needs",
    "Import 'std::deque'", leaves=["imported but never used"])

# `p[i]` with a pointer `p` to a list, where the element solves the error; TEXT is the body of a method `int f(…)`.
LISTS = """import std::deque { Deque };
import std::heap { Heap };
import std::list { List };
import std::slice { Slice };
import std::string { Str, String };
import std::types { size_t };
import c "macros.h";

struct Node {
    int value;
    int row[2];
    const int id;
}

impl Node {
    int twice() const {
        return 2 * self.value;
    }

    void set(int value) {
        self.value = value;
    }
}

struct Box {
    List<int> *items;
}

List<int> *get();
int take(int x);
int sum(Slice<const int> values);

impl Box {
    int f(List<int> *p, List<Str> *names, List<String> *owned, List<Node> *nodes, List<Node *> *ptrs,
          const List<int> *fixed, const List<Node> *still, List<const Node *> *views, Str *t, Slice<int> *s, Deque<int> *d, Heap<int> *h, Str one, Box *box, int *out, size_t i,
          List<int> a[], List<int> b[3]) const {
        int x = 0;
        %s

        return x;
    }
}
"""
for code, pointer, fault in [
        ("x = p[0];", "p", "cannot convert"), ("return p[i];", "p", "cannot convert"),
        ("x = take(p[i]);", "p", "cannot convert"), ("x = (p[i]);", "p", "cannot convert"),
        ("p[i] = 5;", "p", "cannot convert"), ("p[i] += 5;", "p", "'+=' takes"), ("p[i]++;", "p", "'++' takes"),
        ("--p[i];", "p", "'--' takes"), ("x += p[i];", "p", "'+=' takes"), ("x = p[i] + 1;", "p", "'+' on"),
        ("x = 1 + p[i];", "p", "'+' on"), ("x = p[i] == 5;", "p", "'==' on"), ("x = -p[i];", "p", "'-' takes"),
        ("x = !p[i];", "p", "'!' takes"), ("x = p[i] && 1;", "p", "'&&' takes"), ("if (p[i]) { x = 1; }", "p", "takes"),
        ("switch (p[i]) { default: break; }", "p", "'switch' takes"), ("x = out[p[i]];", "p", "'[]' takes"),
        ("x = *p[i] + 1;", None, "'*' takes"), ("x = (int)p[i];", "p", "cannot cast"),
        ("x = x ? p[i] : 0;", "p", "branches"), ("x = x ? 0 : p[i];", "p", "branches"),
        ("x = sum(p[1:2]);", "p", "'[a:b]' takes"), ("(void)h[0:1];", "h", "'[a:b]' takes"), ("x = box.items[0];", "box.items", "cannot convert"),
        ("x = self.items[i];", "self.items", "cannot convert"), ("x = get()[0];", "get()", "cannot convert"),
        ("x = (p + 1)[0];", "(p + 1)", "cannot convert"), ("x = nodes[i].value;", "nodes", "no member named"),
        ("x = ptrs[i]->value;", "ptrs", "'->value' needs"), ("x = ptrs[i].value;", "ptrs", "no member named"),
        ("one = names[i].slice(0, 1);", "names", "no member named"), ("x = (int)names[i].len;", "names", "'len' is a method"),
        ("x = one == names[i];", "names", "cannot convert"), ("one = x ? names[i] : one;", "names", "branches"),
        ("x = d[0];", "d", "cannot convert"), ("nodes[i].value = 3;", "nodes", "no member named"),
        ("nodes[i].row[0]++;", "nodes", "no member named"), ("nodes[i].set(3);", "nodes", "no member named"),
        ("x = still[i].value;", "still", "no member named"), ("x += still[i].row[0];", "still", "no member named"),
        ("x = still[i].twice();", "still", "no member named"), ("x = views[i]->value;", "views", "'->value' needs"),
        # No fix: a view, a const element, an error that stays, a pointer a macro gives, an element that is no way out.
        ("x = s[0];", None, "cannot convert"), ("char c = t[0];", None, "cannot convert"),
        ("x = t[0] == 'x';", None, "cannot convert"), ("(void)s[1:2];", None, "'[a:b]' takes"),
        ("fixed[i] += 3;", None, "'+=' takes"), ("still[i].value = 3;", None, "no member named"),
        ("still[i].value++;", None, "no member named"), ("--still[i].value;", None, "no member named"),
        ("still[i].row[0] = 3;", None, "no member named"), ("still[i].set(3);", None, "no member named"),
        ("views[i]->value = 3;", None, "'->value' needs"), ("views[i].set(3);", None, "no member named"),
        ("nodes[i].id = 3;", None, "no member named"), ("x = p[i] == p[0];", None, "'==' on"),
        ('x = names[i] == "a";', None, "'==' on"), ("x = p[i] % 1.5;", None, "'%' takes"),
        ("x = (int)owned[i].len;", None, "'len' is a method"), ("x = area(p)[0];", None, "cannot convert"),
        ("x = (int)p[i].len;", None, "'len' is a method"), ("x = a[i];", None, "cannot convert"),
        ("x = b[i];", None, "cannot convert"), ("one = p[0];", None, "cannot convert"),
        ("(void)d[0:1];", None, "'[a:b]' takes")]:
    at = code.rfind(pointer + "[") if pointer else 0
    end = at + len(pointer or "")
    meant = f"(*{pointer})" + code[end:code.index("]", end) + 1] if pointer else ""
    row(LISTS % code, fault, *([f"Write '{meant}'"] if pointer else []),
        expect={f"Write '{meant}'": code[:at] + meant + code[code.index("]", end) + 1:]})
row(LISTS % "fixed[i] = 3;", "cannot convert")

# The notes also follow an error whose fix was tried and does not solve it.
for code, notes in [("x = p[i] == p[0];", 2), ("x = p[i] % 1.5;", 1)]:
    assert check(LISTS % code, "--index")[1].count("note: 'p' is a pointer, so ") == notes, code

row("import std::list { List };\n\nT f<T>(List<T> *p) {\n    T v = p[0];\n\n    return v;\n}\n", "spec 8.4",
    "Write '(*p)[0]'")

# Not where std::list is not imported, as '(*p)[0]' then needs that.
write("lists.cove", "import std::list { List };\n\nList<int> *all() {\n    return nullptr;\n}\n")
row("import lists;\n\nint f() {\n    return lists::all()[0];\n}\n", "cannot convert")

# Braces put around the items, whose comments and line breaks stay.
BRACES = "struct Q {\n    P a;\n    P b;\n}\n\nstruct P {\n    int x;\n    int y;\n}\n\nint main() {\n" \
    "    Q q = { %s };\n\n    return q.a.x + q.b.y;\n}\n"
ITEMS = ["1, 2, /* c */ 3,\n        4", "{ 1, 2 }, /* c */ 3,\n        4", "{ 1, 2 }, /* c */ { 3,\n        4 }"]
for items, braced, left in zip(ITEMS, ITEMS[1:], (["needs braces of its own"], [])):
    found, stderr = check(BRACES % items, "--index")
    assert [title for title, _ in found[0][1]] == ["Add the braces"], stderr
    assert apply(BRACES % items, found[0][1][0][1]) == BRACES % braced, stderr
assert not check(BRACES % ITEMS[2], "--index")[0]

# A result thrown away, cast only where the call is the whole statement.
CALLS = "import std::ops;\nimport shape;\nimport area;\n\nint g() {\n    return 1;\n}\n\n(int, int) two() {\n" \
    "    return 1, 2;\n}\n\nstruct V {\n    int x;\n}\n\nimpl ops::Add for V {\n    V add(const V *b) const {\n" \
    "        return (V){ self.x + b.x };\n    }\n}\n\nvoid f(shape::P *p, int c, V a) {\n    %s\n}\n\nint main() {\n" \
    "    return 0;\n}\n"
UNUSED = "is unused; cast it"
CAST = "Cast to (void)"
for call, cast in [("g();", "(void)g();"), ("two();", "(void)two();"), ("p?.area();", "(void)p?.area();"),
                   ("(g());", "(void)(g());"), ("[[inline]] g();", "[[inline]] (void)g();"),
                   ("defer g();", "defer (void)g();"), ("if (c) { g(); }", "if (c) { (void)g(); }")]:
    row(CALLS % call, UNUSED, CAST, expect={CAST: "    " + cast + "\n"})
for call in ("c ? g() : g();", "1, g();", "for (; c > 0; g()) { c--; }", "a + a;"):
    row(CALLS % call, UNUSED)

# The same meant as an assignment to `_`, which nothing declares.
DROP = "Replace '_ =' with '(void)'"
for call, cast in [("_ = g();", "(void) g();"), ("_=two();", "(void)two();"),
                   ("if (c) { _ = (g()); }", "if (c) { (void) (g()); }")]:
    row(CALLS % call, NO % "_", DROP, expect={DROP: "    " + cast + "\n"})
row(CALLS % "_ = c;", NO % "_")

# An impl whose module only a hub imports.
HUB = "import shape { P };\nimport hub;\nimport std::string { Str };\nimport tr;\n\nint length(Str s) {\n" \
    "    return (int)s.len;\n}\n\nint main() {\n    P p = { 1 };\n    hub::O o = { 2 };\n\n" \
    "    return p.x + o.x + %s;\n}\n"
for use, owner in [("p.area()", "area"), ("P::unit().x", "area"), ("tr::Tr::m(&o)", "own"),
                   ("hub::O::tr::Tr::s()", "own"), ("p.x.twice()", "own"), ("length(o)", "own")]:
    row(HUB % use, f"is defined in an impl in module '{owner}'", f"Import '{owner}'",
        leaves=["imported but never used"])

# An impl whose module no file of the program imports.
LONE = "import shape { P };\n\nint main() {\n    P p = { 1 };\n\n    return p.x + %s;\n}\n"
for use, owner in [("p.area()", "area"), ("P::unit().x", "area"), ("P::area()", "area"), ("p.x.twice()", "own")]:
    row(LONE % use, f"is defined in an impl in module '{owner}'", f"Import '{owner}'",
        leaves=["is a method of 'P', not a static function"])
write("more.cove", SUPPORT["area.cove"])
row(LONE % "p.area()", "is defined in impls in modules 'area', 'more'", "Import 'area'", "Import 'more'")
os.remove("more.cove")
row(LONE % "P::units()", "has no static function named 'units'")

# A postponed error, which a macro's expansion settles twice, and its fix are reported once.
lines, stderr = check('import shape { P };\nimport hub;\nimport c "macros.h";\n\nint main() {\n    P p = { 1 };\n\n'
                      "    return TWICE(p.area);\n}\n", "--index")
assert [title for line, fixes in lines if "'area'" in line for title, _ in fixes] == ["Import 'area'"], stderr

# A C name another module exposes.
row("import mid;\n\nint main() {\n    return low_value();\n}\n", "'low_value' is not visible here", "Import 'low'")
PY
