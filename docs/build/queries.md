# Queries

`cove query KIND SUBJECT` answers one question about a program's names in a few lines, for AI agents and other tools that would otherwise grep and read whole files: where a name is declared, what it is, who uses or calls it, what it calls and what implements it. In a project it checks the program, when `source/main.cove` exists, and the test build, when a `*_test.cove` file exists, as `cove check --index` and `cove check --tests --index` would, and answers from both indexes ([The editor index](editor-index.md#the-editor-index)); the two checks run side by side, each in a process of its own, so a query takes about as long as the longer one; with a file after the subject it checks that file's program. Nothing is stored: each query checks again, so an answer is never older than the files, and `--unsaved` gives the editor's text as for `cove check`. The diagnostics of each check that counted an error go to stderr before the answer, as that check prints them. After the answer comes a note for each function body with a syntax error, whose calls and uses the index leaves out, as in `note: source/geo.cove:45:5: the body of 'broken' does not parse, so its calls and uses are left out`, then a note for each check that counted an error, naming it as you would run it, with the query's options and its file quoted for the shell:

```text
note: 'cove check' found 2 errors, shown on stderr, so answers may be incomplete
note: 'cove check --tests' stopped before name resolution with 1 error, shown on stderr, so no answer comes from it
```

When no check gives an index, their diagnostics are the output, and when they reported none either, the one line `'cove check' stopped before name resolution and reported nothing, so there is nothing to query`. A test build runs also when `source/` cannot be walked for test files, and then reports why. A check that ends because libclang cannot be loaded reports what it found before, and that error comes last, once for both checks. A check whose process ends otherwise than by sending its results, killed for instance, gives no answer and the error `cove: error: 'cove check' ended with Killed before it sent its results, so there is no answer`, one for each such check, and killing the query ends its checks.

The subject is a name or a place:

