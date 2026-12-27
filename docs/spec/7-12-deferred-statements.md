# 7.12 Deferred statements

`defer` before a statement postpones that statement, the deferred statement, until control leaves the block holding the `defer`: at the block's closing `}`, or by a `return`, `break`, `continue` or `goto` that leaves it. The rules follow ISO/IEC TS 25755, the defer technical specification that C2y is expected to adopt as `_Defer`, narrowed where the last bullets say.

```cove
int first_byte(const char *path) {
    FILE *in = fopen(path, "rb");

    if (in == nullptr) {
        return -1;
    }

    defer fclose(in);

    char *buffer = malloc(4096);

    if (buffer == nullptr) {
        return -1;          // runs fclose(in)
    }

    defer free(buffer);

    return fread(buffer, 1, 4096, in) > 0 ? buffer[0] : -1;    // runs free(buffer), then fclose(in)
}
```

- **Placement.** A `defer` is an item of a block, `{ ... }`. It cannot follow a label or an attribute, or be the body of `if`, `else`, a loop or a `case`. The deferred statement is any statement but a declaration, a block included, and may hold `defer`s of its own, which run when its own blocks end.
- **When it runs.** Reaching `defer` runs nothing. The deferred statement runs when control leaves the defer's scope, from the `defer` to the end of its block: by reaching the `}`, by a `return`, by a `break` or `continue` that leaves the block, or by a `goto` to a label outside the scope, also one earlier in the same block. Inner blocks run theirs first, and each block runs its deferred statements latest first. In a loop body, also that of a loop macro (2.4), a `defer` runs on each iteration that reaches it; a `break` out of a `switch` runs those of the blocks inside the switch.
- **Returned values.** `return e;` evaluates `e` and converts it to the return type before the deferred statements run, so `defer free(p); return p->len;` reads `p->len` first. So do `return a, b;` and `return g();` (6.2). In a function with a named variadic parameter, deferred statements run before `va_end` (7.6).
- **What skips them.** A call that does not return, such as `exit`, `abort`, `longjmp` or a `[[noreturn]]` function, leaves without running deferred statements, as does a signal.
- **Jumps.** A `goto`, `case` or `default` may not jump into a defer's scope from outside it: forward past a `defer` in the same block, or into a block past its `defer`. Jumping out of the scope, also backward to before the `defer`, is allowed and runs it.
- **Inside a deferred statement.** No `return`, and no `break` or `continue` that leaves it. No labels, and so no `goto`; no `case` or `default` of a switch outside it; no `static` or `thread_local` declaration. The TS allows labels and `goto` inside a deferred block, and does not mention statics; Cove forbids them because each exit runs a copy (lowering, below).
- **Names.** While a `defer` is pending, from the `defer` to the end of its block and in the blocks inside it, declaring a name the deferred statement uses is an error: a variable, typedef, function, tag or enumerator. Names declared inside the deferred statement do not count, and declarations inside a later deferred statement are not checked against an earlier one. A name counts as the generated C prints it: `m::name` of a C name as `name`, a Cove symbol by its `[[export]]` name. The names that a macro's expansion in the statement uses count too, as C reads the expansion: not a member's name, nor one that the expansion declares itself. Where Cove cannot read the expansion, as of a macro that writes through a `T *`, a later declaration of a name it spells is a warning. A tag, as in `struct packet`, counts against a tag only, and an `extern` declaration of the object that the statement uses is no error. With `#define LOG(s) fputs(s, log_file)`, a local `log_file` after `defer LOG("done");` is an error, `'log_file' cannot be declared here: the defer on line 4 uses that name through 'LOG', …`. So a macro means the same in every copy, and an array it gives a length has that length in each.
- **Elsewhere.** Must-use (6.1) applies inside a deferred statement, and `[[inline]]` may mark it (`defer [[inline]] buf.release();`, 7.5).
- **Lowering.** The deferred statement is printed as written before the `}` of its block, unless the block's last statement is a jump, and in braces before each jump that leaves its scope, so it runs where the TS runs it. In a function `f` of module `num` returning `int` with `defer free(p);` pending, and, for `break`, `defer f(); defer g();` in a loop body:

    ```text
    { defer free(p); use(p); }      { use(p); free(p); }
    return n + 1;                   { int cove_r__ = n + 1; free(p); return cove_r__; }
    break;                          { g(); f(); break; }
    ```

    In a function `f` returning `(int, Error)`, `return n, err;` becomes `{ int cove_v0__ = n; struct num__Error cove_v1__ = err; free(p); return (struct num__f__ret){ cove_v0__, cove_v1__ }; }` and `return parse(s);` becomes `{ auto cove_r__ = num__parse(s); free(p); return (struct num__f__ret){ cove_r__._0, cove_r__._1 }; }`.

    Every path to one of those places has passed the `defer`, because no jump may enter its scope past it, so the copies need no flag at run time. `return e;` initializes a temporary of the declared return type, and initialization converts as if by assignment (C23 6.7.11), which is the conversion `return` makes (C23 6.8.7.5), so the value is computed and converted before the copies; `return` of the temporary then converts nothing. A copy names what the deferred statement names: every copy lies inside the defer's block after the `defer`, where C's scopes (C23 6.2.1) give each name the declaration it had at the `defer` unless a declaration after the `defer` hides it, which the Names rule forbids. A label in a copy would repeat in the function (C23 6.8.2), and a `static` in a copy would be a second object, so both are forbidden. Each copy that declares temporaries of 7.4 is braced, so two copies in one block never declare one name twice. Each copy carries the deferred statement's own `#line`s, so a debugger shows the `defer` line at each exit and a breakpoint there stops at every copy.
