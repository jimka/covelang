# A stage that finds the copies of generics — Implementation Plan

## Overview

Cove prints one C function per list of type arguments a generic function is used with, a *copy*, and one C struct per
list of a generic struct, an *instance* (spec 8.5). Today the checker walks the copies of each use
([src/sema/check_copies.cpp](../../src/sema/check_copies.cpp)), and the backend finds them again while it prints
([src/backend/instances.cpp](../../src/backend/instances.cpp)), with errors of its own. After this plan one stage, at
the end of type checking, lists every copy with what it calls and every instance in the order C needs them, claims
their C names and reports their errors. The backend reads that list. `cove check` then prints only the macro calls it
must ask libclang about. This is section 3.1 of [research/compiler-review.md](../../research/compiler-review.md).

Budget: at most 550 new lines in `src/`, not counting lines moved from one file to another, and at most 100 more lines
in `src/` at the end than at the start.

---

## Architecture Decisions

### Where it belongs

The checker already knows what each use names. Finding which copies follow belongs right after it, before anything
prints. The stage is called at the end of `check_types`, so that it runs whatever errors the program has, and has
`broken_need`, which judges what a body needs of its type arguments (spec 8.4), at hand.

### What the stage reads

After a function's body is checked, everything that decides a copy is in the syntax tree: type arguments, callees,
types of temporaries. One walk of each body collects its *uses*, once per body:

- **sites**: each call, operator or name that a copy decides, by its node;
- **types**: each type the printer spells that may be or hold an instance;
- **macro calls** whose expansion libclang is asked about (phase 3).

The uses of a module's ordinary code form one such list, those of each generic function another.

### What the stage writes

`Copies` in `Program`:

| Part | Holds |
|---|---|
| copies | each `FunctionCopy`: its generic, arguments, C name, and the functions its `inline` parameters receive |
| callees | for a copy, or for ordinary code, and a site: what is called there, a copy or a function, or C's operator |
| instances | each instance of a generic struct the program needs |
| type order | the definitions of the types headers, each after those it needs complete |

### One walk for needs, endless generics and the list

The walk goes depth-first over the copies, each once. It replaces `endless_copy`, `check_copies_of` and the
`CopyUse` records, which the checker no longer makes, and `Instances::copy_name`, `fits`, `endless_generic` and
`claim_copy`. The rules of plans `branching-copies-depth` and `endless-generic-naming` stay: an error of spec 8.5 is
found in as many steps as the chain is deep, is named by `endless_generic_of`, and hides a broken need of the same use;
the nearest broken need is reported for each use with concrete arguments. A copy found clean is not walked again for the
next use.

### The printer looks up, file by file

Which file prints which copy follows from what the file prints, so the printer keeps gathering that while it prints: a
name looked up in the list puts its copy into the file's own list, and its instances into the file's block. Nothing is
found there that the stage has not listed.[^per-file] A lookup that fails is an error, `internal error: …`, that names
the copy, and no C is written.

### `[[inline]]` in copies

A bound's method or an operator on a type parameter calls a function that only the copy decides, and an impl on one
instance may replace a generic impl's function. Both are known now before anything prints, so an `[[inline]]` statement
forces those calls too, by the checks every forced call has. The rejection "a function of an impl on one instance
replaces it here" goes, with its rule in spec 7.5.

### What goes away

The checker's second record of generic uses, `Instances` as a place where copies are found, `Program::instances`, the
errors in `src/backend/` apart from those about macro calls and files, and printing in `cove check`.

---

## Ordered Implementation Steps

Phase 1, list the copies:

1. `src/sema/copies.h`, `copies.cpp`: the walk of a body's uses, the list, its lookups. Needs, endless copies and names
   are checked there. The backend looks up.
2. Before the old way goes, a build that runs both compares them over `tests/run`, `tests/diagnostics`, `tests/errors`
   and `tests/std`, in debug, release and with `--tests`.

Phase 2, move the errors:

3. `TypeOrder` moves to `src/sema/type_order.cpp`, with the order of a module's declarations. The stage runs both,
   whatever errors came before.
4. A mocked C function in a static initializer (spec 7.9) is reported by the walk of the uses.
5. `[[inline]]` statements force what copies call.

Phase 3, stop printing in a check:

6. `cove check` prints the macro calls of each copy and of ordinary code, and nothing else.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/sema/copies.h`, `src/sema/copies.cpp`, `src/sema/type_order.h`, `src/sema/type_order.cpp` |
| Modify | `src/sema/check_copies.cpp`, `check_internal.h`, `check.cpp`, `check_inline.cpp`, `check_type.cpp`, `check_impl.cpp`, `index.cpp`, `src/program.h`, `src/main.cpp`, `src/backend/*` |
| Modify | `docs/spec/` (7.5), `architecture/` 4, 5 and 7, `.agents/ssot/` generics, generated-c, bounds-and-operator-traits |
| Create | tests in `tests/diagnostics/` and `tests/run/` |

## Expected Behaviour

Bugs, each with a test that fails first:

| Program | Today | Should |
|---|---|---|
| a struct that holds itself, beside an undeclared name | only the name is reported | both |
| `Box<int *>` and `Box<struct int_ptr>`, beside an undeclared name | only the name | both |
| the same for two copies and for a cycle of declarations | only the name | both |
| `struct H<T> { char a[sizeof(T)]; }` as `H<Box<int>>` | the C compiler rejects the C | builds and runs |

`[[inline]] return a < b;` on a `T: ops::Ord`: rejected today; forces the impl's `compare` in each copy.

Everything else prints what it printed: the generated C, but for the order of the instances' definitions, the
diagnostics and the index.

## Verification

The comparison of step 2; the comparison of the finished compiler with the start point's over the same programs; the
targeted checks `run/*`, `diagnostics/*`, `errors/*`, the project scripts on the index, queries, mocks and tests, std in
debug and release; `make lint`; CPU time, instructions and peak memory of `cove check --tests` on std before and after.

## Non-Goals

Diagnostics as records, smaller syntax tree nodes, a printer without its context in `active_instances`, operand rules,
the header reader, the index's format.

## Notes

[^per-file]: The review proposed that the stage also gives each module its lists. The stage would then have to repeat
    which declaration, definition and inline copy goes into which file, a rule that `emit_c.cpp` holds. Looking a copy up
    while printing keeps that rule in one place and the order of the copies as it is.
