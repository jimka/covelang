# Compiler performance

How cove itself uses time and memory: its heap in huge pages, and what was measured and left alone.

## Decisions

- cove asks for huge pages for its heap (user decision, 2026-12-26: "I suggest we do the huge pages anyway", without a measurement on native Linux). Measured on an AMD Ryzen 9 7900 under WSL2, release builds, warm caches, the averages of alternating runs: `cove check --index --tests` of std's tests 756 to 625 ms of CPU time and 284 to 299 MB, `cove check --tests` 409 to 332 ms and 233 to 243 MB (15 runs each), a check of a program that prints a line 49 to 41 ms and 97 to 98 MB (30 runs). Page faults cost more under WSL2 than on native Linux, so the gain is probably smaller there.

## Plan choices

Not the user's; open to change.

- The heap grows by 256 MB of address space at once (`HEAP_GROWTH` in `src/support/heap.cpp`): 64 MB gained 3 to 6 % on std's tests and 512 MB no more than 256. A heap that outgrows it goes on in 4 KB pages.
- Nothing is asked for under a limit on address space (`ulimit -v`): with 300 MB, the reserved heap left libclang without memory. AddressSanitizer has its own allocator.
- An allocator of the syntax tree's own in place of `std::deque`, interned names and a class tree for expressions were measured or judged by `research/compiler-review.md` (section 6) and left out: little gain.
