---
depends-on: [std-json, std-csv, std-toml]
---
# std::xml — Implementation Plan

## Overview

A new standard library module reads and writes XML 1.0. It is written in Cove and depends on nothing outside std:

- `xml::Reader` steps through a text and allocates nothing.
- `xml::Writer` writes XML into a `string::Builder`.

The reader checks that a document is well-formed, which is XML's word for following the grammar. It does not read a DTD, the list of declarations that a `<!DOCTYPE …>` may hold. There is no tree in this version.

The plan also adds two error codes to [lib/std/error.cove](../lib/std/error.cove) and two small modules, `std::text::stop` and `std::text::scan`, that find the next of a few bytes 16 at a time. `std::json` moves to these modules, and its own `std::json::stop` goes away. Nothing under `src/` changes. This is part of phase 2 of tier 3 ([ROADMAP.md](../ROADMAP.md)).

**Size budget:** `lib/` grows by at most 1,260 lines of code net, by the formula in `## Verification`, and by at most 4,050 lines with license headers and doc comments. The estimate is 1,110: 1,200 added, and about 90 removed from `std::json`.

A complete prototype of the XML code counted 1,067: about 650 for `Reader`, 125 for `Writer`, 280 for the scanning code and 13 for the SSE2 search. The rest of the 1,200 is the portable search, the error codes, messages of asserts and lines that `cove fmt` breaks.[^size] Tests, benchmarks and documents are outside the budget.

---

## Architecture Decisions

Decided by the user (2026-12-30 and 2026-12-31), for all parsers of tier 3:

- A reader keeps its first error, and `finish()` returns it.
- `skip()` checks what it skips.
- The whole input is in memory.
- A tree is opt-in and takes the caller's allocator.
- Performance comes first and memory second.
- The shared convention in `.agents/ssot/parsers.md` is a suggestion.

[ROADMAP.md](../ROADMAP.md) asks for a non-validating pull parser with no DTD, and no entities but the five predefined ones and character references. It allows binding expat only if its speed cannot be matched.

For this plan the user decided (2026-12-31): a DOCTYPE is stepped over and reported, the writer is in the first version, and `make bench-deps` may download the comparison libraries and test files at pinned versions. Everything else below is a plan choice and open to change.

### Where it belongs

