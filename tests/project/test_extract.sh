# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove check --extract (docs/build.md, The extract query): for a selection that is a whole expression of a statement,
# the offset of the statement a variable's declaration goes before; otherwise the reason it cannot be extracted, in the
# order of the refusals; a file the build does not load; and the option's errors.

mkdir -p ext/source
cd ext
printf '[project]\nname = "ext"\n' >cove.project
cat >source/main.cove <<'COVE'
import std::libc::io;
import std::string { Str };

struct Point {
    int x;
    int y;
}

impl Point {
    int area() const {
        int w = self.x;
        int h = self.y;
        return w * h;
    }

    void grow(int by) {
        self.x += by;
        self.y += by;
    } // end grow
}

size_t width(Str s) {
    return s.len;
}

T first<T>(T a, T b) {
    return a;
}

int twice(int v) {
    return 2 * v;
}

int main() {
    Point p = { 2, 3 };
    int total = 0;
    char buf[16];
    for (int i = 0; i < 3; i++) {
        total += p.x * i;
        if (total > 4) {
            break;
        }
    }
    if (total > 100)
        total = p.y * 2;
    p.grow(1);
    io::snprintf(buf, sizeof buf, "%d", total);
    [[inline]] int t = twice(2);
    io::printf("%s %d\n", buf, p.area() + (int)width("ab") + first<int>(t, 0));
    return total > 0 && p.y > 1 ? 0 : (int)sizeof(p.x * 2);
} // end main
COVE

inlined="refuse|The statement is marked '[[inline]]': extracting from it could change which calls are inlined (spec 7.5)."

# at TEXT: the byte offset of TEXT in main.cove, which holds it once.
at() {
    grep -bo -F -- "$1" source/main.cove | head -1 | cut -d: -f1
}

# ask KIND BEGIN END: the query's answer for bytes BEGIN to END of main.cove, with `|` for each tab.
ask() {
    "$COVE" check --extract "$1:$2:$3:$PWD/source/main.cove" | tr '\t' '|'
}

# extract TEXT: the answer for extracting TEXT as a variable.
extract() {
    ask variable "$(at "$1")" "$(($(at "$1") + ${#1}))"
}

prints "variable|$(at 'total += p.x')" extract 'p.x * i'
prints "variable|$(at 'return w * h')" extract 'w * h'
prints "variable|$(at 'io::printf')" extract 'p.area() + (int)width("ab")'
prints "variable|$(at 'io::printf')" extract 'first<int>(t, 0)'
prints "variable|$(at 'return a;')" ask variable "$(($(at 'return a;') + 7))" "$(($(at 'return a;') + 8))"
prints "$inlined" extract 'twice(2)'
prints 'refuse|Select a whole expression of a statement.' extract 'p.area() + (int)width'
prints 'refuse|This string literal becomes a Str only where it is written (spec 7.7).' extract '"ab"'
prints 'refuse|The expression runs only in some cases, or after another part of its statement, so it cannot run first.' \
    extract 'p.y > 1'
prints 'refuse|The expression runs on every iteration of its loop.' extract 'i < 3'
prints 'refuse|The expression is changed or its address taken here; a variable would hold a copy.' \
    ask variable "$(at 'total += p.x')" "$(($(at 'total += p.x') + 5))"
prints 'refuse|An array would become a pointer in a variable.' \
    ask variable "$(at 'buf, sizeof')" "$(($(at 'buf, sizeof') + 3))"
prints 'refuse|The expression is not evaluated here (sizeof, alignof, _Generic).' extract 'p.x * 2'
prints 'refuse|Put the statement in braces first.' extract 'p.y * 2'
prints 'refuse|The expression has no value.' extract 'p.grow(1)'
prints 'refuse|Select code inside a function body that parses.' extract 'int x;'

# A relative path is relative to the project directory, wherever cove runs in the project.
begin=$(at 'p.x * i')
prints "variable|$(at 'total += p.x')" \
    bash -c "cd source && '$COVE' check --extract variable:$begin:$((begin + 7)):source/main.cove | tr '\t' '|'"

