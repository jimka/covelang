# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove query (docs/build/queries.md): the seven kinds about a name or a place, answered from the indexes of the program
# and of the test build; a file taken from the start directory; a single file; unsaved text; a library with tests only;
# the errors, the note after a check with errors, and a check that stops before name resolution, which shows why;
# then cove-mcp, the MCP server over cove query, when python3 is installed; last, a project with no file to check.

repo=$(realpath "$(dirname "$0")/../..")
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
def_area='source/geo.cove:11:9: method Area::area: int area() const;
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
prints "source/main.cove:3:5: function total: calls on line 4
source/geo.cove:33:5: function twice: calls through trait 'Area' on line 34, which may call another impl" \
    q callers Point::Area::area
prints "source/geo.cove:33:5: function twice: calls through trait 'Area' on line 34, which may call another impl" \
    q callers Square::Area::area
# A trait's function named alone: its calls, of any impl.
prints 'source/main.cove:3:5: function total: calls on line 4
source/geo.cove:33:5: function twice: calls on line 34' q callers geo::Area::area
prints '(none)' q callers main

# callees: what each declaration's body calls.
prints 'source/main.cove:3:5: function total: int total(const Point *p)
  source/geo.cove:15:9: method Point::sum: int sum() const
  source/geo.cove:21:9: method Point::Area::area: int area() const' q callees total
prints "$def_twice
  source/geo.cove:11:9: method Area::area: int area() const;" q callees twice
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
source/geo.cove:11:9: method Area::area: int area() const;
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
prints 'source/geo.cove:10:7: interface Area: trait Area
   10 | trait Area {
   11 |     int area() const;
   12 | }' q show Area

# A file is taken from the start directory, and the answer keeps the project's spelling.
prints "$main_outline" bash -c 'cd source && "$COVE" query outline main.cove'

# A single file.
printf 'int twice(int x) {\n    return 2 * x;\n}\n\nint main() {\n    return twice(0);\n}\n' >one.cove
prints 'one.cove:5:5: function main: calls on line 6' q callers twice one.cove
# A loop macro's variable (spec 2.4), declared by the call: its type, and its uses in the body alone.
printf '#define EACH(i, n) for (int i = 0; i < (n); i++)\n' >loops.h
printf 'import c "loops.h";\n\nint main() {\n    long i = 0;\n    EACH(i, 3) {\n        (void)i;\n    }\n    return i != 0;\n}\n' \
    >loops.cove
prints 'loops.cove:5:5: macro EACH: EACH(i, 3)' q def loops.cove:6:15 loops.cove
prints 'loops.cove:6:15: in main: (void)i;' q refs loops.cove:6:15 loops.cove
prints 'loops.cove:8:12: in main: return i != 0;' q refs loops.cove:8:12 loops.cove

# A file the single file's check does not load names that one check.
fails "cove: error: 'source/main.cove' is in no build: 'cove check one.cove' does not load it" q outline \
    source/main.cove one.cove

# Calls on several lines, and show's cap of 50 source lines with the line where the rest ends.
{ printf 'int twice(int x) {\n    return 2 * x;\n}\n\nint main() {\n    int n = twice(1);\n'
  for i in $(seq 55); do echo '    n = n + 1;'; done
  printf '    return twice(n);\n}\n'; } >lines.cove
prints 'lines.cove:5:5: function main: calls on lines 6, 62' q callers twice lines.cove
[ "$(q show main lines.cove | wc -l)" -eq 52 ]
prints '      | … (to line 63)' bash -c '"$COVE" query show main lines.cove | tail -1'

# How a function is used: a call, also in a macro's expansion as libclang reads it, its address taken in a body and
# at file scope, a pointer and a macro called; what a body calls and the functions whose address it takes; a
# declaration over two lines, one with a `//` in a string and a doc comment after it, a header's macro by its name,
# a function shown with its doc comment, a C declaration found by its name.
printf '#define CALL(f) f(1)\n' >call.h
cat >calls.cove <<'COVE'
import c "call.h";

static int
twice(int x) {
    return 2 * x;
}

int (*g)(int) = twice;

const char *url = "http://x"; // home



int main() {
    int (*fp)(int) = &twice;
    int n = twice(1);

    n = n + fp(1) + CALL(fp) + CALL(twice);

    return n - area(2) + g(0);
}

/** The area of a square. */
int area(int side) {
    return side * side;
}
COVE
prints 'calls.cove: file scope: takes its address on line 8 (calls through that pointer are not followed)
calls.cove:14:5: function main: takes its address on line 15 (calls through that pointer are not followed)
calls.cove:14:5: function main: calls on lines 16, 18' q callers twice calls.cove
prints 'calls.cove:14:5: function main: int main()
  calls.cove:4:1: function twice: takes its address on line 15 (calls through that pointer are not followed)
  calls.cove:4:1: function twice: static int twice(int x)
  calls.cove:15:11: variable fp: calls through it on line 18: the functions it points to are not followed
  ./call.h:1:9: macro CALL: calls on line 18: the calls in its expansion are not followed
  calls.cove:24:5: function area: int area(int side)
  calls.cove:8:7: variable g: calls through it on line 20: the functions it points to are not followed' \
    q callees main calls.cove
prints 'calls.cove:4:1: function twice: static int twice(int x)' q def twice calls.cove
prints 'calls.cove:10:13: variable url: const char *url = "http://x";' q def url calls.cove
prints './call.h:1:9: macro CALL: #define CALL(f) f(1)' q def CALL calls.cove
# A module name or `self`, which no declaration of a name has, is no subject.
fails "no declaration named 'geo'" q def geo
fails "no declaration named 'self'" q def self
prints 'calls.cove:24:5: function area: int area(int side)
   23 | /** The area of a square. */
   24 | int area(int side) {
   25 |     return side * side;
   26 | }' q show area calls.cove
# A function of a trait impl is shown with its trait function's doc comment after its own lines, whether it has a doc
# comment of its own or not.
cat >shows.cove <<'COVE'
trait Area {
    /** The area, in square units. */
    int area() const;
}

struct Point {
    int x;
}

impl Area for Point {
    int area() const {
        return self.x;
    }
}

struct Square {
    int side;
}

impl Area for Square {
    /** Never negative. */
    int area() const {
        return self.side * self.side;
    }
}

int main() {
    Point p = { 1 };
    Square s = { 2 };

    return p.area() + s.area() - 5;
}
COVE
prints 'shows.cove:11:9: method Point::Area::area: int area() const
   11 |     int area() const {
   12 |         return self.x;
   13 |     }
From `Area::area` (shows.cove:3:9):
    2 |     /** The area, in square units. */' q show Point::Area::area shows.cove
prints 'shows.cove:22:9: method Square::Area::area: int area() const
   21 |     /** Never negative. */
   22 |     int area() const {
   23 |         return self.side * self.side;
   24 |     }
From `Area::area` (shows.cove:3:9):
    2 |     /** The area, in square units. */' q show Square::Area::area shows.cove
printf 'extern int\nkit_sum (int a,\n         int b);\n' >kit.h
printf 'import c "kit.h";\n\nint main() {\n    return kit_sum(1, -1);\n}\n' >kit.cove
[[ $(q def kit_sum kit.cove) == *'kit.h:2:1: function kit_sum: extern int kit_sum (int a, int b);' ]]
# A C declaration of a name a doc statement documents is shown with the statement's comment after its own lines
# (spec 2.8).
printf '/* Twice its argument. */\nint twice(int x);\n' >dt.h
printf 'import c "dt.h";\n\n/** Doubles `x`. */\n[[doc(twice)]];\n\nint main() {\n    return twice(0);\n}\n' >docs.cove
prints './dt.h:2:5: function twice: int twice(int x);
    1 | /* Twice its argument. */
    2 | int twice(int x);
Documented for `twice` (docs.cove:3):
    3 | /** Doubles `x`. */' q show twice docs.cove
# At a place that declares several names, as a macro call does, show prints the text that documents the name the
# subject spells, as hover does, headed by every name that text documents there (spec 2.8).
printf '#define DECLS int f(int); int g(int); int h(int);\nDECLS\n' >decls.h
printf 'import c "decls.h";\n\n/** Eff and gee. */\n[[doc(f, g)]];\n\n/** Aitch. */\n[[doc(h)]];\n\nint main() {\n    return f(0) + h(0);\n}\n\nint aitch() {\n    return h(1);\n}\n' >decls.cove
prints './decls.h:2:1: function f: DECLS
    2 | DECLS
Documented for `f`, `g` (decls.cove:3):
    3 | /** Eff and gee. */' q show f decls.cove
