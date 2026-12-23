# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove check --extract (docs/build/editor-index.md, The extract query): for a selection that is a whole expression of a
# statement, the offset of the statement a variable's declaration goes before; otherwise the reason it cannot be
# extracted, in the order of the refusals; a file the build does not load; and the option's errors.

mkdir -p ext/source
cd ext
printf '[project]\nname = "ext"\n' >cove.project
cat >source/main.cove <<'COVE'
import std::libc::io;
import std::string { Str, String };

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

size_t both(Str a, Str b) {
    return a.len + b.len;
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
    String name = {};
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
    total += (int)width(name);
    total += (int)both("a", name);
    total += name == "n";
    total += "m" == name;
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
# A call whose argument becomes its view (spec 7.7) is whole up to its `)`.
prints "variable|$(at 'total += (int)width(name)')" extract 'width(name)'
prints "variable|$(at 'return a;')" ask variable "$(($(at 'return a;') + 7))" "$(($(at 'return a;') + 8))"
prints "$inlined" extract 'twice(2)'
prints 'refuse|Select a whole expression of a statement.' extract 'p.area() + (int)width'
# The view a string type becomes, as an argument or a comparison's operand, is written nowhere of its own.
prints 'refuse|Select a whole expression of a statement.' extract '(name)'
prints 'refuse|Select a whole expression of a statement.' extract '("a", name)'
prints 'refuse|Select a whole expression of a statement.' extract 'name =='
prints 'refuse|Select a whole expression of a statement.' extract '== name'
prints 'refuse|This string literal becomes a Str only where it is written (spec 7.7).' extract '"ab"'
prints 'refuse|The expression runs only in some cases, or after another part of its statement, so it cannot run first.' \
    extract 'p.y > 1'
prints 'refuse|The expression runs on every iteration of its loop.' extract 'i < 3'
prints 'refuse|The expression is changed or its address taken here; a variable would hold a copy.' \
    ask variable "$(at 'total += p.x')" "$(($(at 'total += p.x') + 5))"
prints 'refuse|The expression is changed or its address taken here; a variable would hold a copy.' \
    ask variable "$(at 'name);')" "$(($(at 'name);') + 4))"
prints 'refuse|An array would become a pointer in a variable.' \
    ask variable "$(at 'buf, sizeof')" "$(($(at 'buf, sizeof') + 3))"
prints 'refuse|The expression is not evaluated here (sizeof, alignof).' extract 'p.x * 2'
prints 'refuse|Put the statement in braces first.' extract 'p.y * 2'
prints 'refuse|The expression has no value.' extract 'p.grow(1)'
prints 'refuse|Select code inside a function body that parses.' extract 'int x;'

# Extract function: the statements, the enclosing function and the locals that become parameters, by value or by
# pointer, with the uses of the pointer ones; `p` goes by pointer although the loop only reads it, since `main` calls
# methods that receive its address. Then the refusals the fixture holds.
# lift TEXT: the answer for extracting TEXT as a function.
lift() {
    ask function "$(at "$1")" "$(($(at "$1") + ${#1}))"
}

fn="function|$(at 'int main')|$(at '} // end main')"
prints "$fn|$(at 'for (int i')|$(at 'if (total > 100)')
param|p|pointer|Point *p
param|total|pointer|int *total
use|$(at 'total += p.x')|total
use|$(at 'p.x * i')|p
use|$(at 'total > 4')|total" ask function "$(at 'for (int i')" "$(at 'if (total > 100)')"
prints "$fn|$(at 'io::snprintf')|$(at '[[inline]]')
param|total|value|int total
param|buf|pointer|char (*buf)[16]
use|$(at 'buf, sizeof')|buf
use|$(($(at 'buf, sizeof') + 12))|buf" ask function "$(at 'io::snprintf')" "$(at '[[inline]]')"
prints "refuse|'p' is declared in the selection and used after it; declare it before the selection." \
    lift 'Point p = { 2, 3 };'
prints 'refuse|The selection holds a return.' lift 'return 2 * v;'
prints 'refuse|The selection holds a break, continue, case or default of a statement around it.' lift 'break;'
prints 'refuse|Extracting from a generic body is not supported yet (spec 8).' lift 'return a;'
impl='refuse|Extracting a function from an impl is not supported yet: Cove has no private impl members (spec 9).'
prints "$impl" ask function "$(at 'self.x += by')" "$(at '} // end grow')"
prints "$impl" lift 'int h = self.y;'
prints 'refuse|Select whole statements of one block.' lift 'p.x * i'

# A relative path is relative to the project directory, wherever cove runs in the project.
begin=$(at 'p.x * i')
prints "variable|$(at 'total += p.x')" \
    bash -c "cd source && '$COVE' check --extract variable:$begin:$((begin + 7)):source/main.cove | tr '\t' '|'"

prints $'refuse\tcove does not load /tmp/none.cove in this build.' "$COVE" check --extract variable:1:2:/tmp/none.cove
fails "'--extract' needs '<variable or function>:<begin>:<end>:<file>'" "$COVE" check --extract other:1:2:x
fails "'--extract' belongs to 'cove check'" "$COVE" emit --extract variable:1:2:x
fails "'--extract' replaces '--index'" "$COVE" check --index --extract variable:1:2:x

# The other refusals and placements, in a file checked alone, which the fixture above leaves as it is for extracting
# functions: before the `for` of its first clause, after a `case` label; a loop's third clause, a `case` value, a
# static initializer, a deferred statement, several values, a function, and what is changed in place, also through
# parentheses, a destructuring and a vector's subscript; arguments of C macros of two headers; an
# `[[inline]]` statement that is not a declaration.
mkdir ../more
echo '#define TWICE(x) ((x) + (x))' >../more/twice.h
cat >../more/more.cove <<'COVE'
import std::libc::assert;
import c "twice.h";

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
    {
        int n = twice(n);
        b += n;
    }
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
prints "refuse|The expression names 'n', which its own declaration declares: before the declaration, the name would mean \
another." more 'int n = twice(n)' 8 8

# Extract function's other refusals and parameters, in a file checked alone: declarations kept as written without
# storage classes, a local whose address the function takes, stores through a destructuring, a member and a vector's
# subscript, a defer around the selection; a selection naming an enum constant, an auto local or the named variadic
# parameter, a continue, a case, a goto, a preprocessor line, a defer of its own, a macro a header of its own directory
# defines, while a system header's macro is allowed.
mkdir -p ../fns/ffi
echo '#define GUARD(x) if (!(x)) return -2' >../fns/ffi/guard.h
cat >../fns/fns.cove <<'COVE'
import std::libc::assert;
import c "ffi/guard.h";

typedef unsigned long Count;

typedef int Arr[4];

struct Person {
    char name[8];
}

int shared = 0;

void fill(char *s) {
    s[0] = 'B';
}

struct Inner {
    int x;
}

[[discardable]] (int, int) pair(int v) {
    return v, v + 1;
}

int add(int a, int b) {
    return a + b;
}

int run(const Count limit, int step, ...args) {
    enum Color { RED, GREEN };
    static int calls = 0;
    int n = 0;
    int a = 0;
    int b = 0;
    int got = 0;
    struct Inner o = { 1 };
    float<4> v = { 1.0f, 2.0f, 3.0f, 4.0f };
    int (*cmp)(int, int) = add;
    auto it = 4;
    int *q = &n;
    calls += n + step + (int)limit + cmp(1, 2);
    a, b = pair(n);
    o.x = 5;
    v[0] = 5.0f;
    int color = RED;
    int seen = it;
    step--;
    (void)args;
    for (int i = 0; i < 2; i++) {
        if (i == 1) {
            continue;
        }
        defer calls--;
    }
    switch (n) {
    case 0:
        n = 1;
        break;
    default:
        break;
    }
again:
    if (n < 2) {
        n++;
        goto again;
    }
#ifdef NEVER
    n = 9;
#endif
    {
        defer n++;
        got += 1;
    }
    n = a * 2;
    GUARD(b > 0);
    b = a;
    return got + color + seen + *q + a + b + o.x + (int)v[1];
} // end run

int more() {
    static int hits = 0;
    extern int shared;
    struct Person person = { "Al" };
    Arr arr = { 0 };
    volatile int flag = 0;
    int count = 0;
    int	wide = 2;
    const
        int tall = 3;
    char note[] = "hi";
    int r = 0;
    r += 1;
    enum { LIMIT = 5 };
    (void)sizeof note;
    fill(person.name);
    assert(count);
    (void)(hits + shared + flag + (int)sizeof arr + wide + tall);
    return person.name[0] + count + LIMIT;
} // end more
COVE

# fns BEGIN END: the answer for bytes BEGIN to END of fns.cove; within TEXT: TEXT's offset there.
fns() {
    "$COVE" check --extract "function:$1:$2:../fns/fns.cove" ../fns/fns.cove | tr '\t' '|'
}
within() {
    grep -bo -F -- "$1" ../fns/fns.cove | head -1 | cut -d: -f1
}
# alone TEXT: the answer for extracting TEXT of fns.cove.
alone() {
    fns "$(within "$1")" "$(($(within "$1") + ${#1}))"
}

run="function|$(within 'int run')|$(within '} // end run')"
prints "$run|$(within 'calls +=')|$(within 'a, b = pair')
param|limit|value|const Count limit
param|step|value|int step
param|calls|pointer|int *calls
param|n|pointer|int *n
param|cmp|value|int (*cmp)(int, int)
use|$(within 'calls +=')|calls
use|$(within 'n + step')|n" fns "$(within 'calls +=')" "$(within 'a, b = pair')"
prints "$run|$(within 'a, b = pair')|$(within 'int color')
param|n|pointer|int *n
param|a|pointer|int *a
param|b|pointer|int *b
param|o|pointer|struct Inner *o
param|v|pointer|float<4> *v
use|$(within 'a, b = pair')|a
use|$(($(within 'a, b = pair') + 3))|b
use|$(($(within 'pair(n)') + 5))|n
use|$(within 'o.x = 5')|o
use|$(within 'v[0] = 5')|v" fns "$(within 'a, b = pair')" "$(within 'int color')"
prints "$run|$(within 'got += 1')|$(($(within 'got += 1') + 14))
param|got|pointer|int *got
use|$(within 'got += 1')|got" alone 'got += 1;'
prints "refuse|The selection names 'RED', an enum constant declared in the function." alone 'int color = RED;'
# By pointer whatever the selection does: static storage, a struct, an array type, a volatile; by pointer too, an
# argument of a header's macro; declarations with a tab and a line break, written with single spaces.
prints "function|$(within 'int more')|$(within '} // end more')|$(within 'fill(person')|$(within 'return person')
param|hits|pointer|int *hits
param|shared|pointer|int *shared
param|person|pointer|struct Person *person
param|arr|pointer|Arr *arr
param|flag|pointer|volatile int *flag
param|count|pointer|int *count
param|wide|value|int wide
param|tall|value|const int tall
use|$(($(within 'fill(person') + 5))|person
use|$(($(within 'assert(count') + 7))|count
use|$(($(within '(void)(hits') + 7))|hits
use|$(($(within '+ shared') + 2))|shared
use|$(($(within '+ flag') + 2))|flag
use|$(($(within 'sizeof arr') + 7))|arr" fns "$(within 'fill(person')" "$(within 'return person')"
prints "refuse|'it' is declared with auto; write its type first." alone 'int seen = it;'
prints "refuse|'note' is an array sized by its initializer; write its size first." alone '(void)sizeof note;'
prints "refuse|'LIMIT' is declared in the selection and used after it; declare it before the selection." \
    alone 'enum { LIMIT = 5 };'
prints "refuse|'args' cannot be passed to another function." alone '(void)args;'
prints 'refuse|The selection holds a break, continue, case or default of a statement around it.' alone 'continue;'
prints 'refuse|The selection holds a break, continue, case or default of a statement around it.' \
    fns "$(within 'case 0:')" "$(within 'default:')"
prints 'refuse|The selection holds a goto or a label.' alone 'goto again;'
prints 'refuse|The selection holds a preprocessor line.' fns "$(within '#ifdef')" "$(($(within '#endif') + 6))"
prints 'refuse|A defer at the selection'"'"'s own level would run at the end of the new function (spec 7.12).' \
    alone 'defer calls--;'
prints "refuse|'GUARD' is a macro of this project; its body is not looked into." \
    fns "$(within 'GUARD(b')" "$(($(within 'b = a;') + 6))"

# Parameters declared as arrays are pointers, to the element or to the array of the other dimensions, so by pointer
# each is a pointer to that pointer, whatever its number of dimensions.
mkdir ../arrays
cat >../arrays/arrays.cove <<'COVE'
void shift(int m[][2], int r[], int c[2][3][4]) {
    m = m + 1;
    r = r + 1;
    c = c + 1;
    (void)(m[0][0] + r[0] + c[0][0][0]);
}
COVE
# placed TEXT [SKIP]: the offset SKIP bytes (default 0) into the first TEXT of arrays.cove; shifted BEGIN END: the
# answer for bytes BEGIN to END there.
placed() {
    echo $(($(grep -bo -F -- "$1" ../arrays/arrays.cove | head -1 | cut -d: -f1) + ${2:-0}))
}
shifted() {
    "$COVE" check --extract "function:$1:$2:../arrays/arrays.cove" ../arrays/arrays.cove | tr '\t' '|'
}
prints "function|0|$(placed '}')|$(placed 'm = m')|$(placed '(void)')
param|m|pointer|int (**m)[2]
param|r|pointer|int (**r)
param|c|pointer|int (**c)[3][4]
use|$(placed 'm = m')|m
use|$(placed 'm = m' 4)|m
use|$(placed 'r = r')|r
use|$(placed 'r = r' 4)|r
use|$(placed 'c = c')|c
use|$(placed 'c = c' 4)|c" shifted "$(placed 'm = m')" "$(placed '(void)')"
