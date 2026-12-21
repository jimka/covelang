# Cove Language Specification

Oct 21, 2026 · Jimmy Karlsson

The specification has nine numbered sections. Section 1 and the introduction of section 7 follow the list. Sections 2 to 6, 8 and 9 are a page each, and section 7 has a page for each of its subsections. A rule cited by its number, as in "(spec 7.4)" in a compiler message, is listed under the page that holds it.

- [2. Modules](spec/2-modules.md)
    - [2.1 Placement rule](spec/2-modules.md#21-placement-rule)
    - [2.2 Visibility](spec/2-modules.md#22-visibility)
    - [2.3 Namespace and cycles](spec/2-modules.md#23-namespace-and-cycles)
    - [2.4 C headers and the preprocessor](spec/2-modules.md#24-c-headers-and-the-preprocessor)
    - [2.5 Qualified names](spec/2-modules.md#25-qualified-names)
    - [2.6 Finding modules](spec/2-modules.md#26-finding-modules)
    - [2.7 Target files](spec/2-modules.md#27-target-files)
    - [2.8 Documenting C names](spec/2-modules.md#28-documenting-c-names)
- [3. Impl blocks and traits](spec/3-impl-blocks-and-traits.md)
    - [3.1 Methods and static functions](spec/3-impl-blocks-and-traits.md#31-methods-and-static-functions)
    - [3.2 Inherent impls](spec/3-impl-blocks-and-traits.md#32-inherent-impls)
    - [3.3 Traits](spec/3-impl-blocks-and-traits.md#33-traits)
    - [3.4 Calls](spec/3-impl-blocks-and-traits.md#34-calls)
    - [3.5 Impls across modules](spec/3-impl-blocks-and-traits.md#35-impls-across-modules)
    - [3.6 Symbol names](spec/3-impl-blocks-and-traits.md#36-symbol-names)
    - [3.7 Impls on C structs](spec/3-impl-blocks-and-traits.md#37-impls-on-c-structs)
    - [3.8 Impls on built-in and pointer types](spec/3-impl-blocks-and-traits.md#38-impls-on-built-in-and-pointer-types)
- [4. Member access and auto-deref](spec/4-member-access-and-auto-deref.md)
    - [4.1 Rules](spec/4-member-access-and-auto-deref.md#41-rules)
    - [4.2 The arrow operator](spec/4-member-access-and-auto-deref.md#42-the-arrow-operator)
    - [4.3 Null pointers](spec/4-member-access-and-auto-deref.md#43-null-pointers)
    - [4.4 Null-safe access](spec/4-member-access-and-auto-deref.md#44-null-safe-access)
- [5. Composition](spec/5-composition.md)
    - [5.1 Syntax](spec/5-composition.md#51-syntax)
    - [5.2 Lookup rules](spec/5-composition.md#52-lookup-rules)
    - [5.3 Promoted methods](spec/5-composition.md#53-promoted-methods)
    - [5.4 No overriding](spec/5-composition.md#54-no-overriding)
    - [5.5 Initializers](spec/5-composition.md#55-initializers)
    - [5.6 Conversions](spec/5-composition.md#56-conversions)
- [6. Return values](spec/6-return-values.md)
    - [6.1 Must-use results](spec/6-return-values.md#61-must-use-results)
    - [6.2 Multiple return values](spec/6-return-values.md#62-multiple-return-values)
    - [6.3 Destructuring](spec/6-return-values.md#63-destructuring)
    - [6.4 Where a multi-value call may appear](spec/6-return-values.md#64-where-a-multi-value-call-may-appear)
- [7. Compatibility and lowering](#7-compatibility-and-lowering)
    - [7.1 Supported C](spec/7-1-supported-c.md)
    - [7.2 Definitions end at the closing brace](spec/7-2-definitions-end-at-the-closing-brace.md)
    - [7.3 One declarator per declaration](spec/7-3-one-declarator-per-declaration.md)
    - [7.4 Lowering](spec/7-4-lowering.md)
    - [7.5 Inlining](spec/7-5-inlining.md)
    - [7.6 Named variadic parameters](spec/7-6-named-variadic-parameters.md)
    - [7.7 String literals as Str](spec/7-7-string-literals-as-str.md)
    - [7.8 Tests](spec/7-8-tests.md)
    - [7.9 Mocks and statics in tests](spec/7-9-mocks-and-statics-in-tests.md)
    - [7.10 128-bit integers](spec/7-10-128-bit-integers.md)
    - [7.11 Vector types](spec/7-11-vector-types.md)
    - [7.12 Deferred statements](spec/7-12-deferred-statements.md)
    - [7.13 Exact parameters](spec/7-13-exact-parameters.md)
    - [7.14 Arrays as slices](spec/7-14-arrays-as-slices.md)
    - [7.15 Default arguments](spec/7-15-default-arguments.md)
    - [7.16 Named arguments](spec/7-16-named-arguments.md)
    - [7.17 Matrix types](spec/7-17-matrix-types.md)
    - [7.18 Copies per instruction set](spec/7-18-copies-per-instruction-set.md)
- [8. Generics](spec/8-generics.md)
    - [8.1 Generic functions](spec/8-generics.md#81-generic-functions)
    - [8.2 Generic structs](spec/8-generics.md#82-generic-structs)
    - [8.3 Type arguments](spec/8-generics.md#83-type-arguments)
    - [8.4 Checking generic bodies](spec/8-generics.md#84-checking-generic-bodies)
    - [8.5 Lowering](spec/8-generics.md#85-lowering)
    - [8.6 Generic impls](spec/8-generics.md#86-generic-impls)
    - [8.7 Bounds](spec/8-generics.md#87-bounds)
    - [8.8 Operator traits](spec/8-generics.md#88-operator-traits)
- [9. Open questions](spec/9-open-questions.md)

## 1. Overview

Cove is the C of section 7.1 plus seven additions: file-level modules, impl blocks and traits that attach functions to struct types, automatic pointer dereferencing on member access, struct composition with member promotion, must-use return values by default, multiple return values, and generic functions, structs and impls, with trait bounds and operator traits. What this document does not specify means what ISO C23 says. This document states the rules; the [design rationale](rationale.md) explains why each feature is shaped as it is.

**Goals**

- Every addition lowers to plain C with no runtime support and no hidden allocation.
- C interop stays zero-cost: same ABI, same layout, callable from and to C.
- Most valid C remains valid Cove (see section 7 for exceptions).

**Non-goals (v0)**

- Dynamic dispatch, exceptions, garbage collection.
- Replacing the C preprocessor beyond what modules require.

File extension: `.cove`. Compiler command: `cove`. Repository: `covelang`.

## 7. Compatibility and lowering

Section 7.1 lists the C a Cove file holds; the rest of this section gives the rules Cove adds to it and how it lowers.
