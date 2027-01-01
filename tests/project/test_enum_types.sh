# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The enum types (spec 7.4, docs/build/commands.md, Checking): libclang gives a header enum's underlying type while the
# headers are read, and a Cove enum's, from its values, when the checker first needs its type, so an enum whose value or
# fixed type reads another enum's type is decided after it, wherever it is declared. A constant has C23's type: its
# enum's when the enum has a fixed type or a value outside `int`, else `int`.

# enum c_mode has a value outside int, so every constant has its type, C_F24 too; enum c_fwd has no type; enum c_fixed
# has a fixed one.
{
    printf 'enum c_mode { C_ON = 1u << 31'
    for i in $(seq 0 24); do printf ', C_F%d = 1 << %d' "$i" "$i"; done
    printf ' };\nenum c_fwd;\nenum c_fixed : int { C_FIXED = 1 };\n'
} >source/modes.h
cat >source/main.cove <<'COVE'
import c "modes.h";

enum Color { RED, GREEN }
enum Big { SMALL = 1, HUGE = 3000000000 }
enum Next { NEXT = HUGE + 1 }

static void take_int([[exact]] int v) {
    (void)v;
}

int main() {
    enum Color k = RED;
    enum c_mode m = C_ON;
    take_int(k + 0);
    take_int(m + 0);
    enum Next x = NEXT;
    take_int(x + 0);
    auto f = C_F24;
    take_int(f);
    auto g = C_F9;
    take_int(g);
    auto h = C_FIXED;
    take_int(h);
    enum Nx nx = NX;
    (nx + 0).x;
    enum Fx fx = FX;
    take_int(fx + 0);
    enum Gx gx = GX;
    take_int(gx + 0);
    return 0;
}

constexpr long L = 1;
enum Big2 { S2 = 1, H2 = (typeof(L))3000000000 }
enum Nx { NX = (typeof(S2))-1 }
static int wide([[exact]] int v) { return v; }
enum Fx : typeof(wide(H2) + 0) { FX = 1 }
struct Box<T> { T v; }
enum Gx : typeof(((Box<Late> *)nullptr).v + 0) { GX = 1 }
enum Late { LATE = 3000000000 }
COVE
check() {
    "$COVE" check --no-warn-missing-docs "$@" 2>&1 | grep -E ': (error|warning):' || true
}
converts() {
    echo "source/main.cove:$1: error: argument 1 of 'take_int' has type '$2', and its [[exact]] parameter of type \
'int' takes no conversion (spec 7.13)"
}
operand() {
    echo "source/main.cove:25:14: error: '.x' needs a struct or union, but the operand has type '$1' (spec 4.1)"
}

# Color is an unsigned int, clang's choice; Next is decided through Big, Nx through Big2 and Gx through Late, which
# come later; the call in Fx's fixed type reads H2, a constant outside int, once, and Fx is an int.
expected="source/main.cove:37:23: error: argument 1 of 'wide' is the constant 3000000000, which its [[exact]] parameter \
of type 'int' does not hold exactly on every 64-bit target (spec 7.13)
$(converts 14:16 'unsigned int')
$(converts 15:16 'unsigned int')
$(converts 17:16 'unsigned int')
$(converts 19:14 'enum c_mode')
$(converts 21:14 'enum c_mode')
$(converts 23:14 'enum c_fixed')
$(operand 'unsigned int')
$(converts 29:17 'unsigned int')
source/main.cove:37:18: error: 'wide' is a function, which a type definition cannot name: the types header defines types \
before any function or variable is declared (spec 7.4)"
[ "$(check)" == "$expected" ]

# A second check reads the answers its first kept, and gives the same types.
[ "$(check)" == "$expected" ]

# -fshort-enums makes enum Color an unsigned char, which promotes to int; the others need an unsigned int still.
[ "$(check --cflag -fshort-enums)" == "$(grep -v ':14:16:' <<<"$expected")" ]

