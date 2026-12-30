# route: find the shortest way

`route` reads a file of roads and prints the shortest way between two towns. Use it for any network whose links have a length: roads, cables or footpaths.

```cove
// route.cove
import std::error { Error };
import std::fmt;
import std::fs;
import std::heap { Heap };
import std::io;
import std::list { List };
import std::map { Map };
import std::ops;
import std::string { Str, String };
import std::text::ascii;
import std::types { SIZE_MAX, UINT32_MAX, UINT64_MAX, size_t, uint64_t };

// Stands for no road and no town.
static constexpr size_t NONE = SIZE_MAX;

// A road as seen from one of its ends.
struct Road {
    size_t to;      // the town at the other end
    size_t next;    // another road from the same town
    uint64_t length;
}

struct Town {
    Str name;
    size_t roads;         // the first road from here
    uint64_t distance;    // of the shortest way from the start found so far
    size_t before;        // the town before this one on that way
}

// A town that can be reached, and how far it is that way.
struct Stop {
    uint64_t distance;
    size_t town;
}

impl ops::Ord for Stop {
    // The nearest first.
    int compare(const Stop *other) const {
        return ops::compare(self.distance, other.distance);
    }
}

// The towns and roads refer to each other by their places in the lists.
struct Network {
    List<Town> towns;
    List<Road> roads;
    Map<Str, size_t> by_name;
}

impl Network {
    void free() {
        self.towns.free();
        self.roads.free();
        self.by_name.free();
    }

    // Finds a town by its name, or adds it.
    (size_t, Error) town(Str name) {
        size_t *town, bool found, Error e = self.by_name.insert(name);

        if (e.failed() || found) {
            return e.failed() ? NONE : *town, e;
        }

        *town = self.towns.len();
        Town new = { .name = name, .roads = NONE,
                     .distance = UINT64_MAX, .before = NONE };

        return *town, self.towns.push(new);
    }

    // Adds a road to those that start in one town.
    Error add_road(size_t from, size_t to, uint64_t length) {
        Town *town = &self.towns[from];
        Road road = { .to = to, .next = town.roads, .length = length };
        town.roads = self.roads.len();

        return self.roads.push(road);
    }

    // Reads one line, such as "Oslo, Bergen, 463".
    // Returns false when it isn't one.
    (bool, Error) add_line(Str line) {
        Str first, Str rest, _ = line.cut(",");
        Str second, Str last, _ = rest.cut(",");
        Str from = ascii::trim(first);
        Str to = ascii::trim(second);
        uint64_t length, Error bad = fmt::parse_uint(ascii::trim(last));

        // With this limit, no sum of lengths grows too large for its type.
        if (from == "" || to == "" || bad.failed() || length > UINT32_MAX) {
            return false, (Error){};
        }

        size_t a, Error e = self.town(from);
        size_t b = NONE;

        if (!e.failed()) {
            b, e = self.town(to);
        }

        if (!e.failed()) {
            e = self.add_road(a, b, length);
        }

        if (!e.failed()) {
            e = self.add_road(b, a, length);
        }

        return true, e;
    }

    // Finds the shortest way from one town to another, by Dijkstra's method:
    // of all towns in the queue, no shorter way to the nearest can turn up.
    Error search(size_t start, size_t goal) {
        Heap<Stop> queue = {};
        defer queue.free();
        self.towns[start].distance = 0;
        Error e = queue.push((Stop){ .distance = 0, .town = start });
        Stop stop, bool any = queue.pop();

        while (any && stop.town != goal && !e.failed()) {
            Town here = self.towns[stop.town];
            size_t next = here.roads;

            // A longer way to the same town may have been queued before.
            if (stop.distance > here.distance) {
                next = NONE;
            }

            while (next != NONE && !e.failed()) {
                Road road = self.roads[next];
                Town *there = &self.towns[road.to];
                uint64_t distance = here.distance + road.length;

                if (distance < there.distance) {
                    there.distance = distance;
                    there.before = stop.town;
                    e = queue.push((Stop){ distance, road.to });
                }

                next = road.next;
            }

            stop, any = queue.pop();
        }

        return e;
    }

    // Prints the way to a town. Each town knows only the one before it.
    Error print_way(size_t goal) const {
        List<size_t> way = {};
        defer way.free();

        for (size_t at = goal; at != NONE; at = self.towns[at].before) {
            Error e = way.push(at);

            if (e.failed()) {
                return e;
            }
        }

        for (size_t i = way.len(); i-- > 0;) {
            Town town = self.towns[way[i]];
            io::printf("%6llu %.*s\n", (unsigned long long)town.distance,
                       (int)town.name.len, town.name.data);
        }

        return (Error){};
    }
}

// Reads the roads of a file, one on each line.
// Returns the number of the first line that isn't one, or 0.
static (size_t, Error) read_roads(Str text, Network *network) {
    Str rest = text;

    for (size_t number = 1; rest.len > 0; number++) {
        Str line, Str after, _ = rest.cut("\n");
        rest = after;

        if (ascii::trim(line) == "") {
            continue;
        }

        bool good, Error e = network.add_line(line);

        if (!good || e.failed()) {
            return good ? 0 : number, e;
        }
    }

    return 0, (Error){};
}

// Prints the shortest way between two towns, or returns false after
// a message when there is none.
static (bool, Error) print_route(Network *network, Str from, Str to) {
    Str names[] = { from, to };
    size_t towns[2] = {};

    for (size_t i = 0; i < 2; i++) {
        towns[i] = network.by_name.get_or(names[i], NONE);

        if (towns[i] == NONE) {
            stderr.printf("route: no road leads to %.*s\n",
                          (int)names[i].len, names[i].data);

            return false, (Error){};
        }
    }

    Error e = network.search(towns[0], towns[1]);

    if (e.failed()) {
        return false, e;
    }

    if (network.towns[towns[1]].distance == UINT64_MAX) {
        stderr.printf("route: no way from %.*s to %.*s\n", (int)from.len,
                      from.data, (int)to.len, to.data);

        return false, e;
    }

    return true, network.print_way(towns[1]);
}

int main(int argc, char **argv) {
    if (argc != 4) {
        stderr.write_line("usage: route file from to");

        return 2;
    }

    String text, Error e = fs::read_file(argv[1].to_str());
    defer text.free();
    Network network = {};
    defer network.free();
    size_t bad_line = 0;
    bool found = false;

    if (!e.failed()) {
        bad_line, e = read_roads(text, &network);
    }

    if (bad_line > 0) {
        stderr.printf("route: %s:%zu: not a road, such as: Oslo, Bergen, 463\n",
                      argv[1], bad_line);

        return 1;
    }

    if (!e.failed()) {
        found, e = print_route(&network, argv[2].to_str(), argv[3].to_str());
    }

    if (e.failed()) {
        stderr.printf("route: %s: %s\n", argv[1], e.message());
    }

    // Some of the output may still wait to be written, or be lost.
    Error printed = stdout.flush();

    if (printed.failed()) {
        stderr.printf("route: standard output: %s\n", printed.message());

        return 1;
    }

    return found && !e.failed() ? 0 : 1;
}
```

