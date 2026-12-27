# Making choices

A program often has to do one thing or another, depending on a value. This one works out what a ticket costs:

```cove
// ticket.cove
import std::io;

int ticket_price(int age, bool is_member) {
    if (age < 0) {
        return 0;
    }

    int price = 120;

    if (age < 7) {
        price = 0;
    } else if (age < 18 || age >= 65) {
        price = 60;
    }

    if (is_member && price > 0) {
        price = price - 10;
    }

    return price;
}

int main() {
    io::printf("Age 5: %d\n", ticket_price(5, true));
    io::printf("Age 16, member: %d\n", ticket_price(16, true));
    io::printf("Age 40: %d\n", ticket_price(40, false));

    return 0;
}
```

```console
$ cove run ticket.cove
Age 5: 0
Age 16, member: 50
Age 40: 120
```

## True or false

A comparison such as `age < 7` is either true or false. The type for such an answer is `bool`, and its two values are written `true` and `false`. The parameter `is_member` is a `bool`.

| Write | True when |
| --- | --- |
| `a == b` | they are equal |
| `a != b` | they differ |
| `a < b`, `a <= b` | `a` is less; less or equal |
| `a > b`, `a >= b` | `a` is greater; greater or equal |

Mind the difference between `=` and `==`: `=` gives a variable a value, and `==` compares two values.

## if and else

`if` runs the code in its braces only when the condition in its parentheses is true. An `else if` after it is tried only when everything before it was false. You can end with a plain `else`, which runs when nothing before it was true.

So at most one branch runs, the first whose condition holds. A five-year-old stops at `age < 7`, and the next line is never asked about them.

## Combining conditions

- `a && b` is true when both are.
- `a || b` is true when at least one is.
- `!a` is true when `a` is false.

`age < 18 || age >= 65` holds for the young and the old. `is_member && price > 0` keeps a free ticket from costing less than nothing.

Each comparison has two sides. For an age from 18 to 25, write `age >= 18 && age <= 25`. The shorter `18 <= age <= 25` compares the answer to `18 <= age`, which counts as 0 or 1, with 25. So it is always true, and gives a warning.

## Returning early

`return` ends the function at once, wherever it stands. An age below zero makes no sense, so `ticket_price` deals with it first and leaves. The rest of the function doesn't have to think about it again.

## Exercises

1. Add a student price of 90 for ages 18 to 25. Print the price for someone who is 25 and for someone who is 26.

[Supported C](../spec/7-1-supported-c.md) lists every operator and statement.

Next: [Repeating](repeating.md)
