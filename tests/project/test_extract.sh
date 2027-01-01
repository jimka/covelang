# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# cove check --extract (docs/build/editor-index.md, The extract query): the edits that extract a variable or a function
# or inline a variable, applied to the file, with where the name to rename is and what the user is told; otherwise the
# reason there are none, in the order of the refusals; a file the build does not load; and the option's errors.

# edited.py FILE [write]: what the answer on stdin makes of FILE: a refusal and a message as they are, with `|` for each
# tab; each line the edits take out after a `-` and each they put in after a `+`; and the text from the place of the
# rename to the end of its line. With `write`, FILE gets the edits, and a refusal alone is printed.
cat >edited.py <<'PY'
import difflib
import re
import sys

UNESCAPED = {"\\\\": "\\", "\\n": "\n", "\\t": "\t"}
path, write = sys.argv[1], sys.argv[2:] == ["write"]
text = open(path, "rb").read()

for kind, _, rest in (line.partition("\t") for line in sys.stdin.read().splitlines()):
    if kind == "fix":
        fields = [re.sub(r"\\[\\nt]", lambda m: UNESCAPED[m[0]], field) for field in rest.split("\t")[1:]]
        at, out = 0, b""

        for start, end, new in zip(*[iter(fields)] * 3):
            assert at <= int(start) <= int(end) <= len(text), fields
            out += text[at:int(start)] + new.encode()
            at = int(end)

        out += text[at:]
        lines = [each.decode().split("\n") for each in (text, out)]
        changed = [line[0] + line[2:] for line in difflib.ndiff(*lines) if line[0] in "+-"]
        print("\n".join(changed) if not write else "", end="" if write else "\n")
    elif kind == "rename":
        print("rename|" + out[int(rest):].split(b"\n")[0].decode())
    elif not write or kind == "refuse":
        print(rest if write else f"{kind}|{rest}")

if write and "out" in globals():
    open(path, "wb").write(out)
PY
edited=$PWD/edited.py

mkdir -p ext/source
cd ext
printf '[project]\nname = "ext"\n' >cove.project
cat >source/main.cove <<'COVE'
import std::libc::io;
import std::list { List };
import std::slice { Slice };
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

int length(Slice<const int> v) {
    return (int)v.len;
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
    List<int> list = {};
    total += length(list);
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

# ask KIND BEGIN END: what the answer for bytes BEGIN to END makes of main.cove.
ask() {
    "$COVE" check --extract "$1:$2:$3:$PWD/source/main.cove" | python3 "$edited" source/main.cove
}

# extract TEXT: the answer for extracting TEXT as a variable.
extract() {
    ask variable "$(at "$1")" "$(($(at "$1") + ${#1}))"
}

prints '-        total += p.x * i;
+        auto value = p.x * i;
+        total += value;
rename|value;' extract 'p.x * i'
prints '+        auto value = w * h;
-        return w * h;
+        return value;
rename|value;' extract 'w * h'
prints '+    auto value = p.area() + (int)width("ab");
-    io::printf("%s %d\n", buf, p.area() + (int)width("ab") + first<int>(t, 0));
+    io::printf("%s %d\n", buf, value + first<int>(t, 0));
rename|value + first<int>(t, 0));' extract 'p.area() + (int)width("ab")'
prints '+    auto value = first<int>(t, 0);
-    io::printf("%s %d\n", buf, p.area() + (int)width("ab") + first<int>(t, 0));
+    io::printf("%s %d\n", buf, p.area() + (int)width("ab") + value);
rename|value);' extract 'first<int>(t, 0)'
# A call whose argument becomes its view (spec 7.7) is whole up to its `)`.
prints '+    auto value = width(name);
-    total += (int)width(name);
+    total += (int)value;
rename|value;' extract 'width(name)'
prints '+    auto value = a;
-    return a;
+    return value;
rename|value;' ask variable "$(($(at 'return a;') + 7))" "$(($(at 'return a;') + 8))"
prints "$inlined" extract 'twice(2)'
prints 'refuse|Select a whole expression of a statement.' extract 'p.area() + (int)width'
# The view a string type becomes, as an argument or a comparison's operand, is written nowhere of its own.
prints 'refuse|Select a whole expression of a statement.' extract '(name)'
prints 'refuse|Select a whole expression of a statement.' extract '("a", name)'
# A `List` passed for a slice parameter is a made call too, at the call's `(`.
prints '-    total += length(list);
+    auto value = length(list);
+    total += value;
rename|value;' extract 'length(list)'
prints 'refuse|Select a whole expression of a statement.' extract '(list)'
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