# clang gives an enum whose values no integer type holds a type that truncates them, so Cove cannot tell its type, nor
# whether an [[exact]] parameter holds a constant of it.
cat >source/main.cove <<'COVE'
enum Wide { W = (int128_t)1 << 70, W_ONE = 1 }

static void take_int([[exact]] int v) {
    (void)v;
}

int main() {
    enum Wide w = W;
    take_int(w + 0);
    take_int(W_ONE);
    return 0;
}
COVE
wide="cannot tell whether argument 1 of 'take_int' converts to its [[exact]] parameter, since Cove does not know the \
argument's type (clang has no integer type that holds every value of 'enum Wide'); cast the argument to the type it \
should have (spec 7.13)"
[ "$(check)" == "source/main.cove:9:16: error: $wide
source/main.cove:10:14: error: $wide" ]

# A header enum's too, and its constants' and those of a macro that names one or casts to the enum: libclang warns of
# it (-Wenum-too-large), also under -w or flags that make warnings errors, and a second check reads the cache. A
# constant still takes the enum's own parameter, and a pointer parameter still takes none.
{
    printf 'enum c_wide { C_LOW = -1, C_HIGH = (unsigned __int128)1 << 127 };\n'
    printf '#define HIGH C_HIGH\n#define HIGHER HIGH\n#define WIDE_FIVE ((enum c_wide)5)\n'
} >source/wide.h
cat >source/main.cove <<'COVE'
import c "wide.h";

static void take_int([[exact]] int v) {
    (void)v;
}

static void take_other([[exact]] void *p, [[exact]] enum c_wide v) {
    (void)p;
    (void)v;
}

int main() {
    enum c_wide w = C_LOW;
    take_int(w + 0);
    take_int(C_HIGH);
    take_int(HIGH);
    take_int(HIGHER);
    take_int(WIDE_FIVE);
    take_other(C_HIGH, C_HIGH);
    return 0;
}
COVE
cannot_tell="error: cannot tell whether argument 1 of 'take_int' converts to its [[exact]] parameter, since Cove does \
not know the argument's type (clang has no integer type that holds every value of 'enum c_wide'); cast the argument \
to the type it should have (spec 7.13)"
expected="source/main.cove:14:16: $cannot_tell
source/main.cove:15:14: $cannot_tell
source/main.cove:16:14: $cannot_tell
source/main.cove:17:14: $cannot_tell
source/main.cove:18:14: $cannot_tell
source/main.cove:19:16: error: argument 1 of 'take_other' has type 'enum c_wide', and its [[exact]] parameter of type \
'void *' takes no conversion (spec 7.13)"
[ "$(check)" == "$expected" ]
[ "$(check)" == "$expected" ]
[ "$(check --cflag -w)" == "$expected" ]
[ "$(check --cflag -Werror=enum-too-large --cflag -pedantic-errors)" == "$expected" ]

# Also in a system header, where clang hides the warning unless asked, and after a `#line` that renames the header.
mkdir system
printf '#line 40 "renamed.h"\n' | cat - source/wide.h >system/wide.h
rm source/wide.h
[ "$(check --cflag -isystem --cflag system)" == "$expected" ]

# The least `long`, which no literal spells, as `(-9223372036854775807 - 1)`: in the probe that asks the type of an enum
# with it as a value, which is `long`, and in a call that leaves out a default of it (spec 7.15).
cat >source/main.cove <<'COVE'
enum Low { LOW = -9223372036854775807 - 1, HIGH = 1 }

static long low(long v = -9223372036854775807 - 1) {
    return v;
}

static void take_int([[exact]] int v) {
    (void)v;
}

int main() {
    enum Low l = LOW;
    take_int(l + 0);
    return low() == LOW ? 0 : 1;
}
COVE
[ "$(check)" == "source/main.cove:13:16: error: argument 1 of 'take_int' has type 'long', and its [[exact]] parameter \
of type 'int' takes no conversion (spec 7.13)" ]
sed -i '/take_int(l + 0);/d' source/main.cove
"$COVE" run
grep -qF 'main__low((-9223372036854775807 - 1))' build/debug/c/main.c