prints $'refuse\tcove does not load /tmp/none.cove in this build.' "$COVE" check --extract variable:1:2:/tmp/none.cove
fails "'--extract' needs 'variable:<begin>:<end>:<file>'" "$COVE" check --extract function:1:2:x
fails "'--extract' belongs to 'cove check'" "$COVE" emit --extract variable:1:2:x
fails "'--extract' replaces '--index'" "$COVE" check --index --extract variable:1:2:x

# The other refusals and placements, in a file checked alone, which the fixture above leaves as it is for extracting
# functions: before the `for` of its first clause, after a `case` label; a loop's third clause, a `case` value, a
# static initializer, a deferred statement, several values, a function, and what is changed in place, also through
# parentheses, a destructuring and a vector's subscript; arguments of C macros, of a header and of the file; an
# `[[inline]]` statement that is not a declaration.
mkdir ../more
cat >../more/more.cove <<'COVE'
import std::libc::assert;

#define TWICE(x) ((x) + (x))

struct Inner {
    int x;
}

struct Outer {
    struct Inner inner;
}

[[discardable]] (int, int) pair(int v) {
    return v, v + 1;
}

int twice(int v) {
    return 2 * v;
}

int main() {
    int n = 3;
    int a = 0;
    int b = 0;
    struct Outer o = { { 1 } };
    float<4> v = { 1.0f, 2.0f, 3.0f, 4.0f };
    for (int i = n * 2; i > 0; i -= twice(1)) {
        a += i;
    }
    switch (a) {
    case 1 + 2: b = twice(n + 4);
        break;
    default:
        break;
    }
    static int s = 4 + 5;
    defer (void)twice(b * 3);
    a, b = pair(n);
    pair(n * 6);
    int (*fp)(int) = twice;
    int *q = &n;
    n++;
    (o).inner.x = 4;
    o.inner.x = 5;
    v[0] = 5.0f;
    assert(twice(n) > 1);
    b = TWICE(n - 1);
    [[inline]] b = twice(a + 7);
    return a + b + s + *q + fp(1) + (int)v[1];
}
COVE

# more TEXT [SKIP [LENGTH]]: the answer for LENGTH bytes (default: TEXT's) from SKIP bytes into TEXT in more.cove.
more() {
    local begin=$(($(grep -bo -F -- "$1" ../more/more.cove | head -1 | cut -d: -f1) + ${2:-0}))
    "$COVE" check --extract "variable:$begin:$((begin + ${3:-${#1}})):../more/more.cove" ../more/more.cove |
        tr '\t' '|'
}

# offset TEXT: the byte offset of TEXT in more.cove.
offset() {
    grep -bo -F -- "$1" ../more/more.cove | head -1 | cut -d: -f1
}

changed='refuse|The expression is changed or its address taken here; a variable would hold a copy.'
macro='refuse|The expression is an argument of a C macro, which may evaluate it once, several times or not at all.'
prints "variable|$(offset 'for (int i')" more 'n * 2'
prints "variable|$(offset 'b = twice(n + 4)')" more 'n + 4'
prints 'refuse|The expression runs on every iteration of its loop.' more 'twice(1)'
prints 'refuse|A case value must stay a constant.' more '1 + 2'
prints 'refuse|The initializer of a static, thread_local or constexpr object must stay a constant.' more '4 + 5'
prints 'refuse|The expression is in a deferred statement, which runs later (spec 7.12).' more 'b * 3'
prints 'refuse|A call that returns several values can only be destructured (spec 6.4).' more 'pair(n * 6)'
prints 'refuse|A function would become a function pointer in a variable.' more 'twice;' 0 5
prints "$changed" more 'a, b = pair' 0 1
prints "$changed" more '&n' 1 1
prints "$changed" more 'n++' 0 1
prints "$changed" more '(o).inner' 1 1
prints "$changed" more 'o.inner.x = 5' 0 7
prints "$changed" more 'v[0]' 0 1
prints "$macro" more 'twice(n) > 1' 0 8
prints "$macro" more 'n - 1'
prints "$inlined" more 'a + 7'
