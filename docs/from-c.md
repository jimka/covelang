# From C to Cove

This guide is for C programmers who bring existing code over. What stays the same: the ABI, the layout of your structs, your headers, your libraries and your C compiler, since Cove compiles to plain C. You can adopt it one file at a time, and C and Cove call each other in both directions. To learn the language itself, read [the tour](tour.md); to see why each feature is shaped as it is, read [the design rationale](rationale.md).

The guide has these pages:

- [Adopting Cove](from-c/adopting-cove.md)
    - [Adopting Cove file by file](from-c/adopting-cove.md#adopting-cove-file-by-file)
    - [Reading and debugging the generated C](from-c/adopting-cove.md#reading-and-debugging-the-generated-c)
- [Calling C from Cove](from-c/calling-c-from-cove.md)
- [Calling Cove from C](from-c/calling-cove-from-c.md)
- [C that Cove rejects](from-c/c-that-cove-rejects.md)
- C patterns and their Cove form
    - [Modules, headers and macros](from-c/modules-headers-and-macros.md)
        - [Modules and headers](from-c/modules-headers-and-macros.md#modules-and-headers)
        - [Macros and conditional code](from-c/modules-headers-and-macros.md#macros-and-conditional-code)
    - [Files, processes and networking](from-c/files-processes-and-networking.md)
        - [Files and streams](from-c/files-processes-and-networking.md#files-and-streams)
        - [Processes and scripts](from-c/files-processes-and-networking.md#processes-and-scripts)
        - [Networking](from-c/files-processes-and-networking.md#networking)
        - [Time, threads and random numbers](from-c/files-processes-and-networking.md#time-threads-and-random-numbers)
    - [Text, memory and containers](from-c/text-memory-and-containers.md)
        - [Text and numbers](from-c/text-memory-and-containers.md#text-and-numbers)
        - [Errors and memory](from-c/text-memory-and-containers.md#errors-and-memory)
        - [Lists and slices](from-c/text-memory-and-containers.md#lists-and-slices)
        - [Other containers](from-c/text-memory-and-containers.md#other-containers)
        - [Sorting and hashing](from-c/text-memory-and-containers.md#sorting-and-hashing)
    - [Types and functions](from-c/types-and-functions.md)
        - [Structs and methods](from-c/types-and-functions.md#structs-and-methods)
        - [Functions and return values](from-c/types-and-functions.md#functions-and-return-values)
        - [Generic functions and types](from-c/types-and-functions.md#generic-functions-and-types)
        - [Integers, vectors and matrices](from-c/types-and-functions.md#integers-vectors-and-matrices)
    - [Tests and benchmarks](from-c/tests-and-benchmarks.md)
- [Inlining where it pays](from-c/inlining-where-it-pays.md)
