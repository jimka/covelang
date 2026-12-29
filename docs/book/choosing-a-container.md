# Choosing a container

A **container** is a type that holds other values, such as a list or a map. Which one do you need? Ask what you will do with the values:

| What you do with the values | Container |
| --- | --- |
| you know how many there are | an array |
| add at the end, go through them, use positions | `List` |
| add at one end and take out at the other | `Deque` |
| find a value by its key | `Map` |
| ask whether you have seen it | `Set` |
| find by key, and go through the keys in order | `OrderedMap`, `OrderedSet` |
| always take out the one that comes first in an order | `Heap` |

## A queue

You haven't met `Deque` yet. This program prints the average temperature of the last three days:

```cove
// average.cove
import std::deque { Deque };
import std::error { Error };
import std::io;
import std::types { size_t };

constexpr size_t DAYS = 3;

int main() {
    double degrees[] = { 14, 17, 20, 11, 8 };
    Deque<double> recent = {};
    defer recent.free();
    double sum = 0;

    for (size_t i = 0; i < 5; i++) {
        Error e = recent.push_back(degrees[i]);

        if (e.failed()) {
            stderr.printf("Cannot add: %s\n", error::message(e));

            return 1;
        }

        sum += degrees[i];

        if (recent.len() > DAYS) {
            double oldest, _ = recent.pop_front();
            sum -= oldest;
        }

        io::printf("Day %zu: %.1f\n", i + 1, sum / (double)recent.len());
    }

    return 0;
}
```

```console
$ cove run average.cove
Day 1: 14.0
Day 2: 15.5
Day 3: 17.0
Day 4: 16.0
Day 5: 13.0
```

Each day, a new number comes in at one end. When there are more than three, the oldest goes out at the other. That is the third row of the table.

A **deque** is a queue that is open at both ends. You say it like "deck". `push_back` adds at the end. `pop_front` takes out the first value, and also returns a `bool`, which is false if there was none. `push_front` and `pop_back` do the same at the other ends, and `recent[i]` is the value at position `i`.

A list could do this too, with `remove(0)`. But that moves every later value one step down, as [Lists](lists.md) said. With three values, it doesn't matter. In a long queue, it does.

## When in doubt

Begin with a `List`, or with a `Map` if you look things up. You can change it when you know more about what your program does.

## What they share

All of them but the array work alike:

- `{}` is an empty one.
- `free()` gives back the container's own memory, and nothing else. If the values own memory, free each of them first. In a map, the walk `iter_mut()` gives entries whose values you may change or free. Leave the keys as they are, or the map can't find them any more.
- Adding a value returns an `Error`.
- `len()` is the number of values.
- A pointer to a value inside is good only until you next change the container.

## Exercises

1. Print the highest temperature of the last three days as well.
2. Which container would you take for each of these?
    - the players of a game, found by name
    - the last ten commands that you typed
    - the raffle tickets that have already won
    - the patients at a clinic, the most urgent first

[The standard library](../std/README.md) has more containers, such as [Pool](../std/pool.md) and [BitSet](../std/bitset.md).

Next: [A log analyser](a-log-analyser.md)
