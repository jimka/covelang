# Checker: `src/sema/check*.cpp`, `check_internal.h` (without `check_macros.cpp`, `check_constant.cpp`)

Workload for every number, unless another is named: `cove check --tests` on a copy of `tests/std`, release build, warm header cache.
Base: 3.679 G instructions:u, about 2.2 G cycles, 240 MB peak RSS. `check_types` is about 19 % of the samples (20,928 samples, 4 runs).

Prototypes were built on a copy, each on top of the one before. Instructions repeat to within 0.02 % over three runs.

| Build | Adds | Instructions | Step | Total |
|---|---|---|---|---|
| base | | 3.679 G | | |
| p1 | silent unknown type kept in one field | 3.525 G | -4.2 % | -4.2 % |
| p2 | bit "holds an undefined C tag" on `SemType` | 3.474 G | -1.4 % | -5.6 % |
| p3 | links to the unqualified type and to the pointer type | 3.402 G | -2.0 % | -7.5 % |
| p4 | clean copies shared by all roots; early return for a conversion between the same type | 3.347 G | -1.5 % | -9.0 % |

- p4's output and exit status equal base's on all 588 programs of `tests/errors`, `tests/diagnostics` and `tests/run` (`cove check`; the backend was not run).
- Cycles varied by 13 % between runs of base, so they support no exact figure: lowest run 2.166 G for base, 2.064 G for p4.
- Peak RSS does not change: 240.4 and 240.7 MB.

So 9 % of the whole run was about half of the checker's own share. The diff is about 35 lines.

## Findings, by value

### 1. The type table rebuilds a 17-part key for types it already has
- **Where:** `types.cpp:463` (`make`), `types.cpp:501` (`unknown`), `without_quals`, `pointer_to`, `array_of` (`types.cpp:617`, calls `make` twice), `type_parts` (`types.cpp:1204`, returns a vector); caller `check_expr.cpp:157`.
- **Cost (measured):** 917,796 calls of `make` for 8,419 types. Each call copies two vectors and two strings into a tuple and searches a `std::map`. 292,054 of the calls ask for the unknown type, mostly the silent one that every `check_expr` starts with. `make` is 16 % of checking. `SemType` is 200 bytes, and the map holds a second copy of every key.
- **Proposal:** keep the silent unknown type in a field. Keep `unqualified` and `pointer` links on `SemType`. Replace the map with a hash set of `const SemType *` that hashes and compares the `SemType` itself, so the key copy goes. Move `spelling`, `reason`, `scalar` and `reported` (Unknown only) to a side record.
- **Change:** +60/-40 lines (estimate). Risk low, since types stay compared by pointer. Effort small.
- **Effect:** p1 and p3 measured -6.2 % of the run. The hash set is not prototyped; its gain is on top. Memory: roughly 3 MB of 240 (estimate).
- **Gaps and decisions:** none. **Confidence:** verified for the field and the links, likely for the hash set.

### 2. Every declared type is mapped to the module's view of it, and here none changed
- **Where:** `check_type.cpp:586` (`view_in`), memo `_views` (`check_internal.h:956`).
- **Cost (measured):** 121,681 calls past the null test, 7,813 views made, 0 of them different from the type given; 11.9 % of checking by samples.
- **Proposal:** a bit on `SemType`, set in `make`, true when the type holds a tag without a definition. `view_in` returns at once when it is false. `_views` stays for the rest.
- **Change:** +6 lines. Risk low; effort small. **Effect:** measured -1.4 % of the run.
- **Caveat:** programs where one module defines a C tag that another only declares do need the view; the mechanism is right, only its common path is slow. Before relying on the bit, confirm that no tag gets its definition after a type of it was made.
- **Confidence:** verified on the workload and the 588 programs.

