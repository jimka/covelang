# Encoding bytes as text

`std::encoding` (`lib/std/encoding.cove`): hexadecimal, URL (percent) encoding and base64, written and read back over the caller's buffer, and `Builder` methods that append each. Pure Cove, no target files.

## Decisions

User decisions (2026-12-31):

- The module holds hex, URL encoding and base64 without simdutf, in pure Cove, as fast as the common implementations.
- Base64 uses portable vectors, with no target files and no check of the processor (plan `encoding-vector-base64`, replacing the scalar form). Heavy users are still pointed to simdutf.
- Two slowdowns of that change are accepted: short texts, and RISC-V without its vector extension (Known gaps).
- `from_base64` is as lenient as simdutf's: optional padding, whitespace skipped, unused bits ignored.

## Plan choices

From plans `std-encoding` and `encoding-vector-base64` (2026-12-31), not the user's and open to change:

- One module, not the submodules `hex`, `url` and `base64`: the base64 names, parameter order and results are those of `std::text::simdutf`, so a program switches by its import line. The two share the enum `Base64`, declared here; the binding passes it on and asserts that its values are simdutf's options.
- `out` is a `Slice<char>` whose length every build checks, before anything is written, through `slice::_short_failed`. simdutf's functions take a `char *` and check nothing. `alphabet` has no default, as theirs has none.
- No function writes past its least room, even in a longer `out`. Decoders work in place, from the text's first byte. Any other overlap aborts in every build, with the caller's line: `to_url` and `from_base64` measure the room from the text, so text they had overwritten took them past the end of `out`.
- `Builder` methods for the encoders alone: decoded bytes are never longer than the text, so the caller always knows a buffer that is large enough.
- `to_hex` writes lower case by default; `from_hex` takes both cases and skips nothing.
- `UrlPart` has `URL_COMPONENT`, `URL_PATH` and `URL_FORM`. Each keeps RFC 3986's unreserved characters, `~` in a form too, and `URL_PATH` also `/`. A set of characters chosen by the caller was rejected, since a wrong set is a security fault.
- `from_url` fails on a `%` without two digits, where browsers, Rust's `percent-encoding` and Zig pass it through.
- `INVALID_HEX` and `INVALID_ESCAPE` are new codes ([errors](errors.md)).
- Hex and URL text go 16 bytes a step in portable vectors. After a vector with an escape in it, `from_url` reads 16 characters one at a time, and 64 while such vectors follow each other: on a text dense with escapes, a try per 16 was slower than Rust's crate and Zig's.
- Base64 has one vector function each way, `to_digits` for 12 bytes and `from_digits` for 16 digits, and no tables. Short texts and the ends of long ones go through the same two functions, over a block filled up in advance. A form that kept the scalar code for them was slower for most short texts.
- `from_base64` skips whitespace where a vector starts with it. For any other vector that is not all digits, it collects the next 16 digits one character at a time into a block. It needs no back-off like `from_url`'s, because a block takes 16 digits after each failed try. Only random single spaces, one in eight characters, measured 4% slower than the scalar form, with default flags.
- The vector form's time as a share of the scalar form's, on a Ryzen 9 7900 for 4 KiB: 0.7 to write and to read and 0.9 to read lines of 76 with default flags; about 0.5, 0.4 and 0.6 with `x86-64-v3`. With default flags Abseil and Rust's `base64` take 1.4 to 1.6 times as long as it, and Zig's decoder is level.

## Left out

- Splitting or building a whole URL, and reading a query string into pairs.
- Strict base64, base64 with line breaks, base32, and encoding or decoding in pieces.
- The position of a fault, which the simdutf binding leaves out too.
- The escapes of HTML, JSON and C strings, which belong to the modules of those formats.

## Known gaps

- `Builder::append_url` measures the text twice when the builder's room is under `3 * text.len`: once for the room to ask for, and once more in `to_url`, which checks the length of `out`. The output is right; a helper that writes without measuring would save one pass.
- Base64 of short texts takes a few nanoseconds longer than the scalar form with tables did. Writing 3 or 8 bytes takes 12 to 13 ns against 8 to 10, and reading them 14 to 15 against 8 to 11. From about 12 bytes writing is level or faster, but for 20 bytes, at 14 ns against 12; reading is level from about 32. Keeping the scalar code beside the vectors is no remedy: that form was slower still for most short texts, and it kept the tables.
- On RISC-V without its vector extension, clang takes the vectors apart into single bytes. Under QEMU, base64 took 2.8 times as long to write and 5.9 times as long to read as the scalar form, which is only a hint, since QEMU does not time a processor. The module's hexadecimal and URL code has the same property.
- Base64's speed on AArch64 is not measured: QEMU shows only that the results are right.
