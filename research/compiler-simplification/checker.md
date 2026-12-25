# Type checker, non-generic concerns

Read in full: check.cpp, check_expr.cpp, check_exact.cpp, check_results.cpp, check_compose.cpp, check_type.cpp, check_inline.cpp, check_internal.h, types.h; most of check_constant.cpp; parts of types.cpp, tests.cpp, check_defer.cpp, and the printer's readers of the recorded fields. Probes ran `build/release/cove` at 973a9e41 and are under `scratchpad/checker/`. Line counts are estimates of `src/`.

Overall: conversions are already well centralised. The checker's structural weakness is **context**: a declaration typed on demand is typed in the state of whoever asks. That gives wrong results today.

## 1. A declaration typed on demand is checked in its user's context (five wrong results reproduced)

**Today.** `decl_type` (check_type.cpp:530) types a declaration the first time anyone needs it. `fields_of` / `collect_fields` (check_type.cpp:666, 747) do the same for a struct's members. Lowering a `typeof` calls `check_expr` (check_type.cpp:97), and so does an inferred type. `check_expr` reads about ten members describing where the checker *currently* is: `_module`, `_function`, `_statement`, `_in_header`, `_in_initializer`, `_in_inline_statement`, `_macro_argument`, `_constant` and others (check_internal.h:745-835). None is switched to the declaration's own, except `_constant`, and only for `auto` (check_type.cpp:551). The result is memoized in `Expr::sem`, so the first asker decides for good.

| Probe | Input | Result |
| --- | --- | --- |
| p2 | b.cove imports `std::slice` and has `typeof(g[0]) h`; a.cove uses `h` without that import | b.cove gets a false "'[]' needs 'import std::slice;'". No error when a.cove does not use `h` |
| p3 | the reverse: only the user a.cove imports `std::slice` | no error in b.cove, which is wrong; the error returns when a.cove stops using `h` |
| p4 | `int early(void) { int n = (int)h; … }` above `typeof(v == w) h;` (vectors) | `cove check` passes. The temporary is declared in `early`, `h`'s declaration names it at file scope, and clang reports "use of undeclared identifier 'cove_n9_10_0__'". Declared before its use, Cove reports it properly |
| p7 | `typeof(helper()) h` with a static `helper`, used by a function above it | `cove check` passes and the generated header fails in clang. In the other order Cove gives the spec 7.4 error |
| p8 | main.cove uses b.cove's `struct Rec { typeof(g()[0]) x; }`; only b.cove imports `std::slice` | b.cove gets the false import error, by `fields_of`. When main.cove does not use `Rec`, it gets the spec 7.4 error that applies |

p2, p3 and p8 have no import cycle. `check_types` walks `program.modules`, which holds the modules as they were loaded (module_graph.cpp:381), the importer before what it imports.

**How it got here.** Fields were added one at a time. The same missing concept is patched locally in several places: `_constant` in `decl_type` (d5fe0185), `_module` in `constant_answer` (check_constant.cpp:546) and `decide_enum` (:966), `_in_header` in `check_default` (check.cpp:310), `spelling_module(path)` for C names (check_type.cpp:189, check_constant.cpp:870), and the captured module in `check_bounds` (check_type.cpp:283).

**Simpler shape.** One `struct Context` holds those members (module, constant, function, header declaration, in-initializer, statement, inline statement, multi-value call, macro argument, and the two `?:` waiting lists of finding 4). `Checker` has one `_at`, and an RAII `enter(Context)` replaces it whole. One function builds the context of a file-scope declaration (`decl->sym->module`, `defined_constant`, `header_declaration`). `check_group`, `decl_type`, `fields_of` and `decide_enum` all use it. A block-scope declaration keeps the current context. The save/restore pairs listed above go away or become `enter`.

