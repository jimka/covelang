# A module written by these rules

The module below counts a text's bytes by class, and shows each kind of doc comment this guide asks for.

```cove
// tally.cove
/**
 * Counts of a text's bytes by class: letters, digits, spaces and the rest. A `Tally` counts the bytes `add` gives
 * it, `count` reads one class back and `most` finds the largest. A value of your own type is counted by `add_one`
 * once the type implements `Classify`.
 *
 * Example:
 * ```cove
 * import std::types { size_t };
 * import std::string { Str };
 * import tally;
 *
 * size_t digits_in(Str text) {
 *     tally::Tally seen = {};
 *
 *     seen.add(text);
 *
 *     return seen.count(tally::DIGIT);
 * }
 * ```
 *
 * See: [std::text::ascii](https://covelang.org/api/std/text/ascii/), which classifies one byte.
 */
import std::types { size_t };
import std::string { Str };
import std::text::ascii;

// Importers get size_t, the type of the counts, and Str, the type of the text add counts.
export { size_t, Str };

/**
 * The class of a byte, by ASCII: what a `Tally` counts. A byte from 128 up is `OTHER`, so each byte of a UTF-8
 * character outside ASCII counts once.
 *
 * See: [std::text::ascii](https://covelang.org/api/std/text/ascii/), whose `is_alpha`, `is_digit` and `is_space`
 * draw the lines.
 */
enum Class {
    LETTER,    // `A` to `Z` and `a` to `z`
    DIGIT,     // `0` to `9`
    SPACE,     // a space, tab, line feed, vertical tab, form feed or carriage return
    OTHER,     // every other byte
}

/**
 * A value that falls into one `Class`. A `Tally` calls `classify` to count a value with `add_one`, so a type that
 * implements it can be counted.
 *
 * Example:
 * ```cove
 * import tally;
 *
 * struct Token {
 *     char first;    // the token's first byte
 * }
 *
 * impl tally::Classify for Token {
 *     tally::Class classify() const {
 *         return self.first.classify();
 *     }
 * }
 * ```
 */
trait Classify {
    /**
     * The class this value falls into.
     *
     * Returns:
     * - `Class`: the same class for equal values.
     *
     * Cost:
     * An impl's own. `char`'s costs up to three tests of `std::text::ascii`.
     */
    Class classify() const;
}

impl Classify for char {
    Class classify() const {
        if (ascii::is_alpha(*self)) {
            return LETTER;
        }

        if (ascii::is_digit(*self)) {
            return DIGIT;
        }

        if (ascii::is_space(*self)) {
            return SPACE;
        }

        return OTHER;
    }
}

impl Classify for Str {
    /**
     * A view's class is its first byte's; an empty view is `OTHER`.
     *
     * Cost:
     * A test of the length, then `char`'s `classify`.
     */
    Class classify() const {
        if (self.len == 0) {
            return OTHER;
        }

        return self.data[0].classify();
    }
}

/**
 * Counts of bytes by class. The zero `Tally`, `{}`, has counted nothing. It owns no memory, so it needs no cleanup,
 * and a copy counts on by itself. `total` is always the sum of `counts`.
 *
 * Example:
 * ```cove
 * import std::libc::assert;
 * import tally { Tally };
 *
 * Tally seen = {};
 * seen.add("Room 12");
 *
 * assert(seen.count(tally::LETTER) == 4);
 * assert(seen.total == 7);
 * ```
 */
struct Tally {
    size_t counts[OTHER + 1];    // the bytes of each class, indexed by `Class`
    size_t total;                // the bytes of every class together
}

impl Tally {
    /**
     * Counts each byte of a text by its class.
     *
     * Parameters:
     * - `text`: the bytes to count; may be empty.
     *
     * Cost:
     * O(n) in `text`'s bytes: a `classify` and an increment per byte.
     */
    void add(Str text) {
        for (size_t i = 0; i < text.len; i++) {
            self.counts[text.data[i].classify()]++;
        }

        self.total += text.len;
    }

    /**
     * Counts one value of a type that implements `Classify`, as one byte of its class.
     *
     * Type parameters:
     * - `T`: the value's own type, whose `classify` gives the class to count.
     *
     * Parameters:
     * - `value`: the value to count.
     *
     * Cost:
     * `T`'s `classify`, then two increments.
     */
    void add_one<T: Classify>(const T *value) {
        self.counts[value.classify()]++;
        self.total++;
    }

    /**
     * How many bytes of one class were counted.
     *
     * Parameters:
     * - `which`: the class to read.
     *
     * Returns:
     * - `size_t`: the bytes of `which` counted so far.
     *
     * Cost:
     * A load.
     */
    size_t count(Class which) const {
        return self.counts[which];
    }

    /**
     * The class counted most often: the first in `Class`'s order on a tie, and `LETTER` when nothing was counted.
     *
     * Returns:
     * - `Class`: the class with the most bytes.
     * - `size_t`: the bytes of that class.
     *
     * Cost:
     * A compare of the counts for each of the three classes after `LETTER`.
     *
     * Example:
     * ```cove
     * import std::types { size_t };
     * import std::libc::assert;
     * import tally { Tally, Class };
     *
     * Tally seen = {};
     * seen.add("a1 b2");
     * Class which, size_t bytes = seen.most();
     *
     * assert(which == tally::LETTER && bytes == 2);    // as many digits, but letters come first
     * ```
     */
    (Class, size_t) most() const {
        Class best = LETTER;

        for (Class c = DIGIT; c <= OTHER; c++) {
            if (self.counts[c] > self.counts[best]) {
                best = c;
            }
        }

        return best, self.counts[best];
    }
}
```

The example follows the [order of a file](names-and-files.md#files-and-modules), the [block and blank-line
rules](formatting-and-comments.md#formatting) and the [doc-comment layout](doc-comments.md), with a [trait impl's
function](documenting-modules-and-types.md#modules-types-and-traits) documented only where it differs.
