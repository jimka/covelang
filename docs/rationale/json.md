# JSON

**Why.** JSON is read in two ways. A program that knows the shape of a document wants its values and no copy of it. A
program that asks one part how to read another wants the whole document at hand. So `std::json` has a `Reader`, which
steps through the text and allocates nothing, and `std::json::tree` has a `Document`. [The guide](../std/json.md) shows
both.

**A step gives a kind.** `r.next()` returns only what it read, a `Kind`. The reader's fields hold the rest. A number
comes as its text and is converted when the program asks. So a value that a program skips costs no conversion and no
decoding, and there is no token type to take apart.

**The error is kept.** Reading a document takes many small steps, and a test after each would hide what the program
reads. The reader keeps its first error, and every later step gives nothing. `finish()` returns the error, as
`Builder::finish()` does. A program can forget to call it, and then a broken document looks like a short one. That is
the price, and the guide says so.

**Skipping is the default.** A new version of a format adds keys. `key()` and `item()` skip a value that the program did
not read, so an old program reads a new document. If the program had to skip by hand, a forgotten call would read the
next key as a value.

**A loop names its level.** The reader holds a place in the text, and does not know which loop asks for the next key.
Without a level, a program that left an inner object's loop with a `break` went on inside that object. In
`{"a": {"x": 1, "port": 2}, "port": 80}`, leaving `a` after `x` gave port 2 and no error. With `key(level)` it gives 80,
since the reader first reads what is left of `a`. The price is one name per loop, also in a program with one flat
object. A default level would save the name and keep the wrong value, for every program whose author did not know of it.

**The tree is built directly.** The two parts share the code that reads strings, numbers, spaces and escapes. What may
follow what is written twice, once in each. A tree built over the reader's steps took 1.2 to 1.7 times as long. A test
compares the two on every truncation, and on every change of one byte, of its sample texts.

**Its nodes are one array.** Each key and each value is 16 bytes, in the order of the text. An object or array holds the
count of nodes to its end, so a walk steps over it in one add. The texts point into the document's own copy of the
input, where escapes are decoded in place. A document is therefore two blocks of memory, however many values it has.

**Repeated keys are an error of the tree.** RFC 8259 leaves their meaning open, and programs differ: some take the
first, some the last. When two programs read the same document differently, one may approve what the other does not see.
The tree has every key at hand and rejects the document. `.keep_duplicates = true` allows them. The reader would need
memory to find them, so it does not.

**Text is always UTF-8.** A `\ud83d` without its other half names no character, and no UTF-8 text can hold it. Both
parts reject it, and a text that is not UTF-8. So a program can pass every text on without a check of its own.

**Numbers keep what they are.** `as_int()` gives an integer only for a number written as one. A `double` would round an
integer beyond 2^53 without a word. The text of a number is in `r.raw`, for what neither type holds.

**The writer appends to a `Builder`.** It needs no sink of its own. The builder grows, or fills an array of the
caller's, and keeps the first failure. The writer remembers no place in it, so a program can write out and empty the
builder at any time.

**Cost.** These times are from `bench/compare` on 2026-12-31, on a Ryzen 9 7900, with clang 20 and no target flags. The
documents are three files that JSON benchmarks share, and `records`, 4 MB of random objects. yyjson 0.13.0 is a JSON
library in C, and the fastest that std was compared with.

| Work, in microseconds | twitter.json | citm_catalog.json | canada.json | records |
| --- | --- | --- | --- | --- |
| `Document::parse`, repeated keys kept | 145 | 350 | 1,408 | 4,079 |
| yyjson's parse | 147 | 393 | 1,252 | 3,456 |
| `Document::parse` | 176 | 380 | 1,438 | 4,437 |
| `Reader`, every step, numbers converted | 215 | 502 | 1,689 | 4,415 |
| `Writer`, from the tree | 160 | 321 | 2,290 | 4,120 |
| yyjson's writer | 97 | 161 | 1,845 | 3,057 |

With repeated keys kept, as yyjson does, the tree is level with yyjson on twitter.json and faster on citm_catalog.json.
It takes 13% longer on canada.json, which is numbers, and 18% longer on `records`. Rust's `serde_json` and Zig's
`std.json` took 4 to 11 times as long as the tree. The check for repeated keys added at most 21%. The writer runs at 0.5
to 0.8 of yyjson's speed.

The speed comes from how the code meets the processor, more than from SIMD:

- **The end of a string is a jump, not an addition.** One compare finds how many of 16 bytes are plain text. Adding that
  count to the pointer makes every later load wait for it. A `switch` with a case per count lets the processor guess the
  branch and go on. Together with the next two rules it made twitter.json 1.8 times as fast.
- **Spaces are skipped by a compare and a branch**, eight at a time, for the same reason.
- **Digits after the point are read by their number.** After whole groups of eight, a `switch` takes the rest in one
  step.

A document takes a copy of the text and 16 bytes for each key and value. The reader is 144 bytes, 64 of them a bit for
each level it may nest.

**Not chosen.**

- Binding yyjson, as `std::text::simdutf` binds simdutf: std's own tree comes close enough. A binding would need the
  library installed wherever a program is built.
- One parser for both parts: the direct tree is up to 1.7 times as fast.
- A loop object for each level, such as an iterator that `enter_object()` returns. The number does the same with less
  code.
- Callbacks for each value: the program's state would move out of its local variables into a struct.
- A `Result` after every step, or a test the program must write: the kept error reads better, and costs one load at the
  end.
- An exact set of target files. SSE2 finds 16 bytes at once on every x86-64, and AVX2 measured no gain. There is no Neon
  file, since it could not be measured. Arm runs the portable code.
- Changing a tree in place. The array of nodes would need gaps or links, which every reader would pay for.
- Comments, trailing commas and `NaN`. They are not JSON, and another reader would reject the document.
- Reading in pieces. Each string and number could then end in the middle, which every step would test for.
- Parsing in the caller's own memory. It would save the copy, 1 to 3% of the time, for a rule about 32 bytes that the
  caller must leave after the text.
