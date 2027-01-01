# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The code cove check --index offers for what a declaration lacks (docs/build/editor-index.md, Fixes): the functions an
# impl leaves out, the impl a bound needs, the attribute of a function that passes a format on, the cases a switch lacks
# and a doc comment, the last two as `rewrite` lines on stdout; fixes.py says what each row requires. A build of the
# files the actions wrote code to prints no warning.

fixes <<'PY'
import os
import re
import subprocess

import gen_api
from cove_index import rows
from fixes import (
    BODY, COLOR_FILE, COVE, CREATE, CREATE_METHOD, IMPORT_COLOR, NO, NO_METHOD, STRUCT, UNESCAPED, apply,
    formatted, row, write, written)

write("color.cove", COLOR_FILE)

# The functions an impl lacks, as its trait declares them, with the names the impl's file must write for them.
TRAP = " {\n        __builtin_trap();\n    }\n"
AREA = "Add the missing functions of 'Area'"
NAME = "    int name() const {\n        return self.x;\n    }\n"
MISSING = "\n    static sum::Unit unit(size_t n, const Self *like)" + TRAP + \
    "\n    (int, sum::Unit) split<U: sum::Area>(U (*f)(int a), int k) const" + TRAP + \
    "\n    int log(const char *format, ...args) const" + TRAP
MAIN_P = "\nint main() {\n    P p = { 1 };\n\n    return p.name();\n}\n"
fixed = row("import std::types { size_t };\nimport sum;\n\n" + STRUCT + "impl sum::Area for P {\n" + NAME + "}\n" +
            MAIN_P, "is missing 'log'", AREA, expect={AREA: NAME + MISSING + "}\n"})
with open("filled.cove", "w") as out:
    out.write(fixed[AREA])
KEY = "Add the missing functions of 'Key'"
OPS = "import std::io;\nimport std::ops;\nimport std::types;\nimport std::string%s;\n\n" + STRUCT + "impl ops::Key<%s> for P {%s}\n\nint main() {\n" \
    "    return 0;\n}\n"
for listed, form, body, start in [("", "string::Str", "\n", "\n"), (" { Str }", "Str", " ", " \n"),
                                  (" { Str }", "string::Str", "", "\n"), ("", "float<4>", "\n", "\n"),
                                  ("", "io::FILE", "\n", "\n"), ("", "types::int64_t", "\n", "\n")]:
    row(OPS % (listed, form, body), "is missing 'compare_key'", KEY, expect={
        KEY: "for P {" + start + "    " + form + " key() const" + TRAP + "\n    int compare_key(const " + form +
             " *form) const" + TRAP + "}\n"}, leaves=["imported but never used"])
MONEY = "import std::ops;\n\nstruct Money {\n    long cents;\n}\n\nimpl ops::%s for Money {%s}\n\nint main() {\n    %s\n}\n"
for trait, function in [("Div<float>", "Self div(const float *other) const"), ("Sub", "Self sub(const Self *other) const"),
                        ("Eq<int>", "bool equals(const int *other) const")]:
    name = trait.partition("<")[0]
    title = f"Add the missing functions of '{name}'"
    row(MONEY % (trait, "\n", "return 0;"), "is missing '" + function.split("(")[0].split()[1] + "'", title,
        expect={title: "for Money {\n    " + function + TRAP + "}\n"})
# An operator between two types that serves one order, for the other one.
MARK = "Write [[commutative]] before 'mul'"
TIMES = "\n    /** This many. */\n    inline Self mul(const int *n) const {\n        return (Self){ self.cents * *n };\n    }\n"
row(MONEY % ("Mul<int>", TIMES, "return (int)(3 * (Money){ 2 }).cents;"), "takes them in the other order", MARK,
    expect={MARK: "*/\n    [[commutative]] inline Self mul("})
# The attribute that a function which passes its format on lacks, before what its declaration starts with.
FORWARDS = "import std::io;\n\n%s\n\nint main() {\n    return 0;\n}\n"
FORMATTED = "(const char *format, ...args) {\n%s    io::printf(format, ...args);\n%s}"
IN_IMPL = FORMATTED % ("    ", "    ")
for before, declared, after, numbers in [
        ("/** Its use. */\n", "void warn", FORMATTED % ("", ""), "1, 2"),
        ("", "[[discardable]] static void warn", FORMATTED % ("", ""), "1, 2"),
        ("struct P {\n    int x;\n}\n\nimpl P {\n    ", "void warn", IN_IMPL + "\n}", "2, 3"),
        ("struct P {\n    int x;\n}\n\ntrait Tr {\n    ", "void warn",
         "(const char *format, ...args);\n}\n\nimpl Tr for P {\n    void warn" + IN_IMPL + "\n}", "2, 3")]:
    attribute = f"[[gnu::format(printf, {numbers})]]"
    title = f"Write {attribute} before 'warn'"
    row(FORWARDS % (before + declared + after), "Cove does not check calls of 'warn'", title,
        expect={title: before + attribute + " " + declared + "("})
