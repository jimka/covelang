# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove fmt (docs/build/commands.md, Formatting): in a project every file of source/, test files and files main does not
# import included; --check, --print and --unsaved; nothing formatted when the program does not parse; the options'
# errors; --libraries; a file alone, without the modules beside it; and a module with target files.

mkdir -p fmt/source fmt/lib
cd fmt
printf '[project]\nname = "fmt"\n' >cove.project
cat >source/main.cove <<'COVE'
import shapes;

int main(void) {
  return shapes::sides()+0;
}
COVE
cat >source/util.cove <<'COVE'
int twice(int v) {
    if (v) return v*2;
    return 0;
}
COVE
# No std module, so that --libraries below formats only lib/'s.
cat >source/util_test.cove <<'COVE'
import util;

[[test]] void twice_doubles(void) {
  int four = util::twice(2)+0;
  (void)four;
}
COVE
cat >lib/shapes.cove <<'COVE'
int sides(void) {
  return 4;
}
COVE
export COVE_PATH=$PWD/lib

formatted_util='int twice(int v) {
    if (v) {
        return v * 2;
    }

    return 0;
}'

# --check lists the files that would change, sorted, fails, and writes nothing; the library module is not one.
before=$(cat source/main.cove source/util.cove source/util_test.cove lib/shapes.cove)
fails '' "$COVE" fmt --check
prints 'source/main.cove
source/util.cove
source/util_test.cove' bash -c "'$COVE' fmt --check || true"
[ "$(cat source/main.cove source/util.cove source/util_test.cove lib/shapes.cove)" == "$before" ]

# --print prints one file's text and writes nothing; --unsaved formats the text on stdin instead of the file's.
prints "$formatted_util" "$COVE" fmt --print source/util.cove
grep -q 'v\*2' source/util.cove
unsaved='int twice(int v) {
return v+v;
}'
prints 'int twice(int v) {
    return v + v;
}' bash -c "printf '%s %s\n%s' ${#unsaved} '$PWD/source/util.cove' '$unsaved' | '$COVE' fmt --unsaved --print '$PWD/source/util.cove'"

# The options' errors.
fails "'--check' and '--print' exclude each other" "$COVE" fmt --check --print source/util.cove
[ "$status" -eq 2 ]
fails "'cove fmt --unsaved' needs '--print FILE': it never writes a file the editor has not saved" "$COVE" fmt --unsaved
[ "$status" -eq 2 ]
fails "'source/missing.cove' is not a file cove fmt formats in this run" "$COVE" fmt --print source/missing.cove

# A syntax error anywhere formats nothing.
cp source/util.cove util.saved
printf 'int broken( {\n' >>source/util.cove
cp source/util.cove util.broken
fails "cove: note: nothing is formatted: cove fmt needs a program that parses" "$COVE" fmt
[[ $stderr == *"error:"* ]]
cmp source/util.cove util.broken
grep -q 'shapes::sides()+0' source/main.cove
mv util.saved source/util.cove

# cove fmt rewrites the three files of source/ and prints their paths; then everything is formatted.
prints 'source/main.cove
source/util.cove
source/util_test.cove' "$COVE" fmt
prints "$formatted_util" cat source/util.cove
grep -q '    int four = util::twice(2) + 0;' source/util_test.cove
prints '' "$COVE" fmt --check
grep -q '^  return 4;' lib/shapes.cove

# --libraries formats the module of COVE_PATH too.
prints "$PWD/lib/shapes.cove" "$COVE" fmt --libraries
grep -q '^    return 4;' lib/shapes.cove

# A file outside a project: that file only, not the module beside it that it imports.
mkdir ../alone
cd ../alone
printf 'import helper;\n\nint main(void) {\nreturn helper::one();\n}\n' >main.cove
printf 'int one(void) {\nreturn 1;\n}\n' >helper.cove
prints 'main.cove' "$COVE" fmt main.cove
grep -q '^    return helper::one();' main.cove
grep -q '^return 1;' helper.cove

