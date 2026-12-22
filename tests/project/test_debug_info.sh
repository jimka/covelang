# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

debug='-g -gdwarf-4 -gno-column-info'

# The header cache of this script's runs alone, as the checks of a run write the run's at once.
export XDG_CACHE_HOME=$PWD/xdg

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

# Both profiles include debug information by default: DWARF 4 without columns, in the compile command before the
# user's flags, as clang writes it when it compiles, with the sections compressed at link.
prints "hello from greet" "$COVE" run
grep -q -- " -I source $debug -O0\$" build/debug/obj/command
grep -q -- " -Wl,--compress-debug-sections=zlib -Wl,-z,now -lm\$" build/debug/obj/command
[ "$(g_lines debug)" -eq 1 ]
[ "$(compressed build/debug/app)" -gt 0 ]
[ "$(dwarf build/debug/app)" = 4 ]
[[ $(addr2line -e build/debug/app "$(nm build/debug/app | sed -n 's/ T main$//p')") == *source/main.cove:4 ]]

# Beside the executable, the Cove name and definition line of each C function it defines, for the debugger scripts and
# the profile converter (docs/editors.md, docs/profiling.md).
grep -qx $'function\tnet__greet__hello\tnet::greet::hello\t7' build/debug/app.cove-names
grep -qx $'function\tmain\tmain::main\t4' build/debug/app.cove-names
"$COVE" build --release
grep -q -- " -I source $debug -flto=auto -DNDEBUG -O2\$" build/release/obj/command
grep -q -- " -flto=auto -Wl,--compress-debug-sections=zlib -Wl,-z,now -lm\$" build/release/obj/command
[ "$(dwarf build/release/app)" = 4 ]

# --no-debug-info leaves the flags out of both commands, compiles each object again and keeps the header cache. The
# names file is written all the same: perf and gdb name functions from the symbol table, which every build has.
before=$(stamps "$(header_cache)")
rm build/debug/app.cove-names
test "$(rebuilt "$COVE" build --no-debug-info)" = "$(find build/debug/obj -name '*.o' -printf '%f\n' | sort)"
[ "$(g_lines debug)" -eq 0 ]
[ "$(sections build/debug/app)" -eq 0 ]
grep -qx $'function\tnet__greet__hello\tnet::greet::hello\t7' build/debug/app.cove-names
test "$(stamps "$(header_cache)")" = "$before"

# A flag of the user's comes after and wins, -g0 too, also under link-time optimization.
"$COVE" build --cflag -gdwarf-5
[ "$(dwarf build/debug/app)" = 5 ]
"$COVE" build --release --cflag -g0
[ "$(sections build/release/app)" -eq 0 ]

# debug_info = false does the same in a profile, also under link-time optimization.
printf '[profile.release]\ndebug_info = false\n' >>cove.project
rm build/release/app.cove-names
"$COVE" build --release
[ "$(g_lines release)" -eq 0 ]
[ "$(sections build/release/app)" -eq 0 ]
grep -qx $'function\tnet__greet__hello\tnet::greet::hello\t7' build/release/app.cove-names

# A single file has no profile: debug information unless --no-debug-info.
"$COVE" build source/main.cove -o one
[ "$(compressed one)" -gt 0 ]
grep -qx $'function\tnet__greet__hello\tnet::greet::hello\t7' one.cove-names
rm one.cove-names
"$COVE" build source/main.cove -o one --no-debug-info
[ "$(sections one)" -eq 0 ]
grep -qx $'function\tnet__greet__hello\tnet::greet::hello\t7' one.cove-names

# `cove run` of a single file writes the names beside the executable it runs.
XDG_CACHE_HOME=$PWD/cache prints "hello from greet" "$COVE" run source/main.cove
grep -qx $'function\tnet__greet__hello\tnet::greet::hello\t7' cache/cove/run/*/bin/main.cove-names

# The names file's spelling: a generic impl's copy with the impl's and its own type arguments, a trait impl's function,
# a generic function reached only by [[inline]] under its always-inline copy's name and no other, a va function under
# its wrapper's and its variant's, each copy with its function's definition line, and a type line per instance with
# its generic struct's, a method's results struct not among them.
cat >names.cove <<'END'
import std::ops;
import std::list { List, SmallList, Cap4 };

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
    List<int> v = {};
    SmallList<int, Cap4> s = {};
    (void)v.push(1);
    (void)s.push(2);
    int x, bool _ = s.pop();
    [[inline]] double m = biggest<double>(1.0, 2.0);

    return b.pick<long>(0) + q.area() + count(0, 1) + x + (int)m - 8;
}
END
"$COVE" build names.cove -o names
for line in $'function\tnames__Box__pick__int__long\tnames::Box<int>::pick<long>\t13' \
    $'function\tnames__Sq__names__Area__area\tnames::Sq::Area::area\t23' \
    $'function\tnames__biggest__double__always_inline__\tnames::biggest<double>\t28' \
    $'function\tnames__count\tnames::count\t32' $'function\tnames__count__va__\tnames::count\t32'; do
    grep -qxF "$line" names.cove-names
done
for line in $'function\tstd__list__List__push__int\tstd::list::List<int>::push\t[0-9]+' \
    $'type\tstd__list__List__int\tstd::list::List<int>\t[0-9]+' \
    $'type\tstd__list__SmallList__int__std__list__Cap4\tstd::list::SmallList<int, struct Cap4>\t[0-9]+'; do
    grep -qxE "$line" names.cove-names
done
! grep -q $'^function\tnames__biggest__double\t' names.cove-names
# Box<int>, List<int>, SmallList<int, Cap4>, and List<void *>, std::list's own for SegmentedList's shelf table; no
# __ret struct.
[ "$(grep -c '^type' names.cove-names)" -eq 4 ]

# A test build writes the file beside its executable too.
printf 'import std::test;\n\n[[test]]\nvoid passes() {\n    test::check(true);\n}\n' >source/names_test.cove
"$COVE" test >/dev/null
grep -qxE $'function\tnames_test__passes\tnames_test::passes\t[0-9]+' build/debug-test/app.cove-names
