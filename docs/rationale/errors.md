# Errors

**Why.** `std::error` gives std one way to fail: the values, then an `Error` of a code and a domain. An `Error` is 8 bytes, so a result and its error return in registers. `errno` codes keep their numbers in a domain of their own. `std::io` and `String` follow this way, as new modules will.

**Cost.** `std::error`'s `failed()` is one compare, and `e.message()` costs one ordinary call. It is `inline` over a function that takes the `Error` by value, so the `Error` can stay in a register. A program that imports `std::error` holds its C file and 39 bytes of thread-local storage per thread, for the text of other domains.

**Not chosen.**

- An error trait or an error object with a vtable: dynamic dispatch is a non-goal.
- A registry of error domains filled at startup: it is code that runs before `main`. Domains picked at random accept rare collisions instead.
- `errno` alone: one global, overwritten by the next call.
- C's errors in `std::io`, `NULL` or `EOF` and `errno`: they were its first version. std modules move to one way of failing, and an `Error` comes back from the call that failed, so a later call cannot overwrite it.
- `ENOTDIR` as not found in `is_not_found`: a program that finds no settings file uses its defaults and makes the file later. With `ENOTDIR`, a file stands where a directory should be, so making it would fail too, and the user should hear of it. Rust, Go and Python also count `ENOENT` alone.
- `message` as a method that is not `inline`: a method takes its receiver's address, so each caller would store its `Error` in memory, also when nothing failed.
- A caller's buffer for `message`: every library's `message` would need one too.
