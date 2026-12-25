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
prints "$fn|$(at 'Point p = {')|$(at 'int total = 0')
result|p|Point p|Point |" lift 'Point p = { 2, 3 };'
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
prints "refuse|'LIMIT' is declared in the selection and used after it, but is no variable; declare it before the selection." \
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

# Extract function's results: the variables the statements declare and later code uses, with their declarations and
# their types around the name; what cannot be returned; the objects whose address a call gets, which the user is told;
# and an address kept, which is refused where the object, or a result that may hold the address, is returned.
mkdir ../results
cat >../results/results.cove <<'COVE'
import std::libc::assert;
import std::libc::string as libc;
import std::list { List };
import std::map { Map };
import std::slice { Slice };
import std::string { Str, String };

typedef unsigned long Count;

typedef int Row[2];

struct P {
    char name[8];
    int x;
}

int add(int a, int b) {
    return a + b;
}

[[discardable]] (int, int) pair(int v) {
    return v, v + 1;
}

void keep(const int *p) {
    (void)p;
}

const char *find(const char *s) {
    return s;
}

int types(int v) {
    Map<int, int> outer = {};
    const int h = v;
    const char *const s = "x";
    const char *t = s;
    int const u = 1;
    int (*const cmp)(int, int) = add;
    const Count c = 1;
    struct P p = { "a", 1 };
    float<4> f = { 1.0f };
    List<int> xs = {};
    Map<int, int> m = {};
    Map<int, List<int>> deep = {};
    int a, const int b = pair(v);
    (void)outer.len();
    int inner = h * 2;
    (void)inner;
    int end = 0; // types
    (void)(xs.len() + m.len() + deep.len() + outer.len());
    return h + s[0] + t[0] + u + cmp(1, 2) + (int)c + p.x + (int)f[0] + a + b + end;
} // end types

int messages() {
    int before = 0;
    List<int> xs = {};
    (void)xs.push(1);
    (void)xs.push(2);
    int n = 1;
    keep(&n);
    String s = {};
    bool same = s == "a";
    struct P p = { "a", 1 };
    size_t len = libc::strlen(p.name);
    int ok = 1;
    assert(ok);
    size_t size = sizeof p.name;
    char first = p.name[0];
    int after = 0; // messages
    p.x = first;
    return before + n + same + (int)(xs.len() + s.len() + len + size) + ok + p.x + after;
} // end messages

int refused() {
    auto guess = 1;
    typedef int Word;
    static int kept = 1;
    constexpr int fixed = 1;
    int row[2] = { 1, 2 };
    Row named = { 1, 2 };
    int unset;
    struct { int x; } made = { 1 };
    [[maybe_unused]] int marked = 1;
    [[inline]] int inlined = add(1, 2);
    alignas(16) int aligned = 1;
    unset = 1;
    return guess + (int)sizeof(Word) + kept + fixed + row[0] + named[0] + unset + made.x + marked + inlined + aligned;
}

int addresses() {
    {
        int x = 1; int *p = &x;
        int y = *p; // used
        int z = x + y;
        (void)z;
    }
    {
        int x2 = 1; int *q = &x2;
        (void)q;
    }
    {
        int x3 = 1; int *r = &x3; int w = *r;
        (void)w;
    }
    {
        char b[4] = "ab"; const char *found = find(b);
        (void)found;
    }
    {
        int a[3] = {}; Slice<int> all = a;
        (void)all;
    }
    {
        size_t to = 2;
        int a2[3] = {}; Slice<int> some = a2[0:to];
        (void)some;
    }
    {
        const struct P *made = &(struct P){ "a", 1 };
        (void)made;
    }
    {
        int a3[3] = {};
        Slice<int> view = a3; int one = view[0]; Slice<int> rest = view[1:2];
        (void)(one + (int)view.len + (int)rest.len);
    }
    {
        struct P o = { "a", 1 }; const char *part = o.name;
        o.x = part[0];
    }
    {
        struct P many[2] = {}; int *arrow = &many->x;
        (void)arrow;
    }
    {
        int a4[2] = {}; int *star = &*a4;
        (void)star;
    }
    {
        struct P many2[2] = {}; const char *name = many2->name;
        (void)name;
    }
    {
        List<const int *> none = {}; for (int i = 0; i < 2; i++) { int turn = i; const int *at = &turn; keep(at); keep(&i); }
        (void)none.len();
    }

    return 0;
}

