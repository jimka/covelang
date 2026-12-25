# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# A misspelled name (docs/build/editor-index.md, Fixes): the names one letter away that the same lookup finds, as fixes
# and in a note, and none where none is near or right in its place; fixes.py says what each row requires.

fixes <<'PY'
from fixes import BODY, CREATE, CREATE_METHOD, FROM, IO_IMPORT, NO, NO_TYPE, STRUCT, TIME, check, row


def spelled(text, message, *names, place=None, others=(), create=(), leaves=()):
    """
    Check one misspelled name, as row does.

    Args:
        text: the file.
        message: a part of the error's line.
        names: the names suggested, in order; none for no suggestion.
        place: the note's line and column, where they are not the error's.
        others: the titles of the fixes before those that change the name.
        create: the titles of those after them.
        leaves: parts of the lines of other diagnostics the fixed file may have.
    """
    found, stderr = check(text, "--index")
    row(text, message, *others, *(f"Change to '{name}'" for name in names), *create, leaves=leaves, checked=(found, stderr))
    line = [line for line, _ in found if message in line][-1]
    at = place or ":".join(line.split(":")[1:3])
    expected = [f"main.cove:{at}: note: did you mean {' or '.join(map(repr, names))}?"] if names else []
    assert [each for each in stderr.splitlines() if "did you mean" in each] == expected, stderr


# A misspelled name: the names one letter away that the same lookup finds.
SPELLING = {
    "statics.cove": "static int hidden() {\n    return 1;\n}\n\nint shown() {\n    return hidden() + _inner();\n}\n\nint _inner() {\n    return 1;\n}\n",
    "places.cove": "int line = 3;\n\nint point() {\n    return 1;\n}\n\nint shapes() {\n    return 1;\n}\n\n"
                   "struct Point {\n    int x;\n}\n\nimpl Point {\n    static int make() {\n        return 1;\n    }\n}\n\n"
                   "trait Shape {\n    int area() const;\n}\n\nint apply(int x) {\n    return x;\n}\n\n"
                   "int (*handler)(int) = apply;\n",
    "late.cove": "typedef int (*Callback)(int x);\n\nint apply(int x) {\n    return x;\n}\n\nCallback handler = apply;\n",
    "times.cove": 'import c "time.h";\n\nint now() {\n    return (int)time(nullptr);\n}\n',
}
for name, content in SPELLING.items():
    with open(name, "w") as out:
        out.write(content)
LIST_IMPORT = "import std::list { List };\n\n"
NO_MEMBER = "'struct %s' has no member named '%s'"
NO_DECLARATION = "module 'std::io' has no declaration named 'prinft'"
WIDE = "struct P {\n    int width;\n}\n\n"
POINT = "struct Point {\n    int x;\n}\n\nimpl %s {\n    static Point make(int x) {\n        return (Point){ x };\n    }\n}\n\n"
SHAPE = "trait Shape {\n    int area() const;\n}\n\n" + STRUCT + \
    "impl %s for P {\n    int %s() const {\n        return self.x;\n    }\n}\n\n"
SHAPED = SHAPE % ("Shape", "area")
ONE_X = "P p = { 1 };\n\n    return %s;"
XS = LIST_IMPORT + BODY % "List<int> xs = {};\n    defer xs.free();\n    %s"
USE_LIST = LIST_IMPORT + "void f(List<int> *p) {\n    %s\n}\n\n" + BODY % ";"
PLACES = "import places;\n\n"
IMPL_FOR = PLACES + STRUCT + "impl places::%s for P {\n    int area() const {\n        return self.x;\n    }\n}\n\n" + BODY % ";"
IMPL_ON = PLACES + "impl places::%s {\n    static int zero() {\n        return 0;\n    }\n}\n\n" + BODY % ";"
BOUND = PLACES + "int size<T: places::%s>(const T *x) {\n    return x.area();\n}\n\n" + BODY % ";"
NODES = "struct Node {\n    int x;\n}\n\n" + BODY % "Node nodes[2] = {};\n    %s"
APPLY = "int apply(int x) {\n    return x;\n}\n\n"
CALLBACK = "typedef int (*Callback)(int x);\n\n"
NO_PLACE = "module 'places' has no declaration named '%s'"
COLOR = "enum Color { RED_COLOR };\n\n"
SCALE = "int f(int factor, int shift = 1) {\n    return factor + shift;\n}\n\n"

