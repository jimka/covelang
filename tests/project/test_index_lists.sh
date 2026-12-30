# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The lists of the names that modules declare, which cove keeps in its header cache (docs/build/editor-index.md, Names):
# the notes that name a module, cove check --names, a module or package that cannot be read, and what makes cove read a
# list again; fixes.py says what each row requires.

# A cache of this test's own, as other checks write their lists to the shared one while kept() reads it.
export XDG_CACHE_HOME=$PWD/lists-xdg

fixes <<'PY'
import os
import re
import shutil
import subprocess

from cove_index import rows
from fixes import BODY, COVE, FROM, NO, NO_TYPE, check, row, write


def notes(text, *options, **env):
    """The notes about names of a check of `text` with `options`, without their places."""
    stderr = check(text, *options, **env)[1]

    return [line.split(": note: ")[1] for line in stderr.splitlines() if re.search(r": note: '\w+' (is|may be) decl", line)]


def names(*options, **env):
    """The rows of `cove check --names main.cove`."""
    run = subprocess.run([COVE, "check", "--names", "main.cove", *options, "main.cove"], capture_output=True, text=True,
                         env={**os.environ, **env})
    assert run.returncode == 0 and not run.stderr, run.stderr

    return list(rows(run.stdout))


# A module that cannot be read costs only itself, and is named where its text may declare the name.
OPEN, TOTL, CUONT, AREA_OF = "open_file();", "totl();", "cuont();", "surface();"
IN_IO = "'open_file' is declared in module 'std::io', which this file does not import (spec 2.5)"
IN_UNLISTED = "'twice' is declared in module 'unlisted', which this file does not import (spec 2.5)"
BROKEN = "int totl() {\n    return 1;\n}\n\nint surface(\n"
MAY = "'%s' may be declared in module 'shapes', which Cove cannot read: "
WHY = "shapes.cove:6:1: expected a type"


def told(text, *expected):
    """The notes of `text` start as `expected`, from a list read now and from the kept one."""
    for _ in range(2):
        found = notes(text)
        assert len(found) == len(expected) and all(map(str.startswith, found, expected)), (found, expected)


write("shapes.cove", BROKEN + "int open_file();\n")
told(BODY % OPEN, IN_IO)
told(BODY % "twice(1);", IN_UNLISTED)
write("shapes.cove", "// totl\nint f() {\n    int totl = 1;\n\n    return totl;\n}\n\nint area {\n}\n")
told(BODY % TOTL)
write("shapes.cove", BROKEN)
told(BODY % (TOTL + "\n    " + AREA_OF), MAY % "totl" + WHY, MAY % "surface" + WHY)
unread = [line for line in names() if line[0] == "unread" and line[1] == "shapes"]
assert len(unread) == 1 and unread[0][2:4] == ["shapes.cove", "surface totl"] and unread[0][4].startswith(WHY), unread
write("shapes2.cove", BROKEN)
found, = notes(BODY % TOTL)
assert found.endswith("; 1 more such module, see 'cove check --names'"), found
os.remove("shapes2.cove")

# The module is repaired.
write("shapes.cove", "int totl() {\n    return 1;\n}\n")
row(BODY % "(void)totl();", NO % "totl", FROM % ("totl", "shapes"))
write("shapes.cove", "import ;\n")
told(BODY % (TOTL + "\n    " + CUONT), MAY % "totl")
os.remove("shapes.cove")

# A package that is missing, whatever this machine has.
UTF16, NOPKG = "to_utf16_length();", {"PKG_CONFIG": "false"}
assert not notes(BODY % TOTL, **NOPKG)
found, = notes(BODY % UTF16, **NOPKG)
assert found.startswith("'to_utf16_length' may be declared in module 'std::text::simdutf', which Cove cannot read: "
                        "cannot get the flags of package 'simdutf' "), found
assert ";" not in found, found
raw, = [line for line in names(**NOPKG) if line[0] == "unread" and line[1] == "std::text::simdutf::raw"]
assert raw[3] == "" and raw[4].startswith("cannot get the flags of package 'simdutf' "), raw