# A module with target files: the file this run's target picks is formatted, and each other one is named, not read.
mkdir -p ../targets/source
cd ../targets
printf '[project]\nname = "targets"\n' >cove.project
host=$(uname -m)
other=riscv64
[ "$host" != riscv64 ] || other=x86_64
printf 'import fast;\nimport std::io;\n\nint main(void) {\n    return fast::one();\n}\n' >source/main.cove
printf 'int one(void) {\nreturn 1;\n}\n' | tee source/fast.cove source/fast.$other.cove >source/fast.$host.cove
mkdir source/std
printf 'int x;\n' | tee source/if.cove source/fast.txt ../outside.cove >source/std/io.cove
"$COVE" fmt >out 2>err
[ "$(cat out)" == "source/fast.$host.cove" ]
for file in fast.cove fast.$other.cove; do
    grep -qF "note: 'source/$file' is not formatted: module 'fast' of this run is 'source/fast.$host.cove' \
(spec 2.7)" err
done
grep -qF "note: 'source/if.cove' is not formatted: 'if' is not a valid module name segment" err
grep -qF "note: 'source/std/io.cove' is not formatted: the name 'std' is reserved for system modules" err
fails "'source/fast.txt' is not formatted: it is not a '.cove' file" "$COVE" fmt --print source/fast.txt
fails "'../outside.cove' is not formatted: it is not under the source root 'source'" "$COVE" fmt --print ../outside.cove
grep -q '^return 1;' source/fast.cove
grep -q '^return 1;' source/fast.$other.cove
fails "cove: error: 'source/fast.$other.cove' is not formatted: module 'fast' of this run is" \
    "$COVE" fmt --print source/fast.$other.cove

# The notes follow formatting, so an error comes first: the editor shows cove's first line of stderr.
printf 'int broken( {\n' >>source/main.cove
fails "nothing is formatted" "$COVE" fmt
[[ $stderr == source/main.cove:* && $stderr != *"is not formatted:"* ]]

# The body of a loop macro (spec 2.4) gets braces and its indentation as that of a `for`.
mkdir -p ../loops/source
cd ../loops
printf '[project]\nname = "loops"\n' >cove.project
printf '#define EACH(i, n) for (int i = 0; i < (n); i++)\n' >source/loops.h
printf 'import c "loops.h";\n\nint sum(int n) {\n    int s = 0;\n    EACH(i,3) s+=i;\n    EACH(i, 3){s += i;}\n    EACH(i, n)
  EACH(j, i) *&s += j;\n    if (n) EACH(i, 2) s--; else s++;\n    EACH(i, 3);\n    return s;\n}\n' >source/sum.cove
prints 'import c "loops.h";

int sum(int n) {
    int s = 0;

    EACH(i, 3) {
        s += i;
    }

    EACH(i, 3) {
        s += i;
    }

    EACH(i, n) {
        EACH(j, i) {
            *&s += j;
        }
    }

    if (n) {
        EACH(i, 2) {
            s--;
        }
    } else {
        s++;
    }

    EACH(i, 3);

    return s;
}' "$COVE" fmt --print source/sum.cove

# Each comment documents after formatting what it documented before, and one that documents nothing still does: the
# index names the same comments for the same names.
mkdir ../docs
cd ../docs
cat >main.cove <<'COVE'
import c "stdlib.h";

[[doc(abs)]]; // The absolute value.
struct Point { int x; int y; }; // a point on the screen
enum Color { RED, GREEN } // a color
int twice(int v) { return v /* any */ * 2; } // doubles v
typedef struct { int k; } Key; // a key
enum { MAX = 8 }; // the most entries
enum { LOW = 1, HIGH = 2 }; // the lowest
int width; int height; // in pixels
/** Halves v, rounding down. */
int half(int v)
{ // v is never negative here
    return v / 2;
}
/** Does nothing. */
void none(void)
{} // nothing to do
void nothing(void)
{} // here neither
struct Size // a size
{ // in points
    union { int wide; float exact; }; // how wide
    int tall; int deep; // from the top
    compose Point corner; int depth; // the nearest corner
};
struct Pair<T> { T a; T b; }
; // not about Pair
impl Point { int left(void) const { return self.x; } int top(void) const { return self.y; } } // the left edge
impl<T> Pair<T> { T first(void) const { return self.a; } } // for every T
trait Shape { int area(void) const; } // what has an area
int count(int n, // how many
          int step) { int sum = 0; int i = 0; // counts down
    again: i++; sum += step; // once for each
    for (int k = 0; k < 2; k++) { sum++; } // twice more
    if (i < n) { goto again; } // not about a declaration
    i++; sum++; // nor this
    return sum; } // nor this
COVE

# The name and the text of each doc comment on one line that the index gives.
doc_texts() {
    "$COVE" check --index main.cove | awk -F '\t' '$1 == "doc" && NF == 7 { print $2, $3, $4, $5, $6, $7 }' |
        while read -r name_line name line col last end; do
            [ "$line" -ne "$last" ] || echo "$(sed -n "${name_line}p" main.cove | cut -c "$name-" | grep -oE '^\w+')" \
                "$(sed -n "${line}p" main.cove | cut -c "$col-$((end - 1))")"
        done | sort
}
before=$(doc_texts)
[ "$(wc -l <<<"$before")" -eq 21 ]
prints main.cove "$COVE" fmt main.cove
[ "$(doc_texts)" == "$before" ]

