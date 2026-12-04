# A lowered C tree between the checker and the printer

Date: 2026-12-03. Scope: research on whether the compiler, written again today, should put a desugared C tree
between the type checker and the C printer, so that the printer only prints. Section 1 describes what the backend
works on today. Section 2 lists, for each lowering, where the decision is made and where it is applied, and what the
backend decides on its own. Section 3 covers generic copies, instances, the table of printed names and line mapping.
Section 4 reads the history of the printer's files for bugs a lowered tree would have prevented. Section 5 sketches
what the tree would be, with its size and an incremental path. Section 6 argues the case against it and gives the
verdict. Section 7 names the overlaps with the other three ideas. Section 8 lists the questions the user would need to
decide. The probes ran `build/debug_checked/cove`, built 2026-11-30, before the commits of 2026-12-01 to 12-03; the
probe files were in the session's scratchpad and were not kept, and the code they ran is quoted.

## Summary

- **The checker already records the lowerings; the printer applies them.** About twenty fields of `Expr` and `Stmt`
  (`auto_derefs`, `receiver`, `method`, `bound_trait`, `defers`, `results_function`, `temporaries`, `tests_value`,
  `va_callee`, `inline_callee`, `str_literal`, `in_function`, `temporary_types`, …) carry every decision that does not
  depend on a type argument. The printer does not re-derive them. One rule appears twice: an operand of an operator
  trait is passed by address when it is qualified at most `const`, once in the checker and again in the printer for
  the copy's substituted type (section 2).
- **What the printer does decide is monomorphization.** Generic bodies are checked once with `T` opaque, so which
  impl a bound call or an operator calls, which function of an instance's own impl hides a generic impl's, whether a
  copy's operand still has an address, and which copies and instances exist are known only per copy. `Instances`
  answers these while each copy prints. A lowered tree cannot hold these answers unless an instantiation pass clones
  and substitutes each generic body first. The generics plan weighed that pass and chose printing instead
  (`plans/implemented/generics.md`, footnote `discovery`).
- **The line-mapping gaps come from C, gcc and missing macro facts, not from printing from the AST.** C leaves a
  `#line` in a macro's arguments undefined (C23 6.10.5p11). gcc puts a method chain's calls at the outer call's line.
  The test for a macro call is broader than needed because Cove does not know which macros each translation unit sees
  at each place. A tree would carry the same `Loc`s that the in-band line marks carry today.
- **History: few bugs of the kind a tree prevents.** Of the 75 commits to the printer's files, one bug came from
  editing printed text (49381025, a search inside a printed function head) and three came from a path that missed a
  step (80a16832, a second walker missing `_Generic`; 9a4f6766 and 483d5052, missing `#line` syncs). A tree would
  have prevented the first and made the other three less likely. The fixes total 50 lines, and the first one removed
  code. Some bugs may be hidden, since fixes are folded into the commits they fix.
- **Cost.** A C-only node set, a lowering pass that builds nodes instead of strings, a printer with C precedence, and
  the instantiation pass with AST cloning. My estimate is 600 to 900 more `src/` lines, with about 1,100 code lines of
  `c_printer.cpp` and `c_statements.cpp` rewritten, and no known gap closed by it.
- **Verdict: not worth it.** Under the minimal-design rule the annotated AST is the simpler design, and it works.
  The editor's tools read the same annotations (`src/sema/extract.cpp:604` reads `Expr::receiver`). The useful part
  of the idea is an instantiation stage, which would move seven print-time diagnostics and the copy and instance
  claims earlier. That needs no C tree, and today it would be a second walker that has to agree exactly with the
  printer, which is the hazard behind 80a16832. It is worth revisiting only when generics grow (section 6.3).

## 1. What the backend works on today

The parser builds one AST (`src/parse/ast.h`). Resolution and type checking annotate it in place, and their fields
are commented "Resolution:" and "Type checking:". The backend prints it with free functions that return
`std::string` (`expr_text`, `type_text`, `group_text`, `call_text`, …), and `CWriter` (`src/backend/c_statements.cpp:447`)
writes the strings. These are the parts:

| File | Lines | Code lines | What it holds |
| --- | --- | --- | --- |
| `src/backend/c_printer.cpp` | 1,078 | 734 | expressions, types, declarations; about half of it lowerings |
| `src/backend/c_statements.cpp` | 559 | 371 | statements, multiple returns, `defer`, `CWriter` and line marks, names file |
| `src/backend/emit_c.cpp` | 1,254 | 828 | file layout, `TypeOrder`, macro guards, headers, copies, writing files |
| `src/backend/instances.cpp` | 320 | 219 | the registry of copies and instances, substitution, claims |
| `src/backend/mocks.cpp` | 128 | 81 | mock hooks and adapters |

"Code lines" counts lines that are neither blank nor comments.

Two details matter for this idea.

- **Line marks are already an in-band location channel.** `expr_text` puts `line_mark(loc)` before each leaf,
  prefix form and operator (`c_printer.cpp:926-987`). A mark is a two-byte start, the line number and an end byte
  (`c_statements.cpp:25-28`). `CWriter::write` turns a mark into newlines, or into a `#line` where the line goes
  back. In a macro call the marks become forward marks, which only pad forwards (`forward_marks`,
  `c_statements.cpp:428`). The strings work as a token stream with positions. Only three places strip marks from
  text that prints away from where it was written: `unary_text`'s check against `- -x`, a temporary's
  `typeof_unqual` operand, and a mock adapter (`without_marks`, four call sites).
- **The printer reaches its context through a global.** `active_instances()` (`instances.cpp:61`) is called 29
  times in the printer and in `mocks.cpp`. The generics plan chose this because threading a context through about
  thirty functions "would cost far more lines".

`cove check` runs the printer too. `generate_c` ends with `emit_program(program, check_only ? "" : c_dir, …)`
(`src/main.cpp:773`), so a clean check prints every module and writes nothing, and only for the errors printing
finds (`emit_c.cpp:1196`).

## 2. Where each lowering is decided and where it is applied

| Lowering | Decided (checker) | Applied (backend) |
| --- | --- | --- |
| Auto-deref on `.` | `check_expr.cpp:1281` (`auto_derefs = depth`), `:1020-1027` for `?.` | `c_printer.cpp:87` `arrow_object`, `:263` `member_text`, `:280` `receiver_text` |
| Composed paths | `check_expr.cpp:1388`, `check_compose.cpp:679` | `member_text`, `designator_text` (`c_printer.cpp:96`) |
| Method calls | `check_impl.cpp:423`, `:588` (`method`), `:452` (`receiver_type`) | `call_text` (`c_printer.cpp:397-436`) |
| Temporary receivers | `check_impl.cpp:113-120` `receiver_kind` | `receiver_text` `case Temporary` (`c_printer.cpp:302-311`) |
| Operator traits | `check_impl.cpp:652-658` `record_operator` (trait, type, receivers) | `binary_text` (`:502-518`), `operand_text` (`:442-447`), callee by `Instances::bound_callee` (`instances.cpp:270-286`) |
| Bound calls on `T` | `check_impl.cpp:515-516` | `call_text` through `bound_callee` |
| `defer` | `check_defer.cpp:53`, `:68`, `:100`, `:176` (`Stmt::defers`, `Stmt::function`) | `emit_exit` (`c_statements.cpp:217-235`), `emit_compound` (`:241-255`), braces (`:364-366`) |
| Multiple returns | `check_results.cpp:124` (`results_function`), `:232` (`destructures`) | `results_return_parts`, destructuring (`c_statements.cpp:85-150`), results struct (`c_printer.cpp:813-834`) |
| `??` and `?.` | `check_expr.cpp:987` (`Stmt::temporaries`), `:1070` (`tests_value`) | `c_printer.cpp:127-140`, `:525-575`, `temporary_declarations` (`:989-1019`), braces and `for` moves (`c_statements.cpp:159-181`) |
| Named variadics | `check_expr.cpp:1172` (`va_callee`) | `emit_va_wrapper` (`emit_c.cpp:925-948`), `va_variant_head` (`c_printer.cpp:865`) |
| Inline copies | `check_inline.cpp:166`, `:227` (`inline_callee`, `always_inline`, `forced_copy`) | `call_text` (`:416-418`), `emit_header_copies` (`emit_c.cpp:812`), `emit_definition` (`:954-975`) |
| `Str` literals | `check_expr.cpp:1200` (`str_literal`) | `str_literal_text` (`c_printer.cpp:30`) |
| `assert`, `__func__` | `check_expr.cpp:132` (`in_function`) | `assert_condition_text` (`:361`), `expr_text` (`:932`) |
| Vectors | `check_expr.cpp:1008` (`temporary_types`), `swizzle` | `c_printer.cpp:151-257`, `:462-499` |
| Generic copies and instances | type arguments lowered into `NamePath::type_arg_types` | `Instances` (all of `instances.cpp`), `name_text` (`c_printer.cpp:631-638`), `emit_generic_copies` (`emit_c.cpp:867-895`) |
| Mocks | `src/sema/tests.cpp` (`check_mock`) | `mocks.cpp`, `call_text` (`:398`) |