prints '+    helper(&p, &total);
-    for (int i = 0; i < 3; i++) {
-        total += p.x * i;
-        if (total > 4) {
-            break;
-        }
-    }
+static void helper(Point *p, int *total) {
+    for (int i = 0; i < 3; i++) {
+        (*total) += (*p).x * i;
+        if ((*total) > 4) {
+            break;
+        }
+    }
+}
+
rename|helper(&p, &total);' ask function "$(at 'for (int i')" "$(at 'if (total > 100)')"
prints '-    io::snprintf(buf, sizeof buf, "%d", total);
+    helper(total, &buf);
+static void helper(int total, char (*buf)[16]) {
+    io::snprintf((*buf), sizeof (*buf), "%d", total);
+}
+
rename|helper(total, &buf);' ask function "$(at 'io::snprintf')" "$(at '[[inline]]')"
prints '-    Point p = { 2, 3 };
+    Point p = helper();
+static Point helper() {
+    Point p = { 2, 3 };
+    return p;
+}
+
rename|helper();' lift 'Point p = { 2, 3 };'
prints 'refuse|The selection holds a return.' lift 'return 2 * v;'
prints 'refuse|The selection holds a break, continue, case or default of a statement around it.' lift 'break;'
prints 'refuse|Extracting from a generic body is not supported yet (spec 8).' lift 'return a;'
impl='refuse|Extracting a function from an impl is not supported yet: Cove has no private impl members (spec 9).'
prints "$impl" ask function "$(at 'self.x += by')" "$(at '} // end grow')"
prints "$impl" lift 'int h = self.y;'
prints 'refuse|Select whole statements of one block.' lift 'p.x * i'

# The first of `value`, `value2`… and of `helper`, `helper2`… that is no word of the file, comments included; the text
# moved keeps what its lines are indented by beyond the least of them, whatever --indent says; and offsets count bytes.
# A selection may start or end in blanks and take whole comments with it, but no part of one.
cat >fresh.cove <<'COVE'
int value(int helpers) {
    int value2 = helpers; // helper é
	for (int i = 0; i < 3; i++) {

		value2 += i /* é */ * 2;
	} // done
    return value2;
}
COVE
# fresh KIND FROM TO [ARGS...]: the answer for the bytes from the first FROM to the end of the first TO.
fresh() {
    local text from to kind=$1
    text=$(<fresh.cove)
    from=${text%%"$2"*}
    to=${text%%"$3"*}$3
    shift 3
    LC_ALL=C bytes=$(printf %s "$from" | wc -c):$(printf %s "$to" | wc -c)
    "$COVE" check --extract "$kind:$bytes:fresh.cove" "$@" fresh.cove | python3 "$edited" fresh.cove
}
prints '-		value2 += i /* é */ * 2;
+		auto value3 = i /* é */ * 2;
+		value2 += value3;
rename|value3;' fresh variable ' i /*' '* 2'
loop='-	for (int i = 0; i < 3; i++) {
-
-		value2 += i /* é */ * 2;
-	} // done
+	helper2(&value2);
+STEPfor (int i = 0; i < 3; i++) {
+STEP	(*value2) += i /* é */ * 2;
+STEP} // done'
moved() {
    fresh function "$@" | grep -v '^rename\|^+static\|^+}\|^+$' | sort
}
prints "$(sort <<<"${loop//STEP/    }")" moved $'\n\tfor' 'done'
prints "$(sort <<<"${loop//STEP/  }")" moved $'\n\tfor' $'done\n' --indent 2
prints "$(sort <<<"${loop//STEP/$'\t'}")" moved $'\tfor' 'done' --indent tab
prints 'refuse|Select whole statements of one block.' fresh function 'for (int i' '} // do'
prints 'refuse|Select whole statements of one block.' fresh function 'elper é' '} // done'
fails "'--indent' needs a number" "$COVE" check --extract variable:1:2:fresh.cove --indent x fresh.cove

# A parameter list typed in an editor, read without a file: each parameter's text around its name, blanks included, and
# after its `=`; no name; `Self`; a macro's type and a function pointer of a type nothing declares; the comma between type
# arguments, which splits nothing, and `<` after `=` and in an array's length, which compares; literals and comments;
# variable arguments; and what is no list.
while IFS='~' read -r list answer; do
    prints "$answer" bash -c '"$COVE" check --extract "parameters:$1" | tr "\t\n" "|;"' - "$list"
done <<'END'
~
void~
int a, const char *s /* , */ = "a,)"~parameter|int |a|;parameter| const char *|s| /* , */ | "a,)";
int n = (pick<int, long>(1))~parameter|int |n| | (pick<int, long>(1));
int n = pick<int, long>(1)~refuse|expected ')' to close the parameter list, found '>';
int (*cb)(int x), int (*rows)[4], int a[static 4]~parameter|int (*|cb|)(int x);parameter| int (*|rows|)[4];parameter| int |a|[static 4];
map::Map<int, List<int>> *m = nullptr, int n~parameter|map::Map<int, List<int>> *|m| | nullptr;parameter| int |n|;
int a[of(n < 4)], bool b = 1 < 2, int c = 3 > 2~parameter|int |a|[of(n < 4)];parameter| bool |b| | 1 < 2;parameter| int |c| | 3 > 2;
VEC(int, 4) v, foo (*cb)(int)~parameter|VEC(int, 4) |v|;parameter| foo (*|cb|)(int);
char c = ',', int n = 1'000~parameter|char |c| | ',';parameter| int |n| | 1'000;
int, int d =~parameter|int||;parameter| int |d| |;
const Self *other, int k = Self::size~parameter|const Self *|other|;parameter| int |k| | Self::size;
int a, ...args~parameter|int |a|;variadic| ...args;
int a), (int b~refuse|The brackets do not match.;
int a); int g(int b~refuse|The brackets do not match.;
int a // one~refuse|The brackets do not match.;
int a[, int b~refuse|expected ']' to close the array size, found ')';
int a, ...args, int b~refuse|expected ')' to close the parameter list, found ',';
END

# A relative path is relative to the project directory, wherever cove runs in the project.
begin=$(at 'p.x * i')
prints '-        total += p.x * i;
+        auto value = p.x * i;
+        total += value;
rename|value;' \
    bash -c "cd source && '$COVE' check --extract variable:$begin:$((begin + 7)):source/main.cove | python3 '$edited' main.cove"

prints $'refuse\tcove does not load /tmp/none.cove in this build.' "$COVE" check --extract variable:1:2:/tmp/none.cove
fails "'--extract' needs '<variable, function or inline>:<begin>:<end>:<file>'" "$COVE" check --extract other:1:2:x
fails "'--extract' belongs to 'cove check'" "$COVE" emit --extract variable:1:2:x
fails "'--extract' replaces '--index'" "$COVE" check --index --extract variable:1:2:x

# The other refusals and placements, in a file checked alone, which the fixture above leaves as it is for extracting
# functions: before the `for` of its first clause, after a `case` label; a loop's third clause, a `case` value, a
# static initializer, a deferred statement, several values, a function, and what is changed in place, also through
# parentheses, a destructuring and a vector's subscript; arguments of C macros of two headers; an
# `[[inline]]` statement that is not a declaration.
mkdir ../more
printf '#define TWICE(x) ((x) + (x))\n#define ONE(x) (1 x)\n' >../more/twice.h
cat >../more/more.cove <<'COVE'
import std::libc::assert;
import c "inttypes.h";
import std::libc::io;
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

int inner_x(struct Inner i) {
    return i.x;
}

T id<T>(T v) {
    return v;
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
    b += __builtin_clz(8u + 1u);
    [[inline]] b = twice(a + 7);
    b += (int)sizeof(int);
    b += (int)alignof(long);
    b += inner_x((struct Inner){});
    fp = id<int>;
    io::printf("%" PRId64 "\n", (long)n);
    b += id<int>(n);
    b += twice((n + 9));
    b += 3 * n + 5;
    b += ONE();
    b += __builtin_types_compatible_p(int, const long);
    int many[1 + 9];
    b += (int)sizeof many;
    return a + b + s + *q + fp(1) + (int)v[1];
}
COVE

# more TEXT [SKIP [LENGTH]]: the answer for LENGTH bytes (default: TEXT's) from SKIP bytes into TEXT in more.cove.
more() {
    local begin=$(($(grep -bo -F -- "$1" ../more/more.cove | head -1 | cut -d: -f1) + ${2:-0}))
    "$COVE" check --extract "variable:$begin:$((begin + ${3:-${#1}})):../more/more.cove" ../more/more.cove |
        python3 "$edited" ../more/more.cove
}

# offset TEXT: the byte offset of TEXT in more.cove.
offset() {
    grep -bo -F -- "$1" ../more/more.cove | head -1 | cut -d: -f1
}

changed='refuse|The expression is changed or its address taken here; a variable would hold a copy.'
macro='refuse|The expression is an argument of a C macro, which may evaluate it once, several times or not at all.'
prints '+    auto value = n * 2;
-    for (int i = n * 2; i > 0; i -= twice(1)) {
+    for (int i = value; i > 0; i -= twice(1)) {
rename|value; i > 0; i -= twice(1)) {' more 'n * 2'
prints '-    case 1 + 2: b = twice(n + 4);
+    case 1 + 2: auto value = n + 4;
+    b = twice(value);
rename|value);' more 'n + 4'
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
# A builtin function of clang's is no macro.
prints '+    auto value = 8u + 1u;
-    b += __builtin_clz(8u + 1u);
+    b += __builtin_clz(value);
rename|value);' more '8u + 1u'
prints "$inlined" more 'a + 7'
# A whole expression that ends in a type, a brace or type arguments, a string literal of pieces, and parentheses.
prints '-    b += (int)sizeof(int);
+    auto value = sizeof(int);
+    b += (int)value;
rename|value;' more 'sizeof(int)'
prints '-    b += (int)alignof(long);
+    auto value = alignof(long);
+    b += (int)value;
rename|value;' more 'alignof(long)'
prints '-    b += inner_x((struct Inner){});
+    auto value = (struct Inner){};
+    b += inner_x(value);
rename|value);' more '(struct Inner){}'
prints 'refuse|A function would become a function pointer in a variable.' more 'id<int>;' 0 7
prints 'refuse|An array would become a pointer in a variable.' more '"%" PRId64 "\n"'
prints '-    b += id<int>(n);
+    auto value = id<int>(n);
+    b += value;
rename|value;' more 'id<int>(n)'
prints '-    b += twice((n + 9));
+    auto value = twice((n + 9));
+    b += value;
rename|value;' more 'twice((n + 9))'
prints '-    b += twice((n + 9));
+    auto value = (n + 9);
+    b += twice(value);
rename|value);' more 'twice((n + 9))' 6 7
prints '+    auto value = n + 9;
-    b += twice((n + 9));
+    b += twice((value));
rename|value));' more 'twice((n + 9))' 7 5
# No whole expression: `n + 5` of `(3 * n) + 5`, an empty argument, a type, and an expression in one.
prints 'refuse|Select a whole expression of a statement.' more '3 * n + 5' 4 5
prints 'refuse|Select a whole expression of a statement.' more 'ONE()' 4 0
prints 'refuse|Select a whole expression of a statement.' more 'const long'
prints 'refuse|Select a whole expression of a statement.' more '[1 + 9]' 1 5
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
    "$COVE" check --extract "function:$1:$2:../fns/fns.cove" ../fns/fns.cove | python3 "$edited" ../fns/fns.cove
}
within() {
    grep -bo -F -- "$1" ../fns/fns.cove | head -1 | cut -d: -f1
}
# alone TEXT: the answer for extracting TEXT of fns.cove.
alone() {
    fns "$(within "$1")" "$(($(within "$1") + ${#1}))"
}

