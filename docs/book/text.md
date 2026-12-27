# Text

A text is a row of bytes. A **byte** is 8 bits of memory, enough for one English letter. `Str` is Cove's view of a text, as a slice is a view of values. This program counts vowels:

```cove
// vowels.cove
import std::io;
import std::string { Str };
import std::types { size_t };

bool is_vowel(char c) {
    switch (c) {
    case 'a':
    case 'e':
    case 'i':
    case 'o':
    case 'u':
        return true;
    default:
        return false;
    }
}

size_t count_vowels(Str text) {
    size_t count = 0;

    for (size_t i = 0; i < text.len; i++) {
        if (is_vowel(text.data[i])) {
            count++;
        }
    }

    return count;
}

int main() {
    Str word = "banana";

    io::printf("%.*s has %zu bytes and %zu vowels\n", (int)word.len, word.data, word.len, count_vowels(word));

    if (word.starts_with("ban") && word != "band") {
        io::write_line(word.slice(0, 3));
    }

    return 0;
}
```

```console
$ cove run vowels.cove
banana has 6 bytes and 3 vowels
ban
```

## One byte

A `char` holds one byte. You write it in single quotes: `'a'` is the letter, while `"a"` in double quotes is a text that is one letter long.

`switch` picks a place to continue by comparing a value with each `case`. Several cases in a row share the code that follows them, so all five vowels lead to `return true;`. `default` is for everything else.

A `switch` doesn't stop by itself at the next `case`. If the code of a case doesn't end with `return`, end it with `break;`, or it runs on into the next one. Cove doesn't warn about that.

## A row of bytes

A `Str` has two parts. `text.len` is the number of bytes, and `text.data[i]` is the byte at position `i`.

`==` and `!=` compare two texts. Other questions are asked with a **method**, a function that you call with a `.` after a value and that works on that value:

- `word.starts_with("ban")` is true when the text begins that way.
- `word.slice(0, 3)` is a view of the bytes from 0 up to but not including 3.

A `Str` does less than you may expect. `word[0]` and `word[0:3]` are errors, so use `data` and `slice`. `+` doesn't join two texts; Part 2 will show how to build longer ones.

## Printing a text

`io::write_line` is the easy way to print a text alone. To print one among other values, use `%.*s` in `io::printf`. It takes two values: the length, as an `int`, and the bytes. That is why the program passes `(int)word.len, word.data`.

You will also see `%s`. It is for an older kind of text, which marks its end with a zero byte instead of keeping its length. Some functions give you such a text. If you pass a `Str` to `%s`, Cove warns you. Take that warning seriously, as the program may print nonsense or crash.

## What happens underneath

A `Str` holds the place of the first byte and the length. `word.slice(0, 3)` copies nothing: it is another view of the same bytes.

Two things are left to you:

- **Stay inside the text.** Cove checks neither `text.data[i]` nor `slice`, so keep `i` below `text.len`. The start of a `slice` must not be past its end, and its end not past `text.len`.
- **Count bytes, not letters.** Text is stored as UTF-8, where a letter outside English takes more than one byte. `"å"` has a `len` of 2.

## Exercises

1. Count the words in a sentence by counting its spaces. The byte for a space is `' '`, and there is one word more than there are spaces.

[std::string](../std/string.md) lists the other methods of `Str`.

Next: [Reading input](reading-input.md)