### 2.1 What the backend decides on its own

- **Per-copy choices**, all because a body is checked once with `T` opaque. `bound_callee` looks up the impl for the
  substituted receiver (`instances.cpp:270-286`). `copy_name` finds the instance's own function that hides a generic
  impl's (`:198-241`). `operand_text` passes an operand by address only when its substituted type has no qualifier
  but `const` (`c_printer.cpp:444`). `function_base_text` prints a result `T` whose argument is qualified as
  `typeof_unqual(…)` (`:882-899`). The probe below shows one body lowered two ways.
- **One choice by type that the checker could make.** `check_site_text` (`c_printer.cpp:335-354`) wraps a call whose
  result is std::test's `Outcome` in `std__test__report__inline__`. Nothing else in `src/` names `"Outcome"`.
- **Statement shape.** Whether a statement needs braces, whether a `for` declaration moves out, and the
  `label ;` form (`declares_first`, `moves_for_declaration`, `emit_labeled`) come from the checker's annotations and C's
  scoping rules. They are C-layout decisions, and they would sit in the lowering under either design.
  `declares_first` prints the temporaries to test whether the text is empty (`c_statements.cpp:179-181`), which is
  the one place printed text is used as a predicate.
- **Order of evaluation** is fixed by the lowering's shape: a temporary per value of `return a, b;` in declaration
  order (`c_statements.cpp:77-104`), and a vector spread's temporaries assigned before the brace list, whose order C
  leaves unspecified (`c_printer.cpp:1051-1054`). Both are written once and are where they belong.
- **Which calls may be macro calls**, for forward marks: `expands_as_macro` (`c_printer.cpp:376-388`) tests the
  printed callee's last name against `Program::c_macros`, every macro of every C file. That is broader than needed
  (section 3.2).
- **Seven diagnostics.** These are reported while printing: a mocked `cleanup` function (`c_printer.cpp:680`), a
  mock in a static initializer (`mocks.cpp:77`), definitions that contain each other by value (`emit_c.cpp:162`), a
  struct that contains itself (`:238`), type arguments nested more than 32 deep (`instances.cpp:126`), an `[[inline]]`
  call that a hiding function replaces (`:215`), and two copies or instances with one C name (`:141`, `:253`).
  Because `emit_program` runs only after a clean check, they appear only when the rest of the program has no error,
  as the probe below shows.

```cove
struct A { struct B b; }
struct B { struct A a; }
struct P { int x; }
int f(struct P p) { return p.nope; }
int main(void) { return 0; }
```

```console
$ cove check probe3.cove
probe3.cove:4:30: error: 'struct P' has no member named 'nope'
```

Once `p.nope` is removed, `cove check` reports `type definitions contain each other by value` at line 1. These errors
never reach the index either, which is written before printing (`main.cpp:769`). This is an ordering limit, not a wrong
answer. The generic-inline plan already notes it ("Errors while printing come after a clean check").

### 2.2 Duplicated logic

I found one duplicated rule. "Qualified at most `const` passes the address, else a copy" is the `addressable`
lambda in `record_operator` (`check_impl.cpp:654`) and the test in `operand_text` (`c_printer.cpp:444`). It is written
twice because a copy's type argument can add qualifiers (`volatile`). Beyond that, the backend's second walker,
`TypeOrder`'s `collect_*_deps` (`emit_c.cpp:246-400`), repeats the printer's knowledge of where a type can name an
instance. That repetition is behind 80a16832 (section 4). No AST walker is shared. The resolver, the checker,
`TypeOrder`, `extract.cpp`, `index.cpp` and `unused_imports.cpp` each have their own traversal.

