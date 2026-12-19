# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The run test's modules (spec 3.4, 3.8): static functions called through a typedef, Cove's or a header's, of a vector,
# matrix or scalar type, each to the impl's function whatever typedef names its type.
run=$(dirname "$0")/../run/vector_statics
cp "$run/main.cove" "$run/linear.cove" "$run/geometry.cove" "$run/lanes.h" source/
rm -rf source/net
prints "$(cat "$run/expected.txt")" "$COVE" run --cflag -pedantic-errors --cflag -Werror

main=build/debug/c/main.c
grep -qF 'geometry__float_x4x4__identity()' $main
grep -qF 'geometry__float_x4x4__scale(2)' $main
grep -qF 'geometry__float_x3__splat(3)' $main
grep -qF 'geometry__float_x4__splat(4)' $main
grep -qF 'geometry__int__first()' $main
# Counted by occurrence: both `lanes` calls are on one line.
[ "$(grep -oF 'geometry__float_x3__geometry__Origin__origin()' $main | wc -l)" -eq 2 ]
[ "$(grep -oF 'geometry__unsigned_long__lanes()' $main | wc -l)" -eq 2 ]

# The index keeps a `static` line at each name written before `::`, for each static function `T::f` reaches there,
# which completion offers after it: `Mat4f` only `float<4,4>`'s, and `size_t` and `uint64_t`, one type, the same
# function at each.
out=$("$COVE" check --index | tr '\t' '|')
grep -qF 'static|source/main.cove|12|15|identity|source/geometry.cove|12|18|' <<<"$out"
grep -qF 'static|source/main.cove|13|25|scale|source/geometry.cove|16|18|' <<<"$out"
grep -qF 'static|source/main.cove|14|31|splat|source/geometry.cove|22|18|' <<<"$out"
grep -qF 'static|source/main.cove|15|31|origin|source/geometry.cove|28|17|' <<<"$out"
grep -qF 'static|source/main.cove|20|32|first|source/geometry.cove|40|18|' <<<"$out"
grep -qF 'static|source/main.cove|20|48|lanes|source/geometry.cove|46|19|' <<<"$out"
grep -qF 'static|source/main.cove|20|73|lanes|source/geometry.cove|46|19|' <<<"$out"
grep -qF 'static|source/main.cove|17|16|splat|source/geometry.cove|34|21|' <<<"$out"
! grep -qF 'static|source/main.cove|12|15|splat|' <<<"$out"

# A struct's typedefs, `Self` and a header's typedef of a struct get the lines too: `Pt::` and `FILE::` where they are
# written, `Self::` in the impl on `Spot`.
cat >source/points.cove <<'COVE'
// A struct named by two typedefs, one only as an impl head that `Self::` names, and a header's typedef of a struct.
import c "stdio.h";

struct Point {
    int x;
}

typedef Point Pt;
typedef Point Spot;

impl Spot {
    static Point origin() {
        return Self::at(0);
    }

    static Point at(int x) {
        return (Point){ x };
    }
}

impl FILE {
    static FILE *none() {
        return nullptr;
    }
}

int first(void) {
    return Pt::origin().x + (FILE::none() == nullptr);
}
COVE
sed -i 's/^import std::io;$/import std::io;\nimport points;/' source/main.cove
out=$("$COVE" check --index | tr '\t' '|')
grep -qF 'static|source/points.cove|28|12|origin|source/points.cove|12|18|' <<<"$out"
grep -qF 'static|source/points.cove|13|16|at|source/points.cove|16|18|' <<<"$out"
grep -qF 'static|source/points.cove|28|30|none|source/points.cove|22|18|' <<<"$out"

# `Self::` with nothing typed after it yet has its record, of the impl's head, which completion reads (spec 3.4).
text=$(sed '13s/Self::at(0);/Self::/' source/points.cove)
out=$(printf '%s source/points.cove\n%s\n' "$(($(printf '%s\n' "$text" | wc -c)))" "$text" |
    "$COVE" check --index --unsaved 2>/dev/null | tr '\t' '|') || true
grep -qF 'use|source/points.cove|13|16|4|type|source/points.cove|9|15|' <<<"$out"

# A typedef of an instance, `Self` in an impl on one and an instance written with its arguments, finished or not yet,
# get the generic's static functions as `static` lines too, less those the instance's own impls hide (spec 3.4, 8.6).
rm -f source/*.cove source/*.h
run=$(dirname "$0")/../run/typedef_instance_statics
cp "$run/main.cove" "$run/box.cove" "$run/names.cove" source/
prints "$(cat "$run/expected.txt")" "$COVE" run
out=$("$COVE" check --index | tr '\t' '|')
grep -qF 'static|source/main.cove|9|30|make|source/box.cove|12|22|' <<<"$out"
grep -qF 'static|source/main.cove|15|31|make|source/box.cove|38|22|' <<<"$out"
grep -qF 'static|source/main.cove|15|31|with|source/box.cove|18|22|' <<<"$out"
grep -qF 'static|source/main.cove|15|31|build|source/box.cove|30|17|' <<<"$out"
! grep -qF 'static|source/main.cove|15|31|make|source/box.cove|12|22|' <<<"$out"
grep -qF 'static|source/box.cove|39|23|make|source/box.cove|38|22|' <<<"$out"
! grep -qF 'static|source/box.cove|39|23|make|source/box.cove|12|22|' <<<"$out"
grep -qF 'static|source/box.cove|21|16|make|source/box.cove|12|22|' <<<"$out"
! grep -qF 'static|source/box.cove|21|16|make|source/box.cove|38|22|' <<<"$out"

for type in long char; do
    text=$(sed "18s/.*/    box::Box<$type>::/" source/main.cove)
    out=$(printf '%s source/main.cove\n%s\n' "$(($(printf '%s\n' "$text" | wc -c)))" "$text" |
        "$COVE" check --index --unsaved 2>/dev/null | tr '\t' '|') || true
    [ "$(grep -c '^static|source/main.cove|18|10|' <<<"$out")" -eq 3 ]
    grep -qF "static|source/main.cove|18|10|make|source/box.cove|$([ $type = long ] && echo 12 || echo 38)|22|" <<<"$out"
done