prints '-    calls += n + step + (int)limit + cmp(1, 2);
+    helper(limit, step, &calls, &n, cmp);
+static void helper(const Count limit, int step, int *calls, int *n, int (*cmp)(int, int)) {
+    (*calls) += (*n) + step + (int)limit + cmp(1, 2);
+}
+
rename|helper(limit, step, &calls, &n, cmp);' fns "$(within 'calls +=')" "$(within 'a, b = pair')"
prints '+    helper(&n, &a, &b, &o, &v);
-    a, b = pair(n);
-    o.x = 5;
-    v[0] = 5.0f;
+static void helper(int *n, int *a, int *b, struct Inner *o, float<4> *v) {
+    (*a), (*b) = pair((*n));
+    (*o).x = 5;
+    (*v)[0] = 5.0f;
+}
+
rename|helper(&n, &a, &b, &o, &v);' fns "$(within 'a, b = pair')" "$(within 'int color')"
prints '-        got += 1;
+        helper(&got);
+
+static void helper(int *got) {
+    (*got) += 1;
+}
rename|helper(&got);' alone 'got += 1;'
prints "refuse|The selection names 'RED', an enum constant declared in the function." alone 'int color = RED;'
# By pointer whatever the selection does: static storage, a struct, an array type, a volatile; by pointer too, an
# argument of a header's macro; declarations with a tab and a line break, written with single spaces.
prints '+    helper(&hits, &shared, &person, &arr, &flag, &count, wide, tall);
-    fill(person.name);
-    assert(count);
-    (void)(hits + shared + flag + (int)sizeof arr + wide + tall);
+static void helper(int *hits, int *shared, struct Person *person, Arr *arr, volatile int *flag, int *count, int wide, const int tall) {
+    fill((*person).name);
+    assert((*count));
+    (void)((*hits) + (*shared) + (*flag) + (int)sizeof (*arr) + wide + tall);
+}
+
rename|helper(&hits, &shared, &person, &arr, &flag, &count, wide, tall);' fns "$(within 'fill(person')" "$(within 'return person')"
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
    "$COVE" check --extract "function:$1:$2:../arrays/arrays.cove" ../arrays/arrays.cove |
        python3 "$edited" ../arrays/arrays.cove
}
prints '+    helper(&m, &r, &c);
-    m = m + 1;
-    r = r + 1;
-    c = c + 1;
+static void helper(int (**m)[2], int (**r), int (**c)[3][4]) {
+    (*m) = (*m) + 1;
+    (*r) = (*r) + 1;
+    (*c) = (*c) + 1;
+}
+
rename|helper(&m, &r, &c);' shifted "$(placed 'm = m')" "$(placed '(void)')"

# Extract function's results: the variables the statements declare and later code uses, with their declarations and
# their types around the name; what cannot be returned; the objects whose address a call gets, which the user is told;
# and an address kept, which is refused where the object, or a result that may hold the address, is returned.
mkdir ../results
cat >../results/results.cove <<'COVE'
import std::deque { Deque };
import std::libc::assert;
import std::libc::string as libc;
import std::list { Cap4, List, SmallList };
import std::map { Map };
import std::slice { AsSlice, Slice };
import std::string { Str, String };

typedef unsigned long Count;

typedef int Row[2];
struct Cells { int cells[2]; }
impl AsSlice<int> for Cells { Slice<const int> as_slice() const { return self.cells; } }
int first_of(Slice<const int> part) { return part[0]; }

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