Two C spellers exist on purpose. The backend prints a type from the AST as written (`type_text`), which
lowering.md's decision requires: "conversions go to the declared type as written, so the frontend never needs to
understand a type to convert into it". `c_type_spelling` (`src/sema/types.cpp`) spells a `SemType` for temporaries,
receivers and the libclang questions of `check_macros.cpp`. A lowered tree would still need both.

## 3. Generic copies, instances, printed names and line mapping

### 3.1 Copies are printed by substitution, not from copied trees

Generic declarations print nothing themselves. When a name with type arguments prints, `name_text` asks
`Instances` (`c_printer.cpp:636-638`). `Instances` substitutes the arguments of the copy being printed
(`Instances::Scope`, `instances.cpp:65-75`), registers the copy or the instance, claims its C name in
`Program::printed_names` (`claim_copy`, `register_instance`) and returns the name. `emit_generic_copies` prints the
module's copies in a loop while printing finds more (`emit_c.cpp:874`). After every module has printed, `TypeOrder`
orders the instances, `InstanceDefinitions` prints each one once, and each `PendingFile` gets the block of instances
it spells (`emit_c.cpp:1165-1190`). The same AST body is printed once per copy.

The probe shows one generic body lowered differently per copy:

```cove
T plus<T: ops::Add>(T a, T b) { return a + b; }
// …
V v = plus<V>((V){ 1 }, (V){ 2 });
int i = plus<int>(1, 2);
```

```c
[[maybe_unused]] static struct probe2__V probe2__plus__probe2__V(struct probe2__V a, struct probe2__V b) {
    return probe2__V__std__ops__Add__add(&a, &b);
}
[[maybe_unused]] static int probe2__plus__int(int a, int b) {
    return a + b;
}
```

A lowered tree built after checking would have to hold both bodies. So it needs either one tree per copy, which
means an instantiation pass with AST cloning (`src/` has no clone function today), or one tree with `T` still in it,
which leaves the printer substituting and so not "dumb".

The same probe shows why the table of printed names matters. With `struct int_ptr` from a C header,
`Box<int *> a` and `Box<struct int_ptr> b` both printed as `struct probe2__Box__int_ptr`, and the November 30 build
emitted it without complaint. Since 3cd4143f (2026-12-02), `register_instance` claims the name with its arguments as C
spells them, and the second instance is an error. The claim happens where the name is first printed, which is also
where a lowering pass would make it. A tree would not move it earlier.

generated-c.md's gap says "Copies and instances claim their C names while the backend prints them, so `cove check`
and the editor report no clash between two of them". The code does not match that: `main.cpp:773` runs
`emit_program` for `cove check` as well, and its comment says it does so "for the errors printing finds". The gap
line seems to be out of date, or it means a check with other errors. The probe binary predates the claim, so I could
not settle this. A fresh build would.

### 3.2 `#line` directives and the gaps

`CWriter::sync` writes a `#line` before each statement, `else`, do-while `while` and file-scope group whose line it
does not already hold. Marks inside a statement pad forwards with newlines, or write a `#line` where the line goes
back, except in a call that may be a macro's invocation (`c_statements.cpp:447-485`). Here is the cause of each gap
in line-mapping.md:

| Gap | Cause |
| --- | --- |
| Inside a macro call, mapping moves forwards only | C: a `#line` in a macro's arguments is undefined (C23 6.10.5p11) |
| The macro-call test is broader than the preprocessor | missing facts: which macros each translation unit sees at its place (`replacing_macro`, about 15 to 25 lines by the gap's estimate); a question for idea 1 or 2, not a tree |
| gcc gives a method chain's calls one line | gcc's debug information; lowering the chain into temporaries is undecided and would work in either design |
| A line with no code takes no breakpoint | the C compiler's line table |
| `#` sees a space at a line break | C's stringizing |
| Code after the last mapped item maps to the line before | layout; trivial in either design |

None of these comes from printing from the AST. A tree printer would sync on each node's `Loc`, which is what the
marks do now. Without in-band marks, `without_marks` and the `\x01`/`\x02` bytes would go, which is about 25 lines.

## 4. What the history shows

`git log --no-merges` counts 87 commits to `src/backend`, 75 of them to the printer's five source files (`emit_c.cpp`,
`c_printer.cpp`, `c_statements.cpp`, `instances.cpp`, `mocks.cpp`). Most add features. The commits
that fix printing:

| Commit | Bug | Would a lowered tree have prevented it? |
| --- | --- | --- |
| 49381025 | `generic_copy_head` searched its own printed head for the result type and replaced a match inside `[[nodiscard("static typeof(const int) is slow")]]` | yes: it edited printed text. Fixed with +14/−15 lines by printing the right text in `function_base_text` |
| 80a16832 | `TypeOrder::collect_expr_deps` skipped `_Generic` associations and compound-literal items, so an instance named only there was never registered | in part: a walker over a C node set with one child iterator is harder to leave incomplete. It is a second-walker bug, which a separate instantiation pass would add more of |
| 9a4f6766 | `else if` and do-while `while` mapped one line late; a skipped `#if` group hid a `#line`; struct bodies drifted; a copy's prototype and definition had different `__LINE__` | in part: a printer that syncs every node gets `else` and `while` right by construction; the `#if` and `__LINE__` items are preprocessor behaviour |
| 483d5052 | a copy's prototype had no `#line`, so a diagnostic in its head pointed into the generated file | in part: the same missed sync |
| 311b2df6 | a destructuring assignment lowered to a braced block, so a compound literal in its call died at the generated `}` | no: it is about C's lifetime rule, which the lowering has to know in either design |
| 9e55409c | three mock holes (an `[[export]]` name, a block-scope declaration, `cleanup`) | no: they are semantic |
| adfa73f7 | a test file's `#include` sat inside the narrowing-conversion pragmas | no: it is file layout |

The interactions the brief asked about work today, each in one function. `defer` with a return type list:

```cove
(int, int) pair(int a) {
    defer printf("left %d\n", a);
    if (a > 0) {
        return a, make(a).sum();
    }
    return 0, 0;
}
```

```c
    if (a > 0) {
        { int cove_v0__ = a; int cove_v1__ = probe1__Point__sum((struct probe1__Point[1]){ probe1__make(a) });
#line 13 "probe1.cove"
            printf("left %d\n", a);
#line 15 "probe1.cove"
            return (struct probe1__pair__ret){ cove_v0__, cove_v1__ };
        }
```

`exit_parts` (`c_statements.cpp:187-214`) computes the values first, then the deferred statements run, then the
jump. A temporary receiver and a `??` inside a macro's argument print where they were written:

```c
    int n = TWICE(probe1__Point__sum((struct probe1__Point[1]){ probe1__make(1) }));
    [[maybe_unused]] typeof_unqual(p) cove_n26_20_1__; int c = TWICE(((cove_n26_20_1__ = p) ? cove_n26_20_1__->x : 7));
```

The temporary is assigned twice when `TWICE` expands its argument twice, as null-safe-access.md records. That is C's
macro semantics, and a tree cannot change it.

A caveat on the count: the project folds fixes made after `/implement` into the commits they fix, so bugs found
during implementation and audit do not appear as commits of their own. The audit notes in `plans/implemented/` that
touch printing (for example macro-definitions, checked-macro-calls, line-mapping-backwards and c-side-clashes) are
about C semantics and macro environments, not about strings versus nodes.

## 5. What the lowered tree would be

### 5.1 Two shapes

- **A C-only node set.** Expressions (name, literal, verbatim text, unary, binary, assignment, conditional, comma,
  call, subscript, `.`/`->`, cast, compound literal, `sizeof`, `alignof`, `_Generic`, `typeof`), statements (about
  fifteen kinds plus a verbatim preprocessor line) and declarations, each with a `Loc`. Types would reuse `ast.h`'s
  `Type` as written, because lowering.md's decision requires the declared type as written. A copy's types would need
  substituted clones or a node that holds a `SemType` and prints it through `c_type_spelling`. The printer would need
  C's precedence table, because synthesized nodes have no `Paren` from the source. Today the string lowerings add
  their parentheses by hand.