[[ $(q show h decls.cove) == *'
Documented for `h` (decls.cove:6):
    6 | /** Aitch. */' ]]
# Of a group's comment, show leaves out the lines that belong only to other names, and its heading says so (spec 2.8).
# At a place that declares several names, it names those that the same lines are for: `f` and `h`, not `g`.
printf '#define A 1\n#define B 2\n#define C 3\n#define DECLS int f(int); int g(int); int h(int);\nDECLS\n' >group.h
cat >group.cove <<'COVE'
import c "group.h";

/**
 * Three.
 *
 * `A`: the first.
 *
 * `B`: the second.
 *
 * See: group.h.
 */
[[doc(A, B, C)]];

/**
 * `f`, `h`: two.
 *
 * `g`: one. */
[[doc(f, g, h)]];

int main() {
    return A + B + C + f(0) + g(0) + h(0);
}
COVE
prints './group.h:1:9: macro A: #define A 1
    1 | #define A 1
Documented for `A` (group.cove:3), without its other names'"'"' paragraphs:
    3 | /**
    4 |  * Three.
    5 |  *
    6 |  * `A`: the first.
    7 |  *
   10 |  * See: group.h.
   11 |  */' q show A group.cove
[[ $(q show C group.cove) == *'
Documented for `C` (group.cove:3):
    3 | /**
    4 |  * Three.
    5 |  *
    6 |  * `A`: the first.
    7 |  *
    8 |  * `B`: the second.
    9 |  *
   10 |  * See: group.h.
   11 |  */' ]]
[[ $(q show h group.cove) == *'
Documented for `f`, `h` (group.cove:14), without its other names'"'"' paragraphs:
   14 | /**
   15 |  * `f`, `h`: two.
   16 |  *' ]]
# Two structs' members and a function of one name that one macro call declares are each a subject of their own, with
# the text that documents it, by its name space of C: a member by its struct's name (spec 2.8, C23 6.2.3).
printf '#define LENS struct sized { int len; }; struct other { int len; }; int len(const struct sized *s);\nLENS\n' >lens.h
cat >lens.cove <<'COVE'
import c "lens.h";

[[doc(struct sized.len)]];  // The size.
[[doc(struct other.len)]];  // The other size.
[[doc(len)]];               // Measures.

int main() {
    struct sized s = { 1 };
    struct other o = { 2 };

    return s.len + o.len - len(&s);
}
COVE
shown=$(q show len lens.cove)
[ "$(grep -c '^Documented for' <<<"$shown")" = 3 ]
for text in 'Documented for `struct sized.len` (lens.cove:3):' 'Documented for `struct other.len` (lens.cove:4):' \
    'Documented for `len` (lens.cove:5):'; do
    grep -qxF "$text" <<<"$shown"
done
prints './lens.h:2:1: property struct other.len: LENS
    2 | LENS
Documented for `struct other.len` (lens.cove:4):
    4 | [[doc(struct other.len)]];  // The other size.' q show lens.cove:11:22 lens.cove
# refs, callers and def of a C declaration at such a place answer for the subject's own name in its name space, not
# for everything the place declares: a member by its struct, a tag and any other name apart.
prints 'decls.cove:4:7: [[doc(f, g)]];
decls.cove:10:12: in main: return f(0) + h(0);' q refs f decls.cove
prints 'decls.cove:9:5: function main: calls on line 10
decls.cove:13:5: function aitch: calls on line 14' q callers h decls.cove
prints 'decls.cove:9:5: function main: calls on line 10' q callers f decls.cove
prints 'lens.cove:4:20: [[doc(struct other.len)]];  // The other size.
lens.cove:11:22: in main: return s.len + o.len - len(&s);' q refs lens.cove:11:22 lens.cove
prints 'lens.cove:9:12: in main: struct other o = { 2 };' q refs lens.cove:9:12 lens.cove
prints './lens.h:2:1: property struct sized.len: LENS
./lens.h:2:1: property struct other.len: LENS
./lens.h:2:1: function len: LENS' q def len lens.cove
# A struct that a macro call makes, and its members, are declared where the macro's replacement list names them, the inner
# macro's when macros nest; one whose name is an argument of the call, at the macro's name, whose doc comment is not its
# own. Each struct's member is a subject of its own, apart from the macro.
cat >made.h <<'HEADER'
struct part { int id; };

/** A buffer of `n` bytes. */
#define BUFFER(n) struct { int len; struct part bytes[n]; }
#define PAIR(A, B) struct { A first; B second; }
#define OUTER(n) BUFFER(n)
/** A struct `name`. */
#define TAGGED(name) struct name { int size; }
/** A struct with a member `name`, and `name##_max`. */
#define FIELD(name) struct { int name; int name##_max; }
HEADER
cat >made.cove <<'COVE'
import c "made.h";

struct Box { BUFFER(8) b; }
struct Both { PAIR(BUFFER(4), int) p; }

int main() {
    Box box = {};
    Both both = {};
    OUTER(3) o = {};
    TAGGED(Point);
    struct Point q = {};
    FIELD(count) f = {};

    return box.b.len + both.p.second +
        both.p.first.len +
        o.len + q.size + box.b.bytes[0].id +
        f.count + f.count_max;
}
COVE
buffer='./made.h:4:32: property struct <anonymous>.len: #define BUFFER(n) struct { int len; struct part bytes[n]; }'
prints "$buffer" q def made.cove:14:18 made.cove
prints "$buffer" q def made.cove:15:22 made.cove
prints "$buffer" q def made.cove:16:11 made.cove
prints "$buffer
    4 | #define BUFFER(n) struct { int len; struct part bytes[n]; }" q show len made.cove
prints './made.h:4:9: macro BUFFER: #define BUFFER(n) struct { int len; struct part bytes[n]; }
    3 | /** A buffer of `n` bytes. */
    4 | #define BUFFER(n) struct { int len; struct part bytes[n]; }' q show BUFFER made.cove
prints './made.h:5:40: property struct <anonymous>.second: #define PAIR(A, B) struct { A first; B second; }' \
    q def second made.cove
prints './made.h:8:40: property struct Point.size: #define TAGGED(name) struct name { int size; }' q def size made.cove
field='#define FIELD(name) struct { int name; int name##_max; }'
prints "./made.h:10:9: property struct <anonymous>.count: $field
   10 | $field" q show count made.cove
prints "./made.h:10:9: property struct <anonymous>.count_max: $field" q def count_max made.cove
prints 'made.cove:14:18: in main: return box.b.len + both.p.second +
made.cove:15:22: in main: both.p.first.len +
made.cove:16:11: in main: o.len + q.size + box.b.bytes[0].id +' q refs len made.cove
prints 'made.cove:17:11: in main: f.count + f.count_max;' q refs count made.cove
prints 'made.cove:12:5: in main: FIELD(count) f = {};' q refs FIELD made.cove
# The type of a member is found at its use, as one place may declare several, and no line names the in-memory C file.
index=$(index_rows --index made.cove)
grep -qxF 'type|made.cove|16|32|./made.h|1|8' <<<"$index"
if grep -E '^type\|(\./made\.h)?\||cove-c-headers' <<<"$index" >&2; then exit 1; fi
# A member that an object-like macro replaces, as glibc's `st_mtime`, is a use of the macro: show and refs, at that use
# or by its name, answer for the macro, with the text its doc statement gives the bare name (spec 2.8).
printf 'struct when { struct { long sec; } at; };\n#define stamp at.sec\n' >mm.h
cat >stamp.cove <<'COVE'
import c "mm.h";

[[doc(stamp)]];  // The seconds.

long seconds(struct when *w) {
    return w.stamp;
}
COVE
for subject in stamp.cove:6:14 stamp; do
    prints './mm.h:2:9: macro stamp: #define stamp at.sec
    2 | #define stamp at.sec
Documented for `stamp` (stamp.cove:3):
    3 | [[doc(stamp)]];  // The seconds.' q show "$subject" stamp.cove
    prints 'stamp.cove:3:7: [[doc(stamp)]];  // The seconds.
stamp.cove:6:14: in seconds: return w.stamp;' q refs "$subject" stamp.cove
done
# Such a macro whose member points to a function, as glibc's `sa_handler`, is called through, as a pointer is.
printf 'struct act { union { void (*fn)(int); } u; };\n#define handler u.fn\n' >act.h
printf 'import c "act.h";\n\nvoid fire(struct act *a) {\n    a.handler(1);\n}\n' >act.cove
prints 'act.cove:3:6: function fire: void fire(struct act *a)
  ./act.h:2:9: macro handler: calls through it on line 4: the functions it points to are not followed' \
    q callees fire act.cove
# A use of an object-like macro whose value designates a function, as `#define cb real`, is a use of that function, a
# call a call and a read its address taken, which its callers list, also where nothing else names it, as the macro's
# list its calls; refs lists the uses of each name. The expansion of one whose value is a function it reaches through
# a pointer, as `(*hook)`, is not followed.
printf 'int real(int x);\n#define cb real\nextern int (*hook)(int);\n#define DEREF (*hook)\n' >alias.h
cat >alias.cove <<'COVE'
import c "alias.h";

int use(void) {
    return cb(1) + DEREF(2);
}

int keep(void) {
    int (*p)(int) = cb;

    return p(3);
}
COVE
prints 'alias.cove:3:5: function use: int use(void)
  ./alias.h:1:5: function real: int real(int x);
  ./alias.h:4:9: macro DEREF: calls on line 4: the calls in its expansion are not followed' q callees use alias.cove
prints 'alias.cove:3:5: function use: calls on line 4
alias.cove:7:5: function keep: takes its address on line 8 (calls through that pointer are not followed)' \
    q callers real alias.cove
prints 'alias.cove:3:5: function use: calls on line 4' q callers cb alias.cove
prints '(none)' q refs real alias.cove
prints 'alias.cove:4:12: in use: return cb(1) + DEREF(2);
alias.cove:8:21: in keep: int (*p)(int) = cb;' q refs cb alias.cove
# An argument that a macro's expansion leaves out is a use of the name written there, one it makes a string is not.
printf '#define FIRST(a, b) (a)\n#define TEXT(a) #a\n#define LOG(f, ...) ((void)0)\n#define ARGS(f, args...) f\n' >drop.h
cat >drop.cove <<'COVE'
import c "drop.h";

struct Point {
    int dropped;
}

int main() {
    int dropped = 1;
    Point p = { 1 };
    LOG("%s", dropped * 2, p.dropped); // dropped
    (void)TEXT(dropped);
    LOG("", int dropped, sizeof(struct dropped), sizeof dropped, ({ int dropped = 2; dropped; }));
    return FIRST(0, dropped /* dropped */) + ARGS(0, dropped);
}
COVE
prints 'drop.cove:10:15: in main: LOG("%s", dropped * 2, p.dropped); // dropped
drop.cove:12:57: in main: LOG("", int dropped, sizeof(struct dropped), sizeof dropped, ({ int dropped = 2; dropped; }));
drop.cove:13:21: in main: return FIRST(0, dropped /* dropped */) + ARGS(0, dropped);' q refs drop.cove:8:9 drop.cove
prints '(none)' q refs drop.cove:4:9 drop.cove
# A variable whose address is taken, as no function is, has no callers.
printf 'int counter;\n\nint main() {\n    int *p = &counter;\n\n    return *p;\n}\n' >vars.cove
prints '(none)' q callers counter vars.cove
# A pointer to a function can be called, a variable, a field or a parameter, so its address taken, its value read and a
# macro argument naming it are listed as a function's are; a call through `*` calls it, and so does a macro whose
# expansion calls its argument; a pointer to such a pointer can be called too, so `(*to)(3)` calls `to`.
cat >ptrs.cove <<'COVE'
import c "call.h";

static int twice(int x) {
    return 2 * x;
}

int (*cb)(int) = twice;

int run(void) {
    int (**to)(int) = &cb;
    int (*copy)(int) = cb;

    return cb(1) + (*cb)(2) + CALL(cb) + (*to)(3) + copy(4);
}

int main() {
    cb = twice;

    return run() + (cb == nullptr ? 1 : 0);
}

struct Ops {
    int (*op)(int);
}

int apply(struct Ops o, int (*f)(int)) {
    int (**at)(int) = &o.op;
    int (*copy)(int) = o.op;

    return o.op(1) + CALL(o.op) + (*at)(2) + copy(3) + f(4) + CALL(f);
}
COVE
prints 'ptrs.cove:9:5: function run: takes its address on line 10 (calls through that pointer are not followed)
ptrs.cove:9:5: function run: reads it on line 11 (calls through the value read are not followed)
ptrs.cove:9:5: function run: calls on line 13
ptrs.cove:16:5: function main: reads it on line 19 (calls through the value read are not followed)' q callers cb ptrs.cove
prints 'ptrs.cove:9:5: function run: calls on line 13' q callers ptrs.cove:10:12 ptrs.cove
prints 'ptrs.cove:26:5: function apply: takes its address on line 27 (calls through that pointer are not followed)
ptrs.cove:26:5: function apply: reads it on line 28 (calls through the value read are not followed)
ptrs.cove:26:5: function apply: calls on line 30' q callers Ops::op ptrs.cove
prints 'ptrs.cove:26:5: function apply: calls on line 30' q callers ptrs.cove:26:31 ptrs.cove

# What the index says, not the text (docs/build/editor-index.md, The editor index): a qualifier names a module by its
# name, so `source::geo::twice` names nothing; a script's declaration, in a file without `.cove`, is found once, as only
# a `cdecl` line makes a declaration C's; a declaration is cut where its doc comment starts, after a digit separator; a
# body's callees list a function whose address it passes to a C function.
fails "cove: error: no declaration named 'source::geo::twice'" q def source::geo::twice
printf '#!/usr/bin/env -S cove run\nint twice(int x) {\n    return 2 * x;\n}\n\nint main() {\n    return twice(0);\n}\n' >tool
prints 'tool:2:5: function twice: int twice(int x)' q def twice tool
printf 'int n = 1'"'"'000; // thousand\n\nint main() {\n    return n;\n}\n' >sep.cove
prints "sep.cove:1:5: variable n: int n = 1'000;" q def n sep.cove
cat >sorts.cove <<'COVE'
import std::libc::stdlib;

int compare(const void *a, const void *b) {
    return *(const int *)a - *(const int *)b;
}

void sort_all(int *v, size_t n) {
    qsort(v, n, sizeof *v, compare);
}

int main() {
    int v[2] = { 2, 1 };
    sort_all(v, 2);

    return v[0] - 1;
}
COVE
[[ $(q callees sort_all sorts.cove) == *'
  sorts.cove:3:5: function compare: takes its address on line 8 (calls through that pointer are not followed)' ]]
# Impls on built-in, pointer, vector and matrix types: a function by a typedef of its type, a module's or a header's,
# wherever the impl is, or by the type as answers spell it; the answer names the type (spec 3.4).
mkdir -p types
cat >types/linear.cove <<'COVE'
typedef float<3> Vec3f;
typedef float<4,4> Mat4f;
typedef int Index;
typedef char *Text;
COVE
cat >types/geometry.cove <<'COVE'
import linear { Vec3f, Mat4f };
import c "stddef.h";

trait Zero {
    static Self zero();
}

impl float<3> {
    float sum() const {
        return self.x + self.y + self.z;
    }
}

impl Zero for Vec3f {
    static Self zero() {
        return (Vec3f){ 0, 0, 0 };
    }
}

impl Mat4f {
    static Mat4f identity() {
        return (Mat4f){ { 1 }, { 0, 1 }, { 0, 0, 1 }, { 0, 0, 0, 1 } };
    }
}

impl int {
    int twice() const {
        return 2 * *self;
    }
}

impl size_t {
    static size_t lanes() {
        return 4;
    }
}

impl char * {
    size_t width() const {
        return 1;
    }
}
COVE
cat >types/main.cove <<'COVE'
import linear { Vec3f };
import geometry;
import c "stdint.h";

int main(void) {
    Vec3f v = { 1, 2, 3 };
    uint64_t n = 2;

    return (int)(v.sum() - 6) + (int)(n - 2);
}
COVE
cat >pairs.cove <<'COVE'
struct Pair<T> {
    T a;
}

impl Pair<int> {
    int first() const {
        return self.a;
    }
}

int main() {
    return 0;
}
COVE

for subject in sum Vec3f::sum 'float<3>::sum' geometry::Vec3f::sum; do
    prints 'types/geometry.cove:9:11: method float<3>::sum: float sum() const' q def "$subject" types/main.cove
done

for subject in Vec3f::Zero::zero 'float<3>::Zero::zero'; do
    prints 'types/geometry.cove:15:17: function float<3>::Zero::zero: static Self zero()' \
        q def "$subject" types/main.cove
done

for subject in Mat4f::identity 'float<4,4>::identity'; do
    prints 'types/geometry.cove:21:18: function float<4,4>::identity: static Mat4f identity()' \
        q def "$subject" types/main.cove
done

for subject in Index::twice int::twice; do
    prints 'types/geometry.cove:27:9: method int::twice: int twice() const' q def "$subject" types/main.cove
done

for subject in size_t::lanes uint64_t::lanes 'unsigned long::lanes'; do
    prints 'types/geometry.cove:33:19: function unsigned long::lanes: static size_t lanes()' \
        q def "$subject" types/main.cove
done

for subject in Text::width 'char *::width'; do
    prints 'types/geometry.cove:39:12: method char *::width: size_t width() const' q def "$subject" types/main.cove
done

fails "cove: error: no declaration named 'linear::Vec3f::sum'" q def linear::Vec3f::sum types/main.cove

for subject in first 'struct Pair<int>::first'; do
    prints 'pairs.cove:6:9: method struct pairs::Pair<int>::first: int first() const' q def "$subject" pairs.cove
done

prints 'types/geometry.cove:4:7: interface Zero: trait Zero
types/geometry.cove:9:11: method float<3>::sum: float sum() const
types/geometry.cove:15:17: function float<3>::Zero::zero: static Self zero()
types/geometry.cove:21:18: function float<4,4>::identity: static Mat4f identity()
types/geometry.cove:27:9: method int::twice: int twice() const
types/geometry.cove:33:19: function unsigned long::lanes: static size_t lanes()
types/geometry.cove:39:12: method char *::width: size_t width() const' q outline types/geometry.cove types/main.cove
prints 'types/geometry.cove:8:1: impl float<3>
types/geometry.cove:14:15: impl Zero for Vec3f' q impls Vec3f types/main.cove
prints 'types/geometry.cove:20:6: impl Mat4f' q impls Mat4f types/main.cove
prints 'types/geometry.cove:32:6: impl size_t' q impls uint64_t types/main.cove
prints 'types/geometry.cove:38:1: impl char *' q impls Text types/main.cove
prints 'types/main.cove:5:5: function main: calls on line 9' q callers Vec3f::sum types/main.cove
out=$(index_rows --index types/main.cove)
grep -qxF 'alias|types/linear.cove|1|18|types/geometry.cove|8|1|Vec3f|1' <<<"$out"
grep -qxF 'alias|types/linear.cove|1|18|types/geometry.cove|9|11|Vec3f|1' <<<"$out"
grep -qxF 'alias|types/linear.cove|1|18|types/geometry.cove|15|17|Vec3f::Zero|1' <<<"$out"

# A typedef of a struct, Cove's or a header's, names its impls too, and a typedef of a generic struct's instance
# names the impls method lookup searches for it: the instance's own, then those of its generic's that they do not
# hide, a function of the same name or an impl of the same trait (spec 8.6), whether it has its own or not.
cat >aliases.cove <<'COVE'
import c "stdio.h";

struct Point {
    int x;
}

typedef Point Pt;
typedef FILE File;

impl Point {
    int sum() const {
        return self.x;
    }
}

impl File {
    static int put() {
        return 0;
    }
}

struct Pair<T> {
    T a;
}

impl<T> Pair<T> {
    T get() const {
        return self.a;
    }
}

impl Pair<int> {
    int first() const {
        return self.a;
    }
}

typedef Pair<long> LongPair;
typedef Pair<int> IntPair;

trait Size {
    int size() const;
}

struct Box<T> {
    T v;
}

impl<T> Box<T> {
    T get() const {
        return self.v;
    }

    T peek() const {
        return self.v;
    }
}

impl<T> Size for Box<T> {
    int size() const {
        return 1;
    }
}

impl Box<int> {
    int get() const {
        return self.v + 1;
    }
}

impl Size for Box<int> {
    int size() const {
        return 2;
    }
}

typedef Box<int> IntBox;

trait Make {
    static int build();
}

struct Cell<T> {
    T v;
}

impl<T> Cell<T> {
    static int make() {
        return 0;
    }

    T get() const {
        return self.v;
    }
}

impl<T> Make for Cell<T> {
    static int build() {
        return 1;
    }
}

impl Cell<int> {
    int first() const {
        return self.v;
    }
}

typedef Cell<int> IntCell;
typedef Cell<long> LongCell;

impl Cell<char> {
    static int make() {
        return 2;
    }
}

typedef Cell<char> CharCell;
typedef typeof(Point) PointAgain;

int main() {
    return 0;
}
COVE
prints 'aliases.cove:11:9: method Point::sum: int sum() const' q def Pt::sum aliases.cove
prints 'aliases.cove:10:6: impl Point' q impls Pt aliases.cove
prints 'aliases.cove:10:6: impl Point' q impls PointAgain aliases.cove

for subject in File::put FILE::put; do
    prints 'aliases.cove:17:16: function struct _IO_FILE::put: static int put()' q def "$subject" aliases.cove
done

prints 'aliases.cove:16:6: impl File' q impls File aliases.cove

for subject in IntPair::get LongPair::get 'struct Pair<int>::get' 'struct Pair<long>::get'; do
    prints 'aliases.cove:27:7: method Pair::get: T get() const' q def "$subject" aliases.cove
done

prints 'aliases.cove:33:9: method struct aliases::Pair<int>::first: int first() const' q def IntPair::first aliases.cove
fails "cove: error: no declaration named 'LongPair::first'" q def LongPair::first aliases.cove
prints 'aliases.cove:26:9: impl<T> Pair<T>
aliases.cove:32:6: impl Pair<int>' q impls IntPair aliases.cove
prints 'aliases.cove:26:9: impl<T> Pair<T>' q impls LongPair aliases.cove
prints 'aliases.cove:66:9: method struct aliases::Box<int>::get: int get() const' q def IntBox::get aliases.cove
prints 'aliases.cove:54:7: method Box::peek: T peek() const' q def IntBox::peek aliases.cove
prints 'aliases.cove:72:9: method struct aliases::Box<int>::Size::size: int size() const' q def IntBox::Size::size aliases.cove
prints 'aliases.cove:49:9: impl<T> Box<T>
aliases.cove:65:6: impl Box<int>
aliases.cove:71:15: impl Size for Box<int>' q impls IntBox aliases.cove

# A typedef of an instance, and the instance spelled as answers spell it, name the generic's static functions too,
# which `T::f` reaches through the typedef (spec 3.4, 8.6), less those the instance's own impls hide.
for subject in IntCell::make LongCell::make 'struct Cell<int>::make' 'struct Cell<long>::make'; do
    prints 'aliases.cove:88:16: function Cell::make: static int make()' q def "$subject" aliases.cove
done

for subject in IntCell::Make::build LongCell::Make::build; do
    prints 'aliases.cove:98:16: function Cell::Make::build: static int build()' q def "$subject" aliases.cove
done

for subject in CharCell::make 'struct Cell<char>::make'; do
    prints 'aliases.cove:113:16: function struct aliases::Cell<char>::make: static int make()' q def "$subject" aliases.cove
done

prints 'aliases.cove:66:9: method struct aliases::Box<int>::get: int get() const' q def 'struct Box<int>::get' aliases.cove

for subject in IntCell::get LongCell::get; do
    prints 'aliases.cove:92:7: method Cell::get: T get() const' q def "$subject" aliases.cove
done

# A typedef names the functions of every impl on its type, as `T::f` names them in code (spec 3.4); where the impl does
# not apply, its type arguments not satisfying the impl's bounds, a note says so, as the call reports it (spec 8.7), and
# `impls` marks the impl.
cat >bounded.cove <<'COVE'
import std::ops;

struct Crate<T> {
    T v;
}

impl<T> Crate<T> {
    static int make() {
        return 0;
    }
}

impl<T: ops::Ord> Crate<T> {
    static int ordered() {
        return 1;
    }
}

struct P {
    int x;
}

typedef Crate<int> IntCrate;
typedef Crate<P> PCrate;

int main() {
    return 0;
}
COVE
prints 'bounded.cove:14:16: function Crate::ordered: static int ordered()' q def IntCrate::ordered bounded.cove
prints 'bounded.cove:8:16: function Crate::make: static int make()' q def PCrate::make bounded.cove
for subject in ordered Crate::ordered; do
    prints 'bounded.cove:14:16: function Crate::ordered: static int ordered()' q def "$subject" bounded.cove
done
prints "bounded.cove:14:16: function Crate::ordered: static int ordered()
note: bounded.cove:14:16: 'PCrate::ordered' names it through a type its impl does not apply to; a call through that \
type reports why (spec 8.6, 8.7)" q def PCrate::ordered bounded.cove
prints 'bounded.cove:7:9: impl<T> Crate<T>
bounded.cove:13:19: impl<T: ops::Ord> Crate<T>' q impls IntCrate bounded.cove
prints "bounded.cove:7:9: impl<T> Crate<T>
bounded.cove:13:19: impl<T: ops::Ord> Crate<T> (does not apply to the type, spec 8.6, 8.7)" q impls PCrate \
    bounded.cove
# An instance's spelling gives a struct its module where another struct, union or enum of the program shares its
# keyword and name, so `struct Box<struct a::P>` and `struct Box<struct b::P>` name one instance each, the second with
# the note, as its argument does not meet the bound. A subject may write each module path in full or leave it out, and
# is matched with every path, which notes show; a form that fits more than one instance is an error naming each with
# every path, even when only one has the function.
mkdir -p spell/source
printf '[project]\nname = "spell"\n' >spell/cove.project
printf 'import std::ops;\n\nstruct Box<T> {\n    T value;\n}\n\nimpl<T: ops::Ord> Box<T> {\n    int least() const {
        return 3;\n    }\n}\n' >spell/source/box.cove
cat >spell/source/a.cove <<'COVE'
import box;
import std::ops;

struct P {
    int x;
}

impl ops::Ord for P {
    int compare(const P *other) const {
        return self.x - other.x;
    }
}

struct Wrap<T> {
    T w;
}

impl<T> Wrap<T> {
    static int make() {
        return 1;
    }
}

typedef box::Box<P> ABox;

impl box::Box<P> {
    int first() const {
        return self.value.x;
    }
}
COVE
cat >spell/source/b.cove <<'COVE'
import box;

struct P {
    int x;
}

struct Q {
    int y;
}

struct Wrap<T> {
    T w;
}

impl<T> Wrap<T> {
    static int make() {
        return 2;
    }
}

typedef box::Box<P> BBox;
typedef box::Box<Q> QBox;

impl box::Box<Q> * {
    int pq() const {
        return 4;
    }
}
COVE
cat >spell/source/main.cove <<'COVE'
import a;
import b;
import box;

int main() {
    a::Wrap<int> x = {};
    b::Wrap<int> y = {};
    box::Box<box::Box<a::P>> n = {};

    return x.w + y.w + n.value.value.x;
}
COVE
cd spell
least='source/box.cove:8:9: method Box::least: int least() const'
# unmet SUBJECT: the note that SUBJECT names least through a type its impl does not apply to.
unmet() {
    echo "note: source/box.cove:8:9: '$1' names it through a type its impl does not apply to; a call through that type \
reports why (spec 8.6, 8.7)"
}
for subject in 'struct Box<struct a::P>' 'struct box::Box<struct a::P>'; do
    prints "$least" q def "$subject::least"
done
for subject in 'struct Box<struct b::P>' 'struct box::Box<struct b::P>'; do
    prints "$least
$(unmet 'struct box::Box<struct b::P>::least')" q def "$subject::least"
done
for subject in 'struct Box<struct P>' 'struct box::Box<struct P>'; do
    fails "cove: error: '$subject' names more than one type: 'struct box::Box<struct a::P>', \
'struct box::Box<struct b::P>'" q def "$subject::least"
done
for subject in 'struct Box<struct Q>' 'struct Box<struct b::Q>' 'struct box::Box<struct b::Q>'; do
    prints "$least
$(unmet 'struct box::Box<struct b::Q>::least')" q def "$subject::least"
done
fails "no declaration named 'struct Box<struct a::Q>::least'" q def 'struct Box<struct a::Q>::least'
for subject in 'struct Box<struct Box<struct P>>' 'struct Box<struct Box<struct a::P>>' \
    'struct box::Box<struct box::Box<struct a::P>>'; do
    prints "$least
$(unmet 'struct box::Box<struct box::Box<struct a::P>>::least')" q def "$subject::least"
done
prints 'source/a.cove:19:16: function Wrap::make: static int make()' q def 'struct a::Wrap<int>::make'
fails "'struct Wrap<int>' names more than one type: 'struct a::Wrap<int>', 'struct b::Wrap<int>'" \
    q def 'struct Wrap<int>::make'
fails "no declaration named 'struct c::Wrap<int>::make'" q def 'struct c::Wrap<int>::make'
for subject in 'struct Box<struct a::P>::first' first; do
    prints 'source/a.cove:27:9: method struct box::Box<struct a::P>::first: int first() const' q def "$subject"
done
fails "'struct Box<struct P>' names more than one type" q def 'struct Box<struct P>::first'
prints "$least" q def ABox::least
# The module before an instance is the function's, as before a typedef.
prints "$least" q def 'box::struct Box<struct a::P>::least'
fails "'struct Box<struct P>' names more than one type" q def 'box::struct Box<struct P>::least'
# An impl on a pointer to an instance is its container with every module path too, and a subject's instance before
# ` *` takes each path written in full or left out.
pq='source/b.cove:25:9: method struct box::Box<struct b::Q> *::pq: int pq() const'
for subject in pq 'struct Box<struct Q> *::pq' 'b::struct Box<struct Q> *::pq' 'struct box::Box<struct b::Q> *::pq'; do
    prints "$pq" q def "$subject"
done
fails "no declaration named 'struct Box<struct a::Q> *::pq'" q def 'struct Box<struct a::Q> *::pq'
cd ..
# The test build, which does not load `c`, spells `d`'s instance `struct Box<struct W>`, as the program's spells the C
# tag's: a subject is matched with every module path, the same in both indexes, so each instance keeps its own functions
# and notes, and the spelling both indexes give is an error naming the two; in the program alone it names the C one.
mkdir -p cross/source
printf '[project]\nname = "cross"\n' >cross/cove.project
printf 'struct W {\n    int w;\n};\n' >cross/source/w.h
cp spell/source/box.cove cross/source/box.cove
printf 'import box;\nimport c "w.h";\n\nimpl box::Box<struct W> {\n    int only_c() const {
        return 7;\n    }\n}\n' >cross/source/c.cove
cat >cross/source/d.cove <<'COVE'
import box;
import std::ops;

struct W {
    int z;
}

impl ops::Ord for W {
    int compare(const W *other) const {
        return self.z - other.z;
    }
}

typedef box::Box<W> DBox;
COVE
printf 'import c;\nimport d;\n\nint main() {\n    return 0;\n}\n' >cross/source/main.cove
cat >cross/source/d_test.cove <<'COVE'
import box;
import d;
import std::test;

[[test]]
void boxes() {
    box::Box<d::W> b = {};
    test::check(b.value.z == 0);
}
COVE
cd cross
only_c='source/c.cove:5:9: method struct box::Box<struct W>::only_c: int only_c() const'
fails "no declaration named 'struct Box<struct d::W>::only_c'" q def 'struct Box<struct d::W>::only_c'
prints "$least" q def 'struct Box<struct d::W>::least'
prints "$least
$(unmet 'struct box::Box<struct W>::least')" q def 'struct box::Box<struct W>::least'
prints "$only_c" q def 'struct box::Box<struct W>::only_c'
fails "'struct Box<struct W>' names more than one type: 'struct box::Box<struct W>', 'struct box::Box<struct d::W>'" \
    q def 'struct Box<struct W>::only_c'
rm source/d_test.cove
prints "$only_c" q def 'struct Box<struct W>::only_c'
# A test file's struct Box makes the test build's details spell d's instance `struct box::Box<struct W>`, the C
# instance's spelling with every module path; containers name each instance with every module path in every build, so
# the C instance has no `tf`, and the answer's container is a subject.
cat >source/e_test.cove <<'COVE'
import box;
import d;

struct Box {
    int b;
}

impl box::Box<d::W> {
    int tf() const {
        return 2;
    }
}
COVE
tf='source/e_test.cove:9:9: method struct box::Box<struct d::W>::tf: int tf() const'
for subject in tf 'struct Box<struct d::W>::tf' 'struct box::Box<struct d::W>::tf'; do
    prints "$tf" q def "$subject"
done
fails "no declaration named 'struct Box<struct W>::tf'" q def 'struct Box<struct W>::tf'
# The generic's keyword may be left out too.
prints "$tf" q def 'Box<struct d::W>::tf'
fails "'Box<struct W>' names more than one type: 'struct box::Box<struct W>', 'struct box::Box<struct d::W>'" \
    q def 'Box<struct W>::tf'
cd ..

# A typedef of a C struct, a module's or its header's, names too the functions of another module's impls on a
# declaration of the tag, which a call reaches after the definition's own (spec 2.4).
mkdir -p twin
printf 'struct foo;\n' >twin/decl.h
printf 'struct foo {\n    int x;\n};\n\ntypedef struct foo CFoo;\n' >twin/def.h
cat >twin/opaque.cove <<'COVE'
import c "decl.h";

impl struct foo {
    static int one() {
        return 1;
    }

    int two() const {
        return 2;
    }

    int three() const {
        return 3;
    }

    int four() const {
        return 4;
    }
}
COVE
cat >twin/main.cove <<'COVE'
import c "def.h";
import opaque;

typedef struct foo Bar;

impl struct foo {
    int two() const {
        return self.x;
    }

    static int four() {
        return 4;
    }
}

int main() {
    Bar b = { .x = 1 };
    CFoo *p = &b;

    return b.two() + b.three() + p.three() + b.four() + Bar::four() - 15;
}
COVE

for subject in Bar::three CFoo::three; do
    prints 'twin/opaque.cove:12:9: method struct foo::three: int three() const' q def "$subject" twin/main.cove
done

prints 'twin/main.cove:7:9: method struct foo::two: int two() const' q def Bar::two twin/main.cove
prints 'twin/opaque.cove:4:16: function struct foo::one: static int one()' q def Bar::one twin/main.cove
prints 'twin/main.cove:6:13: impl struct foo
twin/opaque.cove:3:13: impl struct foo' q impls Bar twin/main.cove

# A static function of the definition's impls hides no method of the declaration's: `b.four()` reaches the method,
# `Bar::four()` the static function.
prints 'twin/main.cove:11:16: function struct foo::four: static int four()
twin/opaque.cove:16:9: method struct foo::four: int four() const' q def Bar::four twin/main.cove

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

# A file no build loads is said to be, for a file subject and a place in it, rather than answered as empty; while a
# build's check stops, that it may be its; a file that does not exist, that it cannot be read.
echo 'int old() { return 1; }' >source/old.cove
unloaded="cove: error: 'source/old.cove' is in no build: neither 'cove check' nor 'cove check --tests' loads it"
fails "$unloaded" q outline source/old.cove
[ "$status" -eq 1 ]
fails "$unloaded" q def source/old.cove:1:5
echo 'struct Broken {' >source/broken_test.cove
fails "cove: error: no index holds 'source/old.cove': 'cove check --tests' stopped before name resolution; its errors \
are shown above" q outline source/old.cove
[[ $stderr == "source/broken_test.cove:1:"*"cove: error: no index holds"* ]]
rm source/old.cove source/broken_test.cove
fails "cove: error: cannot read 'source/none.cove'" q outline source/none.cove

# A body that does not parse is named after the answer, before the note for a check with errors.
callers_twice=$(q callers twice)
cp source/geo.cove geo.saved
printf '\nint broken() { return 1 +; }\n' >>source/geo.cove
prints "$callers_twice
note: source/geo.cove:37:5: the body of 'broken' does not parse, so its calls and uses are left out
note: 'cove check' found 1 error, shown on stderr, so answers may be incomplete
note: 'cove check --tests' found 1 error, shown on stderr, so answers may be incomplete" q callers twice
cp geo.saved source/geo.cove

# A check with errors still answers, with its diagnostics on stderr and a note naming it; one that stops before name
# resolution does not.
echo 'int wrong(Point q) { return q.z; }' >>source/main.cove
prints "$def_twice
note: 'cove check' found 1 error, shown on stderr, so answers may be incomplete" q def twice
[ "$(q def twice 2>&1 >/dev/null)" = "$("$COVE" check 2>&1 >/dev/null)" ]
cp main.saved source/main.cove

# The test build's errors, while the program's check is clean, and a test build that stops while the program indexes.
cp source/geo_test.cove geo_test.saved
echo 'int wrong(Point q) { return q.z; }' >>source/geo_test.cove
prints "$def_twice
note: 'cove check --tests' found 1 error, shown on stderr, so answers may be incomplete" q def twice
[ "$(q def twice 2>&1 >/dev/null)" = "$("$COVE" check --tests 2>&1 >/dev/null)" ]
echo 'struct Broken {' >>source/geo_test.cove
prints "$def_twice
note: 'cove check --tests' stopped before name resolution with 1 error, shown on stderr, so no answer comes from it" \
    q def twice
cp geo_test.saved source/geo_test.cove

# A walk of source/ that fails stops the test build, which says why, and the program's check still answers.
mkdir -p ext
ln -s ../ext source/one
ln -s ../ext source/two
prints "$def_twice
note: 'cove check --tests' stopped before name resolution with 1 error, shown on stderr, so no answer comes from it" \
    q def twice
[[ $(q def twice 2>&1 >/dev/null) == *"a second time; link a directory once"* ]]
# The walk's error is not the program's, whose check goes on to settle what a macro call's arguments name (spec 2.4).
printf 'static inline int once(int x) { return x; }\n#define once(x) (x)\n#define ID(x) x\n' >once.h
printf 'import c "../once.h";\n\nint main() {\n    int (*f)(int) = ID(once);\n\n    return f(0);\n}\n' >source/main.cove
prints "source/main.cove:4:24: in main: int (*f)(int) = ID(once);
note: 'cove check --tests' stopped before name resolution with 1 error, shown on stderr, so no answer comes from it" \
    q refs once
cp main.saved source/main.cove
rm source/one source/two once.h
cp source/geo.cove geo.saved
echo 'struct Broken {' >>source/geo.cove
fails 'source/geo.cove:36:1: error: struct body is never closed' q def twice
[ "$status" -eq 1 ]
# It shows the errors that stopped each check, as cove check does, in place of the line for a check with none.
[ "$stderr" = "$("$COVE" check 2>&1 >/dev/null; "$COVE" check --tests 2>&1 >/dev/null)" ]
cp geo.saved source/geo.cove
# Unsaved text that is not as --unsaved reads it: its error, not the line for a check that reported none.
fails "cove: error: '--unsaved' needs '<bytes> <path>' lines on stdin" q --unsaved def twice <<<'garbage'
[ "$stderr" = "$("$COVE" check --unsaved 2>&1 >/dev/null <<<'garbage')" ]
[[ $stderr != *'stopped before name resolution'* ]]

# A query leaves no temporary file behind, also when a check's process dies, which gives no answer, and the error
# names each check that died and how it ended. A temporary directory that is not one is said too.
mkdir -p tmp killed/source
TMPDIR=$PWD/tmp q def twice >/dev/null
[ -z "$(ls -A tmp)" ]
printf '[project]\nname = "killed"\n' >killed/cove.project
printf 'import c "stdio.h" pkg "fake";\n\nint main() {\n    return 0;\n}\n' >killed/source/main.cove
printf '#!/bin/sh\nkill -KILL $PPID\n' >killed/killer
chmod +x killed/killer
cd killed
PKG_CONFIG=./killer TMPDIR=../tmp fails \
    "cove: error: 'cove check' ended with Killed before it sent its results, so there is no answer" q def main
[ "$status" -eq 1 ]
[ -z "$(PKG_CONFIG=./killer "$COVE" query def main 2>/dev/null)" ]
printf 'import c "stdio.h" pkg "fake";\n\n[[test]]\nvoid passes() {\n}\n' >source/main_test.cove
PKG_CONFIG=./killer TMPDIR=../tmp fails "cove: error: 'cove check' ended with Killed before it sent its results, so \
there is no answer
cove: error: 'cove check --tests' ended with Killed before it sent its results, so there is no answer" q def main
[ "$status" -eq 1 ]
# A killed check's own pkg-config files stay, as nothing is left to remove them.
[ -z "$(find ../tmp -name 'cove-query-*')" ]
# Killing a query, as cove-mcp's timeout does, ends its checks too, and leaves no file of its own.
running() {
    local state
    state=$(cut -d' ' -f3 "/proc/$1/stat" 2>/dev/null) || true
    [ -n "$state" ] && [ "$state" != Z ]
}
printf '#!/bin/sh\necho $PPID >>checks\nexec sleep 10\n' >hang
chmod +x hang
PKG_CONFIG=./hang TMPDIR=../tmp "$COVE" query def main >/dev/null 2>&1 &
for _ in $(seq 300); do [ -f checks ] && [ "$(wc -l <checks)" = 2 ] && break; sleep 0.1; done
kill -KILL $!
for check in $(cat checks); do
    for _ in $(seq 30); do running "$check" || break; sleep 0.1; done

    if running "$check"; then
        echo "the check $check outlived its query" >&2
        exit 1
    fi
done
[ -z "$(find ../tmp -name 'cove-query-*')" ]
TMPDIR=$PWD/missing fails "cove: error: cannot start 'cove check': No such file or directory" q def main
[ "$status" -eq 1 ]
cd ..
rm -r killed tmp

# What a check prints on stderr as it runs comes in the checks' order, as when they run one after the other, although
# the program's check is the slower here.
mkdir -p ordered/source
printf '[project]\nname = "ordered"\n' >ordered/cove.project
printf 'import c "stdio.h" pkg "a";\n\nint main() {\n    return 0;\n}\n' >ordered/source/main.cove
printf 'import c "stdio.h" pkg "b";\n\n[[test]]\nvoid passes() {\n}\n' >ordered/source/main_test.cove
printf '#!/bin/sh\n[ "$3" = a ] && sleep 1\necho "pkg-config $1 $3" >&2\n' >ordered/slow
chmod +x ordered/slow
cd ordered
[ "$(PKG_CONFIG=./slow q def main 2>&1 >/dev/null)" = "pkg-config --cflags a
pkg-config --libs a
pkg-config --cflags b
pkg-config --libs b" ]
cd ..
rm -r ordered

# The calls Cove makes where no name is written, an operator of std::ops, a view's or a list's `s[i]` or `x[a:b]`, a string
# type's view, under a `%s` too where a copy has one there, or a lookup's key form: callers and callees count them as
# calls, on a line of their own after the spelled uses, by place, worded so that a reader opening the line does not look
# for the name; one on a `T` or a `K` calls through the trait; refs lists them after the names as written, saying so
# before the line. Each row is a subject, a kind and the answer's lines that start with `made.cove:` or two blanks,
# std's places written `std/<file>`.
cat >made.cove <<'COVE'
import std::string { Str, String };
import std::map { Map };
import std::list { List, Slice }; import std::heap { Heap };
import std::ops;
import std::hash;
import std::io;

struct Money {
    int cents;
}

impl ops::Eq for Money {
    bool equals(const Money *other) const {
        return self.cents == other.cents;
    }
}

impl ops::Ord for Money {
    int compare(const Money *other) const {
        return self.cents - other.cents;
    }
}

impl ops::Add for Money {
    Money add(const Money *other) const {
        return (Money){ self.cents + other.cents };
    }
}

size_t count(Str s) {
    return s.len;
}

bool has<K: hash::Hash + ops::Eq + ops::Key<Str>>(const Map<K, int> *m, const K *k) {
    return m.get(*k) != nullptr;
}

int same<T: ops::Eq>(const T *a, const T *b) {
    return *a == *b;
}

int strings(const String *name) {
    size_t n = count(*name);
    int eq = *name == "x";
    Map<String, int> m = {};
    const int *got = m.get(*name);

    return (int)n + eq + (got != nullptr) + has(&m, name);
}

int slices() {
    int a[3] = { 1, 2, 3 };
    Slice<int> s = a;
    Slice<int> part = s[1:2];
    Slice<int> rest = s[1:];

    return s[0] + (int)part.len + (int)rest.len;
}

int money() {
    Money x = { 1 };
    Money y = x + x;

    return (x == y) + (x < y) + x.equals(&y) + same(&x, &y);
}

int main() {
    String name = {};

    return strings(&name) + slices() + money();
}

int views(Str s) {
    Str part = s[1:2];
    Str rest = s[1:];

    return s[0] + (int)part.len + (int)rest.len;
}

int lists(const List<int> *constant) {
    List<int> list = *constant;
    Slice<int> rest = list[1:];

    return list[0] + (*constant)[0] + (int)rest.len + total(list);
}

int total(Slice<const int> items) {
    return (int)items.len;
}

void shown(const String *name, Str text) {
    io::printf("%s %.3s %s\n", *name, *name, text);
}

void each<T>(T x) {
    io::printf("%s\n", x);
}

void number<T>(T x) {
    io::printf("%d\n", x);
}

void plain<T>(T x) {
    io::printf("%s\n", x);
}

void copies(const String *name) {
    each(*name);
    number(1);
    plain<const char *>("text");
    view<Str>("text");
}

/** Never copied for a string type other than `Str`, whose text calls nothing. */
void view<T>(T x) {
    io::printf("%s\n", x);
}

int heaps(const Heap<int> *heap) {
    return (int)(*heap)[0:1].len;
}
COVE
w='where no name is written (an operator, a subscript or a conversion)'
made_rows=(
    "String::AsStr::as_str|callers|made.cove:42:5: function strings: calls on lines 43, 44 $w
made.cove:91:6: function shown: calls on line 92 $w
made.cove:95:6: function each: calls through trait 'AsStr' on line 96, which may call another impl"
    "Str::Eq::equals|callers|made.cove:38:5: function same: calls through trait 'Eq' on line 39, which may call another impl
made.cove:42:5: function strings: calls on line 44 $w"
    "String::Key::key|callers|made.cove:34:6: function has: calls through trait 'Key' on line 35, which may call another impl
made.cove:42:5: function strings: calls on line 46 $w"
    "Slice::at|callers|made.cove:51:5: function slices: calls on line 57 $w"
    "Slice::slice|callers|made.cove:51:5: function slices: calls on line 54 $w
made.cove:119:5: function heaps: calls on line 120 $w"
    "Slice::slice_from|callers|made.cove:51:5: function slices: calls on line 55 $w
made.cove:80:5: function lists: calls on line 82 $w"
    "Str::at|callers|made.cove:73:5: function views: calls on line 77 $w"
    "List::at_mut|callers|made.cove:80:5: function lists: calls on line 84 $w"
    "List::at|callers|made.cove:80:5: function lists: calls on line 84 $w"
    "List::AsSliceMut::as_slice_mut|callers|made.cove:80:5: function lists: calls on line 82 $w"
    "List::AsSlice::as_slice|callers|made.cove:80:5: function lists: calls on line 84 $w"
    "Heap::AsSlice::as_slice|callers|made.cove:119:5: function heaps: calls on line 120 $w"
    "Money::Add::add|callers|made.cove:60:5: function money: calls on line 62 $w"
    "Money::Ord::compare|callers|made.cove:60:5: function money: calls on line 64 $w"
    "Money::Eq::equals|callers|made.cove:60:5: function money: calls on line 64
made.cove:38:5: function same: calls through trait 'Eq' on line 39, which may call another impl
made.cove:60:5: function money: calls on line 64 $w"
    "strings|callees|made.cove:42:5: function strings: int strings(const String *name)
  made.cove:30:8: function count: size_t count(Str s)
  std/map: method Map::get: inline const V *get(L key) const
  made.cove:34:6: function has: bool has<K: hash::Hash + ops::Eq + ops::Key<Str>>(const Map<K, int> *m, const K *k)
  std/string: method String::AsStr::as_str: calls on lines 43, 44 $w
  std/string: method Str::Eq::equals: calls on line 44 $w
  std/string: method String::Key::key: calls on line 46 $w"
    "has|callees|made.cove:34:6: function has: bool has<K: hash::Hash + ops::Eq + ops::Key<Str>>(const Map<K, int> *m, const K *k)
  std/map: method Map::get: inline const V *get(L key) const
  std/ops: method Key::key: calls on line 35 $w"
    "slices|callees|made.cove:51:5: function slices: int slices()
  std/slice: method Slice::slice: calls on line 54 $w
  std/slice: method Slice::slice_from: calls on line 55 $w
  std/slice: method Slice::at: calls on line 57 $w"
    "views|callees|made.cove:73:5: function views: int views(Str s)
  std/string: method Str::slice: calls on line 74 $w
  std/string: method Str::slice_from: calls on line 75 $w
  std/string: method Str::at: calls on line 77 $w"
    "lists|callees|made.cove:80:5: function lists: int lists(const List<int> *constant)
  made.cove:87:5: function total: int total(Slice<const int> items)
  std/list: method List::AsSliceMut::as_slice_mut: calls on line 82 $w
  std/slice: method Slice::slice_from: calls on line 82 $w
  std/list: method List::at_mut: calls on line 84 $w
  std/list: method List::at: calls on line 84 $w
  std/list: method List::AsSlice::as_slice: calls on line 84 $w"
    "money|callees|made.cove:60:5: function money: int money()
  made.cove:13:10: method Money::Eq::equals: bool equals(const Money *other) const
  made.cove:38:5: function same: int same<T: ops::Eq>(const T *a, const T *b)
  made.cove:25:11: method Money::Add::add: calls on line 62 $w
  made.cove:13:10: method Money::Eq::equals: calls on line 64 $w
  made.cove:19:9: method Money::Ord::compare: calls on line 64 $w"
    "same|callees|made.cove:38:5: function same: int same<T: ops::Eq>(const T *a, const T *b)
  std/ops: method Eq::equals: calls on line 39 $w"
    "Money::Eq::equals|refs|made.cove:64:35: in money: return (x == y) + (x < y) + x.equals(&y) + same(&x, &y);
made.cove:39:15: in same: called $w: return *a == *b;
made.cove:44:20: in strings: called $w: int eq = *name == \"x\";
made.cove:64:15: in money: called $w: return (x == y) + (x < y) + x.equals(&y) + same(&x, &y);"
    "Slice::at|refs|made.cove:57:13: in slices: called $w: return s[0] + (int)part.len + (int)rest.len;"
)
# made_answer KIND SUBJECT: the answer's lines in made.cove and under a callee, std's places written `std/<file>`.
made_answer() {
    q "$1" "$2" made.cove | grep -E '^(made\.cove:|  )' | sed -E 's#[^ ]*/std/([a-z_/]+)\.cove:[0-9]+:[0-9]+#std/\1#'
}
for row in "${made_rows[@]}"; do
    IFS='|' read -r subject kind _ <<<"$row"
    prints "${row#*|*|}" made_answer "$kind" "$subject"
done

# cove-mcp: the MCP stdio transport, a tool per kind over cove query.
if command -v python3 >/dev/null; then
    cat >requests.txt <<'JSON'
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"test","version":"1"}}}
{"jsonrpc":"2.0","method":"notifications/initialized"}
{"jsonrpc":"2.0","id":2,"method":"tools/list"}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"cove_callers","arguments":{"subject":"twice"}}}
{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"cove_def","arguments":{"subject":"twise"}}}
{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"cove_nothing","arguments":{}}}
{"jsonrpc":"2.0","id":6,"method":"resources/list"}
not json
[{"jsonrpc":"2.0","id":8,"method":"ping"}]
5
{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"cove_def","arguments":[1]}}
{"jsonrpc":"2.0","id":10,"method":"tools/call","params":[1]}
{"jsonrpc":"2.0","id":11,"method":"tools/call","params":{"name":["cove_def"],"arguments":{"subject":"twice"}}}
{"jsonrpc":"2.0","id":12,"method":"tools/call","params":{"name":"cove_def","arguments":{"subject":7}}}
{"jsonrpc":"2.0","id":13,"method":"ping"}
{"jsonrpc":"2.0","id":16,"method":"tools/call","params":{"name":"cove_def","arguments":{}}}
JSON
    COVE="$COVE" timeout 120 python3 "$repo/tools/cove_mcp.py" <requests.txt >answers.txt
    q callers twice >callers.txt
    python3 - answers.txt callers.txt <<'PY'
