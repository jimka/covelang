# Tests and benchmarks

- Tests are `[[test]]` functions in `*_test.cove` files beside the code they test
  ([spec 7.8](../spec/7-8-tests.md), [testing](../build/testing.md#testing)).
- A test checks one behaviour, and its name says which.
- Test the failure paths too. `mem::failing`, the allocator with no memory, makes every growth fail.
- Benchmarks are `[[bench]]` functions ([benchmarks](../build/testing.md#benchmarks)).
- A module with a faster implementation of a portable one, such as a SIMD kernel, tests the two against each other.
