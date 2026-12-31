# Encoding bytes as text

`std::encoding` (`lib/std/encoding.cove`): hexadecimal, URL (percent) encoding and base64, written and read back over the caller's buffer, and `Builder` methods that append each. Pure Cove, no target files.

## Decisions

User decisions (2026-12-31):

- The module holds hex, URL encoding and base64 without simdutf, in pure Cove, as fast as the common implementations.
- Base64 stays scalar for now, and heavy users are pointed to simdutf. SIMD may come later in a plan of its own, without a change to the API.
- `from_base64` is as lenient as simdutf's: optional padding, whitespace skipped, unused bits ignored.

## Plan choices

From plan `std-encoding` (2026-12-31), not the user's and open to change:

- One module, not the submodules `hex`, `url` and `base64`: the base64 names, parameter order and results are those of `std::text::simdutf`, so a program switches by its import line. The two share the enum `Base64`, declared here; the binding passes it on and asserts that its values are simdutf's options.
- `out` is a `Slice<char>` whose length every build checks, before anything is written, through `slice::_short_failed`. simdutf's functions take a `char *` and check nothing. `alphabet` has no default, as theirs has none.
- No function writes past its least room, even in a longer `out`. Decoders work in place, from the text's first byte. Any other overlap aborts in every build, with the caller's line: `to_url` and `from_base64` measure the room from the text, so text they had overwritten took them past the end of `out`.
- `Builder` methods for the encoders alone: decoded bytes are never longer than the text, so the caller always knows a buffer that is large enough.
- `to_hex` writes lower case by default; `from_hex` takes both cases and skips nothing.
- `UrlPart` has `URL_COMPONENT`, `URL_PATH` and `URL_FORM`. Each keeps RFC 3986's unreserved characters, `~` in a form too, and `URL_PATH` also `/`. A set of characters chosen by the caller was rejected, since a wrong set is a security fault.
- `from_url` fails on a `%` without two digits, where browsers, Rust's `percent-encoding` and Zig pass it through.
- `INVALID_HEX` and `INVALID_ESCAPE` are new codes ([errors](errors.md)).
- Hex and URL text go 16 bytes a step in portable vectors. After a vector with an escape in it, `from_url` reads 16 characters one at a time, and 64 while such vectors follow each other: on a text dense with escapes, a try per 16 was slower than Rust's crate and Zig's.
- Base64 goes six bytes or eight digits a step through a 64-bit word and a table of 256 bytes per alphabet. On 4 KiB it is level with Abseil and Rust's `base64`, within a tenth. Zig's decoder takes 0.7 of its time, with four tables of 1 KiB per alphabet.

## Left out

- Splitting or building a whole URL, and reading a query string into pairs.
- Strict base64, base64 with line breaks, base32, and encoding or decoding in pieces.
- The position of a fault, which the simdutf binding leaves out too.
- The escapes of HTML, JSON and C strings, which belong to the modules of those formats.

## Known gaps

- `Builder::append_url` measures the text twice when the builder's room is under `3 * text.len`: once for the room to ask for, and once more in `to_url`, which checks the length of `out`. The output is right; a helper that writes without measuring would save one pass.