# An installed package, a small one of this test's own, whose header a module passes on whole.
os.mkdir("pkg")
write("pkg/simdutf_c.h", "int simdutf_of_this_test(void);\n")
write("pkg/simdutf.pc", f"Name: simdutf\nDescription: a test's\nVersion: 99\nCflags: -I{os.path.abspath('pkg')}\n")
RAW = "std::text::simdutf::raw"
if shutil.which("pkg-config"):
    found, = notes(BODY % "simdutf_of_this_test();", PKG_CONFIG_PATH="pkg", PKG_CONFIG="pkg-config")
    assert f"is declared in module '{RAW}', which" in found, found

# What `cove check --names FILE` says of how FILE writes a name of a module: with an import added, its list extended,
# by the module's name, or not at all for a module whose names it has already.
write("main.cove", "import std::io { File };\nimport std::fs;\nimport std::list { * };\n\n" + BODY % ";")
printed = names()
declares = {line[1]: line[2] for line in printed if line[0] == "module"}
reaches = {declares[line[1]]: line[2:] for line in printed if line[0] == "reach"}
assert reaches["std::io"] == ["", "21", ", *"] and reaches["std::fs"] == ["fs::", "0", ""], reaches
assert reaches["std::os"] == ["", "41", "import std::os { * };\\n"], reaches["std::os"]
assert "std::list" in declares.values() and "std::list" not in reaches and "main" not in reaches
# A C name comes from the topic whose header declares it, not from std::libc, which passes on its submodules' names.
prints = {declares[line[1]] for line in printed if line[0] == "export" and line[2] == "printf"}
assert prints == {"std::io", "std::libc::io"}, prints
assert not [line for line in printed if line[0] == "export" and declares[line[1]] == "std::libc"]
assert "std::types" in {declares[line[1]] for line in printed if line[0] == "export" and line[2] == "size_t"}

# A module that only passes on another whole offers what that one declares, not a name it takes from a third, whether
# or not a target file stands in for it, as for std::bitset::popcount; one that lists the third's name offers it.
INNER_ONE = "int inner_one(Slice<int> s) {\n    return 1;\n}\n"
write("inner.cove", "import std::slice { Slice };\n\nexport { Slice };\n\n" + INNER_ONE)
write("outer.cove", "import inner;\n\nexport inner;\n")
write("listing.cove", "import std::slice { Slice };\n\nexport { Slice };\n")
write("around.cove", "import listing;\nimport around_too;\n\nexport listing;\nexport around_too;\n")
write("around_too.cove", "import around;\n\nexport around;\n")
printed = names()
declares = {line[1]: line[2] for line in printed if line[0] == "module"}
offers = {name: {declares[line[1]] for line in printed if line[0] == "export" and line[2] == name}
          for name in ("Slice", "inner_one")}
assert offers["Slice"] == {"std::slice", "listing", "around", "around_too"}, offers
assert offers["inner_one"] == {"inner", "outer"}, offers

for name in ("inner", "outer", "listing", "around", "around_too"):
    os.remove(name + ".cove")

run = subprocess.run([COVE, "check", "--names", "absent.cove", "main.cove"], capture_output=True, text=True)
assert run.returncode == 1 and not run.stdout and "'absent.cove'" in run.stderr, run

# A module file added, changed, changed in the editor alone and removed, and a kept list that is read as it is.
TRIPLE = "(void)triple(1);"
KEPT = os.path.join(os.environ["XDG_CACHE_HOME"], "cove", "c-headers")


def kept():
    """The kept lists' names and modification times."""
    return {each.name: each.stat().st_mtime_ns for each in os.scandir(KEPT) if each.name.endswith(".names")}


def age(*files):
    """Date `files` an hour back: a file dated after the clock, which may be set back, counts as changed."""
    for file in files:
        then = os.stat(file).st_mtime_ns - 3600 * 10**9
        os.utime(file, ns=(then, then))