### 3. What a call calls is decided in five places and worked out again by its readers
- **Where:** `call_type` (`check_expr.cpp:1911`), `member_call_type` (`check_impl.cpp:455`), `bound_method_call_type` (`:609`), `trait_call_type` (`:689`), and operators in `struct_operator_type` and `record_operator` (`:858`, `:895`).
- **Cost today:**
  - The four call forms share `check_call_arguments` (`check_expr.cpp:621`), but each has its own steps around it: checking arguments, inference, bounds, const receiver, recording. Operators convert their operands by `convert_value` instead.
  - The answer is spread over `CallDetails::method`, `bound_trait`, `receiver_type` and `callee->name.sym`. It is put together again by `called_function` (`check.cpp:613`), `declaration_of` (`:625`), `callee_ident` (`check_results.cpp:277`), `impl_method_name` (`impls.cpp:690`), `Instances::called_name` (`instances.cpp:270`) and a second `called_function` in `index.cpp:2080`.
  - Bug 1 below comes from this: one form strips parentheses and another does not.
- **Proposal:** a `Callee` record in `CallDetails`, written once by checking: kind (function, method, bound's function, operator, C function, macro, pointer), symbol, the declaration whose defaults and `[[exact]]` apply, receiver type, name and place. One `finish_call(expr, callee)` does arguments, inference, bounds, must-use and recording. The forms only find the callee, and the readers read the record.
- **Change:** about +150/-300 lines (estimate). Risk medium, as message order and the backend's names must stay. Effort medium. Speed about the same; `CallDetails` (120 bytes) grows slightly.
- **Gaps and decisions:** closes bug 1. The `key()` gap in `bounds-and-operator-traits.md` (a call found by name that should be pinned to its bound) would have a place to record the pin.
- **Confidence:** verified that the work is repeated; likely for the line count.

### 4. Operators are strings, and one rule is decided by the text of a message
- **Where:** `ast.h:1085` (`std::string op`); 186 comparisons of `op` with a literal in 17 files under `src/`, most in `check_expr.cpp`, `check_constant.cpp` and `extract.cpp`; `check_expr.cpp:305` (`reject_type_parameter`); `check_expr.cpp:1348` (`binary_type`).
- **Cost:** `reject_type_parameter` allows an operation on an `ops::Float` parameter when the message fragment is in a list such as `"'+'"` and `"a cast"`, so rewording a message changes what compiles. `binary_type` builds several message strings for every binary expression, with or without an error. 32 bytes in each `Expr` of 384.
- **Proposal:** `enum class Op : uint8_t` with a spelling table. `reject_type_parameter` takes an `Operation`, and messages are built on error only.
- **Change:** about 250 lines touched, net -30 (estimate). Risk low, mechanical; effort small to medium.
- **Effect:** about 3 MB on the workload (103,729 checked expressions, at most 32 bytes each; estimate). String building was only 0.2 % of checking in the profile, so the reason is correctness and size, not speed.
- **Confidence:** verified.

### 5. The copies of a generic are walked again for each use of it
- **Where:** `check_copies.cpp:99` (`check_copy_needs`), `:111` (`check_copies_of`, a new `seen` each time).
- **Cost (measured):** 3,640 roots walk 9,158 copies, 1,363 of them distinct; 5.6 % of checking.
- **Proposal:** share the set of copies found clean between roots; start afresh after a broken or endless one, so its messages stay as they are. Sharing is sound because `nests_too_deep` judges the copy's type arguments, not the length of the chain.
- **Change:** +4/-2 lines. Risk low; effort small. **Effect:** together with finding 6's early return, -1.5 % of the run (not measured apart).
- **Confidence:** verified on the 588 programs.

### 6. One conversion is judged two or three times
- **Where:** `check_expr.cpp:482` (`check_conversion`), `:414` (`check_type_parameter_conversion`), `:3039` (`judge_conversion`), each calling `shape_rule` (`:366`).
- **Cost (measured):** 37,509 conversions make 82,436 calls of `shape_rule`; 25,385 (68 %) are between identical types. 4.0 % of checking.
- **Proposal:** return at once when the unqualified types are the same; otherwise one `Judgement` made once and passed to the three.
- **Change:** +30/-40 lines (estimate). Risk low; effort small. **Effect:** see finding 5.
- **Confidence:** verified for the early return, likely for the rest.

### 7. Facts of a declaration are kept in maps beside the field that holds them
- **Where:** `_decl_types` and `_param_types` (`check_internal.h:955`, `:958`; used at `check_type.cpp:536-577`, `:638-661`) beside `Decl::sem` and `Param::sem`; `_decls_in_progress` (`:957`); `spelling_module` (`check_type.cpp:626`), a search through all modules.
- **Cost:** `decl_type` is 13.4 % of checking, including the lowering and `view_in` below it, so the maps' own part is smaller. `param_type` is 2.4 %. `spelling_module` was called 26,788 times and is about 1 %.
- **Proposal:** the AST field is the memo, with a small state (not begun, in progress, done) in place of the set. `SourceFile` or the declaration's group points to its `Module`, and the search goes.
- **Change:** +15/-40 lines (estimate). Risk low to medium: `Decl::sem` is written at `check.cpp:164` and `check_results.cpp:163`, and readers may take null as "not checked". Effort small. Not prototyped.
- **Confidence:** likely.

### 8. Types and traits the compiler knows are recognised by comparing names
- **Where:** `check_expr.cpp:100` (`is_std_str`), `:545`, `:2235` (search of all modules for `std::slice`); `types.cpp:1267`; `impls.cpp:143`, `:756`; `check_results.cpp:308`; `c_printer.cpp:104`, `:632`; `tests.cpp:336`.
- **Cost:** ten places spell a module name; renaming one in std breaks a rule without a message. Speed cost not measured.
- **Proposal:** a `KnownSymbols` in `Program` (`Str`, `Slice`, `AsStr`, the traits of `std::ops`, `std::test`), filled once after collection; the tests become pointer comparisons.
- **Change:** +40/-40 lines (estimate). Risk low; effort small.
- **Decision touched:** `array-slices.md:42` records that the slice type comes from the module named `std::slice`; that stays true, looked up once.
- **Confidence:** verified for the places.

### 9. Smaller
- **`_fitting_constants`** (`check_internal.h:920`, written at `check_infer.cpp:409`, taken at `check_expr.cpp:702`) carries message text from inference to argument checking through a member map. Finding 3's `finish_call` can pass it as a value.
- **State of one function outside `Place`:** `_jump_scopes`, `_label_scopes` and `_goto_scopes` are cleared by hand in `check_gotos`. They belong in the function's `Place`.
- **`NamePath`** is 168 bytes and holds up to five alternative bindings; "`sym` null, so look at `c_decl`" is repeated at `check_expr.cpp:62-91` and `:1742`. One tagged binding would be smaller and remove those tests. This is for whoever covers the AST.

## Bugs found

1. **A method called through parentheses is told to be called.** Run with the review tree's release build:

   ```cove
   struct Sq { int w; };
   impl struct Sq { int area(void) const { return self->w; } }
   int main(void) {
       struct Sq s = { 3 };
       return (s.area)();
   }
   ```

   `5:15: error: 'area' is a method of 'struct Sq'; call it, as in 'x.area()' (spec 3.4)`. The method of a generic struct, `(bx.get)()`, does the same, while `(Tr::m)(p)` is accepted. Cause: `check_expr.cpp:1914` tests `expr->lhs->kind` before `strip_parens`. Either accept it or say that the parentheses are the problem.
2. **Minor:** `b.get(1)` for a method without parameters gives both the argument count error and the unused result warning.

## What is good and should stay

- `Place` with `Enter` and `Scoped`: one context, restored by scope.
- `check_expr` stores its result, so an expression is not checked twice.
- `check_call_arguments` as the one place for the arguments of all calls written as calls.
- Generic bodies checked once, with needs recorded for the copies. Only the walk over roots repeats (finding 5).
- `check_defer.cpp`: 196 lines, clear.
- The waiting `?:` for slices. It is intricate, but follows user decisions (`array-slices.md`, 2026-12-10).
- `lower_type` without a memo: 25,949 calls for 24,283 distinct types, so a memo would not pay.

## What I did not look at

- `check_macros.cpp` and `check_constant.cpp` (another analyst). Seen from here: 7,260 outer calls of `constant_value` for 5,011 expressions, one of them evaluated 194 times.
- Memory by data structure: only `sizeof`, counts and peak RSS, no heap profile.
- Other workloads, `cove check --index` and full builds with the prototypes.
- The findings were not checked against earlier reports or plans, as the brief asks.