for text, message, name, options in [
        (IO_IMPORT + BODY % '(void)io::prinft("a");', NO_DECLARATION, "printf", {}),
        ("import std::io { prinft };\n\n" + BODY % '(void)printf("a");', NO_DECLARATION, "printf", {}),
        (IO_IMPORT + BODY % '(void)ioo::printf("a");', "unknown module 'ioo' in 'ioo::printf'; is it imported?", "io", {}),
        ((POINT % "Point").replace("Point", "Pint") + BODY % "return Pnit::make(1).x;",
         "unknown module 'Pnit' in 'Pnit::make'; is it imported?", "Pint", {}),
        (BODY % "int count = 1;\n\n    return cuont;", NO % "cuont", "count", {}),
        ("int total(int count) {\n    return count;\n}\n\n" + BODY % "return totl(1);", NO % "totl", "total",
         {"create": [CREATE % "totl"]}),
        (COLOR + BODY % "return RED_COLR;", NO % "RED_COLR", "RED_COLOR", {}),
        ("T twice<T>(T xvalue) {\n    return xvlaue;\n}\n\n" + BODY % "return twice<int>(0);", NO % "xvlaue", "xvalue",
         {}),
        ("int *f() {\n    return nulptr;\n}\n\n" + BODY % "(void)f();", NO % "nulptr", "nullptr", {}),
        (LIST_IMPORT + BODY % "Lisst<int> xs = {};\n    xs.free();", NO_TYPE % "Lisst", "List", {}),
        ("flaot f = 1;\n\n" + BODY % "return (int)f;", NO_TYPE % "flaot", "float", {}),
        (TIME + BODY % "return (int)clokc();", NO % "clokc", "clock", {}),
        (TIME + BODY % "struct tm t = {};\n\n    return t.tm_yera;", NO_MEMBER % ("tm", "tm_yera"), "tm_year", {}),
        (XS % "(void)xs.psh(1);", NO_MEMBER % ("List<int>", "psh"), "push", {}),
        (USE_LIST % "(void)p.psh(1);", NO_MEMBER % ("List<int>", "psh"), "push", {}),
        (USE_LIST % "(void)p?.psh(1);", NO_MEMBER % ("List<int>", "psh"), "push", {}),
        (WIDE + BODY % (ONE_X % "p.widht"), NO_MEMBER % ("P", "widht"), "width", {}),
        (WIDE + "struct Q {\n    compose P base;\n}\n\n" + BODY % "Q q = {};\n\n    return q.widht;",
         NO_MEMBER % ("Q", "widht"), "width", {}),
        (WIDE + BODY % "P p = { .widht = 1 };\n\n    return p.width;", NO_MEMBER % ("P", "widht"), "width", {}),
        ("import own;\n\n" + BODY % "int x = 1;\n\n    return x.twcie();", "'int' has no method named 'twcie' (spec 3.8)",
         "twice", {}),
        (POINT % "Point" + BODY % "return Point::mkae(1).x;", "'Point' has no static function named 'mkae'", "make",
         {"place": "12:19"}),
        ("int f(int factor = 1) {\n    return factor;\n}\n\n" + BODY % "return f(.facotr = 3);",
         "'f' has no parameter 'facotr' (spec 7.16)", "factor", {}),
        (SHAPE % ("Shpe", "area") + BODY % (ONE_X % "p.area()"), "unknown trait 'Shpe'", "Shape", {}),
        (POINT % "Pont" + BODY % "return Point::make(1).x;", "unknown struct 'Pont' in impl; ", "Point", {}),
        (SHAPED + BODY % (ONE_X % "Shape::aera(&p)"), "trait 'Shape' has no function named 'aera'", "area",
         {"place": "18:19"}),
        (SHAPED + "int size<T: Shape>(const T *x) {\n    return x.aera();\n}\n\n" + BODY % (ONE_X % "size(&p)"),
         "'T' has no method 'aera': no bound of type parameter 'T' declares it (spec 8.7)", "area", {}),
        (SHAPE % ("Shape", "aera") + BODY % ";", "'aera' is not a function of trait 'Shape' (spec 3.3)",
         "area", {}),
        ("import std::list;\n\n" + BODY % "list::Lsit<int> xs = {};\n    xs.free();",
         "module 'std::list' has no declaration named 'Lsit'", "List", {}),
        ("import std::list { Lsit };\n\n" + BODY % "list::List<int> xs = {};\n    xs.free();",
         "module 'std::list' has no declaration named 'Lsit'", "List", {"leaves": ["never used"]}),
        ("struct Hook {\n    int (*call)(int x);\n}\n\nint run(Hook *hook) {\n    return hook.clal(1);\n}\n\n" + BODY % ";",
         NO_MEMBER % ("Hook", "clal"), "call", {"create": [CREATE_METHOD % "clal"]}),
        # In each place, what can stand there.
        (PLACES + BODY % "return places::poit();", NO_PLACE % "poit", "point", {}),
        (PLACES + BODY % "return places::handlr(1);", NO_PLACE % "handlr", "handler", {}),
        (PLACES + BODY % "return places::lines;", NO_PLACE % "lines", "line", {}),
        (PLACES + BODY % "return places::Pont::make();", NO_PLACE % "Pont", "Point", {}),
        (IMPL_ON % "Pont", NO_PLACE % "Pont", "Point", {}),
        (IMPL_FOR % "Shpe", NO_PLACE % "Shpe", "Shape", {}),
        (BOUND % "Shpe", NO_PLACE % "Shpe", "Shape", {}),
        ("static int base = 1;\nstatic int limit = bsae + 1;\n\n" + BODY % "return limit;", NO % "bsae", "base", {}),
        ("struct Node {\n    int x;\n}\n\n" + BODY % "return (int)sizeof(Ndoe);", NO % "Ndoe", "Node", {}),
        # The type of a pointer declaration, of which nothing else is reported.
        *((NODES % line, NO_TYPE % "Ndoe", "Node", {}) for line in (
            "Ndoe *node = nodes;\n\n    return node->x;", "Ndoe *node;\n    node = nodes;\n\n    return node->x;",
            "Ndoe *node[2] = {};\n\n    return node[0]->x;", "const Ndoe *node = nodes;\n\n    return node->x;",
            "static Ndoe *node = nullptr;\n\n    return node->x;",
            "for (Ndoe *node = nodes; node != nullptr; node = nullptr) {\n    }",
            "Ndoe *(*node)(int) = nullptr;\n\n    return node(1)->x;")),
        # A name without its `;` before a line that starts with a declared name.
        (BODY % "int total = 0;\n    tota\n    total = 3;\n\n    return total;", NO % "tota", "total",
         {"leaves": ["expected ';' after expression, found 'total'"]}),
        (PLACES + BODY % "int pont = 1;\n    places::Pont *point = nullptr;\n\n    return point->x + pont;",
         NO_PLACE % "Pont", "Point", {}),
        (BODY % "int count = 1;\n    int size = 2;\n    cuont * size;", NO % "cuont", "count", {}),
        (CALLBACK + "int run(Callback handler) {\n    return hander(1);\n}\n\n" + BODY % ";", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        ("import late;\n\n" + BODY % "return late::handlr(1);", "module 'late' has no declaration named 'handlr'", "handler", {}),
        (APPLY + BODY % "auto handler = apply;\n\n    return hander(1);", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        (APPLY + "static auto handler = apply;\n\n" + BODY % "return hander(1);", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        ("typedef int Fn(int x);\n\nint run(Fn *handler) {\n    return hander(1);\n}\n\n" + BODY % ";", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        ("int run(int handler(int x)) {\n    return hander(1);\n}\n\n" + BODY % ";", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        ('import c "stdlib.h";\n\n' + STRUCT + BODY % "P *node = (P *)malloc(sizeof(*ndoe));\n    free(node);", NO % "ndoe",
         "node", {}),
        ("int run(int (*handler)(int x)) {\n    return hander(1);\n}\n\n" + BODY % ";", NO % "hander", "handler",
         {"create": [CREATE % "hander"]}),
        # Beside a module that declares the written name.
        (BODY % "int state = 1;\n\n    return stat;", NO % "stat", "state",
         {"others": [FROM % ("stat", "std::posix::stat")]})]:
    spelled(text, message, name, **options)

SWAPS = "#define TWICE(x) ((x) + (x))\n"
with open("twice.h", "w") as out:
    out.write(SWAPS)
TWICE = 'import c "twice.h";\n\n'
spelled(TWICE + BODY % "int count = 1;\n\n    return TWICE(cuont);", NO % "cuont", "count")
spelled(TWICE + WIDE + BODY % (ONE_X % "TWICE(p.widht)"), NO_MEMBER % ("P", "widht"), "width")
spelled(BODY % "int rowa = 1;\n    int rowb = 2;\n\n    return rowa + rowb + rowc;", NO % "rowc", "rowa", "rowb")

# No suggestion: no name is near or right in its place, or more than three are.
for text, message, options in [
        (BODY % "int i = 1;\n    i = j;", NO % "j", {}),
        (BODY % "int row1 = 1;\n\n    return row1 + row2;", NO % "row2", {}),
        ("enum { abcx, abcy, abcz, abcw };\n\n" + BODY % "return abc;", NO % "abc", {}),
        (XS % "return (int)xs.lenght;", NO_MEMBER % ("List<int>", "lenght"), {}),
        (BODY % "{\n        int inner = 1;\n        (void)inner;\n    }\n\n    return inenr;", NO % "inenr", {}),
        ("struct Shape {\n    int x;\n}\n\n" + BODY % "return Shap;", NO % "Shap", {}),
        ("import statics;\n\n" + BODY % "return statics::hiden();", "module 'statics' has no declaration named 'hiden'", {}),
        ("import statics;\n\n" + BODY % "return sttaics::hidden();", "unknown module 'sttaics'", {}),
        (BODY % "int count = cuont;\n\n    return count;", NO % "cuont", {}),
        # A name internal to its library, a value that cannot be called, and the program's own main.
        (XS % "return (int)xs.cap;", NO_MEMBER % ("List<int>", "cap"), {}),
        ("import std::string { String };\n\n" + BODY % "String s = {};\n    defer s.free();\n    (void)s.bytes();",
         NO_MEMBER % ("String", "bytes"), {}),
        ("import statics;\n\n" + BODY % "return statics::inner();", "module 'statics' has no declaration named 'inner'", {}),
        (BODY % "int line = 1;\n\n    return line + lines(3);", NO % "lines", {}),
        ("static int line = 1;\n\n" + BODY % "return line + lines(3);", NO % "lines", {}),
        (TWICE + BODY % "int line = 1;\n\n    return line + TWICE(lines(3));", NO % "lines", {}),
        (TWICE + BODY % "return TWIC;", NO % "TWIC", {}),
        (WIDE + BODY % (ONE_X % "p.widht()"), NO_MEMBER % ("P", "widht"), {"create": [CREATE_METHOD % "widht"]}),
        (BODY % "return min(1, 2);", NO % "min", {"create": [CREATE % "min"]}),
        # A parameter that already has an argument, by position or by name.
        (SCALE + BODY % "return f(1, .facotr = 3);", "'f' has no parameter 'facotr' (spec 7.16)", {}),
        (SCALE + BODY % "return f(.facotr = 3, .factor = 1);", "'f' has no parameter 'facotr' (spec 7.16)", {}),
        # A variable in its own initializer, and a name that a local hides.
        ("static int limit = limt + 1;\n\n" + BODY % "return limit;", NO % "limt", {}),
        ("static int count = 1;\n\n" + BODY % "int count = cuont + 1;\n\n    return count;", NO % "cuont", {}),
        ("static int total() {\n    return 1;\n}\n\n" + BODY % "int total = totl();\n\n    return total;", NO % "totl",
         {"create": [CREATE % "totl"]}),
        # A type inside the operand of `sizeof`, which only a value can be a part of.
        ("struct node {\n    int y;\n}\n\n" + BODY % "return (int)sizeof(*nod);", NO % "nod", {}),
        # `m::name` in a place where the near name cannot stand.
        (PLACES + BODY % "return places::lines(3);", NO_PLACE % "lines", {}),
        (PLACES + BODY % "return places::pointt::make();", NO_PLACE % "pointt", {}),
        (IMPL_ON % "pointt", NO_PLACE % "pointt", {}),
        (IMPL_FOR % "shapess", NO_PLACE % "shapess", {}),
        (BOUND % "shapess", NO_PLACE % "shapess", {}),
        ("import std::error;\n\n" + BODY % '(void)error::error("a");', "module 'std::error' has no declaration named 'error'", {}),
        ("import std::string;\n\n" + BODY % '(void)string::str("a");', "module 'std::string' has no declaration named 'str'", {}),
        ("import std::hash;\n\n" + BODY % "return (int)hash::hash(1);", "module 'std::hash' has no declaration named 'hash'",
         {}),
        ("import statics;\n\n" + BODY % "statics::shwn x = 1;", "module 'statics' has no declaration named 'shwn'", {}),
        (BODY % '(void)prinft("a");', NO % "prinft", {})]:
    spelled(text, message, **options)

assert "did you mean" not in check("import std::string;\n\n" + BODY % '(void)String::from("a");', "--index")[1]
stderr = check("import shape { P };\nimport hub;\n\n" + BODY % (ONE_X % "p.area()"), "--index")[1]
assert "'area'" in stderr and "did you mean" not in stderr, stderr
PY