told(BODY % TRIPLE)
write("added.cove", "int triple(int x) {\n    return 3 * x;\n}\n")
age("added.cove", ".")
row(BODY % TRIPLE, NO % "triple", FROM % ("triple", "added"))
before = kept()
assert before and notes(BODY % TRIPLE) and kept() == before
write("added.cove", "int quadruple(int x) {\n    return 4 * x;\n}\n")
told(BODY % TRIPLE)
edited = "int triple(int x) {\n    return 3 * x;\n}\n"
run = subprocess.run([COVE, "check", "--unsaved", "main.cove"], capture_output=True, text=True,
                     input=f"{len(edited)} {os.path.abspath('added.cove')}\n{edited}")
assert "'triple' is declared in module 'added'" in run.stderr, run.stderr
told(BODY % TRIPLE)
os.remove("added.cove")
told(BODY % "(void)quadruple(1);")

# The functions of a module's impls, by the type each impl is on, but for the `_` ones and those of an operator between
# two types, which no call names (spec 8.8); the module changed since.
IMPLS = """import held { P };
import std::ops;

impl P {
    int m() const {
        return 1;
    }

    static int f() {
        return 1;
    }

    int _g() const {
        return 1;
    }
}

struct Q {
    int x;
}

impl ops::Mul<int> for Q {
    Self mul(const int *n) const {
        return (Self){ self.x * *n };
    }
}
"""
CALLS_M = "import held { P };\n\n" + BODY % "P p = { 1 };\n    (void)p.m();"
write("held.cove", "struct P {\n    int x;\n}\n")
write("methods.cove", IMPLS)
assert "'m' is defined in an impl in module 'methods', which this file does not import" in check(CALLS_M)[1]
extends = [line[1:] for line in names() if line[0] == "extends"]
assert sorted(key for file, key in extends if file == "methods.cove") == ["held::P.m", "held::P::f"], extends
assert "std::string::Builder.append_int" in [key for _, key in extends], extends
write("methods.cove", IMPLS.replace("int m()", "int n()"))
stderr = check(CALLS_M)[1]
assert "has no member named 'm'\n" in stderr, stderr

# One of an impl that the program loads is found there, by each way to it, without reading a list.
write("methods.cove", IMPLS)
write("loads.cove", "import methods;\n")
write("holder.cove", "import held { P };\n\nstruct H {\n    compose P base;\n}\n")
for use in ("(void)h.m();", "(void)h.base.f();", "(void)P::m();"):
    text = "import held { P };\nimport holder { H };\nimport loads;\n\n" + BODY % ("H h = {};\n    " + use)
    stderr = check(text, XDG_CACHE_HOME=os.path.abspath("unread-xdg"))[1]
    assert "is defined in an impl in module 'methods', which this file does not import" in stderr, stderr
    assert not [name for _, _, files in os.walk("unread-xdg") for name in files if name.endswith(".names")], use

for name in ("held", "methods", "loads", "holder"):
    os.remove(name + ".cove")

# C headers found elsewhere than when the list was kept: an inner header, by each way to name a directory.
os.makedirs("first")
os.makedirs("second")
write("second/outer.h", '#include <_inner.h>\n')
write("second/_inner.h", "int inner_two(void);\n")
write("wrapped.cove", 'import c "outer.h";\n\nexport c "outer.h";\n')
INNER = [f"'inner_{n}' is declared in module 'wrapped', which this file does not import (spec 2.5)" for n in ("one", "two")]
for flags, env in ((["-Ifirst", "-Isecond"], {}), (["-I", "first", "-I", "second"], {}), ([], {"CPATH": "first:second"})):
    options = [part for flag in flags for part in ("--cflag", flag)]
    assert notes(BODY % "inner_two();", *options, **env) == [INNER[1]], flags
    write("first/_inner.h", "int inner_one(void);\n")
    assert notes(BODY % "inner_one();", *options, **env) == [INNER[0]], flags
    os.remove("first/_inner.h")
    assert notes(BODY % "inner_two();", *options, **env) == [INNER[1]], flags

