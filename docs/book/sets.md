# Sets

Have you been here before? A **set** remembers which values it has seen, and holds each only once. This program follows a cleaning robot over a floor. The letters say where it goes: right, left, up or down.

```cove
// robot.cove
import std::error { Error };
import std::hash;
import std::io;
import std::ops;
import std::set { Set };
import std::string { Str };
import std::types { size_t, uint64_t };

// A square of the floor.
struct Square {
    int x;
    int y;
}

impl ops::Eq for Square {
    bool equals(const Square *other) const {
        return self.x == other.x && self.y == other.y;
    }
}

impl hash::Hash for Square {
    uint64_t hash(uint64_t seed) const {
        return self.y.hash(self.x.hash(seed));
    }
}

int main() {
    Str moves = "RRULLDRU";
    Square robot = {};
    Set<Square> cleaned = {};
    defer cleaned.free();

    for (size_t i = 0; i < moves.len; i++) {
        switch (moves[i]) {
        case 'R':
            robot.x++;
            break;
        case 'L':
            robot.x--;
            break;
        case 'U':
            robot.y++;
            break;
        case 'D':
            robot.y--;
            break;
        }

        bool been_here, Error e = cleaned.insert(robot);

        if (e.failed()) {
            stderr.printf("Cannot add: %s\n", error::message(e));

            return 1;
        }

        if (been_here) {
            io::printf("Again at %d, %d\n", robot.x, robot.y);
        }
    }

    io::printf("%zu squares cleaned\n", cleaned.len());

    return 0;
}
```

```console
$ cove run robot.cove
Again at 1, 0
Again at 1, 1
6 squares cleaned
```

A set is like a map with keys and no values.

## Asking and adding

`cleaned.insert(robot)` adds the square, unless the set has it. The first result says whether it was there before, and the second is an `Error`. So one call both asks and adds.

`cleaned.contains(robot)` only asks.

Each `case` ends with `break;`, as [Text](text.md) said. This `break` leaves the `switch`, not the loop.

## Values of your own type

A set of whole numbers or texts works at once. A `double` has no hash, so a set can't hold it. For a type of your own, the set needs to know two things:

- **Are two values equal?** That is `ops::Eq`, which you know.
- **Where should it look?** That is `hash::Hash`. As [Maps](maps.md) said, a hash is a number calculated from a value.

Without the second `impl`, Cove reports what is missing:

```text
robot.cove:25:5: error: 'struct Square' does not satisfy the bound 'Hash' of type parameter 'K' of 'Set' (spec 8.7)
   25 |     Set<Square> cleaned = {};
      |     ^
```

A key of a `Map` needs the same two traits, so it can't be a `double` either.

## Writing a hash

`hash` turns the fields into one number. `seed` is a number to start from, which the set passes in. Whole numbers and texts have a method `hash` already. `self.x.hash(seed)` mixes in `x`, and the result is the seed for `y`. With a third field, you would go on in the same way.

The result is a `uint64_t`, a whole number of 64 bits that is never negative.

Use the same fields in `equals` and in `hash`. The hash tells the set where to look, and `equals` is asked only there. It is still needed, as two different squares can happen to get the same number. If two equal squares had different hashes, the set would look in the wrong place and keep both. Cove doesn't notice that mistake.

## Exercises

1. The square where the robot starts isn't counted until the robot comes back. Count it from the beginning. The robot then says "Again at 0, 0", and the total stays the same.
2. Take the votes of [Sorting by a rule](sorting-by-a-rule.md), and print each colour only the first time it comes.

[std::set](../std/set.md) and [std::hash](../std/hash.md) say more.

Next: [Ordered maps](ordered-maps.md)
