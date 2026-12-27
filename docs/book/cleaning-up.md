# Cleaning up with defer

A function can end in several places, and must free its memory at each of them. `defer` lets you write that once. This program asks two questions, and gives up if an answer is missing:

```cove
// postcard.cove
import std::error { Error };
import std::io;
import std::string { Str, String };
import std::text::ascii;

(String, Error) ask(Str question) {
    char buffer[200];

    io::write_line(question);
    Str line, Error e = stdin.read_line_slice(buffer);

    if (e.failed()) {
        return (String){}, e;
    }

    return String::from(ascii::trim(line));
}

int main() {
    String name, Error name_error = ask("Who is it for?");
    defer name.free();

    if (name_error.failed() || name.len() == 0) {
        io::write_line("No name, no postcard.");

        return 1;
    }

    String place, Error place_error = ask("Where are you?");
    defer place.free();

    if (place_error.failed() || place.len() == 0) {
        io::write_line("No place, no postcard.");

        return 1;
    }

    io::printf("Dear %s, greetings from %s!\n", name.data(), place.data());

    return 0;
}
```

```console
$ printf 'Grace\nParis\n' | cove run postcard.cove
Who is it for?
Where are you?
Dear Grace, greetings from Paris!
$ echo Grace | cove run postcard.cove
Who is it for?
Where are you?
No place, no postcard.
```

In the terminal, `printf 'Grace\nParis\n' |` types both answers for you, as `echo` does with one.

## Three ways out

`main` has three `return`s. Without `defer`, you would write `name.free();` before the first, and both `free()` calls before the other two. It is easy to forget one, and then the memory leaks, but only on some runs.

`defer name.free();` puts the statement off. It runs when the program leaves the braces that the `defer` stands in, whichever way it leaves: by `return`, `break` or `continue`, or by reaching the closing brace. Here those are the braces of `main`.

A `defer` does nothing until the program reaches it. At the first `return`, `place` doesn't exist yet, so only `name` is freed.

## More than one

If there are several, they run in the opposite order: the last one first. Here `place` is freed before `name`. That is what you want, since a thing made late may use a thing made before it.

In the body of a loop, a `defer` runs at the end of each round.

## Where to write it

Write the `defer` right after the line that got the memory. Then you can see at a glance that the text will be freed.

It even stands before the test of the error. If `ask` failed, `name` is empty, and freeing an empty `String` does nothing.

Two things to avoid:

- **Freeing by hand as well.** The `defer` has it covered.
- **Putting off the free of something that you return.** It would be freed at the `return`, and the caller would get a text that is gone. That is why `ask` has no `defer`: `main` owns the text.

## Exercises

1. Add a third question to the postcard, with its own `defer`.
2. Put `defer io::write_line("Goodbye.");` first in `main`. Where will the line come for each way out? Decide before you run it.

[Deferred statements](../spec/7-12-deferred-statements.md) has the exact rules.

Next: [Text that grows](text-that-grows.md)
