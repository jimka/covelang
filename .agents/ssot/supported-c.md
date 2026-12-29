# Supported C

A Cove file holds a fixed list of C23 (spec 7.1); everything else is an error at its token or line that names the form to write, or says there is none; `#include` is rejected; an array length is judged by C23 6.6; a `#pragma` stays only inside a function body.

## Decisions

The user's decisions of 2026-12-03:

- The spec states the supported C as a positive list, which replaces "C23 plus" and the table of differences from C23. C headers read through `import c`, and what a header's macro expands to, stay full C.
- `#include` is an error in a `.cove` file. The message says to use `import c`, and to put a conditional include (`#ifdef _WIN32`, `__has_include`) in a C header that the module imports. The positional own-`#include` machinery is deleted, with its known gaps; a mid-file include is an edge case, and a C header plus `import c` meets the conditional and private needs.
- A `#pragma` at file scope, among declarations, an impl's or trait's items or a struct's members, is an error: it does not reach what Cove prints into the types header, the module's header or generic copies, so `#pragma pack` around a struct would silently change nothing. The message points to `[[gnu::packed]]` and `[[gnu::aligned(n)]]` for layout and to `cflags` for diagnostics. A `#pragma` inside a function body (OpenMP, `GCC unroll`, a diagnostic pragma) stays and is passed to C; it travels with the body into `inline` and generic copies.
- Redundant file-scope redeclarations, a prototype before the definition, a tentative definition again and an `extern` before the definition, are rejected.
- `_Float16`, `__bf16`, `__float128` and `_FloatN` are kept, as names only the compiler knows; `__int128` is kept (128-bit-integers.md).
- Variable-length arrays and variably modified types, `[*]` included, are rejected: "Never guess a run-time length from a constant Cove does not evaluate."
- Non-ASCII bytes in identifiers are rejected, until a later Unicode identifiers plan.
- `??=` is left off the list without deciding it, as spec section 9 keeps it open.
- `u8` string literals and character constants are on the list with their C23 meaning, `unsigned char` elements and value (user decision, 2026-12-04, replacing the rejection of 2026-12-03, made while clang 18, which typed them otherwise, was a compiler; string-literals-as-str.md).
- A length written with a header macro, object-like or a call, that reads a `const` object (`static const int k = 5;`, `#define K k`, `char b[K];`) is a fixed length: C makes a variable-length array of it, which would surprise, so the generated C makes the length a constant expression (user decision, 2026-12-24, replacing the gap accepted on 2026-12-03). The coordinator's rule for it: only where the value is known exactly at compile time, no volatile object, never a guess, else the error. The C compiler computes the length, `sizeof(struct { char length[__builtin_constant_p(0) ? (K) : 0]; })` (`Type::computed_length`, `computed_length_type`), around the whole length and not each macro: clang folds a `?:` on `__builtin_constant_p` wherever it can without side effects, and rejects a member's length that is not constant, so no variable length and no value of Cove's gets through, whatever arithmetic is around the macro. In a deferred statement's copy the length may still be another than the statement's as written, where a constant local hides a name of the expansion (deferred-statements.md). The macro is expanded once, which `__COUNTER__` and one that defines a tag need. Cove prints no value of its own, as its question may write an argument otherwise than the program has it. The decision covers the macro only: the object's own name, `char b[k]`, stays an error, for a header's `const` object and Cove's own.
- The lexer checks constants by hand-written scanning, not `std::regex`, so the port of the compiler to Cove meets plain code and std gets no regex module for it; once that swap has given every input the old answer, three faults of the old patterns are fixed in a step of their own: a hexadecimal floating constant without a digit, as `0xp1`, is an error, a `\u` or `\U` of too few digits in a character constant is an error, and a backslash-newline in a character constant brings no second error (user decision, 2026-12-15).

The user's decisions of 2026-12-18:

