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
cp "$repo/tools/docs/"{gen_api,cove_index}.py "$root/tools/docs/"
# The fixture's declarations have no examples, which its cases are not about.
sed -i 's/ if required and not blocks else/ if False else/' "$root/tools/docs/gen_api.py"
grep -qF ' if False else' "$root/tools/docs/gen_api.py"
# The small lib/ has none of the declarations that NO_EXAMPLE lists.
sed -i '/^NO_EXAMPLE/,/^}/{/^    /d}' "$root/tools/docs/gen_api.py"
gen=("python3" "-B" "$root/tools/docs/gen_api.py")

cat >"$root/lib/std/geo.cove" <<'COVE'
/**
 * Points on a grid.
 *
 * Example:
 * ```cove
 * import std::geo { Point };
 * ```
 *
 * See: spec 2.1.
 */

/** A point on the grid. */
struct Point {
    int x;    // across
    int y;    // up
}

impl Point {
    /**
     * The sum of `x` and `y`, which `sum` names and `Point::scaled` keeps.
     *
     * Returns:
     * - `int`: the sum.
     *
     * Cost:
     * O(1).
     */
    int sum() const { return self.x + self.y; }

    /**
     * This point times k.
     *
     * Parameters:
     * - `k`: the factor.
     *
     * Returns:
     * - `Point`: the product.
     *
     * Cost:
     * O(1).
     */
    Point scaled(int k) const { return (Point){ self.x * k, self.y * k }; }
}

impl Point {
    /**
     * The difference of `x` and `y`.
     *
     * Returns:
     * - `int`: the difference.
     *
     * Cost:
     * O(1).
     */
    int diff() const { return self.x - self.y; }
}

/**
 * Twice the sum of `p`, by `Point::sum`.
 *
 * Parameters:
 * - `p`: the point.
 *
 * Returns:
 * - `int`: twice its sum.
 *
 * Cost:
 * O(1).
 */
int twice(Point p) { return 2 * p.sum(); }

/**
 * The point `k` steps along.
 *
 * Parameters:
 * - `p`: where to start.
 * - `k`: how far, in steps of one,
 *   either way.
 *
 * Returns:
 * - `Point`: the point reached.
 *
 * Cost:
 * O(1).
 *
 * Example:
 * ```cove
 * import std::geo { Point, step };
 *
 * Point points[] = { { 1, 2 }, { 3, 4 } };
 * Point *p = points;
 *
 * for (int i = 0; i < 2; i++) {
 *     p[i] = step(p[i], i);    // see `Point::sum`
 * }
 * ```
 */
Point step(Point p, int k) { return (Point){ p.x + k, p.y }; }

/**
 * Not listed: a static.
 *
 * Returns:
 * - `int`: 0.
 *
 * Cost:
 * O(1).
 */
static int hidden(void) { return 0; }

/**
 * Not listed: an internal name, which may name `hidden`.
 *
 * Returns:
 * - `int`: 0.
 *
 * Cost:
 * O(1).
 */
int _internal(void) { return hidden(); }

/** Not listed: an internal type. */
struct _Grid {
    int n;    // its size
}

impl _Grid {
    /**
     * Not listed: a method of an internal type.
     *
     * Returns:
     * - `int`: the size.
     *
     * Cost:
     * O(1).
     */
    int size() const { return self.n; }
}

/**
 * A box as wide as `w <
 * 8` allows.
 */
struct [[gnu::aligned(16)]] Box {
    int w;    // wide
}

/**
 * Something with an area.
 *
 * Example:
 * ```cove
 * impl Area for Point {}
 * ```
 */
trait Area {
    /**
     * The area, in square units.
     *
     * Returns:
     * - `int`: the area.
     *
     * Cost:
     * O(1).
     */
    int area() const;
}

impl Area for Point {
    int area() const { return self.x * self.y; }
}

impl Area for Box {
    /** Never negative. */
    int area() const { return self.w * self.w; }
}

int scale = 2;           // how far apart the lines are
static int drawn = 0;    // not listed

/** A direction on the grid. */
enum Way {
    NORTH,        // up
    SOUTH = 4,    // down
    _HIDDEN,      // internal
}

/** A shape. */
struct Shape {
    int kind;    // which
    union {
        int radius;    // round
        int side;      // square
    };
    struct {
        int a;    // inside the pair
    } pair;      // two
}

enum Turn { LEFT, RIGHT }    // which way to turn