import json, sys

answers = [json.loads(line) for line in open(sys.argv[1])]
callers = open(sys.argv[2]).read()
assert [a["id"] for a in answers] == [1, 2, 3, 4, 5, 6, None, None, None, 9, 10, 11, 12, 13, 16], answers
assert answers[0]["result"] == {"protocolVersion": "2025-06-18", "capabilities": {"tools": {}},
                                "serverInfo": {"name": "cove", "version": "1"}}, answers[0]
names = [tool["name"] for tool in answers[1]["result"]["tools"]]
assert names == ["cove_def", "cove_show", "cove_refs", "cove_callers", "cove_callees", "cove_impls", "cove_outline"]
assert answers[2]["result"] == {"content": [{"type": "text", "text": callers}], "isError": False}, answers[2]
assert answers[3]["result"]["isError"] and "no declaration named 'twise'" in answers[3]["result"]["content"][0]["text"]
assert answers[4]["error"]["code"] == -32602 and answers[4]["error"]["message"] == "unknown tool 'cove_nothing'"
assert answers[5]["error"]["code"] == -32601 and answers[6]["error"]["code"] == -32700
# A batch and a value that is no object are invalid requests; malformed params of a call are invalid params.
assert [a["error"]["code"] for a in answers[7:13]] == [-32600, -32600, -32602, -32602, -32602, -32602], answers
assert answers[13]["result"] == {}, answers[13]
assert answers[14]["error"] == {"code": -32602, "message": "arguments must hold a subject"}, answers[14]
PY

    # cove runs with no stdin of its own, so a cove that reads stdin cannot take the requests after its call.
    printf '#!/bin/sh\ncat\n' >reads-stdin
    chmod +x reads-stdin
    { echo '{"jsonrpc":"2.0","id":14,"method":"tools/call","params":{"name":"cove_def","arguments":{"subject":"x"}}}'
      echo '{"jsonrpc":"2.0","id":15,"method":"ping"}'; } |
        COVE=$PWD/reads-stdin timeout 120 python3 "$repo/tools/cove_mcp.py" >answers.txt
    prints '{"jsonrpc": "2.0", "id": 14, "result": {"content": [{"type": "text", "text": ""}], "isError": false}}
{"jsonrpc": "2.0", "id": 15, "result": {}}' cat answers.txt

    # A file as the path, with COVE relative to the directory the server starts in, here source/, and a file in the
    # subject relative to the path's directory, as the answers spell it.
    call() {
        echo "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"$1\",\"arguments\":$2}}"
    }
    { call cove_callers "{\"subject\":\"twice\",\"path\":\"$PWD/one.cove\"}"
      call cove_def "{\"subject\":\"one.cove:6:12\",\"path\":\"$PWD/one.cove\"}"; } |
        (cd source && COVE=$(realpath --relative-to=. "$COVE") timeout 120 python3 "$repo/tools/cove_mcp.py") >answer.txt
    python3 -c 'import json, sys; [print(json.loads(a)["result"]["content"][0]["text"], end="") for a in open(sys.argv[1])]' \
        answer.txt >text.txt
    prints 'one.cove:5:5: function main: calls on line 6