| Subject | Names |
|---|---|
| `twice` | every declaration called `twice` at file scope, a function by its first declaration, every impl function, trait function and field of that name, and the C declarations and macros of that name the program uses, each in its name space of C, so a member of each struct or union, a tag and any other name that one macro call declares at one place are subjects of their own |
| `geo::twice`, `Point::sum` | those whose scope path ends in `geo` or `Point`: the module's name, as its `module` line gives it, `geo` for `source/geo.cove` and `std::io` for std's `io`, then the container the index gives: the impl, `Point::Area` for `impl Area for Point`, the trait of a trait's function, `Area`, or the struct or union a field belongs to |
| `Vec3f::sum`, `float<3>::sum`, `size_t::lanes` | a function of an impl on the type a typedef names, Cove's or a header's, however the impl's head names the type, as `T::f` names one in code ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)), with a note where the impl does not apply to that type, as such a call reports with its reason ([spec 8.6](../spec/8-generics.md#86-generic-impls), [8.7](../spec/8-generics.md#87-bounds)), or of an impl on the type spelled as the answers spell it, as `float<4,4>`, `unsigned long`, `char *` or `struct Pair<int>`, an instance's module paths written in full or left out, as the list below the table says, whose functions it names, and those of its generic's or family's impls that its own do not hide, as its typedefs do, with or without impls of its own, so a family impl's functions are named through each member's spelling, `double<3>::Named::kind` ([spec 8.6](../spec/8-generics.md#86-generic-impls)); the module before it is the function's, as for a struct, so `geometry::Vec3f::sum` names a `sum` of an impl in module `geometry` |
| `source/main.cove:10:27` | what the name at line 10, column 27 (in bytes) of that file is declared as |
| `source/main.cove:10` | the first declaration on line 10, else its first name |

An instance in a subject, as in `struct Box<struct P>::first`, is matched by its spelling with every module path, which the indexes of both builds give alike:

- Each struct, union or enum in it may have its module path written in full, `struct box::Box<struct geo::P>`, or left out, `struct Box<struct P>`, a whole path or none.
- The generic's `struct` may be left out, `Box<struct P>`.
- The instance may follow the function's module, `box::struct Box<struct P>`, as a typedef may, and come before a pointer's ` *`, `struct Box<struct P> *`.
- Where it fits more than one instance, those it writes exactly as an index spells them or with every path win.
- Where more than one still fits, the subject is an error naming each with every module path: `cove: error: 'struct Box<struct P>' names more than one type: 'struct box::Box<struct geo::P>', 'struct box::Box<struct ui::P>'`.

Answers and notes name an instance with every module path, so an answer's container is a subject. The instances a subject can name are those the index names ([Editor index](editor-index.md#the-editor-index)): those the generated C defines. A check with errors generates no C, and names those it would define as far as the errors leave them known.

A local is found by its place only, and so is a C declaration with a qualifier. A relative file is taken from the directory `cove` was started in. A Cove file that no index holds, as a subject's file or the file of `outline`, is an error that says why, naming the checks that ran: `cove: error: 'source/old.cove' is in no build: neither 'cove check' nor 'cove check --tests' loads it`, as no import reaches it or a target file of another architecture stands for it ([spec 2.7](../spec/2-modules.md#27-target-files)); while a build's check stops before name resolution, which might have loaded it, `cove: error: no index holds 'source/old.cove': 'cove check --tests' stopped before name resolution; its errors are shown above`; and for a file that cannot be read, `cove: error: cannot read 'source/none.cove'`.

| Kind | Answer |
|---|---|
| `def` | a declaration line for each declaration the subject names: its place, its kind as the index gives it, its name after its container, an impl's container being the type it is on as the index's `container` field gives it, an instance with every module path, as `struct geo::Box<struct geo::P>::first` ([Editor index](editor-index.md#the-editor-index)), `float<3>::sum` for `sum` in `impl Vec3f` with `typedef float<3> Vec3f;`, a C member's after its struct's or union's name, as `struct tm.tm_year`, and its lines from its first to its signature's last, as the index's `span` line gives them, on one line, the last cut where its doc comment, the `doc` line's, starts; other comments stay as written |
| `show` | for each, its declaration line, then its doc comment, as its `doc` line places it, and its lines, at most 50: a function's definition, also of a function declared before it, else the declaration's lines; for a function of a trait impl, then ``From `Area::area` (source/geo.cove:11:9):`` and its trait function's doc comment, when that has one; for a C declaration, then ``Documented for `twice` (source/kit.cove:3):`` and the lines of the comment of the doc statement that documents the name the subject spells, in its name space of C, as hover shows it, without the lines that belong only to other names, which the heading then says, ``Documented for `ENOENT` (…/errno.cove:50), without its other names' paragraphs:``, headed by every name at the declaration's place that the same lines are for, each by its key in C's name spaces, as `struct tm.tm_year` for a member, whatever names its struct, as one place may declare several ([spec 2.8](../spec/2-modules.md#28-documenting-c-names)) |
| `refs` | each use of it where its name is written, with the function it is in, then each call Cove makes where no name is written, as `callers` lists them, marked `called where no name is written (an operator, a subscript or a conversion):` before its line; of a C declaration, the uses of its own name in its name space, not those of other names the same place declares |
| `callers` | each function that uses it as a function, with the lines of its calls, of its calls through a trait, of the calls Cove makes where no name is written, an operator of `std::ops`, `s[i]` or `x[a:b]` on a type of std that has them ([spec 7.14](../spec/7-14-arrays-as-slices.md)), a string type's view or a lookup's key form, worded `calls on line 63 where no name is written (an operator, a subscript or a conversion)`, of its address taken and of a macro call that names it, each a line of its own; such uses outside every function under their file; of a C declaration, as for `refs`, only uses of its own name, and the uses of an object-like macro whose value is the function, as `cb(1)` is a call of `real` after `#define cb real`, a read of it its address taken |
| `callees` | for each, the functions and methods its body calls, those Cove calls where no name is written included, as `callers` words them, also through an object-like macro whose value is one, as `callers` says, the pointers and other macros it calls, with the lines of those calls, and what can be called, a function, a method or a value of a `callable` line, whose address it takes, that it passes to a macro or whose value it reads, as `callers` words them |
| `impls` | the impls of a trait or on a type, on the type a typedef names however their heads name it, each that does not apply to it marked `(does not apply to the type, spec 8.6, 8.7)`, or the impl functions that define a trait's function |
| `outline` | the declarations of the file the subject names |

A file is judged by what a build read: a module's file or a header, `tool` too for a script without `.cove`, and a declaration is a C one where a `cdecl` line marks it. A trait's function stands for the functions of its impls: `refs` and `callers` of it include theirs, and `callers` of an impl's function include the calls through the trait, which may reach it. For a project whose `source/geo.cove` declares `struct Point` and `struct Square`, a trait `Area` with a function `area`, `impl Point` with a method `sum`, `impl Area for Point`, `impl Area for Square` and, at its end, `twice`, and whose `source/main.cove` imports `Point`, `Square` and `twice` from it:

```cove
// source/geo.cove, lines 32 to 43
/**
 * Twice the area of `shape`.
 *
 * Parameters:
 * - `shape`: the shape.
 *
 * Returns:
 * - `int`: twice its area.
 */
int twice<T: Area>(const T *shape) {
    return 2 * shape.area();
}
```

```cove
// source/main.cove, lines 3 to 10
int total(const Point *p) {
    return p.sum() + p.area();
}

int main() {
    Point p = { .x = 2, .y = 3 };
    Square s = { .side = 4 };
    int all = total(&p) + twice<Square>(&s);
```

```console
$ cove query def twice
source/geo.cove:41:5: function twice: int twice<T: Area>(const T *shape)
$ cove query refs twice
source/main.cove:1:29: import geo { Point, Square, twice };
source/main.cove:10:27: in main: int all = total(&p) + twice<Square>(&s);
$ cove query callers Point::Area::area
source/main.cove:3:5: function total: calls on line 4
source/geo.cove:41:5: function twice: calls through trait 'Area' on line 42, which may call another impl
$ cove query callees total
source/main.cove:3:5: function total: int total(const Point *p)
  source/geo.cove:15:9: method Point::sum: int sum() const
  source/geo.cove:21:9: method Point::Area::area: int area() const
$ cove query impls Area
source/geo.cove:20:15: impl Area for Point
source/geo.cove:26:15: impl Area for Square
$ cove query show twice
source/geo.cove:41:5: function twice: int twice<T: Area>(const T *shape)
   32 | /**
   33 |  * Twice the area of `shape`.
   34 |  *
   35 |  * Parameters:
   36 |  * - `shape`: the shape.
   37 |  *
   38 |  * Returns:
   39 |  * - `int`: twice its area.
   40 |  */
   41 | int twice<T: Area>(const T *shape) {
   42 |     return 2 * shape.area();
   43 | }
$ cove query outline source/main.cove
source/main.cove:3:5: function total: int total(const Point *p)
source/main.cove:7:5: function main: int main()
```

For a module `linear` with `typedef float<3> Vec3f;` and a module `geometry` with `impl float<3>`, whose method is `sum`, and `impl Zero for Vec3f`:

```console
$ cove query def Vec3f::sum
source/geometry.cove:9:11: method float<3>::sum: float sum() const
$ cove query impls Vec3f
source/geometry.cove:8:1: impl float<3>
source/geometry.cove:14:15: impl Zero for Vec3f
```

What an answer cannot follow, it says. For a function `twice` whose address `main` takes, and which a file-scope `int (*g)(int) = twice;` takes too, and a `main` that calls a pointer `fp` and a macro `CALL` of a header `call.h`:

```text
source/main.cove: file scope: takes its address on line 2 (calls through that pointer are not followed)
source/main.cove:4:5: function main: calls on lines 6, 9
source/main.cove:4:5: function main: takes its address on line 7 (calls through that pointer are not followed)
```

```text
source/main.cove:4:5: function main: int main(void)
  source/geo.cove:2:5: function twice: int twice(int x)
  source/geo.cove:2:5: function twice: takes its address on line 7 (calls through that pointer are not followed)
  source/main.cove:7:11: variable fp: calls through it on line 8: the functions it points to are not followed
  source/call.h:1:9: macro CALL: calls on line 9: the calls in its expansion are not followed
```

A function passed to a macro counts as its expansion uses it, as libclang reads the call ([The editor index](editor-index.md#the-editor-index)): `CALL(twice)` with `#define CALL(f) f(1)` calls `twice`, and where Cove cannot tell the use, as for a C name or a call C rejects, the line says `passes it to a macro on line 9 (what the expansion does with it is not followed)`. A pointer to a function can be called too, so `callers fp` lists its calls, `(*fp)(1)` among them, and the same lines as a function's, with `reads it on line 10 (calls through the value read are not followed)` where its value is read, as in `g = fp;` on that line; so can an array of such pointers, `fps[0](1)`, a pointer to one, `(*pp)(1)`, and an object-like macro whose value is one, as glibc's `sa_handler`, whose calls `callees` lists as calls through it. The callers of a value that cannot be called are `(none)`.

A kind with nothing to answer prints `(none)`. The exit status is 0 for an answer, 1 for a subject that names nothing (`cove: error: no declaration named 'twise' (a local is found by its place, FILE:LINE:COL)`), which the notes of the checks that counted errors still follow, as those errors may be why, or for checks that stopped before name resolution, which print no index and show the errors that stopped them as `cove check` does, a missing entry file or malformed `--unsaved` text among them, and 2 for a command line it rejects.

Limits: a qualifier matches the end of the scope path, so `Area::area` names both the trait's function and the impls' functions that define it; a type is no subject alone, so `impls` takes a typedef of a built-in, pointer, vector or matrix type, not `float<3>`; a function body with a syntax error, which the index leaves out, has no calls or uses, which the note after the answer says.

## For AI agents

`cove-mcp`, which `make install` installs beside `cove`, offers the seven kinds to an AI agent as tools of the Model Context Protocol (MCP): `cove_def`, `cove_show`, `cove_refs`, `cove_callers`, `cove_callees`, `cove_impls` and `cove_outline`. Each takes `subject`, as `cove query` does, and an optional `path`, the project directory or a `.cove` file, by default the directory the server runs in; a file in the subject is relative to the project directory, or to the `.cove` file's directory, as the answers spell files, or absolute. Each returns the answer's lines, or cove's error with the result marked as an error. A line that is not one JSON-RPC request object, a batch included, gets the error Invalid Request, and a call whose `params`, tool name or `arguments` are not of the shapes above, a missing `subject` included, gets Invalid params; cove runs with no standard input, so it never reads the requests. It is a Python script that needs Python 3.9 or later and only its standard library, and it runs `cove query` for each call: the cove that `COVE` names, else the `cove` beside it, else `cove` on `PATH`. A relative `COVE` with a `/`, as `build/release/cove`, names a cove in each checkout, and several, separated by `:`, name several in order of preference, as this repository's `build/release/cove:build/debug_checked/cove`; a list with an absolute or a bare entry runs its first entry for every call. A call runs one of the checkout that holds its `path`, the nearest directory at or above it with a `.git` entry, so that a git worktree's answers come from its own compiler and std. It runs the first built since the last change of a `.cpp` or `.h` file under the checkout's `src/`, so that an editor's swap file there is no change, else the most recently built, and then the answer ends with `note: /home/u/cove/build/release/cove was built before /home/u/cove/src/main.cpp changed, so the answer may not be the current compiler's; build it again`. When the checkout has none built, the same rule picks among those relative to where the server started, and the answer ends with `note: answered by /home/u/cove/build/release/cove and its std, as /home/u/cove/.worktrees/x has none built`.

A `.mcp.json` at a project's root registers it for Claude Code, which asks once before it starts a project's server:

```json
{"mcpServers": {"cove": {"command": "cove-mcp"}}}
```

Two sentences in an agent's instructions make it use the tools: "For `.cove` files use the `cove_*` tools instead of grep and reading files: `cove_def` and `cove_show` for a declaration, `cove_refs` and `cove_callers` before changing one."
