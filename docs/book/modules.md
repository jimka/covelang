# Modules

As a program grows, one file gets hard to find your way in. Split it into several, and each file decides what the others may use. This program works out how much flour a recipe needs for more or fewer people. Make a project for it:

```console
$ cove init recipe
created project 'recipe'
$ cd recipe
```

Save this as `source/amounts.cove`:

```cove
// amounts.cove
import std::string { Str };

// Some of an ingredient, such as 250 g of flour.
struct Amount {
    Str ingredient;
    int grams;
}

static int round_to_five(int grams) {
    return (grams + 2) / 5 * 5;
}

// Changes an amount for one number of people into the amount for another.
Amount scale(Amount amount, int people, int new_people) {
    amount.grams = round_to_five(amount.grams * new_people / people);

    return amount;
}
```

Then replace `source/main.cove` with this:

```cove
// main.cove
import amounts { Amount };
import std::io;

int main() {
    Amount flour = { .ingredient = "flour", .grams = 250 };
    Amount more = amounts::scale(flour, 4, 6);
    Amount less = amounts::scale(flour, 4, 3);

    io::write_line(flour.ingredient);
    io::printf("For 4: %d g\n", flour.grams);
    io::printf("For 6: %d g\n", more.grams);
    io::printf("For 3: %d g\n", less.grams);

    return 0;
}
```

```console
$ cove run
flour
For 4: 250 g
For 6: 375 g
For 3: 185 g
```

## A file is a module

Each `.cove` file is a **module**, named after the file. You have imported modules of `std` since the first page, and `amounts` is one of your own.

`import amounts { Amount };` lets `main.cove` write `Amount` as it is. Everything else in the module needs the module's name in front, as in `amounts::scale`.

`main.cove` knows what the kitchen needs, and `amounts.cove` knows how to calculate. So you can read, change and test one of them without the other.

## What a module keeps to itself

A module shares its functions, types and variables with the files that import it. `static` in front of a function or a variable keeps it inside its own file.

`round_to_five` is a detail of how `scale` works, so it is `static`. If `main.cove` calls it, the program isn't built:

```text
source/main.cove:8:28: error: 'round_to_five' is static in module 'amounts'
    8 |     Amount less = amounts::round_to_five(187);
      |                            ^
```

So you can change or remove `round_to_five` later, and only need to look in this file.

A `constexpr` constant outside a function belongs to its file alone, too. To share a whole number by name, use an `enum`: after `enum { STEP = 5 };` in `amounts.cove`, `main.cove` can write `amounts::STEP`.

Inside an `impl`, `static` means something else, as [Methods](methods.md) said: the function has no `self`.

## Passing a name on

An import works only in the file that writes it. `amounts.cove` imports `Str`, and `main.cove` can use the field `flour.ingredient` all the same. But to write the name `Str` itself, `main.cove` needs an import of its own.

A module can also pass a name on. Put `export { Str };` right after the imports of `amounts.cove`, and `main.cove` can write `amounts::Str`. `std` does this too. That is why `io::Error` and `error::Error` are the same type.

## Directories

A larger project can sort its files into directories inside `source/`. The directory then becomes part of the module's name. You import `source/kitchen/amounts.cove` with `import kitchen::amounts;`, and still write `amounts::scale`.

## What happens underneath

**Compiling** is the translation to machine code, and each module is compiled on its own. When you change a file, Cove compiles again only the modules that the change reaches. That is why a large project builds quickly the second time.

## Exercises

1. Import `scale` by name too, so that `main.cove` can call it without `amounts::`.
2. Move `amounts.cove` into `source/kitchen/`, and change what has to change.

[Modules](../spec/2-modules.md) has the exact rules.

Next: [Errors](errors.md)