# A doc statement keeps the comment at the end of its line, which the declaration after it there then loses.
cat >main.cove <<'COVE'
import c "stdlib.h";

[[doc(abs)]]; int z = 0; // The absolute value.
COVE
prints main.cove "$COVE" fmt main.cove
grep -qxF '[[doc(abs)]];    // The absolute value.' main.cove
"$COVE" check main.cove

# Sorting imports (docs/build/commands.md, Sorting imports): what --only-imports makes of an import section, which it
# reads alike when it sorts its own result.
mkdir -p ../sort/ext
cd ../sort

for module in a b c app util ext/glfw; do
    printf 'int %s_v;\n' "$(basename $module)" >$module.cove
done

printf 'int x;\nint y;\nint A;\nint B;\nint a;\nint a1;\nint a01;\nint int8_t_;\nint int16_t_;\n' >m.cove
printf 'int one;\nint Two;\nint two;\n' >app.cove
printf '#define __a 1\n#define __b 2\n' | tee a.h b.h >h.h

sorts() {
    printf '%b' "$1" >main.cove
    prints "$(printf '%b' "$2")" "$COVE" fmt --only-imports --print main.cove main.cove
    printf '%b' "$2" >sorted.txt
    "$COVE" fmt --only-imports --print main.cove main.cove | cmp - sorted.txt
    "$COVE" fmt --only-imports main.cove >/dev/null
    prints '' "$COVE" fmt --only-imports --check main.cove
}

cat >before.txt <<'COVE'
// Notes on the file.
import util;
import c "b.h";
/* The application */
// for its tables
import app {
    two,
    one,
    Two
};
// Texts

import std::io { printf, File, open_file as open };
import ext::glfw;
import std::error;  // Error
import c "a.h";

// Passed on.

export { util::util_v, app::two };
// its errors too
export std::io;
export app;
COVE
cat >after.txt <<'COVE'
// Notes on the file.

// Texts

import std::error;    // Error
import std::io { File, open_file as open, printf };

import ext::glfw;

/* The application */
// for its tables
import app {
    Two,
    one,
    two
};
import util;

import c "b.h";
import c "a.h";

// Passed on.

// its errors too
export std::io;
export app;
export { app::two, util::util_v };
COVE
sorts "$(<before.txt)\n" "$(<after.txt)\n"
sorts "$(<after.txt)\n" "$(<after.txt)\n"
sorts 'int x;\n' 'int x;\n'

# The comments above the first import stay at the top of the file, with a blank line below them where another import
# becomes the first; a /* … */ comment below them heads its section.
head='// license\n\n/** The module. */\n\n// notes\n'
sorts "${head}import b;\nimport a;\n" "${head}\nimport a;\nimport b;\n"
sorts "${head}import a;\nimport b;\n" "${head}import a;\nimport b;\n"
sorts '// license\n\n/* Group */\nimport b;\nimport std::io;\n' '// license\n\nimport std::io;\n\n/* Group */\nimport b;\n'
sorts '#!/usr/bin/env cove\nimport b;\nimport a;\n' '#!/usr/bin/env cove\n\nimport a;\nimport b;\n'
sorts '/* license */ /* about b\n */ import b;\nimport a;\n' 'import a;\n/* license */ /* about b\n */ import b;\n'

# A `//` comment belongs to the line below it or before it, a /* … */ comment to the group below it.
sorts 'import b;\n// for a\n// two\nimport a;\n' '// for a\n// two\nimport a;\nimport b;\n'
sorts 'import b;\nimport m;\n// Heading\n\nimport c;\n' '// Heading\n\nimport b;\nimport c;\nimport m;\n'
sorts 'import b;\n/* G1 */\nimport m;\n/* G2 */\nimport a;\n' '/* G1 */\n/* G2 */\nimport a;\nimport b;\nimport m;\n'
sorts 'import b;\n// one\n/* two */\n// three\nimport a;\n' '// one\n/* two */\n// three\nimport a;\nimport b;\n'
sorts 'import m;\nimport b;\n\n// about m\nexport { m::x };\nexport b;\n' \
    'import b;\nimport m;\n\nexport b;\n// about m\nexport { m::x };\n'
