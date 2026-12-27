# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The stable sorts take elements of size 0 without a division by it, a warning in the user's build or undefined
# behavior, at lengths past 2 * SMALL_SORT (64), so that quicksort runs, and past the 4,096 bytes of the stack buffer.
# std's tests and tests/run cannot tell: their -Wpedantic rejects every empty struct.
cat >nothing.cove <<'COVE'
import std::io;
import std::slice;
import std::sort;

struct Nothing {}

int by_nothing(const Nothing *a, const Nothing *b) {
    return 0;
}

int main() {
    Nothing nothing[5000];
    Nothing scratch[5000];
    size_t lengths[] = { 0, 1, 7, 8, 48, 80, 5000 };

    for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
        sort::Error e = sort::sort_stable_with<Nothing>(nothing[:lengths[i]], .compare = by_nothing);
        sort::sort_stable_scratch<Nothing>(nothing[:lengths[i]], scratch, by_nothing);
        io::printf("%zu: %s\n", lengths[i], e.failed() ? "failed" : "sorted");
    }

    return 0;
}
COVE
prints "$(printf '%s: sorted\n' 0 1 7 8 48 80 5000)" "$COVE" run --cflag -Werror --cflag -fsanitize=undefined \
    --cflag -fno-sanitize-recover=all nothing.cove
