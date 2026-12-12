# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

repo=$(realpath "$(dirname "$0")/../..")

if ! command -v python3 >/dev/null; then
    echo "python3 is not installed: the API reference's generator is not tested" >&2
    exit 0
fi

# tools/docs/gen_api.py takes its root from its own path, so a copy of it documents the root's own small lib/.
root=$PWD/api
mkdir -p "$root/tools/docs" "$root/lib/std"
cp "$repo/tools/docs/gen_api.py" "$root/tools/docs/"
gen=("python3" "-B" "$root/tools/docs/gen_api.py")

cat >"$root/lib/std/geo.cove" <<'COVE'
/** A point on the grid. */
struct Point {
    int x;    // across
    int y;    // up
}

impl Point {
    /** The sum of `x` and `y`, which `sum` names and `Point::scaled` keeps. */
    int sum() const { return self.x + self.y; }

    /** This point times k. */
    Point scaled(int k) const { return (Point){ self.x * k, self.y * k }; }
}

impl Point {
    /** The difference of `x` and `y`. */
    int diff() const { return self.x - self.y; }
}

/** Twice the sum of `p`, by `Point::sum`. */
int twice(Point p) { return 2 * p.sum(); }

/** Not listed: a static. */
static int hidden(void) { return 0; }

/** Not listed: an internal name. */
int _internal(void) { return hidden(); }

/**
 * A box as wide as `w <
 * 8` allows.
 */
struct [[gnu::aligned(16)]] Box {
    int w;    // wide
}
COVE
cat >"$root/lib/std/shape.cove" <<'COVE'
import std::geo { Point };

export { Point };

/** The point at 0, 0. */
Point origin(void) { return (Point){ 0, 0 }; }
COVE
printf '/** One. */\nint one(void) { return 1; }\n' >"$root/lib/top.cove"

"${gen[@]}" "$COVE"
page=$root/docs/api/std/geo.md

# Each listed declaration has its id, a second impl of a type the next free one, its signature without its body, and
# its doc comment; statics and `_` names are left out, and a code span links the declaration it names, never the entry
# it is in.
grep -qxF '## <a id="Point"></a>`Point`' "$page"
grep -qxF '### <a id="Point.sum"></a>`Point::sum`' "$page"
grep -qxF '## <a id="impl-Point-2"></a>`impl Point`' "$page"
grep -qxF 'int sum() const' "$page"
grep -qxF 'int twice(Point p)' "$page"
grep -qxF 'The sum of [`x`](#Point.x) and [`y`](#Point.y), which `sum` names and [`Point::scaled`](#Point.scaled) keeps.' "$page"
grep -qxF 'Twice the sum of `p`, by [`Point::sum`](#Point.sum).' "$page"
[ -z "$(grep -E 'hidden|_internal' "$page")" ]
# A signature keeps its attributes, a code span may hold `<` across lines, and a page links each name it passes on.
grep -qxF 'struct [[gnu::aligned(16)]] Box' "$page"
grep -qxF 'A box as wide as `w <' "$page"
grep -qxF 'The names it passes on from other modules: [`Point`](geo.md#Point).' "$root/docs/api/std/shape.md"
# A module directly under lib/ has a page of its own.
grep -qxF '## <a id="one"></a>`one`' "$root/docs/api/top.md"
grep -qF '[`std::geo`](std/geo.md)' "$root/docs/api/README.md"
"${gen[@]}" --check "$COVE"

# --check names each page that is stale, missing or not one the generator writes, and how to write them.
sed -i 's/A point on the grid/A point on the plane/' "$root/lib/std/geo.cove"
touch "$root/docs/api/std/extra.md"
rm "$root/docs/api/README.md"
fails 'docs/api/std/geo.md is stale' "${gen[@]}" --check "$COVE"
[[ $stderr == *'docs/api/README.md is missing'* ]]
[[ $stderr == *'docs/api/std/extra.md is not a page gen_api.py writes'* ]]
[[ $stderr == *'Run `make api-docs` to write docs/api/ from lib/.'* ]]

# A doc comment that Markdown would read as HTML stops the generator at its line.
sed -i 's|/\*\* This point times k. \*/|/** This point times k, a Point<int>. */|' "$root/lib/std/geo.cove"
fails 'lib/std/geo.cove:11: the doc comment of Point::scaled holds' "${gen[@]}" "$COVE"
sed -i 's|, a Point<int>||' "$root/lib/std/geo.cove"

# So does a line that Markdown would read as a list item or a heading.
cp "$root/lib/std/geo.cove" geo.cove
sed -i 's|/\*\* Twice the sum of `p`, by `Point::sum`. \*/|/** Twice the sum of `p`,\n - by `Point::sum`. */|' \
    "$root/lib/std/geo.cove"
line=$(grep -n '^ - by' "$root/lib/std/geo.cove" | cut -d: -f1)
fails "lib/std/geo.cove:$line: the doc comment of twice holds '-'" "${gen[@]}" "$COVE"

# A code span ends with its paragraph, so a stray backtick cannot hide what follows a blank line.
cp geo.cove "$root/lib/std/geo.cove"
stray='/** Twice the sum of ` alone.\n *\n * Then <b> by `Point::sum`. */'
sed -i "s|/\\*\\* Twice the sum of \`p\`, by \`Point::sum\`. \\*/|$stray|" "$root/lib/std/geo.cove"
line=$(grep -n '^ \* Then <b>' "$root/lib/std/geo.cove" | cut -d: -f1)
fails "lib/std/geo.cove:$line: the doc comment of twice holds '<'" "${gen[@]}" "$COVE"
cp geo.cove "$root/lib/std/geo.cove"

# A package cove cannot get stops it with cove's error, which make test reports as a SKIP.
printf 'import c "absent.h" pkg "cove-test-absent-package";\n' >"$root/lib/std/absent.cove"
fails 'cannot get the flags of package' "${gen[@]}" "$COVE"
grep -q '^cove: error: cannot get the flags of package' <<<"$stderr"