- Lines: about -50, +60. The gain is correctness and one rule, not size.
- Speed: neutral, argued. One small struct copy per declaration typed on demand.
- Gaps closed: none recorded; these are unrecorded bugs. It is also the precondition for finding 3.
- Risk: `header_declaration` depends on constant placement, so the order around `check_constants` / `place_constants` needs care. Diagnostics may move.
- Case against: it needs `typeof` or an inferred type at file scope over an import-dependent or static name, which is rare. A two-field fix (module and statement) would cover p2-p4 and p8, but not p7.
- Confidence: CONFIRMED for the bugs (ran them) and the cause (read). The fix is not tried.

## 2. The value of a `constexpr` object is recomputed at every use: exponential time

**Today.** `named_constant` evaluates `decl->init->expr` afresh on each use (check_constant.cpp:619). `_constants_in_progress` only stops cycles. Enumerators are memoized (`_enum_values`), `constexpr` objects are not.

Measured, `cove check` on a chain of `constexpr` objects ending in an array length:

| Each object names the previous one | Chain length | Time |
| --- | --- | --- |
| 3 times | 13 / 15 / 16 | 0.17 s / 1.26 s / 3.59 s |
| 2 times | 20 / 22 | 0.23 s / 0.82 s |

**Simpler shape.** A `std::unordered_map<const Decl *, ConstantValue>` beside `_enum_values`, filled by `named_constant`. A result reached while a cycle is open must not be stored. Neither may one computed with `_length_of` or `_copy_args` set, unless they are part of the key, as both change what a macro name or `sizeof` gives (check_constant.cpp, `constant_value`).

- Lines: +8 to +12.
- Speed: linear instead of exponential on chains, measured as above. No visible effect on std.
- Risk: the two context members. Case against: real chains are short.
- Confidence: CONFIRMED (ran).

## 3. Enum questions have a second, partial expression typer

**Today.** `decide_enum` writes each enumerator's value as C before the value is checked, so `Expr::sem` is empty. `indexed_type` and `cove_operator` (check_constant.cpp, about 130 lines with comments) therefore retype operands from declarations: names, casts, `+`/`-`, `[]`, `*`, `?:`, C calls. They re-decide what `binary_type`, `index_type` and `conditional_type` decide: operator trait, vector `==`, matrix operator, slice or `Str` conversion. Any form they lack blocks the question. Both came with d85cd527 (2026-12-17).

**Simpler shape.** `decide_enum` enters the enum's own context (finding 1) and calls `check_expr` on the value first. `written_constant` then reads the recorded facts: `bound_trait`, `temporary_types`, `converted_from` and `sem`. `indexed_type` and `cove_operator` go. An enumerator named inside its own enum needs its C23 type there (`int` if the value fits), which `enumerator_value` already computes and `enumerator_type` does not.

- Lines: about -130, +35.
- Speed: neutral, argued; the values are checked later anyway and `check_expr` memoizes.
- Gap closed: enum-types.md, "An operator trait's operator, `==` or `!=` on vectors, or a `?:` or `=` that converts to a slice or `Str`, with an operand Cove types only when it checks the value…"
- The plan's reason against (enum-types.md, Plan choices) was that checking first "would check them twice". `check_expr` memoizes, so I do not think that holds. It is a plan choice, not a user decision.
- Risk, and the strongest case against: `decide_enum_types` runs before `lower_trait_arguments` and `check_impls` (check.cpp, `check_types`), and an operator on structs needs impls. The order would have to change, with the lazy `tag_type` hook covering enums named in impl heads. An own enumerator whose value Cove does not evaluate has no type yet, and `sem` would memoize that.
- Confidence: SUSPECTED. The duplication is confirmed by reading; the reordering is not tried.

## 4. `?:` waiting for its target: two lists for one state