one.cove:1:5: function twice: int twice(int x)' cat text.txt

    # A relative COVE is the one of the checkout holding the path, the nearest directory with a `.git` entry, when it
    # has one built; else the server's, with a note naming it.
    here=$(pwd -P)
    mkdir -p server/bin checkout/bin
    ln -s "$COVE" server/bin/cove
    touch checkout/.git
    cp one.cove checkout/
    text() {
        (cd server && COVE=bin/cove timeout 120 python3 "$repo/tools/cove_mcp.py") |
            python3 -c 'import json, sys; print(json.loads(sys.stdin.readline())["result"]["content"][0]["text"], end="")'
    }
    call cove_callers "{\"subject\":\"twice\",\"path\":\"$here/checkout/one.cove\"}" | text >text.txt
    prints "one.cove:5:5: function main: calls on line 6
note: answered by $here/server/bin/cove and its std, as $here/checkout has none built" cat text.txt
    ln -s "$COVE" checkout/bin/cove
    call cove_callers "{\"subject\":\"twice\",\"path\":\"$here/checkout/one.cove\"}" | text >text.txt
    prints 'one.cove:5:5: function main: calls on line 6' cat text.txt

    # Of several relative coves, the checkout's first built since its last change under src/ answers, else the
    # newest, with a note that it is older.
    for name in old new; do
        printf '#!/bin/sh\necho %s\nexec "%s" "$@"\n' "$name" "$COVE" >checkout/bin/$name
        chmod +x checkout/bin/$name
    done
    touch -d '2000-01-01 00:00' checkout/bin/old
    touch -d '2000-01-03 00:00' checkout/bin/new
    answer() {
        call cove_callers "{\"subject\":\"twice\",\"path\":\"$here/checkout/one.cove\"}" |
            (cd server && COVE=bin/old:bin/new timeout 120 python3 "$repo/tools/cove_mcp.py") |
            python3 -c 'import json, sys; print(json.loads(sys.stdin.readline())["result"]["content"][0]["text"], end="")'
    }
    prints 'old
