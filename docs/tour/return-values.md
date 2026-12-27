# Return values

If a Cove function returns something, ignoring it is a warning:

```cove
int parse(const char *s);

parse("42");             // warning: result of parse() is unused
int n = parse("42");     // fine
(void)parse("42");       // fine: discarded on purpose
```

This catches dropped error codes, the most common silent bug in C. Mark functions whose result is optional with `[[discardable]]`, as `Vec2::scale` did in [Structs and methods](structs-and-methods.md). Functions from C headers are exempt, so `memcpy` stays quiet. Build with `-Werror` to make the warning an error.

## Returning several values

A function can return several values instead of filling in an out-parameter. List the types in parentheses, and separate the values with commas in `return`:

```cove
// digits.cove
import std::io;

struct Error {
    int code;
}

(int, Error) parse_digit(char c) {
    if (c < '0' || c > '9') {
        return 0, (Error){ 1 };
    }

    return c - '0', (Error){ 0 };
}

int main() {
    int n, Error err = parse_digit('7');     // declares n and err
    io::printf("%d %d\n", n, err.code);

    n, err = parse_digit('x');               // assigns both
    io::printf("%d %d\n", n, err.code);

    _, Error last = parse_digit('3');        // _ skips a value
    io::printf("%d\n", last.code);

    return 0;
}
```

This prints `7 0`, `0 1` and `0`. Each element of the declaration is a type and a name, like a declaration of its own. A `_` may keep its type, as in `int d, Error _ = parse_digit('5');`: the value is still converted to `Error`, then dropped, and no name is declared. Under the hood each such function returns a small struct, so there is no allocation. A call that returns several values must be taken apart like this, returned with `return parse_digit(c);` from a function with the same types, or called as a statement, where ignoring it warns as usual.

The standard library's error type works this way, an `Error` of a code and a domain: `int port, Error e = parse_port(text);`, then `e.failed()`. [std::error](../std/error.md) has the details.

## Cleaning up with defer

`defer` puts the cleanup next to what it cleans up, and it runs however the block is left. Several run in reverse order, and the value of a `return` is taken first, before they run.

```cove
// lines.cove
import std::io;

/**
 * Counts the lines of a file.
 *
 * Parameters:
 * - `path`: the file's path.
 *
 * Returns:
 * - `int`: the number of lines, or -1 when the file cannot be opened or read.
 */
int count_lines(io::Str path) {
    io::File *file, io::Error e = io::open_file(path, io::READ);

    if (e.failed()) {
        return -1;
    }

    defer (void)file.close();            // runs at each return below

    char line[256];
    int count = 0;

    while (true) {
        io::Str got, io::Error error = file.read_line(line, sizeof line);

        if (error.failed()) {
            return -1;
        }

        if (got.len == 0) {
            return count;
        }

        count++;
    }
}

int main() {
    return count_lines("lines.cove") < 0;
}
```

The rules for jumps and names are in [spec 7.12](../spec/7-12-deferred-statements.md).

Next: [Working with C](working-with-c.md)
