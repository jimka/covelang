# XML

**Why.** Many formats are XML underneath: feeds, office documents, SVG, property lists, the descriptions of protocols
and interfaces. A program seldom wants a whole such document. It wants some elements of it. So `std::xml` has a `Reader`
that steps through the text without memory, and a `Writer`. [The guide](../std/xml.md) shows both.

**A step gives a kind.** `r.next()` returns only what it read, and the reader's fields hold the name and the text, as in
[JSON](json.md). The first error is kept until `finish()`, for the same reason too.

**A loop over children names its level.** `child(1)` gives the next element directly inside the element at level 1. It
passes texts, comments and everything deeper. A document grows new elements over time, and a program that does not know
them must not trip over them. The level also lets a program leave an inner loop at any time. The loop around it asks for
its own level, and the reader first reads what is left of the deeper elements.

**Attributes are read on request, and always checked.** A tag may have many, and a program wants one or two. So they are
no list in memory. The program asks for one after another. What it leaves, the next step reads and checks. So most
tags are read once, and a repeated attribute is found whether or not the program looked.

**Repeated attributes are found without memory.** The reader keeps 256 bits for each tag. The hash of a name picks one.
A name whose bit is new cannot be a repeat, so nothing more is done. For the others the reader looks through the tag
from its start. A tag may have 256 attributes at most, which bounds the time that a hostile one can take.

**A document type is stepped over.** Its entities are how XML documents attack programs. One can expand to gigabytes,
and one can name a file that the document then contains. The reader reads none of them. Refusing such a document would
be simpler, but property lists, much SVG and all XHTML start with a harmless `<!DOCTYPE …>`. So the reader reports it as
a step. A program that wants none can refuse it, and one that depends on declared entities gets an error at the first.
What it does not learn is that a declaration gave an attribute a default value. The guide says so.

**A CDATA section is text.** `<![CDATA[a < b]]>` and `a &lt; b` mean the same. If the section had a kind of its own, a
program that tests only for `TEXT` would lose its content and not notice. The field `cdata` tells them apart for the few
that care.

**Text is decoded on request.** `raw` is a view of the document. XML says that programs see `\n` for each line ending,
and a space for a tab inside a value. So decoding covers more than references, and `escaped` tells whether a text holds
something to change. Most do not, and then `text()` costs nothing.

**Every character is checked at the start.** XML forbids most control characters. The reader tests the whole text for
them, 16 bytes at a time, before its first step. The steps then need no such test. With the test for valid UTF-8 this
takes 8 to 20% of the time, and a program that got past `over` has a text without surprises.

**The namespace is asked for.** Most programs read one format, with names they know, and compare `name`. For the others
`in_namespace(uri)` looks for the declaration in the start tags of the open elements. The reader has their places
anyway, so this needs no memory, and nobody pays for it who does not ask.

**The end tag has its own error.** `</b>` after `<a>` is the commonest mistake in XML. `MISMATCHED_TAG` says what is
wrong, where `INVALID_SYNTAX` would send a person looking for a stray character.

**The writer escapes.** Output that is put together with `printf` fails on the first name with a `&`. The writer escapes
each value and text for its place, and refuses what XML cannot hold at all. It keeps the names of the open elements, so
an end tag cannot be misspelled.

**Cost.** These times are from `bench/compare` on 2027-01-01, on a Ryzen 9 7900, with clang 20 and no target flags.
`vk.xml` and `gl.xml`, 2.8 MB each, describe Vulkan and OpenGL. `records` is 4 MB of generated elements with prose.
expat is a C library that also gives steps, and quick-xml the usual crate of Rust. pugixml is a C++ library that builds
a tree. It checks less: it accepts a repeated attribute, a second root and forbidden characters.

| GB/s | `vk.xml` | `gl.xml` | `records` |
| --- | --- | --- | --- |
| `std::xml`, elements, attributes and text | 1.49 | 1.34 | 1.20 |
| quick-xml, the same | 0.98 | 0.86 | 0.71 |
| expat, the same | 0.28 | 0.27 | 0.27 |
| pugixml, a tree | 1.56 | 1.50 | 1.39 |
| `std::xml`, attributes not asked for | 1.56 | 1.43 | 1.24 |
| quick-xml, attributes not looked at | 1.44 | 1.15 | 0.87 |

- Searching for the end of a text or value 16 bytes at a time makes most of the difference. The search is shared with
  `std::json`, in `std::text::scan`.
- Nothing is copied or allocated for a step.
- quick-xml runs without its check for repeated attributes here, and it does not check the characters of a name or text.

**Not chosen.**

- Binding expat: std's own reader is several times as fast, checks the same rules outside a document type, and needs
  no library where a program is built.
- Reading the document type. It is a language of its own, and nearly all of XML's dangers lie in it. A program that
  needs it can bind libxml2.
- A tree. It would be a module of its own, over the same scanning code, and can come later.
- Handlers that the reader calls. A loop over steps keeps the program's state in its own variables.
- An error for a prefix without a declaration. The reader would have to look up every name of every document.
- Looking up one attribute by its name. A loop reads each once, and a lookup per name would read the tag again and
  again.
- `take_int()` and its like. XML has no numbers, so `fmt::parse_int(text)` says what happens.