for form in ("int *", "const int"):
    row(OPS % ("", form, "\n"), "is missing 'compare_key'")

# An impl for a struct of this file, with what it imports.
ENUM = "enum Color { RED, BLUE }\n\n"
SHOW_P = "impl color::Show for P {\n    int show(color::Color c) const {\n        __builtin_trap();\n    }\n}\n\n"
NEEDS = "/** Its use. */\nint f(P *p) {\n    return %s;\n}\n\n" + BODY % ";"
BOUND_ERROR = "does not satisfy the bound '%s'"
IMPLEMENT = "Implement '%s' for '%s'"
SHOWN = written(IMPORT_COLOR + STRUCT + NEEDS % "color::need(p)", BOUND_ERROR % "Show", IMPLEMENT % ("Show", "P"),
                "}\n\n" + SHOW_P + "/** Its use. */\nint f(")
written(IMPORT_COLOR + STRUCT + NEEDS % "color::need_into(p)", BOUND_ERROR % "Into<long>",
        IMPLEMENT % ("Into", "P"),
        "impl color::Into<long> for P {\n    long into(const color::Box<long> *b) const {\n")
MAP = "import std::map;\n\n" + STRUCT + BODY % "map::Map<P, int> m = {};\n    m.free();"
written(MAP, BOUND_ERROR % "Hash", IMPLEMENT % ("Hash", "P"), "import std::hash;\n", "impl hash::Hash for P {\n",
        leaves=[BOUND_ERROR % "Eq"])
written(MAP, BOUND_ERROR % "Eq", IMPLEMENT % ("Eq", "P"), "import std::ops;\n", "impl ops::Eq for P {\n",
        leaves=[BOUND_ERROR % "Hash"])
written('import color;\nimport c "time.h";\n\n' + BODY % "struct tm when = {};\n    (void)color::need(&when);",
        BOUND_ERROR % "Show", IMPLEMENT % ("Show", "struct tm"), "impl color::Show for struct tm {\n")
written("trait Area {\n    int area() const;\n    static int sides(int n);\n}\n\n" + STRUCT + NEEDS % "Area::area(p)",
        "'struct P' does not implement trait 'Area'", IMPLEMENT % ("Area", "P"),
        "impl Area for P {\n    int area() const" + TRAP + "\n    static int sides(int n)" + TRAP + "}\n\n/** Its use. */")
written("trait Marker {\n}\n\nint mark<T: Marker>(const T *t) {\n    return t != nullptr;\n}\n\n" + STRUCT + NEEDS % "mark(p)",
        BOUND_ERROR % "Marker", IMPLEMENT % ("Marker", "P"), "impl Marker for P {}\n")
for text in ("color::Box<color::Q> b = {};\n    (void)color::need(&b);", "int n = 1;\n    (void)color::need(&n);"):
    row(IMPORT_COLOR + BODY % text, BOUND_ERROR % "Show")
FIELD = STRUCT.replace("x", "show") + "%s" + BODY % ";"
row("import std::map { Map };\n\nstruct M {\n    Map<P, int> m;\n}\n\n" + STRUCT.replace("x", "hash") + BODY % ";",
    BOUND_ERROR % "Hash", leaves=[BOUND_ERROR % "Eq"])
row(IMPORT_COLOR + FIELD % "int f(P *p) {\n    return color::need(p);\n}\n\n", BOUND_ERROR % "Show")  # a method and a field share no name
row("import std::map { Map };\n\n" + STRUCT.replace("x", "hash") + "int f(Map<P, int> *m) {\n    return m != nullptr;\n}\n\n" + BODY % ";",
    BOUND_ERROR % "Hash", leaves=[BOUND_ERROR % "Eq"])
row(IMPORT_COLOR + "int f<T>(const T *t) {\n    return color::need(t);\n}\n\n" + BODY % ";", "'Show'")
row(IMPORT_COLOR + ENUM + "int f(Color *c) {\n    return color::need(c);\n}\n\n" + BODY % ";", BOUND_ERROR % "Show")

