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
