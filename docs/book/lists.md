# Lists

You don't always know beforehand how many values there will be. An array has a fixed length, but a **list** grows. This program adds up as many prices as you type, one on each line:

```cove
// prices.cove
import std::error { Error };
import std::fmt;
import std::io;
import std::list { List };
import std::slice { Slice };
import std::string { Str };
import std::text::ascii;
import std::types { int64_t, size_t };

int64_t sum(Slice<const int64_t> values) {
    int64_t total = 0;

    for (size_t i = 0; i < values.len; i++) {
        total += values[i];
    }

    return total;
}

int main() {
    List<int64_t> prices = {};
    defer prices.free();
    char buffer[64];

    while (true) {
        Str line, Error read_error = stdin.read_line_slice(buffer);

        if (read_error.failed() || line.len == 0) {
            break;
        }

        int64_t price, Error price_error = fmt::parse_int(ascii::trim(line));

        if (price_error.failed()) {
            io::write_line("Not a whole number, left out.");
            continue;
        }

        Error push_error = prices.push(price);

        if (push_error.failed()) {
            stderr.printf("Cannot add: %s\n", error::message(push_error));

            return 1;
        }
    }

    int64_t total = sum(prices[:]);
    io::printf("%zu prices, %lld in all\n", prices.len(), (long long)total);

    return 0;
}
```

```console
$ printf '120\n45\ncheap\n80\n' | cove run prices.cove
Not a whole number, left out.
3 prices, 245 in all
```

## Filling a list

`List<int64_t>` is a list of `int64_t`: the type of the values goes between `<` and `>`, as for a slice. `{}` makes it empty.

`prices.push(price)` adds a value at the end. A list keeps its values on the heap and gets more memory when it needs it. So `push` returns an `Error`, for the same reason as `append`.

`break` leaves the loop when the input ends. The list isn't freed yet, because the `defer` stands outside the loop's braces. It waits for the end of `main`.

## Using a list

| Write | What it does |
| --- | --- |
| `list.len()` | gives the number of values, a `size_t` |
| `list[i]` | is the value at position `i`, in the list itself and not a copy |
| `list[i] = 5;` | changes it |
| `list.remove(i)` | takes the value at `i` out, moves the later ones down, and returns it |
| `int64_t last, bool found = list.pop();` | takes the last value out; `found` is false if the list was empty |
| `list.clear()` | takes out all values |

Square brackets check the position, in the release build too. If you write `int64_t total = prices[3];` instead of the sum and type three prices, the program stops:

```text
prices.cove:49: index 3 is past the end of a List of length 3
```

`remove(i)` checks its position only in the debug build. In the release build, a wrong one can damage the program's memory, so test `i` first.

## Handing it to a function

A list has a method `len()`, like a `String`. A slice has a field `len`, like a `Str`. So `main` writes `prices.len()`, and `sum` writes `values.len`.

`prices[:]` is a slice of the whole list, and `prices[1:3]` a slice of a part. `sum` takes a slice, so the same function works for a list and for an array. An array turns into a slice by itself; a list needs the `[:]`.

A function that has to `push` takes a pointer to the list instead. If the pointer is called `p`, `p.push(5)` works, because the `.` follows the pointer for you. Square brackets don't. Write `(*p)[0]` for the first value: `*p` is the list, and `[0]` its first value. `p[0]` alone means the whole list.

## What to watch for

**Growing can move the values,** as it can move a text. A slice of the list, or a pointer to one of its values, then leads to memory that is freed. Cove doesn't warn. So take the slice again after a `push`, and don't keep such a pointer.

**A list frees only its own memory.** `prices.free()` is enough for numbers. If the values are `String`s, each one owns a text of its own. Free each `String` first, and then the list. The to-do list at the end of this part does that.

## What happens underneath

The values lie side by side, as in an array. `push` and `pop` work at the end, so they are quick. `remove(i)` moves every later value one step down, so it takes longer the more there are.

## Exercises

1. Print the highest price as well. What if there are no prices?
2. Print the prices in reverse, the last one first. Use `pop` until `found` is false.

[std::list](../std/list.md) lists what else a list can do.

Next: [Freeing it all at once](freeing-all-at-once.md)