- `atomic`, `complex` and `bitint(N)` are Cove keywords that lower to `_Atomic`, `_Complex` and `_BitInt(N)`.
- The old spellings in Cove code are errors that say what to write, like `_Bool`, not warnings.
- The spelling for `_BitInt(N)` is `bitint(N)`, and `unsigned bitint(N)` for the unsigned type.
- No `weak_atomic` or other ordering qualifier: the operators on an `atomic` object keep C's sequentially consistent meaning. Explicit memory orders belong to std's planned atomics (ROADMAP's `std::thread` over `stdatomic.h`).

## Plan choices

Not the user's; open to change (`plans/implemented/supported-c.md`, 2026-12-03):

- Each rejection goes where its form is first recognisable: the lexer for characters, words, directives and literals, the parser for GNU and K&R forms, declaration shapes and attributes that change a type, the checker for array lengths, an `alignas` on a function and redeclarations.
- The lexer's rejections apply to a line the build skips too, as the file is the same in every build; they are errors, not fatal ones, so a file shows all of them, and `lex_module` then fails, so the build stops after lexing every module and no later stage meets the rejected text.
- One table of rejected words (`UNSUPPORTED_WORDS`); a word next to `::` is not looked up, so C23's `[[__gnu__::__const__]]` stays. The words that were C keywords Cove no longer takes left `KEYWORDS`, and their parser support went with them.
- `asm` is an ordinary name, as C23 has no `asm` keyword and clang 20 under `-std=c2x` reads it as one; only `__asm__` and `__asm` are rejected words.
- An array length is judged by C23 6.6's operand rules in the checker, each name by what resolution bound it to (`length_operand`); a header macro, its call and a name only the C compiler knows by libclang's answer whether an array of that length is constant or variable (`constant_answer`, plan c-macro-initializers). Where the question is not exactly the program's (`MacroQuestion::told_exactly`), or cannot be asked, as in a generic body, the length is computed as above and the C compiler judges it where it stands, so once per copy of a generic function, for its own types. There is no warning, as the build then gives the exact answer.
- Parentheses around a declarator's name are reported only where the declarator must name, so a parameter's `int (T)` stays a function type.
- `auto` with a type is an error; after `auto`, a name is the declarator's unless it is a type, which also lets a file-scope `auto x = 1;` parse.
- A universal character name of too few digits in any character constant, not only a `u8` one, is Cove's own error, checked before the `u8` and several-characters checks, while other invalid escapes, as `'\q'`, `'\8'` and `'\x'`, stay the C compiler's; a character constant is judged, and quoted, with its backslash-newlines joined (`plans/implemented/lexer-constant-scanning.md`, 2026-12-15).
- The attributes accepted without a prefix are the `Attribute` and `CoveAttribute` entries of `WORDS` (`src/lex/words.h`), the table hover explains them from, so the parser keeps no list of its own (plan keyword-hover-docs, 2026-12-15).

`plans/implemented/lowercase-c-keywords.md`, 2026-12-18:

- `_Atomic`, `_Complex` and `_BitInt` are entries of `UNSUPPORTED_WORDS` with a message of their own, "is C's spelling", since `_Complex` and `_BitInt` are not C11's.
- `builtin_spelling` and `qualifiers_text` take a `Spelling`, with no default: Cove's for messages, hover and mangled names, C's for the generated C.
- Both C forms of `atomic` stay: the qualifier `atomic int *p` and the specifier `atomic(int *) p`.
- A module, function or variable cannot be named `atomic`, as a keyword names nothing, so std's atomics need another name, such as `Atomic<T>`. Plan `std-thread` gave them functions instead, `thread::load` to `thread::fence` ([std-thread.md](std-thread.md)).

From the small-review-fixes plan (`plans/implemented/small-review-fixes.md`, 2026-12-26), not the user's and open to change: at most 10,000 levels of nesting, each link of a chain a level (spec 7.1), one number for every kind, as a program with a `+` or `else if` chain of thousands is generated by tools and compiles, and the stack for it is asked for with `setrlimit`, not by walking each kind of chain without recursion in every stage, nor by a thread with a stack of its own, which would give malloc a second arena.

Plan choices, open to change (`plans/implemented/third-review-fixes.md`):

- `typedef const struct X X;` at file scope is an error, not a second type name whose qualifier only the bare name `X` has, as in C: the two names are one symbol, which impls, `Self`, type arguments and the generated C read.

Plan choices, not the user's and open to change (plan `run-tsan-and-messages`, 2026-12-29; the user asked for the fix, wording and design are the plan's): a string or an address in a `constexpr` object's initializer, at any depth of its lists and also as a `Str` or a slice, is Cove's error, once per object, at the first such value. It says to replace the word `constexpr`, by `const` in a function and by `static const` at file scope, where a `constexpr` object is `static`. It leaves out `const` where the object is a pointer or an array of them, since that `const` would be the pointee's, and where the declaration has one.

## Known gaps

- A parenthesized parameter name, `void f(int (x))` with `x` no type, is not reported, as a parameter's parentheses may hold a function type's parameter (`gap:parenthesized-parameter-name`) (stopping rule: rare).
- `#warning` is shown by the C compiler at the build only, not by `cove check` (`gap:warning-line-shown-by-a-build-only`).
- A `#pragma` inside a function body is passed to C unchecked (`gap:pragma-in-a-body`).
- Where a `#pragma` stands is judged on the lines the build keeps, as the parser decides it, so a file-scope `#pragma` under an `#if` the build skips is not reported until a build keeps it (`gap:pragma-on-a-skipped-line`) (stopping rule: an exact verdict across configurations needs a brace walk over every line, and cannot tell where conditionals unbalance the braces).
- An array length that C23 6.6 allows but Cove's operand rules do not follow is a false error: a cast of a floating constant, `int a[(int)(2.5)];`, and a member of a `constexpr` struct, `int a[s.n];` (`gap:length-that-c-allows`) (review of supported-c; rare, left by the 2026-12-03 stopping rule).
- A C header's name spelled `atomic`, `complex` or `bitint`, like one spelled as any Cove keyword, cannot be named in Cove: a use is a parse error such as `expected an expression, found 'atomic'` (`gap:c-name-spelled-as-a-keyword`). No system header declares one; `complex.h`'s `complex` is a macro for the same type (stopping rule: rare).
- Where the hard limit of the stack is below 128 MB (`ulimit -Hs`), a program nested thousands of levels deep, but within spec 7.1's limit, can still end cove by a signal.
- Structs nested thousands deep in one another, and calls tens of thousands deep before their error, are slow to check.
- An address in a `constexpr` initializer that Cove does not recognize is left to the C compiler, whose error, "constexpr pointer initializer is not null", stands at the Cove line but at the build only: a header's macro for a string, `?:` between addresses (`gap:address-in-constexpr-left-to-c`), an integer cast to a pointer, a compound literal's address, `1 + "abc"`, `&*p` and `__func__` (plan `run-tsan-and-messages`, stopping rule: rare, and nothing wrong is built).
