# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The fixes of cove check --index (docs/build/editor-index.md, Fixes) that create a function or method that is called and
# declared nowhere; fixes.py says what each row requires.

fixes <<'PY'
import subprocess

from cove_index import rows
from fixes import (
    BODY, COLOR_FILE, COVE, CREATE, CREATE_METHOD, IMPORT_COLOR, NO, NO_METHOD, STRUCT, TIME, check, row,
    write, written)

write("color.cove", COLOR_FILE)

# A function that is called and declared nowhere, above the comment on the one around the call.
CALLER = STRUCT + "void g(double d) {\n    (void)d;\n}\n\n/** Its use. */\n" \
    "int f(P *p, const P *q, int *a, int n, void (*done)(int)) {\n    %s\n\n    return n;\n}\n\n" + BODY % ";"
CREATED = "}\n\nstatic %s {\n    __builtin_trap();\n}\n\n/** Its use. */\nint f("
for call, name, function in [
        ('int sum = area(p, q, 1, "x", a);\n    n = sum;', "area",
         "int area(P *p, const P *q, int value, const char *value2, int *a)"),
        ("helper(*p, 1.5f, p.x);", "helper", "void helper(P value, float value2, int x)"),
        ("five();", "five", "void five()"),
        ("g(ratio(n));", "ratio", "double ratio(int n)"),
        ("if (test(n)) {\n        n = 1;\n    }", "test", "bool test(int n)"),
        ("while (!done_with(n)) {\n        n++;\n    }", "done_with", "bool done_with(int n)"),
        ("for (; more(n); n++) {\n    }", "more", "bool more(int n)"),
        ("helper(&q.x);", "helper", "void helper(const int *value)"),
        ("n = count_of(p);", "count_of", "int count_of(P *p)"),
        ("P z = P_of(n);\n    n = z.x;", "P_of", "P P_of(int n)"),
        ("P *z = find(&n, a);\n    n = z.x;", "find", "P *find(int *value, int *a)"),
        ("helper(done);", "helper", "void helper(void (*done)(int))"),
        ("int i, P z = both(n);\n    n = i + z.x;", "both", "(int, P) both(int n)"),
        ("for (int i = first(n); i < n; i++) {\n    }", "first", "int first(int n)")]:
    written(CALLER % call, NO % name, CREATE % name, CREATED % function, leaves=["destructuring"])
written("enum Kind { ROUND, FLAT }\n\n/** Its name. */\nstatic inline const char *kind_name(Kind k) {\n"
        "    return look_up(k, ROUND);\n}\n\n" + BODY % "(void)kind_name(FLAT);", NO % "look_up", CREATE % "look_up",
        "}\n\nstatic const char *look_up(Kind k, Kind value) {\n", "\n\n/** Its name. */")
TEXTS = "import std::error { Error };\nimport std::list { List };\nimport std::string { Str };\n" \
    "import std::types { size_t };\n\nstruct S {\n    List<Str> xs;\n}\n\nint f(S *s, Str text) {\n    %s\n\n    return 0;\n}\n\n" + \
    BODY % ";"
written(TEXTS % "size_t n = total(s.xs.len(), text);\n    (void)n;", NO % "total", CREATE % "total",
        "static size_t total(unsigned long len, Str text) {\n", leaves=["never used"])
written(TEXTS % 'int n, Error e = read_all("x");\n    (void)n;\n    (void)e;', NO % "read_all", CREATE % "read_all",
        "static (int, Error) read_all(const char *value) {\n", leaves=["never used", "destructuring"])

written("struct node {\n    int value;\n    node *next;\n}\n\nint count(node *node) {\n    return walk(node, node.next);\n}\n\n" + BODY % ";",
        NO % "walk", CREATE % "walk", "static int walk(node *node2, node *next) {\n")

