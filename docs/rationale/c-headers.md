# C headers

`import c "stdio.h";` reads a C header. Cove then knows its functions, types and macros, and can attach methods to its structs. Rules: [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor), [spec 3.7](../spec/3-impl-blocks-and-traits.md#37-impls-on-c-structs).

```cove
// clib.cove
import c "stdio.h";

impl FILE {
    void line(const char *text) {
        fputs(text, self);
        fputc('\n', self);
    }
}

int main() {
    stdout.line("hi");
}
```
```c
// generated C, abridged
void clib__FILE__line(FILE *self, const char *text) {
    fputs(text, self);
    fputc('\n', self);
}
int main(void) {
    clib__FILE__line(stdout, "hi");
}
```

**Why.** The point of Cove is that C libraries keep working, so a header has to be usable as it is. Cove reads it with libclang and the C compiler's flags, instead of guessing from the text. That gives the types that `.` and must-use need. A macro that stands for a value has that value's type, so `stdout.x` is `stdout->x`.

Cove compiles with `-D_DEFAULT_SOURCE`. Under `-std=c2x`, glibc declares only ISO C's names, so `clock_gettime`, `O_CLOEXEC` and `fileno` were missing: std declared `fileno`, `flockfile` and `funlockfile` in Cove, and `std::bench` used `timespec_get` in place of `clock_gettime`. A flag reaches libclang and clang alike and comes before the user's, so `-U_DEFAULT_SOURCE` still removes it.

In your own modules, a header makes visible only what it declares, not what it includes: `stdio.h` does not bring `size_t`. So the imports of a file say what it uses. `c_visibility = "transitive"` gives C's meaning back. Every `#include` counts, also one that an include guard skips. So what a header makes visible does not depend on which module included a shared sub-header first. A header may repeat a declaration under its own `#if`, as glibc repeats `off_t`, and that makes the declaration visible too. Cove reads such a header once more alone, so what a header makes visible does not depend on what was read before it.

The generated C of each module holds its own C file only: the headers of its imports at any depth, and its own headers. So the macros of a header reach only the modules that import it, and what Cove reads for a module is exactly what the C compiler sees for it. A name or tag in that C that the module cannot see still works, typed, with a warning that says which module to import.

Cove keeps what libclang reports, so no later decision guesses from text. Each C name records what it is: a variable, a function, a constant or a macro. So `first_pair.swap()` on a header's global passes `&first_pair`. A macro whose expansion C can take the address of, such as `#define FIRST (g_pairs[0])`, is passed by address too; a probe beside its type probe answers that. Cove asks clang whether a mocked C function returns, by a call of it that ends a function returning a value. It asks because the function's attributes reach libclang in several spellings, and `[[gnu::noreturn]]` in none.

A type that Cove does not model keeps its C spelling, so a question can write a stand-in of `_Float16`. The macro of a `-D` flag is a line of the C file that libclang reads, so Cove types and checks it like a header's macro. A tag has one record per definition. So two headers may define `struct node` differently, and a module whose C file only declares the tag finds it incomplete, as its C does. A tag that nothing the module's C reads declares is a new, incomplete tag, as in C. So Cove reports each use that needs it complete where C would, rather than at the build. A Cove type that the generated C defines under a tag's name is what C reads, so Cove reads it too. An instance's or a copy's C name exists only once the C is printed. So Cove leaves a tag with the form of a generated C name, a results struct's included, to the C compiler, and says so. That form is the C name of a generic or of a function with several results followed by `__`, the names the generated C makes; a module's prefix alone makes none, so `struct main__node` stays exact.

The headers of a module's imports come in the order of the modules' names, `std`'s first, then `ext`'s, then the others. The order of the import lines would be the other choice, as in C. But a header can change what a later one declares, so moving an import line could then change a program, and a tool could not sort the lines. `std` comes first so that no macro of a project's header reaches a system header that `std` reads. Names also give a library one order in every program, whichever file imports it.

**Cost.** Reading headers is compile time: about 320 ms for `std::libc` (2026-12-26, libclang 20, WSL2 with 24 threads). A cache keeps the result, and the next build reads the cache instead. Each distinct module C file is one more parse when the cache cannot be used; most modules share one. A type definition is in the types header of its import cycle. So changing it compiles again only the modules whose C includes that header.

You cannot choose the order of two imported modules' headers by their import lines. If a module's header needs another module's header first, that module imports the other one, as then its own headers come later. Within one module, the order of the `import c` lines stays yours. Sorting the names costs nothing that the timings of `cove check` show.

The address probe adds a line per object-like macro to the probe parse. Each mocked C function costs one question, kept in the answers cache. Cove's `-D_DEFAULT_SOURCE` gives every module a C file, which the modules without headers share. What a header declares is kept once, in memory and in the cache, and shared by every C file that reads the header alike. So the many C files of a program, which mostly read the same headers, cost little each. With a copy per C file, the header cache of `tests/std` was more than six times as large, and a warm `cove check --tests` of it took about 1.6 times the time and memory (2026-12-26). When the files of a header test another header's macro, Cove parses that header twice more, alone, once a run. That adds about 0.2 s to a cold `cove check --tests` of `tests/std`; a warm build reads the result from the cache.

**Not chosen.**

- Reading every header of the program as one C file: C libraries declare shared typedefs in several headers under guards. Only the first header read would then declare them, and the modules of the other headers would not see them.
- One types header shared by every module: the C of every module would then see every header and the macros of every header. So a name that a module cannot see would still compile, and a macro of one module's header would replace a name in another module's code.
- Reading `noreturn` from the declaration libclang prints: libclang 18 prints `[[noreturn]]` as `[[_Noreturn]]` and shows `[[gnu::noreturn]]` nowhere.
- One tag per name for the whole program: a module whose C file only declares a tag would use members its C never sees. With two definitions, Cove would have to guess which one.
- Supporting gcc as well: two C implementations answer differently (research/c-oracle.md, §3.3), and every answer would need the build's compiler to confirm it.
- Reading each module's own headers together, without the headers of its imports: every module with the same headers shares one C file. A header read alone answers for every module and C file that includes it, also inside one module, for `export c`.
- `#define _DEFAULT_SOURCE` first in the generated C: a `-include` flag, or a C file of the user's that includes `stdio.h` before a Cove header, reads the headers before it, and `-U_DEFAULT_SOURCE` could not remove it. The C needs `-std=c2x` on its command anyway.
- `_GNU_SOURCE` by default: GNU's names go beyond POSIX, and std declares the few it uses (`memrchr`).
