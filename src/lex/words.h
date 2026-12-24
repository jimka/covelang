// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace cove {

/** What a word of WORDS is, which decides how it is looked up. */
enum class WordKind : uint8_t {
    Keyword,            // a word of the lexer's KEYWORDS
    ImportWord,         // `c`, `as`, `pkg` or `link`, a word only in an import or export line
    Attribute,          // a C23 standard attribute, by its name with `__name__` unwrapped
    CoveAttribute,      // one of Cove's attributes, by its only spelling
    CompilerAttribute,  // a prefixed attribute, `gnu::format`; the empty name stands for every other
    Builtin,            // a clang builtin, by its name; the empty name stands for every other
};

/** A keyword, attribute or clang builtin and what hover shows for it. */
struct Word {
    WordKind kind;
    std::string_view name;
    std::string_view text;          // paragraphs separated by '\n', the last starting with "See: "
    std::string_view example = {};  // Cove code between two '\n', shown in a fence before the See: paragraph
    bool runs = true;               // whether make test runs the example; one it only compiles is labelled so
};

/** Every keyword, import-line word, attribute and clang builtin with the explanation hover and completion show. */
inline constexpr auto WORDS = std::to_array<Word>({
    {WordKind::Keyword, "alignas",
     "`alignas` gives an object or a member a stricter alignment: `alignas(16) float lanes[4];`. Its operand is a "
     "type, whose alignment it takes, or an integer constant expression.\n"
     "It cannot make the alignment weaker than the type's own. Cove takes it on an object or a member only, not on "
     "a function or the type of a compound literal.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.6, alignment specifier."},
    {WordKind::Keyword, "alignof",
     "`alignof(T)` is the alignment of the type `T` in bytes, a constant of type `size_t`.\n"
     "Cove takes a type only. For a value `x`, write `alignof(typeof(x))`.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.5.4.4, the sizeof and alignof operators."},
    {WordKind::Keyword, "auto",
     "`auto` without a type declares a variable whose type is that of its initializer: `auto n = count(list);`.\n"
     "Cove takes `auto` only without a type, so `auto int x;` is an error. A variable that its module's header "
     "declares, an exported file-scope one, needs its type written, as only its definition has the initializer.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); [spec "
     "7.4](https://covelang.org/spec/7-4-lowering/); C23 6.7.10, type inference; C23 6.7.2, storage-class "
     "specifiers."},
    {WordKind::Keyword, "bool",
     "`bool` is the boolean type, whose values are `false` and `true`. A value converted to `bool` is `false` if "
     "it compares equal to 0 and `true` otherwise.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.3, type specifiers; C23 6.2.5, types."},
    {WordKind::Keyword, "break",
     "`break` ends the innermost `while`, `do`, `for` or `switch` that holds it, and control goes on after that "
     "statement.\n"
     "Leaving a block runs that block's pending `defer` statements, latest first. A deferred statement cannot hold "
     "a `break` that leaves it.\n"
     "See: [spec 7.12](https://covelang.org/spec/7-12-deferred-statements/); C23 6.8.7.4, the break statement."},
    {WordKind::Keyword, "case",
     "`case` labels a statement of a `switch` with an integer constant expression. The `switch` jumps to the "
     "`case` whose value equals its controlling expression's converted value.\n"
     "Two `case` labels of one `switch` cannot have the same value. A `case` cannot jump into the scope of a "
     "`defer` from outside it, and a deferred statement cannot hold a `case` of a `switch` outside it.\n"
     "See: [spec 7.12](https://covelang.org/spec/7-12-deferred-statements/); C23 6.8.2, labeled statements; C23 "
     "6.8.5.3, the switch statement."},
    {WordKind::Keyword, "char",
     "`char` is the type of a character, one byte. Whether a plain `char` is signed is the platform's choice; "
     "`signed char` and `unsigned char` state the sign.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.3, type specifiers; C23 6.2.5, types."},
    {WordKind::Keyword, "const",
     "`const` qualifies a type: an object or lvalue of a `const` type cannot be modified through it.\n"
     "After a method's parameter list, `int len() const`, it makes a const method, whose `self` is a pointer to "
     "`const`; such a method can be called on a `const` value. `const` on a static function is an error.\n"
     "See: [spec 3.1](https://covelang.org/spec/3-impl-blocks-and-traits/#31-methods-and-static-functions); C23 "
     "6.7.4, type qualifiers."},
    {WordKind::Keyword, "constexpr",
     "`constexpr` declares an object whose value is a constant: its initializer is a constant expression, and the "
     "object may stand wherever a constant may, as an array length.\n"
     "A file-scope `constexpr` object is `static`, as its internal linkage in C makes it, so other modules cannot "
     "name it. A constant in Cove is a `constexpr` object or an enumerator, as a Cove file defines no macros.\n"
     "See: [spec 2.2](https://covelang.org/spec/2-modules/#22-visibility); [spec "
     "2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [spec "
     "7.4](https://covelang.org/spec/7-4-lowering/); C23 6.7.2, storage-class specifiers."},
    {WordKind::Keyword, "continue",
     "`continue` ends the current iteration of the innermost `while`, `do` or `for`: control goes to the end of "
     "its body, and the loop tests its condition again.\n"
     "Leaving a block runs that block's pending `defer` statements, latest first. A deferred statement cannot hold "
     "a `continue` that leaves it.\n"
     "See: [spec 7.12](https://covelang.org/spec/7-12-deferred-statements/); C23 6.8.7.3, the continue statement."},
    {WordKind::Keyword, "default",
     "`default` labels the statement of a `switch` that runs when no `case` value matches its controlling "
     "expression. A `switch` has at most one.\n"
     "A `default` cannot jump into the scope of a `defer` from outside it, and a deferred statement cannot hold "
     "the `default` of a `switch` outside it.\n"
     "See: [spec 7.12](https://covelang.org/spec/7-12-deferred-statements/); C23 6.8.2, labeled statements; C23 "
     "6.8.5.3, the switch statement."},
    {WordKind::Keyword, "do",
     "`do` starts a loop that runs its body, then tests the condition after `while`: `do { … } while (n > 0);`. "
     "The body runs at least once.\n"
     "The loop repeats while the condition compares unequal to 0.\n"
     "See: C23 6.8.6.3, the do statement."},
    {WordKind::Keyword, "double",
     "`double` is the real floating type at least as precise as `float`. `long double` is the widest real floating "
     "type, and `double complex` a complex type.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.3, type specifiers; C23 6.2.5, types."},
    {WordKind::Keyword, "else",
     "`else` gives an `if` the statement that runs when its condition compares equal to 0.\n"
     "An `else` belongs to the nearest `if` before it that has none.\n"
     "See: C23 6.8.5.2, the if statement."},
    {WordKind::Keyword, "enum",
     "`enum` defines an enumeration: a type and its named integer constants, `enum Color { RED, GREEN, BLUE }`. A "
     "type after a colon fixes the underlying type: `enum Small : unsigned char { A, B }`.\n"
     "A definition ends at its `}`, and a named one takes no declarators after it. A tag declared in Cove is a "
     "type name: `Color c;` means `enum Color c;`. A value of the enum computes as its underlying type, the fixed "
     "one, else the one clang chooses.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); [spec "
     "7.2](https://covelang.org/spec/7-2-definitions-end-at-the-closing-brace/); [spec "
     "7.4](https://covelang.org/spec/7-4-lowering/); C23 6.7.3.3, enumeration specifiers."},
    {WordKind::Keyword, "extern",
     "`extern` declares a name with external linkage, whose definition is elsewhere.\n"
     "A file-scope name is declared once in its module, so an `extern` before the definition is an error: a name "
     "may be used before its declaration. Cove takes `extern` declarations in a block.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.2, storage-class specifiers; C23 6.2.2, "
     "linkages of identifiers."},
    {WordKind::Keyword, "false",
     "`false` is the constant 0 of type `bool`.\n"
     "See: C23 6.4.4.6, predefined constants."},
    {WordKind::Keyword, "float",
     "`float` is the narrowest real floating type. `float<4>` is a vector of four `float` lanes, `float<4,4>` a "
     "matrix of four such columns, and `float complex` a complex type.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.3, type specifiers; C23 6.2.5, types."},
    {WordKind::Keyword, "for",
     "`for (init; condition; step)` runs its body while the condition compares unequal to 0, evaluating `step` "
     "after each iteration. `init` is an expression or a declaration, whose names are in scope in the loop only.\n"
     "Each clause may be left out; a missing condition is true.\n"
     "See: C23 6.8.6.4, the for statement."},
    {WordKind::Keyword, "goto",
     "`goto label;` jumps to the statement with that label in the same function.\n"
     "A jump that leaves the scope of a `defer`, also backward to before it, runs the deferred statement. A `goto` "
     "cannot jump into such a scope from outside it, and a deferred statement holds no labels, so no `goto` either.\n"
     "See: [spec 7.12](https://covelang.org/spec/7-12-deferred-statements/); C23 6.8.7.2, the goto statement."},
    {WordKind::Keyword, "if",
     "`if (condition)` runs its statement when the condition compares unequal to 0, and the statement after its "
     "`else`, if any, otherwise.\n"
     "The condition has a scalar type.\n"
     "See: C23 6.8.5.2, the if statement."},
    {WordKind::Keyword, "inline",
     "`inline` on a function is a hint to inline its calls. An exported `inline` function gets a copy of its body "
     "in its module's header, which every call in any module calls, and which the C compiler may inline.\n"
     "An exported `inline` function's body may not define a `static` local that is not `const`, nor use a `static` "
     "function or variable of its module but a `constexpr` object its types header defines. On a parameter of a "
     "generic function, `inline` gives each function passed to it a copy of the generic of its own. `[[inline]]` "
     "before a statement forces inlining instead.\n"
     "See: [spec 7.5](https://covelang.org/spec/7-5-inlining/); [spec "
     "8.1](https://covelang.org/spec/8-generics/#81-generic-functions); C23 6.7.5, function specifiers."},
    {WordKind::Keyword, "int",
     "`int` is the signed integer type of the platform's natural width, at least 16 bits. With `short`, `long`, "
     "`signed` and `unsigned` it names the other standard integer types, as `unsigned int` and `long long int`.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.3, type specifiers; C23 6.2.5, types."},
    {WordKind::Keyword, "long",
     "`long` names the wider standard integer types: `long` of at least 32 bits and `long long` of at least 64, "
     "with `unsigned` before them for the unsigned ones. `long double` is the widest real floating type.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.3, type specifiers; C23 6.2.5, types."},
    {WordKind::Keyword, "nullptr",
     "`nullptr` is the null pointer constant, of type `nullptr_t`. It converts to every pointer type as a null "
     "pointer, and to `bool` as `false`.\n"
     "See: C23 6.4.4.6, predefined constants."},
    {WordKind::Keyword, "restrict",
     "`restrict` qualifies a pointer: while the pointer is in scope, an object it reaches and that is modified is "
     "accessed only through it. The C compiler optimizes by that promise, which the program keeps.\n"
     "`restrict` qualifies only a pointer to an object type.\n"
     "See: C23 6.7.4, type qualifiers; C23 6.7.4.2, formal definition of restrict."},
    {WordKind::Keyword, "return",
     "`return` ends the function, with the value after it converted to the return type as if by assignment. A "
     "`void` function's `return` has no value.\n"
     "In a function with a return type list, `return a, b;` returns one value per type, in order, and `return "
     "g();` returns the values of a call with the same types. The value is computed and converted before the "
     "pending `defer` statements run, latest first.\n"
     "See: [spec 6.2](https://covelang.org/spec/6-return-values/#62-multiple-return-values); [spec "
     "7.12](https://covelang.org/spec/7-12-deferred-statements/); C23 6.8.7.5, the return statement."},
    {WordKind::Keyword, "short",
     "`short` is a signed integer type of at least 16 bits, and `unsigned short` its unsigned type.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.3, type specifiers; C23 6.2.5, types."},
    {WordKind::Keyword, "signed",
     "`signed` makes an integer type signed: `signed char`, or alone `int`. A signed type uses two's complement.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.3, type specifiers; C23 6.2.5, types."},
    {WordKind::Keyword, "sizeof",
     "`sizeof` is the size in bytes of a value's type or of a type in parentheses, a constant of type `size_t`: "
     "`sizeof(Point)`, `sizeof buffer`. An array's size counts every element.\n"
     "The value operand is not evaluated, as Cove has no variable-length arrays.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.5.4.4, the sizeof and alignof operators."},
    {WordKind::Keyword, "static",
     "At file scope, `static` keeps a declaration in its module: other modules cannot name it. In a block it gives "
     "a variable static storage, one object for the whole program run.\n"
     "In an impl or a trait, `static` marks a function without `self`, called as `T::f()`, and does not mean "
     "private. In an array parameter, `int a[static 4]`, it promises at least that many elements.\n"
     "See: [spec 2.2](https://covelang.org/spec/2-modules/#22-visibility); [spec "
     "3.1](https://covelang.org/spec/3-impl-blocks-and-traits/#31-methods-and-static-functions); C23 6.2.2, "
     "linkages of identifiers; C23 6.7.2, storage-class specifiers."},
    {WordKind::Keyword, "static_assert",
     "`static_assert(condition, \"message\")` stops the build when the integer constant expression `condition` is "
     "0, and reports the message. The message may be left out.\n"
     "It may stand at file scope, in a block or among a struct's members. Its condition may name a type or a "
     "constant declared later or in another module.\n"
     "See: [spec 2.3](https://covelang.org/spec/2-modules/#23-namespace-and-cycles); C23 6.7.12, static assertions."},
    {WordKind::Keyword, "struct",
     "`struct` defines a structure, a type of named members laid out in order: `struct Point { float x; float y; "
     "}`.\n"
     "A definition ends at its `}`, and a named one takes no declarators after it. A tag declared in Cove is a "
     "type name: `Point p;` means `struct Point p;`. Impls give a struct methods, and `compose` promotes a member "
     "struct's members.\n"
     "See: [spec 7.2](https://covelang.org/spec/7-2-definitions-end-at-the-closing-brace/); C23 6.7.3.2, structure "
     "and union specifiers."},
    {WordKind::Keyword, "switch",
     "`switch (value)` jumps to the `case` label of its body whose constant equals the integer `value`, else to "
     "its `default` label, else past its body. Execution goes on through later labels until a `break`.\n"
     "A `case` or `default` cannot jump into the scope of a `defer` from outside it.\n"
     "See: [spec 7.12](https://covelang.org/spec/7-12-deferred-statements/); C23 6.8.5.3, the switch statement."},
    {WordKind::Keyword, "thread_local",
     "`thread_local` gives a variable thread storage duration: each thread has its own object, alive while the "
     "thread runs.\n"
     "A deferred statement cannot declare a `thread_local` variable.\n"
     "See: [spec 7.12](https://covelang.org/spec/7-12-deferred-statements/); C23 6.7.2, storage-class specifiers."},
    {WordKind::Keyword, "true",
     "`true` is the constant 1 of type `bool`.\n"
     "See: C23 6.4.4.6, predefined constants."},
    {WordKind::Keyword, "typedef",
     "`typedef` declares a name for a type: `typedef unsigned long Size;` makes `Size` mean `unsigned long`. It "
     "names the type and makes no new one.\n"
     "A declaration has one declarator in Cove, so a `typedef` declares one name.\n"
     "See: [spec 7.3](https://covelang.org/spec/7-3-one-declarator-per-declaration/); C23 6.7.9, type definitions."},
    {WordKind::Keyword, "typeof",
     "`typeof(x)` is the type of the value or type `x`, its qualifiers included: `typeof(count) total;`.\n"
     "A value operand is not evaluated.\n"
     "See: C23 6.7.3.6, typeof specifiers."},
    {WordKind::Keyword, "typeof_unqual",
     "`typeof_unqual(x)` is the type of the value or type `x` without its qualifiers: for a `const int` value it "
     "is `int`.\n"
     "A value operand is not evaluated.\n"
     "See: C23 6.7.3.6, typeof specifiers."},
    {WordKind::Keyword, "union",
     "`union` defines a union, a type whose members share one storage, at least as large as its largest member: "
     "`union Number { int i; float f; }`.\n"
     "A definition ends at its `}`, and a named one takes no declarators after it. A tag declared in Cove is a "
     "type name: `Number n;` means `union Number n;`.\n"
     "See: [spec 7.2](https://covelang.org/spec/7-2-definitions-end-at-the-closing-brace/); C23 6.7.3.2, structure "
     "and union specifiers."},
    {WordKind::Keyword, "unsigned",
     "`unsigned` makes an integer type unsigned: `unsigned char`, `unsigned long`, or alone `unsigned int`. "
     "Unsigned arithmetic wraps around, modulo 2 to the power of the type's width.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.3, type specifiers; C23 6.2.5, types."},
    {WordKind::Keyword, "void",
     "`void` is the type of no value: a function returning `void` returns nothing, and `f(void)` takes no "
     "arguments.\n"
     "`void *` points to an object of any type, and converts to and from every object pointer type. A cast to "
     "`void` discards a value, also a must-use result.\n"
     "See: [spec 6.1](https://covelang.org/spec/6-return-values/#61-must-use-results); C23 6.7.3, type specifiers; "
     "C23 6.2.5, types."},
    {WordKind::Keyword, "volatile",
     "`volatile` qualifies a type whose objects may change in ways the program does not see, as a device's "
     "register. Every read and write of a `volatile` object happens as the program states it.\n"
     "See: C23 6.7.4, type qualifiers."},
    {WordKind::Keyword, "while",
     "`while (condition)` runs its body while the condition compares unequal to 0, testing it before each "
     "iteration. After a `do` body, it gives the condition tested after each iteration.\n"
     "See: C23 6.8.6.2, the while statement; C23 6.8.6.3, the do statement.",
     R"cove(
import std::libc::assert;

int n = 40;
int halvings = 0;

while (n > 1) {
    n /= 2;
    halvings++;
}

assert(halvings == 5);
)cove"},
    {WordKind::Keyword, "atomic",
     "`atomic int`, a qualifier, or `atomic(T)`, a specifier, makes an atomic type: reads and writes of its objects "
     "are atomic, and so are the compound assignments, increments and decrements on them, each sequentially "
     "consistent. `atomic int *p` is a pointer to an atomic `int`, and `atomic(int *) p` an atomic pointer.\n"
     "It is C's `_Atomic`, which the generated C writes. For another memory order, call the `_explicit` functions of "
     "`stdatomic.h`.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); C23 6.7.3.5, atomic type specifiers; C23 6.7.4, "
     "type qualifiers."},
    {WordKind::Keyword, "bitint",
     "`bitint(N)` is a signed integer type of exactly `N` bits, and `unsigned bitint(N)` an unsigned one: C's "
     "`_BitInt(N)`.\n"
     "In Cove `N` is a decimal literal, at least 2 for a signed type and 1 for an unsigned one. A bit-precise type "
     "is not promoted, so `bitint(8) + bitint(8)` is `bitint(8)`. No impl attaches to it.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); [spec "
     "7.10](https://covelang.org/spec/7-10-128-bit-integers/); C23 6.7.3, type specifiers; C23 6.2.5, types."},
    {WordKind::Keyword, "complex",
     "`complex` makes a complex type of a real floating type, `float complex`, `double complex` or `long double "
     "complex`: C's `_Complex`.\n"
     "A complex operand makes the result complex, of the higher real type. A complex type has no `<`, so no "
     "`ops::Ord`, and no impl attaches to it.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); [spec "
     "7.10](https://covelang.org/spec/7-10-128-bit-integers/); C23 6.7.3, type specifiers; C23 6.2.5, types."},
    {WordKind::Keyword, "import",
     "`import` at the top of a file makes another module usable: `import net::http;` binds `http`, and "
     "`http::get()` names its declarations. `import c \"header.h\";` reads a C header's declarations.\n"
     "Imports come before the export lines, and both before any declaration or preprocessor line. `as` renames the "
     "module, and a list in braces, `{ n, m as z }` or `{ * }`, makes its names usable unqualified.\n"
     "See: [spec 2.1](https://covelang.org/spec/2-modules/#21-placement-rule); [spec "
     "2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [spec "
     "2.5](https://covelang.org/spec/2-modules/#25-qualified-names)."},
    {WordKind::Keyword, "impl",
     "`impl T { … }` attaches functions to the type `T`, an inherent impl, and `impl Tr for T { … }` implements "
     "the trait `Tr` for it. Each call lowers to a direct call of a C function.\n"
     "A function in an impl is a method, with an implicit `self`, unless it is `static`. A trait impl defines "
     "every function of its trait, with matching signatures, and a type implements a trait at most once. `impl<T> "
     "S<T>` attaches functions to every instance of a generic struct.\n"
     "See: [spec 3.2](https://covelang.org/spec/3-impl-blocks-and-traits/#32-inherent-impls); [spec "
     "3.3](https://covelang.org/spec/3-impl-blocks-and-traits/#33-traits); [spec "
     "8.6](https://covelang.org/spec/8-generics/#86-generic-impls)."},
    {WordKind::Keyword, "trait",
     "`trait Tr { … }` declares a set of methods and static functions that a type provides through `impl Tr for "
     "T`. A trait also serves as a bound on a type parameter, as `T: Tr`.\n"
     "Traits are checked when compiling only: there are no default method bodies or trait objects, and each call "
     "is a direct call.\n"
     "See: [spec 3.3](https://covelang.org/spec/3-impl-blocks-and-traits/#33-traits)."},
    {WordKind::Keyword, "compose",
     "`compose T name;` in a struct body declares a member whose fields and methods are promoted into the "
     "enclosing struct: with `compose Shape base;`, `c.x` means `c.base.x` and `c.move()` calls `Shape`'s `move` "
     "with `&c.base`.\n"
     "The shallowest member of a name wins, and two at the same depth are an error where used. A struct can shadow "
     "a promoted method for its own callers, but the composed struct's methods still call their own. Static "
     "functions are not promoted, and the struct does not implement a trait because a composed struct does.\n"
     "See: [spec 5](https://covelang.org/spec/5-composition/)."},
    {WordKind::Keyword, "self",
     "`self` is the implicit first parameter of a method: a pointer to the value the method was called on, of type "
     "`T *` in an impl of `T`, and `const T *` in a const method.\n"
     "A static function has no `self`. `.` dereferences it automatically, so `self.x` reads the field `x`.\n"
     "See: [spec 3.1](https://covelang.org/spec/3-impl-blocks-and-traits/#31-methods-and-static-functions); [spec "
     "4](https://covelang.org/spec/4-member-access-and-auto-deref/)."},
    {WordKind::Keyword, "Self",
     "`Self` names the implementing type inside an impl or a trait: `static Self zero();`.\n"
     "In a trait impl, the trait's `Self` is replaced by the type implemented for. In a generic impl, `impl<T> "
     "S<T>`, `Self` is `S<T>` and takes no type arguments of its own.\n"
     "See: [spec 3.1](https://covelang.org/spec/3-impl-blocks-and-traits/#31-methods-and-static-functions); [spec "
     "8.6](https://covelang.org/spec/8-generics/#86-generic-impls)."},
    {WordKind::Keyword, "__int128",
     "`__int128` is the GCC and Clang spelling of the 128-bit integer types: `__int128` and `signed __int128` are "
     "`int128_t`, and `unsigned __int128` is `uint128_t`.\n"
     "It combines with no other type keyword, and diagnostics and the generated C name the type `int128_t` or "
     "`uint128_t`.\n"
     "See: [spec 7.10](https://covelang.org/spec/7-10-128-bit-integers/)."},
    {WordKind::Keyword, "int128_t",
     "`int128_t` is the built-in signed integer type of 128 bits, ranked above `long long`. It needs no import, "
     "and declaring the name is an error.\n"
     "No literal has a 128-bit type: write a wider constant as a cast and a shift, `(int128_t)1 << 100`.\n"
     "See: [spec 7.10](https://covelang.org/spec/7-10-128-bit-integers/)."},
    {WordKind::Keyword, "uint128_t",
     "`uint128_t` is the built-in unsigned integer type of 128 bits, ranked above `unsigned long long`. It needs "
     "no import, and declaring the name is an error.\n"
     "No literal has a 128-bit type: write a wider constant as a cast and a shift, `(uint128_t)1 << 100`.\n"
     "See: [spec 7.10](https://covelang.org/spec/7-10-128-bit-integers/)."},
    {WordKind::Keyword, "defer",
     "`defer` before a statement postpones it until control leaves the block that holds the `defer`: at the "
     "block's closing `}`, or by a `return`, `break`, `continue` or `goto` that leaves it.\n"
     "Deferred statements run in the reverse order of their `defer`s, and a call that does not return, as `exit`, "
     "skips them. A `defer` is an item of a block; it cannot be the body of `if`, `else`, a loop or a `case`. "
     "While it is pending, declaring a name its statement uses is an error.\n"
     "See: [spec 7.12](https://covelang.org/spec/7-12-deferred-statements/)."},
    {WordKind::Keyword, "export",
     "`export` after the imports passes on what an import line brings: `export a::b;` a module, `export c \"h\";` "
     "a C header's names, and `export { n, m::k };` the listed names. An export line imports nothing itself.\n"
     "Every top-level declaration not marked `static` is exported already. Importers reach what a module passes on "
     "as `m::name`, and a C name also unqualified.\n"
     "See: [spec 2.2](https://covelang.org/spec/2-modules/#22-visibility)."},
    {WordKind::ImportWord, "c",
     "`c` after `import` names a C header: `import c \"header.h\";` reads its declarations through Clang and makes "
     "them visible in the module, typed. After `export`, `export c \"header.h\";` passes them on to the module's "
     "importers.\n"
     "A module's headers are read after those of the modules it imports. A name starting with `__` is visible only "
     "when the import lists it, as `import c \"h\" { __name };`.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [spec "
     "2.2](https://covelang.org/spec/2-modules/#22-visibility)."},
    {WordKind::ImportWord, "as",
     "`as` renames what an import binds: `import a::b as x;` binds the module as `x`, and `import a::b { n as z "
     "};` binds the name `n` as `z`.\n"
     "A C name cannot be renamed, and an export list cannot rename.\n"
     "See: [spec 2.5](https://covelang.org/spec/2-modules/#25-qualified-names)."},
    {WordKind::ImportWord, "pkg",
     "`pkg` names the pkg-config packages of an `import c` line: `import c \"png.h\" pkg \"libpng >= 1.6\";`. "
     "Every compile gets each package's compile flags, and the link its link flags.\n"
     "A package string is a name, or a name, a comparison and a version separated by single spaces. pkg-config "
     "decides whether the installed version meets it, unless the project gives the flags in `cove.project`.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor)."},
    {WordKind::ImportWord, "link",
     "`link` names the libraries of an `import c` line: `import c \"zlib.h\" link \"z\";` links `-lz` into every "
     "program that contains the module.\n"
     "Each library is linked once, and the libraries of importing modules come before those of the modules they "
     "import. `link` comes before `pkg` on the line.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor)."},
    {WordKind::Attribute, "deprecated",
     "`[[deprecated]]` marks a declaration whose use draws a warning from the C compiler; "
     "`[[deprecated(\"why\")]]` gives the reason.\n"
     "See: C23 6.7.13, attributes; C23 6.7.13.5, the deprecated attribute."},
    {WordKind::Attribute, "fallthrough",
     "`[[fallthrough]];` before a `case` or `default` label states that control falls through to it on purpose, "
     "which quiets the C compiler's warning.\n"
     "See: C23 6.7.13, attributes; C23 6.7.13.6, the fallthrough attribute."},
    {WordKind::Attribute, "maybe_unused",
     "`[[maybe_unused]]` on a declaration states that it may go unused, which quiets the C compiler's warning.\n"
     "See: C23 6.7.13, attributes; C23 6.7.13.4, the maybe_unused attribute."},
    {WordKind::Attribute, "nodiscard",
     "`[[nodiscard]]` on a function asks for a warning when a call's result is ignored. Every Cove function with a "
     "result behaves as if declared so already, and `[[discardable]]` opts out.\n"
     "A C header's function is must-use only when the header marks it so.\n"
     "See: [spec 6.1](https://covelang.org/spec/6-return-values/#61-must-use-results); C23 6.7.13, attributes; C23 "
     "6.7.13.3, the nodiscard attribute."},
    {WordKind::Attribute, "noreturn",
     "`[[noreturn]]` on a function states that its calls never return, as `exit`'s. A call of one leaves without "
     "running pending `defer` statements.\n"
     "A test cannot mock a function that does not return.\n"
     "See: [spec 7.9](https://covelang.org/spec/7-9-mocks-and-statics-in-tests/); [spec "
     "7.12](https://covelang.org/spec/7-12-deferred-statements/); C23 6.7.13, attributes; C23 6.7.13.7, the "
     "noreturn and _Noreturn attributes."},
    {WordKind::Attribute, "unsequenced",
     "`[[unsequenced]]` on a function type states that its calls are stateless, effectless, idempotent and "
     "independent, as C23 defines them: roughly, a call reads nothing but its arguments, what they point to and "
     "constants, changes nothing but objects its pointer parameters reach, and gives the same result when repeated "
     "at once. The C compiler may then reorder or merge calls.\n"
     "A test cannot mock a function that carries it.\n"
     "See: [spec 7.9](https://covelang.org/spec/7-9-mocks-and-statics-in-tests/); C23 6.7.13, attributes; C23 "
     "6.7.13.8.3, the unsequenced type attribute."},
    {WordKind::Attribute, "reproducible",
     "`[[reproducible]]` on a function type states that its calls are effectless and idempotent, as C23 defines "
     "them: roughly, a call changes nothing but objects its pointer parameters reach, and repeating it at once "
     "changes neither its result nor the program's state. The C compiler may then merge calls.\n"
     "A test cannot mock a function that carries it.\n"
     "See: [spec 7.9](https://covelang.org/spec/7-9-mocks-and-statics-in-tests/); C23 6.7.13, attributes; C23 "
     "6.7.13.8.2, the reproducible type attribute."},
    {WordKind::CoveAttribute, "export",
     "`[[export(\"c_name\")]]` gives a declaration the C name `c_name` in place of its mangled symbol, for use "
     "from C. Cove code may use that name too.\n"
     "The name may not contain `__`. A struct takes it after `struct`: `struct [[export(\"vec\")]] Vec<T>`. On a "
     "generic function or struct it sets the prefix of its copies' and instances' C names.\n"
     "See: [spec 3.6](https://covelang.org/spec/3-impl-blocks-and-traits/#36-symbol-names)."},
    {WordKind::CoveAttribute, "discardable",
     "`[[discardable]]` on a function or method lets a call ignore its result without a warning, as for a function "
     "that returns `self` for chaining.\n"
     "Every other Cove function with a result is must-use.\n"
     "See: [spec 6.1](https://covelang.org/spec/6-return-values/#61-must-use-results)."},
    {WordKind::CoveAttribute, "inline",
     "`[[inline]]` before a statement inlines every call of a Cove function in it, nested calls included, where "
     "`inline` on a function is only a hint. The callee need not be `inline`, and may be generic.\n"
     "A call that cannot be inlined is an error: one whose callee has no body Cove sees, or takes a variable "
     "number of arguments, or whose inlining would never end. It may mark an expression statement, a `return`, a "
     "declaration in a block or a destructuring.\n"
     "See: [spec 7.5](https://covelang.org/spec/7-5-inlining/)."},
    {WordKind::CoveAttribute, "test",
     "`[[test]]` marks a test: an exported `void name()` with a body, at file scope, in a test file, a module of "
     "the project's `source/` whose name ends in `_test`. `cove test` runs each test in a process of its own.\n"
     "It takes no arguments and changes nothing about the function. Anywhere else it is an error.\n"
     "See: [spec 7.8](https://covelang.org/spec/7-8-tests/)."},
    {WordKind::CoveAttribute, "bench",
     "`[[bench]]` marks a benchmark, under `[[test]]`'s rules: an exported `void name()` with a body, at file "
     "scope, in a test file. `cove test --bench` runs the benchmarks.\n"
     "A function marked both `[[test]]` and `[[bench]]` is a benchmark.\n"
     "See: [spec 7.8](https://covelang.org/spec/7-8-tests/)."},
    {WordKind::CoveAttribute, "exact",
     "`[[exact]]` before a parameter's type makes the parameter take no implicit conversion: its argument must "
     "already have the parameter's type, or be a constant that the type holds exactly.\n"
     "Every call Cove resolves to the function checks it; a call through a function pointer is not checked.\n"
     "See: [spec 7.13](https://covelang.org/spec/7-13-exact-parameters/)."},
    {WordKind::CoveAttribute, "cpu",
     "`[[cpu(\"avx2\")]]` before a function definition compiles the function once more for each instruction set it "
     "lists, beside its copy for the build's flags, and each call runs the copy of the first listed set this processor "
     "has, else the flags' copy. A set the flags already enable gets no copy, nor does any where the build defines "
     "`COVE_STD_NO_RUNTIME_SIMD` or the target is not x86-64.\n"
     "A call inside a copy goes straight to the callee's copy for the same set when its choice would pick it, so the C "
     "compiler may inline it. List the widest set first; `\"avx512f,avx512vl\"` is one set of two features.\n"
     "See: [spec 7.18](https://covelang.org/spec/7-18-copies-per-instruction-set/)."},
    {WordKind::CoveAttribute, "doc",
     "`[[doc(memcpy, struct tm, struct tm.tm_year)]];` at file scope is a doc statement: the doc comment above it, "
     "or at the end of its line, documents the C names, tags and members it lists, which the module's own `import "
     "c` headers must bring. Hover, completion, `cove query show` and the API reference show that comment in place "
     "of the header's.\n"
     "Each name, tag or member is documented once in a program. `doc` stands only in a statement of its own, which "
     "prints no C; anywhere else it is an error.\n"
     "See: [spec 2.8](https://covelang.org/spec/2-modules/#28-documenting-c-names); C23 6.7, declarations."},
    {WordKind::CoveAttribute, "optional",
     "`optional` after `doc(…)` in a doc statement, as `[[doc(FP_FAST_FMA), optional]];`, allows names a target "
     "lacks: an entry the module's C file does not declare, or a member its struct or union lacks, documents "
     "nothing instead of being an error. An entry the C file declares is checked as in a plain doc statement.\n"
     "It belongs to the doc statement only; anywhere else it is an error.\n"
     "See: [spec 2.8](https://covelang.org/spec/2-modules/#28-documenting-c-names)."},
    {WordKind::CompilerAttribute, "gnu::vector_size",
     "`[[gnu::vector_size(n)]]` after a typedef's name declares a vector type of `n` bytes, as in C: `typedef "
     "float V8f [[gnu::vector_size(32)]];` has 8 `float` lanes.\n"
     "`n` is a decimal integer literal, a power of two up to 64. Anywhere else the attribute is an error: write "
     "the lane count after the type, as `float<4>`.\n"
     "See: [spec 7.11](https://covelang.org/spec/7-11-vector-types/); [spec "
     "7.1](https://covelang.org/spec/7-1-supported-c/)."},
    {WordKind::CompilerAttribute, "gnu::format",
     "`[[gnu::format(printf, f, a)]]` asks the C compiler to check a call's arguments from position `a` against "
     "the format string of parameter `f`, as for `printf`.\n"
     "On a function with a named variadic parameter, `...args`, the variant that takes a `va_list` gets it with "
     "`a` as 0, the form for such a function.\n"
     "See: [spec 7.6](https://covelang.org/spec/7-6-named-variadic-parameters/)."},
    {WordKind::CompilerAttribute, "gnu::sentinel",
     "`[[gnu::sentinel]]` asks the C compiler to check that a call of a variadic function ends its arguments with "
     "a null pointer.\n"
     "On a function with a named variadic parameter, `...args`, it stays on the function and not on its variant "
     "that takes a `va_list`, so a forwarding call is not checked.\n"
     "See: [spec 7.6](https://covelang.org/spec/7-6-named-variadic-parameters/)."},
    {WordKind::CompilerAttribute, "",
     "A compiler's own attribute, written with its prefix. Cove passes it to the C compiler as written, and the "
     "compiler's documentation says what it does.\n"
     "Cove rejects `gnu::mode`, which changes a type in a way Cove does not see, `gnu::transparent_union`, which "
     "only a C header declares, whose unions Cove's calls take as C's do, `gnu::cleanup`, for which Cove has `defer`, "
     "and `gnu::vector_size` anywhere but after a typedef's name.\n"
     "A test cannot mock a function that carries one of the attributes spec 7.9 lists, such as `pure` or `const`, "
     "with any prefix.\n"
     "See: [spec 7.1](https://covelang.org/spec/7-1-supported-c/); [spec "
     "7.9](https://covelang.org/spec/7-9-mocks-and-statics-in-tests/)."},
    {WordKind::Builtin, "__atomic_signal_fence",
     "`__atomic_signal_fence(order)` keeps the C compiler from moving memory accesses across it, in the order `order` "
     "names, as C's `atomic_signal_fence` does: it orders a thread against a signal handler that runs on the same "
     "thread.\n"
     "Parameters:\n"
     "- `order`: a memory order constant, such as `__ATOMIC_SEQ_CST`.\n"
     "Cost:\n"
     "No instruction: it limits only how the C compiler arranges the code around it.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC's `__atomic` "
     "builtins](https://gcc.gnu.org/onlinedocs/gcc/_005f_005fatomic-Builtins.html)."},
    {WordKind::Builtin, "__builtin_assume",
     "`__builtin_assume(e)` tells the C compiler that `e` is true here, so it may drop tests that `e` decides: after "
     "`__builtin_assume(p != nullptr)`, a test of `p` for null folds away.\n"
     "`e` is never evaluated, so its side effects never happen. If `e` is false when control gets here, the behaviour "
     "is undefined.\n"
     "Parameters:\n"
     "- `e`: the condition.\n"
     "Cost:\n"
     "Nothing at run time; the tests it lets the C compiler drop are saved.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-assume)."},
    {WordKind::Builtin, "__builtin_bswap64",
     "`__builtin_bswap64(x)` reverses the order of the 8 bytes of `x`, which converts between little-endian and "
     "big-endian.\n"
     "Parameters:\n"
     "- `x`: the value, a `uint64_t`.\n"
     "Returns:\n"
     "- `uint64_t`: the bytes of `x` in reverse order.\n"
     "Cost:\n"
     "One instruction: `bswap` on x86-64, `rev` on AArch64.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Byte-Swapping "
     "Builtins](https://gcc.gnu.org/onlinedocs/gcc/Byte-Swapping-Builtins.html)."},
    {WordKind::Builtin, "__builtin_clzll",
     "`__builtin_clzll(x)` counts the zero bits of `x` above its highest set bit.\n"
     "Parameters:\n"
     "- `x`: an `unsigned long long`, not 0: for 0 the result is undefined.\n"
     "Returns:\n"
     "- `int`: the count, from 0 to 63.\n"
     "Cost:\n"
     "One or two instructions: `bsr` and `xor` on x86-64, `lzcnt` with `-mlzcnt`, part of `-march=x86-64-v3`, and "
     "`clz` on AArch64.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Bit Operation "
     "Builtins](https://gcc.gnu.org/onlinedocs/gcc/Bit-Operation-Builtins.html)."},
    {WordKind::Builtin, "__builtin_convertvector",
     "`__builtin_convertvector(v, T)` converts each lane of the vector `v` to the lane type of the vector type `T`, as "
     "C converts one value: it turns a `float<2>` into a `double<2>` of the same values.\n"
     "A cast between vector types differs: it keeps the bits.\n"
     "Parameters:\n"
     "- `v`: the vector to convert.\n"
     "- `T`: a vector type with as many lanes as `v`.\n"
     "Returns:\n"
     "- `T`: the converted lanes.\n"
     "Cost:\n"
     "One or a few conversion instructions per vector register, which the C compiler picks for the target.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [spec "
     "7.11](https://covelang.org/spec/7-11-vector-types/); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-convertvector)."},
    {WordKind::Builtin, "__builtin_cpu_supports",
     "`__builtin_cpu_supports(\"avx2\")` tells whether the CPU the program runs on has a feature, so that code can "
     "pick a faster path at run time.\n"
     "Feature names depend on the target. On AArch64, `+` joins several, as in `\"sve2+bf16\"`. clang warns about a "
     "name it does not know.\n"
     "Parameters:\n"
     "- `features`: a string literal naming the feature.\n"
     "Returns:\n"
     "- `int`: positive when the CPU has every feature named, else 0.\n"
     "Cost:\n"
     "A load of a word that the compiler's runtime library fills once at startup, and a test of its bits.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-cpu-supports)."},
    {WordKind::Builtin, "__builtin_ctz",
     "`__builtin_ctz(x)` counts the zero bits of `x` below its lowest set bit.\n"
     "Parameters:\n"
     "- `x`: an `unsigned int`, not 0: for 0 the result is undefined.\n"
     "Returns:\n"
     "- `int`: the count, from 0 to 31.\n"
     "Cost:\n"
     "One or two instructions: `bsf`, or `tzcnt` with `-mbmi`, on x86-64, and `rbit` and `clz` on AArch64.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Bit Operation "
     "Builtins](https://gcc.gnu.org/onlinedocs/gcc/Bit-Operation-Builtins.html)."},
    {WordKind::Builtin, "__builtin_ctzll",
     "`__builtin_ctzll(x)` counts the zero bits of `x` below its lowest set bit.\n"
     "Parameters:\n"
     "- `x`: an `unsigned long long`, not 0: for 0 the result is undefined.\n"
     "Returns:\n"
     "- `int`: the count, from 0 to 63.\n"
     "Cost:\n"
     "One or two instructions: `bsf`, or `tzcnt` with `-mbmi`, on x86-64, and `rbit` and `clz` on AArch64.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Bit Operation "
     "Builtins](https://gcc.gnu.org/onlinedocs/gcc/Bit-Operation-Builtins.html)."},
    {WordKind::Builtin, "__builtin_elementwise_abs",
     "`__builtin_elementwise_abs(x)` is the absolute value of each lane of `x`, or of `x` itself when it is a scalar. "
     "The most negative integer stays as it is.\n"
     "Parameters:\n"
     "- `x`: a vector of signed integer or floating-point lanes, or such a scalar.\n"
     "Returns:\n"
     "- `T`, the type of `x`: the absolute values.\n"
     "Cost:\n"
     "For floating-point lanes, one instruction per vector register, which clears the sign bits. For integer lanes, "
     "one on AArch64 and on x86-64 from SSSE3 on, part of `-march=x86-64-v2`, else a few.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins)."},
    {WordKind::Builtin, "__builtin_elementwise_ceil",
     "`__builtin_elementwise_ceil(x)` rounds each lane of `x` up to an integer value, or `x` itself when it is a "
     "scalar.\n"
     "Parameters:\n"
     "- `x`: a vector of `float` or `double` lanes, or a `float` or `double`.\n"
     "Returns:\n"
     "- `T`, the type of `x`: the rounded values, still floating-point.\n"
     "Cost:\n"
     "One instruction per vector register on AArch64 (`frintp`) and on x86-64 from SSE4.1 on (`roundps`), part of "
     "`-march=x86-64-v2`. On baseline x86-64, a call of the C library's `ceil` per lane.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins)."},
    {WordKind::Builtin, "__builtin_elementwise_floor",
     "`__builtin_elementwise_floor(x)` rounds each lane of `x` down to an integer value, or `x` itself when it is a "
     "scalar.\n"
     "Parameters:\n"
     "- `x`: a vector of `float` or `double` lanes, or a `float` or `double`.\n"
     "Returns:\n"
     "- `T`, the type of `x`: the rounded values, still floating-point.\n"
     "Cost:\n"
     "One instruction per vector register on AArch64 (`frintm`) and on x86-64 from SSE4.1 on (`roundps`), part of "
     "`-march=x86-64-v2`. On baseline x86-64, a call of the C library's `floor` per lane.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins)."},
    {WordKind::Builtin, "__builtin_elementwise_max",
     "`__builtin_elementwise_max(x, y)` is the larger of each pair of lanes of `x` and `y`, or of `x` and `y` "
     "themselves when they are scalars. For floating-point lanes, a NaN loses: the other lane is the result.\n"
     "Parameters:\n"
     "- `x`, `y`: vectors of the same type, of integer or floating-point lanes, or two scalars of one type.\n"
     "Returns:\n"
     "- `T`, the type of `x`: the larger lanes.\n"
     "Cost:\n"
     "One instruction per vector register on AArch64. On x86-64, a few for floating-point lanes, to apply the NaN "
     "rule, and one or a few for integer lanes, by the instruction set.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins)."},
    {WordKind::Builtin, "__builtin_elementwise_min",
     "`__builtin_elementwise_min(x, y)` is the smaller of each pair of lanes of `x` and `y`, or of `x` and `y` "
     "themselves when they are scalars. For floating-point lanes, a NaN loses: the other lane is the result.\n"
     "Parameters:\n"
     "- `x`, `y`: vectors of the same type, of integer or floating-point lanes, or two scalars of one type.\n"
     "Returns:\n"
     "- `T`, the type of `x`: the smaller lanes.\n"
     "Cost:\n"
     "One instruction per vector register on AArch64. On x86-64, a few for floating-point lanes, to apply the NaN "
     "rule, and one or a few for integer lanes, by the instruction set.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins)."},
    {WordKind::Builtin, "__builtin_elementwise_round",
     "`__builtin_elementwise_round(x)` rounds each lane of `x` to the nearest integer value, halfway cases away from "
     "zero, as C's `round` does, whatever the rounding mode; a scalar `x` itself likewise.\n"
     "Parameters:\n"
     "- `x`: a vector of `float` or `double` lanes, or a `float` or `double`.\n"
     "Returns:\n"
     "- `T`, the type of `x`: the rounded values, still floating-point.\n"
     "Cost:\n"
     "One instruction per vector register on AArch64 (`frinta`). Four on x86-64 from SSE4.1 on, part of "
     "`-march=x86-64-v2`, and a call of the C library's `round` per lane on baseline x86-64.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins)."},
    {WordKind::Builtin, "__builtin_elementwise_sqrt",
     "`__builtin_elementwise_sqrt(x)` is the square root of each lane of `x`, or of `x` itself when it is a scalar.\n"
     "Parameters:\n"
     "- `x`: a vector of `float` or `double` lanes, or a `float` or `double`.\n"
     "Returns:\n"
     "- `T`, the type of `x`: the square roots.\n"
     "Cost:\n"
     "One square-root instruction per vector register: `sqrtps` or `sqrtpd` on x86-64, `fsqrt` on AArch64.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#vector-builtins)."},
    {WordKind::Builtin, "__builtin_expect",
     "`__builtin_expect(e, c)` is `e`, and tells the C compiler that `e` most likely equals `c`. The compiler lays out "
     "the likely path as the straight one: `if (__builtin_expect(n == 0, 0))` marks the branch as rare.\n"
     "Parameters:\n"
     "- `e`: the value, converted to `long`.\n"
     "- `c`: the expected value, a constant converted to `long`.\n"
     "Returns:\n"
     "- `long`: `e`.\n"
     "Cost:\n"
     "Nothing beyond evaluating `e`; it changes only how the C compiler arranges the code.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-expect)."},
    {WordKind::Builtin, "__builtin_nan",
     "`__builtin_nan(\"\")` is a quiet NaN of type `double`. Unlike C's `nan`, it is a constant expression.\n"
     "Parameters:\n"
     "- `s`: a string literal: `\"\"` for the default NaN, else digits that set its payload bits, as for C's `nan`.\n"
     "Returns:\n"
     "- `double`: the NaN.\n"
     "Cost:\n"
     "Nothing at run time: it is a constant.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Floating-Point "
     "Format Builtins](https://gcc.gnu.org/onlinedocs/gcc/Floating-Point-Format-Builtins.html)."},
    {WordKind::Builtin, "__builtin_sqrt",
     "`__builtin_sqrt(x)` is the square root of `x`, as C's `sqrt`, with no header needed.\n"
     "Parameters:\n"
     "- `x`: the value, converted to `double`.\n"
     "Returns:\n"
     "- `double`: the square root; NaN for a negative `x`.\n"
     "Cost:\n"
     "One square-root instruction, `sqrtsd` on x86-64 or `fsqrt` on AArch64, and a comparison: a negative `x` calls "
     "the C library's `sqrt`, which sets `errno`, unless the build passes `-fno-math-errno`.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Other "
     "Builtins](https://gcc.gnu.org/onlinedocs/gcc/Other-Builtins.html)."},
    {WordKind::Builtin, "__builtin_sqrtf",
     "`__builtin_sqrtf(x)` is the square root of `x`, as C's `sqrtf`, with no header needed.\n"
     "Parameters:\n"
     "- `x`: the value, converted to `float`.\n"
     "Returns:\n"
     "- `float`: the square root; NaN for a negative `x`.\n"
     "Cost:\n"
     "One square-root instruction, `sqrtss` on x86-64 or `fsqrt` on AArch64, and a comparison: a negative `x` calls "
     "the C library's `sqrtf`, which sets `errno`, unless the build passes `-fno-math-errno`.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Other "
     "Builtins](https://gcc.gnu.org/onlinedocs/gcc/Other-Builtins.html)."},
    {WordKind::Builtin, "__builtin_popcountll",
     "`__builtin_popcountll(x)` counts the bits of `x` that are set.\n"
     "Parameters:\n"
     "- `x`: an `unsigned long long`.\n"
     "Returns:\n"
     "- `int`: the count, from 0 to 64.\n"
     "Cost:\n"
     "One `popcnt` instruction on x86-64 with `-mpopcnt`, part of `-march=x86-64-v2`, else about a dozen shifts, masks "
     "and adds. Four instructions on AArch64.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [GCC Bit Operation "
     "Builtins](https://gcc.gnu.org/onlinedocs/gcc/Bit-Operation-Builtins.html)."},
    {WordKind::Builtin, "__builtin_shufflevector",
     "`__builtin_shufflevector(a, b, i...)` builds a vector from lanes of `a` and `b` that the constant indices pick: "
     "`__builtin_shufflevector(v, v, 3, 2, 1, 0)` reverses the lanes of a 4-lane `v`.\n"
     "On a vector of up to 4 lanes, a swizzle such as `v.wzyx` picks lanes the same way.\n"
     "Parameters:\n"
     "- `a`, `b`: vectors of the same type; `b` may be `a` again.\n"
     "- `i...`: integer constants, one per lane of the result. An index below the lane count of `a` picks that lane of "
     "`a`, and the next indices pick the lanes of `b`, in order. `-1` leaves the lane unspecified.\n"
     "Returns:\n"
     "- a vector of the lane type of `a`, with one lane per index.\n"
     "Cost:\n"
     "One shuffle instruction for most patterns and a few for the others, which the C compiler picks for the target.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [spec "
     "7.11](https://covelang.org/spec/7-11-vector-types/); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-shufflevector)."},
    {WordKind::Builtin, "__builtin_unpredictable",
     "`__builtin_unpredictable(e)` is `e`, and tells the C compiler that a branch on it is hard to predict. The "
     "compiler then prefers code without a branch, such as a conditional move: `if (__builtin_unpredictable(x < "
     "pivot))`.\n"
     "Parameters:\n"
     "- `e`: the condition, converted to `long`.\n"
     "Returns:\n"
     "- `long`: `e`.\n"
     "Cost:\n"
     "Nothing beyond evaluating `e`; it changes only the code the C compiler picks.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-unpredictable)."},
    {WordKind::Builtin, "__builtin_unreachable",
     "`__builtin_unreachable()` tells the C compiler that control never gets here, as after a `switch` whose cases "
     "cover every value. The compiler may drop the code that leads here.\n"
     "If control does get here, the behaviour is undefined. C23's `unreachable()` of `<stddef.h>` says the same.\n"
     "Cost:\n"
     "Nothing at run time.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html#builtin-unreachable)."},
    {WordKind::Builtin, "",
     "A clang builtin: only the C compiler knows it. Cove sees no declaration of it, so Cove cannot tell the type of a "
     "call, and only the C compiler checks the arguments.\n"
     "See: [spec 2.4](https://covelang.org/spec/2-modules/#24-c-headers-and-the-preprocessor); [Clang Language "
     "Extensions](https://clang.llvm.org/docs/LanguageExtensions.html)."},
});

