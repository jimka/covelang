# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# `s[i]` on a slice is a call of std::slice's `at` (spec 7.14), so std::slice's impls must be in scope (spec 3.5). A
# file that holds a slice from another module without importing std::slice gets an error naming `[]` and the import,
# at the `[`. A single file cannot hold a slice without std::slice in scope, so this runs in a project, as does the
# last check, which needs the C compiler. `x[a:b]` is a call of `slice` or a brace list of std::slice's type, so it
# needs the import too, on an array as on a slice.
cat >source/m.cove <<'COVE'
import std::slice { Slice };

static int items[] = { 4, 5 };

Slice<int> get(void) { return items; }
COVE
cat >source/main.cove <<'COVE'
import m;

int main(void) {
    int a[4] = {};
    int first = m::get()[0];
    int count = (int)a[1:2].len + (int)m::get()[0:1].len;

    return first + count;
}
COVE
fails "source/main.cove:5:25: error: '[]' on 'struct Slice<int>' needs 'import std::slice;' (spec 7.14)" "$COVE" build
fails "source/main.cove:6:23: error: '[a:b]' needs 'import std::slice;' (spec 7.14)" "$COVE" build
fails "source/main.cove:6:48: error: '[a:b]' needs 'import std::slice;' (spec 7.14)" "$COVE" build

# With the import, the same line builds.
sed -i '1a import std::slice;' source/main.cove
"$COVE" build

# `s[i]` and `s[a:b]` on a `Str` are calls of std::string's methods, so there the import to add is std::string.
cat >source/text.cove <<'COVE'
import std::string { Str };

Str get(void) { return "banana"; }
COVE
cat >source/main.cove <<'COVE'
import text;

int main(void) {
    char first = text::get()[0];

    return first + (int)text::get()[0:1].len;
}
COVE
fails "source/main.cove:4:29: error: '[]' on 'struct Str' needs 'import std::string;' (spec 7.14)" "$COVE" build
fails "source/main.cove:6:36: error: '[a:b]' needs 'import std::string;' (spec 7.14)" "$COVE" build
sed -i '1a import std::string;' source/main.cove
"$COVE" build

# Those on a `List` are calls of std::list's methods.
cat >source/numbers.cove <<'COVE'
import std::list { List };

List<int> get(void) { return (List<int>){}; }
COVE
cat >source/main.cove <<'COVE'
import numbers;

int main(void) {
    int first = numbers::get()[0];

    return first + (int)numbers::get()[0:1].len;
}
COVE
fails "source/main.cove:4:31: error: '[]' on 'struct List<int>' needs 'import std::list;' (spec 7.14)" "$COVE" build
fails "source/main.cove:6:39: error: '[a:b]' needs 'import std::list;' (spec 7.14)" "$COVE" build
sed -i '1a import std::list;' source/main.cove
"$COVE" build

# That on a `Deque` is a call of std::deque's `at` or `at_mut`.
cat >source/line.cove <<'COVE'
import std::deque { Deque };

Deque<int> get(void) { return (Deque<int>){}; }
COVE
cat >source/main.cove <<'COVE'
import line;

int main(void) {
    return line::get()[0];
}
COVE
fails "source/main.cove:4:23: error: '[]' on 'struct Deque<int>' needs 'import std::deque;' (spec 7.14)" "$COVE" build
sed -i '1a import std::deque;' source/main.cove
"$COVE" build

# A type of the user's own has `[a:b]` by its impl, whose module must be in scope before std::slice's (spec 3.5, 7.14).
# Both imports count as used by it alone.
cat >source/rows.cove <<'COVE'
import std::slice { AsSlice, Slice };

struct Row {
    int cells[2];
}

impl AsSlice<int> for Row {
    Slice<const int> as_slice() const {
        return self.cells;
    }
}
COVE
cat >source/passes.cove <<'COVE'
import rows;

rows::Row get(void) { return (rows::Row){ { 1, 2 } }; }
COVE
cat >source/holds.cove <<'COVE'
import std::slice { Slice };

struct Holder {
    Slice<const int> part;
}
COVE
cat >source/main.cove <<'COVE'
import passes;

int main(void) {
    return (int)passes::get()[0:1].len - 1;
}
COVE
fails "source/main.cove:4:30: error: '[a:b]' needs 'import rows;' (spec 7.14)" "$COVE" build
sed -i '1a import rows;' source/main.cove
fails "source/main.cove:5:30: error: '[a:b]' needs 'import std::slice;' (spec 7.14)" "$COVE" build
sed -i '2a import std::slice;' source/main.cove
warnings=$("$COVE" check --no-warn-missing-docs 2>&1)
[ -z "$warnings" ]
"$COVE" run

# The note that shows `x[:]` names each import that it needs and the file lacks, so that following it compiles.
cat >source/main.cove <<'COVE'
import holds;
import passes;

int main(void) {
    holds::Holder h = {};
    h.part = passes::get();

    return (int)h.part.len - 2;
}
COVE
fails "is 'passes::get()[:]' with 'import rows;' and 'import std::slice;'; a container becomes" "$COVE" build
sed -i '1i import rows;' source/main.cove
fails "is 'passes::get()[:]' with 'import std::slice;'; a container becomes" "$COVE" build
sed -i -e '1i import std::slice;' -e 's/passes::get();/passes::get()[:];/' source/main.cove
"$COVE" run

# It names none that another one passes on, as std::list does `Slice`.
cat >source/passes.cove <<'COVE'
import std::list { List };

List<int> get(void) { return (List<int>){}; }
COVE
cat >source/main.cove <<'COVE'
import holds;
import passes;

int main(void) {
    holds::Holder h = {};
    h.part = passes::get();

    return (int)h.part.len;
}
COVE
fails "is 'passes::get()[:]' with 'import std::list;'; a container becomes" "$COVE" build
sed -i -e '1i import std::list;' -e 's/passes::get();/passes::get()[:];/' source/main.cove
"$COVE" run

# A `void` function's `return` is no target for a `?:` with a slice branch, so the `?:` converts as it does with no
# target (spec 7.14) and the C compiler's error is the one for the value returned, not one about the branches.
cat >source/main.cove <<'COVE'
import std::slice { Slice };

void pick(bool c, Slice<int> s) {
    int a[4] = {};

    return c ? s : a;
}

int main(void) {
    return 0;
}
COVE
fails "should not return a value [-Wreturn-mismatch]" "$COVE" build

# A destructured value is read through a union only where it is a slice converted to a slice with qualifiers added
# (spec 7.14), not between any two tags: an enum destructured into a wider enum keeps its value. The C compiler warns
# about the enum conversion, which the strict flags of tests/run would make an error, so this runs here.
cat >source/main.cove <<'COVE'
import std::io;
import std::types { int8_t, int64_t };

enum Small : int8_t { SMALL_LOW = -1 }
enum Big : int64_t { BIG_ZERO = 0 }

(enum Small, int) small_pair(void) {
    return SMALL_LOW, 2;
}

int main(void) {
    enum Big big, int count = small_pair();
    enum Big other = BIG_ZERO;
    other, count = small_pair();
    io::printf("%ld %ld %d\n", (long)big, (long)other, count);

    return 0;
}
COVE
prints "-1 -1 2" "$COVE" run
