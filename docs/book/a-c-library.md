# A C library

zlib is a C library that packs data so that it takes less room, mostly by not writing the same thing twice. It is at work inside `.zip` and `.png` files. It isn't part of C's own library, so install it first:

```sh
sudo apt install pkg-config zlib1g-dev
```

A package whose name ends in `-dev` brings the header, which you need to build a program. This one tells whether a file is worth packing:

```cove
// squeeze.cove
import c "zlib.h" pkg "zlib";
import std::cli { Arg, Args };
import std::error { Error };
import std::fs;
import std::io;
import std::list { List };
import std::string { Str, String };
import std::types { size_t, uint8_t };

// How many bytes a text takes when zlib has packed it.
(size_t, Error) packed_size(Str text) {
    size_t size = compressBound(text.len);
    List<uint8_t> room = {};
    defer room.free();
    Error e = room.resize(size, 0);

    if (e.failed()) {
        return 0, e;
    }

    int result = compress(room.data_mut(), &size, (const uint8_t *)text.data,
                          text.len);

    if (result != Z_OK) {
        return 0, error::from_std(error::OUT_OF_MEMORY);
    }

    return size, e;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    if (!args.next(&arg)) {
        stderr.write_line("usage: squeeze file");

        return 2;
    }

    String text, Error e = fs::read_file(arg.text);
    defer text.free();
    size_t size = 0;

    if (!e.failed()) {
        size, e = packed_size(text);
    }

    if (e.failed()) {
        stderr.printf("squeeze: %s\n", error::message(e));

        return 1;
    }

    io::write_line(size < text.len() ? "worth packing" : "leave it as it is");

    return 0;
}
```

```console
$ printf 'na na na na na na na na na na na na na na na\n' > song.txt
$ cove run squeeze.cove song.txt
worth packing
$ echo hello > note.txt
$ cove run squeeze.cove note.txt
leave it as it is
```

## Two halves

A C library comes in two halves. The header lists the functions, and another file holds their machine code. Putting that code into your program is called **linking**.

`pkg "zlib"` takes care of both. Cove asks `pkg-config`, a small program that knows where the installed libraries are. `pkg-config --list-all` shows their names.

Without `pkg "zlib"`, Cove still finds the header here, but not the code. First come long lines about an `undefined reference`. Then Cove says what is missing:

```text
squeeze.cove:2:1: note: 'zlib.h' declares 'compress', which nothing the program links defines; name its library on the import line, with 'link "x"' for '-lx' or 'pkg "x"' for a pkg-config package (spec 2.4)
    2 | import c "zlib.h";
      | ^
```

## A wrapper

`packed_size` is a **wrapper**, a Cove function around a C one. Only the wrapper knows C's rules. The rest of the program sees a `Str` and an `Error`.

This is what it does for zlib:

- **It brings the memory.** C functions often write into memory that you give them. `compressBound` says how many bytes the packed text needs at most. `room.resize(size, 0)` makes the list that long, filled with zeroes, and `room.data_mut()` is a pointer to its first byte.
- **It passes `&size`.** Before the call, `size` is the room there is. After it, `size` is the room that was used.
- **It changes the type of a pointer.** zlib works with bytes as numbers from 0 to 255. Cove's type for those is `uint8_t`. The cast `(const uint8_t *)text.data` leaves the text as it is, and only reads its bytes as such numbers.
- **It passes the length.** `compress` takes `text.len`, so this text needs no zero byte.
- **It turns the result into an `Error`.** `Z_OK` is zlib's code for success. There is always enough room here, so only one failure is left: zlib finds no memory for itself.

In a larger program, put the `import c` line and the wrappers in a module of their own. Then no other file has to know about C.

## Exercises

1. Print both sizes. On our machine, a text of 35149 bytes, `/usr/share/common-licenses/GPL-3`, packs into 12118. Other versions of zlib may differ.

[Packages](../build/projects.md#packages) covers libraries that `pkg-config` doesn't know, and [Calling C from Cove](../from-c/calling-c-from-cove.md) has the details.

Next: [Vectors](vectors.md)
