# Generics across checker and backend, and the backend

Measured on `cove check --tests` of a copy of `tests/std`: warm header cache, release binary, machine under other load. Best wall time 1.65 s, of which `emit_program` takes about 0.35 to 0.4 s (best wall time against a copy of the project with an error that stops it before printing; 0.51 to 0.59 s when timed under gdb). Probes are in `scratchpad/gb/`.

## 1. The macro guards are recomputed for every printed piece: the largest cost of printing

**Today.** `guarded` (emit_c.cpp:727) wraps every instance, type group, typedef line, header copy, copy prototype and copy definition in the `#pragma push_macro` lines its module's macros need. For each piece, `module_macros` (:682) walks all of `piece.written_names`, calls `macro_at` per name and per reader, and for a header's piece first finds the readers by a graph search per module (`header_readers` :663, `Program::includes_types_of`, module_graph.cpp:644, which rebuilds `dependencies()` at each step).

The guard does not depend on the piece's text. It depends only on (module of the piece, reader or null). `written_names` and `c_context` are final before printing: no code in `src/backend` writes them, and the last writer is `close_written_names` (check.cpp:727).

**Measured.**
- 4,777 calls of `guarded` for 198 distinct (piece, reader) pairs (gdb, counting the argument pairs).
- 131,000 `macro_at` calls while printing, against 54,000 before it.
- 63% of 167 stack samples inside `emit_program` were in `guarded` (44% in `macro_at`, 14% in `includes_types_of`).

**History.** `module_macros` came with 5ae57334 (macro definitions by place).

**Simpler shape.** Compute `struct Guard { std::string save, restore; }` once per pair, in a map that `emit_program` or `Instances` owns; `guarded` looks it up and concatenates. `header_readers` then runs once per module.

- Lines (estimate): +12, −4.
- Speed: about half of `emit_program`, so roughly 0.2 s of 1.65 s here. The call counts and sample shares are measured; the saving is argued from them. Small programs gain little.
- Gaps: none. Risk: very low, the generated C is byte-identical. Strongest case against: none found.
- Confidence: CONFIRMED (the saving itself is not measured).

## 2. "What does this call call" is answered in several places, and the answers disagree

**Today.** The checker finds the called function and its full argument list, then keeps only part of it on the node. Others derive it again:

- **Bound call or operator to function and arguments:** `Checker::copied_by` (check_copies.cpp:244) and `Instances::bound_callee` + `method_copy_name` + `copy_name`'s hiding step (instances.cpp:418, 273, 345). These are the same steps (`called_by_bound`, `trait_function`, `impl_arguments`, `copied_function`) written twice; `copied_by`'s comment says "as Instances::copy_name and bound_callee find it".
- **An operator on a struct:** `struct_operator_type` has the function in hand (check_impl.cpp:886) and passes it to `record_operator`, which does not store it. It is then found again by the method's name in `warn_unused_operator` (check.cpp:587), the index (index.cpp:2403), unused imports (unused_imports.cpp:600) and the printer (`bound_callee`, from c_printer.cpp:861 and emit_c.cpp:572).
- **A generic method's arguments:** `generic_call_type` computes impl arguments + own arguments (check_impl.cpp:549-573) and stores only `receiver_type`; `method_copy_name` asks `impl_arguments` again.
- **Which form of the function to call:** a seven-way conditional plus `has_copy`, `cpu_direct_set` and `by_c_name` in `call_body_text` (c_printer.cpp:705-747), and separately `impl_function_name` (instances.cpp:410) for operators and bound calls.

**Disagreements, all run:**

1. *`[[cpu]]`.* In the AVX2 copy of a `[[cpu("avx2")]]` function, `ops::Add::add(&a, &b)` prints `main__V__std__ops__Add__add__cpu_avx2__(&a, &b)`, but `a + b` prints `main__V__std__ops__Add__add(&a, &b)`, the chooser. Spec 7.18 (Calls between copies) says such a call "goes to that copy directly". `binary_text` never reaches `cpu_direct_set`. The result is right; the direct, inlinable call is lost, silently. No ssot entry records it. (`gb/p2/main.cove`)
2. *`[[inline]]`.* `[[inline]] V b = ops::Add::add(&a, &a);` is accepted, while `[[inline]] V c = a + a;` is the error "calls no Cove function it can inline": `note_call` sees only `Call` nodes. (`gb/p2/inl.cove`)
3. *Receiver passing.* With `T` = `volatile P`, `a + a` copies its operands, since `operand_text` (c_printer.cpp:826) decides again per copy, but `a.area()` passes `&a`, since `receiver_text` (:566) does not. The method call gets clang's "discards qualifiers" warning. (`gb/p5/main.cove`)

**Simpler shape.**

