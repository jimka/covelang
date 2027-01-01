# Functions

A function gives a piece of work a name, so that you can use it again without writing it again. This program converts temperatures from Celsius to Fahrenheit:

```cove
// temperature.cove
import std::io;

double to_fahrenheit(double celsius) {
    return celsius * 9 / 5 + 32;
}

void print_row(double celsius) {
    io::printf("%5.1f C is %5.1f F\n", celsius, to_fahrenheit(celsius));
}

int main() {
    print_row(0);
    print_row(21.5);
    print_row(100);

    return 0;
}
```

```console
$ cove run temperature.cove
  0.0 C is  32.0 F
 21.5 C is  70.7 F
100.0 C is 212.0 F
```

## Values in, a value out

`double to_fahrenheit(double celsius)` says three things:

- The first `double` is the type of the **result**, the value that the function gives back.
- `to_fahrenheit` is the function's name.
- `double celsius` is a **parameter**, a variable that gets its value when the function is called.

The code between the braces is the function's **body**. `return` ends the function and gives back the value after it. If a function like this one reaches its end without a `return`, Cove warns, and the result can be any value.

`print_row` prints and has nothing to give back. The word `void` says so, in the place of the result's type.

`print_row` calls `to_fahrenheit`, and `main` calls `print_row` three times. The functions of a file may come in any order.

## Saying what a function does

A comment from `/**` to `*/`, right above a function, is its **doc comment**. It tells a reader what the function does:

```cove
/** Converts a temperature from Celsius to Fahrenheit. */
double to_fahrenheit(double celsius) {
```

If you use VS Code, it shows this text when you point at the function's name. It also marks each function without a doc comment with a warning, except `main`. The programs in this book leave the comments out to stay short, and they run all the same.

Three details of the numbers:

- `print_row(0)` gives a whole number where a `double` is wanted. Cove converts it for you.
- `celsius * 9 / 5` keeps its fraction because `celsius` is a `double`. On its own, `9 / 5` divides two whole numbers and gives 1.
- `%5.1f` prints one decimal and fills up with spaces to five characters, so the rows line up.

## A result must be used

In `main`, replace `print_row(0);` with `to_fahrenheit(0);`. Now the program works out a temperature and does nothing with it. Cove warns, and then runs the program:

```text
temperature.cove:13:5: warning: result of 'to_fahrenheit()' is unused; cast it to (void) to discard it (spec 6)
   13 |     to_fahrenheit(0);
      |     ^
```

A dropped result is most often a mistake. If you mean it, write `(void)to_fahrenheit(0);` and the warning goes away. The `spec 6` in the message is the section of the language's rules that says so.

Some functions let you ignore their result, and `io::printf` is one of them.

## What happens underneath

Each call gets its own copies of the values it is given. If `to_fahrenheit` changed `celsius`, the variable `celsius` in `print_row` would stay as it was. The copies are gone when the function ends.

## Exercises

1. Write `to_celsius`, which converts the other way. Then print a row that converts a temperature to Fahrenheit and back again.

[Return values](../spec/6-return-values.md) has the exact rules for results.

Next: [Making choices](making-choices.md)