**Today.** A `?:` with a literal beside a `Str` goes into `_literal_beside_str`; one with a slice branch goes into `_slice_conditionals`. Each has its own settle function, always called as a pair (check.cpp:67-69 and 528-531). Both give the expression a placeholder unknown type marked `reported`. `convert_to_item` has a branch for each, and the slice branch erases from both lists. `end_slice_wait` handles only the slice list. `Str` literals came first (21a3d9ea, 2026-12-02), slices later (e9bce7b4 and its follow-ups).

**Simpler shape.** One list of waiting `?:` and one `settle_conditionals()`, which converts to `common_slice` where there is one and otherwise reports the matching error. Passing the target type down instead would not remove the list: a generic call infers its parameters from arguments already typed (check_infer.cpp), so a target can still arrive late.

- Lines: about -30, +10. Speed: neutral.
- Gap: string-literals-as-str.md, "A string literal beside a `Str` in `?:` that no `Str` target converts is reported when its module's check ends…" is **stale**. `check_stmt` reports it at the end of the statement, and p5/g.cove prints it before the later lines' errors. Delete the entry.
- Risk: the user's decisions on slice waits (array-slices.md, 2026-12-10 and 12-11) must keep their exact messages.
- Confidence: CONFIRMED for the duplication and the stale gap; the merged function is not written out.

## 5. One conversion judgment, returned as a reason

**Today.** All as-if-by-assignment sites reach `check_conversion`, which is good. Inside, the verdict is assembled from pieces. `shape_rule` runs in `check_type_parameter_conversion`, again in `check_conversion`, and again in `judge_conversion` (check_expr.cpp:414, 485, 3053). `broken_need` calls `shape_rule` and `judge_conversion` and picks its text from both (check_copies.cpp:295-299). The vector rule's text exists twice. The instance-pointer and qualifier rules live only in `check_conversion`. The bool result means "C23 6.5.17.2's or the matrix error", not "refused", so callers cannot tell that a vector, type-parameter, instance or qualifier error was reported.

**Simpler shape.** `judge_conversion` returns `{ None, TypeParam, Vector, Matrix, Instance, Qualifier, Record, TransparentUnion, CannotTell, Undecided }`. `check_conversion` maps the reason to a message and notes; `broken_need` maps it to its clause; the bool becomes `reason != None`.

- Lines: about -50, +30. Speed: two fewer pointer walks per conversion, too small to see.
- Gaps: none by itself. It gives one place to add C's scalar and pointer rules (conversions.md, "Every scalar and pointer conversion but one…"), if the user ever wants them.
- Risk: today two errors can be reported for one conversion (type parameter, then another); a single reason fixes an order. `struct_operator_type` relies on the narrow bool.
- Confidence: CONFIRMED by reading; I did not enumerate which tests expect two errors.

## 6. Destructuring assignment is a second "store into a target" that misses a rule

**Today.** `assign_type` checks the conversion, the lane-group target and `note_assigned` (spec 8.4: a copy must not assign to a const `T`). `check_destructuring_assignment` (check_results.cpp:~215-232) repeats the first two and omits `note_assigned`, which came later (ab56a164 on 2026-12-07; vectors were 3a3e2666 on 2026-11-26).

Reproduced (p1): in `into<T>(T v) { T x = v; int n; x, n = gen<T>(v); … }`, a call `into<const int>(3)` passes `cove check` and fails in clang ("cannot assign to variable 'x' with const-qualified type"). The same body with `x = v;` gets Cove's 8.4 error at the call.

**Simpler shape.** `check_stored(const Expr *target, const Loc &)`, holding the lane-group check and `note_assigned`, called by both. Lines: about +8, -4. Risk: none found. Confidence: CONFIRMED (ran).

## 7. Facts the checker computes, then drops or stores twice