# One that code of another module gets a copy of cannot be static (spec 7.5, 8.4).
written("T same<T>(T x, int n) {\n    helper(n);\n\n    return x;\n}\n\n" + BODY % "return same(1, 2);", NO % "helper",
        CREATE % "helper", "void helper(int n) {\n")
assert "static" not in row("T same<T>(T x) {\n    helper();\n\n    return x;\n}\n\n" + BODY % "return same(1);",
                           NO % "helper", CREATE % "helper")[CREATE % "helper"]

# A method, at the end of the first impl of the struct in this file, or in one of its own.
METHOD = "    %s {\n        __builtin_trap();\n    }\n}\n\n"
for call, name, method in [("p.grow(2);", "grow", "void grow(int value)"), ("n = q.size();", "size", "int size() const")]:
    written(CALLER % call, NO_METHOD % name, CREATE_METHOD % name,
            "}\n\nimpl P {\n" + METHOD % method + "/** Its use. */")
    HAS_IMPL = "impl P {\n    int one() const {\n        return self.x;\n    }\n"
    written((CALLER % call).replace("void g(", HAS_IMPL + "}\n\nvoid g(", 1), NO_METHOD % name, CREATE_METHOD % name,
            HAS_IMPL + "\n" + METHOD % method + "void g(")
written("trait Area {\n    int area() const;\n}\n\n" + STRUCT + "impl Area for P {\n    int area() const {\n"
        "        return self.helper(self.x);\n    }\n}\n\n" + BODY % ";", NO_METHOD % "helper", CREATE_METHOD % "helper",
        "}\n\nimpl P {\n" + METHOD % "int helper(int x) const" + "impl Area for P {")

# None, where the call does not tell the types, where it names what cannot be created, or where C would declare it.
for call, message in [
        ("auto k = what(1);\n    (void)k;", NO % "what"), ("n = last(n) + 1;", NO % "last"), ("(void)drop(1);", NO % "drop"),
        ("helper(nullptr);", NO % "helper"), ("helper(__func__);", NO % "helper"), ("helper(.a = 1);", NO % "helper"),
        ("helper<int>(n);", NO % "helper"), ("int (*fp)(int) = cb;\n    (void)fp;", NO % "cb"),
        ("int m[2][3] = {};\n    helper(m);", NO % "helper"), ('n = strlen("a");', NO % "strlen"),
        ("a__b(1);", NO % "a__b"), ("p->grow(1);", "'->'"), ("p?.grow(1);", NO_METHOD % "grow"),
        ("n, p.x = both(n);", NO % "both"), ("static bool seen = saw(1);\n    (void)seen;", NO % "saw"),
        ("constexpr int size = room(1);\n    (void)size;", NO % "room")]:
    titles = [title for line, each in check(CALLER % call, "--index")[0] if message in line for title, _ in each]
    assert not [title for title in titles if title.startswith("Create")], (call, titles)

# `Self` and a type the function declares, written as the type they are; a function pointer over one gets no fix.
OTHER = "struct A {\n    int a;\n}\n\n" + STRUCT + "impl A {\n    void f(P *p, %s) const {\n        %s\n        (void)self;\n    }\n}\n\n" + \
    BODY % ";"
written(OTHER % ("const Self *other", "p.take(other);"), NO_METHOD % "take", CREATE_METHOD % "take", "void take(const A *other) {\n")
written(OTHER % ("Self other", "same(self, other);"), NO % "same", CREATE % "same", "static void same(const A *value, A other) {\n")
row(OTHER % ("void (*back)(const Self *a)", "p.x = 1;\n        helper(back);"), NO % "helper")
written("import std::list { List };\n\n" + STRUCT + BODY % "typedef P R;\n    List<R> rs = {};\n    defer rs.free();\n    helper(&rs, rs);",
        NO % "helper", CREATE % "helper", "static void helper(List<P> *value, List<P> rs) {\n")

# A method is const where its object is a part of a const one.
PARTS = STRUCT + "struct Line {\n    P from;\n    P ends[2];\n}\n\nimpl Line {\n    int m(P *p) const {\n        return %s;\n    }\n}\n\n" + \
    BODY % ";"
