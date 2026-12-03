# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The enum question (spec 7.4, docs/build.md, Checking): the C compiler the build uses decides the underlying type of
# each enum without a fixed one, a header's by its name and a Cove one's by its values, in one run per round whose
# answers are kept, every round's and those without a type too, so a second check runs no compiler; new flags ask
# again, and a compiler that cannot be started gives one warning and makes those types ones Cove cannot tell.

# A C compiler that records each run, so the test can count them; the target it gives is kept in a cache of this test's
# own.
export XDG_CACHE_HOME=$PWD/cache
cat >counting-cc <<'SH'
#!/bin/sh
echo run >>"$(dirname "$0")/cc-runs"
exec cc "$@"
SH
chmod +x counting-cc
runs() {
    wc -l <cc-runs 2>/dev/null || echo 0
}

# enum c_mode asks 25 constants, by name, which fill one probe file's slots, C_F24 among them, and go on in a second,
# from C_F3 to C_F9; enum c_fwd has no type.
{
    printf 'enum c_mode { C_ON = 1u << 31'
    for i in $(seq 0 24); do printf ', C_F%d = 1 << %d' "$i" "$i"; done
    printf ' };\nenum c_fwd;\n'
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
    return 0;
}
COVE
check() {
    "$COVE" check "$@" 2>&1 | grep -E ': (error|warning):' || true
}
converts() {
    echo "source/main.cove:$1: error: argument 1 of 'take_int' has type '$2', and its [[exact]] parameter of type \
'int' takes no conversion (spec 7.13)"
}
expected="$(converts 14:16 'unsigned int')
$(converts 15:16 'unsigned int')
$(converts 17:16 'unsigned int')
$(converts 19:14 'enum c_mode')
$(converts 21:14 'enum c_mode')"

# The first check names the target in one run and asks the enums in two rounds, enum Next once enum Big's type is known,
# keeps the answers, and leaves no probe file. gcc gives C_F24 and C_F9 their enum's type (C23 6.7.2.2).
[ "$(check --cc "$PWD/counting-cc")" == "$expected" ]
[ "$(runs)" -eq 3 ]
[ -f build/debug/c/cove-c-enums.cache ]
[ -z "$(find build -name 'cove-enum-*')" ]

# The second check reads the target and the answers of both rounds, with the header cache warm, and runs no compiler.
[ "$(check --cc "$PWD/counting-cc")" == "$expected" ]
[ "$(runs)" -eq 3 ]

# New flags name the target again and ask both rounds again. -fshort-enums makes enum Color an unsigned char, which
# promotes to int; 1u << 31 still needs an unsigned int.
[ "$(check --cc "$PWD/counting-cc" --cflag -fshort-enums)" == "$(converts 15:16 'unsigned int')
$(converts 17:16 'unsigned int')
$(converts 19:14 'enum c_mode')
$(converts 21:14 'enum c_mode')" ]
[ "$(runs)" -eq 6 ]

# A compiler that cannot be started: one warning, and the arithmetic on either enum has a type Cove cannot tell.
warning="cove: warning: Cove cannot tell the underlying types of enums or the types of their constants, since the C \
compiler cannot be asked: the C compiler '/nonexistent/cc' could not be started: No such file or directory (spec 7.4)"
cannot_tell="error: cannot tell whether argument 1 of 'take_int' converts to its [[exact]] parameter, since Cove does \
not know the argument's type (the C compiler cannot be asked: the C compiler '/nonexistent/cc' could not be started: \
No such file or directory); cast the argument to the type it should have (spec 7.13)"
sed -i '/take_int(x + 0);/d; /take_int(f);/d; /take_int(g);/d' source/main.cove
out=$("$COVE" check --cc /nonexistent/cc 2>&1 | grep -E 'error|warning' || true)
[ "$out" == "$warning
source/main.cove:14:16: $cannot_tell
source/main.cove:15:16: $cannot_tell" ]

# The warning alone does not fail the check, and an error that holds whatever the type still shows.
sed -i 's/take_int(k + 0);/take_int(k);/; /take_int(m + 0);/d' source/main.cove
fails "has type 'enum Color', and its [[exact]] parameter of type 'int'" "$COVE" check --cc /nonexistent/cc
[[ $stderr == "$warning"* ]]
sed -i '/take_int(k);/d' source/main.cove
out=$("$COVE" check --cc /nonexistent/cc 2>&1)
[ "$out" == "$warning" ]

# gcc gives an enum with a value beyond 64 bits an unsigned __int128, where clang 18 gives it an unsigned long long.
if command -v gcc >/dev/null; then
    printf 'enum Wide { W = (int128_t)1 << 70 }\n\nint main() {\n    enum Wide w = W;\n    (w + 0).x;\n}\n' \
        >source/main.cove
    [ "$(check --cc gcc)" == "source/main.cove:5:13: error: '.x' needs a struct or union, but the operand has type \
'uint128_t' (spec 4.1)" ]
fi

# clang 18 types a constant that fits int as int in an enum with a value outside int, where C23 and clang 20 give it
# the enum's type: Cove takes the answer of the compiler it is given, for a Cove enum and a header's alike, also for
# constants asked in a question's second probe file, and an enum whose value reads such a constant's type through
# `typeof`, while the enum is decided only once its own value's `typeof` is checked: clang 18 makes `NX` -1, an `int`.
if command -v clang >/dev/null; then
    printf 'enum c_big { C_LITTLE = 1, C_LARGE = 3000000000 };\n' >source/big.h
    cat >source/main.cove <<'COVE'
import c "big.h";
import c "modes.h";

enum Big { SMALL = 1, HUGE = 3000000000 }

static void take_int([[exact]] int v) {
    (void)v;
}

int main() {
    auto s = SMALL;
    take_int(s);
    auto t = C_LITTLE;
    take_int(t);
    auto g = C_F9;
    take_int(g);
    enum Nx nx = NX;
    (nx + 0).x;
    return 0;
}

constexpr long L = 1;
enum Big2 { S2 = 1, H2 = (typeof(L))3000000000 }
enum Nx { NX = (typeof(S2))-1 }
COVE
    nx_type() {
        echo "source/main.cove:18:14: error: '.x' needs a struct or union, but the operand has type '$1' (spec 4.1)"
    }
    printf '#include <stdio.h>\nenum Big { SMALL = 1, HUGE = 3000000000 };\nint main(void) {\n' >constant.c
    printf '    puts(_Generic(SMALL, int: "int", default: "enum"));\n}\n' >>constant.c
    clang -std=c2x -w -o constant constant.c
    if [ "$(./constant)" == int ]; then
        [ "$(check --cc clang)" == "$(nx_type int)" ]
    else
        [ "$(check --cc clang)" == "$(converts 12:14 'enum Big')
$(converts 14:14 'enum c_big')
$(converts 16:14 'enum c_mode')
$(nx_type 'unsigned int')" ]
    fi
fi