- **The function an operator calls.** `record_operator` (check_impl.cpp) receives the impl function, passes it to `note_impl_call`, and does not keep it. Three readers search again with `trait_function(receiver_type, bound_trait, method)`: `warn_unused_operator` (check.cpp), unused_imports.cpp:599-602 and index.cpp:2400-2404. Setting `Expr::method` on the operator node, as calls do, removes the searches. Check first the readers that take `method != nullptr` to mean a call: emit_c.cpp:512 reads `lhs->member` or `lhs->name`. About -15, +5. CONFIRMED that it is dropped and searched for again.
- **`Expr::str_literal` is redundant.** `convert_to_item` sets it to `target->tag->sym` and `sem` to the same `Str` type, so it equals `sem->tag->sym`. Slices record the same event as `converted_from`. Using `converted_from` for literals too merges two branches in `convert_to_item`, two in `initializer_text` (c_printer.cpp:1512-1513) and the test in extract.cpp:1353. extract.cpp:715 and 1113 read `converted_from` as "the type before" and need a look. About -15, +5. CONFIRMED redundant; the extract readers are unchecked.
- **A destructured slice's conversion** is decided in `convert_destructured` and decided again by the printer (c_statements.cpp:122-124, whose comment says so), as there is no `Expr` to record it on. Small; leave it unless `Stmt` gains per-element data.

## 8. Known std types are recognised by comparing names

`Str`, `Slice`, `AsStr`, `Float`, `Key`, the operator traits, `std::test` and `std::slice` are recognised by comparing symbol and module name strings: check_expr.cpp:98, types.cpp:1251, impls.cpp:143, 420, 424 and 729, tests.cpp:336, c_printer.cpp:104 and 630, check_results.cpp:301. `sub_slice_type` searches every module for the name `std::slice` (check_expr.cpp:2247). A `LangItem` enum on `Symbol`, set once at collection, would make each an integer test. About -15, +25.

Similarly, `spelling_module` (check_type.cpp:622) and c_printer.cpp:812 scan all modules to find the owner of a source file; a module pointer reachable from the file would answer directly.

Speed: not worth claiming. In 52 stack samples of `cove check --tests` on std, 5 were in `check_types`, so about a tenth of a 1.5-2.0 s run. Do this only alongside other work. CONFIRMED by grep.

## Looked at and fine

- **Conversions as a whole**: initializer, brace item, argument, `return`, result list, `=`, `+=` on a `Float` parameter, vector lane, matrix scalar and struct operator operand all go through `convert_value`. `[[exact]]` and defaults deliberately use a stricter rule and share it.
- **Recorded fields versus made nodes**: `made_expr` is used where the lowering *is* a Cove call (`s.at(i)`, `x.slice(a, b)`, `x.as_str()`, `x.key()`) plus literals; fields are used where it is not. That is a defensible line. `research/lowered-c-tree.md` rejected a separate tree and I found no changed reason. (array-slices.md still calls the `s[i]` rewrite "the checker's only node-making", which is no longer true.)
- **Vectors and matrices by kind**: `check_expr.cpp` tests the two kinds 43 times, but mostly for rules that differ. A shared description would not remove many.
- **`bitint` and 128-bit integers**: handled through `integer_width`, `holds_integer` and `BuiltinKind`, not scattered.
- **Constant evaluator against checker typing**: both use `promoted` and `common_arithmetic`. I found no disagreement.
- **An unchecked array length evaluated early**: I suspected `lower_type` could compute a different length before the size expression is checked. Stand-ins clear `MacroQuestion::exact`, so both orders give "unknown".
- **`_unread`, `_called_by`**: compared by pointer, so on-demand typing does not confuse them.
- **Node sizes**: `Expr` is 928 bytes and `Type` 936, 344 of each an embedded `NamePath`. On std's tests that is 109,539 and 24,579 nodes, about 125 MB of a 580-597 MB peak (measured with gdb). Worth knowing for the AST reader; I have no evidence that it costs time.

## Not covered

Generics, inference, impl lookup and copies beyond what is cited; `check_macros.cpp`; most of `types.cpp` and `check_defer.cpp`; whether the tests pin the exact order of diagnostics that findings 1, 4 and 5 may move.
