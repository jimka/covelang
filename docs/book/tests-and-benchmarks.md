# Tests and benchmarks

Does your program still work after you changed it? You can try it by hand each time, or let code do it. A **test** is a function that runs a piece of your program and checks the result. Make a project with some code to test:

```console
$ cove init words
created project 'words'
$ cd words
```

`count` counts the words of a text. Save it as `source/words.cove`:

```cove
// words.cove
import std::string { Str };
import std::text::ascii;
import std::types { size_t };

// Counts the words of a text. Any number of spaces may stand between two.
size_t count(Str text) {
    size_t words = 0;
    bool in_word = false;

    for (size_t i = 0; i < text.len; i++) {
        bool is_space = ascii::is_space(text[i]);

        if (!is_space && !in_word) {
            words++;
        }

        in_word = !is_space;
    }

    return words;
}
```

`ascii::is_space` is true for a space and for a newline. `count` adds one at each place where a word begins, so it doesn't matter how many spaces stand between two.

Save the tests as `source/words_test.cove`:

```cove
// words_test.cove
import std::bench;
import std::string { Str };
import std::test;
import std::types { size_t };
import words;

[[test]] void counts_the_words_of_a_sentence() {
    test::equal<size_t>(words::count("the cat sat"), 3);
}

[[test]] void counts_nothing_in_an_empty_text() {
    test::equal<size_t>(words::count(""), 0);
}

[[test]] void skips_extra_spaces() {
    test::equal<size_t>(words::count("  the  cat\n"), 2);
}

[[bench]] void count_a_sentence() {
    Str text = "the quick brown fox jumps over the lazy dog";
    bench::Bench bench = bench::start("count a sentence");

    for (size_t n = bench.next(); n > 0; n = bench.next()) {
        for (size_t i = 0; i < n; i++) {
            bench::keep(&text);
            size_t count = words::count(text);
            bench::keep(&count);
        }
    }
}
```

`cove test` finds the tests and runs them:

```console
$ cove test -j 1
ok   words_test::counts_the_words_of_a_sentence (2 ms)
ok   words_test::counts_nothing_in_an_empty_text (2 ms)
ok   words_test::skips_extra_spaces (2 ms)
3 passed, 0 failed, 0 skipped
```

## Writing a test

Tests stand in a file whose name ends in `_test.cove`, beside the code that they test. They need a project. `cove run` leaves them out of the program.

`[[test]]` marks a function as a test. It takes nothing and returns nothing. Its name says what should hold, since that is what you see when it fails.

`test::equal<size_t>(value, expected)` compares two values, and their type goes between `<` and `>`. Two more checks are `test::equal_text` for texts, and `test::check`, which takes a condition.

Test the usual case, the empty one, and the one that nearly fooled you. A test file is the one exception to `static`: it can call a module's `static` functions too, such as `round_to_five` in [Modules](modules.md).

## Running them

The time in parentheses differs from run to run. By default, several tests run at once, so their order can change. `-j 1` runs one at a time, in order.

## When a test fails

An easier `count` might add one for each space. Change `if (!is_space && !in_word)` to `if (is_space)`, and run the tests again:

```text
FAIL words_test::counts_the_words_of_a_sentence (2 ms): a check failed
source/words_test.cove:9: check failed: test::equal<size_t>(words::count("the cat sat"), 3);
       got: 2
  expected: 3
ok   words_test::counts_nothing_in_an_empty_text (2 ms)
FAIL words_test::skips_extra_spaces (2 ms): a check failed
source/words_test.cove:17: check failed: test::equal<size_t>(words::count("  the  cat\n"), 2);
       got: 5
  expected: 2
1 passed, 2 failed, 0 skipped
```

Each failure names its line, what the test got and what it expected. Each test runs on its own, so one that fails, or even crashes, doesn't stop the others.

## Benchmarks

A **benchmark** measures how long something takes. `[[bench]]` marks one, and `cove test --bench` runs it in the release build:

```text
$ cove test --bench
ok   words_test::count_a_sentence (244 ms)
count a sentence                19.76 ns/op  ±0.4%
1 passed, 0 failed, 0 skipped
```

Counting the words of this sentence once takes about 20 **nanoseconds**, which are billionths of a second. The `±` says how much the measurements differed.

One call is too short to time, so the benchmark makes many. `bench.next()` says how many to make this time, and gives 0 when it has measured enough. The inner loop makes them. `bench.` is the variable here, and `bench::` the module.

The **compiler**, the part that makes the machine code, removes work that it finds needless. It could count the words once and use that answer every time, and then you would measure nothing. `bench::keep(&text)` makes it believe that the text may have changed, and `bench::keep(&count)` that somebody needs the answer.

To measure something else, copy the loops, and change what stands between the two `keep`s and what you give them.

Measure before you try to make a program faster, as the slow part is often not where you think. [Finding the slow part](finding-the-slow-part.md) says more.

## Exercises

1. Write a test for a text that holds only spaces.
2. Move `parse_time` from [Errors](errors.md) to a module of its own, and test it. Test the times that must fail too.

[Tests](../spec/7-8-tests.md) has the exact rules, and [std::test](../std/test.md) and [std::bench](../std/bench.md) list the rest.

Next: [A small grep](a-small-grep.md)