one.cove:5:5: function main: calls on line 6' answer
    # An editor's swap file under src/ is no change.
    mkdir checkout/src
    touch -d '2000-01-02 00:00' checkout/src/x.cpp
    touch checkout/src/.x.cpp.swp
    prints 'new
one.cove:5:5: function main: calls on line 6' answer
    touch checkout/src/x.cpp
    prints "new
one.cove:5:5: function main: calls on line 6
note: $here/checkout/bin/new was built before $here/checkout/src/x.cpp changed, so the answer may not be the current compiler's; build it again" answer

    # A COVE with an absolute entry runs its first entry, wherever the path is.
    call cove_callers "{\"subject\":\"twice\",\"path\":\"$here/checkout/one.cove\"}" |
        (cd server && COVE="$(realpath "$COVE"):/nonexistent/cove" timeout 120 python3 "$repo/tools/cove_mcp.py") |
        python3 -c 'import json, sys; print(json.loads(sys.stdin.readline())["result"]["content"][0]["text"], end="")' \
            >text.txt
    prints 'one.cove:5:5: function main: calls on line 6' cat text.txt
fi

# An unsaved entry file that is not saved is checked.
mv source/main.cove main.unsaved
prints 'source/main.cove:3:5: function total: int total(const Point *p)' \
    "$COVE" query --unsaved def total < <(echo "$(wc -c <main.unsaved) source/main.cove"; cat main.unsaved)