/**
 * A crate of one value.
 *
 * Type parameters:
 * - `T`: the content, such as a `Point`.
 */
struct Crate<T> {
    T value;    // the content
}

impl<T> Crate<T> {
    /**
     * How many values it holds.
     *
     * Returns:
     * - `int`: one.
     *
     * Cost:
     * O(1).
     */
    int size() const { return 1; }
}

impl<T: Area> Crate<T> {
    /**
     * The area of its value.
     *
     * Returns:
     * - `int`: the area.
     *
     * Cost:
     * O(1).
     */
    int surface() const { return self.value.area(); }
}

/** A crate of a way, which has no area. */
typedef Crate<Way> WayCrate;

/**
 * Something that leads somewhere.
 *
 * Type parameters:
 * - `L`: what it gives.
 *
 * Example:
 * ```cove
 * impl Leads<Point *> for Shape {}
 * ```
 */
trait Leads<L> {
    /**
     * Where it leads.
     *
     * Returns:
     * - `L`: the address.
     *
     * Cost:
     * O(1).
     */
    L to() const;
}

/**
 * What a crate of something that leads to a point has.
 *
 * Type parameters:
 * - `E`: what the content leads to.
 */
impl<T: Leads<E *>, E> Crate<T> {
    /**
     * Where its value leads.
     *
     * Returns:
     * - `E *`: the address.
     *
     * Cost:
     * O(1).
     */
    E *to() const { return self.value.to(); }
}

/**
 * The first of two values.
 *
 * Type parameters:
 * - `Point`: a value, not the struct.
 * - `B`: another.
 *
 * Parameters:
 * - `a`: the first.
 * - `b`: the second.
 *
 * Returns:
 * - `Point`: `a`.
 *
 * Cost:
 * O(1).
 */
Point first<Point, B>(Point a, B b) { return a; }
COVE
cat >"$root/lib/std/shape.cove" <<'COVE'
// A note for maintainers, which no page shows.

/**
 * Shapes on the grid, from `std::geo`'s `Point`.
 *
 * Example:
 * ```cove
 * import std::shape { origin };
 * ```
 *
 * See: [its API](https://covelang.org/api/std/shape/).
 */
import std::geo { Point };

export { Point };

/**
 * The point at 0, 0.
 *
 * Returns:
 * - `Point`: the origin.
 *
 * Cost:
 * O(1).
 *
 * Example (not run):
 * ```cove
 * import std::shape { Point, origin };
 *
 * Point p = origin();
 * ```
 */
Point origin(void) { return (Point){ 0, 0 }; }
COVE
cat >"$root/lib/top.cove" <<'COVE'
/**
 * A module directly under lib/.
 *
 * Example:
 * ```cove
 * import top;
 * ```
 *
 * See: spec 2.1.
 */

/**
 * One.
 *
 * Returns:
 * - `int`: 1.
 *
 * Cost:
 * A return of 1.
 *
 * Example:
 * ```cove
 * import top { one };
 *
 * int main() {
 *     int n = one();
 * }
 * ```
 */
int one(void) { return 1; }
COVE

cat >"$root/lib/dt.h" <<'C'
int twice(int x);
int log_to(const char *format, ...);
int thrice(int x);
long log_more(const char *format, ...);
struct pair { int a; int b; };
typedef struct pair box_t;
typedef long count_t;
extern int _exit_code;
#define LIMIT 4
#define SQ(x) ((x) * (x))
C
cat >"$root/lib/std/bind.cove" <<'COVE'
/**
 * The C names of dt.h, documented.
 *
 * Example:
 * ```cove
 * import std::bind;
 * ```
 *
 * See: spec 2.8.
 */
import c "dt.h";

export c "dt.h";

/**
 * Doubles `x`.
 *
 * Parameters:
 * - `x`: the number.
 *
 * Returns:
 * - `int`: twice `x`.
 *
 * Cost:
 * A shift.
 *
 * See: dt.h.
 */
[[doc(twice)]];

/**
 * Logs.
 *
 * Parameters:
 * - `format`: how.
 * - `...`: the values.
 *
 * Returns:
 * - `int`: the count.
 *
 * Cost:
 * O(n).
 *
 * See: dt.h.
 */
[[doc(log_to)]];

/**
 * Triples, or logs.
 *
 * Parameters:
 * - `x`: the number or the format.
 *
 * Returns:
 * - `int`, `long`: the result.
 *
 * Cost:
 * O(n).
 *
 * See: dt.h.
 */
