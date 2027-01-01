# std::xml

[The standard library](README.md)

`std::xml` reads and writes XML 1.0. `Reader` steps through a text and allocates no memory, and `Writer` writes into a
[`string::Builder`](string.md#builder). There is no tree: a program picks out what it wants as the reader passes it.

This program reads the ports of a list of servers:

```cove
// servers.cove
import std::fmt;
import std::io;
import std::mem::arena { Arena };
import std::xml { Reader };

/** Prints the name and port of each server. Returns false, after a report, when the text is not well-formed. */
static bool print_servers(xml::Str text, Arena *arena) {
    Reader r = Reader::over(text);
    r.child(0);    // the root, <servers>

    while (r.child(1)) {    // each element in the root
        xml::Str name = "";
        int port = 80;

        while (r.attribute()) {
            name = r.name == "name" ? r.text(arena) : name;
        }

        while (r.child(2)) {    // each element in this server
            if (r.name == "port") {
                port, _ = fmt::parse_int(r.take_text(arena));
            }
        }

        io::printf("%.*s: %d\n", (int)name.len, name.data, port);
    }

    xml::Error e = r.finish();

    if (e.failed()) {
        size_t line, size_t column = text.line_and_column(r.offset());
        io::printf("line %zu, column %zu: %s\n", line, column, e.message());
    }

    return !e.failed();
}

int main() {
    Arena arena, xml::Error e = Arena::reserve(1 << 20);    // 1 MiB of addresses, used only for references

    if (e.failed()) {
        return 1;
    }

    defer arena.release();

    bool whole = print_servers(
        "<servers>\n"
        "  <server name='R&amp;D'><host>rd.example.org</host><port>8080</port></server>\n"
        "  <server name='mail'/>\n"
        "</servers>\n",
        &arena);
    bool broken = print_servers("<servers>\n  <server name='web'></serve>\n</servers>\n", &arena);

    return !whole || broken;    // the second text is wrong on purpose
}
```

It prints:

```console
R&D: 8080
mail: 80
web: 80
line 2, column 24: an end tag that does not match its start tag
```

The third line shows how a reader fails. It keeps its first error, and every later step then says that there is nothing
more. So the loops end by themselves, and **the program must call `finish()`**. Without that call it cannot tell a
broken document from a short one. A program that must not act on half a document collects what it reads, and uses it
after `finish()`.

The text must outlive the reader, and every view that the reader gives points into it. To read a file, take its text
from [`fs::read_file`](fs.md) first.

## Steps

`child()` serves a program that knows the names it looks for. `next()` gives every step of the document. It returns the
kind of what it read, and the reader's fields hold the rest until the next step:

| Kind | In the text | `name` | `raw` |
| --- | --- | --- | --- |
| `ELEMENT` | `<a …>` | the element's name | empty |
| `ELEMENT_END` | `</a>`, and after `<a/>` too | the element's name | empty |
| `TEXT` | `text`, `<![CDATA[text]]>` | empty | the text |
| `COMMENT` | `<!--text-->` | empty | the text |
| `INSTRUCTION` | `<?target text?>` | the target | the text |
| `DOCTYPE` | `<!DOCTYPE root …>` | the root's name | from the root's name to before the `>` |
| `END` | the end, or an error | empty | empty |

This program counts the elements of a document and the bytes of its text:

```cove
// count.cove
import std::io;
import std::xml { Kind, Reader };

int main() {
    Reader r = Reader::over("<p>One <em>short</em> line.<br/></p>");
    size_t elements = 0;
    size_t bytes = 0;

    for (Kind k = r.next(); k != xml::END; k = r.next()) {
        elements += k == xml::ELEMENT;
        bytes += r.raw.len;    // empty for all but the texts
    }

    if (r.finish().failed()) {
        return 1;
    }

    io::printf("%zu elements, %zu bytes of text\n", elements, bytes);

    return 0;
}
```

It prints:

```console
3 elements, 15 bytes of text
```

- `<a/>` gives an `ELEMENT` and an `ELEMENT_END`, as `<a></a>` does.
- A CDATA section is a `TEXT`. The field `cdata` tells it from other text.
- Text that is only spaces is reported inside the root. XML does not say which spaces matter, so the program decides.
- The XML declaration, `<?xml version="1.0"?>`, is checked and not reported.

## Attributes

After an `ELEMENT`, each call of `attribute()` reads one attribute of the tag. `name` and `raw` then hold its name and
value. When it gives false, the fields describe the element again.

A program may leave that loop, or never start it. The next step reads the attributes that are left and checks them.

A name holds no references, so `r.name == "port"` is exact. A value may hold some, so compare it with `r.is("R&D")`,
and decode it with `r.text(&arena)` or `r.append_to(&builder)`.

## Levels

`depth` is the number of open elements. The root is at level 1, its children at level 2. `child(level)` reads on to the
next element directly inside the open element at `level`, and passes everything else. It gives false when that element
ends. So `child(0)` finds the root, and `child(1)` its children.

The level lets a program leave a loop at any time:

```cove
while (r.child(1)) {
    while (r.child(2)) {
        if (r.name == "port") {
            port, _ = fmt::parse_int(r.take_text(&arena));
            break;    // the next child(1) passes the rest of this server
        }
    }
}
```

A function that gets a reader inside an element keeps the level first:

```cove
static void read_server(Reader *r, Server *server) {
    size_t level = r.depth;    // of the element just found

    while (r.child(level)) {
        // …
    }
}
```

Do not write `r.child(r.depth)`: the depth changes with each step.

## Text

A text may come in pieces. `<a>x<!-- note -->y</a>` has two, and a CDATA section is a piece of its own.
`take_text(&arena)` reads the rest of the innermost open element and joins them. It gives a view of the input when there
is one piece without references. An element inside is an error, `WRONG_TYPE`, since the program expected only text.

`skip()` reads the rest of the innermost open element, checks it, and gives the whole element from its `<` to its last
`>`. A program can keep that text, or hand it to `Writer::write_raw`.

A text with references is decoded into the arena. One that is full ends the program, as every `Arena::alloc` does. An
arena with room for twice the bytes of the document is always enough. `append_to` needs none.

A number is a text too. Read it with [`fmt::parse_int`](fmt.md) and its like.

`raw` is the text as it stands in the document. `is`, `text`, `append_to` and `take_text` decode it:

| In the document | In text | In an attribute's value |
| --- | --- | --- |
| `&lt;` `&gt;` `&amp;` `&quot;` `&apos;` | `<` `>` `&` `"` `'` | the same |
| `&#65;` or `&#x41;` | the character with that number | the same |
| CR LF, or CR alone | LF | a space |
| LF or a tab | itself | a space |

In a CDATA section, a comment and an instruction only line endings change. A `&` there is itself.

## Namespaces

The names of a document may have prefixes, as in `<svg:rect>`. The author chooses the prefix, and an `xmlns` attribute
says what it stands for. A program that reads its own files compares `name` and is done. One that reads files with
prefixes of others' choice asks for both parts:

```cove
if (r.local_name() == "entry" && r.in_namespace("http://www.w3.org/2005/Atom")) {
    // <entry> below <feed xmlns="…">, or <atom:entry> below <x xmlns:atom="…">
}
```

`in_namespace(uri)` looks for the declaration in the start tags of the open elements, from the innermost out. It costs
nothing when it is not called.

| Name | Its namespace |
| --- | --- |
| `a`, an element | that of the nearest `xmlns="…"`, or none, which `in_namespace("")` tells |
| `a`, an attribute | none |
| `p:a` | that of the nearest `xmlns:p="…"`; without one, `in_namespace` is false for every `uri` |

The reader does not report a prefix without a declaration as an error.

## Errors and places

The codes are [std::error](error.md)'s, in the domain `STD`. `r.offset()` is the place, a byte index, which
`Str::line_and_column` turns into a line and a column.

| Code | When | The place |
| --- | --- | --- |
| `INVALID_ENCODING` | the text is not UTF-8, or declares another encoding | the byte, or the encoding's name |
| `INVALID_SYNTAX` | a byte that the grammar does not allow there | that byte |
| `INVALID_ESCAPE` | a wrong or unknown reference, such as `&nbsp;` | its `&` |
| `MISMATCHED_TAG` | an end tag with another name than its start tag | the end tag's name |
| `DUPLICATE_KEY` | an attribute that the tag already has | the second one |
| `TOO_MANY` | more than `xml::MAX_ATTRIBUTES` in a tag, which is 256 | the attribute |
| `TOO_DEEP` | more than `xml::MAX_DEPTH` levels, which is 256 | the start tag |
| `WRONG_TYPE` | an element where `take_text()` wants only text | its `<` |
| `UNEXPECTED_END` | the text ends too early | the end |

The two limits keep a hostile document from taking much time or memory. A tag full of attributes is still slow to read:
one with 250 takes about 40 times as long for each byte as one with a few.

## What is checked

The reader finds these mistakes, wherever they stand:

- a tag that is not closed, closed twice or closed in the wrong order;
- a name with a character that names do not have, such as `<1st>`;
- an attribute without quotes, without a value, or there twice;
- `<` in a value, `&` that starts no reference, and `]]>` in text;
- `--` inside a comment;
- a second root, or text outside the root;
- a character that XML forbids, such as `\x01`, and bytes that are not UTF-8.

It does not find these:

- **Mistakes in the declarations of a `<!DOCTYPE …>`,** which it steps over (next section), and in the characters of its
  public identifier.
- **A document that does not fit its DTD or schema.** The program checks what it needs.
- **A prefix without a declaration,** or another wrong use of namespaces.
- **The rules of XML 1.1,** where they differ. A document that says `version="1.1"` is read by the rules of 1.0.

## The document type

Some documents start with a document type declaration, such as `<!DOCTYPE plist PUBLIC …>`. The reader reports it as a
step, reads nothing in it, and loads no file or address that it names. That closes the ways in which XML documents have
attacked programs: entities that expand to gigabytes, and entities that name a file.

It has two consequences:

- **A declared entity is unknown.** `&company;` is `INVALID_ESCAPE`, whatever the declaration says.
- **A declared default value of an attribute is not seen.** A document type may say that `<a>` without `lang` means
  `lang="en"`. The reader gives only the attributes that are written. Linux's list of file types, `freedesktop.org.xml`,
  is such a document: it declares that `weight` is 50 where a `<glob>` has none.

A program that wants no such document at all tests for the step, which comes before the root:

```cove
for (Kind k = r.next(); k != xml::END && k != xml::ELEMENT; k = r.next()) {
    if (k == xml::DOCTYPE) {
        return false;
    }
}
```

## Encodings

`Reader::over(text)` takes UTF-8, with or without a byte order mark. Another encoding, by its mark or its declaration,
is `INVALID_ENCODING`.

A program that has to read an old file in ISO-8859-1 converts it to UTF-8 first. The declaration in the text then still
names the old encoding. `Reader::over_utf8` ignores it:

```cove
Reader r = Reader::over_utf8(converted);    // a utf8::Utf8
```

## Writing

`Writer` appends to a builder that the program keeps. It escapes values and texts, and puts each element on a line of
its own when it gets an `indent`:

```cove
// write.cove
import std::io;
import std::string { Builder };
import std::xml { Writer };

int main() {
    Builder text = {};
    defer text.free();
    Writer w = Writer::over(&text, .indent = 2);

    w.begin_element("servers");
    w.begin_element("server");
    w.attribute("name", "R&D");
    w.begin_element("port");
    w.write_text("8080");
    w.end_element();
    w.end_element();
    w.end_element();

    if (w.finish().failed()) {
        return 1;
    }

    io::printf("%.*s\n", (int)text.len(), text.as_str().data);

    return 0;
}
```

It prints:

```console
<servers>
  <server name="R&amp;D">
    <port>8080</port>
  </server>
</servers>
```

- An element without content is written `<a/>`.
- Inside an element that has text, no line breaks are added, since they would change the text.
- `end_element()` writes the name that `begin_element()` got. That text must live until then.
- `write_raw(xml)` writes a text as it is: a declaration, a comment, a CDATA section, or an element from `skip()`.

The calls return nothing. `finish()` gives the first error:

| Mistake | Result |
| --- | --- |
| a name that XML does not allow, such as `"first name"` | `INVALID_SYNTAX` |
| a text with a character that XML cannot hold, such as `\x01` | `INVALID_SYNTAX` |
| a text that is not UTF-8 | `INVALID_ENCODING` |
| more than `xml::MAX_DEPTH` levels | `TOO_DEEP` |
| an attribute after content, or text outside the root | an `assert` in debug builds, else `INVALID_SYNTAX` |
| a second root, or none from `begin_element()` | an `assert` in debug builds, else `INVALID_SYNTAX` |
| an element that is not ended, or an end without one | an `assert` in debug builds, else `INVALID_SYNTAX` |
| a name or text that lies in the builder's own memory | an `assert` in debug builds, else `EINVAL` in `error::ERRNO` |
| the same attribute twice in a tag | not found |

## What is left out

- **A tree.** The reader's levels serve most programs. A tree may come later as a module of its own.
- **Entities, default values and validation by a DTD.** Use a C library such as libxml2 for documents that need them.
- **XPath, XSLT and schemas.**
- **HTML.** It is not XML, and most pages are not well-formed as XML.
- **A document in pieces.** The whole text must be in memory.
- **Other encodings than UTF-8.**
