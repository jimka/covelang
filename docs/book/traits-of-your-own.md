# Traits of your own

A generic function that needs more than a copy has to say what it needs. You can put that in a trait of your own. This program adds up prices, of fruit and of books:

```cove
// prices.cove
import std::io;
import std::slice { Slice };
import std::string { Str };
import std::types { size_t };

// Something with a price, in cents.
trait Priced {
    int price() const;
}

struct Fruit {
    int grams;
    int cents_per_kilo;
}

struct Book {
    Str title;
    int cents;
}

impl Priced for Fruit {
    int price() const {
        return self.grams * self.cents_per_kilo / 1000;
    }
}

impl Priced for Book {
    int price() const {
        return self.cents;
    }
}

// Adds up the prices of things of one type.
int total<T: Priced>(Slice<const T> things) {
    int cents = 0;

    for (size_t i = 0; i < things.len; i++) {
        cents += things[i].price();
    }

    return cents;
}

int main() {
    Fruit fruit[] = {
        { .grams = 500, .cents_per_kilo = 320 },
        { .grams = 1200, .cents_per_kilo = 250 },
    };
    Book books[] = { { .title = "Emma", .cents = 990 } };

    io::printf("Fruit: %d cents\n", total(fruit));
    io::printf("Books: %d cents\n", total(books));

    return 0;
}
```

```console
$ cove run prices.cove
Fruit: 460 cents
Books: 990 cents
```

## Writing a trait

A trait is a list of functions, each with a semicolon where its body would be:

```cove
trait Priced {
    int price() const;
}
```

It says what a type must be able to do, and not how. Each type answers in its own `impl`. A book has a fixed price, and the price of fruit follows from its weight.

If an `impl` leaves `price` out, or gives it a result of another type, Cove reports an error. `price` is a method like any other, so `books[0].price()` works too.

## Asking for a trait

In `total<T: Priced>`, the part after the colon is a **bound**. Read it as "for any type `T` that has the trait `Priced`". It works in both directions:

- **Inside `total`,** you can call `price()` on a `T`. Without the bound, Cove knows nothing about `T`, and reports an error at the call.
- **Outside,** you can pass only types that keep the promise. If `Book` had no `impl Priced`, the call would be the error:

```text
prices.cove:47:37: error: 'struct Book' does not satisfy the bound 'Priced' of type parameter 'T' of 'total' (spec 8.7)
   47 |     io::printf("Books: %d cents\n", total(books));
      |                                     ^
```

So you learn of a missing piece when you build the program, not when it runs.

## The traits of std as bounds

A bound can name any trait. With `ops::Ord`, a function may use `<` and `>`:

```cove
T largest<T: ops::Ord>(Slice<const T> values) {
    T best = values[0];

    for (size_t i = 1; i < values.len; i++) {
        if (values[i] > best) {
            best = values[i];
        }
    }

    return best;
}
```

This is `largest` from [Arrays and slices](arrays-and-slices.md), but it now takes numbers, texts and your own `Version`. Numbers and texts have `ops::Ord` already. `sort::sort` has the same bound, and that is why it could sort your versions.

If a function needs two traits, join them with a `+`, as in `<T: Priced + ops::Ord>`.

## One type at a time

`T` stands for one type in each call. So `total` takes a slice of fruit or a slice of books, but there is no slice that holds both. To add up a whole basket, call `total` twice and add the results.

## Traits for types you didn't write

You can give your own trait to a type of `std`, or to a number. After `impl Priced for int`, `total` takes an array of `int`s too. In that `impl`, `self` is a pointer to the number, so the number itself is `*self`.

What you can't do is give a trait of `std` to a type of `std`: `impl ops::Ord for Str` is an error in your program. Either the trait or the type has to be yours, and in the same file as the `impl`.

## What happens underneath

Cove makes one copy of `total` for `Fruit` and one for `Book`. Each copy calls its own `price` directly, so nothing has to be looked up while the program runs.

## Exercises

1. Add a struct `Ticket` for one adult, with a price and a number of children who pay half. Give it the trait, and add up some tickets.
2. Write `cheapest`, which returns the lowest price in a slice of any type that has the trait.

[Impl blocks and traits](../spec/3-impl-blocks-and-traits.md#33-traits) and [Bounds](../spec/8-generics.md#87-bounds) have the exact rules.

Next: [Composition](composition.md)
