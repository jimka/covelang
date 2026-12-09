# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The run test's modules (spec 3.1): a const method's `self` is a pointer to const in its prototype, its header's
# inline copy and its impls on built-in and pointer types; const receivers pass their address, a receiver that is not
# an lvalue its copy, and operators pass a const left operand by address, in ordinary code and in a copy, and copy a
# volatile one (spec 8.8).
run=$(dirname "$0")/../run/const_methods
cp "$run/main.cove" "$run/geo.cove" source/
rm -rf source/net
prints "$(cat "$run/expected.txt")" "$COVE" run
main=build/debug/c/main.c
grep -q 'int main__Vec__len(\[\[maybe_unused\]\] const struct main__Vec \*self)' $main
grep -q 'int main__int__doubled(\[\[maybe_unused\]\] const int \*self)' $main
grep -q 'int main__char_ptr__first(\[\[maybe_unused\]\] const typeof(char \*) \*self)' $main
grep -q 'int main__Box__get__int(\[\[maybe_unused\]\] const struct main__Box__int \*self)' $main
grep -q 'main__Vec__len(&c), main__Vec__len(p), main__Vec__len(\*pp), main__Vec__len(&h.v), main__Vec__len(&s.base)' $main
grep -q 'main__Vec__grow((struct main__Vec\[1\]){ main__make(4) })' $main
grep -q 'geo__Point__std__ops__Ord__compare(&a, &z) < 0' $main
grep -q 'geo__Point__std__ops__Ord__compare(&a, &b) < 0' $main
grep -q 'geo__Point__std__ops__Ord__compare((struct geo__Point\[1\]){ w }, &z) < 0' $main
grep -q 'int geo__Point__sum__inline__(\[\[maybe_unused\]\] const struct geo__Point \*self) {' build/debug/c/geo.cove.h

# A project's impl of a library trait: the trait decides the method's constness (spec 3.3), so the hint names the
# trait's const twin, and a method without one gets no hint, as the user cannot change the trait.
cat >path/grow.cove <<'END'
trait Grow {
    int size() const;
    void grow();
    int *size_mut();
}
END
mkdir hint
cat >hint/main.cove <<'END'
import grow { Grow };

struct Counter { int n; }

impl Grow for Counter {
    int size() const { return self.n; }
    void grow() { self.n++; }
    int *size_mut() { return &self.n; }
}

void f(const Counter *c) {
    c.grow();
    Grow::grow(c);
    (void)c.size_mut();
}

int main(void) { return 0; }
END
receiver="is not const, so it cannot be called on a const receiver"
twin="for read-only access, call 'size', a const method of trait 'Grow'"
export COVE_PATH=path
fails "hint/main.cove:12:7: error: method 'grow' $receiver (spec 3.1)" "$COVE" emit hint/main.cove
fails "hint/main.cove:13:16: error: method 'grow' $receiver (spec 3.1)" "$COVE" emit hint/main.cove
fails "hint/main.cove:14:13: error: method 'size_mut' $receiver; $twin (spec 3.1)" "$COVE" emit hint/main.cove