sorts 'import b; import m; // why\nimport a;\n' 'import a;\nimport b;\nimport m;    // why\n'
sorts 'import b; /* spans\nlines */\nimport a;\n' 'import a;\nimport b; /* spans\nlines */\n'
sorts 'import b;\n\nimport a;\n' 'import a;\nimport b;\n'
sorts 'import b; import a;\n' 'import a;\nimport b;\n'
# A comment with code after it on its line goes with that code, as in every line cove fmt splits.
sorts 'import b; /* x */ import a;\n' '/* x */ import a;\nimport b;\n'
sorts 'import b; /* x */ /* y\n*/ import a;\n' '/* y\n*/ import a;\nimport b;    /* x */\n'
sorts 'import b;\nimport a; /* x */ int x;\n' 'import a;\nimport b;\n\n/* x */ int x;\n'

# The names of a list: uppercase, then lowercase, digits by their value; the commas stay; a comment keeps the order.
sorts 'import m { int16_t_, a1, int8_t_, a01, B, a, A };\n' 'import m { A, B, a, a01, a1, int8_t_, int16_t_ };\n'
sorts 'import m { y, x, };\n' 'import m { x, y, };\n'
sorts 'import m { y, /* why */ x };\n' 'import m { y, /* why */ x };\n'
sorts 'import c "h.h" { __b, __a } link "m";\n' 'import c "h.h" { __a, __b } link "m";\n'

# Export lines: modules, then headers, then lists by their names, whatever blanks stand between them.
sorts 'import b;\nimport m;\nimport c "b.h";\n\nexport c "b.h";\nexport { b::b_v };\nexport m;\n' \
    'import b;\nimport m;\n\nimport c "b.h";\n\nexport m;\nexport c "b.h";\nexport { b::b_v };\n'
sorts 'import m;\n\nexport { m::a,m::y };\nexport { m::a, m::x };\nexport { m :: A };\n' \
    'import m;\n\nexport { m::A };\nexport { m::a, m::x };\nexport { m::a, m::y };\n'

# Nothing below the imports is read or changed, but for one blank line above it.
sorts 'import b;\nimport a; int x;\n' 'import a;\nimport b;\n\nint x;\n'
sorts 'import b;\nimport a;\n\n\n  int main(void) {return "x }\n' 'import a;\nimport b;\n\n  int main(void) {return "x }\n'

# --sort-imports formats the file too, and --check, with either option or none, then finds nothing to change; plain
# cove fmt never moves an import or a name.
sed 's/;  \/\//; \/\//' before.txt >main.cove
printf 'int  v;\n' >>main.cove
"$COVE" fmt main.cove >/dev/null
[ "$(grep -n '^import util;$' main.cove)" == 2:'import util;' ]
grep -qxF 'import std::io { printf, File, open_file as open };' main.cove
prints main.cove "$COVE" fmt --sort-imports main.cove
printf '\nint v;\n' | cat after.txt - | cmp - main.cove

for option in '' --sort-imports --only-imports; do
    prints '' "$COVE" fmt --check $option main.cove
done

# Comments line up within the import section and within the code, not across its end, so the blank line that the sort
# puts there, or lines that it moves, leave no comment in another column, and a comment belongs to the same line
# whichever option sorts first.
while IFS='|' read -r input expected; do
    for first in '' --only-imports; do
        printf "$input" >main.cove
        "$COVE" fmt $first main.cove >/dev/null
        "$COVE" fmt --sort-imports main.cove >/dev/null
        printf "$expected" | diff - main.cove

        for option in '' --sort-imports --only-imports; do
            prints '' "$COVE" fmt --check $option main.cove
        done
    done
done <<'EOF'
import b;\nimport a; // long\nint q; // w\n|import a;    // long\nimport b;\n\nint q;    // w\n
import a; // why it is\nint q = 1; // w\n|import a;    // why it is\n\nint q = 1;    // w\n
import app; // one\nimport b; // two\n|import app;    // one\nimport b;      // two\n
import b; /* x */ import a;\n|/* x */ import a;\nimport b;\n
EOF

# --only-imports needs only the imports to be read, and --sort-imports a program that parses. The last one given wins.
printf 'import b;\nimport a;\nint x = ;\n' >main.cove
cp main.cove broken.cove
fails 'cove: note: nothing is formatted: cove fmt needs a program that parses' "$COVE" fmt --only-imports --sort-imports main.cove
cmp main.cove broken.cove
status=0
"$COVE" fmt --check --only-imports main.cove >out || status=$?
[ "$status $(<out)" == '1 main.cove' ]
prints main.cove "$COVE" fmt --sort-imports --only-imports main.cove
printf 'import a;\nimport b;\n\nint x = ;\n' | cmp - main.cove
printf 'import b;\nimport nope;\nimport a;\n' >main.cove
fails "cove: note: no imports are sorted: cove fmt --only-imports needs every import read and its module found" \
    "$COVE" fmt --only-imports main.cove
[[ $status == 1 && $stderr == "main.cove:2:1: error: cannot find module 'nope'"* ]]