- **`ast.h` nodes desugared on a clone.** Less new code for the node set, but every synthesized node needs the
  annotations the printer still reads (`sem`, `auto_derefs`, …). Desugaring in place is not an option, because the
  index and `cove check --extract` read the annotated source-shaped AST after checking.

### 5.2 Macros make much of the tree opaque text

A macro type prints `Type::macro_text` as written (`c_printer.cpp:739`). An argument the parser keeps as tokens
prints `Expr::macro_arg_text` (`:976`). Preprocessor lines print as written. Attribute arguments are strings
(`join_path(attr.args, ", ")`). Literals keep their text, and an `assert`'s message is the Cove text. The guards
around each piece of text (`#pragma push_macro`, `#undef`, `#define`, `pop_macro`, `guarded` at `emit_c.cpp:525`)
work on the text of whole pieces. In a tree, all of these are verbatim leaves or wrappers, and a pass over the tree
cannot look inside them. That is already true of `TypeOrder` (`case TypeKind::Macro: break;`). Value arguments of a
macro call are resolved, checked and lowered, so they would be real nodes inside a call node that the printer must
mark as a macro call (forward marks only). The tree would be part structure, part text, and the parts that are hard
today (macros, guards, file layout in `emit_c.cpp`) are text in both designs.

### 5.3 Size and an incremental path

These are rough figures, in `src/` code lines.

