# Sorting by a rule

Who won the vote? A map can count the votes, but it keeps its keys in no order that you can rely on. This program puts the counts in a list, and sorts that by a rule of its own:

```cove
// votes.cove
import std::error { Error };
import std::io;
import std::list { List };
import std::map { Entry, Map };
import std::ops;
import std::slice { Slice };
import std::sort;
import std::string { Str };
import std::types { size_t };

// Most votes first, and by name where two have as many.
int by_votes(const Entry<Str, int> *a, const Entry<Str, int> *b) {
    if (a.value != b.value) {
        return ops::compare(b.value, a.value);
    }

    return ops::compare(a.key, b.key);
}

// Counts the votes, and gives an entry for each name, sorted by votes.
(List<Entry<Str, int>>, Error) ranking(Slice<const Str> votes) {
    Map<Str, int> counts = {};
    defer counts.free();
    List<Entry<Str, int>> entries = {};

    for (size_t i = 0; i < votes.len; i++) {
        int *count, _, Error e = counts.insert(votes[i]);

        if (e.failed()) {
            return entries, e;
        }

        *count += 1;
    }

    auto walk = counts.iter();
    const Entry<Str, int> *entry = walk.next();

    while (entry != nullptr) {
        Error e = entries.push(*entry);

        if (e.failed()) {
            return entries, e;
        }

        entry = walk.next();
    }

    sort::sort_with(entries[:], by_votes);

    return entries, (Error){};
}

int main() {
    Str votes[] = { "red", "blue", "green", "blue", "white", "red", "blue" };
    List<Entry<Str, int>> entries, Error e = ranking(votes);
    defer entries.free();

    if (e.failed()) {
        stderr.printf("Cannot count: %s\n", error::message(e));

        return 1;
    }

    for (size_t i = 0; i < entries.len(); i++) {
        io::printf("%d ", entries[i].value);
        io::write_line(entries[i].key);
    }

    return 0;
}
```

```console
$ cove run votes.cove
3 blue
2 red
1 green
1 white
```

## Going through a map

`counts.iter()` begins a walk through the map. Each `walk.next()` gives a pointer to the next entry, or null after the last one. An `Entry` has two fields, `key` and `value`.

`auto` lets Cove fill in the type of `walk`. It is a long one, and you never need its name. `auto` works for any variable that gets a value at once, but a written type tells the reader more.

The loop always has the same shape. Take the first entry before the loop, and the next one as the last thing in it:

```cove
auto walk = counts.iter();
const Entry<Str, int> *entry = walk.next();

while (entry != nullptr) {
    // use entry.key and entry.value
    entry = walk.next();
}
```

The `const` is about the entry, which you may only read. The pointer `entry` can still move on to the next one.

`*entry` is the entry itself, so `push` puts a copy in the list. The copies stay when `ranking` ends and the map is freed.

If something fails, `ranking` returns the list all the same, with what is in it so far. The list may own memory, so `main` has its `defer` before it tests the error. Then the list is freed in both cases.

## A function as a rule

`sort::sort` needs a type with `ops::Ord`, and an entry has none. It could be sorted by name or by votes, so you choose. `sort::sort_with` takes the rule as its second argument, and the rule is a function.

`by_votes` stands there without parentheses. That passes the function itself, and doesn't call it. The sort calls it, each time that it has two entries to compare.

The rule gets pointers to the two, and answers like `compare` in [Comparing your own types](comparing-your-own-types.md): below 0 when `a` comes first, above 0 when `b` does.

`ops::compare(a.value, b.value)` would put the fewest votes first. This list should begin with the most, so the rule swaps the two: `ops::compare(b.value, a.value)`.

## When two are equal

Green and white have one vote each. If the rule gave 0 for them, either could come first. So the rule goes on to compare the names, in the usual order, with `a` before `b`. A rule that always decides gives the same output every time.

## Exercises

1. Sort by name only.
2. Print only the first two. Make sure that it works when there is only one name.

[std::sort](../std/sort.md) has more ways to sort.

Next: [Sets](sets.md)
