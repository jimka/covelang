# XML

`std::xml`'s `Reader` and `Writer`: written in Cove, from plan `std-xml` (2026-12-31). The convention shared with the other parsers is in [Parsers](parsers.md). The guide is `docs/std/xml.md`, the reasons `docs/rationale/xml.md`.

## Decisions

User decisions, 2026-12-31:

- A DOCTYPE is stepped over and reported as a step of its own. Nothing in it is loaded or expanded.
- The first version has a writer.
- `make bench-deps` may download pugixml, `vk.xml` and `gl.xml` at pinned versions. Nothing is vendored.

## Plan choices

Not the user's, and open to change:

- There is no tree in this version. It can come as `std::xml::tree`.
- `child(level)` is the only helper for nesting. The root is level 1, and `child(0)` finds it. The level is required, as for JSON.
- `ELEMENT` stops after the name. `attribute()` reads one attribute, and the next step reads and checks those that are left.
- A CDATA section is a `TEXT` with `cdata` set. Text that is only spaces is reported inside the root.
- All characters and UTF-8 are checked in `over`, before the first step. So an error there comes before any step, although it may stand late in the text. The declaration is read up to the first wrong byte, so the earlier of the two errors is kept.
- The XML declaration is checked and not reported. Any version `1.x` is read by the rules of 1.0, as the fifth edition says. An encoding other than UTF-8 and US-ASCII is `INVALID_ENCODING`, which `over_utf8` ignores.
- A repeated attribute is found by 256 bits per tag, and by reading the tag again when the bit is set. 64 and 128 bits slowed documents with six attributes per tag. `MAX_ATTRIBUTES` and `MAX_DEPTH` are 256.
- `in_namespace` reads the start tags of the open elements when it is called. An attribute `xmlns` or `xmlns:p` is treated as any other name, so it is not told that it is a declaration.
- `MISMATCHED_TAG` and `TOO_MANY` are codes of their own. A repeated attribute is `DUPLICATE_KEY`.
- `take_text()` with an element inside is `WRONG_TYPE`, and so it is with no element open.
- A call of the writer in a wrong order fails an `assert`, and without asserts the builder with `INVALID_SYNTAX`, the user's rule for all writers of 2027-01-01 ([Parsers](parsers.md)). `finish()` without a root from `begin_element` is one, also when `write_raw` wrote an element. `write_raw` outside the root is not, since a declaration, a comment or a document type may stand there. The check cost at most 4%, within the spread of the runs.
- The writer adds line breaks only in elements that have no text, nor stand in one that has. `write_raw` counts as text. `write_text("")` writes nothing. It does not find a repeated attribute.
- The writer keeps views of the names of the open elements, so a name must live until its element ends.

## Checked against the W3C's suite

`[[bench]] xml_test_suite` in `tests/std/source/xml_test.cove` compares the reader with the suite that `XML_TEST_SUITE` names, xmlts20130923, for the fifth edition of XML 1.0. It is not vendored: the licence of its largest part forbids passing on changed copies. The run of 2026-12-31:

| The suite says | Outcome |
| --- | --- |
| well-formed | 867 accepted; 90 refused, 81 for an entity that the document type declares and 9 in UTF-16 |
| not well-formed | 611 refused; 384 accepted, with the mistake inside the document type; 22 accepted, with a wrong use of prefixes |
| either | 27 |

No file came out wrong. For the prototype of the plan, whose counts are the same, expat found each of the 384 well-formed once the document type was cut out.

In `bench/compare`, the reader and expat agree on some 20,000 texts, each a sample with one byte removed, replaced or put in.

## Measured

`bench/compare` on 2026-12-31, Ryzen 9 7900, clang 20, default flags, three runs, the last on the final code. The figures are the other parser's time divided by std's, so above 1 std is faster. pugixml builds a tree and checks less.

| Work | vk.xml | gl.xml | records |
| --- | --- | --- | --- |
| everything, against expat (target 4) | 5.3 to 5.5 | 4.9 to 5.2 | 4.5 |
| everything, against quick-xml (target 2) | 1.6 | 1.7 | 1.7 |
| elements only, against quick-xml | 1.1 to 1.2 | 1.3 | 1.4 to 1.5 |
| everything, against pugixml | 0.94 to 0.99 | 0.93 to 0.94 | 0.86 to 0.87 |

- The target against quick-xml is missed. The plan's prototype is no faster on the same files. quick-xml is: `bench/compare` builds it with Cargo's release level and whole-program optimization, and it reads 0.94 GB/s of vk.xml there, where the plan measured 0.66.
- Reaching it would take dropping two checks, of which quick-xml makes neither here. Those of characters and UTF-8 take 8% of the time on gl.xml, 9% on vk.xml and 17% on records. Without the one for repeated attributes the prototype ran 13 to 21% faster.

`docs/performance/results.md` has no XML rows until the next full `make bench-compare`.

## Known gaps

- The default values that a document type gives to attributes are not seen, and nothing tells a program so but the `DOCTYPE` step.
- A tag full of attributes is slow: with 250 of them, a document reads at about 0.04 GB/s, a fifth of expat's speed.
- `make test` does not run the W3C's suite.
- There is no Neon file, and the speed is not measured on Arm hardware. The portable code is tested under QEMU.
- `write_raw("")` turns off the line breaks of its element, while `write_text("")` does nothing.
