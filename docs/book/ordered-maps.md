# Ordered maps

A timetable is a map from a time to a bus, but you want to read it from morning to night. An **ordered map** keeps its keys in order. This program shows the buses that leave from eight o'clock on:

```cove
// buses.cove
import std::error { Error };
import std::io;
import std::ordered { Entry, OrderedMap };
import std::string { Str };
import std::types { size_t };

// A bus and when it leaves.
struct Bus {
    Str time;
    Str town;
}

int main() {
    Bus buses[] = {
        { .time = "09:40", .town = "Lund" },
        { .time = "07:15", .town = "Visby" },
        { .time = "12:05", .town = "Falun" },
        { .time = "08:30", .town = "Kiruna" },
    };
    OrderedMap<Str, Str> table = {};
    defer table.free();

    for (size_t i = 0; i < 4; i++) {
        Error e = table.put(buses[i].time, buses[i].town);

        if (e.failed()) {
            stderr.printf("Cannot add: %s\n", error::message(e));

            return 1;
        }
    }

    io::write_line("From 08:00:");
    auto walk = table.iter_from("08:00");
    const Entry<Str, Str> *entry = walk.next();

    while (entry != nullptr) {
        io::printf("%.*s ", (int)entry.key.len, entry.key.data);
        io::write_line(entry.value);
        entry = walk.next();
    }

    return 0;
}
```

```console
$ cove run buses.cove
From 08:00:
08:30 Kiruna
09:40 Lund
12:05 Falun
```

## A map in order

You use an `OrderedMap` as you use a `Map`. It has `put`, `insert`, `get`, `get_or`, `remove` and `len`.

The difference is the walk. It gives the smallest key first, whatever order the keys were added in. Nothing needs to be sorted.

`table.iter()` begins at the first key of all. `table.iter_from("08:00")` begins at the first key that isn't less than `"08:00"`. No bus leaves at eight, so the walk begins with 08:30.

## The keys

A `Map` needs a hash for its keys. An `OrderedMap` needs an order instead, `ops::Ord`. So the `Version` of [Comparing your own types](comparing-your-own-types.md) can be a key as it is.

The times here are texts, and texts are compared from the left. That works because each hour has two digits. `"9:40"` would come after `"12:05"`, as `9` is more than `1`.

## What to watch for

**One value for each key.** If two buses leave at 09:40, the second `put` replaces the first. To keep both, you would need a list for each time.

**Don't change the map during a walk.** After you add or remove a key, the walk is no longer good, and neither is a pointer to an entry. Cove doesn't warn. Finish the walk first, with a `Map` too.

## What happens underneath

An ordered map finds a key by comparing it with some of the others, and each step leaves fewer to look through. A `Map` goes almost straight to the place. So use an `OrderedMap` when you need the order, and a `Map` when you don't.

## Exercises

1. Take a time from the command line, and print only the next bus. If there is none, say so.
2. Print the buses that leave before 10:00.

[std::ordered](../std/ordered.md) lists what else an ordered map can do.

Next: [Choosing a container](choosing-a-container.md)