[[doc(thrice, log_more)]];

/**
 * Squares.
 *
 * Parameters:
 * - `x`: the number.
 *
 * Cost:
 * A multiply.
 *
 * See: dt.h.
 */
[[doc(SQ)]];

[[doc(LIMIT)]];  // Four. See: dt.h.

[[doc(struct pair.b)]];  // The second, beside `_exit_code`. See: dt.h.

[[doc(_exit_code)]];  // The code. See: dt.h.

/**
 * Nothing in this build.
 *
 * Example:
 * ```cove
 * import std::bind;
 *
 * NOT_HERE();
 * ```
 */
[[doc(NOT_HERE), optional]];
COVE
# The first run writes the page that std::shape's See: line links, which docs/ does not hold yet.
"${gen[@]}" "$COVE"
page=$root/docs/api/std/geo.md

# A typedef lists the impls that apply to its type: not `impl<T: Area> Crate<T>`, as `Way` has no area (spec 8.7).
grep -qxF 'Impls: [`impl<T> Crate<T>`](#impl-T-Crate-T).' "$page"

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
# The sectioned layout and a fenced example pass: a list's items, a continuation line among them, and a fence each get
# the blank line Python-Markdown needs above them, and a fence keeps its lines' indentation, `*`, `<` and blank lines,
# its code spans unlinked.
[ "$(grep -B2 -xF -- '- `p`: where to start.' "$page")" = $'Parameters:\n\n- `p`: where to start.' ]
[ "$(grep -A3 -F -- '- `k`: how far' "$page")" = $'- `k`: how far, in steps of one,\neither way.\n\nReturns:' ]
[ "$(grep -B3 -xF 'import std::geo { Point, step };' "$page")" = $'Example:\n\n```cove\nimport std::geo { Point, step };' ]
grep -qxF '    p[i] = step(p[i], i);    // see `Point::sum`' "$page"
# A function of a trait impl shows its own doc comment, if any, then its trait function's after a line naming it.
[ "$(grep -A6 -F '`Point::Area::area`' "$page")" = \
    $'### <a id="Point.Area.area"></a>`Point::Area::area`\n\n```cove\nint area() const\n```\n\nFrom [`Area::area`](#Area.area):' ]
[ "$(grep -A4 -xF 'Never negative.' "$page")" = $'Never negative.\n\nFrom [`Area::area`](#Area.area):\n\nThe area, in square units.' ]
# A struct's and an enum's doc comments are followed by their members, each with its comment, an enumerator with its
# value, an internal one left out.
[ "$(grep -A5 -xF 'A point on the grid.' "$page")" = $'A point on the grid.\n\nFields:\n\n- [`int x`](#Point.x): across\n- [`int y`](#Point.y): up' ]
[ "$(grep -A5 -xF 'A direction on the grid.' "$page")" = $'A direction on the grid.\n\nValues:\n\n- [`NORTH`](#NORTH) = 0: up\n- [`SOUTH`](#SOUTH) = 4: down' ]
# The fields of an anonymous union are its enclosing struct's, a nested struct's are not, and a one-line enum's comment
# is its own, not its values'.
[ "$(grep -A8 -xF 'A shape.' "$page")" = $'A shape.\n\nFields:\n\n- [`int kind`](#Shape.kind): which\n- [`int radius`](#Shape.radius): round\n- [`int side`](#Shape.side): square\n- [`pair` (`struct <anonymous>`)](#Shape.pair): two' ]
[ -z "$(grep -F 'Shape.a' "$page")" ]
# A Cost: label ends with a hard line break, directly above its text, so that it stands on its own line.
[ "$(grep -A1 -xF 'Cost:  ' "$root/docs/api/top.md")" = $'Cost:  \nA return of 1.' ]
[ "$(grep -A5 -xF 'which way to turn' "$page")" = $'which way to turn\n\nValues:\n\n- [`LEFT`](#LEFT) = 0\n- [`RIGHT`](#RIGHT) = 1' ]
[ "$(grep -A2 -xF 'Point *p = points;' "$page")" = $'Point *p = points;\n\nfor (int i = 0; i < 2; i++) {' ]
# A type parameter's section is a list, and its name links no declaration of that name. A generic impl's doc comment
# stands in its entry.
[ "$(grep -A4 -xF 'A crate of one value.' "$page")" = \
    $'A crate of one value.\n\nType parameters:\n\n- `T`: the content, such as a [`Point`](#Point).' ]