# The cases a switch over an enum lacks, by the `rewrite` lines.
CASES, DOC = "Add the missing cases", "Add a doc comment"
write("kinds.h", "enum kind { KIND_A, KIND_B };\n")


def unescaped(field):
    """A field of a line, as it was before `\\`, line breaks and tabs were written with a `\\`."""
    return re.sub(r"\\[\\nt]", lambda m: UNESCAPED[m[0]], field)


def rewrites(text, wanted=CASES, name=None):
    """The edits of each `rewrite` line of `text` titled `wanted` and offered at `name`, if given."""
    write("main.cove", text)
    run = subprocess.run([COVE, "check", "--index", "--no-warn-missing-docs", "main.cove"], capture_output=True, text=True, check=True)
    assert not run.stderr, run.stderr
    found = []

    for kind, file, *line in rows(run.stdout):
        if (kind, file) == ("rewrite", "main.cove"):
            start, end, change = line
            title, *edit = map(unescaped, unescaped(change).split("\t"))
            place = text.encode()[int(start):int(end)].decode()
            assert title in (CASES, DOC), line
            assert title == DOC or place.startswith("switch ("), line

            if title == wanted and name in (None, place):
                found.append([(int(a), int(b), new) for a, b, new in zip(*[iter(edit)] * 3)])

    return found


KIND = "enum Kind {\n    ROUND,\n    FLAT = 4,\n    OLD = 4,\n    LAST,\n}\n\n"
SWITCH = "int f(%s) {\n    %s\n\n    return 0;\n}\n\nint main() {\n    return 0;\n}\n"
OF_RED = "switch (c) {\n    case RED:\n        break;\n    }"
CASE = "    case %s:\n        break;\n"
BLUE = CASE % "BLUE"
for before, parameters, switch, after in [
        ("/* é */\n" + ENUM, "Color c", OF_RED, OF_RED[:-5] + BLUE + "    }"),
        ("import color;\n\n", "color::Color c", OF_RED.replace("RED", "color::RED"),
         OF_RED.replace("RED", "color::RED")[:-5] + CASE % "color::BLUE" + "    }"),
        ("import color { Color };\n\n", "Color c", "switch (c) {\n    }",
         "switch (c) {\n" + CASE % "color::RED" + CASE % "color::BLUE" + "    }"),
        (KIND, "Kind k", "switch (k) {\n    }",
         "switch (k) {\n" + CASE % "ROUND" + CASE % "FLAT" + CASE % "LAST" + "    }"),
        (ENUM, "Color c, int n", "switch (c) { case RED: n++; }", "switch (c) { case RED: n++;\n" + BLUE + "    }"),
        ("", "", "enum Side { LEFT, RIGHT };\n    enum Side c = LEFT;\n    switch (c) {\n    case LEFT:\n        break;\n    }",
         CASE % "LEFT" + CASE % "RIGHT" + "    }"),
        (ENUM, "Color c, int n", "switch (c) {\n    case RED:\n        switch (n) {\n        case 1:\n            break;\n        }\n    }",
         "            break;\n        }\n" + BLUE + "    }")]:
    text = before + SWITCH % (parameters, switch)
    text = text if "{ case" in text else formatted(text)
    edits, = rewrites(text)
    fixed = apply(text, edits)
    assert after in fixed and not rewrites(fixed), fixed
    assert "{ case" in text or formatted(fixed) == fixed, fixed

# No case is missing, or Cove cannot tell which, or an added one would name a local or jump past a `defer`.
for before, parameters, switch in [
        (ENUM, "Color c", OF_RED[:-5] + BLUE + "    }"),
        (KIND, "Kind k", "switch (k) {\n" + CASE % "ROUND" + CASE % "OLD" + CASE % "LAST" + "    }"),
        (ENUM, "Color c", "switch (c) {\n    case RED:\n    default:\n        break;\n    }"),
        (ENUM, "int c", "switch (c) {\n    case 0:\n        break;\n    }"),
        ('import c "kinds.h";\n\n', "enum kind c", "switch (c) {\n    case KIND_A:\n        break;\n    }"),
        (ENUM, "Color c", "switch (c) {\n    case (Color)1:\n        break;\n    }"),
        (ENUM, "Color c, int BLUE", OF_RED),
        (ENUM, "Color c", "enum { BLUE = 7 };\n    " + OF_RED),
        (ENUM, "Color c", OF_RED[:-5] + "#ifdef OTHER\n" + BLUE + "#endif\n    }"),
        (ENUM + "void g() {\n}\n\n", "Color c", "switch (c) {\n    case RED:\n        g();\n        defer g();\n    }")]:
    assert not rewrites(before + SWITCH % (parameters, switch)), switch


