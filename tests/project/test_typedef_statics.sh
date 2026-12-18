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

# The index keeps a `static` line under the declaration each name before `::` names, for each static function of
# the impls on its type, which completion offers after it: `Mat4f` only `float<4,4>`'s, and `size_t` and `uint64_t`,
# one type, the same function under each header's place.
out=$("$COVE" check --index | tr '\t' '|')
grep -qP '^static\|source/linear\.cove\|3\|20\|identity\|source/geometry\.cove\|12\|18\|' <<<"$out"
grep -qP '^static\|source/linear\.cove\|3\|20\|scale\|source/geometry\.cove\|16\|18\|' <<<"$out"
grep -qP '^static\|source/linear\.cove\|2\|18\|splat\|source/geometry\.cove\|22\|18\|' <<<"$out"
grep -qP '^static\|source/linear\.cove\|2\|18\|origin\|source/geometry\.cove\|28\|17\|' <<<"$out"
grep -qP '^static\|source/linear\.cove\|4\|13\|first\|source/geometry\.cove\|40\|18\|' <<<"$out"
[ "$(grep -cP '^static\|[^|]+\|\d+\|\d+\|lanes\|source/geometry\.cove\|46\|19\|' <<<"$out")" -eq 2 ]
grep -qP '^static\|[^|]+\|\d+\|\d+\|splat\|source/geometry\.cove\|34\|21\|' <<<"$out"
! grep -qP '^static\|source/linear\.cove\|3\|20\|splat\|' <<<"$out"

# A struct's typedefs and a header's typedef of a struct get the lines too, now that completion no longer follows
# `type` lines: `Pt` where `Pt::` is written, `Spot` where `Self::` is written in its impl, `FILE` at its header.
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
grep -qF 'static|source/points.cove|8|15|origin|source/points.cove|12|18|' <<<"$out"
grep -qF 'static|source/points.cove|9|15|at|source/points.cove|16|18|' <<<"$out"
grep -qP '^static\|[^|]+/FILE\.h\|\d+\|\d+\|none\|source/points\.cove\|22\|18\|' <<<"$out"

# `Self::` with nothing typed after it yet has its record, of the impl's head, which completion reads (spec 3.4).
text=$(sed '13s/Self::at(0);/Self::/' source/points.cove)
out=$(printf '%s source/points.cove\n%s\n' "$(($(printf '%s\n' "$text" | wc -c)))" "$text" |
    "$COVE" check --index --unsaved 2>/dev/null | tr '\t' '|') || true
grep -qF 'use|source/points.cove|13|16|4|type|source/points.cove|9|15|' <<<"$out"