grep -qxF -- '- `Point`: a value, not the struct.' "$page"
[ "$(grep -A6 '^## .*`impl<T: Leads<E \*>, E> Crate<T>`$' "$page" | tail -n 6)" = \
    $'\nWhat a crate of something that leads to a point has.\n\nType parameters:\n\n- `E`: what the content leads to.' ]
# A signature keeps its attributes, a code span may hold `<` across lines, and a page links each name it passes on.
grep -qxF 'struct [[gnu::aligned(16)]] Box' "$page"
grep -qxF 'A box as wide as `w <' "$page"
grep -qxF 'The names it passes on from other modules: [`Point`](geo.md#Point).' "$root/docs/api/std/shape.md"
# A module doc comment follows the page's title, its code spans linked as its file names them.
[ "$(sed -n 5p "$root/docs/api/std/shape.md")" = 'Shapes on the grid, from [`std::geo`](geo.md)'"'"'s [`Point`](geo.md#Point).' ]
# A module directly under lib/ has a page of its own.
grep -qxF '## <a id="one"></a>`one`' "$root/docs/api/top.md"
grep -qF '[`std::geo`](std/geo.md)' "$root/docs/api/README.md"
"${gen[@]}" --check "$COVE"

# A See: link to a page of docs/api/ that no run writes stays a fault, which --check names.
cp "$root/lib/std/shape.cove" shape.cove
sed -i 's|api/std/shape/|api/std/nowhere/|' "$root/lib/std/shape.cove"
fails 'lib/std/shape.cove:1: std::shape: See: links https://covelang.org/api/std/nowhere/, which is no page of docs/' \
    "${gen[@]}" --check "$COVE"
cp shape.cove "$root/lib/std/shape.cove"

# A doc statement is an entry headed by its names as written, with the statement as its signature, its doc comment and
# a link to its line, `_` names included (spec 2.8).
bind=$root/docs/api/std/bind.md
grep -qxF '## <a id="twice"></a>`twice`' "$bind"
[ "$(grep -A2 -xF '## <a id="twice"></a>`twice`' "$bind")" = $'## <a id="twice"></a>`twice`\n\n```cove' ]
grep -qxF '[[doc(twice)]];' "$bind"
grep -qxF '## <a id="thrice-log_more"></a>`thrice, log_more`' "$bind"
grep -qxF '## <a id="struct-pair.b"></a>`struct pair.b`' "$bind"
grep -qxF '## <a id="_exit_code"></a>`_exit_code`' "$bind"
grep -qF "[lib/std/bind.cove:$(grep -n '^\[\[doc(twice)' "$root/lib/std/bind.cove" | cut -d: -f1)]" "$bind"
# --doc-format checks a doc statement's comment: the function layout with its items counted, or a prose one, ending
# with a See: reference; none for a statement whose names this build does not declare.
cp "$root/lib/std/bind.cove" bind.cove
# faulted TEXT FROM TO: with the first line FROM of bind.cove replaced by TO, --doc-format fails and prints TEXT, then
# the file is restored.
faulted() {
    sed -i "0,/^$2\$/s//$3/" "$root/lib/std/bind.cove"
    out=$("${gen[@]}" --doc-format "$COVE" std::bind) && false
    cp bind.cove "$root/lib/std/bind.cove"
    [[ $out == *"$1"* ]] || { printf 'expected --doc-format to print "%s", got:\n%s\n' "$1" "$out" >&2; false; }
}
at=$(grep -n '^\[\[doc(twice)' bind.cove | cut -d: -f1)
faulted "lib/std/bind.cove:$at: twice: the doc comment does not end with a See: reference" ' \* See: dt.h.' ' * Seen.'
faulted "lib/std/bind.cove:$((at + 1)): twice: Parameters: names x, y; the function takes _" ' \* - `x`: the number.' \
    ' * - `x`: the number.\n * - `y`: another.'
at=$(grep -n '^\[\[doc(LIMIT)' bind.cove | cut -d: -f1)
faulted "lib/std/bind.cove:$at: LIMIT: the doc comment does not end with a See: reference" \
    '\[\[doc(LIMIT)\]\];  \/\/ Four. See: dt.h.' '[[doc(LIMIT)]];  \/\/ Four.'