| Part | Today | With a lowered tree |
| --- | --- | --- |
| Node set and child iteration | 0 | +250 to +300 |
| Lowering (now part of `c_printer.cpp` and `c_statements.cpp`) | about 700 | about 800 to 950, since building nodes is wordier than joining strings |
| Printing (the rest of the two files, `CWriter`) | about 400 | about 400 to 450, with precedence |
| Instantiation: cloning, substitution, a worklist of copies | inside the printer's traversal | +150 to +250 |
| `emit_c.cpp` layout, guards, `TypeOrder`, headers | 828 | about 800 (`PendingFile`'s phases simplify a little) |
| `instances.cpp`, `mocks.cpp` | 300 | about 300 |
| **Total** | **about 2,230** | **about 2,850 to 3,100** |

So the cost is 600 to 900 lines more and a rewrite of about 1,100 code lines. The run tests guard the output well
(each `tests/run` C must compile under `STRICT_C`, and `line_mapping` and `multiline_mapping` pin `__LINE__`), so the
rewrite could aim for byte-identical C.

An incremental path exists:

1. Statements first: `emit_statement` builds `CStmt` nodes whose expressions are still `expr_text` strings (a verbatim
   leaf), and a small printer replaces `CWriter` calls.
2. Expressions next, one lowering at a time (null-safe, receivers, vectors), with each case's string code deleted as
   its node form lands.
3. Instantiation last: clone and substitute each copy's body before lowering, so `Instances::Scope` goes and
   `bound_callee`, `copy_name`'s hiding test and `operand_text`'s qualifier test run once per copy in the lowering.

Steps 1 and 2 change no behaviour and close no gap. Step 3 is where the benefits are, and it does not need steps 1
and 2.

## 6. The case against, and the verdict

### 6.1 The hypothesis, point by point

- **"Line mapping would be more natural."** It would be the same logic. The marks already carry a `Loc` at each
  token boundary, and `CWriter` decides newline or `#line` exactly as a tree printer would. The gaps are C's, gcc's,
  or missing macro facts (section 3.2).
- **"The table of printed names would be more natural."** Symbols claim their names at collection
  (`claim_symbol_names`). Copies and instances claim theirs when first spelled, and a lowering pass would claim them
  at that same moment, after checking. Only an instantiation stage would move them, and only if it ran before or
  with the checker's own errors. It cannot do that, because instantiating needs a checked body.
- **"Generic instances would be more natural."** Printing by substitution is the reason the code is small: the
  traversal that prints a copy is the one that finds the copies it calls, and the substitution that names a copy is
  the one that picks the impl (generic-bounds plan, footnote `print-time`). A tree would need the instantiation pass
  the generics plan rejected, and that pass is a second traversal that must agree with the printer on every place a
  type argument is spelled (`name_text`, `spelled_type`, `type_parameter_text`, `note_struct_types`, `bound_callee`,
  `operand_text`). 80a16832 is that failure on a small scale.

### 6.2 What the annotated AST gets right

- One representation answers the printer and the editor. `extract.cpp` and `index.cpp` read the same `receiver`,
  `auto_derefs`, `destructures` and `field` annotations the printer applies, so what the editor reports is what the
  C does. Under the accurate-information rule, that is a property to keep.
- The printer is already close to dumb. Section 2's table has no row where the backend recomputes a decision the
  checker made, apart from the `const` rule that substitution requires.
- The hard parts of the backend (macro guards, per-file instance blocks, header layout, `#include` order) are text
  and file layout, and a tree does not touch them.

### 6.3 Verdict

Not worth it. Under "simplest design, fix by simplifying", printing from the annotated AST is the simpler design and
it works. The one real structural weakness is that per-copy decisions and seven diagnostics wait for printing. That
belongs to an instantiation stage, not to a C tree. Today it shows only as errors that appear once the rest of the
program is clean, reported at the generic rather than at the use, plus a non-goal of the generic-inline plan: `[[inline]]`
cannot force a bound call or an operator, because "the callee is known only per copy". The trigger to revisit is a
generics change that needs per-copy facts before printing: type inference, specialisation, `[[inline]]` on bound
calls, or the editor showing which impl a bound call reaches in a given copy. At that point an instantiation stage that
clones and substitutes bodies (the `+150 to +250` row) is the piece to build. The C node set would still not be
needed.

Small changes that need neither, each optional under the 2026-12-03 stopping rule, since none fixes a silent or wrong
answer:

- Report a mocked `cleanup` function in `check_mock` (`src/sema/tests.cpp`), where the attributes are known, rather
  than in `attributes_text`.
- Record the `Outcome` report wrapping as a checker annotation, so the printer applies it rather than deciding it.
- Find by-value cycles among non-generic definitions in the checker, so that error appears beside the checker's own.
  Instances would stay in `TypeOrder`.
- Correct or confirm generated-c.md's gap about `cove check` and copy clashes (section 3.1).

## 7. Overlaps with the other ideas

- **Idea 1, one C oracle.** The macro-call test behind the first two line-mapping gaps needs to know which macros a
  translation unit sees at a place. That is an oracle question, and it is the fix for that gap, not a tree.
- **Idea 2, per-module phases with Cove's prototypes in libclang's view.** Prototypes print from declarations and
  collection's C names (`emit_declarations`), not from checked bodies, so they could print before bodies are checked
  under either design. A tree does not help or hinder this. Generic copies' prototypes are found only by printing
  bodies, so they would not be available to libclang early. That is the same instantiation question.
- **Idea 3, session state and per-module caching.** Printing is per module (`Instances::start_module`), but instances
  and their order are program-wide (`TypeOrder`, `InstanceDefinitions`). Because `cove check` prints the whole
  program on every clean check, caching a module's printed `PendingFile` with its spelled instances is the piece idea
  3 would reuse, and it is no easier with a tree.

## 8. Questions for the user

1. **Keep printing from the annotated AST, with no plan for a lowered C tree?** Recommendation: yes. It would add
   600 to 900 lines and close no known gap. In the most common case, an ordinary module without generics, the
   generated C would be byte-identical either way.
2. **Should an instantiation stage be recorded as the design to build when generics grow** (inference,
   specialisation, `[[inline]]` on bound calls, per-copy editor answers)? Recommendation: record it in generics.md
   as a plan choice with its trigger. Do not build it now.
3. **Move the print-time diagnostics that need no substitution into the checker** (mocked `cleanup`, `Outcome`
   wrapping as an annotation, non-generic by-value cycles), so they appear beside the checker's errors and in the
   editor while other errors exist? It is about 20 to 40 lines. Recommendation: only if the user counts "appears only
   once the rest is clean" as an accuracy gap. The stopping rule says it is not a silent or wrong answer.
4. **generated-c.md's line "`cove check` and the editor report no clash between two of them"** looks out of date given
   `main.cpp:773`. Confirm it with a fresh build and correct it, or keep it if it means checks with other errors?
5. **Method chains in temporaries for gcc's debug information** (line-mapping.md's third gap) is still undecided. It is
   independent of this idea and could be done in the current printer.