## Running it

```console
$ echo 'Oslo, Bergen, 463' > roads.txt
$ echo 'Oslo, Karlstad, 220' >> roads.txt
$ echo 'Oslo, Gothenburg, 293' >> roads.txt
$ echo 'Karlstad, Stockholm, 307' >> roads.txt
$ echo 'Gothenburg, Stockholm, 470' >> roads.txt
$ cove run route.cove roads.txt Bergen Stockholm
     0 Bergen
   463 Oslo
   683 Karlstad
   990 Stockholm
$ cove run route.cove roads.txt Bergen Rome; echo $?
route: no road leads to Rome
1
$ cove run route.cove roads.txt Oslo Bergen > /dev/full; echo $?
route: standard output: No space left on device
1
```

Each line of the file names two towns and the length of the road between them, which leads both ways. A name may contain spaces. A length is a whole number, in any unit you like. The exit status is 1 when there is no way, or when the output could not be written. `/dev/full` acts like a full disk.

## Why it is built this way

- **Towns and roads refer to each other by place.** A `List` moves its elements when it grows, so a pointer to a town could go stale while the file is read. A place in the list stays right.
- **The roads of a town form a chain.** Each town holds the place of one road, and each road the place of the next from the same town. So all roads share one list, and no town needs a list of its own.
- **A town may be in the queue twice.** The heap gives the nearest town first, but it cannot change an element that it holds. When the search finds a shorter way to a town, it pushes the town again. The older, longer entry is skipped when it comes up.
- **Each town remembers the one before it.** That is enough to find the whole way, but only from its end. `print_way` collects the towns in a list, and prints them backwards.
- **Names are looked up only at the edges.** The map gives a name its number while the file is read, and once for each end of the way. The search itself works with numbers alone.

## Main modules used

- [std::heap](../std/heap.md): the queue of the search.
- [std::map](../std/map.md): from a name to its town.
- [std::list](../std/list.md): the towns, the roads and the way.
- [std::ops](../std/ops.md): the order of the queue.
- [std::fmt](../std/fmt.md#parsing-numbers): reading a length.
- [std::fs](../std/fs.md): reading the whole file.
