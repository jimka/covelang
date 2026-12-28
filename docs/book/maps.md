# Maps

In a list, you find a value by its position. In a **map**, you find it by a **key**, as you find a number in a phone book by a name. This program counts words, and the words are the keys:

```cove
// words.cove
import std::error { Error };
import std::io;
import std::map { Map };
import std::string { Str };
import std::types { size_t };

// Counts each word of a text whose words have one space between them.
Error count_words(Map<Str, int> *counts, Str text) {
    Str rest = text;

    while (rest.len > 0) {
        Str word, Str after, _ = rest.cut(" ");
        int *count, _, Error e = counts.insert(word);

        if (e.failed()) {
            return e;
        }

        *count += 1;
        rest = after;
    }

    return (Error){};
}

int main() {
    Map<Str, int> counts = {};
    defer counts.free();
    Error e = count_words(&counts, "the cat saw the dog and the dog ran");

    if (e.failed()) {
        stderr.printf("Cannot count: %s\n", error::message(e));

        return 1;
    }

    Str wanted[] = { "the", "dog", "bird" };

    for (size_t i = 0; i < 3; i++) {
        io::printf("%d ", counts.get_or(wanted[i], 0));
        io::write_line(wanted[i]);
    }

    io::printf("%zu different words\n", counts.len());

    return 0;
}
```

```console
$ cove run words.cove
3 the
2 dog
0 bird
6 different words
```

`Map<Str, int>` has texts for keys, and an `int` for each. Every key is there only once.

## Counting

`counts.insert(word)` makes sure that the word is in the map. It has three results:

- a pointer to the value of that key;
- whether the key was there before, which this program drops with `_`;
- an `Error`, as the map may need more memory.

The value of a new key is 0, or `{}` if the values are structs. So a new word needs no test: `*count += 1` turns 0 into 1 for it, and 1 into 2 when it comes again. Don't shorten it to `*count++`: that moves the pointer, and Cove warns about it.

## Looking up

`counts.get_or("bird", 0)` gives the value of a key, or the 0 if the key isn't there. It adds nothing: after the question about `bird`, the map still has six words.

Sometimes "not there" is different from 0. `counts.get` gives a pointer to the value, or null if there is no such key, as `find` did in [Null pointers](null-pointers.md):

```cove
const int *count = counts.get("bird");

if (count == nullptr) {
    io::write_line("The text has no birds.");
}
```

| Write | What it does |
| --- | --- |
| `map.put(key, value)` | sets the value of a key, new or not; returns an `Error` |
| `map.insert(key)` | adds the key if it is new, and gives a pointer to its value |
| `map.get_or(key, other)` | gives the value, or `other` |
| `map.get(key)` | gives a pointer to the value, only for reading, or null |
| `map.remove(key)` | takes the key and its value out |
| `map.len()` | gives the number of keys |

## What to watch for

**The map copies no text.** Its keys are views, so the text must live as long as the map does. `free` gives back only the map's own memory, as for a list.

**An `insert` or a `put` can move the values,** as `push` can in a list. Use a pointer from the map at once, and don't keep it.

## What happens underneath

The map calculates a number from the key, its **hash**. The number says where in the map to look. So the map needn't go through all its keys, however many there are.

## Exercises

1. Count the letters of a text with a `Map<char, int>`, and print how many times `'a'` comes.
2. Take a file name and a word from the command line, and print how many times the word is in the file. There, a newline ends a word too.

To print every word with its count, you have to go through the map. The next chapter shows how.

[std::map](../std/map.md) lists what else a map can do.

Next: [Sorting by a rule](sorting-by-a-rule.md)
