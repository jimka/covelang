source "$(dirname "$0")/lib.sh"

# make test cannot see these in the run test's output. std::string's thin methods are written inline, so their copies
# in its header are static inline, while reserve, the growth path, is an ordinary function; the heap test of the five
# methods on the fast path carries __builtin_expect (docs/std/string.md).
"$COVE" emit "$(dirname "$0")/../run/std_string/main.cove" -d c

for method in make len capacity data as_str set_len append append_byte clear free; do
    grep -q "^\[\[maybe_unused\]\] static inline .*[ *]std__string__String__${method}__inline__(" c/std__string.cove.h
done

grep -q '^struct std__error__Error std__string__String__reserve(' c/std__string.c
test "$(grep -c 'std__string__String__reserve__inline__' c/std__string.cove.h)" -eq 0
test "$(grep -c '__builtin_expect((self->_alloc & 1) != 0, 0)' c/std__string.cove.h)" -eq 5

# Of std::error, only Error is passed on: int32_t, which std::error passes on itself, is not.
printf 'import std::string;\n\nstring::Error ok = {};\n' >passed_on.cove
"$COVE" emit passed_on.cove -d c
printf 'import std::string;\n\nstring::int32_t other = 0;\n' >passed_on.cove
fails "int32_t" "$COVE" emit passed_on.cove -d c
