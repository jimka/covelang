source "$(dirname "$0")/lib.sh"

# std::mem::arena with NDEBUG (docs/std/mem.md), which removes its asserts and its _last field: make test's run test
# is built without NDEBUG, so a use of _last outside #ifndef NDEBUG, or a warning such as a local read only by an
# assert, would break only this build.
run_test="$(dirname "$0")/../run/std_mem"
prints "$(cat "$run_test/expected.txt")" "$COVE" run "$run_test/main.cove" --cflag -DNDEBUG --cflag -O2 \
    --cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra -Werror