def layout(parameters=(), returns=(), indent="", types=()):
    """The doc comment of a declaration, without its texts (docs/conventions.md, A function's doc comment)."""
    lines = ["/**", " *"]

    for label, items in (("Type parameters:", types), ("Parameters:", parameters), ("Returns:", returns)):
        lines += [" *", " * " + label, *(f" * - `{item}`:" for item in items)] if items else []

    return "".join(indent + line + "\n" for line in [*lines, " */"])


# The doc comment a declaration lacks: `before`, then the comment at the start of the line `declared` begins, for its
# name `wanted`; it leaves no diagnostic, no second offer and nothing for cove fmt to change.
PAIR = "struct Pair<A, B> {\n    A a;\n    B b;\n}\n\n"
IMPORT_STR = "import std::string { Str };\n\n"
SPLIT = "[[nodiscard]] static inline const unsigned\n    long *wanted(const long /* c */ *p, int xs[3], int (*fn)(int q)) {\n" \
    "    return *p + xs[0] + fn(1) > 0 ? nullptr : nullptr;\n}\n"
MAIN = "\nint main() {\n    return 0;\n}\n"
RETURNS = " {\n    __builtin_trap();\n}\n"
for before, declared, comment in [
        ("", "int wanted(int a)" + RETURNS, layout(["a"], ["int"])),
        ("", "static const int wanted()" + RETURNS, layout(returns=["const int"])),
        ("", "int const *const wanted()" + RETURNS, layout(returns=["int const *const"])),
        ("", "void wanted()" + RETURNS, layout()),
        ("", "void wanted(void);\n", layout()),
        ("", SPLIT, layout(["p", "xs", "fn"], ["const unsigned long *"])),
        (IMPORT_STR, "(int, const Str *) wanted(const Str *s)" + RETURNS, layout(["s"], ["int", "const Str *"])),
        (PAIR, "(Pair<int, Pair<int, long>>, bool, int *) wanted()" + RETURNS,
         layout(returns=["Pair<int, Pair<int, long>>", "bool", "int *"])),
        (PAIR, "Pair<int, long> wanted()" + RETURNS, layout(returns=["Pair<int, long>"])),
        ("", "int wanted(const char *format, ...args)" + RETURNS, layout(["format", "...args"], ["int"])),
        ("", "int wanted(const char *format, ...);\n", layout(["format", "..."], ["int"])),
        ("", "T *wanted<T>(T *each, int n = 1)" + RETURNS, layout(["each", "n"], ["T *"], types=["T"])),
        ("struct Box<T> {\n    T v;\n}\n\nimpl<T> Box<T> {\n", "    const T *wanted(size_t n) const {\n        return n > 0 ? &self.v : nullptr;\n    }\n}\n",
         layout(["n"], ["const T *"], "    ")),
        ("trait Tr {\n", "    int wanted(int a) const;\n}\n", layout(["a"], ["int"], "    ")),
        ("", "trait wanted {\n    int m(int a) const;\n}\n", layout()),
        ("", "struct wanted {\n    int a;\n}\n", layout()),
        ("", "struct wanted<T, U> {\n    T a;\n    U b;\n}\n", layout(types=["T", "U"])),
        ("", "trait wanted<T> {\n    T m(int a) const;\n}\n", layout(types=["T"])),
        ("", "union wanted {\n    int a;\n    float b;\n}\n", layout()),
        ("", "enum wanted {\n    ONE,\n}\n", layout()),
        ("", "typedef struct {\n    int a;\n} wanted;\n", layout()),
        ("", "int wanted[3] = {};\n", layout()),
        ("", "constexpr int wanted = 3;\n", layout()),
        ("/* é */\nint other;    // Its note.\n", "int wanted();\n", layout(returns=["int"])),
        ("/** Not directly above. */\n\n", "int wanted();\n", layout(returns=["int"]))]:
    text = ("import std::types;\n\n" if "size_t" in declared else "") + before + declared + MAIN
    (edits, ), fixed = rewrites(text, DOC, "wanted"), text.replace(declared, comment + declared)
    assert apply(text, edits) == fixed, apply(text, edits)
    assert not rewrites(fixed, DOC, "wanted") and formatted(fixed) == fixed, fixed