mv main.unsaved source/main.cove

# A single file in a directory with a space in its name is named so that a shell reads it back.
mkdir "my dir"
cp source/geo.cove "my dir/one.cove"
echo 'int wrong(Point q) { return q.z; }' >>"my dir/one.cove"
prints "my dir/one.cove:33:5: function twice: int twice<T: Area>(const T *shape)
note: 'cove check \"my dir/one.cove\"' found 1 error, shown on stderr, so answers may be incomplete" \
    q def twice "my dir/one.cove"
rm -r "my dir"

# A library with tests: only the test build is checked.
rm source/main.cove
prints 'source/geo_test.cove:7:19: in sums: test::check(p.sum() == 3);' q refs Point::sum
echo 'int wrong(Point q) { return q.z; }' >>source/geo_test.cove
prints "source/geo_test.cove:7:19: in sums: test::check(p.sum() == 3);
note: 'cove check --tests' found 1 error, shown on stderr, so answers may be incomplete" q refs Point::sum
cp geo_test.saved source/geo_test.cove
echo 'int old() { return 1; }' >source/old.cove
fails "cove: error: 'source/old.cove' is in no build: 'cove check --tests' does not load it" q outline source/old.cove
rm source/old.cove

# With neither an entry file nor test files, the program's check says what is missing, as cove check does.
rm source/geo_test.cove
fails "cove: error: cannot find entry file 'source/main.cove'" q refs Point::sum
[ "$status" -eq 1 ]
[[ $stderr != *'stopped before name resolution'* ]]
