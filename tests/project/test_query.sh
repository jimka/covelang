# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove query (docs/build.md, Queries): the seven kinds about a name or a place, answered from the indexes of the program
# and of the test build; a file taken from the start directory; a single file; unsaved text; a library with tests only;
# the errors, the note after a check with errors, a check that stops before name resolution, which shows why, and a
# project with no file to check.

printf '[project]\nname = "query"\n' >cove.project
cat >source/geo.cove <<'COVE'
struct Point {
    int x;
    int y;
}

struct Square {
    int side;
}

trait Area {
    int area() const;
}

impl Point {
    int sum() const {
        return self.x + self.y;
    }
}

impl Area for Point {
    int area() const {
        return self.x * self.y;
    }
}

impl Area for Square {
    int area() const {
        return self.side * self.side;
    }
}

/** Twice the area of `shape`. */
int twice<T: Area>(const T *shape) {
    return 2 * shape.area();
}
COVE
cat >source/main.cove <<'COVE'
import geo { Point, Square, twice };

int total(const Point *p) {
    return p.sum() + p.area();
}

int main() {
    Point p = { .x = 2, .y = 3 };
    Square s = { .side = 4 };
    int all = total(&p) + twice<Square>(&s);

    all = all - 43;

    return all;
}
COVE
cat >source/geo_test.cove <<'COVE'
import geo { Point };
import std::test;

[[test]]
void sums() {
    Point p = { .x = 1, .y = 2 };
    test::check(p.sum() == 3);
}
COVE

q() {
    "$COVE" query "$@"
}

def_twice='source/geo.cove:33:5: function twice: int twice<T: Area>(const T *shape)'
def_area='source/geo.cove:11:9: method area: int area() const;
source/geo.cove:21:9: method Point::Area::area: int area() const
source/geo.cove:27:9: method Square::Area::area: int area() const'
main_outline='source/main.cove:3:5: function total: int total(const Point *p)
source/main.cove:7:5: function main: int main()'

# def: a declaration line per declaration the subject names, by name, qualified name or place.
prints "$def_twice" q def twice
prints "$def_area" q def area
prints 'source/geo.cove:15:9: method Point::sum: int sum() const' q def geo::Point::sum
prints 'source/geo.cove:2:9: property Point::x: int x;' q def Point::x
prints "$def_twice" q def source/main.cove:10:27
prints 'source/main.cove:10:9: variable all: int all = total(&p) + twice<Square>(&s);' q def source/main.cove:10
[ -z "$(q def twice 2>&1 >/dev/null)" ]

# refs: every use of the subject's group in both builds, with the function it is in.
prints 'source/main.cove:1:29: import geo { Point, Square, twice };
source/main.cove:10:27: in main: int all = total(&p) + twice<Square>(&s);' q refs twice
prints 'source/main.cove:4:14: in total: return p.sum() + p.area();
source/geo_test.cove:7:19: in sums: test::check(p.sum() == 3);' q refs Point::sum
prints 'source/main.cove:8:18: in main: Point p = { .x = 2, .y = 3 };
source/geo.cove:16:21: in Point::sum: return self.x + self.y;
source/geo.cove:22:21: in Point::Area::area: return self.x * self.y;
source/geo_test.cove:6:18: in sums: Point p = { .x = 1, .y = 2 };' q refs Point::x
prints 'source/main.cove:4:24: in total: return p.sum() + p.area();
source/geo.cove:34:22: in twice: return 2 * shape.area();' q refs area
prints 'source/main.cove:10:22: in main: int all = total(&p) + twice<Square>(&s);' q refs source/main.cove:8:11

# callers: the calling functions, a trait's function standing for its impls' functions.
prints 'source/main.cove:7:5: function main: calls on line 10' q callers twice
prints 'source/main.cove:3:5: function total: calls on line 4
source/geo_test.cove:5:6: function sums: calls on line 7' q callers Point::sum
prints 'source/main.cove:3:5: function total: calls on line 4
source/geo.cove:33:5: function twice: calls on line 34' q callers Point::Area::area
prints 'source/geo.cove:33:5: function twice: calls on line 34' q callers Square::Area::area
prints '(none)' q callers main

# callees: what each declaration's body calls.
prints 'source/main.cove:3:5: function total: int total(const Point *p)
  source/geo.cove:15:9: method Point::sum: int sum() const
  source/geo.cove:21:9: method Point::Area::area: int area() const' q callees total
prints "$def_twice
  source/geo.cove:11:9: method area: int area() const;" q callees twice
prints "$(echo "$def_area" | sed 's/$/\n  (none)/')" q callees area

# impls: the impl heads of a trait or a type, else the impl functions of a trait's function.
prints 'source/geo.cove:20:15: impl Area for Point
source/geo.cove:26:15: impl Area for Square' q impls Area
prints 'source/geo.cove:14:6: impl Point
source/geo.cove:20:15: impl Area for Point' q impls Point
prints 'source/geo.cove:21:9: method Point::Area::area: int area() const
source/geo.cove:27:9: method Square::Area::area: int area() const' q impls area
prints '(none)' q impls twice