int leading(int n) {
    int low; static int hits = 0; alignas(16) int wide[2] = { 1, 2 }; [[inline]] int got = add(1, 2); auto guess = 1; int sum = got + wide[0]; low = sum + ++hits;
    n++; int late = 1; int *to = &late;
    typedef int Word; int arr[2] = {}; int part = arr[0];
    int arr2[2] = {}; [[inline]] n = add(1, 2);
    char s[] = "hi"; const char *c = s;
    int e, int g = pair(1); int *h = &e;
    const struct P *held = &(struct P){ "a", 1 }; int x = held->x;
    constexpr int table[2] = { 1, 2 }; int entry = table[0];
    return table[1] + entry + low + hits + wide[0] + guess + sum + *to + (int)sizeof(Word) + arr[0] + part + arr2[0] + *c + g + *h +
           held->x + x;
}
COVE

# results BEGIN END: the answer for the bytes from the first BEGIN to the start of the first END after it in
# results.cove, but its `function` and `use` lines, and with `kept` alone for a `kept` line.
results() {
    local text from to
    text=$(<../results/results.cove)
    from=${text%%"$1"*}
    to=${text#"$from"}
    to=${to%%"$2"*}
    "$COVE" check --extract "function:${#from}:$((${#from} + ${#to})):../results/results.cove" \
        ../results/results.cove | tr '\t' '|' | sed '/^function|/d; /^use|/d; s/^kept|.*/kept/'
}

prints 'param|v|value|int v
param|outer|pointer|Map<int, int> *outer
result|h|const int h|int |
result|s|const char *const s|const char *|
result|t|const char *t|const char *|
result|u|int const u|int |
result|cmp|int (*const cmp)(int, int)|int (*|)(int, int)
result|c|const Count c|Count |
result|p|struct P p|struct P |
result|f|float<4> f|float<4> |
result|xs|List<int> xs|List<int> |
result|m|Map<int, int> m|Map<int, int> |
result|deep|Map<int, List<int>> deep|Map<int, List<int>> |
result|a|int a|int |
result|b|const int b|int |' results 'const int h' 'int end = 0'

# A receiver, `&` in an argument, an operand and an array argument give a call an address; `assert`, whose expansion
# only reads its argument, `sizeof` and a subscript do not.
passed() {
    results "$1" "$2" | grep '^passed|' || true
}
prints "passed|'xs'
passed|'n'
passed|'s'
passed|'p'" passed 'List<int> xs = {};
    (void)xs.push(1)' 'int after = 0'

# refused NAME TEXT REASON: extracting the declaration TEXT, whose variable NAME later code uses, gives REASON.
refused() {
    prints "refuse|'$1' is declared in the selection and used after it, but $3; declare it before the selection." \
        results "$2" $'\n'
}
prints "refuse|'guess' is declared with auto; write its type first." results 'auto guess' $'\n'
refused kept 'static int kept' 'is static, extern, thread_local or constexpr'
refused fixed 'constexpr int fixed' 'is static, extern, thread_local or constexpr'
refused row 'int row[2]' 'is an array, which no function returns'
refused named 'Row named' 'is an array, which no function returns'
refused unset 'int unset;' 'has no initializer, so the new function might return it without a value'
refused made 'struct { int x; }' 'defines its type'
attribute='has an attribute or alignment, which its declaration at the call could not keep'
refused marked '[[maybe_unused]]' "$attribute"
refused aligned 'alignas(16)' "$attribute"
# `[[inline]]` marks the statement, which moves whole, so its variable has no attribute of its own.
prints 'result|inlined|int inlined|int |' results '[[inline]] int inlined' $'\n'

# keeps TEXT ANSWER: extracting the line of TEXT, which keeps the address of an object its first declarations declare,
# leaves those before the call, and gives ANSWER for the rest.
keeps() {
    prints "kept
$2" results "$1" $'\n'
}
keeps 'int x = 1; int *p' 'param|x|pointer|int *x
result|p|int *p|int *|'
keeps 'int x2 = 1;' 'param|x2|pointer|int *x2
result|q|int *q|int *|'
keeps 'int a[3]' 'param|a|pointer|int (*a)[3]
result|all|Slice<int> all|Slice<int> |'
keeps 'int a2[3]' 'param|to|value|size_t to
param|a2|pointer|int (*a2)[3]
result|some|Slice<int> some|Slice<int> |'
keeps 'struct P o = {' 'param|o|pointer|struct P *o
result|part|const char *part|const char *|'
keeps 'struct P many[2]' 'param|many|pointer|struct P (*many)[2]
result|arrow|int *arrow|int *|'
keeps 'int a4[2]' 'param|a4|pointer|int (*a4)[2]
result|star|int *star|int *|'
keeps 'struct P many2[2]' 'param|many2|pointer|struct P (*many2)[2]
result|name|const char *name|const char *|'
keeps 'int e, int g' 'param|e|pointer|int *e
result|h|int *h|int *|'
keeps 'const struct P *held' 'param|held|value|const struct P *held
result|x|int x|int |'
# Every declaration up to the last one that cannot move stays, whatever its reason; a parameter has no storage class,
# `alignas` or `[[inline]]`.
keeps 'int low;' 'param|low|pointer|int *low
param|hits|pointer|int *hits
param|wide|pointer|int (*wide)[2]
param|got|value|int got
result|sum|int sum|int |'

# The address of a `constexpr` object is one of a `const` object.
keeps 'constexpr int table[2]' 'param|table|pointer|const int (*table)[2]
result|entry|int entry|int |'

# Refused as before: nothing is left to move, a statement before the declaration is none, a type would stay behind, or
# the call would get the attribute of the first statement that moves. The refusal of the rest is shown when it has one.
address() {
    prints "refuse|The selection keeps the address of $1, which would end when the new function returns; declare it \
before the selection." results "$2" $'\n'
}
address 'a compound literal' 'const struct P *made'
address "'late'" 'n++; int late'
refused arr 'typedef int Word; int arr' 'is an array, which no function returns'
refused arr2 'int arr2[2]' 'is an array, which no function returns'
prints "refuse|'s' is an array sized by its initializer; write its size first." results 'char s[] = "hi"' $'\n'

# No result can hold the address; a call gets it; a slice's subscript and sub-slice are no calls of the user's.
prints 'result|w|int w|int |' results 'int x3 = 1;' $'\n'
prints "result|found|const char *found|const char *|
passed|'b'" results 'char b[4]' $'\n'
prints 'param|a3|pointer|int (*a3)[3]
result|view|Slice<int> view|Slice<int> |
result|one|int one|int |
result|rest|Slice<int> rest|Slice<int> |' results 'Slice<int> view' $'\n'
# An object of a block inside the statements ends there before the extraction too.
prints 'result|none|List<const int *> none|List<const int *> |' results 'List<const int *> none' $'\n'

# The whole answer when a declaration stays: `function` gives the first statement selected, `kept` the first that moves,
# and the other lines describe what moves.
cat >../results/kept.cove <<'COVE'
import std::list { List };

int main() {
    char buf[4] = "abc";
    List<int> xs = {};
    for (char *c = buf; *c != 0; c++) {
        (void)xs.push(*c);
    }
    return (int)xs.len();
} // end
COVE
# spot TEXT: the byte offset of TEXT in kept.cove.
spot() {
    grep -bo -F -- "$1" ../results/kept.cove | head -1 | cut -d: -f1
}
whole() {
    "$COVE" check --extract "function:$(spot 'char buf')":"$(spot '    return')":../results/kept.cove \
        ../results/kept.cove | tr '\t' '|'
}
prints "function|$(spot 'int main')|$(spot '} // end')|$(spot 'char buf')|$(spot 'return (int)')
kept|$(spot 'List<int> xs')
param|buf|pointer|char (*buf)[4]
result|xs|List<int> xs|List<int> |
passed|'xs'
use|$(spot 'buf; *c')|buf" whole

# The type of a parameter or result that names what the enclosing function declares: an array length that Cove computes
# is written as its number, any other name is refused, unless a parameter before it has the value it names.
mkdir ../own
cat >../own/own.cove <<'COVE'
constexpr int LIMIT = 3;
typedef int Shadow;

struct Box<T> {
    T item;
}

T pick<T>(int x) {
    return (T)x;
}

int lengths(int arg) {
    constexpr int N = 4;
    enum { M = 2 };
    char buf[N] = {};
    char expr[ N * 2 + 1 ] = {};
    char two[M][LIMIT][N] = {};
    char same[LIMIT] = {};
    char *names[N] = {};
    const char cbuf[N] = {};
    int row[M] = {};
    int (*ptr)[M] = &row;
    int (*cb)(int (*)[N]) = nullptr;
    typeof(LIMIT) z = 1;
    int grid[M][N] = {};
    atomic(int (*)[M][N]) at = &grid;
    (void)buf;
    (void)expr;
    (void)two;
    (void)same;
    (void)names;
    (void)cbuf;
    (void)ptr;
    (void)cb;
    (void)z;
    (void)at;
    for (int i = 0; i < N; i++) { buf[i] = 'a'; }
    char (*res)[N] = &buf;
    return (*res)[0] + arg;
}

int types() {
    constexpr int N = 4;
    typedef long Shadow;
    struct In { int a; };
    int x = 1;
    char buf[N] = {};
    typeof(x) y = 2;
    typeof(int[N]) held = {};
    Shadow s = 1;
    struct In in = {};
    Box<Shadow> box = {};
    typeof(pick<Shadow>(1)) picked = 1;
    int (*call)(struct In) = nullptr;
    char like[sizeof buf] = {};
    char big[sizeof(struct In)] = {};
    (void)y;
    (void)(x + y);
    x++; (void)y;
    (void)held;
    (void)s;
    (void)in;
    (void)box;
    (void)picked;
    (void)call;
    (void)like;
    (void)big;
    typeof(x) w = 5;
    return w;
}

int params(int n, int flat[sizeof n], int m[2][LIMIT]) {
    (void)flat[0];
    (void)(n + flat[0]);
    (void)m[0][0];
    return 0;
}
COVE

# own TEXT ANSWER: extracting the line that starts with TEXT gives ANSWER, but for its `function` and `use` lines.
own() {
    local text from line
    text=$(<../own/own.cove)
    from=${text%%"    $1"*}
    line=${text#"$from"}
    line=${line%%$'\n'*}
    prints "$2" eval '"$COVE" check --extract "function:'"${#from}:$((${#from} + ${#line}))"':../own/own.cove" \
        ../own/own.cove | tr "\t" "|" | sed "/^function|/d; /^use|/d"'
}

# names VARIABLE NAME: the refusal of the type of VARIABLE, which names NAME.
names() {
    echo "refuse|The type of '$1' names '$2', a name of this function that the new one's declaration cannot use."
}
own '(void)buf;' 'param|buf|pointer|char (*buf)[4]'
own '(void)expr;' 'param|expr|pointer|char (*expr)[9]'
own '(void)two;' 'param|two|pointer|char (*two)[2][LIMIT][4]'
own '(void)same;' 'param|same|pointer|char (*same)[LIMIT]'
own '(void)names;' 'param|names|pointer|char *(*names)[4]'
own '(void)cbuf;' 'param|cbuf|pointer|const char (*cbuf)[4]'
own '(void)ptr;' 'param|ptr|value|int (*ptr)[2]'
own '(void)cb;' 'param|cb|value|int (*cb)(int (*)[4])'
own '(void)z;' 'param|z|value|typeof(LIMIT) z'
own '(void)at;' 'param|at|value|atomic(int (*)[2][4]) at'
# As a parameter `N` is no constant, so the length is its number also where `N` is passed.
own 'for (int i' 'param|N|value|const int N
param|buf|pointer|char (*buf)[4]'
own 'char (*res)' 'param|N|value|const int N
param|buf|pointer|char (*buf)[4]
result|res|char (*res)[4]|char (*|)[4]'
own '(void)y;' "$(names y x)"
own '(void)(x + y);' 'param|x|value|int x
param|y|value|typeof(x) y'
own 'x++; (void)y;' "$(names y x)"
own '(void)held;' 'param|held|pointer|typeof(int[4]) *held'
own '(void)s;' "$(names s Shadow)"
own '(void)in;' "$(names in In)"
own '(void)box;' "$(names box Shadow)"
own '(void)picked;' "$(names picked Shadow)"
own '(void)call;' "$(names call In)"
own '(void)like;' "$(names like buf)"
own '(void)big;' "$(names big In)"
own 'typeof(x) w' "$(names w x)"
own '(void)flat[0];' "$(names flat n)"
own '(void)(n + flat[0]);' 'param|n|value|int n
param|flat|value|int flat[sizeof n]'
own '(void)m[0][0];' 'param|m|value|int m[2][LIMIT]'
