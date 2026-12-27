# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# A --cflag reaches the link, so AddressSanitizer needs nothing in cove.project (docs/build/compiling.md, The compile
# commands).
cat >source/past.cove <<'END'
import std::libc::stdlib;

/** The int at index `n` of a block of four, so 4 reads past the block's end. */
int read_at(int n) {
    int *p = stdlib::malloc(4 * sizeof(int));
    p[0] = 1;
    int value = p[n];
    stdlib::free(p);

    return value;
}
END
cat >source/main.cove <<'END'
import past;

int main() {
    return past::read_at(4) == 0 ? 0 : 1;
}
END
cat >source/past_test.cove <<'END'
import std::test;
import past;

[[test]]
void reads_past() {
    test::check(past::read_at(4) == 0);
}
END

# reports CMD...: CMD must fail with AddressSanitizer's report of the read past the block.
reports() {
    if "$@" >report 2>&1; then
        echo "$* succeeded" >&2
        return 1
    fi

    grep -q 'AddressSanitizer: heap-buffer-overflow' report || { cat report >&2; return 1; }
}

asan=(--cflag -fsanitize=address)
reports "$COVE" run "${asan[@]}"
grep -q 'source/past\.cove:7' report
reports "$COVE" run --release "${asan[@]}"
reports "$COVE" test "${asan[@]}"
"$COVE" build "${asan[@]}"
reports build/debug/app

# Without the flag every object is compiled again, so no checked one is left in the program.
"$COVE" build
nm build/debug/app >symbols
lacks -q __asan symbols

# A single file, as before.
reports "$COVE" run "${asan[@]}" source/main.cove