- `Expr::method` is also set for an operator on a struct; `bound_trait` is then set only where the receiver is a type parameter, which is what its name says. The three lookups by name in check.cpp, index.cpp and unused_imports.cpp go.
- One function in impls.cpp, `resolve_use(table, types, const CopyUse &, substitution)`, returns a variant: a function with its arguments, "the value itself" (own key), "compare as C", or none. `Checker::copied_by` goes, and `bound_callee` becomes a call of it plus naming.
- One printer function, `called_name(function, args, call)`, picks the form: generic copy, header copy, always-inline copy, `[[cpu]]` copy or va_list variant. `call_body_text` and `binary_text` both use it.
- One test "passed by address in this copy", used by `operand_text` and by `receiver_text` for a bound's const method.

Lines (estimate): −90, +60. Speed: neutral.

**Gaps it closes:**
- bounds-and-operator-traits.md, "Key forms: the backend's `call_text` prints an own key's `key()` as its value by the method's name when `bound_callee` gives no callee, an empty answer that also stands for…"
- the struct half of "Bounds: an `[[inline]]` statement does not count a bound call or a struct operator as a Cove call" (once `record_operator` calls `note_call`)
- generics.md, "A bound method called on a value of a type parameter whose type argument is qualified beyond `const`…", for const methods; a method that is not const must not work on a copy, and `note_self_pointers` already records a need for it.

**Risk.** Code that reads `method != nullptr` as "a Member or Name callee" must be adapted; one such place is `TypeOrder::collect_expr_deps` (emit_c.cpp:512), which reads `expr->lhs->member`. Strongest case against: the two copy resolvers agree today, and only the call-form part causes wrong output. If only one part is done, do `Expr::method` for struct operators and `called_name`.

Confidence: CONFIRMED for the duplication and the three disagreements; the line counts are estimates.

## 3. One function's printed forms are described in five places

**Today.** A function can print as itself, a header copy (`__inline__`), an always-inline copy, a va_list wrapper and variant, a `[[cpu]]` chooser and copies (each also in the header), or a generic copy (shared, per function argument, always-inline). Each form's name, head, condition and body kind is spread over:

