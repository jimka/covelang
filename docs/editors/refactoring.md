# Refactoring

## Renaming

Rename Symbol (F2) on a name in a `.cove` file renames the declaration it names and every use of it, in the program and in the test build: a local, parameter, field, function, method, type, typedef, enum constant, trait, trait function, type parameter or label. Renaming a trait's function renames the functions of its impls too, and the reverse. A use is renamed where it spells the declaration's name: `n` in `import geo { n as z };`, `geo::n()` and `n()` brought by `import geo { * };`, but not `z`, and not `Self` when you rename a struct. Renaming a struct leaves a typedef of the same name, as in `typedef struct Point Point;`, as it is: they are two declarations, each renamed on its own. Renaming a parameter renames the named arguments that name it, `v` in `twice(.v = 3)`; calls of a trait impl's function name the trait's parameters, so they follow a rename of the trait's parameter, not of the impl's ([spec 7.16](../spec/7-16-named-arguments.md)).

F2 on an import alias renames the alias in its own file only: renaming `z` of `import geo { n as z };` to `w` gives `{ n as w }` and changes each `z` of that file, and nothing in `geo.cove`, since an alias binds only in its file ([spec 2.5](../spec/2-modules.md#25-qualified-names)).

Before it edits anything, the extension checks the text the rename would give, in each build, with `cove check --unsaved`, saving nothing, and refuses the rename with a message when that check finds a problem. The edit then waits for those checks, about twice the time of one.

| Renaming, in a function with a block inside | Refused because |
|---|---|
| a block's local `inner` to `total`, the name of the function's local it reads | `source/main.cove:10:21: 'total' would name the renamed declaration.`: `int total = total;` would read the inner local |
| the function's `total` to `inner` | `source/main.cove:10:21: 'inner' would name another declaration.` |
| `twice` to `thrice`, a function of the same module | `In the changed text, source/geo.cove:20: redefinition of 'thrice'` |
| a field `x` to `area`, a method of its struct | `In the changed text, source/geo.cove:11: method 'area' has the same name as a field of 'struct Point' (spec 3.4)` |
| a local `p` to `total`, the name of another local of its block | `In the changed text, source/main.cove:8: 'total' is already declared in this block, on line 7 (C23 6.7.1)` |

F2 also refuses what it cannot rename, saying why: `self` and `Self`, a declaration outside the project, as std's, a module's from `COVE_PATH` or a C header's (`'printf' is declared outside this project, in /usr/include/stdio.h.`), and the program's `main`; and a new name that is not an identifier, is a keyword or holds `__` ([spec 3.6](../spec/3-impl-blocks-and-traits.md#36-symbol-names)). Only files of the project are edited: under `source/` for a project, under the file's directory for a single file. A `.cove` file there that no build loads is not searched, which a message after the edit names: `Not searched, as no build loads them: source/old.cove`. A directory that cannot be read, or a link that leads nowhere, is named in a second message, `Not searched, as they cannot be read: …`. A link to a directory outside `source/` is searched through, one inside it is not, since its files are searched under their own path. A renamed function or type gets a new generated C name, so C code that calls `geo__twice` needs changing; a declaration with `[[export("c_name")]]` keeps its C name.

Cove does not read the words of a preprocessor line, nor the lines an `#if` makes the build skip ([spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)), so it cannot tell whether `area` on such a line, as in `area(p);` under `#ifdef SLOW`, is the method you rename. Each whole word of the old name in a preprocessor line of a file the rename edits, or of the declaration's file, and on a line an `#if` makes the build skip, is an edit you confirm: VS Code opens its refactor preview, with those edits ticked under `In a preprocessor line, which cove does not read`, and you untick the ones that are not the declaration. When no such line has the word, the rename applies at once. When `cove` cannot check the text, as one older than the extension, every edit opens in the preview, labelled `Not checked by cove`, for you to decide. A member name in a macro's argument, as `b` in `offsetof(struct Pair, b)`, is not renamed yet.

The rename works on unsaved text and leaves the files it edits unsaved; Ctrl+Z undoes it. It needs indexes that have read the project's files as they are: when you have typed since the last check, F2 first checks both builds, which takes a moment. While a function body has a syntax error that the check does not go past, the index stays behind the text, and F2 says `The index does not match the text yet: fix the syntax errors, or try again.` When you type in a file that the rename edits while cove checks the change, F2 changes nothing and says `The text changed while cove read it: try again.` Like the checks, renaming runs `cove` only in a workspace you trust, and refuses in any other.

## Extracting a variable

Select an expression in a function body and choose **Extract variable** from the light bulb, Ctrl+. or Refactor… (Ctrl+Shift+R). The extension declares a variable holding the expression just before its statement, puts the variable where the expression was, then opens the rename box on it: type the name you want and press Enter. Until then it is named `value`, or `value2`, `value3` and so on when the file already holds that word, so that it names nothing the file names.

```cove
for (int i = 0; i < 3; i++) {
    total += p.x * i;
}
```

With `p.x * i` selected, this becomes:

```cove
for (int i = 0; i < 3; i++) {
    auto value = p.x * i;
    total += value;
}
```

The variable is declared with `auto`, C23's inference, so it has the expression's own type, a typedef such as `size_t` included, and the value goes through no conversion. For a bit-field, which C's `auto` does not take, the value is written after a `+`, as `auto value = +f.on;`, which gives it the type it has in an expression, or for a `bool` one declared `bool`. Only the selection is replaced, not other occurrences of the same text. Blanks around the selection do not count, but it must be one whole expression: `b * c` of `a + b * c` is one, `a + b` is not. An expression of a `for`'s first clause goes before the `for`, and one after a label, `case` or `default` stays after it, on a line of its own after the declaration.

The extension refuses, with a message saying why:

- part of an expression, or an expression inside a type or a designator: `Select a whole expression of a statement.`;
- an expression with no value, a call that returns several values, an array, a function that is not called, and a string literal that becomes a `Str` where it is written ([spec 7.7](../spec/7-7-string-literals-as-str.md)), each of which would change in a variable;
- an expression that runs only in some cases or after another part of its statement, the right of `&&`, `||`, `??` or `,`, a branch of `?:` or a part of a `?.` chain, and one in `sizeof` or `alignof`, which does not run at all;
- an argument of a C macro, as in `assert(f(n) > 1)`, which the macro may evaluate once, several times or not at all, and of any other name Cove leaves to the C compiler undeclared;
- an expression assigned to, incremented, whose address is taken or whose struct a `.` reads in place, also through parentheses, a subscript of an array or vector, and as a target of a destructuring (`a, b = f();`), since the variable would hold a copy;
- a loop's condition or a `for`'s third clause, which run on every iteration, a `case` value and the initializer of a `static`, `thread_local` or `constexpr` object, which must stay constant, and an expression in a `defer` statement, which runs later;
- an expression of a statement marked `[[inline]]` ([spec 7.5](../spec/7-5-inlining.md)), where extracting could change which calls are inlined;
- an expression naming the variable its own declaration declares, as `f(n)` in `int n = f(n);`, where before the declaration `n` would name an outer variable or none: `The expression names 'n', which its own declaration declares: before the declaration, the name would mean another.`;
- a statement that is the body of an `if`, `else`, loop or `switch` without braces: `Put the statement in braces first.`

The extension asks `cove check --extract` ([the extract query](../build/editor-index.md#the-extract-query)) for the edit, then checks the edited text in each build, as for renaming, and refuses with cove's first new error, as a rename does. Extracting works on unsaved text and leaves the file unsaved; Ctrl+Z undoes the rename, then the extraction. It edits only files of the project, and runs `cove` only in a workspace you trust.

## Inlining a variable

Put the cursor on the name of a local variable, at its declaration or at any use, and choose **Inline variable** from Ctrl+. or Refactor… (Ctrl+Shift+R). The extension replaces every use by the variable's initializer and removes the declaration. It is the reverse of Extract variable. With the cursor on `w`:

```cove
int w = p.x;  // the width
return w * 2;
```

this becomes:

```cove
// the width
return p.x * 2;
```

Only the declaration goes, with its line when nothing else is on it. Comments stay where they are.

The program must do the same as before, so Cove looks at what runs between the declaration and each use:

- An initializer that always gives the same value may move anywhere: constants, addresses, and arithmetic on locals and parameters that do not change meanwhile.
- An initializer that reads memory, as `p.x`, `a[i]` or a variable at file scope, may not move past a call or a store that could change what it reads.
- An initializer that does something, as a call, may move only past what always gives the same value. The variable must also have exactly one use, which runs exactly once.

| Code, with `x` inlined | Outcome |
|---|---|
| `int x = n * 2; p.x = 9; f(x, x);` | allowed, when nothing changes `n` |
| `int x = p.x; for (int i = 0; i < 3; i++) { r += x; }` | allowed for a local `r` whose address nothing takes |
| `int x = next(); return x + 1;` | allowed |
| `int x = q[0]; q[0] = q[1]; q[1] = x;` | refused: the store changes `q[0]` |
| `int x = p.x; f(x, next());` | refused: `next()` may run first and change `p.x` |
| `int x = next(); if (n) { r = x; }` | refused: `next()` would not always run |

Cove does not look into the functions called, nor compare pointers. Every call counts as changing memory, also `xs.len()` and an operator of a trait, and so does an index or a range of a slice, a `Str` or one of std's lists or deques, whose check can end the program. Every store through a pointer counts as changing whatever the initializer reads.

Each use keeps the variable's type and value. Where the initializer has another type, a cast to the declared one goes before it, and parentheses go around it where the use needs them:

| Declaration | Use | Becomes |
|---|---|---|
| `int sum = a + b;` | `sum * 2` | `(a + b) * 2` |
| `long l = i;` | `f(l)` | `f((long)i)` |
| `double d = 1 / 2;` | `d + 1` | `(double)(1 / 2) + 1` |
| `T x = 1;`, `T` bounded by `ops::Float` | `x / 3` | `(T)1 / 3` |

The extension refuses, with a message saying why:

- a variable that is assigned again, whose address is taken, also by calling a method on it, or that a C macro gets as an argument or names;
- a variable without an initializer, or with a brace list, and one declared by a call that returns several values;
- a variable declared in the head of a statement, as in a `for`, or after a label;
- a `static`, `extern`, `thread_local`, `volatile` or `atomic` variable, one with an attribute or `alignas`, and one whose declaration defines its type;
- a variable that nothing uses, or that a type, a `static_assert` or its own initializer names, as `x` in `typeof(x)`;
- an initializer that would do or read something else at a use, as above, also when a label stands between, since a `goto` to it may skip the declaration;
- an initializer whose names mean something else at a use, because a declaration between has the same name;
- an initializer of another type that no cast to a number or pointer can give, and one that becomes a `Str` or a slice where it is written;
- a floating-point product that a use adds or subtracts, and a matrix product, as the C compiler may round it otherwise there;
- an initializer that takes the address of a compound literal, whose object would live shorter or longer;
- a preprocessor line, `#pragma` included, in the declaration or up to the end of the block, as Cove does not read it and another build may keep other lines. An initializer that always gives the same value may move past one that does not name the variable. A name of the declaration on a line that an `#if` skips is refused too.

As for extracting, the extension asks `cove check --extract` ([the extract query](../build/editor-index.md#the-extract-query)) and then checks the edited text in each build, and refuses with cove's first new error. It works on unsaved text and leaves the file unsaved; Ctrl+Z undoes the inlining. It edits only files of the project, and runs `cove` only in a workspace you trust.

## Extracting a function

Select whole statements of one block in a function body and choose **Extract function** from the light bulb, Ctrl+. or Refactor… (Ctrl+Shift+R). The extension moves them into a new function after the enclosing one, puts a call where they were, then opens the rename box on the call. Until you type a name the function is named `helper`, or `helper2`, `helper3` and so on when the file already holds that word.

```cove
int main() {
    Point p = { 2, 3 };
    int total = 0;
    for (int i = 0; i < 3; i++) {
        total += p.x * i;
        if (total > 4) {
            break;
        }
    }
    p.grow(1);
    return total;
}
```

With the `for` loop selected, this becomes:

```cove
int main() {
    Point p = { 2, 3 };
    int total = 0;
    helper(&p, &total);
    p.grow(1);
    return total;
}

static void helper(Point *p, int *total) {
    for (int i = 0; i < 3; i++) {
        (*total) += (*p).x * i;
        if ((*total) > 4) {
            break;
        }
    }
}
```

The new function is `static`, so only its file sees it. It returns `void` unless later code uses a variable that the statements declare ([below](#variables-that-later-code-uses)). It goes after the line of the enclosing function's `}` and a blank line, at that function's indentation, its statements one step of the editor's indentation further in. Every variable and parameter of the enclosing function that the statements name and do not declare becomes a parameter of the same name, in the order of their declarations, declared as it is written, typedef names, qualifiers and function pointer declarators kept, without `static`, `register` or another storage class, `alignas(…)` and `[[inline]]`, and with `const` for `constexpr`. Only a number or a pointer can go by value, and only when it is an ordinary local or parameter that the statements do not assign, increment or decrement, whose address the enclosing function never takes, also by calling a method on it, which receives its address as `self` ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)), and that it never passes to a C macro, which may do either. Every other one goes by pointer: a struct, union, enum, array or vector, a `static`, `extern`, `thread_local` or `volatile` variable, whose copy could miss a change made through a member, an alias or another call, and the numbers and pointers that fail the rule. An array goes by a pointer to the array, as `char (*buf)[16]`, so that `sizeof buf` keeps giving its size. A parameter declared as an array is a pointer already, to its first element, so it goes by a pointer to that pointer: `int m[][2]` becomes `int (**m)[2]`. An array length that names something the enclosing function declares becomes its number: with `constexpr int N = 4;` and `char buf[N];` in the function, the parameter is `char (*buf)[4]`, as `N` means nothing outside it. The call passes `&name` for these and each of their uses becomes `(*name)`. In the example `total` is assigned and `p` is a struct, so both go by pointer.

Blanks and comments around the selection do not count, but it must start at a statement and end with one, all in one block. The extension refuses, with a message saying why:

- part of a statement, or statements of different blocks: `Select whole statements of one block.`;
- statements in a function of an impl, since Cove has no private impl members yet ([spec 9](../spec/9-open-questions.md)) and the new function would become a public method of the type;
- statements in a generic function;
- a `return`, a `goto` or a label, and a `break`, `continue`, `case` or `default` whose loop or `switch` is around the selection;
- a `defer` that is one of the selected statements, which would run at the end of the new function instead of its block ([spec 7.12](../spec/7-12-deferred-statements.md)); a `defer` of a block around them is fine;
- a preprocessor line;
- a name of a macro of the project, one that a C header under the project's `source/` (a single file's directory for a file on its own) defines, as `CHECK(a > 0);` with `#define CHECK(x) if (!(x)) return -1`, since its body may hold a `return`, a jump or a store into a variable that the extension does not look into;
- a name of an enum constant declared in the function, of anything a macro call declares, as `i` in the body of a loop macro, of a variable declared with `auto` and no type or with an array size its initializer gives (`char s[] = "hi";`), and of the named variadic parameter ([spec 7.6](../spec/7-6-named-variadic-parameters.md)), which cannot be passed: write the type or the size first;
- a parameter or returned variable whose type names something else the function declares: a variable in `typeof(x)`, a local typedef or struct, or any such name in a length that Cove does not compute, such as `sizeof buf`. `typeof(x) y` is accepted when `x` is a parameter by value before `y`. The message names both: `The type of 'y' names 'x', a name of this function that the new one's declaration cannot use.`;
- a name the statements declare and later code uses that the new function cannot return, and an address that would end with it, both described next.

### Variables that later code uses

The new function returns the variables that the statements declare and later code uses. With the three declarations of `w`, `h` and `pad` selected in this function:

```cove
int main() {
    int base = 3;
    int w = base * 2;
    const int h = w + 1;
    int pad = h - w;
    return w * h + pad;
}
```

the call destructures the three values ([spec 6.3](../spec/6-return-values.md)):

```cove
int main() {
    int base = 3;
    int w, const int h, int pad = helper(base);
    return w * h + pad;
}

static (int, int, int) helper(int base) {
    int w = base * 2;
    const int h = w + 1;
    int pad = h - w;
    return w, h, pad;
}
```

A single variable is a plain return value: selecting only `int w = base * 2;` gives `int w = helper(base);` and `static int helper(int base)`. Each variable keeps its declaration at the call, without its initializer. The return type leaves out the variable's own `const`, `volatile` or `restrict`.

Some names cannot be returned:

- a variable declared with `auto` and no type: write its type first;
- an enum constant, a typedef or a function declared in the block;
- a `static`, `extern`, `thread_local` or `constexpr` variable;
- an array, also one whose type is a typedef;
- a variable declared without an initializer, as `int x;`, which the function might return without a value;
- a variable whose declaration defines its type, as `struct { int x; } s = { 1 };`;
- a variable whose declaration has an attribute other than `[[inline]]`, or `alignas`.

When such a variable, or one whose address the statements store, is declared at the start of the selection, its declaration stays where it is, and only the statements after it move. The variable then becomes a parameter. Here everything from `char buf` to the loop's end is selected, and `c` holds the address of `buf`:

```cove
int main() {
    char buf[4] = "abc";
    List<int> xs = {};
    for (char *c = buf; *c != 0; c++) {
        (void)xs.push(*c);
    }
    return (int)xs.len();
}
```

`buf` stays, and the rest moves:

```cove
int main() {
    char buf[4] = "abc";
    List<int> xs = helper(&buf);
    return (int)xs.len();
}

static List<int> helper(char (*buf)[4]) {
    List<int> xs = {};
    for (char *c = (*buf); *c != 0; c++) {
        (void)xs.push(*c);
    }
    return xs;
}
```

Every statement up to that declaration stays too, and so do the comments before the first statement that moves. This works only when all the statements that stay declare variables, none of them defines a type, and at least one statement is left to move, which may not be one like `[[inline]] x = f(1);`, an attribute before a statement that declares nothing.

Otherwise the extension refuses and says why. What to do depends on the name:

- For a variable declared with `auto`, write its type.
- For any other variable, declare it before the statements you select. It then becomes a parameter.
- An enum constant, a typedef, a function declared in the block and a type that a declaration defines cannot be passed, so the new function may not name them. Declare them outside the function, or before the selection when the selected statements do not name them.

A returned variable is a copy, and the original ends when the new function returns. An address of the original would then be invalid. The extension therefore looks for each place that takes the address of a returned variable. When a returned variable's type can hold an address, as a pointer's or a struct's can, it looks for the addresses of the statements' other variables and compound literals too, but not of those in a block inside the statements:

- A stored address is refused, unless the variable's declaration can stay before the call, as `buf`'s does above. Selecting `n++; int x = 1; int *p = &x;` with `x` or `p` used later gives `The selection keeps the address of 'x', which would end when the new function returns; declare it before the selection.` Any use outside a call counts as storing it, a comparison and a loop variable that walks an array included. The address of an element of a `SmallList`, `&few[0]`, and a part of one, `few[1:]`, count as addresses in the list, since it may hold its elements itself.
- An address passed to a call is allowed, as in `f(&x)`, or in `xs.push(1)`, which passes the address of `xs` as `self`. The extension cannot tell whether the function keeps it. After the edit a notification names the variable: `The new function returns copies. If a call in it keeps the address of 'xs', that address is invalid once the function returns.` Most functions, `push` among them, keep no such address, and there is then nothing to do.

### Checks before the edit

As for a variable, the extension asks `cove check --extract` for the edit, then checks the edited text in each build and refuses with cove's first new error, such as `'inline' function 'twice' is copied into the modules that call it, but it uses 'helper', which is static in its module (spec 7.5)` when the enclosing function is an exported `inline` one. It works on unsaved text and leaves the file unsaved; Ctrl+Z undoes the rename, then the extraction. It edits only files of the project, and runs `cove` only in a workspace you trust.

## Changing a signature

Change Signature reorders, removes, adds or retypes a function's or method's parameters and updates its calls. Start it with Ctrl+. on the function's name, at its declaration or at a call, and choose **Change signature of 'mix'…**, from Refactor… (Ctrl+Shift+R), or with **Cove: Change Signature…** in the command palette, which takes the name at the cursor. An input box shows the parameter list as the declaration writes it, without `self`: edit it and press Enter, or Escape to change nothing.

| Box shows | You type | Result |
|---|---|---|
| `int a, int b, int c` | `int c, int a, int b` | each call's arguments are reordered: `mix(1, 2, 3)` becomes `mix(3, 1, 2)` |
| `int a, int b, int c` | `int a, int c` | `b` and each call's second argument are removed |
| `int a, int b, int c` | `int a, int b, int c, int d = 0` | `int d` is added, and each call passes `0` |
| `int a, int b, int c` | `long a, int b, int c` | `a` becomes a `long`; the calls stay |

The box matches parameters by name, so a parameter you keep keeps its arguments wherever you move it, and one whose text you change gets a new type. A new parameter needs `= value`, the expression every call passes for it, inserted as you write it. A renamed parameter would look like a removed one and a new one, so the box refuses it and points you to Rename Symbol (F2). Variable arguments (`...args`, `...`) stay last: you can add parameters before them, not add, remove or move them. A function with default arguments is refused; change its signature by hand. Cove's parser reads the box, so any list a declaration may have is right in it, and the box says what is wrong as you type, such as `expected ']' to close the array size, found ')'`, `'a' appears twice.` or `'int x' is not a parameter of 'mix': a new one needs the value calls pass, as 'int x = 0'; to rename one, use Rename Symbol (F2).`

What changes:

- every declaration of the function, its prototype too; for a trait's function, the trait's and every impl's in the project, each keeping its own parameter names, so `int area(int factor) const` of an impl becomes `int area(long factor) const` when you retype the trait's `scale` as `long scale`;
- every call that the checks of the program and the test build record, in each form: `mix(1, 2, 3)`, `geo::mix(…)`, through an alias as `dbl(1)`, `p.area(2)`, `Point::unit(5)`, `Area::area(&p, 3)`, whose first argument is `self`, `pick<int>(1, 2)` and a call on a type parameter in a generic body;
- a call inside another's arguments, as in `mix(1, mix(2, 3, 4), next(&n))`, which becomes `mix(next(&n), 1, mix(4, 2, 3))`;
- a named argument and every argument after it, which is written named, so reordering `mix`'s parameters to `int c, int a, int b` turns `mix(1, .b = 2, .c = 3)` into `mix(.c = 3, .a = 1, .b = 2)` ([spec 7.16](../spec/7-16-named-arguments.md)).

The lists, their arguments and parameters, which argument of `Area::area(&p, 3)` is `self` and what each argument may do come from the check, as the index's `list` and `item` lines give them ([the editor index](../build/editor-index.md#the-editor-index)), so a list after a name in brackets, as `int (wrapped)(int v)`, changes too. A changed list is written on one line, its arguments joined by `, `, so a list you wrapped over several lines becomes one line; a block comment in it stays. A list holding a `//` comment would comment out the rest of the line when joined, so the change is refused with the list's place for you to change by hand, before the box opens when it is the declaration's.

Some places cannot be updated, and some deserve a look. When there is any, a dialog lists them, one per line, before anything changes, and the change goes ahead only with its **Change Signature** button:

| Place | Line in the dialog |
|---|---|
| the function's name in a preprocessor line, or on a line an `#if` makes the build skip, which cove does not read | `source/main.cove:4:17: a preprocessor line, which cove does not read` |
| a use that is not a call, such as `(void *)dbl` or a mock | `source/main.cove:13:22: a use that is not a call, such as a function pointer or a mock` |
| a removed argument that may have side effects: a call, an operator that calls a trait's function, as `a + b` of two structs, `va_arg` and an atomic operation too, `++`, `--`, an assignment such as `n <<= 1`, or a read of a `volatile` object, also in a macro's expansion as libclang reads it; not `sizeof(n)`, `(int)n`, `NULL` or `#define SEVEN 7` | `source/main.cove:14:74: removes the argument 'next(&n)', which may have side effects` |
| a removed argument that holds a macro whose expansion C cannot read where cove asks, as `BAD(n)` with `#define BAD(x) (x)->nope` | `source/main.cove:13:99: removes the argument 'BAD(n)', which holds a macro whose effects cove cannot tell, so it may have side effects` |
| a declaration with `[[export]]`, in any attribute list, as `[[nodiscard, export("area")]]`, whose C callers keep the old parameters | `source/geo.cove:22:5: exported to C with [[export]], so C callers keep the old parameters` |

Before it edits anything, the extension checks the changed text with `cove check --unsaved` in each build, as for renaming, and refuses the change with cove's first new error, such as a syntax error in a new parameter's value at the calls it was inserted in, or an impl that no longer matches its trait. A function pointer of the old type, `int (*fp)(int) = dbl;`, refuses the change too, since the changed function no longer converts to it ([spec 7.1](../spec/7-1-supported-c.md)). When `cove` cannot check the text, every edit opens in the refactor preview, labelled `Not checked by cove`. It also refuses, saying why:

| Refused | Message |
|---|---|
| a removed parameter its body still uses | `'b' is still used at source/geo.cove:23:22; remove that use first.` |
| a call with fewer arguments than the parameters, or more without variable arguments | `The call at source/main.cove:14:13 passes 2 arguments, where 'twice' takes 1.` |
| a name that is not a function or method | `'p' is not a function or method.` |
| a function outside the project, as std's or a C header's | `'printf' is declared outside this project, in /usr/include/stdio.h.` |
| the program's `main` | `'main' is the program's entry point.` |
| a parameter without a name, as in a prototype `int f(int);` | `Parameter 1 of 'f' has no name; name it first.` |

A call that the checks do not record, in a macro or in C code, keeps its old arguments and fails at the next build; the files no build loads are named after the change, as for renaming. Like renaming, the change works on unsaved text, leaves the files it edits unsaved, runs `cove` only in a workspace you trust, and one Ctrl+Z undoes it.

## Renaming and moving modules

A module is a file ([spec 2](../spec/2-modules.md)), so renaming one moves its files. F2 on a module's name, in an import path or before `::`, renames or moves the module in a project: a plain name renames it, a path with `::` moves it.

| F2 on | New name | Files renamed | Imports and uses |
|---|---|---|---|
| `geo` in `geo::twice(1)` | `geometry` | `geo.cove`, its target files such as `geo.x86_64.cove` and its test file `geo_test.cove` become `geometry.cove`, `geometry.x86_64.cove` and `geometry_test.cove` | `import geo;` becomes `import geometry;`, and `geo::twice(1)` becomes `geometry::twice(1)` |
| `text` in `import util::text as words;` | `fmt::text` | `util/text.cove` becomes `fmt/text.cove` | `import fmt::text as words;`; `words::size()` stays, since the alias does |
| `geo` in `import geo;` | `shapes::geo` | the files go to `shapes/` | `import shapes::geo;`; `geo::` stays, since the name it binds does not change |

Renaming or moving `.cove` files, or a folder, under `source/` in the Explorer does the same for the modules they hold: renaming the folder `source/util` to `source/tools` changes `import util::text;` to `import tools::text;`. The Explorer moves what you chose, so a module's target files and test file move only when you move them too. Its imports are updated only when every file of the module moves to the same new module; moving `geo.cove` alone while `geo.x86_64.cove` stays moves the file, leaves the imports and warns `Imports were not updated: source/geo.x86_64.cove still holds module 'geo'.`

F2 on an import alias, `words` of `import util::text as words;`, renames the alias in its file, as for any alias ([Renaming](#renaming)), and moves no file.

A move is refused, with a message, when it would change what a name means:

| Refused | Message |
|---|---|
| a segment of the new path that is not an identifier, is a keyword or holds `__` | `'my-util' is not an identifier.` |
| a new path in `std` | `'std' is reserved for the standard library (spec 2.6).` |
| a new file, or a file of the new module, that exists already (F2 only: the Explorer asks before it replaces a file) | `source/util.cove exists already.` |
| a new path that a file imports while it names another module, as one from `COVE_PATH` | `source/a.cove:1: 'extra' already names a module, which the move would replace.` |
| a new name that a file importing the module binds to another module already | `source/main.cove: 'io' names another module there already.` |
| a new name that such a file uses for a type before `::`, where the module name would win ([spec 2.5](../spec/2-modules.md#25-qualified-names)) | `source/main.cove:17:70: 'calc' would name the module there.` |
| the module `main`, or a move to it | `'main' is the program's entry, source/main.cove.` |
| a change of whether the name ends in `_test` | `A test file's name ends in '_test', and no other module's does (spec 7.8).` |
| a module of a single file outside a project | `Renaming a module needs a project: a directory with cove.project and source/.` |

F2's own refusals apply first, such as a module outside the project (`'io' is declared outside this project, in …`). The Explorer cannot refuse: when a check fails, it moves the files, leaves the imports and shows the reason in a warning, and the next check reports the imports that broke.

The edited files are left unsaved, and one Ctrl+Z undoes the move and the edits together. A moved module's generated C names change, `geo__twice` becoming `geometry__twice`, so C code that calls them needs changing, unless `[[export("c_name")]]` names them; the next build removes the old C files ([incremental builds](../build/compiling.md#incremental-builds)). The import updates run in VS Code's file-rename participants, which wait up to the setting `files.participants.timeout`; setting it to `0` turns them off, and then F2 and the Explorer move files without updating imports, which a warning after the move says: `Imports were not updated: files.participants.timeout is 0, so VS Code did not ask the Cove extension`. As for renaming, the `.cove` files under `source/` that no build loads are named after the edit.

## Adding missing cases

With the cursor on a `switch` over an enum, **Add the missing cases** in the light bulb or Ctrl+. writes a `case` for each value that has none:

```cove
enum Kind { ROUND, FLAT, SOLID }

int corners(Kind kind) {
    switch (kind) {
    case ROUND:
        return 0;
    }

    return 4;
}
```

Here it adds, before the closing `}`:

```cove
    case FLAT:
        break;
    case SOLID:
        break;
```

`break;` keeps what the program does now for those values, which is nothing. An enumerator of another module is written with the module's name, as in `case shapes::FLAT:`. Two enumerators with one value count as one case.

The action is not offered when no case is missing or the `switch` has a `default`. Nor is it when Cove cannot tell which cases are missing or cannot add them safely:

- the enum comes from a C header, whose list of constants Cove does not keep;
- a case is not an enumerator's name, such as `case (Kind)1:`;
- a local variable or parameter of the file has the name of a missing enumerator;
- an `#if` inside the `switch` makes the build skip lines, which may hold a case for another build;
- the `switch` has a `defer` directly in its body, which no later case may jump past ([spec 7.12](../spec/7-12-deferred-statements.md)).

## Adding a doc comment

With the cursor on the name of a declaration that has no doc comment, **Add a doc comment** in the light bulb or Ctrl+. writes the comment's layout above it. The texts are yours to write. On `find` here:

```cove
static (size_t, const char *) find(Str text, const char *format, ...args) {
```

it adds:

```cove
/**
 *
 *
 * Parameters:
 * - `text`:
 * - `format`:
 * - `...args`:
 *
 * Returns:
 * - `size_t`:
 * - `const char *`:
 */
```

The first empty line is for the description. The layout is the one the [code conventions](../conventions/doc-comments.md) describe: a type parameter and a parameter by its name, a result by its type, and no section without items. A generic function, struct or trait has `Type parameters:` first. `self` is never listed. There is no `Cost:`, which only a library's functions must have. A type or trait without type parameters, a variable or a constant gets the comment with one empty line.

Each function without a doc comment but `main` has a warning, and the action is its quick fix. `warn_missing_docs = false` in [`cove.project`](../build/projects.md#coveproject) turns the warnings off for a project, and the setting `cove.warnMissingDocs` for files outside one.

Any comment that hover shows for the declaration counts as its doc comment. The action is not offered on:

- a function of a trait impl, whose doc comment is its trait's;
- a `[[test]]` or `[[bench]]` function, whose name says what it tests;
- a field or an enumerator, which take a `//` comment at the end of the line;
- a function with an unnamed parameter;
- a function whose result's type stands on both sides of its name, such as `int (*pick(int n))(int);`;
- a typedef or variable of a function or function pointer type;
- a declaration that does not start its line.

## Writing a name with or without its module

An imported name can be written `io::printf`, or `printf` when the import lists it ([spec 2.5](../spec/2-modules.md#25-qualified-names)). The light bulb and Ctrl+. on such a name switch its uses in the whole file:

| Cursor on | Action | What changes |
|---|---|---|
| `io::printf` | **Write 'io::printf' as 'printf'** | the import of `io` lists `printf`, and each `io::printf` becomes `printf` |
| `printf`, which an import lists | **Write 'printf' as 'io::printf'** | the import no longer lists `printf`, and each `printf` that means this one becomes `io::printf` |

A list that gives the name already stays as it is. With `import geo { size as gs };`, `geo::size` becomes `gs`, and `gs` becomes `geo::size`. With `import geo { * };`, `geo::size` becomes `size`. Comments and strings do not change, nor does another module's name for the same declaration.

Before it edits anything, the extension checks the changed text with `cove check --unsaved` in each build, as for renaming. It compares every name of the file with what it names now. If one would name something else, it changes nothing and shows the place:

| Before | Why `geo::size` cannot become `size` |
|---|---|
| `int size = geo::size();` | `size` would name the variable |
| `import other { * };` and a bare `size` of that module | the bare `size` would name `geo`'s |
| the file's own function `size` | cove's error: a listed name clashes with a declaration of the file |

Cove does not read preprocessor lines, nor the lines that an `#if` makes the build skip. When such a line holds the name without a module, the change is refused with that line, since the name there may mean something else. When `cove` cannot check the text, nothing changes either.
