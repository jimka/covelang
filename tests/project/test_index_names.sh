# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# A name that a module declares and the file does not import (docs/build/editor-index.md, Names): the fixes that import
# it, for a C name that is not visible too; fixes.py says what each row requires.

fixes <<'PY'
from fixes import BODY, CREATE, FROM, IO_IMPORT, NO, NO_STR, NO_TYPE, STRUCT, check, row

# Names nothing imports: the modules that declare them, by the number of segments, then by path (docs/build/
# editor-index.md, Names).
UNUSED_IMPORT = "imported but never used"
row(BODY % '(void)open_file("a", "r");', NO % "open_file", FROM % ("open_file", "std::io"),
    expect={FROM % ("open_file", "std::io"): "import std::io { open_file };\n\nint main() {\n    (void)open_file("},
    leaves=["'open_file'", "argument"])
row(BODY % "spawn();", NO % "spawn", FROM % ("spawn", "std::os"), FROM % ("spawn", "std::thread"), CREATE % "spawn",
    leaves=["argument", "unused", "'spawn'"])
PRINTS = BODY % '(void)fprintf(nullptr, "x");'
LIBC_IO = FROM % ("fprintf", "std::libc::io")
row(PRINTS, NO % "fprintf", FROM % ("fprintf", "std::libc"), LIBC_IO)
row("import std::types as io;\n\n" + PRINTS, NO % "fprintf", FROM % ("fprintf", "std::libc"), LIBC_IO,
    expect={LIBC_IO: "import std::libc::io as libc_io { fprintf };\n"}, leaves=[UNUSED_IMPORT])
row("import std::io;\n\n" + PRINTS, "'fprintf' is not visible here", "Import 'std::libc::io'",
    expect={"Import 'std::libc::io'": "import std::libc::io as libc_io;\n"}, leaves=[UNUSED_IMPORT])
STR_FROM = FROM % ("Str", "std::string")
for text in (BODY % "Str s = {};\n    (void)s;", "void f(Str s) {\n}\n\n" + BODY % ";",
             "struct Q {\n    Str s;\n}\n\n" + BODY % ";"):
    row(text, NO_STR, STR_FROM, expect={STR_FROM: "import std::string { Str };\n"})
NO_STRING = "unknown module 'String' in 'String::from'"
MADE = BODY % 'String s = {};\n    (void)String::from("a");\n    (void)s;'
row("import std::string { };\n\n" + BODY % '(void)String::from("a");', NO_STRING,
    "Add 'String' to the import of 'std::string'", "Write 'string::String'", leaves=["must"])
row(BODY % '(void)String::from("a");', NO_STRING, FROM % ("String", "std::string"), leaves=["must"])
row(BODY % "int n = EOF;\n    (void)n;", NO % "EOF", FROM % ("EOF", "std::libc"), FROM % ("EOF", "std::libc::io"))
LIST = FROM % ("List", "std::list")
for use in ("List<int> xs = {};\n    (void)xs;", "(void)sizeof(List<int>);", "const List<int> *p = nullptr;\n    (void)p;",
            "const List<int> xs = {};\n    (void)xs;"):
    row(BODY % use, NO_TYPE % "List", LIST, expect={LIST: "import std::list { List };\n"})
row(BODY % "int files = 1;\n    FILE *file = nullptr;\n    (void)file;\n    (void)files;", NO_TYPE % "FILE",
    FROM % ("FILE", "std::libc"), FROM % ("FILE", "std::libc::io"))
row("import std::string { Str };\n\n" + BODY % "List<Str> xs = {};\n    (void)xs;", NO_TYPE % "List", LIST)
row(BODY % "List<Str> xs = {};\n    (void)xs;", NO_TYPE % "List", LIST, leaves=[NO_STR])
row(BODY % "(void)twice<int>(2);", NO % "twice", FROM % ("twice", "unlisted"))
ADDS = STRUCT + "impl %s for P {\n    P add(const P *b) const {\n        return (P){ self.x + b.x };\n    }\n}\n\n" + BODY % ";"
row(ADDS % "Add", "unknown trait 'Add'", FROM % ("Add", "std::ops"))
row(ADDS % "ops::Add", "unknown module 'ops' in 'ops::Add'", "Import 'std::ops'")
row("T id<T: Tr>(T x) {\n    return x;\n}\n\n" + BODY % ";", "unknown trait 'Tr'", FROM % ("Tr", "tr"),
    FROM % ("Tr", "unlisted"))
lines, stderr = check(BODY % "if (x < n && y > n) {\n    }", "--index")
assert [line.split("error: ")[1].split(" (")[0] for line, _ in lines][:2] == [NO % "x", NO % "n"], stderr


# A C name that is not visible, which an imported module declares as a variable: nothing to call.
with open("clock.cove", "w") as out:
    out.write("int abs = 3;\n")
stderr = check("import clock;\nimport std::io;\n\n" + BODY % "return abs(-1) + clock::abs;", "--index")[1]
assert "'abs' is not visible here" in stderr and "is declared in module 'clock'" not in stderr, stderr

# A C name that is not visible, which an imported module declares a function of its own for.
UNSEEN = IO_IMPORT + BODY % '%s;'
row(UNSEEN % 'printf("hi\\n")', "'printf' is not visible here; module 'std::libc::io' exposes it",
    "Add 'printf' to the import of 'std::io'", "Write 'io::printf'", "Import 'std::libc::io'", leaves=[UNUSED_IMPORT])
assert "main.cove:4:5: note: 'printf' is declared in module 'std::io': write 'io::printf', or list it, as in 'import " \
    "std::io { printf };' (spec 2.5)" in check(UNSEEN % 'printf("hi\\n")')[1].splitlines()
row(UNSEEN % 'fprintf(nullptr, "hi\\n")', "'fprintf' is not visible here", "Import 'std::libc::io'",
    leaves=[UNUSED_IMPORT])
assert "note:" not in check(UNSEEN % 'fprintf(nullptr, "hi\\n")')[1]
PY