- `emit_declaration`'s function branch (emit_c.cpp:1121-1166), `cpu_prototypes` (:1018)
- `emit_definition` (:1388), `emit_cpu_function` (:1063), `emit_header_copies` (:1244), `emit_va_wrapper` (:1359)
- `copy_prototypes` (:973) and `emit_generic_copies` (:1305) for generics
- four naming functions (`inline_copy_name`, `cpu_copy_name`, `va_variant_name`, `copy_name`'s suffixes)

Prototype and definition must agree on specifiers and attributes, and each decides them on its own; the "may lose every call" test exists only on the prototype side.

**How it came.** Each form arrived with its own plan (`[[cpu]]`: c5becd5d, 2026-12-20) as another branch in each place.

**Simpler shape.** `std::vector<PrintedForm> printed_forms(const Symbol &, Place)` with `PrintedForm { name; specifiers; attributes; condition; body: Own | Chooser | VaWrapper; cpu_set; }`. Prototypes are "for each form, head + `;`", definitions "for each form, head + body", each inside its `#if`. Generic copies can keep `FunctionCopy` and its worklist, since they are found while printing.

- Lines (estimate): −160, +110. Speed: none. Gaps: none directly.
- Risk: medium; the order of forms and `#line` placement are pinned by tests, so aim for byte-identical C.
- Strongest case against: no disagreement between the places was found, and the combinations that would clash are refused earlier (generic with named variadic, generic with `[[cpu]]`, `[[inline]]` of a `[[cpu]]` function; the first two run). Worth doing when the next form is added, or after finding 2.
- Confidence: CONFIRMED that the code is spread so; the gain is a judgement.

## 4. Side tables filled by printing that only repeat the AST

- **`Program::cpu_copies`**, `Instances::cpu_copies` and the `CpuCopy` record: `emit_cpu_function` records each set's copy (emit_c.cpp:1072) for `check_cpu_gains` (cc.cpp:749). Everything in it follows from the functions with `cpu_sets` in modules outside std, through `cpu_copy_name`. The gain check can walk those; `Program::keep_cpu_copies` stays. −20, +12.
- **`program.mocks.c_functions.clear()`** (emit_c.cpp:1590) erases a fact of the program to tell the printer "no hooks from here on", as the hooks are declared after the type definitions. A flag beside `in_static_initializer` says what is meant. ±2.
- **`declares_first`** (c_statements.cpp:207) prints a statement's temporaries to test whether the text is empty, and `emit_statement` prints them again. `!stmt->temporaries.empty()`, with the `for` clause's, answers the same. −2.

Gaps: none. Risk: low. Confidence: CONFIRMED for the first two; SUSPECTED for the third (every way to add an entry to `temporaries` looks as if it prints one, but I did not test each).

## 5. Some errors wait for printing without needing the printed C

`emit_program` runs only after a check without errors (main.cpp:800), so these show only once everything else is clean. Run: two structs that hold each other plus an undeclared name reports only the name (`gb/p3/cyc2.cove`); the same for two instances with one C name (`gb/p1/err.cove`) and for the `[[inline]]` call a hiding function replaces (`gb/p4/c2.cove`).

| Error | What it needs | Where it could go |
| --- | --- | --- |
| `[[inline]]` call replaced by an instance's function (instances.cpp:356) | the copy walk | `check_copies`: give `CopyUse` an `always_inline` flag; `copied_by` already returns the hiding function |
| Two function copies with one C name (`claim_copy`) | the copy walk | same walk, claiming each copy it enters |
| Endless function copies (`Instances::fits`) | the copy walk | already reported there first; `fits` looks like a dead duplicate, kept as a backstop |
| By-value cycles of definitions that are not generic (`TypeOrder`) | the checked AST | the checker, if wanted |
| Instance clashes, endless instances | the set of printed instances | stay in the backend |

**What changed since lowered-c-tree.md.** It rejected an instantiation stage on 2026-12-03 because it "would be a second walker that has to agree exactly with the printer". That walker has existed since ab56a164 (2026-12-07): `check_copy_needs` walks every concrete use's copies, 3,640 uses in 6 to 11 ms here. The first two rows can therefore use it without a new pass.

- Lines (estimate): +20, −15. Speed: none.
- Gaps: generated-c.md, "Copies and instances claim their C names while the backend prints them, so `cove check` and the editor report no clash between two of them". **This entry is wrong today**: `cove check` reports the clash (run, `gb/p1/main.cove`), as it prints too. What remains is that the clash waits for a clean check. Correct the entry whatever is decided.
- Strongest case against: nothing is silent or wrong, only later. The walk also covers copies no module prints (a generic used only from an unused generic's concrete call), so claiming there could report a clash the C would not have.
- Confidence: CONFIRMED for the behaviour; SUSPECTED that `fits` is unreachable (one probe tried to reach it through a struct member's expression and was refused earlier).

## 6. `Instances` is a registry of copies and also the printer's global context

`active_instances()` appears 55 times in `src/backend` (29 when lowered-c-tree.md counted). The class (instances.h) holds the registry, plus state that has nothing to do with copies: `in_static_initializer`, `in_macro_argument`, `expansion`, `printing_callee`, `cpu_function`, `cpu_set`, `printed_assert`, `adapters`, `debug_names`, `cpu_copies`, `program`, `c_macros`, `mocks`. New features add a field there because it is what the free functions can reach.

**Simpler shape.** Split it in two: `Instances` (registry and substitution) and `PrintContext` (the rest, with one save-and-restore helper in place of the scattered `std::exchange` pairs). The global stays, renamed; threading a parameter through every printer function costs more lines than it saves, as the generics plan argued.

- Lines (estimate): +25, −15. Speed: none. Gaps: none.
- Strongest case against: this is clarity only; no bug came from it that I found. Do it only together with finding 2 or 3.
- Confidence: CONFIRMED.

## Looked at and fine

- **A pass between checker and printer that finds every copy and instance.** Not worth it. The printer needs the set per module, separately for header and `.c`, and per variant (always-inline, `__fn__`), none of which the checker's walk knows; instances are not in that walk at all. The printer's worklist would shrink by about 25 lines and the pass would add more. generics.md also lists "found while the C is printed" among the accepted choices, and its reason still holds. Finding 5 takes the useful part.
- **Skipping printing in `cove check`.** `settle_expansion`, instance clashes and `TypeOrder` need what printing finds. After finding 1 printing would cost about 0.15 to 0.2 s of the 1.65 s, so there is less to gain.
- **`settle_expansion` with `const_cast`** (c_printer.cpp:790). The question needs the call's lowered C and its line in the C file, per copy, so it has to follow lowering. The answer never changes the printed text (`settled_text` returns the same string whatever the uses are); it only feeds diagnostics, the index and unused imports. A separate pass would print the same calls again. The honest small fix is to make the printer's expressions non-const there or to keep the uses in a map.
- **`postponed_members`** depends on those answers and is rightly reported after printing. **`placed_diagnostics`** is settled in the checker (check.cpp:691), not while printing.
- **Printing copies more than once.** std's tests print 1,880 copy definitions for 1,520 distinct ones, 1.63 MB against 1.40 MB; 10 differ in text by their guards. Too little to cache.
- **The copy walk per use.** Shared copies are walked again for each use, but all of it takes 6 to 11 ms.
- **Line marks.** `without_marks` and `forward_marks` are one in-band channel with one reader (`CWriter::write`). No code searches printed C to make a decision except `expands_as_macro`, which reads the callee's last name, and `declares_first` (finding 4).
- **`used_hooks` and `debug_names`** depend on the copies printed, so printing is the right place to collect them.
- **`implemented_arguments`, `satisfies`, `impl_applies`, `decide_by_bounds`** are one rule, shared by inference, bounds and impl arguments.

## Not covered

- `collect_impls.cpp` and the first half of `types.cpp` (mangling, `endless_generic_of`): not read. `tests.cpp`: read only through its effects in `mocks.cpp`.
- `TypeOrder`'s walk against name resolution's `declaration_uses`: two collectors of dependencies between declarations; whether one could serve both is open.
- `cc.cpp` beyond the gain check.
- Speed on small programs, and any timing on an idle machine.
