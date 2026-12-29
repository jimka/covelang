# Many numbers at once

What is the average of a thousand measurements? You add them all, one after the other. A vector can add four at a time. Is that faster? Make a project to find out:

```console
$ cove init numbers
created project 'numbers'
$ cd numbers
```

Save this as `source/average.cove`:

```cove
// average.cove
import std::slice { Slice };
import std::types { size_t };

// Adds the values one by one.
float one_by_one(Slice<const float> values) {
    float sum = 0;

    for (size_t i = 0; i < values.len; i++) {
        sum += values[i];
    }

    return sum / (float)values.len;
}

// Adds the values four at a time.
float by_four(Slice<const float> values) {
    float<4> sums = {};
    size_t i = 0;

    while (i + 4 <= values.len) {
        float<4> next = { values[i], values[i + 1], values[i + 2],
                          values[i + 3] };
        sums += next;
        i += 4;
    }

    float sum = sums.x + sums.y + sums.z + sums.w;

    while (i < values.len) {
        sum += values[i];
        i++;
    }

    return sum / (float)values.len;
}
```

`one_by_one` is the loop that everybody writes. `by_four` keeps four sums, one in each lane, and adds four values in each round:

```text
values              4  8  6  2 |  9  7  6  5
sums at first       0  0  0  0
after one round     4  8  6  2
after two          13 15 12  7
```

It goes on while there are four values left. Then it adds the four sums together. The last loop adds the values that are left over, three at most.

## Is it right, and is it faster?

Save this as `source/average_test.cove`. The test has seven values, so both loops of `by_four` run:

```cove
// average_test.cove
import average;
import std::bench;
import std::test;
import std::types { size_t };

[[test]] void both_give_the_average() {
    float values[] = { 4, 8, 6, 2, 9, 7, 6 };

    test::equal<float>(average::one_by_one(values), 6);
    test::equal<float>(average::by_four(values), 6);
}

[[bench]] void add_one_by_one() {
    float values[1000] = {};
    bench::Bench bench = bench::start("one by one");

    for (size_t n = bench.next(); n > 0; n = bench.next()) {
        for (size_t i = 0; i < n; i++) {
            bench::keep(&values);
            float result = average::one_by_one(values);
            bench::keep(&result);
        }
    }
}

[[bench]] void add_by_four() {
    float values[1000] = {};
    bench::Bench bench = bench::start("four at a time");

    for (size_t n = bench.next(); n > 0; n = bench.next()) {
        for (size_t i = 0; i < n; i++) {
            bench::keep(&values);
            float result = average::by_four(values);
            bench::keep(&result);
        }
    }
}
```

```console
$ cove test -j 1
ok   average_test::both_give_the_average (2 ms)
1 passed, 0 failed, 0 skipped
```

The benchmarks are built like the one in [Tests and benchmarks](tests-and-benchmarks.md):

```text
$ cove test --bench -j 1
ok   average_test::add_one_by_one (263 ms)
one by one                     696.24 ns/op  ±0.2%
ok   average_test::add_by_four (241 ms)
four at a time                 156.53 ns/op  ±2.2%
2 passed, 0 failed, 0 skipped
```

On our machine, a thousand values take 157 nanoseconds instead of 696. That is about four times as fast.

## Why the compiler doesn't do it for you

The release build makes your loops faster in many ways, but not in this one. A `float` keeps only about 7 digits, so each sum is rounded. If you add in another order, the rounding differs, and so may the last digits of the result. `by_four` does that: the first value meets the fifth before it meets the second. The compiler keeps your order, because it can't know whether you care.

You can. Here the last digit doesn't matter, so you may choose the faster order.

## When it doesn't help

Whole numbers aren't rounded when you add them, so there the compiler may change the order. Change every `float` in both files to `int`, so that `float<4>` becomes `int<4>`, and it uses vectors on its own. Then the plain loop took 25 nanoseconds on our machine, and `by_four` took 40. The vector by hand made it slower.

So write the plain loop first, and measure. Keep the vector only if it wins.

You also use vectors without seeing them. Many functions in `std`, such as `cut` and the lookup in a `Map`, work with many bytes at a time inside.

## Exercises

1. Go back to `float`, but use `float<8>`, and measure again. The test then needs more than eight values. `sums[i]` is the lane with the number `i`, since only the first four have letters.

[Vector types](../spec/7-11-vector-types.md) has the exact rules. Some processors can do more in one step than others, and [Copies per instruction set](../spec/7-18-copies-per-instruction-set.md) shows how to use that.

Next: [Matrices](matrices.md)
