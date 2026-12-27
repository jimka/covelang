# C names

A module that imports a C header documents the names it brings with a doc statement: a doc comment, then
`[[doc(name)]];` ([spec 2.8](../spec/2-modules.md#28-documenting-c-names)). The comment follows the layouts of [a
function](doc-comments.md#a-functions-doc-comment) and of [a
type](documenting-modules-and-types.md#modules-types-and-traits).

```cove
/**
 * The sine of `x`, in radians. `sinf` and `sinl` do the same for `float` and `long double`.
 *
 * Parameters:
 * - `x`: the angle.
 *
 * Returns:
 * - `double`, `float`, `long double`: its sine.
 *
 * Cost:
 * One call of the C library, which decides its cost.
 *
 * Example:
 * ```cove
 * import std::libc::assert;
 * import std::libc::math;
 *
 * double height = 10 * sin(M_PI / 6);    // a slope of 10 at 30 degrees
 *
 * assert(fabs(height - 5) < 1e-9);
 * ```
 *
 * See: C23 7.12.4.6.
 */
[[doc(sin, sinf, sinl)]];

[[doc(LIMIT)]];  // The largest count. See: kit.h.
```

- **A function or a function-like macro** takes a function's layout. Name the parameters as C23 does, or as POSIX does
  where C23 has no such function, or as the function's own documentation does where neither has it. Where the standard
  tells parameters with different jobs apart only by a number, name each for its job: `memcpy` has `dest` and `src`, not
  `s1` and `s2`, while `strcmp` keeps `s1` and `s2`, whose job is the same. A header writes `__dest` or no name, so the
  check counts the items and does not compare their names. Editors show these names in the function's declaration by
  position, so write the items in the order of the parameters. A function-like macro's `Returns:` follows a function's:
  it labels the type of a call with the arguments the parameters describe, and a macro whose call has no value has none.
- **A family** of names that differ only in type, as `sin`, `sinf` and `sinl`, takes one statement. Its `Returns:`
  item lists the family's types, one per member, as `` - `double`, `float`, `long double`: ``. Its `Example:` calls
  one member or more.
- **A type, a tag, a member, a variable, a constant or an object-like macro** takes a type's prose: what it is, then
  its contract, in one `//` line or a `/** … */` block.
- **A group** of names, each with a meaning of its own, as `errno`'s codes, takes one statement. It has a paragraph for
  every name, `` `ENOENT`: no file or directory has that path. ``, or for none. An editor shows one name's paragraph
  without the others ([spec 2.8](../spec/2-modules.md#28-documenting-c-names)), so:
    - The common text says only what holds for every name. A fact about one name stands in that name's paragraph.
    - A name's paragraph can be read alone. It says `reads and writes`, not `both`, and names the other name it
      compares itself with, not `the same`.
    - A name's text is one paragraph. A list or a second paragraph below a blank line is common text, shown for every
      name.
    - An `Example:` for the whole group stands above the first name's paragraph. One for a single name stands below that
      name's paragraph.
- `Cost:` stands on its own line with its paragraph below it, as in any function's doc comment. `Example:` follows it
  in the statement of a function or a function-like macro.
- The statement of a struct or a union has an `Example:`. So have those of a variable, of an `errno` code
  that programs handle on their own, as `EINTR`, and of a typedef, unless it is a plain number type: an integer, a
  floating type or an enumeration that a program only stores, compares and computes with. `nullptr_t`, `caddr_t`, a
  member and any other constant have none. The check asks for each of these except a code's, and except that of a
  typedef of a number type that programs use in another way, as `sig_atomic_t`.
- Every statement's comment ends with a `See:` reference, as its last paragraph or its last sentence: the C23 clause,
  the POSIX page or the header.
- Mark a statement `optional` only for names that some target or C library may lack, as
  `[[doc(FP_FAST_FMA), optional]];` or, in `std::libc`, every name that is not C23's: a typo in it is not reported
  where no header declares the name.
- Document each C name once, in the module that brings its header. A second documentation in the program is an
  error.