# outline: a file's declarations, its trait functions included.
prints "$main_outline" q outline source/main.cove
prints 'source/geo.cove:1:8: struct Point: struct Point
source/geo.cove:6:8: struct Square: struct Square
source/geo.cove:10:7: interface Area: trait Area
source/geo.cove:11:9: method area: int area() const;
source/geo.cove:15:9: method Point::sum: int sum() const
source/geo.cove:21:9: method Point::Area::area: int area() const
source/geo.cove:27:9: method Square::Area::area: int area() const
source/geo.cove:33:5: function twice: int twice<T: Area>(const T *shape)' q outline source/geo.cove

# show: the declaration line, the doc comment and the source lines.
prints "$def_twice
   32 | /** Twice the area of \`shape\`. */
   33 | int twice<T: Area>(const T *shape) {
   34 |     return 2 * shape.area();
   35 | }" q show twice
prints 'source/geo.cove:1:8: struct Point: struct Point
    1 | struct Point {
    2 |     int x;
    3 |     int y;
    4 | }' q show Point

# A file is taken from the start directory, and the answer keeps the project's spelling.
prints "$main_outline" bash -c 'cd source && "$COVE" query outline main.cove'

# A single file.
printf 'int twice(int x) {\n    return 2 * x;\n}\n\nint main() {\n    return twice(0);\n}\n' >one.cove
prints 'one.cove:5:5: function main: calls on line 6' q callers twice one.cove

# Calls on several lines, and show's cap of 50 source lines with the line where the rest ends.
{ printf 'int twice(int x) {\n    return 2 * x;\n}\n\nint main() {\n    int n = twice(1);\n'
  for i in $(seq 55); do echo '    n = n + 1;'; done
  printf '    return twice(n);\n}\n'; } >lines.cove
prints 'lines.cove:5:5: function main: calls on lines 6, 62' q callers twice lines.cove
[ "$(q show main lines.cove | wc -l)" -eq 52 ]
prints '      | … (to line 63)' bash -c '"$COVE" query show main lines.cove | tail -1'

# Unsaved text: the editor's main.cove with a function at its end, while the file on disk is unchanged.
cp source/main.cove main.saved
{ cat source/main.cove; echo 'int thrice(int x) { return 3 * x; }'; } >main.unsaved
unsaved() {
    { echo "$(wc -c <main.unsaved) source/main.cove"; cat main.unsaved; } | "$COVE" query --unsaved "$@"
}
prints 'source/main.cove:16:5: function thrice: int thrice(int x) { return 3 * x; }' unsaved def thrice
cmp source/main.cove main.saved

# Errors: a subject that names nothing, a place with no declaration, misuse.
fails "cove: error: no declaration named 'twise' (a local is found by its place, FILE:LINE:COL)" q refs twise
[ "$status" -eq 1 ]
fails "cove: error: no declaration named 'p' (a local is found by its place, FILE:LINE:COL)" q refs p
fails 'cove: error: no name with a known declaration at source/main.cove:2:1' q def source/main.cove:2:1
[ "$status" -eq 1 ]
fails "'query' needs a kind and a subject" q refs
[ "$status" -eq 2 ]
fails "unknown query kind 'frob'" q frob twice
[ "$status" -eq 2 ]
fails "'--tests' belongs to 'cove check'" q def twice --tests
[ "$status" -eq 2 ]

# A check with errors still answers, quietly, with a note; one that stops before name resolution does not.
echo 'int wrong(Point q) { return q.z; }' >>source/main.cove
prints "$def_twice
note: the check found errors, so answers may be incomplete; run 'cove check' to see them" q def twice
[ -z "$(q def twice 2>&1 >/dev/null)" ]
cp main.saved source/main.cove
cp source/geo.cove geo.saved
echo 'struct Broken {' >>source/geo.cove
fails 'source/geo.cove:36:1: error: struct body is never closed' q def twice
[ "$status" -eq 1 ]
# It shows the errors that stopped the check, as cove check does, in place of the line for a check with none.
[ "$stderr" = "$("$COVE" check 2>&1 >/dev/null)" ]
cp geo.saved source/geo.cove
# Unsaved text that is not as --unsaved reads it: its error, not the line for a check that reported none.
fails "cove: error: '--unsaved' needs '<bytes> <path>' lines on stdin" q --unsaved def twice <<<'garbage'
[ "$stderr" = "$("$COVE" check --unsaved 2>&1 >/dev/null <<<'garbage')" ]
[[ $stderr != *'stopped before name resolution'* ]]

# A library with tests: only the test build is checked.
rm source/main.cove
prints 'source/geo_test.cove:7:19: in sums: test::check(p.sum() == 3);' q refs Point::sum

# With neither an entry file nor test files, the program's check says what is missing, as cove check does.
rm source/geo_test.cove
fails "cove: error: cannot find entry file 'source/main.cove'" q refs Point::sum
[ "$status" -eq 1 ]
[[ $stderr != *'stopped before name resolution'* ]]
