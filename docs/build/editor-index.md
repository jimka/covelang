# Editor index and extract query

## The editor index

`cove check --index` also prints an index of the checked program on stdout, for editors: one line for each name written in a Cove file of the program, with what the name is and where it is declared. Every module the check loads is in it, std's included, and `cove check --tests --index` gives the test build's. The diagnostics stay on stderr, and the exit status is the check's. The index is printed once name resolution has finished without an error, so a type error, or a syntax error inside a function body, still gives one, without what that error left unresolved. An error that stops the check earlier prints none: a syntax error outside a function body, an import that cannot be found, or an error of name resolution, such as an unknown module in `m::name`. A check that prints none then ends stderr with the error that stopped it, once a project's `cove.project` is read, which is not always its first error, since some go on past themselves, as a name containing `__` does:

```console
source/main.cove:1:5: error: identifier 'a__b' contains '__', which Cove reserves for mangled symbol names (spec 3.6)
...
source/main.cove:2:9: error: expected an expression, found ';'
...
cove: note: no index: source/main.cove:2:9: expected an expression, found ';'
```

An error without a place, such as `cannot find entry file`, follows `no index: ` alone, and where Cove cannot tell which error stopped the check, the note says so. The VS Code extension reads the index ([editors](../editors/checking-and-navigation.md#navigation-hover-and-colours)).

### Sections and lines

The fields of a line are separated by tabs, and the index starts with the line `index` and the number of its format, `4`. A reader that knows another format does not read on. The lines after it stand in sections, one for each Cove file and each C header the check read, and one, with an empty path, for what belongs to no file:

```text
section|source/main.cove|2902128303784670712|3014898611
path|source/geo.cove
path|source/calc.h
use|6|17|1|variable|1|5|11|struct Point|read
use|6|19|3|method|2|14|9|int (const struct Point *)|call
use|6|27|5|function|3|1|5|int (int)|call
section|source/geo.cove|16490575161447518109|1187334521
```

This is a part of the index of the example [below](#names-in-the-index), with `|` in place of each tab, as in every example on this page.

- A `section` line holds the file's path, a digest of the section and a hash of the file's text. The digest covers that path, the section's `path` lines, its lines and the text of its file, a Cove file or a C header. Equal digests mean equal sections of files with equal text, so an editor that checks after each edit keeps what it made of the sections that did not change, and the lines of their files.
- The hash of the text is its 32-bit FNV-1a, in decimal, over the bytes that cove read. An editor that reads the file after the check ends compares the hash, and so knows whether its lines are those the index speaks of. It is empty where the file changed while cove read it, and for the section about no file.
- A `path` line gives a file the next number. A section's own file is number 1, and its `path` lines number the others from 2. The numbers hold in that section only. A path is as cove names the file, and a header that is read through two others can have two, `./shape.h` and `./sub/../shape.h`; their sections are both that file's.
- A line's first field is its kind. Where the line is about a place, that place comes next, without a file, as it is in the section's own. Any other place is a file's number, a line and a column, all three empty for no place.
- A line leaves out the empty fields at its end. A flag is `1` or empty, and so is a number that is not known.
- A line is counted from 1. A column counts bytes from 1. Where the characters before it are not all ASCII, `/` and the column in UTF-16 units follow, as VS Code counts: `14/12` is byte 14 and unit 12. A length is a name's or a token's, which is ASCII, so it is the same in both.

A `place` line holds what the index says of one place of the section's file beside its record. Its fields are the ones below, and those that say nothing are empty:

| Fields | Meaning |
|---|---|
| `place` | the line's kind |
| line, column | the place |
| marks | letters: `c` for a `cdecl` row, `f` for a `callable` one, `q` for a `qualifier` one and `m` for a `macrocall` one |
| type: file, line, column | the `type` row's: where the type is declared |
| span: line, column, line, column, line | the `span` row's: the first token, the signature's end, the last line |
| takes: number, text | the `takes` row's: how many parameters, the type parameters |
| exported | the `exported` row's C name |
| call type | the `macrocall` row's type |
| untyped | the `untyped` row's reason |
| designated: file, line, column, name | the `designates` row's function |

The rest of this page describes the index by its *rows*, which say each fact by itself and need no section around them: where it says that a `span` line has nine fields, the row has them. `python3 tools/docs/cove_index.py`, in Cove's repository, prints the rows of the index on its stdin. A row is a line with three changes:

- After the kind stands the path of the section's file, except in rows about no file: `importable`, `keyword`, `limits`, `paused`, `reach`, `spelling`, `unread` and `worddoc`.
- Each file is its path, not its number, and the fields left out are there: `0` for a flag, a line or a column, and nothing for a text. A column is in bytes alone.
- A `place` line gives a row for each fact it holds, of the kind that the table names.

So the first of the lines above is this row:

```text
use|source/main.cove|6|17|1|variable|source/main.cove|5|11|struct Point|read|
```

The sections of the Cove files come first, in the order `cove deps` lists the modules, then the C headers' and the program's by path. The same facts always give the same text. A section holds only its file's lines, so an edit in one file changes that file's section, and another's only where what the index says of that file changes.

### Names in the index

Each line of a name holds twelve fields, as a row:

| Field | Meaning |
|---|---|
| role | `top`: a declaration at file scope or a function of an impl, which an outline lists; `decl`: any other declaration, of a field, a parameter, a type parameter, a local, a local enum's constant, a trait's function or a label; `use`: any other name |
| file, line, column | where the name is: the file as diagnostics name it, the line from 1 and the column in bytes from 1 |
| length | the name's length in bytes |
| kind | `namespace` (a module), `struct` (also a union), `enum`, `type` (a typedef, or a C macro that names a type, in an `export` line), `typeParameter`, `interface` (a trait), `function`, `method`, `variable`, `parameter`, `property` (a field), `enumMember`, `macro` or `label` |
| target file, line, column | where the name is declared, written the same way, and a declaration's own place for a declaration; for `self`, which Cove declares ([spec 3.1](../spec/3-impl-blocks-and-traits.md#31-methods-and-static-functions)), the `(` of its method's parameter list; an empty file and `0` and `0` when the place is not known |
| detail | for a `use`, the type of what it names, also a method a call calls, as the index spells types (after the access table), such as `struct Point` or `int (int)`, when it is known; for the name of a function-like macro at its call, the call's type; for a `decl`, the type it declares; for the `top` line of a function, its function type, spelled the same way, with a method's `self` as its first parameter; for the `top` line of a typedef, the type it names, as for a `decl`; otherwise empty. The type is C's, so a member's has the qualifiers of its object, as the `const int` of `x` in `self.x` in a const method, a `constexpr` object's is `const`, and an array parameter in a function type is a pointer |
| access | for a `use` of a value (a variable, parameter, field, enumeration constant, function, method or macro), how it is used, by the first row of the table below that applies; otherwise empty |
| container | an impl's function's impl on its `top` line, such as `Point`, `Point::Area`, or for an impl on a type that has no declaration of its own, the type as cove's messages spell it, but an instance with every module path, the generic's included, the same in every build, as `float<3>`, `void *::Show` and `struct geo::Box<struct geo::P>`; a field's struct or union, such as `Point`, the enclosing one's for a field of an anonymous struct or union without a declarator and the typedef's for one a typedef names, empty for one with a declarator, or a trait function's trait, such as `Area`, on its `decl` line; on the `use` line of a member of a C struct or union, the struct's or union's name, as a `cdoc` line names the member after it: `struct tm`, or for one without a tag the typedef's, as `div_t`, and `struct <anonymous>` for one with neither; a member that an object-like macro replaces, as glibc's `st_mtime`, is a `macro` use of the macro's `#define`, with this field empty; otherwise empty |

| The name is | Access | Example |
|---|---|---|
| an argument of a function-like macro's call that C reads as a value, after parentheses, which the expansion writes, calls or takes the address of, as libclang reads the call with a stand-in for it ([spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)) | `write`, `call` (its callee, as for a call) or `address`; one it only reads takes the rows below | `n` in `SET(n, 2)` with `#define SET(a, v) ((a) = (v))`; `f` in `CALL(f)` with `#define CALL(f) (f)(1)` |
| such an argument whose use Cove cannot tell: one written as written, a C name, or a value of a type Cove cannot tell, which have no stand-in, or one of a call C reports an error for; and each name in an argument the macro's replacement list leaves out, but a member or a part of `m::name`, which has no `use` line | `macro`: what the expansion does with it is not known, or nothing | `abs` in `CALL(abs)`; `n` in `LOG("%d", n)` with `#define LOG(...) ((void)0)` |
| what a store writes, after parentheses: a name, or a member's name, or a designator, or a named argument's name | `write` | `x` in `x = 1` and `(x)++`; `n` in `p.n += 2` (and `p` is `read`); `x` in `{ .x = 2 }`; `v` in `twice(.v = 3)` |
| the callee of a call, after parentheses, each `*` and each subscript's array or pointer operand: a name's last segment, or a member's name | `call` | `twice` in `twice(3)`; `sum` in `p.sum()`; `fp` in `fp(1)` and `(*fp)(1)`; `fps` in `fps[0](1)`; `CALL` in `CALL(f)` |
| the operand of unary `&`, after parentheses | `address` | `x` in `&x`; `f` in `&f` |
| a function or method, otherwise | `address` | `f` in `int (*g)(int) = f;` |
| otherwise | `read` | `x` in `return x;` |

The arguments of a call whose function nothing declares, as `n` in `helper(n)`, have `use` lines as any other call's.

The index spells a type as cove's messages do, `struct Point`, `int (int)`, `struct Pair<int>`, with one difference. In an instance's spelling, the generic and each struct, union or enum among its arguments that a module declares get that module's path, as its `module` line names it. They get it where another struct, union or enum of the program has the same keyword and name. That other one may be a module's, std's included, or a C tag of the headers the program reads. With `struct P` in modules `a` and `b`, `Box<a::P>` is `struct Box<struct a::P>`; a `struct Q` no other module has keeps `struct Box<struct Q>`; with `struct Wrap<T>` in both, `a::Wrap<int>` is `struct a::Wrap<int>`. A struct outside an instance keeps its short spelling, `struct P`, and diagnostics keep the short spelling everywhere.

The `container` of an impl's functions, the `alias` lines and `cove query`'s answers spell an instance with every module path instead, the same in every build, as `struct box::Box<struct b::Q>` where the detail has `struct Box<struct Q>`. The program is the one the check loads, so the test build's index (`--tests`) and a single file's can spell a type otherwise than the project's check.

The `use` lines below and the `span` and `type` examples after them come from the index of one project, whose `source/calc.h` declares `int twice(int x);` on its line 1:

```cove
// source/geo.cove, lines 1 to 17
/** A point on the grid. */
struct Point {
    int x;
    int y;
}

impl Point {
    int first() const {
        return self.x;
    }

    /** The sum of the coordinates. */
    inline
    int sum() const {
        return self.x + self.y;
    }
}
```

```cove
// source/main.cove, lines 1 to 9
import c "calc.h";
import geo { Point };

int main(void) {
    Point p = {1, 2};
    int total = p.sum() + twice(p.x);

    return total;
}
```

For `p.sum() + twice(p.x)` on line 6 of `main.cove`, three of the rows are:

```text
use|source/main.cove|6|17|1|variable|source/main.cove|5|11|struct Point|read|
use|source/main.cove|6|19|3|method|source/geo.cove|14|9|int (const struct Point *)|call|
use|source/main.cove|6|27|5|function|source/calc.h|1|5|int (int)|call|
```

A file's names come in the order of their places, and a place has at most one name line. A module's file is named as in diagnostics: relative to the project directory in a project, as the command line names it for a single file, and absolute for a module found in `COVE_PATH` or the system directory. A C declaration's file is named as libclang named it when it read the headers, absolute for a system header. Its place is where the header declares the name, or, for a declaration a macro writes, as glibc declares `sqrt` through `__MATHCALL`, where that macro is used. A C struct's members and a C tag have the places their header declares them at, a tag's definition when the headers define it. The header cache keeps these places.

The other rows are described below by kind. An editor reads them in place of the text: it parses no source for structure.

A `span` line, nine fields, gives the lines of a declaration: `span`, the place of its name (for an impl block, of its head's last name segment, or its `impl` keyword in `impl int`, as its `impl` line's), the line and column of its first token, the last line of its signature and the column just after the signature's last token, and its last line. A function's first line is that of its declaration's first token, an attribute or `static` included, its signature ends at its declarator's last token, its `)` or `const`, and it ends at its `;` or its body's `}`; a variable's signature ends before its `=`; a struct, union, enum, trait or impl block ends at its `}`, its signature before its `{`; an enumerator's signature ends after its value, or after its name when it has none; a parameter starts at its type. A C declaration that a line names has one from the extent libclang gives it, its signature as long as it is, and `0` for both columns. An editor shows a declaration from its first line to its signature's last, cut where its doc comment, the `doc` line's, starts on that line. For `sum`, with `inline` on the line above its name and its body's `}` two lines below it:

```text
span|source/geo.cove|14|9|13|5|14|20|16
```

A `takes` line, six fields, says what a declaration takes: `takes`, the place of its name, a function's number of parameters, and the names of the type parameters of a generic function, type, trait or impl, joined by `,`. The number leaves out `self` and counts variable arguments as one; it is `0` for what is no function. A C function that a line names has one too, without names. An editor writes the brackets of a chosen name by it. For `int pick<T>(T a, int n)`:

```text
takes|source/geo.cove|24|5|2|T
```

A `type` line, seven fields, gives where the type a declaration is declared with is declared, through pointers, arrays and a function's result: `type`, the place of the declaration's name, then the place of the type's declaration, a struct's, union's or enum's, a typedef's or a type parameter's, the generic struct for an instance. `auto` and `typeof` take the checked type's struct, union or enum. A declaration of a built-in type, as `int (*fp)(Point)`, whose result is `int`, has none. `self`, which Cove declares, has one at its method's `(`, which its uses target. `Self`, in a type or before `::`, names what its impl's head names, a C typedef for `impl box_t` and the C tag for `impl struct box`, and so does `self`'s line; a name whose declaration has no place takes its checked type's. A macro's use, whose type no declaration gives, has its own `type` line at its place, from the type the checker gives it, a function-like macro's call's included. So has a use of a C member, as one place in a header may declare several. For `p`, declared by `Point p = {1, 2};`:

```text
type|source/main.cove|5|11|source/geo.cove|2|8
```

A `callable` line, four fields, gives each value that a use names and that can be called, other than a function or method: a variable, parameter or field whose type reaches a function through any number of arrays and pointers, as `int (*fp)(int)`, `int (*fps[2])(int)` and `int (**pp)(int)` do, or an object-like macro whose value is such a pointer, as glibc's `sa_handler`; an object-like macro whose value is a function itself has none. It holds `callable` and the place of the value's declaration. `cove query callers` lists such a value's address taken, its value read and the macro arguments that name it, as it does a function's, and a call of it is a call through it. For `int (*fp)(int) = twice;`:

```text
callable|source/main.cove|7|11
```

A `designates` line, eight fields, gives the function a use of an object-like macro designates: `designates`, the place of the use, the place of the function's declaration and the function's name. The macro's value is a function and its replacement list names one identifier, keywords counted, so it is that name under parentheses or `*`, as `real` and `(real)` are, and not `(*hook)`, a cast or `_Generic`; `(&real)`, a pointer to the function, is called through as `hook` is. The name is followed through object-like macros as the C compiler rescans the expansion in the use's module, a macro's own name in its expansion left as it is, to a function whose name no function-like macro also has: such a name designates nothing, at a call, which the macro takes, and at a read alike. The use is a use of the function, a call its call and a read its address taken: `cove query callers` and `callees` and the call hierarchy follow it there, while Find All References and `cove query refs` list the uses of each name as written. For `int real(int x);` on line 1 of `calc.h`, `#define cb real` on line 2, and `cb(1)` at line 4, column 12, of `main.cove`:

```text
designates|source/main.cove|4|12|source/calc.h|1|5|real
```

A `dot` line, six fields, gives the receiver of each `.`, `->` and `?.` whose operand's type is known, a member name not yet typed included: `dot`, the file, the line and column of the operator, and the type whose members it reaches, the operand's for `.` and `?.`, what it points to for `->`. A type is two fields here: the file that declares its struct, union, enum or type parameter, through pointers and arrays, empty for a built-in type, and its name, the type's spelling without its qualifiers, an instance's with every module path. Two types of one file may have one spelling, as the `T` of two functions; the second's name ends in ` #2`. A `member` line, fourteen fields, in the section of the type's file, gives a member of a type that a `dot` line names, in the order completion offers them:

| Field | Meaning |
|---|---|
| `member` | the line's kind |
| type | the type, two fields, as a `dot` line gives it |
| name | the member's name |
| kind | `property` (a field), `composed` (a field declared with `compose`, whose struct's members are promoted, [spec 5](../spec/5-composition.md)), `method`, or `function` for a bound's static function |
| file, line, column | where the member is declared, as for a name, in its header for a member of a C struct |
| member type | a field's type, or a method's function type with `self` as its first parameter, as the index spells types (after the access table) |
| rank | how far the member is from the type: at each pointer level, outermost first, one for the level's own members, then one for each depth of composed members (spec 5.2), a struct once by each path that reaches it, but not one already on that path, as the checker searches them |
| scoped | `1` when the impl-scope rule ([spec 3.5](../spec/3-impl-blocks-and-traits.md#35-impls-across-modules)) decides whether a file can call the method, else `0` |
| container | for a member of a C struct or union, the struct's or union's name, as a record's container; else empty |
| applies | `0` where `x.name()` reports an error rather than calling the member: for a method of an impl that does not apply to the type, its type arguments not satisfying the impl's bounds ([spec 8.7](../spec/8-generics.md#87-bounds)), a type parameter's by its own bounds, and for a bound's static function or a function of an operator trait other than `Ord` ([spec 8.8](../spec/8-generics.md#88-operator-traits)); else `1` |
| path | the names of the composed fields that reach the member's struct from the level's type, as `a.c`, as the checker's messages write them; empty for the level's own members |

A type's own members are its fields when it is a struct, union or instance, and the methods of every impl on it in any module, inherent or trait, for an instance of a generic struct those of the generic's impls but the ones an impl on the instance hides, those of an impl whose bounds its type arguments do not satisfy among them, with `applies` `0`, with the instance's types, and for a C struct those of impls another module writes on a declaration of its tag but the ones its own hide ([spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)); for a type parameter, every function its bounds declare, which `x.name` looks up, with the parameter for `Self` and the bound's arguments for the trait's parameters. Static functions of impls are left out. A method's file is its impl's module. For `p.x` with `a::Point p`, `struct Point` declaring `x` and its impl `sum`:

```text
dot|source/main.cove|9|6|source/a.cove|struct Point
member|source/a.cove|struct Point|sum|method|source/a.cove|4|9|int (const struct Point *)|0|1||1|
member|source/a.cove|struct Point|x|property|source/a.cove|1|20|int|0|0||1|
```

An editor takes, for each name, the lines at the first rank that has it, after leaving out the methods its file's scope cannot call and those a `shadowed` line names for its file. One line is what `x.name` reaches, an error at the call when `applies` is `0`. Several lines mean the call is ambiguous: two traits' methods ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)), members of composed structs at one depth, which their paths tell apart ([spec 5.2](../spec/5-composition.md)), or two bounds' functions.

A `shadowed` line, eight fields, gives a method of a type's `member` lines that a module can call ([spec 3.5](../spec/3-impl-blocks-and-traits.md#35-impls-across-modules)) but that `x.name()` on a value of the struct holding it does not reach there: `shadowed`, the type, as its `member` lines have it, the module's file, the member line's path and the method's place. The path keeps apart two instances of one generic struct that a struct composes, whose methods have the same places, as the call can reach one instance's and not the other's. The call reaches an inherent method of the name in the module's scope, for a trait's method, or the field or swizzle of the name, which comes first ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)). Two traits' methods that make the call ambiguous get no line. For `Area`'s `label` at line 26 of `source/shapes.cove`, on `struct Point`, beside `impl Point`'s `label` in `source/size.cove`, which `source/main.cove` imports:

```text
shadowed|source/shapes.cove|struct Point|source/main.cove||source/shapes.cove|26|9
```

An `argument` line, nine fields, gives a parameter that a named argument not finished may name, one line per parameter in the order they are declared: `argument`, the file, the line and column of the argument's `.`, the parameter's name, its type at the call and the place of its name in its declaration. The type is written as the call has it, `const struct Box *` for a trait's `const Self *` in a call of a trait impl's function. A call being typed, `frame(1, .)`, gets one for each parameter after those its arguments give, up to the first without a default, and before the next named argument's, a name in error giving none ([spec 7.16](../spec/7-16-named-arguments.md)). For `    frame(1, .);` on line 7, with `int frame(int left, int width = 8)` on line 3:

```text
argument|source/main.cove|7|14|width|int|source/main.cove|3|25
```

A `word` line, six fields, gives a word that hover explains: `word`, the file, the line and column of the word, its length in bytes, and its key. There is one for each keyword token of the file, for each attribute name of a list up to its end or its first syntax error but an unknown one without a prefix, which is an error, and for each word that the import section's grammar reads there: the `import` and `export` that start a line, `c` before a header, `as` before an alias, and `link` and `pkg` before their strings. They come in the order of the file, and none stands in a comment, a literal or a line the build skips, nor at a name `c` or `as`. A keyword's or an import line word's key is the word as written. An attribute's key is its name in brackets, without C23's `__name__` wrapping, as `[[nodiscard]]` or `[[gnu::format]]`, and its line stands at each token of the name, the prefix's too. Keywords among an attribute's arguments are keywords. For `[[gnu::cold]] static int count(void)` on line 4:

```text
word|source/main.cove|4|3|3|[[gnu::cold]]
word|source/main.cove|4|8|4|[[gnu::cold]]
word|source/main.cove|4|15|6|static
```

There is also one at each use of a clang builtin, a name that nothing Cove reads declares and that libclang knows as a builtin ([spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)), keyed by its name, and none in a comment, a literal or a line the build skips. For `    Vec4 w = __builtin_shufflevector(v, v, 3, 2, 1, 0);` on line 10:

```text
word|source/main.cove|10|14|23|__builtin_shufflevector
```

An `implements` line, seven fields, links each function of a trait impl to the trait's declaration of it, static functions included: `implements`, the place of the impl's function (file, line and column), then the place of the trait's function. A use of a trait's method through a call points to the impl the call calls, so an editor that looks for the references of the trait's function follows these lines to its impls' functions and their uses. For `area` of `impl Area for Point`, declared by `trait Area` at line 8:

```text
implements|source/geo.cove|18|9|source/geo.cove|8|9
```

A `value` line, nine fields, gives the value of each enumerator of a Cove enum (spec 7.13), as the compiler computes it: `value`, the enumerator's place, the place of its enum's name, an empty file and `0` and `0` for an anonymous enum, then its value in decimal and an empty field, or `-` and why Cove cannot tell it, as for the enum's type. A value set from a C name is the one the build's headers give. libclang tells a value Cove does not evaluate, such as `BYTES` below; one it cannot tell for the program, as the `sizeof` of a struct with a `typeof(x)` member, is `-` (spec 7.13). An editor lists an enum's values on hover from these lines. For an `enum Shade` on lines 3 to 7, with `DARK`, `LIGHT = SEEK_END` and `BYTES = sizeof(int)` one a line:

```text
value|source/main.cove|4|5|source/main.cove|3|6|0|
value|source/main.cove|5|5|source/main.cove|3|6|2|
value|source/main.cove|6|5|source/main.cove|3|6|4|
```

An `impl` line, ten fields, gives each impl block: `impl`, the place of its head, the place of its trait's declaration, an empty file and `0` and `0` for an inherent impl, and the place of the declaration of the struct, union or enum it is on, through pointers and typedefs, the generic struct for a generic impl or an instance's, an empty file and `0` and `0` for a built-in type. The head's place is that of its last name segment, `Pair` in `impl<T> Pair<T>` and `box` in `impl struct box`, or of the `impl` keyword for an impl on a type written as a type name, such as `impl char *`. An editor finds a trait's impls, or a type's, through these lines. For `impl Point` and `impl Area for Point` of the first example:

```text
impl|source/geo.cove|11|6||0|0|source/geo.cove|2|8
impl|source/geo.cove|17|15|source/geo.cove|7|7|source/geo.cove|2|8
```

A `static` line, ten fields, gives each static function that `T::f` reaches where a name `T` before `::` is written: `static`, the place of that name, the function's name, its place, its type and `applies`, as for `member`. The functions are, for each name, the one `T::name` reaches in the module of that place, an inherent one in its scope before a trait's, or each trait's function where the call is ambiguous there ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls), [3.5](../spec/3-impl-blocks-and-traits.md#35-impls-across-modules)). `T` is a struct, union or enum, a Cove typedef, a header's typedef, `Self`, whose impl's head it names, or a generic struct with its type arguments; for an instance, written with its arguments, through a typedef or as `Self` in an impl on it, the static functions of its own impls and of its generic's, less those its own hide ([spec 8.6](../spec/8-generics.md#86-generic-impls)), and for a C struct likewise those of impls on a declaration of its tag. Each function's type is given as `T` has it, a generic impl's parameters bound to the instance's arguments: `int (const long *)` for `static int s(const T *x)` at `Box<long>::`. Completion after `T::` offers the lines at the place of `T`, so `Box<long>::` and `Box<char>::` each get their own. For `Point::make(1, 2)` written at line 7, column 12, of `main.cove`:

```text
static|source/main.cove|7|12|make|source/geo.cove|14|12|struct Point (int, int)|1
```

With `typedef float<4,4> Mat4f;` in `linear.cove`, `impl Mat4f` in `geometry.cove` and `Mat4f::identity()` written at line 5, column 5, of `main.cove`, the static functions of `impl Mat4f` are at that place:

```text
static|source/main.cove|5|5|identity|source/geometry.cove|12|18|float<4,4> (void)|1
static|source/main.cove|5|5|scale|source/geometry.cove|16|18|float<4,4> (float)|1
```

An `alias` line, nine fields, gives each typedef that names an impl's type, as `T::f` takes it ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)): `alias`, the place of the typedef, a module's own or a header's that a module's `import c` lines make visible, the place of the impl's head, as its `impl` line gives it, or of one of its functions, the impl as that typedef spells it, as `Vec3f` or `Vec3f::Zero` where the function's `top` line has `float<3>` or `float<3>::Zero`, and `1` when the impl applies to the typedef's type, its type arguments satisfying the impl's bounds ([spec 8.7](../spec/8-generics.md#87-bounds)), else `0`. Each instance of a generic struct that the generated C defines, or that another line of the index spells, `member` lines aside, adds its spelling with every module path, the generic's included, `struct geo::Pair<int>`, at the generic struct's place, as a typedef of the instance does. A check with errors generates no C, and adds those it would define as far as the errors leave them known. That spelling names the instance alike in every build's index. A spelling over a type parameter, as `struct Pair<T>` in a generic body, is no one type and adds nothing. Each family of vector or matrix types adds its `float` and `double` members' own spellings, `double<3>`, with no place ([spec 8.6](../spec/8-generics.md#86-generic-impls)). A typedef of a generic struct's instance names its generic's impls too, and a typedef of a C struct the impls another module writes on a declaration of the tag ([spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)), each less what the type's own impls hide, an inherent function of the same name and kind or a trait function of the same name and trait: the impls a method call and `T::f` search. With `typedef Box<P> PBox;`, where `struct P` does not meet `ops::Ord`, the lines of `impl<T: ops::Ord> Box<T>` end in `0`: `PBox::least` still names its function, as a call through `PBox` reaches it and reports the bound, while the hover and the API reference list only the impls whose lines end in `1`. An instance's own spelling names its own impls too, as a typedef of it does. `cove query` reads them, so that `Vec3f::sum` names the function ([Queries](queries.md)), and the VS Code extension's hover, which lists the impls in scope through a typedef by the heads' lines. For `impl float<3>` at line 8 and its `sum` at line 9 of `types/geometry.cove`, with `typedef float<3> Vec3f;` on line 1 of `types/linear.cove`:

```text
alias|types/linear.cove|1|18|types/geometry.cove|8|1|Vec3f|1
alias|types/linear.cove|1|18|types/geometry.cove|9|11|Vec3f|1
```

An `unreached` line, eight fields, gives each impl function of an `alias` line that a module can call ([spec 3.5](../spec/3-impl-blocks-and-traits.md#35-impls-across-modules)) but that the call written through the typedef does not reach there ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)): `unreached`, the typedef's place, the module's file, then the function's place, as the `alias` line gives them. The call is `x.name()` on a value of the typedef's type for a method and `T::name()` for a static function. It reaches something else when a swizzle comes first, for a trait's method of a vector named like one, when an inherent function of the name and kind in the module's scope comes first, for a trait's function, or when two traits' functions of the name in its scope make the call ambiguous. Only a typedef of a module's top level, whose hover lists the calls, has such lines. The VS Code extension's hover then writes the function by its trait, as `Measure::measure(p)`. For `impl Measure for Point`'s `measure` at line 45 of `source/shapes.cove`, which an inherent `measure` hides, with `typedef float<3> Point;` on its line 4, and `source/main.cove` importing `shapes`:

```text
unreached|source/shapes.cove|4|18|source/main.cove|source/shapes.cove|45|11
```

A `spelling` line gives each instance of a generic struct that adds an `alias` spelling. Its three fields are `spelling`, the instance as the index spells it, and the instance with every module path, the generic's included, as its `alias` lines name it. `cove query` reads these lines to take a subject's instance with each module path written in full or left out ([Queries](queries.md)):

```text
spelling|struct Box<struct a::P>|struct box::Box<struct a::P>
```

A `tag` line, seven fields, gives each tag a file can name after `struct`, `union` or `enum`: `tag`, the file, the keyword, the tag's name and its declaration's place. They are its module's Cove tags, those its imports bind and the C tags its module's C file makes visible ([spec 2.2](../spec/2-modules.md#22-visibility)):

```text
tag|source/main.cove|struct|tm|/usr/include/x86_64-linux-gnu/bits/types/struct_tm.h|7|8
```

A `macrocall` line, five fields, gives each call of a macro, a function-like one's and one through an object-like macro's value, as `cb(1)` after `#define cb real` or glibc's `act.sa_handler(sig)`: `macrocall`, the place of the macro's name, also in parentheses as in `(cb)(1)`, and the call's type, empty where Cove cannot tell it, which hover shows there as for a direct call of a function, while any other use of a macro, as a read, shows its value's type, its record's detail. An `untyped` line, five fields, gives each call of a macro whose type Cove cannot tell ([spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)): `untyped`, the place of the macro's name, and why, as the warning says it:

```text
untyped|source/main.cove|9|5|libclang reports "use of undeclared identifier 'ab'" for this call of 'CAT' with stand-ins for its arguments
```

A `made` line, nine fields, gives a call that Cove makes where no name is written: `made`, the place of the token that stands for it and its length in bytes, the place of the called function's declaration, and the function's name. Cove makes such a call for an operator of `std::ops` on a struct or on a type parameter ([spec 8.8](../spec/8-generics.md#88-operator-traits)), which calls its impl's function, or on a type parameter its trait's, at the operator; for `s[i]` and `x[a:b]` on a slice or a `Str` ([spec 7.14](../spec/7-14-arrays-as-slices.md)), which call `at`, `slice` or `slice_from`, at the `[`; for `s[i]` on a `List`, a `SmallList`, a `SegmentedList` or a `Deque`, which calls `at_mut` or `at`; for `x[a:b]` on a container that gives a slice, which calls two methods, `as_slice_mut` or `as_slice` and then the slice's, at the `[`; for a container passed for a slice parameter ([spec 7.14](../spec/7-14-arrays-as-slices.md)), which calls `as_slice` or `as_slice_mut`, at the `(` of the call; and for a string type's view ([spec 7.7](../spec/7-7-string-literals-as-str.md)) and a lookup's key form ([spec 8.8](../spec/8-generics.md#88-operator-traits)), which call `as_str` or `key`, at the operator of a comparison or at the `(` of the call whose argument converts. Several calls can share a place, each a line. `cove query callers` and `callees` and the call hierarchy count it as a call, `cove query refs` lists it, marked as made, and Find All References its token, which VS Code shows with its line and no label; rename, highlights, hover and definition do not act on it, as no name is written there. For `x == y` on line 63 of `main.cove`, with `Money`'s `equals` declared on line 12:

```text
made|source/main.cove|63|15|2|source/main.cove|12|10|equals
```

A `doc` line, nine fields, gives the doc comment of a declaration: `doc`, the place of its name, then the line and column where the comment starts and the line and the column after its last byte where it ends, and for a C declaration its key, as a `cdoc` line gives it, since one place may declare several; empty for a Cove one. One rule, Cove's, finds it in both languages ([editors](../editors/checking-and-navigation.md#navigation-hover-and-colours)): the comment that starts and ends on the last line of the declaration's signature, with code before it and nothing after it; else the comment that ends on the line above the declaration's first line and stands alone on its lines, widened for a `//` comment through the `//` comments alone on the lines directly above it. A comment documents only the declaration that starts first of those it is found for, so a one-line enum's, struct's or typedef's comment is not its members'. A Cove declaration's comes from its file, and a C declaration's, member's or tag's from its header, read when the headers are read and kept in the header cache. A module's doc comment has a `doc` line at its file's line 1, column 1, the place a use of the module's name targets: the first `/** … */` comment alone on its lines before the file's first import, export line or declaration, unless it ends directly above that declaration, whose doc comment it then is ([conventions](../conventions/documenting-modules-and-types.md#modules-types-and-traits)). A generic impl's has one at the place of its `impl` line, since a type parameter's own description may stand there; an impl without type parameters has none. For `int n = 1'000; // thousand` on line 3, a `/** A point. */` above `struct Point` on line 5, and a module doc comment on lines 1 to 3 of `geo.cove`:

```text
doc|source/geo.cove|1|1|1|1|3|4|
doc|source/main.cove|3|5|3|16|3|27|
doc|source/main.cove|5|8|4|1|4|16|
```

A `typeparam` line, ten fields, links a type parameter to a declaration whose doc comment can describe it: `typeparam`, the place of the type parameter's declaration, the place of that other declaration's name, as its `doc` line gives it, and the place of the type parameter that the comment describes, by whose name its item is found. Every type parameter has a line to its own declaration, a function, a struct, a trait or an impl, whose second and fourth parts are equal. These have one more:

| Type parameter | The other declaration, and its parameter |
| --- | --- |
| one of an impl of a generic struct, at a position the struct has | the struct, its parameter at the same position |
| any other of an impl, when it is itself a type argument of the impl's trait or, failing that, of a bound | that trait, its parameter at the argument's position |
| one of a function of a trait impl | the trait's function, its parameter at the same position |

For `struct Pair<A>` on line 3 and `impl<X> Pair<X>` on line 9:

```text
typeparam|source/main.cove|3|13|source/main.cove|3|8|source/main.cove|3|13
typeparam|source/main.cove|9|6|source/main.cove|3|8|source/main.cove|3|13
typeparam|source/main.cove|9|6|source/main.cove|9|9|source/main.cove|9|6
```

A doc statement, `[[doc(…)]];` under a doc comment ([spec 2.8](../spec/2-modules.md#28-documenting-c-names)), has a `span` line from its first `[` to after its `;` and a `doc` line of its comment, both at its first entry's place, which no record targets. Each of its entries has a `cdocentry` line, nine fields: `cdocentry`, the place of the entry's first token, its length to the end of its last name, then its parameters and its results, then `1` when a paragraph of the comment belongs to the entry (spec 2.8), else empty, and last what the name is where its `use` record does not tell: for a typedef, or a macro that names a type, `number` when that is an integer, floating, complex or enumeration type and `type` for any other; `variable` for a variable and for a macro that stands for an object by a declaration it names, as `errno` does; else empty.

For a C function the parameters are the count of its named ones, followed by `...` for a variadic one, as `1...` for `printf`, and the results `0` for a `void` result, else `1`; for a function-like macro the parameters are counted so and the results are `-`, as a call's type depends on its arguments; anything else has `-` and `-`; an entry of an `optional` statement that the build does not declare has `?` and `?`. An entry the build declares has a `use` record at its name, at the member's for a member, to the C declaration.

A `cdoc` line, twelve fields, gives the comment of a doc statement at a C declaration it documents: `cdoc`, the declaration's place, the key it documents there, then the comment's file, its first line and column, its last line and the column after its last byte, then a function's prototype, and last the lines of the comment that belong only to other names (spec 2.8), as ranges of line numbers joined by `,`, such as `55-80,83-104`; it is empty when a reader shows the name the whole comment.

The key is the name in its name space of C (C23 6.2.3): a member's after its struct's or union's name and a `.`, as `struct tm.tm_year` or `div_t.quot`, a tag's after its keyword, as `struct tm`, and any other name as it is. Each parse of a C file of the program that declares the name gets one, so a typedef that two headers declare has two.

A reader looks the comment up by the place and the key of what a use names, its spelling with, for a member, its record's container, and for a tag, `struct`, `union` or `enum`, since one place can declare several names, as glibc's `math.h` declares `sin` and `sinf32`, and one macro call can declare a member, a tag and a function of one name. For `[[doc(twice)]];` on line 4 of `main.cove`, under a `/** Doubles. */` on line 3:

```text
span|source/main.cove|4|7|4|1|4|16|4
doc|source/main.cove|4|7|3|1|3|16|
cdocentry|source/main.cove|4|7|5|1|1||
cdoc|source/calc.h|1|5|twice|source/main.cove|3|1|3|16|int twice({int @})|
```

The prototype is the declaration that the types clang reads give, so it keeps typedef names, `const` and `restrict`, and no attribute macro of the header. Each parameter stands in braces, with an `@` where its name goes; a reader puts the names of the comment's items there, by position:

| Function | Prototype |
|---|---|
| `memcpy` | `void *memcpy({void *restrict @}, {const void *restrict @}, {size_t @})` |
| `printf` | `int printf({const char *restrict @}, {...})` |
| `getchar` | `int getchar(void)` |

It is empty for a macro, a typedef, a tag, a member or a variable. It is empty too for a function where a type may name a parameter, which another name would make wrong: where an array's size holds a parameter's name, as in `void f(int n, int a[n]);`, or a type is written with `typeof`; and for a function with a type written with `_Atomic`.

A `cdecl` line, four fields, marks the place of a C declaration that a line targets, a header's: `cdecl` and its place. The place of a struct, union or enum that a macro call in Cove code makes, and of its members, is where the macro's replacement list writes the name, that of the inner macro when macros nest, as `len` for a member of `BUFFER(8) b;` with `#define BUFFER(n) struct { int len; char bytes[n]; }`; for a name that the call's arguments give, or that `##` makes, it is the macro's name in its `#define`; and there is none for a macro without a header, as a `-D` flag's. A reader tells a C declaration from a Cove one by these lines, not by its file's name. A `module` line, three fields, gives each module's name: `module`, its file and its name, as in `module|source/geo.cove|geo` and `module|/usr/local/lib/cove/std/io.cove|std::io`.

An `importstmt` line, seventeen fields, gives the places of each import statement: `importstmt`, the file, the line and column of its `import`, of its path's start and its path's end, of the end of what stands before `{`, its alias or else its path, and of its `;`, then its path joined by `::` and the name it binds, and last the edit that lists another name in it, the line and column to insert at and the text to insert, where `*` stands for the name. An `import c` line has `0` and `0` for its path, the path's end, the end before `{` and the edit's place, and an empty path, name and text. An `importentry` line, thirteen fields, gives each entry of a list: `importentry`, the file, the place of its statement's first token, the entry's start and its end, its alias included, its name as written before `as`, or `*`, and the start and the end of the text whose deletion takes it out of the list. Each end is the column after the last byte. A `qualifier` line, four fields, marks each name written before `::` outside an import, a module's, a type's, a trait's or `Self`: `qualifier` and its place. For `import geo { Point as P, Size };` on line 1:

```text
importentry|source/main.cove|1|1|1|14|1|24|Point|1|14|1|26
importentry|source/main.cove|1|1|1|26|1|30|Size|1|24|1|30
importstmt|source/main.cove|1|1|1|8|1|11|1|11|1|32|geo|geo|1|30|, *
```

An `exportstmt` line, eleven fields, gives the places of each export line ([spec 2.2](../spec/2-modules.md#22-visibility)): `exportstmt`, the file, the line and column of its `export`, of its `;`, of its path's start and of its path's end, `0` and `0` each without a path, and its path joined by `::`, empty without one. Its path's segments have the `use` records of an import's, and an export list's entry its `use` record to what it passes on, after a `use` record and a `qualifier` line for a module name before `::`. For `export geo;` on line 2 and `export { Point };` on line 3:

```text
exportstmt|source/main.cove|2|1|2|11|2|8|2|11|geo
exportstmt|source/main.cove|3|1|3|17|0|0|0|0|
```

An `exported` line, five fields, gives each declaration of a function or variable that has `[[export]]`: `exported`, the place of its name and its C name, as in `exported|source/geo.cove|4|35|area`.

A `list` line, ten fields, gives an argument or parameter list: one for each call written in a module of the source root that has a `call` line, and one for each declaration, in any module of the program, whose own type is a function type, a function, an impl's function or a trait's: `list`, the file, the place of the callee's or the declared name, of its `(` and of its `)`, `1` when its first item is the receiver, as in `Area::area(&p)`, else `0`, and `1` when a `//` comment stands inside it, else `0`. An `item` line, twelve fields, gives each argument or written parameter, `self` left out: `item`, the file, the place of its list's name, its number from 0, its start, after the `(` or `,` before it, and its end, at the `,` or `)` after it, then, for an argument, its effect, and nothing for a parameter, then a parameter's name place, that of `args` for `...args`, and `0` and `0` for an argument, an unnamed parameter and a plain `...`. The parameters of a function pointer have no `item` line. The effect is `effect` when evaluating the argument may do more than give its value: a call, an operator that calls a trait's function, an atomic operation, `va_arg`, a store, `++`, `--` or a read of a `volatile` object, also in a macro's expansion as libclang reads it, where it is used for a macro its batch probe cannot read, as `#define TICK (abs(-1), 1)` and `#define BUMP (n++)` naming a local `n`; `macro` when it holds a macro whose expansion C cannot read where Cove asks, a call C reports an error for or a macro that is no expression; else `none`, as for `NULL` and a constant macro, and for what C does not evaluate, an operand of `alignof` or `sizeof`, though a `_Generic` in a macro's expansion counts all its associations. Change Signature rewrites these lists ([editors](../editors/refactoring.md#changing-a-signature)). For `take(next_id(), sizeof n)` on line 9, with `take` and `next_id` declared in the program:

```text
item|source/main.cove|9|5|0|9|10|9|19|effect|0|0
item|source/main.cove|9|5|1|9|20|9|29|none|0|0
list|source/main.cove|9|5|9|9|9|29|0|0
```

A `call` line, seven fields, says which parameter each argument of a call gives: `call`, the place of the called name, which the call's `list` line has too, the parameters' numbers, separated by commas, the callee's signature, and the byte range of each parameter in that signature, separated by commas. It stands for each call written in a module of the source root whose callee, after parentheses, each `*` and each subscript's array or pointer operand, has a name and parameters that Cove can tell: a function or method of any module, a C function, or a value that points to a function. A call of a function-like macro, of a clang builtin or of a name nothing declares has none.

The numbers count from 0 as `item` lines do, without `self`. There is one per argument, and one more after a `,` that no argument follows, so `f()` has one and `f(1,)` two. Every argument of `...` has the number after the last parameter's. `-` stands for an argument that gives no parameter: the receiver in `Area::area(&p)`, one too many, a name that is not finished or in error, and one that is not typed yet after a named one.

The signature and its ranges are empty for a function that Cove declares, whose declaration has a `list` line of its own. For any other callee, Cove writes the signature from its type. For `add(1, .b = 2)` on line 35 and `memcpy(to, from, 4)` on line 36:

```text
call|source/main.cove|35|5|0,1||
call|source/main.cove|36|5|0,1,2|void * memcpy(void *, const void *, unsigned long)|14-20,22-34,36-49
```

A `scope` line, three fields, names a module whose impls a file can call: `scope`, a module's file, and the file of a module whose impls it can call ([spec 3.5](../spec/3-impl-blocks-and-traits.md#35-impls-across-modules)): itself, a module it imports, or a module one of those passes on with an export line:

```text
scope|source/main.cove|source/main.cove
scope|source/main.cove|source/geo.cove
```

An editor offers a method whose member line is scoped only in a file whose scope lines name its file; `static` lines hold only functions the module of their place can call.

A `skip` line, four fields, names each run of lines an `#if` makes the build skip, which Cove does not read ([spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)): `skip`, the file, and the run's first and last line. An editor fades them; Rename and Change Signature offer the words on those lines as edits to confirm ([editors](../editors/refactoring.md#renaming)):

```text
skip|source/main.cove|4|5
```

A `rewrite` line, five fields, gives edits that an editor may offer where no diagnostic stands: `rewrite`, the file, the offsets in bytes where the place that offers them begins and ends, and the title and edits. The last field is written as a `fix` line's fields after `fix` are ([Fixes](#fixes)), and its backslashes and tabs are then escaped once more, so that it stays one field. Only files of the source root have such lines, of two kinds.

There is one for each `switch` over a Cove enum that lacks a case for a value and has no `default`, placed from its `switch` to before its `{` ([Adding missing cases](../editors/refactoring.md#adding-missing-cases)). For a `main.cove` that begins like this:

```cove
enum Color { RED, BLUE }

int f(Color c) {
    switch (c) {
    case RED:
        return 1;
    }
```

```text
rewrite|source/main.cove|47|58|Add the missing cases\t92\t92\t    case BLUE:\\n        break;\\n
```

There is also one for each declaration of a module or a trait, and each function of an inherent impl, that has no doc comment and can take one above it ([Adding a doc comment](../editors/refactoring.md#adding-a-doc-comment)). It is placed on the declaration's name, and its edit inserts the comment's layout. A function that [`warn_missing_docs`](projects.md#coveproject) warns at has one only with those warnings off, since the warning has the same edit as a [fix](#fixes). With them off, `f` in the file above has this one:

```text
rewrite|source/main.cove|30|31|Add a doc comment\t26\t26\t/**\\n *\\n *\\n * Parameters:\\n * - `c`:\\n *\\n * Returns:\\n * - `int`:\\n */\\n
```

Each module also has lines for what `m::name` reaches when `m` names it ([spec 2.5](../spec/2-modules.md#25-qualified-names)): its declarations, what it passes on with its export lines, and the C names and macros it passes on. An `export` line holds eight fields: `export`, the module's file, the name, its kind (or `none`), where it is declared (for a C name, in its header), and `1` for a static declaration, which only a test file reaches, else `0`. A module that passes on another whole, with no list, writes a `passes` line (`passes`, its file, the other's file), and export lines only for the names it resolves differently, with `none` for one it does not reach; its names are its export lines, then those of each module its passes lines name, in their order, the first of a name winning, without `none` names:

```text
passes|source/lib.cove|source/whole.cove
export|source/lib.cove|kept|function|source/part.cove|1|5|0
export|source/lib.cove|whole_helper|none||0|0|0
export|source/whole.cove|whole_fn|function|source/whole.cove|3|5|0
```

Here `lib::` reaches `kept`, which `lib` lists from `part`, and `whole_fn`, from `whole`, but not `whole_helper`, which is static in `whole`. A `cname` line, seven fields, gives each C name a module exposes whose export line names a Cove declaration of the module instead, which its importers still see unqualified: `cname`, the module's file, the name, its kind and its place, as in `cname|source/lib.cove|count|function|source/lib.h|3|5`. A `cprivate` line, seven fields like a `cname` line, gives each C name of a module's own `import c` headers that the module does not pass on, which its own file sees but its importers do not ([spec 2.2](../spec/2-modules.md#22-visibility)), as in `cprivate|source/lib.cove|lib_scratch|function|source/lib.h|5|5`. A `test` line (`test` and a file) names each test file of a test build.

A module that nothing imports, such as the module of `main.cove` or a test file, has export lines too: completion reads from them the names a file declares and the C names it passes on, and from its `cprivate` lines the C names of its own headers it keeps.

For completion at a name with nothing before it, three more kinds of line say what a file can name there ([editors](../editors/imports-and-completion.md#completion)). A `block` line, seven fields, gives each scope: `block`, the file, the line and column of the scope's start and of its end, and its kind. A function definition's scope runs from its name to its body's `}` and holds its parameters and type parameters; its kind is `method` for a function with `self`, `impl` for another function of an impl, and `function` otherwise. A compound statement's scope runs from its `{` to its `}`, and a `for`'s from the `for` to the last token of its body; their kind is `block`. A generic struct's scope, from its name to its `}`, a generic impl's, from `impl` to its `}`, and a trait's with type parameters, from `trait` to its `}`, hold their type parameters; their kind is `generic`. Each parameter list but a function definition's, from its `(` to its `)`, holds parameters of prototype scope (C23 6.2.1); its kind is `prototype`. A `decl` line belongs to the innermost scope that holds its place. For `main.cove` of the first example:

```text
block|source/main.cove|4|5|9|1|function
block|source/main.cove|4|12|9|1|block
```

A function body with a syntax error, which `cove check` goes on past, gives no block line for its function and no line for a name in it. Its keywords keep their `word` lines, and those of a number type their `number` lines. A `partial` line, four fields, says so: `partial`, the file, and the line and column of the function's name, as in `partial|source/geo.cove|12|5`. An editor that checks as the user types can keep its earlier index while one is printed, since the function being typed has lost its records in the new one, and say which body does not parse.

Some errors that typing makes give no `partial` line, since `cove check` reads on as if what is missing were there: a name missing after `.`, `->` or `::`, a `;` missing at the end of a line, and, inside a call's arguments, an operand missing before `)`, `,`, `]` or `;` and a `)` missing before `;`. So `add(1, )`, `add(1 + )` and `add(1;` have their `call` lines while they are typed. For an operand or a `)` missing in a call, the statement up to there gives no error but that one, as a count or a type there may be wrong only for what is missing.

A `header` line, two fields, says that its section's file is one the reading of the C headers read, as libclang named it: `header` and the file, as in `header|source/calc.h`. Every such file has one, also when the index says nothing else of it. An editor checks again each build whose index lists a header when that header's text changes.

A `binding` line, four fields, gives each module name a file binds, which it can put before `::`: `binding`, the file, the name and the module's file. An `import` line, with the fields of an export line, gives each name a file's imports bind unqualified, listed, renamed with `as` or brought by `*` ([spec 2.5](../spec/2-modules.md#25-qualified-names)); a name that two `*` imports give has none, since using it is an error. So a file sees unqualified its locals, the names of its own export lines that it declares or that are C names, its own cname and cprivate lines, the names of its import lines, and the C names of the export and cname lines of each module its binding lines name ([spec 2.2](../spec/2-modules.md#22-visibility)):

```text
binding|source/main.cove|geo|source/geo.cove
import|source/main.cove|Point|struct|source/geo.cove|2|8|0
```

An `unused` line, sixteen fields, gives each unused import of a module of the source root, and each unused entry of a used import's list, as `warn_unused_imports` finds them, whether or not the key is on: `unused`, the file, the start and the end of the import, its `;` included, or of the entry, its alias included, the warning's message, the title of its fix, the start and the end of the text whose deletion is the fix (for a whole import, its comments too, [Unused imports](../editors/imports-and-completion.md#unused-imports)), and those of the text this line adds to the deletion that removes all unused imports at once. The entries after the last one that stays go in one deletion, as do all of them when none stays; the first of them has it, and the others have `0` for all four numbers. For the imports of the warning example under [cove.project](projects.md#coveproject):

```text
unused|source/main.cove|2|20|2|23|'two' is listed but never used|Remove 'two' from the import|2|18|2|23|2|18|2|23
unused|source/main.cove|6|1|6|24|'math' is imported but never used|Remove unused import 'math'|6|1|7|1|6|1|7|1
unused|source/main.cove|7|15|7|16|no name that '*' brings from 'text' is used|Remove '{ * }'|7|12|7|18|7|12|7|18
```

When the check found an error, no import is judged, and one `paused` line, `paused` and the number of errors, as in `paused|1`, says so instead, so an editor knows that its unused imports are not known.

An `importable` line, four fields, gives each module an import could name in this build: `importable`, the module's file, its module path, and `1` for a test file of a project's source root ([spec 7.8](../spec/7-8-tests.md)), which an editor offers only in a test file, else `0`, so a single file's check marks none. They are the modules the program loads, the entry and test files included, and every other module that [Finding modules](projects.md#finding-modules) finds in the source root, the `COVE_PATH` directories and the system directory, by its target file where the build's architecture has one ([spec 2.7](../spec/2-modules.md#27-target-files)), unsaved files included. A module whose import cannot tell its file while the target is unknown is left out. When a file of std is checked on its own, its directory is the source root, and the other files there are listed by their `std::` names only. Where a `module` line names the files the program loads, these name what an import could load. The check walks the search directories for them, following links as module search does, skipping directories whose names cannot be a module segment and links back to a directory they are in:

```text
importable|source/geo.cove|geo|0
importable|source/geo_test.cove|geo_test|1
importable|source/net/http.cove|net::http|0
importable|/usr/local/lib/cove/std/io.cove|std::io|0
```

A `number` line, six fields, names each place where a number type is written or declared: `number`, the place, the number type, and a C name or nothing. The number types are `bool`, `char`, the integer types up to 128 bits, `float`, `double` and `long double`. There are three kinds of place:

- A keyword of the type. Each of its keywords has a line with the whole type, in whatever order they stand and with `const` or `static` between them. The keyword of a vector or matrix, as in `float<4>`, has its element's type.
- The name of a Cove typedef of a number type, where it is declared. The line gives the type without qualifiers.
- A typedef of a C header, or a macro that names such a type, where it is declared. The last field is its name, as one macro call in a header can declare several typedefs at one place.

A `limits` line, three fields, gives the size and the limits of each number type: `limits`, the type and the text that hover shows. For `static const unsigned long k = 3;` on line 3 of a file that uses `size_t`:

```text
number|source/main.cove|3|14|unsigned long|
number|source/main.cove|3|23|unsigned long|
number|/usr/lib/llvm-20/lib/clang/20/include/__stddef_size_t.h|18|23|unsigned long|size_t
limits|unsigned long|8 bytes, 0 to 18,446,744,073,709,551,615 on x86_64-pc-linux-gnu
```

The numbers are clang's, asked with the flags of this build, and hold on the target the text names. So `char` is `0 to 255` for AArch64 Linux or with `-funsigned-char`. The limits of a floating type have as many digits as give the same value back when read as that type.

Two modules can read one place of a header as different number types, with a `number` line for each. An editor cannot tell which one a use means, so it shows neither.

There is a `keyword` line, two fields, for each keyword of the language, such as `keyword|return`.

The `worddoc` lines have three fields: `worddoc`, a key and one line of the key's text, in order, its empty lines included. Every key that a `word` or `keyword` line names has its text: each keyword, import line word, attribute and clang builtin that the compiler explains, each other prefixed attribute that a `word` line names, which shares one text about a compiler's own attributes, and each other builtin that a `word` line names, which shares one text too. A builtin's text, its own or the shared one, holds the paragraph that says only the C compiler knows it, before its `See:`. A text of its own, but for that of `[[unsequenced]]` and `[[reproducible]]`, also has an `Example:` section: that label, or `Example (not run):` where Cove's tests only compile the code, then directly below it a fenced `cove` block. The section comes before the `See:`, and before a builtin's paragraph about the C compiler. The text is Markdown, and its last paragraph starts with `See:` and names the specification's section, the C23 clause, or both:

```text
worddoc|break|`break` ends the innermost `while`, `do`, `for` or `switch` that holds it, and control goes on after that statement.
worddoc|break|
worddoc|break|Leaving a block runs that block's pending `defer` statements, latest first. A deferred statement cannot hold a `break` that leaves it.
worddoc|break|
worddoc|break|Example:
worddoc|break|```cove
worddoc|break|import std::libc::assert;
```

Each segment of an import path is a `namespace` name, pointing to the module the path up to it names when the program loads one: `std` in `import std::string;` points nowhere, as `std` is no module. So is the module before `::` of a C name (`io` in `io::printf`, with `std::libc::io` imported as `io`), and a C name in an import's list points to its header, as `m::name` would. A label has a `decl` line and each `goto` a `use` line pointing to the label of that name in the same function.

What the index leaves out: attribute arguments, which name no Cove declaration, though their keywords have `word` lines, and string pieces a `.cove` file defines. The type of an impl on a built-in type or a pointer to one, such as `int` in `impl int`, has a keyword, not a declaration, and so no target.

### One file's index

`cove check --index --entry FILE` checks FILE in place of the program's entry file: `source/main.cove` in a project, also in a library, which has none, or the file named on the command line. FILE sees the same modules and gets the same flags as that file would. It does not have to exist on disk if `--unsaved` gives its text.

The index then holds FILE's section alone, with the lines about what FILE itself writes. The names point to other files as usual, but no other file has lines, and the lines about the whole program, such as `scope`, `member` and `unused` lines, are left out.

The VS Code extension checks the examples in doc comments this way ([Examples in doc comments](../editors/checking-and-navigation.md#examples-in-doc-comments)). `--entry` does not go with `--tests`, which has no entry file.

## Fixes

`cove check --index` also prints, on stderr, the fixes it knows for its errors and warnings: a `fix` line after the diagnostic it belongs to and that diagnostic's notes, one line per fix. A check that stops before it writes an index prints them too. Without `--index`, `cove check` prints none, nor do the other commands. [Quick fixes](../editors/checking-and-navigation.md#quick-fixes) lists the diagnostics that have one.

A fix is offered only if applying it removes its diagnostic, though the next check may then report another error at the same place. Where Cove cannot write a correct edit, there is no line. A diagnostic in a file outside the source root, such as std's, has none either.

The line holds `fix`, the title, and three fields per edit, separated by tabs: the offsets in bytes where the replaced text begins and ends, and the new text. The rules for reading it:

- Offsets count from 0 in the text of the diagnostic's file as the check read it, and every edit is in that file.
- An insertion has two equal offsets. The edits of one fix do not overlap, and insertions at one offset stand in the order given.
- In every field, a backslash, a newline and a tab are written `\\`, `\n` and `\t`.

For `int main() { std::string::Str s; return 0; }` alone in `main.cove`, with `|` for each tab of the `fix` line:

```text
main.cove:1:14: error: unknown module 'std' in 'std::string::Str'; is it imported?
    1 | int main() { std::string::Str s; return 0; }
      |              ^
fix|Import 'std::string'|0|0|import std::string;\n\n|13|24|string
```

## Names

`cove check --names FILE` prints, instead of the index, what each module that an import could name declares, and how FILE, a file of the checked program, comes to write a name of it. The notes about names that are not imported read the same list ([Names that are not imported](../editors/checking-and-navigation.md#names-that-are-not-imported)), and the extension completes such names from it. In a project the command needs no other file; a file outside one is named twice, as in `cove check --names main.cove main.cove`.

The output has the index's form: its first line, then sections. The section of a module's file holds its names, and one file can have several sections, whose lines a reader puts together. The modules are those of the index's `importable` lines, but beside a single file only those directly in its directory. Each one's names come as `module`, `export`, `cdecl`, `doc` and `span` lines, with the fields they have in [the editor index](#the-editor-index). A module has an `export` line for a name that `m::name` reaches ([spec 2.5](../spec/2-modules.md#25-qualified-names)) if one of these holds:

- The module declares the name, or one of its own `import c` headers does and the module passes it on.
- The module declares nothing of its own and only passes names on, as `std::types` does, and the name is in one of its export lists or has a line for a module that it passes on whole. A C name has no line there if a submodule that the module passes on imports its header itself: `printf` has one for `std::libc::io`, not for `std::libc`.

Statics and Cove names that start with `_` have no line, a C name that contains `__`, which no import can list (spec 3.6), has one, and no `passes` or `none` line is needed, since each module's lines are complete.

An `extends` line gives a function that an impl in the module defines, on any type. The error for a missing method names its module by these lines. It holds two fields: `extends` and the function's key, which is the type that the impl is on, then `.m` for a method or `::f` for a static function. Functions whose names start with `_` have no line. The key writes the type so that no two types share one:

- A Cove struct, generic or not, is its module and name, as `std::list::List`.
- A C struct is its name, then `@` and the place of its declaration, as `struct node@./node.h:1`.
- An instance or a pointer is written as in messages, then has `@` and one of the forms above for each struct in it, as `struct Box<int>@p::Box`.
- Any other type is written as in messages, as `char *`. A family of vector or matrix types has `T` for its lane type, whatever the impl calls it, as `T<3>`.

For example, a line of `std::fmt` and one of `std::math`, with `|` for each tab:

```text
extends|std::string::Builder.append_double
extends|T<4,4>::ortho
```

A module that Cove cannot read has an `unread` line in place of those lines, and costs no other module its names:

| Field | Meaning |
|---|---|
| 1 | `unread` |
| 2, 3 | the module's path and its file |
| 4 | the names its text may declare, separated by spaces: those outside all brackets, in an `enum`'s braces and in its export lines; every name of the text if its brackets do not match; `*` if Cove cannot tell them |
| 5 | why it cannot be read: the error that stopped its reading |

After them comes a `reach` line for each module whose names FILE can come to write, a test file's only if FILE is one:

| Field | Meaning |
|---|---|
| 1 | `reach` |
| 2 | the module's file |
| 3 | what FILE writes before the name, as `io::`, or nothing |
| 4 | where to insert text in FILE, in bytes from 0; `0` when there is nothing to insert |
| 5 | the text to insert, with `*` where the name goes; empty for none |

Field 5 of both lines writes a backslash, a newline and a tab as a `fix` line does. A module has no `reach` line if FILE brings in its names with `{ * }` already, if it is FILE itself, or if no name for the import is free. For a file whose only import is `import std::io { File };`, with `|` for each tab:

```text
reach|/usr/local/lib/cove/std/io.cove||21|, *
reach|/usr/local/lib/cove/std/os.cove||0|import std::os { * };\n
```

If FILE's program has an error, that error is reported and the exit status is 1. After one that stops cove before it has bound the imports, as a syntax error outside a function body, the names of the modules the program loads are missing; the rest is printed.

Cove reads the modules once and keeps the result in the C headers' cache directory, `$XDG_CACHE_HOME/cove/c-headers`. It reads them again when a file it read, a place where one of their headers would be found first, or a package's flags have changed.

## The extract query

`cove check --extract <kind>:<begin>:<end>:<file>` makes one edit for an editor's Extract variable, Extract function and [Inline variable](../editors/refactoring.md#inlining-a-variable) ([editors](../editors/refactoring.md#extracting-a-variable)): `<kind>` is `variable` or `function`, which bytes `<begin>` to `<end>` of `<file>` become, or `inline`, for the variable named at byte `<begin>`. The offsets count bytes from 0 in the text the check reads, the `--unsaved` text included; `<file>` is absolute, or relative to the project directory in a project and to the current directory for a single file, as for `--unsaved`, and comes last, so that it may hold `:`. The check runs as usual, its diagnostics on stderr and its exit status the check's, and once name resolution has finished without an error it prints the answer on stdout instead of anything else; `--extract` with `--index` is an error, and so is a request of another form.

The answer is lines of tab-separated fields: a `refuse` line alone, or a `fix` line, which the others follow:

| Line | Fields |
|---|---|
| `fix` | the action's title and the edits of `<file>`, as the fields of a [`fix` line](#fixes) |
| `rename` | the byte offset, in the edited text, of the name the edits make up, at its use where the selection was, for the editor to rename |
| `message` | what to tell the user once the edits are made |
| `refuse` | why the selection cannot be extracted, or the variable not inlined, as a message for a person |

The edits are not checked: the editor checks the text they give in each build before it applies them. The name is `value` or `helper`, or the first of `value2`, `value3`… that is no word of the file. Blanks at both ends of the selection do not count, and a function's statements may have whole comments beside them, which move too. `--indent N` gives the steps by which the body of a new function is indented, `N` spaces or a `tab`; without it they are four spaces.

For the selection `p.x * i` in `total += p.x * i;`, with `|` for each tab and made-up offsets:

```text
fix|Extract variable|656|672|auto value = p.x * i;\n        total += value
rename|695
```

For the array `buf` of [Variables that later code uses](../editors/refactoring.md#variables-that-later-code-uses), whose declaration stays, with made-up offsets:

```text
fix|Extract function|71|158|List<int> xs = helper(&buf);|192|192|\n\nstatic List<int> helper(char (*buf)[4]) {\n    List<int> xs = {};\n…\n    return xs;\n}
rename|86
message|The new function returns copies. If a call in it keeps the address of 'xs', that address is invalid once the function returns.
```

For `inline`, `<begin>` is a byte of the variable's name, at its declaration or a use, or the one just after the name, and `<end>` is not looked at beyond being no smaller. For `long l = n + 1;` used in `f(l)`, with made-up offsets:

```text
fix|Inline variable|197|217||379|380|(long)(n + 1)
```

`cove check --extract parameters:<list>` reads `<list>`, a function's parameters as an editor's Change Signature has them typed, by the parser and nothing else: no project, no file and no header, and the exit status is 0. A type may be any name, and what a default names is not looked up. The answer is a line per parameter, whose fields are the list's text, blanks and comments included:

| Line | Fields |
|---|---|
| `parameter` | the text before the parameter's name; the name, empty for none; the text after it; for a parameter with a default, the text after its `=` |
| `variadic` | the variable arguments, `...` with their name |
| `refuse` | why the text is no parameter list |

For `int (*rows)[4], int n = 2`, with `|` for each tab:

```text
parameter|int (*|rows|)[4]
parameter| int |n| | 2
```

The refusals are messages meant to be shown, not a list to match: [Extracting a variable](../editors/refactoring.md#extracting-a-variable), [Inlining a variable](../editors/refactoring.md#inlining-a-variable) and [Extracting a function](../editors/refactoring.md#extracting-a-function) say what each covers. A file the build does not load gets `refuse` with `cove does not load <file> in this build.`
