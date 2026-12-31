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
        if (is_vowel(text[i])) {
            count++;
        }
    }

    return count;
}

int main() {
    Str word = "banana";

    io::printf("%.*s has %zu bytes and %zu vowels\n", (int)word.len, word.data, word.len, count_vowels(word));

    if (word.starts_with("ban") && word != "band") {
        io::write_line(word[0:3]);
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

`text.len` is the number of bytes in a text. `text[i]` is the byte at position `i`, counted from 0 as on a slice. `word[0:3]` is a view of a part of the text: the bytes from 0 up to but not including 3.

You can read the bytes of a `Str` but not change them, so `word[0] = 'x'` is an error.

`==` and `!=` compare two texts. Other questions are asked with a **method**, a function that you call with a `.` after a value and that works on that value. `word.starts_with("ban")` is true when the text begins that way.

`+` doesn't join two texts; [Text that grows](text-that-grows.md) shows how to build longer ones.

## Printing a text

`io::write_line` is the easy way to print a text alone. To print one among other values, use `%.*s` in `io::printf`. It takes two values: the length, as an `int`, and the place where the bytes are, which is `word.data`. That is why the program passes `(int)word.len, word.data`.

You will also see `%s`. It is for an older kind of text, which marks its end with a zero byte, one whose value is 0, instead of keeping its length. Some functions give you such a text. If you pass a `Str` to `%s`, Cove reports an error and shows what to write instead, as the program could print nonsense or crash.

## What happens underneath

A `Str` holds the place of the first byte and the length. `word[0:3]` copies nothing: it is another view of the same bytes. The bytes of a text in quotes are part of the program, and stay as long as it runs.

Text is stored as UTF-8, where a letter outside English takes more than one byte. `"å"` has a `len` of 2, so a position counts bytes, not letters.

## Stay inside the text

A text checks every position, as a slice does. Change `i < text.len` to `i <= text.len`, and the loop goes one step too far:

```text
vowels.cove:23: index 6 is past the end of a Str of length 6
```

The program stops there and names the line. `word[0:9]` stops it too, as the text has only 6 bytes. `text.data[i]` is not checked, so write `text[i]`.

## Exercises

1. Count the words in a sentence by counting its spaces. The byte for a space is `' '`, and there is one word more than there are spaces.

[std::string](../std/string.md) lists the other methods of `Str`.

Next: [Reading input](reading-input.md)
