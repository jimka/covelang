# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# std::text::utf8 passes on Str, with its methods, and size_t, and std::text::ascii passes on Str (docs/std/text.md).
# cove test cannot see it: std::test passes on Str too. Each program imports one text module and no other, so each
# Str method it calls is reachable through that module alone, and it exits 0 only when the methods answer right.
cat >utf8_only.cove <<'COVE'
import std::text::utf8;

int main() {
    utf8::Utf8 text, bool valid = utf8::validate("hello world");
    utf8::Str rest = text.slice(6, text.len);
    utf8::size_t n = utf8::count(text);
    size_t same = n;

    return valid && text.contains("w") && rest.equals("world") && same == 11 ? 0 : 1;
}
COVE
"$COVE" run utf8_only.cove

cat >ascii_only.cove <<'COVE'
import std::text::ascii;

int main() {
    ascii::Str first = ascii::trim("  xy  ").slice(0, 1);

    return first.equals("x") ? 0 : 1;
}
COVE
"$COVE" run ascii_only.cove