# A group's comment has a paragraph for every name or for none, in a build that declares some of the names or no one.
for names in 'LIMIT, GONE' 'LOST, GONE'; do
    for second in ' * See: dt.h.' ' * `GONE`: the second.'; do
        printf '%s\n' '/**' ' * Two.' ' *' " * \`${names%,*}\`: the first." ' *' "$second" ' *' ' * See: dt.h.' ' */' \
            "[[doc($names), optional]];" >group.cove
        sed -i -e '/^\[\[doc(LIMIT)/{r group.cove' -e 'd}' "$root/lib/std/bind.cove"
        out=$("${gen[@]}" --doc-format "$COVE" std::bind) || true
        cp bind.cove "$root/lib/std/bind.cove"
        fault="lib/std/bind.cove:$((at + 9)): $names: no paragraph of its own, unlike the other names: GONE"
        [ "$out" = "$([[ $second == *GONE* ]] || echo "$fault")" ]
    done
done
# So is a function's comment that is no block, whose layout is not read.
at=$(grep -n '^export c "dt.h";' bind.cove | cut -d: -f1)
sed -i -e '/^export c "dt.h";/,/^\[\[doc(twice)/{//!d}' \
    -e 's|^\[\[doc(twice).*|[[doc(twice, GONE), optional]];  // `twice`: doubles. See: dt.h.|' "$root/lib/std/bind.cove"