# None where the comment has no such layout, where one stands, or where it could not stand alone.
for text in ["int wanted(int);\n", "int wanted(int a, char *);\n", "int (*wanted(int a))(int b);\n", "int (*wanted(int a))[3];\n",
             "typedef int (*wanted)(int a);\n", "typedef int wanted(int a);\n", "int (*wanted[2])(int a);\n",
             "struct S {\n    int wanted;\n}\n", "enum E {\n    wanted,\n}\n", "int a; int wanted;\n", "struct wanted;\n",
             "/** Its use. */\nint wanted(int a);\n", "// Its use.\nint wanted(int a);\n", "int wanted(int a); // Its use.\n",
             "int wanted(int a) { // Its use.\n    return a;\n}\n",
             "trait Tr {\n    int wanted() const;\n}\n\nstruct S {\n    int a;\n}\n\nimpl Tr for S {\n    int wanted() const {\n"
             "        return self.a;\n    }\n}\n"]:
    offered = rewrites(text + MAIN, DOC, "wanted")
    assert len(offered) == text.startswith("trait"), text  # the trait's own function has no comment

os.makedirs("tested/source")
write("tested/cove.project", '[project]\nname = "tested"\n')
write("tested/source/a_test.cove", "import std::bench;\nimport std::test;\n\n[[test]] void adds() {\n    test::check(true);\n}\n\n"
      "[[bench]] void runs(bench::Bench *b) {\n    b.run(1);\n}\n\nstatic int helps() {\n    return 1;\n}\n")
run = subprocess.run([COVE, "check", "--tests", "--index", "--no-warn-missing-docs"], capture_output=True, text=True, cwd="tested")
# Its helper alone has a line, and std, outside the source root, none.
offered = [line[1] for line in rows(run.stdout) if line[0] == "rewrite"]
assert offered == ["source/a_test.cove"], (offered, run.stderr)

# A function's warning has the edits as its fix, which its `rewrite` line then does not repeat; a
# type keeps its `rewrite` line, a function whose layout cannot be written warns without a fix, and a test has neither.
write("tested/source/b_test.cove", "struct Kept {\n    int a;\n}\n\nint unnamed(int);\n")
run = subprocess.run([COVE, "check", "--tests", "--index"], capture_output=True, text=True, cwd="tested")
said = [line for line in run.stderr.splitlines() if "warning: " in line or line.startswith("fix\t")]
at = open("tested/source/a_test.cove").read().index("static int helps")
warned = [line.split("warning: ")[1] for line in said if "warning: " in line]
assert sorted(warned) == [f"'{name}' has no doc comment (warn_missing_docs)" for name in ("helps", "unnamed")], said
fixed, = (unescaped(line) for line in said if line.startswith("fix\t"))
assert fixed == f"fix\t{DOC}\t{at}\t{at}\t" + layout(returns=["int"]), fixed
assert said.index(next(line for line in said if "'helps'" in line)) + 1 == said.index(
    next(line for line in said if line.startswith("fix\t"))), said
offered = [line[1] for line in rows(run.stdout) if line[0] == "rewrite"]
assert offered == ["source/b_test.cove"], offered

# The layout is the one the API reference's generator checks, once it has its texts and a cost.
lines = [line[2:].strip() for line in layout(["s", "...args"], ["int", "const Str *"], types=["T"]).splitlines()[1:-1]]
filled = ["What it does.", *(line + " a value" if line.startswith("- ") else line for line in lines[1:]), "", "Cost:", "A load."]
assert not gen_api.layout_faults("\n".join(filled), ["s", "...args"], ["int", "const Str *"], False, ["T"])

# A file that each action wrote to, which is built below.
WHOLE = IMPORT_COLOR + STRUCT + "enum Way { UP, DOWN }\n\nint f(P *p, Way way) {\n    switch (way) {\n    case UP:\n" \
    "        break;\n    }\n\n    return color::need(p);\n}\n\nint main() {\n    P p = { 1 };\n    helper(&p);\n    p.grow(2);\n\n" \
    "    return f(&p, DOWN);\n}\n"
ERRORS = [(NO % "helper", CREATE % "helper"), (NO_METHOD % "grow", CREATE_METHOD % "grow"),
          (BOUND_ERROR % "Show", IMPLEMENT % ("Show", "P"))]
for count, (message, title) in enumerate(ERRORS):
    WHOLE = written(WHOLE, message, title, leaves=[later for later, _ in ERRORS[count + 1:]])
edits, = rewrites(WHOLE)
write("written.cove", apply(WHOLE, edits))
PY

(cd fixes && "$COVE" build filled.cove -o filled 2>filled.txt && [ ! -s filled.txt ] &&
    "$COVE" build written.cove -o written --cflag -Wall --cflag -Werror)
