# Input, output and text

These parts of the standard library read and write files, handle text and read the command line.

- **Cove-shaped I/O:** `import std::io;` gives files and the standard streams with readable names, `io::File` and methods on it, and the modes of `io::open_file` as an enum, so a typo in a mode is a compile error. Its own functions and types are `io::name`, and [its reference](../std/io.md) lists them and the `stdio.h` names it passes on:

```cove
// notes.cove
import std::io;

int main() {
    io::File *file, io::Error e = io::open_file("notes.txt", io::WRITE_NEW);    // fails if notes.txt exists

    if (e.failed()) {
        return 1;
    }

    file.printf("%d %d\n", 1, 2);        // fprintf, through vfprintf
    io::write_line("done");              // fwrite of 4 bytes, then fputc of the newline
    stdout.write("bye\n");               // fwrite to the standard output

    return file.close().failed();
}
```

Each function that can fail returns its values, then an `io::Error` ([std::error](../std/error.md)'s `Error`), tested with `e.failed()`. End of file stays C's `EOF`, an empty line or a short count and is not an error. The writes may be called as statements, dropping their `Error`. Text is a `Str` (below), so a literal is written with its length known; a C string `p` is written as `io::write(string::view(p))`, and `file.read_line(buffer)` returns the line as an `io::Str`. A path is a `Str` too: `"notes.txt"` converts, and a C string is passed as `argv[1].to_str()`. `import std::fs;` removes and renames files, with `fs::remove(path)` and `fs::rename(old_path, new_path)`. `fs::read_file(path)` reads a whole file into a `String`, and `std::path` splits and joins paths. `import std::os;` starts programs and waits for them, as `os::run(args)` does, and reads the environment with `os::env(name)`. `import std::net;` connects over TCP, as `net::TcpStream::connect(address)` does, and resolves host names with `net::resolve`. Many small writes go faster through `io::FileWriter`, which copies them into a buffer of yours and writes the stream when it fills, or at `flush()`.

- **Strings:** `import std::string;` gives `Str`, a view of bytes, and `String`, which owns them and is null-terminated; growth returns an `Error` of `std::error` when memory runs out, and `String::make(&alloc)` takes an allocator of `std::mem`. `std::text::utf8` and `std::text::ascii` work on `Str`. [The reference](../std/string.md) has the details. `text[0]` is a `Str`'s first byte and `text[1:4]` a view of three bytes, both checked in every build. A string literal becomes a `Str` wherever a `Str` is wanted, with its length counted at compile time: `Str key, Str value, bool found = line.cut("=");`, and in a comparison with a `Str`, `String` or `Utf8`, `line == "quit"`. Elsewhere it stays a C string ([spec 7.7](../spec/7-7-string-literals-as-str.md)); a C string becomes a view with `argv[1].to_str()`. Comparisons work between any two string types, `s < got`, by their bytes. A `String` or `Utf8` passes where a function takes a `Str`, `io::write_line(s)`, as its view; a function that only reads text takes a `Str`. To build text from many pieces, a `Builder` appends with nothing to check after each piece: it keeps its first failure, and you check `b.error()`, or the `Error` of `b.finish()`, which hands the text to a `String`, once at the end.

- **Numbers as text:** `import std::fmt;` gives `fmt::format_double(buf, x)`, which writes the shortest text that reads back as `x` into a `char buf[fmt::BUFFER_SIZE]`, null-terminated, and returns its length: `0.30000000000000004` for `0.1 + 0.2`, `100` for `100.0`. `fmt::format_int` and `fmt::format_uint` write integers, and `s.append_double(x)` and its siblings append to a `String`. On a `Builder`, `b.append_int(n)` appends a number and `b.printf("%s:%d\n", path, line)` a formatted line, reading the common conversions itself and leaving the rest to `vsnprintf`. `double x, fmt::Error e = fmt::parse_double(text);` reads a `Str` back, correctly rounded, and `fmt::parse_int(text)` an integer, in base 10 unless you pass another. [The reference](../std/fmt.md) has the details.
- **Bytes as text:** `import std::encoding;` writes bytes as hexadecimal, base64 or URL text and reads them back. `size_t n = encoding::to_hex(data, out);` writes into a buffer of yours, and `b.append_url("a b", encoding::URL_COMPONENT)` appends `a%20b` to a `Builder`. Reading returns an `Error` for a damaged text. [The guide](../std/encoding.md) has the details.
- **JSON:** `import std::json;` gives `json::Reader`, which steps through a text and allocates nothing, and `json::Writer`. The loop reads the keys it knows, and every other value is skipped. Errors are kept until `finish()`:

```cove
json::Reader r = json::Reader::over(text);
int64_t port = 80;
size_t top = r.enter_object();

while (r.key(top)) {
    if (r.is("port")) {
        port = r.take_int();
    }
}

json::Error e = r.finish();
```

`Document::parse(text)` of `std::json::tree` holds the whole document instead: `doc.root()?.get("server")?.get("port")`. [The guide](../std/json.md) says which to choose.

- **CSV:** `import std::csv;` gives `csv::Reader`, which reads a row at a time into an array of yours, and `csv::Writer`. Errors are kept until `finish()` here too:

```cove
csv::Field fields[16];
csv::Reader r = csv::Reader::over(text, fields);
r.next_row();    // the header
size_t price = r.column("price");
double total = 0;

while (r.next_row()) {
    total += r.double_at(price);
}

csv::Error e = r.finish();
```

`csv::Reader::from(file, buffer, fields)` reads a file of any size through a buffer. [The guide](../std/csv.md) has the details.

- **TOML:** `import std::toml { Document, Value };` reads a configuration into a tree. Each value knows its place in the text, for a message with the line:

```cove
Document doc, toml::Error e = Document::parse(text);
defer doc.free();

const Value *port = doc.root()?.find("server.port");    // null when it is missing, or when parse failed
```

`port.as_int()` gives the number, then an `Error` when it is of another type ([std::toml](../std/toml.md)).

- **INI:** `import std::ini;` gives `ini::Reader`, which steps through the entries of an INI file without memory:

```cove
ini::Reader r = ini::Reader::over(text);

while (r.next() != ini::END) {
    if (r.section == "server" && r.name == "port") {
        port = r.uint_value();
    }
}

ini::Error e = r.finish();
```

[The guide](../std/ini.md) shows the dialects that it reads.

- **XML:** `import std::xml;` gives `xml::Reader`, which steps through a text without memory, and `xml::Writer`. `child(level)` finds the next element inside the open element at that level:

```cove
xml::Reader r = xml::Reader::over(text);
r.child(0);    // the root

while (r.child(1)) {
    if (r.name == "title") {
        title = r.take_text(&arena);
    }
}

xml::Error e = r.finish();
```

[The guide](../std/xml.md) shows attributes, every step of a document and namespaces.

- **Protocol Buffers:** `import std::protobuf;` gives `protobuf::Reader` and `protobuf::Writer` for the binary format, without a schema. The program names each field by its number and type:

```cove
protobuf::Reader r = protobuf::Reader::over(bytes);

while (r.field(0)) {
    if (r.number == 1) {    // int32 id = 1;
        id = r.take_int32();
    }
}

protobuf::Error e = r.finish();
```

[The guide](../std/protobuf.md) shows nested messages, repeated numbers and unknown fields. It also shows [generated messages](../std/protobuf.md#generated-messages), where each message of a `.proto` file is a struct with a `decode` and an `encode`. `protoc-gen-cove`, a plugin of `protoc`, [writes them](../std/protobuf.md#generating-a-module).

- **Command-line arguments:** `import std::cli { Args, Arg };` gives `Args`, a walk over `main`'s arguments: `Args args = Args::make(argc, argv); Arg arg; while (args.next(&arg))` gives each one, `arg.is_option` tells `-v` or `--release` from a file name, and `Str value, bool given = args.value();` takes an option's value. `std::cli::parser` reads a command line you declare instead: an array of items, such as `Item::option("-n --times", &times)`. Its `Parser` stores the values, words the messages and prints the help. [The reference](../std/cli.md) has the details.

Next: [Memory, containers and algorithms](memory-containers-and-algorithms.md)