`std::xml` is a new top-level module. The precedent is [lib/std/json.cove:130](../lib/std/json.cove#L130): a reader that is a value over a `Str`, with a `scan` module under it. `Reader` and `Writer` copy its structure, names and doc comments. [Departures](#departures-from-the-convention-and-from-stdjson) lists the differences.

| Module | File | Holds |
|---|---|---|
| `std::xml` | `lib/std/xml.cove` | `Kind`, `Reader`, `Writer`, `MAX_DEPTH`, `MAX_ATTRIBUTES` |
| `std::xml::scan` | `lib/std/xml/scan.cove` | names, characters, references, decoding; not for programs |
| `std::text::stop` | `lib/std/text/stop.cove`, `stop/portable.cove`, `stop.x86_64.cove` | `first_stop`, which searches 16 bytes; not for programs |
| `std::text::scan` | `lib/std/text/scan.cove` | `find_stop`, the loop over `first_stop`; not for programs |

`scan` is a module of its own because a function that callers inline cannot use a `static` function (spec 7.5).

### One search for a stop byte, used by XML and JSON

Every text parser needs "the first of these few bytes in the next 16". `std::json::stop::first_stop` answers it today, for JSON's bytes only. `std::text::stop` answers it for up to four bytes given as arguments, and optionally for control characters. Called with constants, it costs the same as a function written for them.[^shared-stop]

`std::json` moves to the shared modules in a step of its own, before any XML code:

- `std::json::stop` and its two implementations are deleted. `std-csv` has by then moved its `marks` to `std::text::marks`, so only `first_stop` and `_stops` are left in it.
- The loop in `json::scan::end_of_string`, with its 16 cases, becomes a call of `find_stop`.
- The public API of `Reader`, `Writer` and `Document` does not change.

Its speed was measured before and after, in turn. No work became more than 2.5% slower, and parsing became 1 to 3% faster.[^json-speed]

| Time after the move, before = 1.00 | canada | citm_catalog | twitter | records |
|---|---|---|---|---|
| parse, duplicate keys kept | 0.98 | 0.99 | 0.97 | 0.97 |
| parse, the default | 0.98 | 0.97 | 0.99 | 0.98 |
| all steps of `Reader` | 1.00 | 0.98 | 1.00 | 0.99 |
| write, compact | 1.00 | 1.02 | 1.00 | 1.02 |
| four fields, `skip()` | | | 1.01 | |
| four fields, `skip_unchecked()` | | | 1.00 | |

`std::text::marks` stays a module of its own. It answers another question: where all of some bytes stand in the next 64.

### Two passes check the characters, one step at a time checks the rest

`Reader::over` first does three things to the whole text:

1. It reads a byte order mark and the XML declaration.
2. It checks that the text is UTF-8, with `utf8::validate`.
3. It checks that every character is one XML allows.

No later step needs to look for a forbidden character, wherever it may stand. All other checks are made by the step that reads the place.

### What is checked

| Rule | Code | Example | Offset |
|---|---|---|---|
| Valid UTF-8 | `INVALID_ENCODING` | `<a>\xFF</a>` | 3 |
| No control characters but tab, LF and CR; no U+FFFE or U+FFFF | `INVALID_SYNTAX` | `<a>\x01</a>` | 3 |
| Each end tag has its start tag's name | `MISMATCHED_TAG` | `<a></b>` | 5, the end tag's name |
| Every element is closed | `UNEXPECTED_END` | `<a>` | 3 |
| Exactly one root element | `INVALID_SYNTAX`; `UNEXPECTED_END` for none | `<a/><b/>` | 4 |
| Only spaces, comments and instructions outside the root | `INVALID_SYNTAX` | `<a/>x` | 4 |
| Names use the characters of XML 1.0, fifth edition | `INVALID_SYNTAX` | `<1/>` | 1 |
| No attribute twice in a tag | `DUPLICATE_KEY` | `<a b="1" b="2"/>` | 9 |
| At most `MAX_ATTRIBUTES` in a tag | `TOO_MANY` | | the attribute's name |
| At most `MAX_DEPTH` levels | `TOO_DEEP` | | the start tag's `<` |
| Attribute values are quoted and have a space before their name | `INVALID_SYNTAX` | `<a b=1/>`, `<a b="1"c="2"/>` | 5, 8 |
| No `<` in a value | `INVALID_SYNTAX` | `<a b="<"/>` | 6 |
| No `]]>` in text | `INVALID_SYNTAX` | `<a>a]]>b</a>` | 4 |
| A reference is `&lt;` `&gt;` `&amp;` `&quot;` `&apos;`, or a number that is an allowed character | `INVALID_ESCAPE` | `<a>&nbsp;</a>`, `<a>a & b</a>`, `<a>&#0;</a>` | 3, 5, 3 |
| No `--` inside a comment | `INVALID_SYNTAX` | `<!-- a -- b --><a/>` | 7 |
| An instruction's target is a name other than `xml` | `INVALID_SYNTAX` | `<a/><?xml version="1.0"?>` | 4 |
| The declaration, if any, is first, and has its parts in order | `INVALID_SYNTAX` | `<?xml encoding="UTF-8"?><a/>` | 6 |
| The outside of a `<!DOCTYPE …>`: its name, `PUBLIC` or `SYSTEM` and their quoted texts | `INVALID_SYNTAX` | `<!DOCTYPE a foo><a/>` | 12 |

A text that is cut short anywhere gives `UNEXPECTED_END` at its length, or `INVALID_ENCODING` when it is cut inside a character. `</a>` where no element is open is `INVALID_SYNTAX` at the `/`.

What the checks cost, measured on three files:[^measured]

| Check | Share of the time |
|---|---|
| UTF-8 | 2 to 11% |
| Allowed characters | 4 to 8% |
| Repeated attributes | 2 to 11% |

### What is not checked

The module's doc comment and its guide say this plainly:

- **Declarations inside the `[ … ]` of a DOCTYPE.** The reader finds where they end and reads nothing in them. A document that is wrong only there is accepted.
- **The characters of a public identifier** in a DOCTYPE.
- **Whether a document is valid** against its DTD or a schema.
- **Namespaces.** An undeclared prefix, `a:b:c` as a name, and two attributes with one namespace and local name are accepted.
- **XML 1.1's own rules.** A document that declares version 1.1 is read by the rules of 1.0, as the fifth edition of XML 1.0 says.

### A DOCTYPE is stepped over and reported

`next()` gives `DOCTYPE` with the root's name and the whole text, `child()` passes it, and nothing is loaded or expanded. A program that wants to refuse such documents tests for the kind.

- A reference to an entity that the document declares is `INVALID_ESCAPE`, as for any unknown entity. It is never dropped silently.
- "Billion laughs", a small document that expands to gigabytes, cannot happen, since nothing is expanded. A file or address named by the DOCTYPE is never opened.
- A default value that the DTD gives an attribute is not reported. This loss is the one that a program does not see, so the guide shows it: freedesktop.org.xml declares `<!ATTLIST glob weight CDATA "50">`, and expat reports 1,562 more attributes there than this reader does.

| Common file | Its DOCTYPE | Result |
|---|---|---|
| A property list, SVG 1.1, XHTML | names an outside DTD | reads |
| XHTML that uses `&nbsp;` | the same | `INVALID_ESCAPE` at the `&nbsp;` |
| SVG by Adobe Illustrator with `&ns_svg;` | declares entities | `INVALID_ESCAPE` at the first use |
| freedesktop.org.xml, iso-codes | declares elements and attributes | reads, without defaults |

The user decided this (2026-12-31).[^doctype]

### Encodings

| The text | Result |
|---|---|
| UTF-8, with or without a byte order mark | read; `offset()` counts the mark's three bytes |
| Declares `UTF-8` or `US-ASCII`, in any case | read as UTF-8 |
| Declares another encoding, such as `ISO-8859-1` | `over` gives `INVALID_ENCODING` at the encoding's name |
| UTF-16 with its mark | `INVALID_ENCODING` at 0 |

`over_utf8(text)` takes a text already known to be UTF-8 and ignores the encoding that the declaration names. A program that converted a Latin-1 file to UTF-8 uses it, since the declaration then still says `ISO-8859-1`.

### A step gives a kind, and the reader holds the rest

`next()` returns a `Kind`. The fields describe what was read until the next step. `name` never holds references, so `r.name == "port"` is exact. `raw` may, so a program asks `r.is("yes")`, `r.text(&arena)` or `r.append_to(&builder)`, as for JSON.

| Kind | `name` | `raw` |
|---|---|---|
| `ELEMENT` | the element's name | empty |
| `ELEMENT_END` | the element's name | empty |
| `ATTRIBUTE`, only from `attribute()` | the attribute's name | the value |
| `TEXT` | empty | the text, or a CDATA section's content |
| `COMMENT` | empty | between `<!--` and `-->` |
| `INSTRUCTION` | the target | after the target and its space, up to `?>` |
| `DOCTYPE` | the root's name | from the root's name to before the `>` |

- `<a/>` gives `ELEMENT` and then `ELEMENT_END`, as `<a></a>` does.
- A CDATA section is a `TEXT`, with the field `cdata` set. A kind of its own would make programs that test only for `TEXT` lose content silently.
- Text that is only spaces is reported inside the root, since XML does not say which spaces matter. Outside the root it is not. `child()` passes it.
- The XML declaration is checked and not reported.

### Attributes are read on request, and always checked

`ELEMENT` stops after the element's name. Each `attribute()` reads one attribute. When it gives false, the fields describe the element again. The next step first reads and checks the attributes that the program left. So each tag is read once, and the program may leave the loop over attributes at any time.

### A child is asked for by level, so a loop may be left early

`depth` is the number of open elements. `child(level)` reads on to the next element directly inside the open element at `level`, passing everything else, and gives false at that element's end. `child(0)` finds the root.

```cove
xml::Reader r = xml::Reader::over(text);
r.child(0);                       // the root, at level 1

while (r.child(1)) {
    if (r.name == "server") {
        while (r.child(2)) {
            if (r.name == "port") {
                port = r.take_text(&arena);
                break;            // the next child(1) passes the rest of this server
            }
        }
    }
}

xml::Error e = r.finish();
```

The level tells the reader which element the program asks about. Without it, a loop left early would make the loop around it go on inside the inner element. The plan [json-loop-levels](implemented/json-loop-levels.md) gives `std::json`'s `key()` and `item()` a level for the same reason; neither plan needs the other. A function that is given a reader inside an element keeps `size_t level = r.depth;` and asks for `child(level)`.

### Skipping and whole texts

- `skip()` reads the rest of the innermost open element, checked, and gives the element's whole text from `<` to `>`.
- `take_text(&arena)` reads the rest of the innermost open element and gives its text, joined over comments, instructions and CDATA sections. It is a view of the input when there is one piece without references. An element inside is `WRONG_TYPE` at that element's `<`.

Numbers go through `fmt::parse_int(text)` and its like. There are no `take_int` helpers.

### Line endings and attribute values are normalized when decoded

XML asks that programs see `\n` for each line ending, and a space for each tab or line ending written in an attribute. The reader sets `escaped` when a text holds something to change, and `is`, `text`, `append_to` and `take_text` apply it. `raw` stays as written.

| In the input | In text | In an attribute's value |
|---|---|---|
| CR LF, or CR alone | LF | one space |
| LF, tab | itself | a space |
| `&#10;`, `&#13;`, `&#9;` | LF, CR, tab | LF, CR, tab |

In a CDATA section, a comment and an instruction only line endings change. A comment's or instruction's `&` is itself.

### Repeated attributes are found without memory

The reader keeps 256 bits per tag. Each attribute's name sets the bit that its hash picks. When the bit is set already, the reader looks through the tag from its start for the same name.[^filter]

`MAX_ATTRIBUTES` is 256, which bounds the time a hostile tag can take. `MAX_DEPTH` is 256 too, 8 bytes per level.[^limits]

### Prefixes are resolved only when asked

`local_name()` gives a name without its prefix. `in_namespace(uri)` says whether the element or attribute just read belongs to a namespace. It looks for the prefix's `xmlns` declaration in the open elements' start tags, from the innermost out. So it needs no memory, and a program that never asks pays nothing.

The common case needs neither: a program that reads a property list or its own configuration compares `r.name`. One that reads Atom or office documents, whose prefixes are the author's choice, writes `r.local_name() == "entry" && r.in_namespace("http://www.w3.org/2005/Atom")`.

| `name` | Its namespace |
|---|---|
| `a` as an element | the nearest `xmlns="…"`; else none, which `in_namespace("")` tells |
| `a` as an attribute | none, whatever `xmlns` says |
| `p:a` | the nearest `xmlns:p="…"`; undeclared, false for every `uri` |
| `xml:lang` | `http://www.w3.org/XML/1998/namespace` |

### No tree in this version

The roadmap asks only for a pull parser. A tree is about 450 lines of code, judging by `std::json::tree`'s 569. It can come later as `std::xml::tree` without changing this module.

### The writer writes into a `Builder`

`Writer` has the form of `std::json`'s: `over(&builder, indent)`, calls that return nothing, and errors kept by the builder. It is about 125 lines of code. Escaping is where hand-written XML output goes wrong, and it uses the reader's own scanning code.

| Where | Escaped |
|---|---|
| Text | `&` `<` `>` as `&amp;` `&lt;` `&gt;`; CR as `&#13;` |
| Attribute values, always in `"` | `&` `<` `"` as `&amp;` `&lt;` `&quot;`; tab, LF, CR as `&#9;` `&#10;` `&#13;` |

- `end_element()` needs no name: the writer keeps the names' views, so a name must live until its element ends.
- Before it uses the stack of names, `end_element()` tests that an element is open, also in builds without asserts, and does nothing when none is.
- An element without content is written `<a/>`.
- With an indent, each element starts a line, except inside an element that has text. Adding spaces there would change the text.
- `write_raw(xml)` writes anything else as it is: a declaration, a comment, a DOCTYPE, a CDATA section. It counts as text for the indent.

| Mistake | Result |
|---|---|
| A name that is no XML name | the builder fails with `INVALID_SYNTAX` |
| A text that is not UTF-8 | `INVALID_ENCODING` |
| A text with a character that XML forbids, such as `\x01` | `INVALID_SYNTAX`: XML has no way to write it |
| Level 257 | `TOO_DEEP` |
| `attribute` after content, `end_element` with none open, text outside the root, a second root, `finish` with an element open | an `assert`; without asserts the document is wrong, but no memory is |
| The same attribute twice in a tag | not found; the doc comment says so |
| A text that lies in the builder's own memory | an `assert`, as in `std::json` |

### Departures from the convention and from `std::json`

| The convention or `std::json` | `std::xml` | Why |
|---|---|---|
| `is(text)` for keys too | `name` is compared with `==` | Names hold no escapes |
| `enter_object()` before `key()`, `enter_array()` before `item()` | `child(level)` alone | An element is open as soon as it is read, so there is nothing to enter |
| 4 bytes per level | 8 bytes | An offset of 4 bytes would limit texts to 4 GiB |
| `take_int()` and its like | none | XML has no numbers |
| `skip_unchecked()` | none | Nobody has asked, and finding tags without checking them needs a second scanner |
| Mismatched brackets are `INVALID_SYNTAX` | `MISMATCHED_TAG` | It is the commonest mistake in XML, and "invalid syntax" would not say what is wrong |

---

## Public API

In `lib/std/error.cove`, after the last code, with the next two free numbers, 24 and 25. `std-csv` takes 21 to 23:

```cove
MISMATCHED_TAG = 24,    // an end tag that is not its start tag's; std::xml gives it
TOO_MANY = 25,          // more items in one place than a reader allows; std::xml gives it
```

Their texts in `_message`: `"an end tag that does not match its start tag"` and `"too many items"`.

In `lib/std/xml.cove`:

```cove
export { Str, Utf8, Error, Arena, Builder, size_t, uint32_t };

enum : size_t { MAX_DEPTH = 256, MAX_ATTRIBUTES = 256 };

enum Kind : uint8_t { END, ELEMENT, ELEMENT_END, ATTRIBUTE, TEXT, COMMENT, INSTRUCTION, DOCTYPE }

struct Reader {
    Str name;        // the last element's or attribute's name, the instruction's target, the document type's root
    Str raw;         // the last value, text or comment as it stands in the input
    Kind kind;       // what was read last
    bool escaped;    // whether `raw` holds references, line endings or spaces that decoding changes
    bool cdata;      // whether a text stood in a CDATA section
    size_t depth;    // the open elements
    // private fields: see Internal Structure
}

impl Reader {
    static Self over(Str text);
    static Self over_utf8(Utf8 text);
    [[discardable]] Kind next();
    [[discardable]] bool attribute();
    [[discardable]] bool child(size_t level);
    [[discardable]] Str skip();
    Str take_text(Arena *arena);
    bool is(Str text) const;
    Str text(Arena *arena) const;
    void append_to(Builder *out) const;
    Str local_name() const;
    bool in_namespace(Str uri) const;
    Error error() const;
    size_t offset() const;
    [[discardable]] Error finish();
}

impl Writer {
    static Self over(Builder *out, uint32_t indent = 0);
    void begin_element(Str name);
    void attribute(Str name, Str value);
    void write_text(Str text);
    void write_raw(Str xml);
    void end_element();
    Error finish();
}
```

In `std::text::stop` and `std::text::scan`:

```cove
// std::text::stop: portable, and stop.x86_64.cove with the same signature
inline size_t first_stop(const char *p, char a, char b, char c, char d, bool controls);

// std::text::stop::portable: the same first_stop, and its test of one word, which json::Writer uses for short texts
inline uint64_t _stops(uint64_t v, char a, char b, char c, char d, bool controls);

// std::text::scan
inline const char *find_stop(const char *q, const char *end, char a, char b, char c, char d, bool controls);
```

`first_stop` gives the index of the first of 16 bytes that is one of the four, or below 0x20 when `controls` is set, and 16 when there is none. `find_stop` gives the first such byte in `[q, end)`, or `end`. `_stops` gives a word that is 0 when none of the 8 bytes of `v` is such a byte; else its lowest set bit is in the first one.

---

## Internal Structure

### `find_stop`

Move the loop of `end_of_string` ([lib/std/json/scan.cove:384](../lib/std/json/scan.cove#L384)) here, with its `switch` of one case per count and the comment that says why. The last bytes of a text, fewer than 16, are read one at a time.

After the `switch`, write `return q;`. The loop in `end_of_string` has a `break` there, into the loop over the last bytes. That form cost XML 4 to 9%.

```cove
while (end - q >= 16) {    // 16: the bytes first_stop reads
    switch (stop::first_stop(q, a, b, c, d, controls)) {
    case 0:
        break;
    case 1:
        q += 1;
        break;
    // … one case for each count up to 15
    default:
        q += 16;
        continue;
    }

    return q;
}

while (q < end && *q != a && *q != b && *q != c && *q != d && !(controls && (unsigned char)*q < ' ')) {
    q++;
}

return q;
```

The three users pass:

- JSON's strings: see the next section.
- Text: `find_stop(q, end, '<', '&', '>', '\r', false)`.
- A value: `find_stop(q, end, '<', '&', quote, quote, true)`.

Mark XML's calls `[[inline]]` in the reader's hot functions.

### `std::json` on the shared search

`end_of_string` in `json/scan.cove` becomes:

```cove
[[inline]] q = text_scan::find_stop(q, padded ? end + PADDING : end, '"', '\\', '"', '"', true);

if (__builtin_expect((padded || q < end) && *q == '"', 1)) {
    return q, 0, false;
}

if ((padded || q < end) && *q == '\\') {
    return q, 0, true;
}

return q, q >= end ? error::UNEXPECTED_END : error::INVALID_SYNTAX, false;
```

- **Padded texts** end in `PADDING` zero bytes. A zero is a control character, so the search stops there at the latest.
- **Keep the `__builtin_expect`.** Without it, stepping through twitter.json took 3.5 to 4.8% longer.
- **`_first_stop(p)`,** a new one-line function of `json::scan`, is `stop::first_stop(p, '"', '\\', '"', '"', true)`. `check_escapes`, `decode_in_place` and the writer's `write_quoted` call it where they called `json::stop::first_stop(p)`.
- **The writer's two tests of short texts** call `portable::_stops(word, '"', '\\', '"', '"', true)`, now from `std::text::stop::portable`.
- `json/scan.cove` imports `std::text::scan as text_scan`, since its own last name is `scan` too.

### `std::xml::scan`

- **`name_end(start, end)`** gives the byte after a name, or `start` when no name starts there. ASCII goes through a 256-byte table, `static constexpr uint8_t NAME_CLASS[256]`: 3 for a byte that may start a name, 1 for one that may only follow, else 0. Cove has no range designators, so write the rows out. A byte from 0x80 on goes to a function that is not inline. It decodes characters with `utf8::decode` and compares them with the ranges of `NameStartChar` and `NameChar` (XML 1.0, fifth edition, section 2.3).
- **`legal_prefix(text)`** gives the length of the prefix without forbidden characters. It uses `Vec16u8` from `std::types::vector`, 64 bytes a step while 66 are left:
    - bad: `(v < 0x20) & ~((v - 9 < 2) | ((v ^ 13) < 1))`;
    - only when some byte of the 64 is 0xEF, also U+FFFE and U+FFFF, from three loads at `p`, `p + 1` and `p + 2`: 0xEF, 0xBF, then 0xBE or more;
    - a step with a bad byte, and the last bytes, go one at a time. Test `text.len - i >= 3` before reading two bytes on.
- **`read_reference(p, end)`** gives the character and the reference's length; length 1 for a wrong reference and 0 for one that the text's end cuts short. Hold a number at 0x110000 once it is past 0x10FFFF, so that it cannot overflow.
- **`decode_unit(p, end, value, cdata, out)`** decodes one byte or reference by the tables above. **`decode`** and **`decodes_to`** loop over it, so the rules stand in one place. The decoded text is never longer than `raw`.
- **`find_attribute(tag, end, prefix, name)`** walks a start tag from its name and gives the value of the attribute whose name is `prefix` and `name` joined. It stops at anything that is no attribute. Repeated attributes and `in_namespace` both use it.

`ascii::is_space` serves for XML's spaces: the two further characters it accepts, vertical tab and form feed, cannot be left after `legal_prefix`. The declaration is read before that check, but a forbidden character in it is still found by it. So `_declaration` may accept a form feed only for `over` to reject the text.

### `Reader`'s private fields

```cove
bool _in_tag;                     // attributes of the last start tag may still come
bool _empty;                      // the last tag ended in `/>`, so its ELEMENT_END comes next
bool _rooted;                     // the root has started
bool _typed;                      // a document type was read
uint32_t _attributes;             // of this tag, so far
const char *_at;                  // as in std::json's Reader
const char *_end;
const char *_text;
Str _tag;                         // the last start tag's name
uint64_t _seen[4];                // a bit per hash of an attribute's name in this tag
Error _error;
const char *_open[MAX_DEPTH];     // where each open element's name starts
```

### Steps

`next()` does these in order:

1. While `_in_tag`, call `attribute()`.
2. If `_empty`, give `ELEMENT_END` with the name `_tag`.
3. If `depth` is 0, go to `_outside()`, which is not inline: spaces, comments, instructions, one DOCTYPE before the root, the root, or the end.
4. Else by the next bytes: text, `</`, `<!` or `<?`, or a start tag.

`_other()`, for `<!` and `<?`, is not inline. `<![CDATA[` is allowed only inside the root.

**The end tag** has a fast path, which gained up to 5%: compare it with the open element's name byte by byte up to `>`, and accept when the byte after the open name is a space, `/` or `>`. Anything else goes through `name_end` on both names. Do not compare only the end tag's length: `<a-></a>` must be a mismatch.

**`_repeated()`** hashes the first and last 8 bytes of a name, and its length. For a name shorter than 8 bytes, both ways of loading it must give the same word, or a repeat at the very end of a text is missed:

```cove
if (name.len >= 8) {
    memcpy(&first, name.data, 8);
    memcpy(&last, name.data + name.len - 8, 8);
} else if (self._end - name.data >= 8) {
    memcpy(&first, name.data, 8);
    first &= ((uint64_t)1 << 8 * name.len) - 1;
} else {
    memcpy(&first, name.data, name.len);
}

uint64_t hash = (first ^ (last << 1 | last >> 63) ^ name.len) * 0x9E3779B97F4A7C15 >> 56;
```

**`child`**:

```cove
while (self.depth >= level) {
    Kind k = self.next();

    if (k == END || (k == ELEMENT && self.depth == level + 1)) {
        return k == ELEMENT;
    }
}

return false;    // the element at `level` has ended
```

**`in_namespace`** walks `_open` down from `depth`, or from `depth + 1` after an `ELEMENT_END`: the slot still holds the element that just closed. It may run before the tag's attributes are read, so `find_attribute` must stop at `_end` and at anything malformed.

**The DOCTYPE's declarations** are passed by a loop that knows four things: a quoted text, a comment, an instruction, and whether it is inside a `<! … >`. A `]` outside a declaration ends them. `<` inside a declaration and `>` outside one are `INVALID_SYNTAX`.

---

## Ordered Implementation Steps

Each step from 1 to 7 is one commit with its tests. Write a step's tests first, from `## Expected Behaviour`. Run `make PROFILE=release` once at the start.

After each of steps 1 to 7: `python3 tools/style_check.py lib`, `build/release/cove fmt --check <file>` and `python3 tools/docs/gen_api.py --doc-format build/release/cove <module>` pass.

1. **`std::text::stop` and `std::text::scan`.** Create the four files. The test compares the build's `first_stop` and the portable one with a loop over the bytes, for XML's two sets of arguments and for JSON's. It takes over the bytes and the random blocks of `json/stop_test.cove`. Check: `make test ONLY='std*'`, which includes AArch64 and RISC-V under QEMU.
2. **Move `std::json`** to the two modules, as `## Internal Structure` says. Delete `std::json::stop`, its test and its generated API pages. Correct the comments and `Cost:` sections that name it, in `json.cove` and `json/scan.cove`. In `.agents/ssot/json.md`, the plan choice on `std::json::stop` now names `std::text::stop`. Checks:
    - `grep -rn 'json::stop\|json/stop' lib tests/std docs/std docs/rationale docs/api .agents/ssot` prints nothing, after `make PROFILE=release api-docs`.
    - `make test ONLY='std*'` passes, and so do the JSON tests under ASan.
    - JSON's rows of `bench/compare`, run on this commit and the one before in turn, differ by at most 3%. If a row is slower than that, compare `end_of_string` with the form above first.
3. **Error codes** in `lib/std/error.cove`, `_message`, the doc comment of `Error::message`, and `error_test.cove`. Check: `make test ONLY='std debug'`.
4. **`std::xml::scan`,** with `scan_test.cove`.
5. **`Reader`: `over`, `over_utf8`, `next`, `attribute`, `is`, `text`, `append_to`, `error`, `offset`, `finish`.** Check: the table of cases passes on every path but `child(0)`, also under ASan.
6. **`Reader`: `child`, `skip`, `take_text`, `local_name`, `in_namespace`.** Check: the table passes on every path, also under ASan.
7. **`Writer`.** Check: the writer tests pass.
8. **The W3C suite,** as `## Expected Behaviour` describes. Run it once, and put the counts in the plan's notes.
9. **Benchmark,** as `## Verification` describes. Tune against the target.
10. **Documents,** as in `## Documentation Impact`, then `make PROFILE=release api-docs`. Check: `make docs`.
11. **Records:** `.agents/ssot/xml.md`, its index line, `parsers.md`, `errors.md`, `benchmarks.md`, `ROADMAP.md`, `docs/releases.md`.

The full `make test` and the published benchmark rows belong to the coordinator, once at the end of the chain.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/xml.cove` |
| Create | `lib/std/xml/scan.cove` |
| Create | `lib/std/text/scan.cove` |
| Create | `lib/std/text/stop.cove` |
| Create | `lib/std/text/stop.x86_64.cove` |
| Create | `lib/std/text/stop/portable.cove` |
| Create | `tests/std/source/text/stop_test.cove` |
| Delete | `lib/std/json/stop.cove`, `lib/std/json/stop.x86_64.cove`, `lib/std/json/stop/portable.cove`, `tests/std/source/json/stop_test.cove` |
| Delete, generated | `docs/api/std/json/stop.md`, `docs/api/std/json/stop/portable.md` |
| Modify | `lib/std/json.cove`, `lib/std/json/scan.cove`, `.agents/ssot/json.md` |
| Create | `tests/std/source/xml_test.cove` |
| Create | `tests/std/source/xml/cases.cove` |
| Create | `tests/std/source/xml/scan_test.cove` |
| Create | `bench/compare/source/xml_test.cove`, `bench/compare/cxx/xml.cpp`, `bench/compare/xml.sha256` |
| Create | `docs/std/xml.md`, `docs/rationale/xml.md`, `.agents/ssot/xml.md` |
| Create, generated | `docs/api/std/xml.md` and the pages of the submodules and of `std::text::stop` and `std::text::scan` |
| Modify, generated | `docs/api/README.md`, `docs/api/std/error.md`, `docs/api/std/json.md`, `docs/api/std/json/scan.md` |
| Modify | `lib/std/error.cove`, `tests/std/source/error_test.cove` |
| Modify | `Makefile`, `bench/compare/run.py`, `bench/compare/source/foreign.h` |
| Modify | `bench/compare/rust/Cargo.toml`, `bench/compare/rust/Cargo.lock`, `bench/compare/rust/src/lib.rs`, `bench/CLAUDE.md` |
| Modify | `docs/performance/contenders.md`, `docs/performance/how-it-measures.md` |
| Modify | `docs/std/README.md`, `docs/std/error.md`, `docs/rationale.md`, `mkdocs.yml`, `README.md` |
| Modify | `docs/tour/input-output-and-text.md`, `docs/tour/tests-and-benchmarks.md`, `docs/from-c/text-memory-and-containers.md`, `docs/releases.md` |
| Modify | `ROADMAP.md`, `.agents/ssot/README.md`, `.agents/ssot/parsers.md`, `.agents/ssot/errors.md`, `.agents/ssot/benchmarks.md` |

---

## Expected Behaviour

All cases are unit tests in `tests/std/source/`, unless marked otherwise.

**The table of cases.** `xml/cases.cove` holds about 120 rows: a text, its code (0 for a well-formed one) and its offset. Every example in "What is checked", "Encodings" and "A DOCTYPE" is a row, and these:

| Text | Code | Offset |
|---|---|---|
| empty | `UNEXPECTED_END` | 0 |
| `<a/>`, with a byte order mark | 0 | 7 |
| `<ab></a>` | `MISMATCHED_TAG` | 6 |
| `<a-></a>`, `<a></a->` | `MISMATCHED_TAG` | 6, 5 |
| `<a></a >` | 0 | 8 |
| `</a>` | `INVALID_SYNTAX` | 1 |
| `x<a/>` | `INVALID_SYNTAX` | 0 |
| `<a b/>` | `INVALID_SYNTAX` | 4 |
| `<a b="&#x110000;"/>` | `INVALID_ESCAPE` | 6 |
| `<?xml version="1.0" encoding="ISO-8859-1"?><a/>` | `INVALID_ENCODING` | 30 |
| the same through `over_utf8` | 0 | 47 |
| `<?xml version="1.1"?><a/>` | 0 | 25 |
| `<?xml version="2.0"?><a/>` | `INVALID_SYNTAX` | 15 |
| a space, then `<?xml version="1.0"?><a/>` | `INVALID_SYNTAX` | 1 |
| `<!DOCTYPE a [<!ENTITY b "c">]><a>&b;</a>` | `INVALID_ESCAPE` | 33 |
| `<!DOCTYPE a><a/><!DOCTYPE a>` | `INVALID_SYNTAX` | 16 |
| `<![CDATA[x]]><a/>` | `INVALID_SYNTAX` | 0 |
| `<a>` with U+FFFF in it | `INVALID_SYNTAX` | 3 |
| `<?a:b?><é/>` | 0 | 12 |
| `<a><![CDATA[x]]</a>` | `UNEXPECTED_END` | 19 |

Every row goes through four paths, each with the row's code and offset. Each text is a heap block of its exact size, so that ASan sees a read past it.

1. `next()` to `END`, then `finish()`.
2. The same, reading every attribute, with `is`, `text` and `in_namespace` at each step.
3. `child(0)`, then `skip()`, then `finish()`.
4. `finish()` alone.

**Truncations.** For four samples that hold every construct, each prefix gives `UNEXPECTED_END` at its length, except those that are complete documents and those cut inside a character.

**Repeated attributes:** pairs of names of 1 to 20 bytes, as the first and last of 2, 8 and 256 attributes, at each distance 0 to 20 from the text's end; names that differ only in the first, middle or last byte are not repeats. Attribute 257 is `TOO_MANY`.

**The reader:**

| Case | Expected |
|---|---|
| Values and texts of 0 to 40 bytes that end 0 to 40 bytes before the input's end | `raw` exact |
| `<c><s><host>h</host><port>1</port><x/></s><s/></c>`, leaving the inner loop at `port` | the outer loop sees two `s` |
| `child(1)` after it gave false; `child(1)` before `child(0)` | false |
| `child(1)` when the program read two levels down with `next()` | the next child of the root |
| `take_text` on `<a>x &lt; <!--c-->y<![CDATA[<&]]>` CR LF `z</a>` | `x < y<&`, LF, `z` |
| `take_text` on `<a>80</a>`; on `<a/>` | a view of the input; empty |
| `take_text` on `<a>x<b/></a>` | empty, and `WRONG_TYPE` at 4 |
| `skip()` after `<s/>`; after attributes were read; two children in | the whole element each time |
| After the last `attribute()` | `name` is the element's, `kind` is `ELEMENT` |
| The decoding tables, by `is`, `text` and `append_to` | the same answer from all three |
| The namespace table; `xmlns=""` inside `xmlns="u"`; a URI with `&amp;`; at `ELEMENT`, `ATTRIBUTE` and `ELEMENT_END`; before and after the attributes are read | as the table says |
| 256 levels; 257 | read; `TOO_DEEP` at the last `<` |

**The writer:**

| Case | Expected |
|---|---|
| `a` with `b="x"<>&` LF tab `'"`, compact | `b="x&quot;&lt;>&amp;&#10;&#9;'"` |
| `g` holding `e` and `t` with text and an element `i`, `.indent = 2` | `e` and `t` on lines of their own, `t`'s content on one line |
| Each character 1 to 127, U+FFFE and `é`, in text and in a value | reads back equal, or the error of the table |
| Texts of 0 to 40 bytes with a special character at each place | reads back equal |
| A builder over a fixed buffer, one byte short | `OUT_OF_MEMORY`, nothing written past it |

**The W3C suite, opt-in.** `[[bench]] void xml_test_suite()` in `xml_test.cove`, in the form of `json_test_suite`, reads the directory that `XML_TEST_SUITE` names, the `xmlconf/` of <https://www.w3.org/XML/Test/xmlts20130923.tar.gz> (642 KB, SHA-256 `9b61db9f5dbffa545f4b8d78422167083a8568c59bd1129f94138f936cf6fc1f`). It is not vendored: the licence of its largest part forbids passing on changed copies.

The suite's catalogs are XML, so the test reads them with `Reader`. They are `xmltest/xmltest.xml`, `japanese/japanese.xml`, `sun/sun-{valid,invalid,not-wf,error}.xml`, `oasis/oasis.xml`, `ibm/ibm_oasis_{valid,invalid,not-wf}.xml`, `eduni/errata-{2,3,4}e/errata{2,3,4}e.xml`, `eduni/namespaces/1.0/rmt-ns10.xml`, `eduni/namespaces/errata-1e/errata1e.xml` and `eduni/misc/ht-bh.xml`. Three of the `sun` files have several roots, so cut off each catalog's declaration and wrap it in `<r>…</r>`.

Leave out a `TEST` whose `EDITION` has no `5`, whose `VERSION` is 1.1, or whose `RECOMMENDATION` names 1.1. For the rest, a file fails the run unless:

| `TYPE` | Passes when |
|---|---|
| `valid`, `invalid` | accepted; or `INVALID_ESCAPE` in a document with a DOCTYPE, an entity it declares; or `INVALID_ENCODING`, UTF-16 |
| `not-wf` | rejected; or accepted and its `DOCTYPE` step was seen, a mistake in the DTD; or its `RECOMMENDATION` starts with `NS`, namespaces |
| `error` | always |

The prototype gave, over the same catalogs and the 1.1 ones: 867 accepted and 90 refused of `valid` and `invalid` (81 entities, 9 UTF-16), 611 rejected and 384 accepted of `not-wf`, 22 of namespaces, 27 of `error`. Each of the 384 was well-formed for expat once its DOCTYPE was cut out.

**By hand:** hover on `Reader` in VS Code, and the site's page.

---

## Verification

- **Size:** `git diff main -- lib | grep -E '^\+[^+]' | sed 's/^+//' | grep -cvE '^\s*(//.*|/\*\*.*|\*|\* .*|\*/)?$'`, less the same count for the removed lines (`^-[^-]`), is at most 1,260.
- **While working:** `make test ONLY='std debug'`; after steps 1, 2 and 7, `make test ONLY='std*'`, which runs QEMU; after doc comments, `make test ONLY='api*'`. `make test-checked` is not needed, since nothing under `src/` changes.
- **ASan:** in `tests/std`, `../../build/release/cove test --filter xml --cflag -fsanitize=address` passes.
- **The suite:** one run of `xml_test_suite` reports no wrong file.
- **ASan for JSON,** after step 2: the same with `--filter json`.
- `git diff --stat main -- src` prints nothing.

### The benchmark and its target

`make bench-deps` also fetches, at pinned commits, in the form of the yyjson and JSON rules ([Makefile:291](../Makefile#L291)):

| What | Commit | Licence |
|---|---|---|
| pugixml 1.15 | `ee86beb30e4973f5feffe3ce63bfa4fbadf72f38` | MIT |
| `registry/vk.xml`, 2.8 MB, Vulkan-Headers 1.4.309 | `952f776f6573aafbb62ea717d871cd1d6816c387` | Apache-2.0 or MIT |
| `xml/gl.xml`, 2.8 MB, OpenGL-Registry | `6af574a14089ccfee87efe230ebcdd8742859813` | Apache-2.0 |

`xml.sha256` holds `1adbeb17c00be04771aac41bbb33850ff83c3503b42dcb2a25a96b4fd79c7e07` for `vk.xml` and `b9ca2cfa5c676e901c20d34af3407f1687cde0f1336a5ff7a8974d04c7494ad3` for `gl.xml`. pugixml is fetched as a clone at its tag `v1.15`, and the two files by `curl` from `raw.githubusercontent.com`. expat comes from the system (`libexpat1-dev`), found, checked and linked by `run.py` through pkg-config, as zlib is. quick-xml is the crate 0.41.0, which cargo's cache already holds.

`xml_test.cove` also generates `records`, 4 MB of random elements with prose, so that the processor cannot learn its branches.

| Work | Std | Against |
|---|---|---|
| Read everything | `next()` and `attribute()` to the end, all checks on | expat with element and text handlers; quick-xml's events and attributes; pugixml's `load_buffer` |
| Elements only | `next()` to the end | quick-xml's events |

The same-answer test compares the numbers of elements and attributes, and the bytes of decoded values and texts. A second test takes samples without a DOCTYPE and, after their declaration, every truncation, removed byte, and byte replaced by or preceded by each of ``<>&;'"=/!?-[]# `` tab, CR, LF, `:.0aAbcxX%`, 0x01 and 0x80. The reader and expat must agree on whether each is well-formed. The prototype agreed on all such texts.[^expat]

**Target:** on every file, at least 2 times quick-xml's speed and 4 times expat's, reading everything. The prototype, with every check on:[^measured]

| GB/s, everything read | vk.xml | gl.xml | records |
|---|---|---|---|
| the prototype | 1.65 | 1.52 | 1.71 |
| the prototype, elements only | 1.73 | 1.59 | 1.76 |
| quick-xml | 0.66 | 0.57 | 0.62 |
| expat | 0.30 | 0.29 | 0.34 |
| pugixml, a tree | 2.01 | 1.99 | 2.37 |

These figures replace the study's 2.36 and 1.81, whose prototype checked much less.

**If it is missed:**

- Between expat's speed and the target: record the figures in `.agents/ssot/xml.md` and go on.
- Below expat's speed on any file: stop after step 9, and ask the user whether to bind expat.

---

## Documentation Impact

- **`docs/std/xml.md`,** new: a whole-file example that reads a configuration; steps and fields; attributes; levels and leaving a loop; text and its pieces; namespaces; errors and places; the two tables of what is and is not checked; DOCTYPE, with the lost default value; encodings, with the Latin-1 case; writing; what is left out. It says that a program must call `finish()`.
- **`docs/rationale/xml.md`,** new, with a line in `docs/rationale.md`: why no DTD, why a DOCTYPE is reported, why `child(level)`, why CDATA is text, why expat is not bound.
- **`mkdocs.yml`:** both pages in `nav`. **`docs/std/README.md`, `README.md`, `docs/tour/tests-and-benchmarks.md`:** `std::xml` in the lists of modules. **`docs/std/error.md`:** the two codes.
- **`docs/tour/input-output-and-text.md`:** a short example. **`docs/from-c/text-memory-and-containers.md`:** a row for expat and libxml2's `xmlReader`.
- **`docs/performance/`** and **`bench/CLAUDE.md`:** the contenders and how the files are fetched.
- **`docs/releases.md`,** under Unreleased. **`ROADMAP.md`:** `std::xml` is done and nothing is bound.
- **`.agents/ssot/xml.md`,** new, with an index line: the choices above and these gaps: attribute defaults of a DTD are not seen; a tag full of attributes is slow.
- **`.agents/ssot/json.md`:** where the search for a stop byte now is.
- **`.agents/ssot/parsers.md`:** the departures; that `std::text::stop` and `std::text::scan` hold the shared search; that a level in a loop's call lets a program leave the loop; and the up-front check of characters.

Write all prose by [WRITING.md](../WRITING.md).

---

## Potential Challenges

- **Shared files.** The plans for CSV and TOML also change `error.cove`, `Makefile`, `run.py`, `parsers.md`, `mkdocs.yml`, `ROADMAP.md` and the index pages. Keep each change to its own lines, so that the branches stack.
- **JSON's speed depends on small things in the shared loop.** The form with `return q;` and the `__builtin_expect` are both needed: one for XML and one for JSON. Say so in a comment beside each.
- **A check that looks at a name's bytes near the text's end** can take another path than the one before it. The prototype missed a repeated attribute this way. The tests at each distance from the end find it.
- **Hostile tags.** 250 attributes in every tag read at 0.04 GB/s, a fifth of expat's speed, since most names meet a set bit. The limit of 256 keeps it there, and the doc comment of `attribute()` states the cost.
- **`child()`'s level is easy to get wrong by one.** The doc comment says that the root is level 1, and that `child(level)` gives elements at `level + 1`.
- **`Reader` takes 2.2 KB and `Writer` 4.2 KB,** which `over` clears. That is nothing beside a document, but a program should keep one rather than copy it.
- **`xml::Writer`, `json::Writer` and `string::Writer`** are three types. Import `std::string { Str, Builder }` by list.

---

## Critical Files

- [lib/std/json.cove:130](../lib/std/json.cove#L130) and [lib/std/json.cove:1781](../lib/std/json.cove#L1781): the reader and the writer to follow.
- [lib/std/json/scan.cove:384](../lib/std/json/scan.cove#L384), [lib/std/json/stop.x86_64.cove](../lib/std/json/stop.x86_64.cove) and [lib/std/json/stop/portable.cove](../lib/std/json/stop/portable.cove): the search for a stop byte, to read before step 2 removes it.
- [tests/std/source/json_test.cove](../tests/std/source/json_test.cove) and [tests/std/source/json/stop_test.cove](../tests/std/source/json/stop_test.cove): the form of the tests.
- [bench/compare/source/json_test.cove](../bench/compare/source/json_test.cove) and [bench/compare/cxx/json.cpp](../bench/compare/cxx/json.cpp).
- `.agents/ssot/parsers.md`, `.agents/ssot/json.md` and `research/parser-conventions.md`.
- [plans/implemented/std-json.md](implemented/std-json.md), with its notes.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md).
- The standard: <https://www.w3.org/TR/xml/>, fifth edition, and <https://www.w3.org/TR/xml-names/>.

---

## Non-Goals

- **Reading a DTD:** entities, default values, validation. ROADMAP.md leaves them to a later binding of libxml2.
- **A tree, XPath, XSLT, schemas.**
- **Input in pieces.** Decided by the user for the first version.
- **Other encodings.** A program converts to UTF-8 first.
- **Checking namespaces,** beyond answering `in_namespace`.
- **`skip_unchecked()`, typed values, looking up an attribute by name.** Each can be added without changing the rest.
- **HTML.** It is not XML.
- **A Neon file.** It cannot be measured here.

---

## Notes

[^size]: Counted with the formula of `## Verification` on 2026-12-31: `xml.cove` 776, `scan.cove` 278, the SSE2 leaf 13. The plan of `std::json` estimated its size without a prototype and was 43% too low. This prototype holds every public function and passed the tests named here, so the margin is smaller.
    `std::json` loses about 53 lines in `json/scan.cove` and 34 in `std::json::stop`, counted from a prototype of the move.
    Without `Writer` the module is about 125 lines smaller.

[^shared-stop]: Measured on three files: functions written for XML's bytes and one function with the bytes as arguments ran at the same speed within 4%, in both directions.
    The portable form was 1 to 10% slower than SSE2. That is worth the 13 lines of the SSE2 file, which every user of the module shares.

[^json-speed]: Release profile, the best of 9 interleaved rounds in each of four runs, Ryzen 9 7900, clang 20. "Before" is today's `std::json` with `std-csv`'s `std::text::marks`. Two builds of the same code differ by up to 1%, and the writer's `_quote`, with `write_quoted` inlined, has 270 instructions against 269, so its 2% comes from where the code lies in memory.
    The 59 JSON tests passed on the moved code, also under ASan.

[^doctype]: Two other choices were weighed. Refusing every DOCTYPE is the safest and smallest, but it refuses every property list, much SVG and all XHTML, while nothing dangerous is left once nothing is expanded or loaded.
    Refusing only a DOCTYPE that declares something would turn the lost default values into an error. It would also refuse freedesktop.org.xml and iso-codes, which read correctly in all but the defaults, and the refusal would come before the program could say that it does not care.

[^filter]: Measured with 64, 128 and 256 bits. The small filters slowed iso_639-3.xml, with about six attributes per tag, from 1.46 to 1.0 GB/s, since names met set bits by chance. An array of the names' places was considered: it needs memory for 256 places per reader and a loop over them for each attribute.

[^limits]: Java's own limits, lowered in JDK 24, are 200 attributes per element and 100 levels (<https://bugs.openjdk.org/browse/JDK-8343006>, a proposal for that release).
    Four-byte offsets would halve the reader's size and limit the input to 4 GiB, which would need an error of its own.

[^measured]: AMD Ryzen 9 7900 under WSL2, clang 20, `-O2`, one core, the best of 150 to 200 runs (40 for expat). Two runs agreed within about 4%. expat was Ubuntu's 2.6.1 without namespaces, quick-xml 0.43 without its own check for repeated attributes, and pugixml a build of its 2026-12-17 sources.
    On freedesktop.org.xml, 2.5 MB, the prototype read at 1.44 GB/s, quick-xml at 0.59, expat at 0.27 and pugixml at 2.02. On iso_639-3.xml, 1.0 MB, at 1.48, 0.83, 0.21 and 0.80. These two and Ubuntu's `vk.xml` 1.3.275 gave the shares of the checks.
    A vector search for the end of a name gained nothing and is left out.
    If they still exist, the prototype and its tests are in `/tmp/claude-1000/s/748794610763/scratchpad/plan-std-xml/p`: `xml.cove`, `x/scan.cove`, `x/stop.cove`. The plan does not depend on them.

[^expat]: 34,550 texts from six samples. The differences were 83 in the version number of the declaration, where expat accepts `version="1a0"`; 186 in the characters of a public identifier; and 2,142 inside the `[ … ]` of a DOCTYPE. The first two and the last are why the test leaves out declarations and DOCTYPEs.


---

## Implementation Notes

- **The target against expat holds, the one against quick-xml does not.** Reading everything, `std::xml` is 5.5, 5.1 and 4.5 times as fast as expat on `vk.xml`, `gl.xml` and `records`, and 1.6 to 1.7 times as fast as quick-xml, where 2 was wanted. It is no slower than the prototype on the same files. quick-xml is 1.4 times as fast as in the plan's figures, in `bench/compare`'s release build with whole-program optimization. As the plan says for this case, the figures are in `.agents/ssot/xml.md`.
- **`docs/performance/results.md` is unchanged.** The full `make bench-compare` and the full `make test` are the coordinator's, as this run's rules say. The rationale page and `.agents/ssot/xml.md` hold the XML rows, measured by the XML benchmarks of `bench/compare` alone, with the default flags.
- **`std::json` after the move:** by best times, none of 16 works is more than 2% slower, with the default placement of code or aligned functions, and some are up to 4% faster.
- **The W3C suite** gave the prototype's counts, less the catalogs for XML 1.1: 867 accepted and 90 refused of `valid` and `invalid`, 611 rejected and 384 accepted of `not-wf`, 22 of namespaces, 27 of `error`. No file was wrong.
- **The size.** `lib/` grows by 1,073 lines of code net, of 1,260 allowed, and 2,985 in all, of 4,050 allowed.
- **`std::csv` uses the shared test of a word too,** in a commit of its own. Its `specials` was the same trick as `_stops`, so XML would have made a third copy.
- **`std::json::tree`'s first estimate of nodes** was measured with one node per 16, 12 and 8 bytes of text, as the coordinator asked. It stays at 16. When freed memory stays in the process, the three are within 5%. With `malloc`'s defaults the others gain or lose up to a factor of 2.7, by the size of the text. The figures are in `.agents/ssot/json.md`.
- **Steps 5 and 6 are one commit.** The table of cases runs through `next()`, `attribute()`, `child()` and `skip()`, so half a reader could not pass it.
- **Two faults of the prototype are fixed.**
    - The fast path of the end tag compared all bytes up to the `>` with the start tag. So `<a b='1'></a b='1'>` was well-formed. It now compares only bytes of names, and `xml/cases.cove` has the row.
    - `is`, `text` and `append_to` decoded a `&` in a comment, an instruction and a DOCTYPE. The test `comments_and_instructions_hold_no_references` covers it.
- **Small choices that the plan left open:**
    - `</a>` after the root is `INVALID_SYNTAX` at the `/`, as before it.
    - A `<?xml` that the text's end cuts off is `UNEXPECTED_END`.
    - The value of `encoding` must be a name of the declaration's grammar, so `encoding="1a"` is `INVALID_SYNTAX` and not `INVALID_ENCODING`.
    - `take_text()` with no element open is `WRONG_TYPE` at the place of the reader.
    - `raw` of a DOCTYPE and of an instruction has `escaped` set for a carriage return, as a comment has.
    - `write_text("")` writes nothing, so the element is still written as `<a/>`.
    - An element inside one with text gets no line breaks either, at any depth. The bit of the element around it is copied.
    - `end_element()` with none open does nothing without asserts, and `finish()` then has nothing to report.
- **What the audit found,** both in the XML declaration, with rows in `xml/cases.cove` that failed before:
    - `<?xmlé?>` was taken for a declaration and refused. The target is now read by `scan::name_end`, which every other name goes through.
    - An error in a declaration could hide an earlier wrong byte. The rule is that the first error in the text is kept. `_start` now finds the first wrong byte before it reads the declaration, and gives `_declaration` only the text before it. So nothing reads a byte that is not checked, and a forbidden character in the version is reported at its own place, as anywhere else.
- **The benchmark's judge.** `expat_accepts` in `cxx/xml.cpp` serves the test that compares the reader with expat. It adds a sample with names and text outside ASCII to the plan's.
- **The tests found two faults in themselves,** none in the reader: a trigraph in a case, and a buffer without room for the terminator.
- **Not done by hand:** the hover on `Reader` in VS Code. The API reference, which shows the same text, was read instead.