int length_of(Slice<int> part) {
    return (int)part.len;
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
        size_t skip = 1;
        Str word = "word"; char letter = word[0]; Str end = word[skip:];
        (void)(letter + (int)word.len + (int)end.len);
    }
    {
        List<int> held = {}; int lead = held[0]; Slice<int> tail = held[1:];
        (void)(lead + (int)held.len() + (int)tail.len);
    }
    {
        SmallList<int, Cap4> few = {}; int lead2 = few[0];
        (void)(lead2 + (int)few.len());
    }
    {
        SmallList<int, Cap4> few2 = {}; Slice<int> tail3 = few2.as_slice_mut();
        (void)((int)few2.len() + (int)tail3.len);
    }
    {
        SmallList<int, Cap4> few3 = {}; int *lead4 = &few3[0];
        (void)lead4;
    }
    {
        SmallList<int, Cap4> few4 = {}; Slice<int> tail4 = few4[1:];
        (void)tail4;
    }
    {
        SmallList<int, Cap4> few5 = {}; int sum5 = add(few5[0], length_of(few5[1:]));
        (void)(sum5 + (int)few5.len());
    }
    {
        SmallList<int, Cap4> few6 = {}; int sum6 = length_of(few6);
        (void)(sum6 + (int)few6.len());
    }
    {
        Cells own = {}; int sum7 = first_of(own[1:]);
        (void)(sum7 + own.cells[0]);
    }
    {
        Deque<int> line = {}; int lead3 = line[0];
        (void)(lead3 + (int)line.len());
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
# results.cove: its refusal, or the lines that name the new function, the call's and its first, and the message.
results() {
    local text from to
    text=$(<../results/results.cove)
    from=${text%%"$1"*}
    to=${text#"$from"}
    to=${to%%"$2"*}
    "$COVE" check --extract "function:${#from}:$((${#from} + ${#to})):../results/results.cove" \
        ../results/results.cove | python3 "$edited" ../results/results.cove |
        grep '^+.*helper(\|^refuse|\|^message|'
}

prints '+    const int h, const char *const s, const char *t, int const u, int (*const cmp)(int, int), const Count c, struct P p, float<4> f, List<int> xs, Map<int, int> m, Map<int, List<int>> deep, int a, const int b = helper(v, &outer);
+static (int, const char *, const char *, int, int (*)(int, int), Count, struct P, float<4>, List<int>, Map<int, int>, Map<int, List<int>>, int, int) helper(int v, Map<int, int> *outer) {' results 'const int h' 'int end = 0'

# A receiver, `&` in an argument, an operand and an array argument give a call an address; `assert`, whose expansion
# only reads its argument, `sizeof` and a subscript do not.
passed() {
    results "$1" "$2" | grep '^message|' || true
}
prints "message|The new function returns copies. If a call in it keeps the address of 'xs', 'n', 's', 'p', that address is invalid once the function returns." passed 'List<int> xs = {};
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
prints '+    int inlined = helper();
+static int helper() {' results '[[inline]] int inlined' $'\n'

# keeps TEXT ANSWER: extracting the line of TEXT, which keeps the address of an object its first declarations declare,
# leaves those before the call, and gives ANSWER for the rest.
keeps() {
    prints "$2" results "$1" $'\n'
}
keeps 'int x = 1; int *p' '+        int x = 1; int *p = helper(&x);
+static int *helper(int *x) {'
keeps 'int x2 = 1;' '+        int x2 = 1; int *q = helper(&x2);
+static int *helper(int *x2) {'
keeps 'int a[3]' '+        int a[3] = {}; Slice<int> all = helper(&a);
+static Slice<int> helper(int (*a)[3]) {'
keeps 'int a2[3]' '+        int a2[3] = {}; Slice<int> some = helper(to, &a2);
+static Slice<int> helper(size_t to, int (*a2)[3]) {'
# An element of a `SmallList`, and a part, may be in the list itself.
keeps 'SmallList<int, Cap4> few3' '+        SmallList<int, Cap4> few3 = {}; int *lead4 = helper(&few3);
+static int *helper(SmallList<int, Cap4> *few3) {'
keeps 'SmallList<int, Cap4> few4' '+        SmallList<int, Cap4> few4 = {}; Slice<int> tail4 = helper(&few4);
+static Slice<int> helper(SmallList<int, Cap4> *few4) {'
keeps 'struct P o = {' '+        struct P o = { "a", 1 }; const char *part = helper(&o);
+static const char *helper(struct P *o) {'
keeps 'struct P many[2]' '+        struct P many[2] = {}; int *arrow = helper(&many);
+static int *helper(struct P (*many)[2]) {'
keeps 'int a4[2]' '+        int a4[2] = {}; int *star = helper(&a4);
+static int *helper(int (*a4)[2]) {'
keeps 'struct P many2[2]' '+        struct P many2[2] = {}; const char *name = helper(&many2);
+static const char *helper(struct P (*many2)[2]) {'
keeps 'int e, int g' '+    int e, int g = pair(1); int *h = helper(&e);
+static int *helper(int *e) {'
keeps 'const struct P *held' '+    const struct P *held = &(struct P){ "a", 1 }; int x = helper(held);
+static int helper(const struct P *held) {'
# Every declaration up to the last one that cannot move stays, whatever its reason; a parameter has no storage class,
# `alignas` or `[[inline]]`.
keeps 'int low;' '+    int low; static int hits = 0; alignas(16) int wide[2] = { 1, 2 }; [[inline]] int got = add(1, 2); auto guess = 1; int sum = helper(&low, &hits, &wide, got);
+static int helper(int *low, int *hits, int (*wide)[2], int got) {'

# The address of a `constexpr` object is one of a `const` object.
keeps 'constexpr int table[2]' '+    constexpr int table[2] = { 1, 2 }; int entry = helper(&table);
+static int helper(const int (*table)[2]) {'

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

# No result can hold the address; a call gets it; a slice's, a `Str`'s, a `List`'s or a `Deque`'s subscript, and a
# part, are no calls of the user's.
prints '+        int w = helper();
+static int helper() {' results 'int x3 = 1;' $'\n'
prints "+        const char *found = helper();
+static const char *helper() {
message|The new function returns copies. If a call in it keeps the address of 'b', that address is invalid once the function returns." results 'char b[4]' $'\n'
prints '+        Slice<int> view, int one, Slice<int> rest = helper(&a3);
+static (Slice<int>, int, Slice<int>) helper(int (*a3)[3]) {' results 'Slice<int> view' $'\n'
prints '+        Str word, char letter, Str end = helper(skip);
+static (Str, char, Str) helper(size_t skip) {' results 'Str word' $'\n'
prints '+        List<int> held, int lead, Slice<int> tail = helper();
+static (List<int>, int, Slice<int>) helper() {' results 'List<int> held' $'\n'
prints '+        Deque<int> line, int lead3 = helper();
+static (Deque<int>, int) helper() {' results 'Deque<int> line' $'\n'
prints '+        SmallList<int, Cap4> few, int lead2 = helper();
+static (SmallList<int, Cap4>, int) helper() {' results 'SmallList<int, Cap4> few =' $'\n'
# A `SmallList` may hold its elements itself, so a part of one that a call gets may point into it, as its
# `as_slice_mut()` may.
prints "+        SmallList<int, Cap4> few5, int sum5 = helper();
+static (SmallList<int, Cap4>, int) helper() {
message|The new function returns copies. If a call in it keeps the address of 'few5', that address is invalid once the function returns." results 'SmallList<int, Cap4> few5' $'\n'
prints "+        SmallList<int, Cap4> few6, int sum6 = helper();
+static (SmallList<int, Cap4>, int) helper() {
message|The new function returns copies. If a call in it keeps the address of 'few6', that address is invalid once the function returns." results 'SmallList<int, Cap4> few6' $'\n'
prints "+        Cells own, int sum7 = helper();
+static (Cells, int) helper() {
message|The new function returns copies. If a call in it keeps the address of 'own', that address is invalid once the function returns." results 'Cells own' $'\n'
prints "+        SmallList<int, Cap4> few2, Slice<int> tail3 = helper();
+static (SmallList<int, Cap4>, Slice<int>) helper() {
message|The new function returns copies. If a call in it keeps the address of 'few2', that address is invalid once the function returns." results 'SmallList<int, Cap4> few2' $'\n'
# An object of a block inside the statements ends there before the extraction too.
prints '+        List<const int *> none = helper();
+static List<const int *> helper() {' results 'List<const int *> none' $'\n'

# A `List` declared before the selection comes in through a pointer, whose own subscript would be C's.
cat >../results/item.cove <<'COVE'
import std::list { List };

int main() {
    List<int> list = {};
    list[0] = 1; int first = list[0];
    return first + (int)list.len();
}
COVE
item() {
    local from
    from=$(grep -bo -F 'list[0] = 1;' ../results/item.cove | head -1 | cut -d: -f1)
    "$COVE" check --extract "function:$from:$((from + 33)):../results/item.cove" ../results/item.cove |
        python3 "$edited" ../results/item.cove
}
prints '-    list[0] = 1; int first = list[0];
+    int first = helper(&list);
+static int helper(List<int> *list) {
+    (*list)[0] = 1; int first = (*list)[0];
+    return first;
+}
+
rename|helper(&list);' item

# The whole answer when a declaration stays before the call.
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
        ../results/kept.cove | python3 "$edited" ../results/kept.cove
}
prints "+    List<int> xs = helper(&buf);
-    List<int> xs = {};
-    for (char *c = buf; *c != 0; c++) {
-        (void)xs.push(*c);
-    }
+static List<int> helper(char (*buf)[4]) {
+    List<int> xs = {};
+    for (char *c = (*buf); *c != 0; c++) {
+        (void)xs.push(*c);
+    }
+    return xs;
+}
+
rename|helper(&buf);
message|The new function returns copies. If a call in it keeps the address of 'xs', that address is invalid once the function returns." whole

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

# own TEXT ANSWER: extracting the line that starts with TEXT gives ANSWER, a refusal or the new function's first line.
own() {
    local text from line
    text=$(<../own/own.cove)
    from=${text%%"    $1"*}
    line=${text#"$from"}
    line=${line%%$'\n'*}
    prints "$2" eval '"$COVE" check --extract "function:'"${#from}:$((${#from} + ${#line}))"':../own/own.cove" \
        ../own/own.cove | python3 "$edited" ../own/own.cove | grep "^+static\|^refuse"'
}

# names VARIABLE NAME: the refusal of the type of VARIABLE, which names NAME.
names() {
    echo "refuse|The type of '$1' names '$2', a name of this function that the new one's declaration cannot use."
}
own '(void)buf;' '+static void helper(char (*buf)[4]) {'
own '(void)expr;' '+static void helper(char (*expr)[9]) {'
own '(void)two;' '+static void helper(char (*two)[2][LIMIT][4]) {'
own '(void)same;' '+static void helper(char (*same)[LIMIT]) {'
own '(void)names;' '+static void helper(char *(*names)[4]) {'
own '(void)cbuf;' '+static void helper(const char (*cbuf)[4]) {'
own '(void)ptr;' '+static void helper(int (*ptr)[2]) {'
own '(void)cb;' '+static void helper(int (*cb)(int (*)[4])) {'
own '(void)z;' '+static void helper(typeof(LIMIT) z) {'
own '(void)at;' '+static void helper(atomic(int (*)[2][4]) at) {'
# As a parameter `N` is no constant, so the length is its number also where `N` is passed.
own 'for (int i' '+static void helper(const int N, char (*buf)[4]) {'
own 'char (*res)' '+static char (*helper(const int N, char (*buf)[4]))[4] {'
own '(void)y;' "$(names y x)"
own '(void)(x + y);' '+static void helper(int x, typeof(x) y) {'
own 'x++; (void)y;' "$(names y x)"
own '(void)held;' '+static void helper(typeof(int[4]) *held) {'
own '(void)s;' "$(names s Shadow)"
own '(void)in;' "$(names in In)"
own '(void)box;' "$(names box Shadow)"
own '(void)picked;' "$(names picked Shadow)"
own '(void)call;' "$(names call In)"
own '(void)like;' "$(names like buf)"
own '(void)big;' "$(names big In)"
own 'typeof(x) w' "$(names w x)"
own '(void)flat[0];' "$(names flat n)"
own '(void)(n + flat[0]);' '+static void helper(int n, int flat[sizeof n]) {'
own '(void)m[0][0];' '+static void helper(int m[2][LIMIT]) {'

# Inline variable. apply FILE TEXT: makes the edits that inline the variable whose name is at the first TEXT of FILE;
# prints the refusal instead, if there is one.
apply() {
    local at
    at=$(grep -bo -F -- "$2" "$1" | head -1 | cut -d: -f1)
    "$COVE" check --extract "inline:$at:$at:$1" "$1" 2>"$1.err" >"$1.answer" || { cat "$1.err"; return 1; }
    python3 "$edited" "$1" write <"$1.answer"
}

# inlined FILE NAME: the refusal of the variable NAME of FILE, or else the lines that inlining it changes, joined by
# ` / `.
inlined() {
    cp "$1" "$2.cove"
    apply "$2.cove" "$2 = " >"$2.refusal"
    [ -s "$2.refusal" ] && cat "$2.refusal" ||
        diff "$1" "$2.cove" | sed -n 's/^> *//p' | sed '/^$/d' | paste -sd'|' | sed 's/|/ \/ /g'
}

# outcomes FILE TABLE: each line of TABLE, `NAME: OUTCOME`, holds for FILE (inlined); eight at once.
outcomes() {
    export -f apply inlined
    export edited
    diff <(cat "$2") <(cut -d: -f1 "$2" | xargs -P 8 -I{} bash -c "echo \"{}: \$(inlined '$1' '{}')\" >{}.outcome" &&
        cut -d: -f1 "$2" | xargs -I{} cat {}.outcome)
}

mkdir ../inline
cd ../inline
cat >bits.h <<'C'
struct Bits { unsigned low : 3; };
#define LINE __LINE__
#define SCALE scale
#define RATIO ratio
static int ratio = 2;
#define PEEK (*peeked)
typedef _Float16 Half;
C
cat >more.cove <<'COVE'
import std::libc::assert;
import std::libc::io;
import std::slice { Slice };
import std::string { Str };
import c "bits.h";
import c "stdarg.h";

struct P {
    int x;
    int y;
    unsigned f : 3;
    int a[3];
    volatile int port;
    float w;
}

int g = 1;


int next() {
    g += 1;
    return g;
}

int twice(int v) {
    return v * 2;
}

int use(int a, int b) {
    return a * 10 + b;
}

(int, int) pair(int v) {
    return v, v + 1;
}

impl P {
    int area() const {
        int width = self.x;
        return width * self.y;
    }
}

T same<T>(T v) {
    T copied = v;
    return copied;
}

int rule(P *p, int n, int *q) {
    int r = 0;
    int doubled = p.x;
    r += doubled * 2;
    int never_changed = n * 2;
    p.x = 9;
    r += use(never_changed, never_changed);
    int stored = next();
    q[n] = stored;
    int swapped = q[0];
    q[0] = q[1];
    q[1] = swapped;
    int beside_call = p.x;
    r += use(beside_call, next());
    bool left_of_and = p.x > 3;
    r += left_of_and && next() > 1;
    int beside_read = next();
    r = g + beside_read;
    int perhaps = next();
    if (n) { r += perhaps; }
    int looped = p.x;
    while (p.x < 12) { r += looped; p.x++; }
    int own_counter = p.x;
    for (int i = 0; i < 3; i++) { r += own_counter; }
    int past_local = next(); r += 1; g = past_local;
    static int kept = 0;
    int past_static = next(); kept += 1; g = past_static;
    int held = 1; int *hold = &held;
    int past_held = next(); held += 1; g = past_held;
    int before_only = held;
    int settled = n; settled += 1;
    int of_settled = settled * 2; (void)next(); r += of_settled;
    int resettled = n; int of_resettled = resettled * 2; resettled = 7; r += of_resettled;
    int counted = n; int moved_on = counted++; r += moved_on; r += moved_on;
    P v = *p;
    int element = v.a[1]; v.a[1] = 5; r += element;
    int element2 = v.a[2]; r += element2;
    int first = p.x; for (int i = first; i < 3; i++) { p.x += 1; }
    int limit = p.x; for (int i = 0; i < limit; i++) { p.x -= 1; }
    int deferred = p.x; defer p.x = 0; r += deferred;
    int port = p.port; r += port;
    int ports = p.port; r += ports + ports;
    int own_store = p.x; p.x = own_store + 1;
    int crossed = p.x; int block = 1; { int n = crossed; r += n + block; }
    int gone = next(); if (r < 0) { return r; } r += gone;
    extern int optind;
    int shared = optind; (void)next(); r += shared;
    [[inline]] r += twice(element2 + *hold + before_only);
    int in_marked = p.x; [[inline]] r += twice(in_marked);
    int acts_marked = next(); [[inline]] r += twice(acts_marked);
    return r + kept;
}

int types(P *p, int n, float fa, float fb) {
    int r = 0;
    long as_long = n; r += (int)sizeof as_long;
    double halved = 1 / 2; r += halved + 1 > 1;
    const char *text = "abc"; r += (int)sizeof text;
    bool big = n > 4; if (big) { r += 1; }
    bool added = n > 1; r += added + 1; r += !added;
    unsigned low = p.f; r += low - 5 > 0;
    struct Bits b = { 2 };
    unsigned low_c = b.low; r += low_c - 5 > 0;
    int negative = -n; r = r - 3 -negative;
    unsigned char narrow = n + 300; r += narrow;
    int summed = n + 1; r += summed * 2; r += use(summed, 1);
    int row[3] = { 1, 2, 3 };
    int *start = row; r += start[1];
    P whole = *p; r += whole.y;
    Str view = "ab"; r += (int)view.len;
    Slice<int> slice = row; r += slice[0];
    float product = fa * fb; r += product + 1.0f > 2;
    float product2 = fa * fb; r += product2 > 2;
    int product3 = n * n; r += product3 + 1;
    int product4 = fa * fb; r += product4 + 1;
    float<2,2> m = { { fa, fb }, { fb, fa } };
    float<2,2> squared = m * m; r += squared[0][0] > 1;
    return r;
}

int refused(P *p, int n, int c, ...args) {
    int r = 0;
    int left, int right = pair(n); r += left + right;
    for (int head = 0; head < 2; head++) { r += head; }
    int unset; unset = n; r += unset;
    P braces = { 1 }; r += braces.x;
    static int lasting = 3; r += lasting;
    [[maybe_unused]] int attributed = n; r += attributed;
    alignas(16) int aligned = n; r += aligned;
    enum { OFF, ON } made = ON; r += made;
    volatile int vol = n; r += vol;
    int again = n; again += 1; r += again;
    int addressed = n; int *to = &addressed; r += *to;
    P object = *p; r += object.area();
    int unused = n;
    int typed = n; typeof(typed) other = 2; r += typed + other;
    int skipped = n;
#ifdef NEVER
    r += n;
#endif
    r += skipped;
    r += RATIO; int ratio = n; r += ratio;
    int scale = n; r += scale + SCALE;
    int peek = 3; int *peeked = &peek; int through = PEEK; peek = 4; r += through;
    int line = LINE; r += line > 0;
    int hidden = n; { int n = 9; r += hidden + n; }
    int tagged = n; { enum { ONE = 1 }; r += tagged + ONE; }
    int asserted = n; assert(asserted > 0);
    const P *literal = &(P){ 1 }; r += literal.x;
    int labeled = n; int turns = 0;
again: r += labeled; if (turns++ < 2) { goto again; }
    int popped = c ? va_arg(args, int) : 0; r += use(va_arg(args, int), popped);
    return r;
}

int builds(P *p, int n) {
    int fixed = n;
    int loaded = p.x;
    int acted = next();
#ifndef NEVER
    (void)n;
#endif
    return acted + fixed + loaded;
}

float hints(P *p, float a) {
    int from = p.x; constexpr int factor = 2; int bound = 3;
#pragma clang loop unroll_count(factor)
    for (int i = from; i < bound; i++) { p.y += factor; }
    float dropped = ((void)p, a * a);
    return dropped + 1;
}

int kinds_of(P *p, int n) {
    int r = 0;
    volatile int *polled = &g; r += *polled;
    const int *shown = &p.x; auto same_kind = shown; r += *same_kind;
    const int fixed_n = n; r += fixed_n;
    typedef char Eight[8]; Eight padded = "abc"; r += (int)sizeof padded;
    Half third = (Half)0.1f; Half sum = third + third; r += (int)(float)(sum + third);
    return r;
}

(int, int) listed() {
    int second = next();
    return 1, second;
}

int main() {
    P p = { 1, 2, 7, { 3, 4, 5 }, 6 };
    int q[4] = { 1, 2, 3, 4 };
    io::printf("%d %d %d\n", p.area(), same(4), rule(&p, 2, q));
    p = (P){ 1, 2, 7, { 3, 4, 5 }, 6 };
    io::printf("%d %d %d\n", types(&p, 5, 1.1f, 2.2f), refused(&p, 5, 1, 7, 8, 9), builds(&p, 5));
    int one, int two = listed();
    io::printf("%.1f %d %d\n", hints(&p, 2), kinds_of(&p, 3), one + two);
    io::printf("%d %d %d %d\n", g, p.x, q[0], q[1]);
    return 0;
}
COVE
cat >more.expected <<'END'
width: return self.x * self.y;
copied: return v;
doubled: r += p.x * 2;
never_changed: r += use(n * 2, n * 2);
stored: q[n] = next();
swapped: What the initializer reads may change before the use on line 60.
beside_call: What the initializer reads may change before the use on line 62.
left_of_and: r += (p.x > 3) && next() > 1;
beside_read: ACTING what is evaluated before the use on line 66 may depend on it.
perhaps: ACTING the use on line 68 may run more than once or not at all.
looped: What the initializer reads may change before the use on line 70.
own_counter: for (int i = 0; i < 3; i++) { r += p.x; }
past_local: r += 1; g = next();
past_static: ACTING what is evaluated before the use on line 75 may depend on it.
past_held: ACTING what is evaluated before the use on line 77 may depend on it.
before_only: What the initializer reads may change before the use on line 96.
of_settled: (void)next(); r += settled * 2;
of_resettled: What the initializer reads may change before the use on line 81.
moved_on: ACTING 'moved_on' is used 2 times.
element: What the initializer reads may change before the use on line 84.
element2: r += v.a[2]; / [[inline]] r += twice(v.a[2] + *hold + before_only);
first: for (int i = p.x; i < 3; i++) { p.x += 1; }
limit: What the initializer reads may change before the use on line 87.
deferred: defer p.x = 0; r += p.x;
port: r += p.port;
ports: ACTING 'ports' is used 2 times.
own_store: p.x = p.x + 1;
crossed: int block = 1; { int n = p.x; r += n + block; }
gone: ACTING what is evaluated before the use on line 93 may depend on it.
shared: What the initializer reads may change before the use on line 95.
in_marked: [[inline]] r += twice(p.x);
acts_marked: The use on line 98 is in a statement marked '[[inline]]'.
as_long: r += (int)sizeof ((long)n);
halved: r += (double)(1 / 2) + 1 > 1;
text: r += (int)sizeof ((const char *)"abc");
big: if (n > 4) { r += 1; }
added: r += (bool)(n > 1) + 1; r += !(n > 1);
low: r += (unsigned)p.f - 5 > 0;
low_c: r += (unsigned)b.low - 5 > 0;
negative: r = r - 3 -(-n);
narrow: r += (unsigned char)(n + 300);
summed: r += (n + 1) * 2; r += use(n + 1, 1);
start: r += ((int *)row)[1];
whole: r += (*p).y;
view: The initializer becomes a Str or a slice only where it is written.
slice: The initializer becomes a Str or a slice only where it is written.
product: The C compiler may round the product otherwise where it is used on line 120.
product2: r += (fa * fb) > 2;
product3: r += (n * n) + 1;
product4: r += (int)(fa * fb) + 1;
squared: The C compiler may round the product otherwise where it is used on line 125.
right: 'right' is declared by a call that returns several values.
head: 'head' is declared in the head of a statement or after a label.
unset: 'unset' has no initializer.
braces: 'braces' is initialized with a brace list.
lasting: 'lasting' is static, extern or thread_local.
attributed: 'attributed' has an attribute or alignment.
aligned: 'aligned' has an attribute or alignment.
made: The declaration of 'made' defines its type.
vol: 'vol' is volatile or atomic.
again: 'again' is assigned again on line 140.
addressed: 'addressed' has its address taken, as by a method call, on line 141.
object: 'object' has its address taken, as by a method call, on line 142.
unused: Nothing uses 'unused'.
typed: 'typed' is used in a type, a static_assert or its own initializer.
skipped: Line 147, which this build skips, names 'n'.
ratio: The macro 'RATIO' names 'ratio'.
scale: 'scale' is named by a macro on line 151.
through: What the initializer reads may change before the use on line 152.
line: The initializer names '__LINE__' or '__COUNTER__', which differ by place.
hidden: 'n' is declared again between the declaration and a use.
tagged: A type is defined between the declaration and a use.
asserted: The use on line 156 is in an argument of a C macro, which may use its text or evaluate it any number of times.
literal: The initializer creates an object, whose lifetime would change.
labeled: A goto to the label before the use on line 159 may skip the declaration.
popped: ACTING what is evaluated before the use on line 160 may depend on it.
fixed: return acted + n + loaded;
loaded: Cove does not read the preprocessor line on line 168, which may name 'loaded' or change what runs, here or in another build.
acted: Cove does not read the preprocessor line on line 168, which may name 'acted' or change what runs, here or in another build.
from: Cove does not read the preprocessor line on line 176, which may name 'from' or change what runs, here or in another build.
factor: Cove does not read the preprocessor line on line 176, which may name 'factor' or change what runs, here or in another build.
bound: int from = p.x; constexpr int factor = 2; / for (int i = from; i < 3; i++) { p.y += factor; }
polled: r += *((volatile int *)(&g));
shown: auto same_kind = (const int *)(&p.x); r += *same_kind;
fixed_n: r += n;
padded: Cove cannot tell that the initializer has the type of 'padded', and only a number or a pointer can be cast.
sum: Cove cannot tell that the initializer has the type of 'sum', and only a number or a pointer can be cast.
second: return 1, next();
dropped: The C compiler may round the product otherwise where it is used on line 179.
END
sed -i 's/ACTING/The initializer calls a function or has another effect, and/' more.expected
outcomes "$PWD/more.cove" "$PWD/more.expected"

# An element of a `SmallList` is a part of the list: reading one changes nothing, storing one changes the list.
cat >small.cove <<'COVE'
import std::list { Cap4, SmallList };

int reads(SmallList<int, Cap4> few) {
    SmallList<int, Cap4> read = few;
    int a = few[0];
    return read[0] + a;
}

int stores(SmallList<int, Cap4> few) {
    SmallList<int, Cap4> stored = few;
    few[0] = 9;
    return stored[0];
}

int main() {
    return 0;
}
COVE
cat >small.expected <<'END'
read: return few[0] + a;
stored: What the initializer reads may change before the use on line 12.
END
outcomes "$PWD/small.cove" "$PWD/small.expected"

# A literal that takes a generic float's type keeps it, and what a macro reaches through others counts as its own.
cat >far.h <<'C'
#include <stdatomic.h>
static _Atomic int tickets;
#define HERE __LINE__
#define WHERE HERE
#define TICKET atomic_fetch_add(&tickets, 1)
#define DRAWN TICKET
#define OUTER INNER
#define INNER bonus
static int bonus = 5;
C
cat >far.cove <<'COVE'
import std::libc::io;
import std::ops;
import c "far.h";

int third<T: ops::Float>(T a, bool other) {
    T one = 1;
    T tenth = 0.1;
    T minus = -1;
    T chosen = other ? 1 : 2;
    T own = (T)1;
    T sum = a + a;

    return (int)(one / 3 * 100) + ((double)tenth == 0.1) + (int)(minus / 2 * 100) + (int)(chosen / 3 * 100) +
           (int)(own / 3 * 100) + (int)(sum / 3 * 100);
}

int main() {
    int where = WHERE;
    int first = DRAWN;
    int second = DRAWN;
    int twice = DRAWN;
    int known = 3;
    int outer = OUTER;
    { int bonus = 1; outer += 0; (void)bonus; }
    int reach = OUTER;
    { int bonus = reach; (void)bonus; }
    io::printf("%d %d\n", third<float>(1, true), third<double>(1, false));
    io::printf("%d %d %d %d\n", second * 10 + first, twice + twice, where > 0, outer);
    return __builtin_constant_p(known) != 0 && g_never();
}

bool g_never() {
    return false;
}
COVE
cat >far.expected <<'END'
one: return (int)((T)1 / 3 * 100) + ((double)tenth == 0.1) + (int)(minus / 2 * 100) + (int)(chosen / 3 * 100) +
tenth: return (int)(one / 3 * 100) + ((double)((T)0.1) == 0.1) + (int)(minus / 2 * 100) + (int)(chosen / 3 * 100) +
minus: return (int)(one / 3 * 100) + ((double)tenth == 0.1) + (int)((T)(-1) / 2 * 100) + (int)(chosen / 3 * 100) +
chosen: return (int)(one / 3 * 100) + ((double)tenth == 0.1) + (int)(minus / 2 * 100) + (int)((T)(other ? 1 : 2) / 3 * 100) +
own: (int)(((T)1) / 3 * 100) + (int)(sum / 3 * 100);
sum: (int)(own / 3 * 100) + (int)((a + a) / 3 * 100);
where: The initializer names '__LINE__' or '__COUNTER__', which differ by place.
first: The initializer calls a function or has another effect, and what is evaluated before the use on line 28 may depend on it.
twice: The initializer calls a function or has another effect, and 'twice' is used 2 times.
known: '__builtin_constant_p' may answer otherwise for the initializer on line 29.
reach: 'bonus' is declared again between the declaration and a use.
END
outcomes "$PWD/far.cove" "$PWD/far.expected" &
far=$!

# Each way a variable is used, for each kind of initializer: one that is fixed, one that reads and one that acts.
declare -A kinds=([fixed]='n * 2' [reads]='p.x' [acts]='next()')
rows=0
{
    sed '/^int rule(/,$d' more.cove
    while IFS='|' read -r row fixed reads acts code; do
        rows=$((rows + 1))
        for kind in fixed reads acts; do
            x=${row}_$kind
            echo "int in_$x(P *p, int n) { int r = 0; int $x = ${kinds[$kind]}; ${code//@/$x} return r; }"
            [ "${!kind}" == ok ] && echo "$x" >>allowed || echo "$x" >>refused
            echo "    io::printf(\"%d %d %d\\n\", in_$x(&p, 3), p.x, g);" >>calls
        done
    done <<'END'
alone|ok|ok|ok|r += @;
twice|ok|ok|no|r += @; r += @;
stored|ok|no|no|p.x = 9; r += @;
argument|ok|no|no|r += use(@, next());
item|ok|no|no|int both[2] = { next(), @ }; r += both[0] * 10 + both[1];
nested|ok|no|no|P m = { .y = @, .a = { 0, next() } }; r += m.y * 10 + m.a[1];
beside|ok|ok|no|int both[2] = { p.y, @ }; r += both[0] * 10 + both[1];
right|ok|ok|no|r += n > 1 && @ > 1;
branch|ok|ok|no|if (n > 1) { r += @; }
storing|ok|no|no|for (int i = 0; i < 3; i++) { r += @; p.x += 1; }
reading|ok|ok|no|for (int i = 0; i < 3; i++) { r += @ + p.y; }
deferred|ok|no|no|{ defer g += @; p.x = 9; }
label|no|no|no|again: r += @; if (r < 50) { goto again; }
size|ok|ok|no|r += (int)sizeof @;
dropping|ok|ok|ok|r += ((void)0, @);
macro|no|no|no|assert(@ > 0);
END
    printf 'int main() {\n    P p = { 4, 1 };\n'
    cat calls
    printf '    return 0;\n}\n'
} >kinds.cove
[ "$rows" -eq 16 ]

# replace FILE NAME...: inlines each variable of FILE that may be, one after another, and counts them.
replace() {
    local file=$1 name count=0
    shift
    for name in "$@"; do
        [ -n "$(apply "$file" "$name = ")" ] || count=$((count + 1))
    done
    echo "$count"
}

# What may be inlined may all be inlined together, and the programs print what they printed before; what may not gives
# a reason, and stays.
same_output() {
    local file=$1 count=$2 before
    shift 2
    before=$("$COVE" run "$file")
    prints "$count" replace "$file" "$@"
    prints "$before" "$COVE" run "$file"
}
same_output more.cove 37 $(cut -d: -f1 more.expected) &
more=$!
wait "$far"
same_output far.cove 6 one tenth minus chosen own sum
same_output kinds.cove "$(wc -l <allowed)" $(<allowed)
prints 0 replace kinds.cove $(<refused)
wait "$more"

# Every offset in the name or just after it, at the declaration and at a use, gives the same answer.
printf 'int main() {\n    int value = 1;\n    return value - 1;\n}\n' >at.cove
answer='-    int value = 1;
-    return value - 1;
+    return 1 - 1;'
for at in 21 23 26 43 45 48; do
    prints "$answer" eval '"$COVE" check --extract "inline:$at:$at:at.cove" at.cove | python3 "$edited" at.cove'
done
for at in 20 27 36; do
    prints $'refuse\tPut the cursor on the name of a local variable.' "$COVE" check --extract "inline:$at:$at:at.cove" \
        at.cove
done

# A loop macro with a body (spec 2.4): the body's expressions move within it, a name the macro declares cannot be passed
# to a function, and the call's arguments, which run again each round, stay in it.
printf '#define EACH(i, n) for (int i = 0; i < (n); i++)\n' >loops.h
cat >loops.cove <<'COVE'
import c "loops.h";

int count() {
    return 3;
}

int main() {
    int s = 0;
    int step = 2;
    int limit = count();
    EACH(i, count() + 1) {
        s += step * 4;
        s += i;
    }
    EACH(i, limit) {
        s++;
    }
    return s;
}
COVE
in_loops() {
    local kind=$1 before
    before=$(<loops.cove)
    before=${before%%"$2"*}
    "$COVE" check --extract "$kind:${#before}:$((${#before} + ${3:-${#2}})):loops.cove" loops.cove |
        python3 "$edited" loops.cove
}
prints '-        s += step * 4;
+        auto value = step * 4;
+        s += value;
rename|value;' in_loops variable 'step * 4'
prints 'refuse|The expression is an argument of a C macro, which may evaluate it once, several times or not at all.' \
    in_loops variable 'count() + 1'
prints "refuse|The selection names 'i', declared by a macro." in_loops function 's += i;'
in_loops function 's += step * 4;' | grep -Fqx '+static void helper(int *s, int step) {'
prints "refuse|'limit' is an argument of a C macro on line 15." in_loops inline 'limit = ' 0

# A bit-field, which `auto` does not take, becomes a variable of the type it promotes to; and a result
# declared `atomic(int)` is returned as `int`.
mkdir -p bits/source
cd bits
printf '[project]\nname = "bits"\n' >cove.project
cat >source/main.cove <<'COVE'
enum Color { RED, BLUE }

struct Flags {
    unsigned on : 3;
    Color color : 2;
}

int main() {
    const Flags f = { 5, RED };
    atomic(int) n = 0;
    n++;
    return (f.on) - 5 + (int)f.color + n - 1;
}
COVE
prints '+    auto value = +(f.on);
-    return (f.on) - 5 + (int)f.color + n - 1;
+    return value - 5 + (int)f.color + n - 1;
rename|value - 5 + (int)f.color + n - 1;' extract '(f.on)'
sed -i 's/unsigned on : 3/bool on : 1/' source/main.cove
extract '(f.on)' | grep -qxF '+    bool value = (f.on);'
lift 'atomic(int) n = 0;' | grep -qxF '+static int helper() {'
lift 'atomic(int) n = 0;' | grep -qxF '+    atomic(int) n = helper();'
