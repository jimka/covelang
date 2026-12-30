# topwords: find the most frequent words

`topwords` prints the words that a text uses most, each with its count. Use it to find the words you repeat, or the terms a document is about.

```cove
// topwords.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fmt;
import std::fs;
import std::heap { Heap };
import std::io;
import std::map { Entry, Map };
import std::ops;
import std::slice { Slice };
import std::string { Str, String };
import std::text::ascii;
import std::text::utf8;
import std::types { int64_t, size_t, uint32_t };

// As many as you take in at a glance.
static constexpr int64_t DEFAULT_WORDS = 10;

// A word and how often it occurs.
struct Word {
    Str text;
    size_t count;
}

impl ops::Ord for Word {
    // The rarer word first, and of two as frequent, the later in the alphabet.
    int compare(const Word *other) const {
        if (self.count != other.count) {
            return ops::compare(self.count, other.count);
        }

        return ops::compare(other.text, self.text);
    }
}

// Whether a character can be part of a word. Outside ASCII, all are but
// those in two blocks of signs, which hold « and “ for example.
static inline bool in_word(uint32_t c) {
    if (c < 0x80) {
        return ascii::is_alnum((char)c);
    }

    bool sign = c <= 0xBF || (c >= 0x2000 && c <= 0x206F);

    return !sign && c != utf8::REPLACEMENT;
}

// A walk through the words of a text, which turns A to Z into a to z.
struct Words {
    Slice<char> text;
    size_t at;    // the first byte not read yet
}

impl Words {
    // Finds the next word, or returns false at the end of the text.
    bool next(Str *word) {
        Slice<char> text = self.text;
        size_t start = self.at;
        size_t end = start;

        while (end < text.len) {
            Str rest = { text.data + end, text.len - end };
            uint32_t c, size_t len = utf8::decode(rest);
            bool inside = in_word(c);

            if (c < 0x80) {
                text[end] = ascii::to_lower(text[end]);
            }

            // An apostrophe belongs to a word that goes on after it.
            if (c == '\'' && end > start && rest.len > 1) {
                inside = ascii::is_alpha(rest[1]);
            }

            if (!inside && end > start) {
                break;
            }

            end += len;

            if (!inside) {
                start = end;
            }
        }

        self.at = end;
        *word = (Str){ text.data + start, end - start };

        return end > start;
    }
}

// Counts the words of a text. The keys are views into it.
static Error count_words(Slice<char> text, Map<Str, size_t> *counts) {
    Words words = { .text = text };
    Str word = {};

    while (words.next(&word)) {
        size_t *count, _, Error e = counts.insert(word);

        if (e.failed()) {
            return e;
        }

        *count += 1;    // a new word starts at 0
    }

    return (Error){};
}

// Keeps the most frequent words. The least of them is first in the heap,
// where a better one takes its place.
static Error choose(const Map<Str, size_t> *counts, size_t most,
                    Heap<Word> *top) {
    auto walk = counts.iter();
    const Entry<Str, size_t> *entry = walk.next();

    while (entry != nullptr) {
        Word word = { .text = entry.key, .count = entry.value };

        if (top.len() == most && *top.peek() < word) {
            _, _ = top.pop();
        }

        if (top.len() < most) {
            Error e = top.push(word);

            if (e.failed()) {
                return e;
            }
        }

        entry = walk.next();
    }

    return (Error){};
}

// Prints the most frequent words of a text.
static Error print_top(String *text, size_t most) {
    Map<Str, size_t> counts = {};
    defer counts.free();
    Heap<Word> top = {};
    defer top.free();
    Slice<char> bytes = { text.data_mut(), text.len() };
    Error e = count_words(bytes, &counts);

    if (!e.failed()) {
        e = choose(&counts, most, &top);
    }

    if (e.failed()) {
        return e;
    }

    Slice<const Word> words = top.sort();

    for (size_t i = words.len; i-- > 0;) {
        Word word = words[i];
        io::printf("%7zu %.*s\n",
                   word.count, (int)word.text.len, word.text.data);
    }

    return e;
}

static int usage() {
    stderr.write_line("usage: topwords [-n words] [file]");

    return 2;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};
    int64_t most = DEFAULT_WORDS;
    Str path = "/dev/stdin";
    bool more = args.next(&arg);

    if (more && arg.text == "-n") {
        Str value, _ = args.value();
        Error e = {};
        most, e = fmt::parse_int(value);

        if (e.failed() || most < 1) {
            return usage();
        }

        more = args.next(&arg);
    }

    if (more) {
        path = arg.text;
        more = arg.is_option || args.next(&arg);
    }

    if (more) {
        return usage();
    }

    String text, Error e = fs::read_file(path);
    defer text.free();

    if (!e.failed()) {
        e = print_top(&text, (size_t)most);
    }

    if (e.failed()) {
        stderr.printf("topwords: %.*s: %s\n",
                      (int)path.len, path.data, e.message());

        return 1;
    }

    // Some of the output may still wait to be written, or be lost.
    Error printed = stdout.flush();

    if (printed.failed()) {
        stderr.printf("topwords: standard output: %s\n", printed.message());

        return 1;
    }

    return 0;
}
```

## Running it

```console
$ echo "Humpty Dumpty sat on a wall," > rhyme.txt
$ echo "Humpty Dumpty had a great fall." >> rhyme.txt
$ echo "All the king's horses and all the king's men" >> rhyme.txt
$ echo "Couldn't put Humpty together again." >> rhyme.txt
$ cove run topwords.cove -n 4 rhyme.txt
      3 humpty
      2 a
      2 all
      2 dumpty
$ echo 'To be, or not to be' | cove run topwords.cove -n 2
      2 be
      2 to
$ cove run topwords.cove rhyme.txt > /dev/full; echo $?
topwords: standard output: No space left on device
1
```

A pipe works too, as the second command shows. Without `-n`, `topwords` prints ten words. `/dev/full` acts like a full disk: `topwords` fails and says why, instead of losing the words in silence.

## Why it is built this way

- **No word is copied.** Each key of the map is a `Str`, a view into the text. So the text must stay in memory, unmoved, for as long as the map is used.
- **The text is read whole and changed in place.** `The` and `the` count as one word because `topwords` writes the small letters into the text itself. The map then finds equal words by their bytes. The price is that the whole text must fit in memory.
- **A heap keeps only the best words.** `Heap` gives the least element first, here the word that would leave the list first. So one look tells whether a new word belongs among the best, and the heap never holds more words than you asked for. `top.sort()` gives the least first too, so the last loop runs backwards.
- **A word is a simple thing here.** It is a run of letters and digits, where every character outside ASCII counts as a letter, except two blocks of signs. This has limits:
    - Only `A` to `Z` change case, so `Åsa` and `åsa` are two words.
    - An apostrophe joins two parts only before an ASCII letter. A curly one always ends the word.
    - A language written without spaces does not work.
- **Broken text does no harm.** `utf8::decode` gives `utf8::REPLACEMENT` for a byte that is not UTF-8, and that ends a word. So a file in another encoding gives odd words, but never an error.

## Main modules used

- [std::text](../std/text.md): `utf8` to read characters, and `ascii` for letters and case.
- [std::map](../std/map.md): the count of each word.
- [std::heap](../std/heap.md): the most frequent words.
- [std::fs](../std/fs.md): reading a whole file, or standard input.
- [std::cli](../std/cli.md): the option and the file name.