out=$("${gen[@]}" --doc-format "$COVE" std::bind) && false
cp bind.cove "$root/lib/std/bind.cove"
fault="lib/std/bind.cove:$((at + 1)): twice, GONE:"
[ "$out" = "$fault a function's doc comment is a /** */ block
$fault no paragraph of its own, unlike the other names: GONE" ]

# --doc-format names each code span of a public doc comment that names an internal declaration of std, a static or a
# `_` name, as the whole span, its path's last part or the type of `T::f`, at the span's line; not a method of that
# name, a listed declaration, a span in a fence, nor another module's static named bare; a C name, `_exit_code` in
# bind.cove, never.
cp "$root/lib/std/geo.cove" geo.cove
cp "$root/lib/std/shape.cove" shape.cove
spans=' * Twice the sum of `p`, by `hidden`, `geo::hidden`, `_internal()` and\n * `_Grid::size`, not by `size` or'
sed -i -e 's|^ \* Points on a grid\.$| * Points on a grid, which `hidden` counts.|' \
    -e "s|^ \\* Twice the sum of \`p\`, by \`Point::sum\`\\.\$|$spans \`Point::sum\`.|" \
    -e 's|^    int x;    // across$|    int x;    // across, as `_internal` reads it|' \
    -e 's|^\( \*     p\[i\] = .*\)`Point::sum`$|\1`hidden`|' \
    "$root/lib/std/geo.cove"
sed -i 's|^ \* Shapes on the grid, from|& `hidden` and|' "$root/lib/std/shape.cove"
line=$(grep -n '^ \* Twice the sum of `p`, by `hidden`' "$root/lib/std/geo.cove" | cut -d: -f1)
field=$(grep -n '^    int x;' "$root/lib/std/geo.cove" | cut -d: -f1)
out=$("${gen[@]}" --doc-format "$COVE" std::geo std::shape) && false
cp geo.cove "$root/lib/std/geo.cove"
cp shape.cove "$root/lib/std/shape.cove"
internal=', an internal declaration, which the API reference leaves out'
[ "$out" = "lib/std/geo.cove:2: std::geo: names \`hidden\`$internal
lib/std/geo.cove:$field: Point.x: names \`_internal\`$internal
lib/std/geo.cove:$line: twice: names \`hidden\`$internal
lib/std/geo.cove:$line: twice: names \`geo::hidden\`$internal
lib/std/geo.cove:$line: twice: names \`_internal()\`$internal
lib/std/geo.cove:$((line + 1)): twice: names \`_Grid::size\`$internal" ] || { printf 'got:\n%s\n' "$out" >&2; false; }

# --check names each page that is stale, missing or not one the generator writes, and how to write them.
sed -i 's/A point on the grid/A point on the plane/' "$root/lib/std/geo.cove"
touch "$root/docs/api/std/extra.md"
rm "$root/docs/api/README.md"
fails 'docs/api/std/geo.md is stale' "${gen[@]}" --check "$COVE"
[[ $stderr == *'docs/api/README.md is missing'* ]]
[[ $stderr == *'docs/api/std/extra.md is not a page gen_api.py writes'* ]]
[[ $stderr == *'Run `make api-docs` to write docs/api/ from lib/.'* ]]

# A doc comment that Markdown would read as HTML stops the generator at its line.
line=$(grep -n '^     \* This point times k\.$' "$root/lib/std/geo.cove" | cut -d: -f1)
sed -i 's|^     \* This point times k\.$|     * This point times k, a Point<int>.|' "$root/lib/std/geo.cove"
fails "lib/std/geo.cove:$line: the doc comment of Point::scaled holds" "${gen[@]}" "$COVE"
sed -i 's|, a Point<int>||' "$root/lib/std/geo.cove"

# So does a line that Markdown would read as a list item or a heading.
cp "$root/lib/std/geo.cove" geo.cove
sed -i 's|^ \* Twice the sum of `p`, by `Point::sum`\.$| * Twice the sum of `p`,\n - by `Point::sum`.|' \
    "$root/lib/std/geo.cove"
line=$(grep -n '^ - by' "$root/lib/std/geo.cove" | cut -d: -f1)
fails "lib/std/geo.cove:$line: the doc comment of twice holds '-'" "${gen[@]}" "$COVE"

# A code span ends with its paragraph, so a stray backtick cannot hide what follows a blank line.
cp geo.cove "$root/lib/std/geo.cove"
stray=' * Twice the sum of ` alone.\n *\n * Then <b> by `Point::sum`.'
sed -i "s|^ \\* Twice the sum of \`p\`, by \`Point::sum\`\\.\$|$stray|" "$root/lib/std/geo.cove"
line=$(grep -n '^ \* Then <b>' "$root/lib/std/geo.cove" | cut -d: -f1)
fails "lib/std/geo.cove:$line: the doc comment of twice holds '<'" "${gen[@]}" "$COVE"
cp geo.cove "$root/lib/std/geo.cove"

# A fence with no language, a fence that does not close, a list item after a label other than a section's, and a heading
# each stop it at their line.
# stops TEXT FROM TO AT: with the line ` * FROM` of `step`'s doc comment replaced by ` * TO`, the generator stops with
# TEXT at the line ` * AT`.
stops() {
    local start from at
    start=$(grep -nxF ' * The point `k` steps along.' "$root/lib/std/geo.cove" | cut -d: -f1)
    from=$(awk -v start="$start" -v line=" * $2" 'NR > start && $0 == line { print NR; exit }' "$root/lib/std/geo.cove")
    at=$(awk -v start="$start" -v line=" * $4" 'NR > start && $0 == line { print NR; exit }' "$root/lib/std/geo.cove")
    sed -i "${from}s|.*| * $3|" "$root/lib/std/geo.cove"
    fails "lib/std/geo.cove:$at: the doc comment of step $1" "${gen[@]}" "$COVE"
    cp geo.cove "$root/lib/std/geo.cove"
}
stops 'opens a fence with no language' '```cove' '```' '```cove'
stops 'opens a fence that does not close' '```' 'done' '```cove'
stops "holds '-', a list item outside a Type parameters:, Parameters: or Returns: section" 'Returns:' 'See:' '- `Point`: the point reached.'
stops "holds '#'" 'Example:' '# Example' 'Example:'

# Before it writes or checks a page, it checks the layout of every doc comment of lib/, as --doc-format does, and stops
# with the faults: a function's missing Returns: or Cost: section, and a module whose first comment is a
# declaration's, so that it has no module doc comment.
cp "$root/lib/top.cove" top.cove
sed -i '/^ \* Returns:$/,/^ \* - `int`: 1\.$/d' "$root/lib/top.cove"
line=$(grep -n '^int one' "$root/lib/top.cove" | cut -d: -f1)
fails "lib/top.cove:$line: one: no Returns: section, for int" "${gen[@]}" "$COVE"
cp top.cove "$root/lib/top.cove"
sed -i '/^ \* Cost:$/,/^ \* A return of 1\.$/d' "$root/lib/top.cove"
fails "lib/top.cove:$line: one: no Cost: section" "${gen[@]}" "$COVE"
cp top.cove "$root/lib/top.cove"
# without SED TEXT: with geo.cove edited by the script SED, the generator stops with TEXT. Here a generic declaration's
# section is missing, names the type parameters in another order, or stands where there are none, and an impl whose type
# parameter no other declaration describes has no doc comment.
without() {
    sed -i "$1" "$root/lib/std/geo.cove"
    fails "$2" "${gen[@]}" "$COVE"
    cp geo.cove "$root/lib/std/geo.cove"
}
without '/^ \* A crate of one value/,/such as a/{/Type parameters:/d; /such as a/d}' \
    'Crate: no Type parameters: section, for T'
without '/^ \* - `B`: another/d; s/^ \* - `Point`: a value/ * - `B`: another.\n&/' \
    'first: Type parameters: names B, Point; the declaration has Point, B'
without 's|^/\*\* A shape\. \*/$|/**\n * A shape.\n *\n * Type parameters:\n * - `T`: none.\n */|' \
    'Shape: Type parameters: section, but the declaration has none to document'
without '/^\/\*\*$/{N;/What a crate of something/{:a;N;/\*\/$/!ba;d}}' 'impl<T: Leads<E *>, E> Crate<T>: no doc comment'
sed -i '1,/^ \*\/$/d' "$root/lib/std/geo.cove"
fails 'lib/std/geo.cove:1: std::geo: no module doc comment' "${gen[@]}" --check "$COVE"
cp geo.cove "$root/lib/std/geo.cove"

# --examples writes a module per example: statements in a function, a program with its `main` renamed, a module's or a
# trait's as it is. Each that runs has a test, in a directory of its own; one labelled `(not run)` has none.
"${gen[@]}" --examples "$COVE" examples
# module TEXT: the module of the one example that holds TEXT, after its first line, which names its doc comment.
module() { tail -n +2 "$(grep -lF "$1" examples/source/example_*.cove)"; }
statements=$(module 'Point *p')
[ "$(head -n 5 <<<"$statements")" = $'import std::geo { Point, step };\n\nvoid example() {\n    Point points[] = { { 1, 2 }, { 3, 4 } };\n    Point *p = points;' ]
[ "$(tail -n 3 <<<"$statements")" = $'        p[i] = step(p[i], i);    // see `Point::sum`\n    }\n}' ]
[ "$(module 'n = one()')" = $'import top { one };\n\nvoid example() {\n    int n = one();\n}' ]
[ "$(module '= origin()')" = $'import std::shape { Point, origin };\n\nvoid example() {\n    Point p = origin();\n}' ]
[ "$(module 'impl Area')" = 'impl Area for Point {}' ]
runs=$(grep -lE 'Point \*p|n = one\(\)' examples/source/example_*.cove | sed 's|.*/||; s|\.cove$||')
[ "$(grep -o 'example_[0-9]*::example' examples/source/examples_test.cove)" = "$(sed 's/$/::example/' <<<"$runs")" ]
[ "$(ls examples/scratch)" = "$runs" ]
[ "$(grep -c '^import example_' examples/source/examples_test.cove)" = "$(ls examples/source | grep -c '^example_')" ]

# The example of a doc statement whose every name this build hides goes into a second project, gnu, whose C flags, not
# its link flags, add -D_GNU_SOURCE. One declared name keeps the example in the first project, and with no hidden
# example, an earlier run's gnu is removed.
asan='"-fsanitize=address,undefined"'
[ "$(grep flags examples/gnu/cove.project)" = "cflags = [$asan, \"-D_GNU_SOURCE\"]"$'\n'"ldflags = [$asan]" ]
[ "$(grep -c GNU examples/cove.project)" = 0 ]
[ "$(grep -rlF 'NOT_HERE();' examples)" = examples/gnu/source/example_1.cove ]
grep -qF 'example_1::example();' examples/gnu/source/examples_test.cove
sed -i -e '/^\[\[doc(LIMIT)/d; s/^\[\[doc(NOT_HERE)/[[doc(NOT_HERE, LIMIT)/' \
    -e '/^ \* NOT_HERE();$/,$s|^ \*/$| *\n * See: dt.h.\n */|' "$root/lib/std/bind.cove"
"${gen[@]}" --examples "$COVE" examples
cp bind.cove "$root/lib/std/bind.cove"
[ -n "$(grep -lF 'NOT_HERE();' examples/source/example_*.cove)" ]
[ ! -e examples/gnu ]
# Past PROJECT_EXAMPLES the examples go into projects of their own, which the next run removes when it needs fewer.
total=$(ls examples/source/example_* | wc -l)
sed 's/^PROJECT_EXAMPLES: int = .*/PROJECT_EXAMPLES: int = 1/' "$root/tools/docs/gen_api.py" >"$root/tools/docs/one.py"
"${gen[@]/%gen_api.py/one.py}" --examples "$COVE" examples
[ "$(ls examples/{,*/}source/example_* | wc -l) $(ls -d examples/*/cove.project | wc -l)" = "$total $((total - 1))" ]
"${gen[@]}" --examples "$COVE" examples
[ "$(ls examples | tr '\n' ' ')" = 'cove.project gnu scratch source ' ]

# With the rule on again, each public function, struct, enum and variable, and each doc statement of a function, a
# function-like macro or a variable, needs an example: not a trait impl's function, a static or `_` name, a typedef, a
# field, an enumerator, or a doc statement of a member or a constant.
cp "$repo/tools/docs/"{gen_api,cove_index}.py "$root/tools/docs/"
out=$("${gen[@]}" --doc-format "$COVE" std::bind std::geo) && false
needed='twice log_to thrice, log_more SQ _exit_code Point sum scaled diff twice Box area scale Way Shape Turn Crate size surface to to first'
[ "$(sed -E 's/^[^ ]* (.*): no Example: section$/\1/' <<<"$out" | tr '\n' ' ')" = "$needed " ] ||
    { printf 'got:\n%s\n' "$out" >&2; false; }

# So does one of a typedef but a number's, also beside other names.
for names in box_t 'LIMIT, box_t'; do
    sed -i "s/doc(LIMIT)/doc($names)/" "$root/lib/std/bind.cove"
    out=$("${gen[@]}" --doc-format "$COVE" std::bind) && false
    [[ $out == *": $names: no Example: section"* ]]
    cp bind.cove "$root/lib/std/bind.cove"
done
sed -i 's/doc(LIMIT)/doc(count_t)/' "$root/lib/std/bind.cove"
out=$("${gen[@]}" --doc-format "$COVE" std::bind) && false
[[ $out != *': count_t: '* && $out == *' SQ: no Example: section'* ]]
cp bind.cove "$root/lib/std/bind.cove"

# So does a doc statement of a struct or a union, also of one this build does not declare; bind.cove has a member's.
for names in 'struct pair' 'LIMIT, struct pair' 'struct gone' 'union gone, LIMIT'; do
    sed -i "s/doc(LIMIT)/doc($names), optional/" "$root/lib/std/bind.cove"
    out=$("${gen[@]}" --doc-format "$COVE" std::bind) && false
    [[ $out == *": $names: no Example: section"* ]]
    cp bind.cove "$root/lib/std/bind.cove"
done
sed -i 's|^\[\[doc(LIMIT).*|/**\n * Two.\n *\n * Example:\n * ```cove\n * import m;\n *\n * struct pair p;\n * ```\n *\n * See: dt.h.\n */\n[[doc(struct pair)]];|' "$root/lib/std/bind.cove"
out=$("${gen[@]}" --doc-format "$COVE" std::bind) && false
[[ $out != *' struct pair: '* && $out == *' SQ: no Example: section'* ]]
cp bind.cove "$root/lib/std/bind.cove"

# A declaration that NO_EXAMPLE lists needs no example, and has none.
sed -i 's|^NO_EXAMPLE.*|&\n    "std::bind::SQ": "why",\n    "std::geo::step": "why",|' "$root/tools/docs/gen_api.py"
out=$("${gen[@]}" --doc-format "$COVE" std::bind std::geo) && false
[[ $out != *' SQ: '* && $out == *' step: has an example, but NO_EXAMPLE lists it'* ]]

# Over all of lib/, an entry that names no declaration is a fault.
sed -i 's|^NO_EXAMPLE.*|&\n    "std::bind::GONE": "why",|' "$root/tools/docs/gen_api.py"
out=$("${gen[@]}" --doc-format "$COVE") && false
[[ $out == *'NO_EXAMPLE lists std::bind::GONE, which lib/ does not declare'* && $out != *'lists std::bind::SQ,'* ]]

# A package cove cannot get stops it with cove's error, which make test reports as a SKIP.
printf 'import c "absent.h" pkg "cove-test-absent-package";\n' >"$root/lib/std/absent.cove"
fails 'cannot get the flags of package' "${gen[@]}" "$COVE"
grep -q '^cove: error: cannot get the flags of package' <<<"$stderr"
