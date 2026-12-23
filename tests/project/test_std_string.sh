# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# make test cannot see these in the tests' results. std::string's thin methods are written inline, so their copies
# in its header are static inline, while reserve and _append_growing, the growth path, are ordinary functions; the heap
# test of the six methods on the fast path carries __builtin_expect, append tests its local four times and append_byte
# once, and append stores the terminator before memcpy (docs/std/string.md).
cat >copies.cove <<'COVE'
import std::string { String };

int main() {
    String s = {};
    bool failed = s.append("text").failed() || s.append_byte('!').failed();
    s.free();

    return failed;
}
COVE
"$COVE" emit copies.cove -d c

for method in make len capacity data data_mut set_len append append_byte clear free; do
    grep -q "^\[\[maybe_unused\]\] static inline .*[ *]std__string__String__${method}__inline__(" c/std__string.cove.h
done

# as_str is the function of String's impl of string::AsStr, named for the trait.
grep -q "^\[\[maybe_unused\]\] static inline .*[ *]std__string__String__std__string__AsStr__as_str__inline__(" c/std__string.cove.h

for function in reserve _append_growing; do
    grep -q "^struct std__error__Error std__string__String__${function}(" c/std__string.c
    test "$(grep -c "std__string__String__${function}__inline__" c/std__string.cove.h)" -eq 0
done

test "$(grep -c '__builtin_expect((self->_alloc & 1) != 0, 0)' c/std__string.cove.h)" -eq 6
test "$(grep -c '__builtin_expect(heap, 0)' c/std__string.cove.h)" -eq 4
test "$(grep -c '__builtin_expect((self->_alloc & 1) == 0, 1)' c/std__string.cove.h)" -eq 1
grep -A1 '^    p\[end\] = .\\0.;$' c/std__string.cove.h | grep -q '^    memcpy(p + len, text.data, text.len);$'

# Of std::error, only Error is passed on: int32_t, which std::error passes on itself, is not.
printf 'import std::string;\n\nstring::Error ok = {};\n' >passed_on.cove
"$COVE" emit passed_on.cove -d c
printf 'import std::string;\n\nstring::int32_t other = 0;\n' >passed_on.cove
fails "int32_t" "$COVE" emit passed_on.cove -d c
