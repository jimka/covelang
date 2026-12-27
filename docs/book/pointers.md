# Pointers

A variable lives somewhere in the computer's memory. A **pointer** is a value that says where. With it, a function can change a variable that belongs to someone else:

```cove
// score.cove
import std::io;

struct Player {
    int score;
    int lives;
}

void add_to_copy(int score) {
    score = score + 5;
}

void add_five(int *score) {
    *score = *score + 5;
}

void lose_life(Player *player) {
    player.lives--;
}

int main() {
    int score = 10;

    add_to_copy(score);
    io::printf("After add_to_copy: %d\n", score);

    add_five(&score);
    io::printf("After add_five: %d\n", score);

    Player ada = { .score = 20, .lives = 3 };

    lose_life(&ada);
    add_five(&ada.score);
    io::printf("Ada: %d points, %d lives\n", ada.score, ada.lives);

    return 0;
}
```

```console
$ cove run score.cove
After add_to_copy: 10
After add_five: 15
Ada: 25 points, 2 lives
```

`add_to_copy` changed nothing in `main`, and `add_five` did. The rest of this chapter is about that difference.

## Why the copy didn't help

A function gets its own copies of the values it is given. During the call `add_to_copy(score)`, there are two variables called `score`:

```text
main           score   10
add_to_copy    score   10  →  15
```

The function adds 5 to its own `score`. Then it ends, and its `score` is gone. The one in `main` was never touched.

To change the variable in `main`, a function has to know where that variable is.

## An address

Memory is one long row of bytes, and each byte has a number, its **address**. Think of the numbers on the houses of a street. The address of a variable is the address of its first byte.

`&score` is the address of `score`. Read the `&` as "the address of". A pointer is a variable or a parameter that holds such an address:

```text
             address   value
main  score  5000      10     <--+
                                 |
add_five  score        5000   ---+
```

The 5000 is made up. Real addresses are much larger, and differ from run to run. You never need to know the number, only what it leads to.

## Following a pointer

`int *score` in `add_five` says that `score` is a pointer to an `int`. The `*` belongs to the type here, though it stands beside the name: `int` is a number, and `int *` is the address of one.

In front of a pointer that you already have, `*` means "the variable it points to". So this line reads the number in `main`, adds 5 and puts the result back in `main`:

```cove
*score = *score + 5;
```

Three forms are all you need to begin with:

| Write | Meaning |
| --- | --- |
| `int *p` | `p` is a pointer to an `int` |
| `&x` | the address of `x` |
| `*p` | the variable that `p` points to |

The two signs undo each other: after `int *p = &x;`, `*p` is `x`.

Without the `*`, `score = score + 5` makes the pointer lead to some other place in memory, and the number stays as it was. Cove doesn't warn about that, so look for a missing `*` when a change doesn't arrive.

## Pointers to structs

`lose_life` takes a `Player *`, a pointer to a struct. You reach the fields with a `.`, as you would without a pointer. `player.lives--` takes one from the `lives` of `ada` in `main`.

`&ada.score` is the address of one field. `add_five` doesn't know that its number is part of a player, and doesn't need to.

You have used a pointer already. In a method, `self` is a pointer to the value before the `.`, and Cove passes it for you. The `.` hides that. That is how `account.pay(200)` could change `account`.

An array needs no `&` when a function takes a slice, as in `stdin.read_line_slice(buffer)`. The slice that Cove makes holds the address of the first value, and the length.

## Only looking

A pointer also saves work. Passing a large struct copies all of it, and passing its address copies only one number.

If a function gets a pointer but only reads, say so with `const`. With `const Player *player`, the function can read `player.lives`, but `player.lives--` is an error. It is a promise to the caller, like the one in `Slice<const int>`.

## A pointer that outlives its variable

A function's variables are gone when it ends, and their memory is used again for something else. An address of one of them is then of no use. The result of this function is an `int *`, a pointer to an `int`:

```cove
int *best_score() {
    int best = 90;

    return &best;    // wrong: best is gone after this line
}
```

Cove warns about this one: `address of stack memory associated with local variable 'best' returned`. The **stack** is the memory where functions keep their variables, and [the chapter on memory](memory.md) says more about it.

The program still runs, and may even print 90, because nothing has used the memory again yet. Tomorrow it may print something else. Cove sees only simple cases like this, so ask yourself each time: does the variable live at least as long as the pointer?

Passing `&score` to a function is safe in this way. `score` belongs to `main`, and `main` is still waiting while the function runs.

## What happens underneath

A pointer is a whole number of 64 bits, the same size for a small variable as for a large one. A slice is a pointer to the first value and a length. A `Str` is the same for bytes, and its `data` is the pointer.

A slice checks each position against its length. A pointer has no length and checks nothing: following a wrong one reads or changes whatever is there. So use a slice for many values, and a pointer for one.

## Exercises

1. Write `swap`, which takes two `int *` and makes the two variables trade values. You need a third variable to hold one of them for a moment.
2. Print an address with `io::printf("%p\n", (void *)&score);`. `%p` is for a pointer, and `void *` is the type of a pointer to anything. Run the program a few times. Is the address the same?

[Member access](../spec/4-member-access-and-auto-deref.md) has the exact rules for `.` on a pointer.

Next: [Null pointers](null-pointers.md)