# A header made later for a test whose name the header's text does not tell.
write("outer.h", '#define OPTIONAL "_optional.h"\n#if __has_include(OPTIONAL)\n#include OPTIONAL\n#endif\n')
age("outer.h", "wrapped.cove", ".")
assert "is declared" not in "".join(notes(BODY % "optional_one();"))
before = kept()
assert "is declared" not in "".join(notes(BODY % "optional_one();")) and kept() == before
write("unrelated.tmp", BODY % "optional_one();")  # as an editor saves: no header is made
os.replace("unrelated.tmp", "main.cove")
notes(BODY % "optional_one();")
assert kept() == before
write("_optional.h", "int optional_one(void);\n")
assert "'optional_one' is declared in module 'wrapped'" in notes(BODY % "optional_one();")[0]
os.remove("outer.h")
os.remove("_optional.h")

# A header that is missing, broken and repaired.
write("wrapped.cove", 'import c "late.h";\n\nexport c "late.h";\n')
assert "is declared" not in "".join(notes(BODY % "late_one();"))
write("late.h", "int late_one(\n")
assert "is declared" not in "".join(notes(BODY % "late_one();"))
write("late.h", "int late_one(void);\n")
assert "'late_one' is declared in module 'wrapped'" in notes(BODY % "late_one();")[0]

# A header made later for a test of the module's own `#if` line.
write("testing.cove", '#if __has_include("own.h")\nint own_one() {\n    return 1;\n}\n#endif\n')
age("testing.cove", ".")
assert "is declared" not in "".join(notes(BODY % "own_one();"))
write("own.h", "")
assert "'own_one' is declared in module 'testing'" in notes(BODY % "own_one();")[0]
os.remove("own.h")
os.remove("testing.cove")

# Type arguments after a function of a declared type say nothing of a module.
GENERIC = "struct S {\n    int v;\n}\n\nimpl S {\n    static T make<T>(T v) {\n        return v;\n    }\n}\n\n"
stderr = check(GENERIC + BODY % "(void)(S::make<int>)(2);")[1]
assert "expected an expression, found 'int'" in stderr and "unknown module" not in stderr, stderr

# A C name with `__`, which no import can list, and a macro that names a type.
write("late.h", "int my__val(void);\n#define U8 unsigned char\n")
row(BODY % "(void)my__val();", NO % "my__val")
assert "'my__val' is declared in module 'wrapped'" in notes(BODY % "(void)my__val();")[0]
row(BODY % "U8 u = 1;", NO_TYPE % "U8", FROM % ("U8", "wrapped"), leaves=["never used"])
assert ["export", "wrapped.cove", "U8", "type"] in [line[:4] for line in names()]
os.remove("wrapped.cove")

# In a project, every module under the source root is listed, in directories too, and a test file only for test files.
# Beside a single file, a module in a directory is not.
os.makedirs("whole/source/deep")
write("whole/cove.project", '[project]\nname = "whole"\n')
write("whole/source/deep/hidden.cove", "int hidden_one() {\n    return 1;\n}\n")
write("whole/source/help_test.cove", "int help_one() {\n    return 1;\n}\n")
write("whole/source/main.cove", BODY % "return hidden_one() + help_one();")
write("whole/source/use_test.cove", "import std::test;\n\n[[test]] void uses() {\n    test::check(help_one() == 1);\n}\n")
run = subprocess.run([COVE, "check"], cwd="whole", capture_output=True, text=True)
assert "'hidden_one' is declared in module 'deep::hidden'" in run.stderr and "help_test" not in run.stderr, run.stderr
run = subprocess.run([COVE, "check", "--tests"], cwd="whole", capture_output=True, text=True)
assert "'help_one' is declared in module 'help_test'" in run.stderr, run.stderr
run = subprocess.run([COVE, "check", "--names", "source/deep/hidden.cove"], cwd="whole", capture_output=True, text=True)
assert run.returncode == 1 and run.stderr.rstrip().endswith("no module of this run is in it"), run.stderr
run = subprocess.run([COVE, "check", "main.cove"], cwd="whole/source", capture_output=True, text=True)
assert "is not declared" in run.stderr and "hidden'" not in run.stderr, run.stderr
PY
