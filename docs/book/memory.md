# Memory

A function's variables are gone when it ends. So how can a function read a text and hand it back? The text needs memory that lasts longer. This program asks for a name in a function of its own:

```cove
// greeting.cove
import std::error { Error };
import std::io;
import std::string { Str, String };
import std::text::ascii;

(String, Error) ask(Str question) {
    char buffer[200];

    io::write_line(question);
    Str line, Error e = stdin.read_line(buffer);

    if (e.failed()) {
        return (String){}, e;
    }

    return String::from(ascii::trim(line));
}

int main() {
    String name, Error e = ask("What is your name?");

    if (e.failed()) {
        stderr.printf("No name: %s\n", e.message());

        return 1;
    }

    io::printf("Hello, %s!\n", name);
    name.free();

    return 0;
}
```

```console
$ echo Ada | cove run greeting.cove
What is your name?
Hello, Ada!
```

## Why a view won't do

`read_line` puts the typed text in `buffer`, and `line` is a view of it. But `buffer` is a variable of `ask`. When `ask` ends, its memory is used again for something else.

If `ask` returned `line`, `main` would get a view of whatever is there by then. Cove doesn't warn about that. So `ask` has to return a copy, in memory that stays.

## The stack and the heap

Two kinds of memory matter here:

- The **stack** holds the variables of functions. A call puts its variables on top, and they are taken off when the function ends. You never have to clean up, but nothing there outlives its function.
- The **heap** is memory that a program asks for while it runs. It stays until the program gives it back, even when the function that asked has ended.

A `String` is a text that **owns** its bytes: they are in memory of its own. `String::from(…)` asks for that memory and copies a text into it.

Suppose you type a long name. (A short one needs no heap, as the end of this chapter explains.) After `ask` has returned, memory looks like this:

```text
stack                              heap
main
  name   address, length   --->    "Augusta Ada King, Countess of Lovelace"
ask      (gone, with its buffer)
```

`name` itself is a small struct on the stack.

## Returning two results

Your own functions can have two results, as `read_line` does. `(String, Error)` in front of `ask` gives their types, in parentheses. `return (String){}, e;` returns both: an empty `String` and the error.

`String::from` can fail too, as there may be no memory left. It has the same two results, so `return String::from(…);` hands both on.

## Giving it back

`name.free();` gives the memory back. The rule:

**Whoever owns the memory frees it, once, after the last use.**

`ask` made the text, but returning it made `main` the owner. If `ask` fails, `name` is empty and there is nothing to free.

The owner is something that you decide and remember. Cove doesn't keep track of it.

You can break the rule in three ways, and Cove warns about none of them:

- **You never free it.** That is a **leak**. The program uses more and more memory, until it ends and the system takes everything back.
- **You use it after you freed it.** By then, the memory may hold something else.
- **You free it through two variables.** That stops the program or damages its memory.

Two variables lead to one text after `String other = name;`, as that copies only the small struct. Then only one of them may free it. If you want a second text, write `String::from(name)`.

## Using a String

`%s` prints a `String` as it prints a `Str`. `name.as_str()` gives a `Str`, a view of the text. `name.data()` gives a pointer to its bytes, for a C function that wants one: a `String` keeps the zero byte at its end that C looks for.

Mind the parentheses. `len` and `data` are fields of a `Str`, so you write `line.len`. A `String` has methods with those names, so you write `name.len()`.

## What happens underneath

A text of up to 22 bytes, such as "Ada", fits inside the struct itself and uses no heap. That is faster, and a copy made with `=` then has its own bytes. Follow the rule all the same, as you rarely know how long a text will be.

## Exercises

1. Call `ask` for a second question, and free both texts. Give the second `Error` a name of its own. What has to happen to the first text if the second question fails?
2. Let `ask` return "stranger" when the answer is empty.

[std::string](../std/string.md) has the details of `String`, and [Return values](../spec/6-return-values.md) the exact rules for two results.

Next: [Cleaning up with defer](cleaning-up.md)
