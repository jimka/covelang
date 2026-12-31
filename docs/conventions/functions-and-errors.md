# Functions and errors

## Functions

- Split a function that grows long or branches deeply into named sub-functions:
    - when its body passes about 30 lines of code, or has several phases that each have a name;
    - when the branches of a `switch` or an `if` ladder run past a few lines each;
    - when it mixes orchestration with low-level detail.
- A sub-function's name reads like a note in the margin: `collect_visible_rows`, not `do_step1`. Do not split a short
  function with one phase.
- A sub-function with one caller is `static`. In hot code, mark it `inline`, or force it with `[[inline]]` at the call
  ([spec 7.5](../spec/7-5-inlining.md)).
- Mark with `[[cpu]]` the function whose loop does the work, not the small functions it calls: they inline into each of
  its copies and are compiled for its set there, while a marked helper called from unmarked code pays a test and a call
  each time ([spec 7.18](../spec/7-18-copies-per-instruction-set.md)). List the widest set first. Where a release build
  warns that a set's copy gains nothing, drop that set, or the attribute.
- In a hot loop that stores through a pointer, copy into a local, before the loop, what the loop reads but never
  writes: a field of `self`, or a value behind another pointer. A store through a character type or through the
  value's own type might change that value, so the C compiler reads it again on every pass. `BitSet::union_with` and
  `sort`'s `_partition` copy theirs this way. Do not write `restrict` for it. Clang honours `restrict` only on a
  parameter, and a call that passes overlapping pointers then has undefined behaviour.
- A function ported from another project keeps its source's boundaries, so that a reader can compare the two. Its doc
  comment names the source function.
- Return several results as a return type list, `(T, Error)`, not through out-parameters
  ([spec 6.2](../spec/6-return-values.md#62-multiple-return-values)).
- Release what a function holds on every exit with `defer` ([spec 7.12](../spec/7-12-deferred-statements.md)).
- Give a parameter a default when most calls pass the same value, and put it last where you can, as an allocator comes
  last and defaults to `nullptr` ([spec 7.15](../spec/7-15-default-arguments.md)). Leave an argument out where a call
  passes its default.
- A parameter's name is part of the function's API, since a call may name it
  ([spec 7.16](../spec/7-16-named-arguments.md)): renaming a library function's parameter breaks the calls that name it.
  Name an argument whose value does not say what it is, such as `true`, a number or `nullptr`, and name one to leave
  out the defaults before it.
- A function that works on one value of a struct type, such as a `String` or an `Error`, is a method of that type:
  `e.message()`. Its impl may stand in another module, as `std::fmt`'s `append_int` for a `String` does.
- Two kinds of function stay functions of their module:
    - A function on text or on a slice, such as `ascii::trim(line)` or `sort::sort(names)`. A literal, an array
      or a container converts to a parameter, but not to a receiver. Only the module that defines such a type
      gives it methods, as `std::string` gives `line.cut(",")`.
    - A function that needs its module's name to say what it does, such as `path::join(&dir, name)` or
      `test::succeeded(e)`.
- Give a new function one of the two forms, not both.
- A function that only reads or changes elements takes a `Slice`, not a `List *`. Pass an array or a container to it as
  it is, `sort::sort(names)`; write `names[:]` or `as_slice()` only where the slice is no argument
  ([spec 7.14](../spec/7-14-arrays-as-slices.md)).
- Implement `std::slice`'s `AsSlice` for a type of your own whose elements lie side by side, and `AsSliceMut` too where
  a caller may change them freely.
- Write one generic body over `T: ops::Float` instead of a `float` and a `double` twin, with literals as written,
  `x * 0.5`, which the `float` copy takes as `0.5f`
  ([spec 8.4](../spec/8-generics.md#84-checking-generic-bodies)).
- Write one family impl, `impl<T: ops::Float> T<3>`, instead of a `float<3>` and a `double<3>` impl, and an impl on
  one member only for the functions that member does better ([spec 8.6](../spec/8-generics.md#86-generic-impls)). Where
  neither element type's form can be generic code, the family function's body is the plainest correct form, commented
  as one no copy uses, and both types hide it.
- Check what a caller can get wrong, and do not check what cannot happen. Where a wrong argument would make the function
  read or write outside memory, check it in every build, and name the caller's line. An `assert` is for any other wrong
  argument, one that gives a wrong result, and for what the module itself promises. A function that leaves a check of
  memory to debug builds says so in its doc comment, with the reason.

## Errors and warnings

- A function that can fail returns its values, then an `Error`, and the caller tests `e.failed()`
  ([the convention](../std/error.md#the-convention)).
- Results must be used ([spec 6.1](../spec/6-return-values.md#61-must-use-results)). Mark a function `[[discardable]]`
  only when ignoring its result is normal, as for a write to a sink that keeps its first failure.
- A program that people run for its output tests `stdout.flush()` before it returns from `main`. If that failed, it says
  why on `stderr` and returns a failure status. Its writes may ignore their `Error`, since `flush()` reports an earlier
  failure too. Without the test, a full disk loses the output and the program still reports success. Output through a
  `FileWriter` is tested with the writer's own `flush()`. A short example that shows something else may leave the test
  out. The [example programs](../examples.md) follow this rule.
- A `(void)` cast that drops a result has a comment saying why the result does not matter there.
- A library that defines its own errors picks its own [domain](../std/error.md#domains).
- Code compiles without warnings under `-Werror`. Fix the cause of a warning; never silence it to pass.
- A `#pragma clang diagnostic ignored` has a comment saying why the warning is wrong in that place.