/** The entry of `kind` named `name`, or null. */
constexpr const Word *find_word(WordKind kind, std::string_view name) {
    auto found = std::ranges::find_if(WORDS, [&](const Word &word) { return word.kind == kind && word.name == name; });

    return found == WORDS.end() ? nullptr : &*found;
}

/** The index key of an entry: its name for a keyword, an import-line word or a builtin, else `[[<name>]]`. */
inline std::string word_key(const Word &word) {
    bool bare = word.kind == WordKind::Keyword || word.kind == WordKind::ImportWord || word.kind == WordKind::Builtin;

    return bare ? std::string(word.name) : "[[" + std::string(word.name) + "]]";
}

/** True if the names of `kind` in WORDS are exactly `names`, each once. */
template <size_t N> consteval bool names_exactly(WordKind kind, const std::array<std::string_view, N> &names) {
    // WORDS holds each kind and name once (well_formed), so N entries each named once in `names` are all of them.
    auto once = [&](const Word &word) { return word.kind != kind || std::ranges::count(names, word.name) == 1; };

    return std::ranges::count(WORDS, kind, &Word::kind) == N && std::ranges::all_of(WORDS, once);
}

/**
 * True if every entry is the only one of its kind and name, and its text is paragraphs separated by single '\n', none
 * empty, with no tab, the last starting with "See: " (docs/conventions.md, Doc comments).
 */
consteval bool well_formed() {
    return std::ranges::all_of(WORDS, [](const Word &word) {
        std::string_view text = word.text;
        std::string_view last = text.substr(text.rfind('\n') + 1);  // npos + 1 is 0, the whole text

        return find_word(word.kind, word.name) == &word && !text.starts_with('\n') && !text.ends_with('\n') &&
               text.find("\n\n") == text.npos && text.find('\t') == text.npos && last.starts_with("See: ");
    });
}

static_assert(well_formed(), "every text of WORDS needs the form well_formed checks");

} // namespace cove
