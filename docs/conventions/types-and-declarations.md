# Types and declarations

- One declarator per declaration
  ([spec 7.3](../spec/7-3-one-declarator-per-declaration.md)).
- Write a local's type where it tells the reader something. Use `auto` for a type that the initializer already shows,
  or one too long to help, such as a walk: `auto it = m.iter();`. `auto` takes the initializer's type, with no
  conversion.
- Write `nullptr` for a null pointer, and `bool` with `true` and `false`.
- Compare strings with the operators, `line == "quit"` or `a < b`, between `Str`, `String`, `Utf8` and literals, rather
  than with `equals` and `compare`, which the operators call, at the same cost
  ([spec 8.8](../spec/8-generics.md#88-operator-traits)).
- A function that only reads text takes a `Str`. Pass a `String`, a `Utf8` or another string type to it as it is,
  `width(s)`, rather than `width(s.as_str())`: the call takes its view, at the same cost
  ([spec 7.7](../spec/7-7-string-literals-as-str.md)).
- Print a `Str`, a `String` or another string type among other values with `%s`, `io::printf("%s: %d\n", name, count)`,
  rather than its `data()` or `as_str()`. Write `%.3s` for a fixed cut, and `%.*s` only for a pointer and a length that
  are no text, or for a length in a variable
  ([spec 7.6](../spec/7-6-named-variadic-parameters.md#a-str-under-s)).
- Look a container keyed by `String` up by what is in hand, `m.get(name)`, `m.get(view)` or `m.get("ada")`, never by
  `m.get(name.as_str())` or a `String` copied for it: each converts to the key's form, `Str`, at the same cost
  ([spec 8.8](../spec/8-generics.md#88-operator-traits)).
- Use C's integer types: `int32_t`, `uint64_t`, and `size_t` for sizes and indexes. Import them, with their limits,
  from [std::types](../std/types.md). `std::libc` is for std's own modules and for porting C code that already uses its
  headers.
- Give a loop's variable the type of what it holds. The same goes for an index declared outside a loop:
    - `size_t` for a variable used in a subscript, or passed as a `size_t`, be it an index or a size:
      `for (size_t i = 0; i < 3; i++) { total += prices[i]; }`. Print it with `%zu`.
    - `int` for any other small count, such as one of days, ids, attempts or repetitions.
    - `int` also for an index that the code needs as an `int`, and write no cast to make it a `size_t`. The variable is
      stored or passed as an `int`, as in `squares[i] = i * i`; or it can be negative; or its limit is an `int` that
      other code gives, such as `argc` or the result of `scandir`.
- Write `s[i]` on a `Slice`, a `Str`, a `List`, a `SmallList`, a `SegmentedList` or a `Deque`, and `s[a:b]` on the
  first four and on every other type with an impl of `std::slice`'s `AsSlice` or `AsSliceMut`, such as a `Heap`. Both
  are checked in every build. Write `s.data[i]` on a slice, or `*c.at_unchecked(i)` on a container, only where the
  index is proven and a measurement shows the check. No build checks the first, and only debug builds check the
  second. A `BitSet`'s `contains_unchecked` and `insert_unchecked` are for the same cases. A wrong index they miss
  reads or writes the wrong memory. A loop up to `s.len` or `list.len()` pays nothing for the check. Before an inner
  loop over a part of a list, take the part as a slice once: `Slice<float> row = m[r * columns:(r + 1) * columns];`.
- Count a `size_t` down with `for (size_t i = n; i-- > 0;)`, whose body sees `n - 1` first and 0 last. `i >= 0` is
  always true of a `size_t`, so a loop with that condition never ends.
- A method that only reads its receiver is `const`
  ([spec 3.1](../spec/3-impl-blocks-and-traits.md#31-methods-and-static-functions)). A pointer parameter that a function
  only reads is `const T *`.
- Design a struct so that its zero value, `{}`, is valid and empty, as `List`, `String` and `Map` are. Otherwise give
  it a static `make`.
- Build a value whole, with a designated initializer such as `(Self){ ._slots = slots }`, rather than by assigning one
  field at a time.
- A field that callers should not touch starts with `_`.
- Write an operator between two types, `impl ops::Mul<long> for Money`, where mathematics or ordinary use has one:
  `price * 3`, `later - earlier`, `rotation * vector`. Otherwise write a named method. Mark `mul` or `add`
  `[[commutative]]` only if the order of the operands does not matter
  ([spec 8.8](../spec/8-generics.md#88-operator-traits)).
- A trait whose functions differ between its impls only in a type, such as an element type, takes that type as a type
  parameter, `trait Matrix<T>`, rather than one trait per type
  ([spec 3.3](../spec/3-impl-blocks-and-traits.md#33-traits)).
