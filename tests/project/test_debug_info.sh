# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

debug='-g -gdwarf-4 -gno-column-info'
cache=build/debug/c/cove-c-headers.cache

# g_lines PROFILE: how many of the profile's two stored commands hold a -g flag.
g_lines() {
    grep -c -- ' -g' "build/$1/obj/command" || true
}

# sections FILE: how many debug sections the executable FILE has; compressed FILE: how many are compressed.
sections() {
    readelf -S -W "$1" | grep -c ' \.debug_' || true
}
compressed() {
    readelf -S -W "$1" | grep -cE ' \.debug_[a-z_]+ .* C ' || true
}

# dwarf FILE: the DWARF version of FILE's first compilation unit.
dwarf() {
    readelf --debug-dump=info "$1" | sed -n 's/^ *Version: *//p' | head -n 1
}

# Both profiles include debug information by default: DWARF 4 without columns, in both commands, before the user's
# flags, with the sections compressed at link.
prints "hello from greet" "$COVE" run
grep -q -- " -I source $debug -O0\$" build/debug/obj/command
grep -q -- " $debug -Wl,--compress-debug-sections=zlib -lm\$" build/debug/obj/command
[ "$(compressed build/debug/app)" -gt 0 ]
[ "$(dwarf build/debug/app)" = 4 ]
[[ $(addr2line -e build/debug/app "$(nm build/debug/app | sed -n 's/ T main$//p')") == *source/main.cove:4 ]]

# Beside the executable, the Cove name of each C function it defines, for the debugger scripts (docs/editors.md).
grep -qx $'function\tnet__greet__hello\tnet::greet::hello' build/debug/app.cove-names
grep -qx $'function\tmain\tmain::main' build/debug/app.cove-names
"$COVE" build --release
grep -q -- " -I source $debug -flto=auto -DNDEBUG -O2\$" build/release/obj/command
grep -q -- " -flto=auto $debug -Wl,--compress-debug-sections=zlib -lm\$" build/release/obj/command
[ "$(dwarf build/release/app)" = 4 ]

# --no-debug-info leaves the flags out of both commands, compiles each object again and keeps the header cache.
before=$(find "$cache" -printf '%T@\n')
test "$(rebuilt "$COVE" build --no-debug-info)" = "$(find build/debug/obj -name '*.o' -printf '%f\n' | sort)"
[ "$(g_lines debug)" -eq 0 ]
[ "$(sections build/debug/app)" -eq 0 ]
[ ! -e build/debug/app.cove-names ]
test "$(find "$cache" -printf '%T@\n')" = "$before"

# A flag of the user's comes after and wins.
"$COVE" build --cflag -gdwarf-5
[ "$(dwarf build/debug/app)" = 5 ]

# debug_info = false does the same in a profile, also under link-time optimization, whose link would otherwise write
# debug information for objects compiled without it.
printf '[profile.release]\ndebug_info = false\n' >>cove.project
"$COVE" build --release
[ "$(g_lines release)" -eq 0 ]
[ "$(sections build/release/app)" -eq 0 ]
[ ! -e build/release/app.cove-names ]

# A single file has no profile: debug information unless --no-debug-info.
"$COVE" build source/main.cove -o one
[ "$(compressed one)" -gt 0 ]
grep -qx $'function\tnet__greet__hello\tnet::greet::hello' one.cove-names
"$COVE" build source/main.cove -o one --no-debug-info
[ "$(sections one)" -eq 0 ]
[ ! -e one.cove-names ]

# `cove run` of a single file writes the names beside the executable it runs.
XDG_CACHE_HOME=$PWD/cache prints "hello from greet" "$COVE" run source/main.cove
grep -qx $'function\tnet__greet__hello\tnet::greet::hello' cache/cove/run/*/bin/main.cove-names

# The names file's spelling: a generic impl's copy with the impl's and its own type arguments, a trait impl's function,
# a generic function reached only by [[inline]] under its ordinary copy's name, a va function under its wrapper's, and
# a type line per instance, a method's results struct not among them.
cat >names.cove <<'END'
import std::ops;
import std::vec { Vec, SmallVec, Cap4 };

trait Area {
    int area() const;
}

struct Box<T> {
    T v;
}

impl<T> Box<T> {
    U pick<U>(U u) const {
        return u;
    }
}

struct Sq {
    int s;
}

impl Area for Sq {
    int area() const {
        return self.s * self.s;
    }
}

T biggest<T: ops::Ord>(T a, T b) {
    return a > b ? a : b;
}

int count(int n, ...args) {
    return n;
}

int main() {
    Box<int> b = { 1 };
    Sq q = { 2 };
    Vec<int> v = {};
    SmallVec<int, Cap4> s = {};
    (void)v.push(1);
    (void)s.push(2);
    int x, bool _ = s.pop();
    [[inline]] double m = biggest<double>(1.0, 2.0);

    return b.pick<long>(0) + q.area() + count(0, 1) + x + (int)m - 8;
}
END
"$COVE" build names.cove -o names
for line in $'function\tnames__Box__pick__int__long\tnames::Box<int>::pick<long>' \
    $'function\tnames__Sq__names__Area__area\tnames::Sq::Area::area' \
    $'function\tnames__biggest__double\tnames::biggest<double>' $'function\tnames__count\tnames::count' \
    $'function\tstd__vec__Vec__push__int\tstd::vec::Vec<int>::push' $'type\tstd__vec__Vec__int\tstd::vec::Vec<int>' \
    $'type\tstd__vec__SmallVec__int__std__vec__Cap4\tstd::vec::SmallVec<int, struct Cap4>'; do
    grep -qxF "$line" names.cove-names
done
[ "$(grep -c '^type' names.cove-names)" -eq 3 ]    # Box<int>, Vec<int>, SmallVec<int, Cap4>; no __ret struct

# A test build writes the file beside its executable too.
printf 'import std::test;\n\n[[test]]\nvoid passes() {\n    test::check(true);\n}\n' >source/names_test.cove
"$COVE" test >/dev/null
grep -qxF $'function\tnames_test__passes\tnames_test::passes' build/debug-test/app.cove-names
