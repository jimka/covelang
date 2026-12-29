# Calling C

C is an older language than Cove, and your computer has thousands of functions written in it. A Cove program can call them like its own. This one prints the names that end in `.txt`, and leaves the work to `fnmatch`, from C's own library:

```cove
// pick.cove
import c "fnmatch.h";
import std::cli { Arg, Args };
import std::error { Error };
import std::io;
import std::string { Str, String };

// Whether a file name matches a pattern such as "*.txt".
(bool, Error) matches(Str name, const char *pattern) {
    String copy, Error e = String::from(name);
    defer copy.free();

    if (e.failed()) {
        return false, e;
    }

    return fnmatch(pattern, copy.data(), FNM_PERIOD) == 0, e;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    while (args.next(&arg)) {
        bool found, Error e = matches(arg.text, "*.txt");

        if (e.failed()) {
            stderr.printf("pick: %s\n", error::message(e));

            return 1;
        }

        if (found) {
            io::write_line(arg.text);
        }
    }

    return 0;
}
```

```console
$ cove run pick.cove notes.txt photo.jpg .old.txt list.txt
notes.txt
list.txt
```

## Finding out what it does

C has no modules. A C function is listed in a **header**, a file whose name ends in `.h`. `import c "fnmatch.h";` reads that file. After that, you call `fnmatch` by its plain name, without `::`.

Most C functions have a page in the system's manual. Install it with `sudo apt install manpages-dev`, and type `man 3 fnmatch`. The 3 stands for the part about functions. The page begins with the header, after `#include`, and this line:

```c
int fnmatch(const char *pattern, const char *string, int flags);
```

You can read it already: three parameters, and an `int` as the result. Further down, the page says that the result is 0 when the name matches, and another number when it doesn't.

## Texts for C

`const char *` is C's kind of text, the one that `%s` prints. It only points to the first byte, and the text goes on until a zero byte.

- **A text in quotes** has that byte, so `"*.txt"` can be passed as it is.
- **A `String`** has it too. `copy.data()` gives the pointer.
- **A `Str`** may lack it, as it can be a piece of a longer text. So `matches` copies `name` to a `String` first.

If you pass `name` itself, Cove's note says what to do:

```text
pick.cove:17:29: error: cannot convert 'struct Str' to 'const char *': a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)
   17 |     return fnmatch(pattern, name, FNM_PERIOD) == 0, e;
      |                             ^
pick.cove:17:29: note: a 'Str' may lack the zero byte that ends a string in C: copy it with std::string's 'String::from', which adds one, and use the copy's 'data()'
   17 |     return fnmatch(pattern, name, FNM_PERIOD) == 0, e;
      |                             ^
```

`name.data` would get past Cove. Then `fnmatch` reads on until it happens to find a zero byte.

## Names in capitals

`FNM_PERIOD` is a **macro**, here a named value from the header. It says that `*` must not match a dot at the beginning, so `.old.txt` is left out. Pass 0 for no such rule.

## What Cove can't check

Cove checks the number of arguments and their types. The rest is in the manual:

- A C function returns no `Error`. It has its own way to say that it failed, and Cove doesn't warn you if you drop the result.
- Some functions give you memory that you must free. The manual says how.

So look in `std` first. Much of it calls C for you, with an `Error` where one is due.

## Exercises

1. Take the pattern from the command line, as the first word. It is a `Str` then, so it needs a copy too. Put it in single quotes when you run the program, `'*.txt'`, or the terminal replaces it with the names of files.

[Calling C from Cove](../from-c/calling-c-from-cove.md) has the details, and [std::libc](../std/libc.md) lists the headers of C's own library.

Next: [A C library](a-c-library.md)