for call, quals in [("self.from.dist()", " const"), ("self.ends[1].dist()", " const"), ("p.dist()", ""),
                    ("(&self.from).dist()", " const"), ("0;\n        auto o = &self.from;\n        return o.dist()", " const")]:
    written(PARTS % call, NO_METHOD % "dist", CREATE_METHOD % "dist", "int dist()" + quals + " {\n")
for call, parameter in [("auto w = self.ends;\n        helper(w)", "const P *w"), ("helper(self.ends[0:1])", "Slice<const P> value")]:
    written("import std::slice { Slice };\n\n" + PARTS % ("0;\n        " + call), NO % "helper", CREATE % "helper",
            "static void helper(" + parameter + ") {\n")

# What `constexpr` and `const auto` make const, also through a variable, and a string literal, which C does not.
CONSTANTS = STRUCT + "constexpr int PRIMES[] = { 2, 3 };\nconstexpr P ORIGIN = { 1 };\n\nint f(P p) {\n    const auto q = p;\n" \
    "    %s\n\n    return q.x + PRIMES[0] + ORIGIN.x;\n}\n\n" + BODY % ";"
written(CONSTANTS % "helper(PRIMES, &ORIGIN, &q);", NO % "helper", CREATE % "helper",
        "static void helper(const int *value, const P *value2, const P *value3) {\n")
written(CONSTANTS % "auto v = PRIMES;\n    helper(v);", NO % "helper", CREATE % "helper", "static void helper(const int *v) {\n")
written(CONSTANTS % 'helper("abc", "abc" + 1, q.x ? "x" : "y", "abc" == nullptr);', NO % "helper", CREATE % "helper",
        "static void helper(const char *value, const char *value2, const char *value3, int value4) {\n")
for call in ("ORIGIN.size();", "q.size();"):
    written(CONSTANTS % call, NO_METHOD % "size", CREATE_METHOD % "size", "    void size() const {\n")

# A member that a macro replaces, which can name no parameter (spec 2.4).
written('import c "sys/stat.h";\n\nint f(const struct stat *st) {\n    show(st.st_mtime, st.st_mode);\n\n    return 0;\n}\n\n' + BODY % ";",
        NO % "show", CREATE % "show", "static void show(long value, unsigned int st_mode) {\n")
row("static int limit = compute(1);\n\n" + BODY % "return limit;", NO % "compute")
row("void same<T>(T x) {\n    helper(x);\n}\n\n" + BODY % "same(1);", NO % "helper")
row(IMPORT_COLOR + BODY % "color::Q q = {};\n    q.grow(1);", "has no member named 'grow'")
row(IMPORT_COLOR + BODY % "color::Box<color::Q> b = {};\n    b.grow(1);", "has no member named 'grow'")
row(TIME + BODY % "struct tm when = {};\n    when.grow(1);", "has no member named 'grow'")

# The arguments of a call that names no function: their names are in the index and their own errors reported, except
# those about a name, which the call would bind.
ARGUMENT = STRUCT + "int f(P *p, int n) {\n    helper(%s);\n\n    return n;\n}\n\n" + BODY % ";"
for argument, errors in [("n", []), ("nomod::a", []), ("P", []), ("zz", []), ("p.nope", [NO_METHOD % "nope"])]:
    lines, stderr = check(ARGUMENT % argument, "--index")
    assert len(lines) == len(errors) + 1 and all(any(each in line for line, _ in lines) for each in
                                                 [NO % "helper", *errors]), stderr
write("main.cove", ARGUMENT % "n")
run = subprocess.run([COVE, "check", "--index", "main.cove"], capture_output=True, text=True)
assert "use|main.cove|6|12|1|parameter|main.cove|5|17|int|read|" in map("|".join, rows(run.stdout)), run.stdout
PY
