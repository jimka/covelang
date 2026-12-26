# 5. Backend

The backend (`src/backend/`) works in these steps:

- emit C23, one `.c` (none for a module with nothing to compile: no definition but a types-header constant's, `static_assert` or preprocessor line, `emit_module_source`) plus a generated header `<prefix>.cove.h` per module,
- with `#line` directives (`CWriter` prints one before each statement, `else`, do-while `while` and file-scope group whose line it does not already hold; `CWriter::forget()` after each preprocessor line and each copy guard's `#endif` makes the next one print, as a skipped group hides its `#line`s; `line_mark` before each member, enumerator and body `}` makes `CWriter::write` pad with newlines, or write a `#line` where the mark goes back, except for a forward mark, which only pads: `call_text` turns every mark of a call that may be a macro's invocation into one (`forward_marks`), as C leaves a directive in a macro's arguments undefined, when its printed callee ends in a name of `Instances::c_macros` (`Program::c_macros`), as a C struct's member may, or is a name resolution bound to nothing (`expands_as_macro`); `expr_text` puts a `line_mark` before each leaf and prefix form and before the operator of a binary operator, assignment, `?:`, call (before `(`, and before a callee printed by its C name, as a method's, which carries no mark of its own), subscript and member access, and `designator_text` before each designator, so a statement over several lines keeps its line breaks; `without_marks` strips the marks where text prints away from its place (a temporary's `typeof_unqual` operand, a mock adapter, a default that `call_text` prints for a parameter of `CallDetails::filled`, spec 7.15) and for `unary_text`'s check against fusing `- -x`),
- then invoke a C compiler, linking `Program::link_items()` (a `link` library as `-l<name>`, a `pkg` package, one `LinkItem` per package name with every `requirements` string the program's `pkg` clauses give it, as its flags from `[pkg.<name>]` or from pkg-config given them all, `package_flags` in `src/main.cpp`, which reports nothing, as `ModuleNames` asks it too through `CcCommand::package_flags`, and `add_package_flags`, which reports) before `[build] libs` (in a project, one object per module with a `.c`, compiled in parallel and only when out of date, and relinked when the commands changed, an object was compiled or the list of objects in `obj/objects` changed, `src/backend/cc.cpp`).

## The files a module's C goes to

A module's generated C holds its C file and nothing else (spec 2.4): each import cycle `k` gets a types header `<prefix>.types.cove.h` named after its first module (`cycle_types_header`, `emit_cycle_types_header`), which includes `cove_types.h`, the types headers of `Program::dependencies(k)`, the `import c` headers of `Program::c_headers(k)` whose line is one of its modules' (`c_includes`), declares its Cove tags, then each typedef of a struct or union, as itself or through pointers, and each typedef of such a typedef, sorted by the length of the typedef chain to the struct (`ahead_depth`, which stops at a loop of typedefs), printed by `typedef_ahead_text` without the tag's body, guarded as a type group is, then prints its type groups, its types-header constants (`in_types_header`, `defined_constant`) and the instances they spell in `TypeOrder`'s global order (`TypeDefinition::module` picks the groups), so nested includes reach the headers in `c_headers(k)` order and cycles work.

Impl functions get prototypes in their impl module's header and definitions in its `.c`. A module's `.c` includes the headers of its direct imports and of the modules they re-export. A module's `.c` prints its kept `#error`, `#warning` and `#pragma` lines where they stand, each after a `#line` and followed by `forget()` (`emit_top_level_group`, `group_items`).

## `cove_types.h` and the prelude

`cove_types.h` keeps only `c_prelude()` (`src/sema/types.cpp`, which the questions of [stage 6](6-c-headers.md) read too; it also declares each matrix shape's struct of column vectors, `matrix_spelling`, and `PRODUCT_FORMS`, the macros `cove_x86__` and `cove_avx__`, each its first argument in an optimized build with SSE2 or AVX and its second otherwise) and the mocks' hook declarations (`emit_prelude_header`), with `ASSERT_PROTOTYPE` when `Instances::printed_assert`, and each module header includes its cycle's types header.

`c_prelude()` declares `int128_t` and `uint128_t` with `__extension__`, under `#ifdef __SIZEOF_INT128__`, and `builtin_spelling` prints every 128-bit type as one of them (spec 7.10).

## How types are spelled

`builtin_spelling` and `qualifiers_text` take a `Spelling`: `Spelling::C` in the C printer, `spelled`, `matrix_spelling`, `c_prelude` and the enum probe, which write `_Atomic`, `_Complex` and `_BitInt(N)`, and `Spelling::Cove` in `describe_type`, which writes `atomic`, `complex` and `bitint(N)`, and in `mangled_type`, which joins the same words, `atomic_int_ptr`, `bitint24` (spec 7.1). `describe_type` takes a `WithModule` too, which only the index passes, so an instance's spelling gives its generic and its arguments' structs, unions and enums the module path the predicate asks for (`tag_spelling`).

## Starting processes

`src/backend/cc.cpp` is where cove starts processes:

- `start_process` opens the child's output files itself, close-on-exec, finds the file to run as `execvp` would (`find_on_path`), the file `compiler_identity` digests, and starts it with `posix_spawn` (`spawn_child`), the output files and an optional input file as file actions, so a start costs the same whatever cove's size;
- `posix_spawn` returns the `exec`'s error, so the parent returns -1 rather than reading exit status 127, which a wrapper's shell also gives;
- `start_failure` then says why, `cannot write '<path>': <reason>` for an output file, else `posix_spawn`'s reason, an `ENOENT` for a program that exists naming its dynamic loader or interpreter (`MISSING_LOADER`, as `exec_program`'s), which `report_cc_failure`, `run_executable`, the test runner and the watcher append;
- an `errors` file takes stderr apart from stdout;
- `run_captured` runs a child with both in temporary files and returns their texts and the wait status (pkg-config), and for a child that could not start, the reason alone in `err`, `start_failure`'s or that it cannot create a temporary file, to which each caller adds its context (`pkg_config` `cannot run '<argv0>'`);
- `ending_text` names how a child ended, `strsignal`'s text or `exit status N`, which `report_cc_failure` uses for a compile or link, from the wait status `run_parallel` and `link_objects` keep, -1 for one that could not start; a compile that fails and prints nothing gets a note with its C file and its command.

## Compiling incrementally

`command_stamp`, the `obj/command` stamp, ends with `compiler_identity`, each command word and the digest of the file `execvp` runs for it (`find_on_path`), so objects of two compilers are never linked together. `depfile_inputs` reads a `.d` file as make does (escaped spaces and backslashes, `\#`, `$$`, a continuation, the first rule ending at its unescaped newline, before `-MP`'s rules), and a compiled object whose `.d` or a listed file cannot be read is a warning, as it is compiled again on every build. An object's `.sum` is `files_digest` of the files its `.d` lists, by the digests of the run's one table (`file_digest`, [stage 6](6-c-headers.md)), in which the first reading counts and which `write_file` updates. So the record tells what the front end read of a header, and a header saved between that and the end of the build differs from it, whichever text the C compiler read, and the next build compiles the object again. A file that only the C compiler reads, such as one that `#embed` names, is first read after the compile, unless the object's earlier `.d` lists it.

`split_command` splits `$PKG_CONFIG` and pkg-config's output into words as a POSIX shell does, without expansions.

Each run removes the generated files the last one wrote and this one did not, as the C directory's `cove-generated` lists them (`remove_stale_files`, only files that still start with cove's banner), and after a successful link the files of the objects `obj/objects` listed and the link no longer uses (`remove_stale_objects`).

## Names for debuggers and profilers

Printing also collects the lines of the names file that the debugger scripts and the profile converter read (`Instances::debug_names`, which `emit_program` moves to `Program::debug_names`):

- `note_function_name`, which `emit_function_definition` calls for each definition it prints and `emit_va_wrapper` for a named variadic function's wrapper, a `function` line under the C name its caller prints it with, the function's, an inline or always-inline copy's, a generic copy's or a `va_list` variant's, with the line where its definition starts (`DeclGroup::loc`) and `cove_function_name`, the module, the impl's type with the impl's type arguments (`Instances::copy_impl_type`, `impl_type` with the copy's arguments put in, which also prints `Self` in a copy, `name_text`) and its trait, the name and its own type arguments (`std::list::List<int>::push`);
- and `emit_instance_definition` a `type` line for each instance, its C name with its module and `TagInfo::name` without the keyword (`without_keyword`, now in `types.h`) and its generic struct's line.

`emit_program` copies its registered instances into `Program::instances`, which the index reads. `ordinary_copy_name`, the C name of the function being printed, or the ordinary name of the generic copy being printed (`FunctionCopy::ordinary`), without an always-inline copy's or a copy for functions' suffix, serves only a mock's hook (`src/backend/mocks.cpp`).

## `assert`

A call with `ExprDetails::in_function` prints its condition `(cond) || (cove_assert__("<cond>", "<file>", <line>, "<function>"), false)` inside C's `assert`, the helper `_Noreturn`, (`assert_condition_text` in `src/backend/c_printer.cpp`, the text from `ExprDetails::macro_arg_text`, the function's name from `Decl::name`), which sets `printed_assert`, and `emit_program` then writes `cove-assert.c` (`ASSERT_FILE`, `ASSERT_DEFINITION`), with `<stdio.h>` and `<stdlib.h>` before `cove_types.h`, and compiles it with the modules; a `Name` with `in_function` prints the function's name as a string literal (`expr_text`).

## Functions with several results

A function with a return type list returns `struct <C name>__ret` with fields `_0`, `_1`, …, defined just before its prototype in the module header, or before the forward declaration of a `static` function. `return a, b;` lowers to temporaries of the element types, and a call's result to an `auto` temporary of its struct type, unbraced for a destructuring in a block, so a compound literal in the call lives to the end of the block (`block_item` and `declares_first` in `src/backend/c_statements.cpp`, which decide the braces for `??` and `?.` too, spec 7.4). A typed discard is a `[[maybe_unused]]` variable named after the temporary and its index (`discard_variable`).

## Named variadic functions

A function with a named variadic parameter becomes a one-line wrapper (`emit_va_wrapper`) that starts a `va_list`, calls its va_list variant `<C name>__va__`, which holds the body, and ends it; the variant's prototype (`va_variant_head`) follows the function's, after `#include <stdarg.h>`, with `deprecated` and `sentinel` dropped and `format`'s last argument 0, by canonical name (`va_variant_attributes`), and its `va_list` `[[maybe_unused]]`, and a forwarding call calls the variant (spec 7.6).

## Copies per instruction set

A `[[cpu]]` function prints as a chooser under its C name (`emit_cpu_chooser`), whose `__builtin_cpu_supports` test per set stands under the set's `#if` (`CpuSetText::condition`), then its copy per set `<C name>__cpu_<set>__` under that `#if` and its flags' copy `<C name>__cpu__` (`emit_cpu_function`), their prototypes beside the function's (`cpu_prototypes`) and, for an exported `inline` one, copies of all of them in the header; while a copy prints, `Instances::cpu_function` and `cpu_set` name it, and `function_name`, which names what a call or operator of a function that is not generic calls, gives the callee's copy where that copy proves the callee's choice (`cpu_direct_set`, spec 7.18), else its always-inline or inline copy or its own name.

Where `Program::keep_cpu_copies` is set, `emit_program` points `Instances::cpu_copies` at `Program::cpu_copies`; then `cpu_copy_head` prints `[[gnu::used]] [[gnu::retain]]` on each copy in the module's own file, so the C compiler keeps it as a function where it also inlines it and the linker keeps it under `--gc-sections`, and `emit_cpu_function` records each set's copy with the flags' copy there (`CpuCopy`); both ask `keeps_cpu_copies`, which also leaves out the standard library's modules, `std` and `std::…`, whose markings the program cannot change.

## Copies of inline functions

Copies `<C name>__inline__` (an exported `inline` function's) and `<C name>__always_inline__` (an `[[inline]]` callee's, `gnu::always_inline`) are `static inline` with `maybe_unused`; an exported function's go in its module's header after the headers of the module's imports, a `static` function's after it in its `.c`; the original stays in the `.c`, without `inline` (spec 7.5).

## `Str`, slices and their checks

- A literal converted to `Str` prints as `(struct std__string__Str){ "…", sizeof("…") - 1 }`, or as the braces alone when it is a whole initializer (`str_literal_text`);
- an array converted to a slice as `{ a, 4 }`, and a sub-slice with constant bounds as `{ (x) + (a), (b) - (a) }`, a missing end the length, which is the C array's own by `sizeof` where `SemType::length` is not known, in the same two forms, inside a call that may be a macro's, whose arguments `call_text` prints with `Instances::in_macro_argument` set, a compound literal in parentheses, never the braces alone (`literal_or_braces`, `one_macro_argument`), as is a swizzle's compound literal and a list with a spread item, so the preprocessor splits each argument where the Cove text does, a compound literal as an `auto` object's initializer (`declarator_entry_text`),
- and a `Slice<T>` converted to a `Slice<const T>` as a read of a union of the two (`converted_slice_text`, which `expr_text` and `initializer_text` call on a converted expression's `unconverted_text`).

A call of a method `m` of std::slice's impls whose impl has a twin `_m` prints as a call of the twin with the call's file and line last (`placed_twin` in `call_text`), so `at`, from `s[i]` or written, checks the index, and `slice` and `slice_from`, from `x[a:b]` or written, the bounds, with its Cove place in every build.

## Names in a macro call's arguments

A `TypeKind::Macro` type prints its `TypeDetails::macro_text` (`unqualified_base_text`), and a `MacroTokens` argument its `ExprDetails::macro_arg_text` (`expr_text`); a `Member` argument prints as written, as nothing resolves its names.

`call_text` prints the outermost expansion call (`is_expansion_call`) with each leaf as its place (`expansion_leaf`): a local's name, a member or a `printing_settles` name ([stage 3](3-declaration-collection.md)) that a function-like macro of the C file of the module whose file holds the call spells, and that is not the callee being printed (`leaf_text`, `Instances::expansion`, `Instances::printing_callee`). `settled_text` then asks `CReader::macro_uses` ([stage 6](6-c-headers.md)) about the printed text and settles each leaf (`settle_expansion`, `src/sema/names.cpp`): it rebinds a `printing_settles` name C leaves a name to `NameDetails::c_hidden`, or gives the Unexpanded error, reports a local or member C calls, and warns where the answer is `Untold`, `Expr::uses` collecting every printing's bits, header, source and each copy, so that only new ones act.

A member's own diagnostics wait for printing: for a member in an expansion call's argument as written (`Expr::in_expansion`) that a function-like macro spells, `check_expr` checks its object, then postpones each diagnostic of checking it at its own text, from its `.` to its name, with their notes (`postpone_diagnostics`, `src/support/diag.cpp`; `find_member` reports there), into the member's entry of `Program::postponed_members`, while those of a declaration checked meanwhile are reported, as only printing tells whether C calls the member; after printing, `emit_program` reports what each entry holds unless C calls the member and never leaves it, also for one printing never asked about. The index gives a `printing_settles` name whose macro hides a declaration (`NameDetails::c_hidden`) no `use` line until printing settles it.

## Generic copies and instances

Generics (spec 8.5): generic declarations emit nothing themselves; the printer's `name_text` asks `Instances` (`src/backend/instances.cpp`, reached through `active_instances()`, set by `emit_program`) to spell a type parameter as the argument of the copy being printed (`Instances::Scope`) and a name with type arguments as its copy's or instance's C name, registering it: a function copy for the module being printed, a struct instance for the program. `emit_module_source` prints its own code, then the copies in a loop while more are found, as `[[maybe_unused]] static` functions, `static inline` when the generic is written `inline` (`generic_copy_head`) with prototypes before the code, a result `T` with a qualified argument printed as `typeof_unqual(…)` (`function_base_text`), and includes the headers of each copy's generic's module and its imports.

A generic impl prints no definitions; a call of its method prints `Instances::called_name`, and its temporary receiver `Instances::spelled_type`. `Instances::copy_name` and `register_instance` claim each new copy's name (and its results struct's) and each new instance's in `Program::printed_names` (`claim_copy`, [stage 3](3-declaration-collection.md)), so two that mangle alike, `Box<int *>` and `Box<struct int_ptr>` with a C tag `int_ptr`, are an error.

`emit_generic_copies` prints the copies found, each prototype and definition guarded by `#ifndef <copy name>__copy__`, for a `.c` file and for a header that prints any copy or a deferred constant (`emit_module_header`, after `start_module`), prototypes before the inline copies and definitions after them.

A copy of a function with a return type list returns `struct <copy name>__ret`, defined before its prototype in the same guard: `emit_generic_copies` passes the copy's name to `Instances::Scope`, and `results_struct_type` reads it from `Instances::printed_copy` for a generic function.

## Copies whose type arguments nest too deep

`Instances::fits` refuses a copy the checker's walk did not reach whose arguments nest more than `MAX_TYPE_ARGUMENT_DEPTH` levels (`nests_too_deep`, both in `src/sema/types.h`, shared with the checker's walk), and `register_instance` an instance that nests so, or reaches through its fields, depth-first, one that does (`endless_generic` over `followed_types`, each type once per walk, `_endless_walked`, and every type a walk that found none met remembered as ending, `_ends`, so any other type, one that leads to an instance too deep included, is walked again for the asking instance's path, `_endless_path`), before it spells any name, reporting it at the generic `endless_generic_of` names for that path (`endless_named`).

`endless_generic_of` (`src/sema/types.cpp`) holds spec 8.5's naming rule for both walks: for each generic from its last copy on the chain, back over the chain, a stretch from an earlier copy of it recurs when repeating its steps from the last copy makes a new copy too deep before one already made, and, where the steps go through from type parameters, the written types they compose to (`TypeTable::substitute`) put a parameter strictly inside its own image through a cycle (`nests_ever_deeper`); the generic whose last copy is nearest the end is named, else the copy too deep's own (spec 8.5).

## The C name of a call

`Instances::called_name` picks the C name of every call and operator:

- from `called_function` (or its `placed_twin`), and for `CallDetails::bound_trait` from `bound_callee` (`src/sema/impls.cpp`, which `Checker::copied_by` and `broken_need` ask too), which puts the copy's arguments in and answers an impl's function, the key itself (`OwnKey`) or C's operators (`AsC`): `Key`'s on a key with an impl, but on a key that is its own form in the copy by no impl that applies (`applying_entry`) giving it its own type, qualifiers aside, nothing for `key` and `Ord`'s `compare` for `compare_key`;
- or nothing for a built-in type, which keeps C's operator (`binary_text` in `src/backend/c_printer.cpp`, spec 8.7, 8.8);
- the result of a binary operator, `?:` or `??` typed as a type parameter is converted to the copy's argument where C promotes it (`operator_result_text`, `Instances::promotes`);
- a bound `compare`, or `compare_key`, with no impl function prints `three_way_text`, its operands in the call's two temporaries, and a bound `key` with none the receiver's value;
- its module joins `impl_modules`.

`Instances::copy_name` names a generic impl's function by the instance's own function that hides it, when there is one (`copied_function`, through `counterpart` on the instance's `functions_of`, `src/sema/impls.cpp`, which the checker's walk of copies shares), and notes that function's module (`Instances::impl_modules`) for an include (spec 8.6).

- A call of a generic function or method with `inline` parameters passes `Instances::called_functions`, the C name of the function each of their arguments names, argument `i` at parameter `Expr::argument_position(i)` (`function_named`: a Cove function, a copy, a C function, or an `inline` parameter of the copy being printed, read from `printed_copy().functions`), to `copy_name`, so a copy is keyed by its generic, its type arguments, those functions and whether it is always-inline (`_function_keys`), and named with `__fn__` and each function after its usual name (`function_suffix`), the shared copy, with no function named, keeping its usual name and an empty `FunctionCopy::functions`;
- `FunctionCopy::ordinary`, the name without either suffix, is what a mock's hook goes by, and a suffixed copy of a mocked generic registers its ordinary copy so the hook's type is declared (spec 8.5).

`Instances::Scope` binds the whole `FunctionCopy` being printed. An `[[inline]]` call of a generic passes itself to `Instances::copy_name`, which registers an always-inline copy, `<copy name>__always_inline__` (`FunctionCopy::always_inline`), or reports a hiding function that is not generic (spec 7.5).

## The order of type definitions and instances

`emit_program` works in phases, since printing finds the instances:

- each module's header and `.c` print into a `PendingFile` (the text before the instance block, `Instances::file_structs()` after the file, the rest; `register_instance` and `type_parameter_text` add each instance a file spells to its list, which `start_file`, called by `start_module`, clears),
- then `TypeOrder` orders the instances, the Cove type definitions and the types-header constants by what each needs complete or defined (an initializer's names and designators, `collect_init_deps`; a use through a pointer of a typedef `ahead_depth` gives 0 or more needs nothing, nor a use by value of one whose own declarator is a pointer; an expression needs the struct or union whose member it names through pointers, the one `sizeof` measures, the element a subscript reads and the one a pointer that `+` or `-` moves points to, by its checked type with an instance's arguments put in (`collect_value_deps`), and `typeof` held by value its operand's (`collect_type_deps`, which passes a pointer on to `typeof`'s operands), which `add_value_deps` finds by its tag or by the typedef that declares it without one),
- reports a cycle, through a constant at the first constant on the path it closes (`TypeOrder::_path`, `cycle_message`),
- and reports a function, a method called through a member or its trait or by a struct's operator, a variable or a constant defined in place that a type definition names (`report_use`), and a bound's method or operator that calls an impl function, which `Instances::called_name` tells as it does for the printer, in an instance with its arguments bound (`report_bound_call`),
- `InstanceDefinitions` prints each instance once, guarded by `#ifndef <name>__instance__`, with the instances its definition spells, the cycles' types headers print, and each pending file is completed with `InstanceDefinitions::block` of the instances it spells, at any depth: their forward declarations, then their definitions in order.

So an instance is defined in each file that spells it, and a new one compiles only the modules that use it. Nothing is written before the last error check.

A struct, union or enum without a tag that a file-scope typedef declares is printed with that typedef's C name as its tag (`tag_name_text`), and `report_self_containment` reports a struct or union that holds itself by value, or needs itself complete in an expression, by its tag or by such a typedef; the edges that hold a definition by value outside an expression and `alignas` (`TypeOrder::_held`, noted while `_in_expression` is false) tell these words apart, as they do for a cycle `enter` reports: `contain each other by value` where every edge holds, else `need each other complete`.

## The order of declarations

- `emit_declarations` prints a module header's and a `.c`'s declarations depth first by `declaration_uses` (`emit_declaration` for each), a definition after every function and variable of its module it names and any other declaration after those its type names, the `.c` defining there the constants defined in place and the variables that cannot be declared ahead (`defined_with_declarations`; `has_unrepeatable_type`: an array of unknown length, a type that defines a tag, or an inferred type), which `emit_top_level_group` then skips, and reports a declaration met again (`cycle_message`);
- a header defers each declaration that names another module's function or variable, an impl's function among them, and each that names one it defers, into `later`, which `emit_module_header` prints after the headers of its imports, which declare what they name.

`emit_declarations` says whether `<stdarg.h>` is needed, which its callers include outside the guarded declarations, and the copies' adapters (`GenericCopies::adapters`) come after the `.c`'s declarations.

## `defer`, `??` and `?.`

A `defer` prints nothing; `emit_compound` prints `Stmt::defers` before the `}` (before a renamed `main`'s `return 0;`), and `emit_exit` wraps a jump that runs any in braces: its value (`exit_parts`: `T cove_r__ = e;` of the declared return type, or `results_return_parts`), a copy of each deferred statement through `emit_statement`, then the jump (spec 7.12).

`??` and `?.` (spec 7.4) store each tested value in a temporary `cove_n<line>_<col>_<level>__`, declared `[[maybe_unused]] typeof_unqual(<value>)` before the statement (`temporary_declarations`, `statement_temporaries`); a statement other than a declaration or a block's expression statement (whose compound literals must outlive it) is wrapped in braces with them, and a `for` whose condition or increment needs one moves its declaration before them (`moves_for_declaration`). A loop macro with its body (`Stmt::heads_loop`, spec 2.4) prints as the call and the body, in braces unless a block holds it, as its expansion may declare before the loop or end in an `if`. A chain lowers to `(<tests> ? <value> : nullptr)`, after `&` to `&<value>`, thrown away to `(void)` branches, and `a ?? b` to `((t = a) ? t : b)`.

## Vector operations

A vector type prints as `typeof(<lane> __attribute__((vector_size(<n> * sizeof(<lane>)))))`, 3 lanes as 4 (`spelled`, and for a written `float<4>` `base_type_text` through `vector_spelling`, its qualifiers outside), and a typedef's `[[gnu::vector_size(n)]]` as written; a swizzle prints as a compound literal of lane reads, a write as lane stores, a spread list as lane reads in place, and `==` and `!=` as a reduction of the mask, the lane test (`vector_equality_text`; `vector_lanes`, `swizzle_write_text` in `src/backend/c_printer.cpp`), each temporary declared with its spelled type (`temporary_declarations`).

## Matrix operations

- A matrix operation prints as vector arithmetic on its operands' columns (`matrix_text`, routed from `binary_text` and `unary_text`), `v * m` summing the matrix's rows gathered from its columns, a matrix result as a compound literal of its prelude struct;
- a sum over four columns in the prelude's `cove_x86__` beside the same sum as two halves, and a product marked `Expr::pairable` whose two columns take 16 or 32 bytes in `cove_x86__` or `cove_avx__` beside its paired form, two columns to a vector twice their width (`paired_text`), both through `forward_marks`;
- a matrix subscript prints `.c` before `[` (`unconverted_text`), a matrix's brace list one more pair of braces (`initializer_text`, `Initializer::columns`), an index designator into a matrix that an enclosing list holds `.c` (`designated_type` sets `Designator::composed_path` to `c`, `designator_text`) and a written matrix type the struct's name (`base_type_text`), a matrix of `T` elements its copy's argument's (`Instances::type_argument`);
- a floating literal that became a `T` whose copy's argument is `float` prints with the suffix `f` (`float_copy_literal`).

## Guards around macros that C files define differently

- `guarded` wraps each piece of a module's text that other translation units read in `#pragma push_macro`, `#undef`, `#define` again with `CName::definition` where `c_meaning` ([stage 6](6-c-headers.md)) gives the piece's module a macro, and `#pragma pop_macro` lines (`module_macros`), for each name of its `written_names` that `c_macros` holds, but one whose definition there is a predefined macro, with the piece's module: where the reading module is known, a copy in a module's `.c`, only a name whose definition there has another text (`same_definition`);
- where it is not, a header's piece, only a name whose definition after the headers of one of its readers is another (`header_readers`: its module and those whose components reach its component), the lines made once per piece's module and reader (`Instances::guards`), so nothing may add to `written_names` once printing starts: the module header's declarations and each inline copy (`emit_header_copies`), each generic copy's prototype and definition with its generic's module, each type group of a types header with its module, and each instance definition with its generic struct's module.

- A module's own `.c` starts, after its includes, with an `#undef` of each name its headers do not define and another C file does (`undefined_macros`);
- after its declarations come the prototypes of its copies (`GenericCopies::prototypes`), except those of the copies a declaration calls, which `emit_declarations` prints before it, rendering each declaration first (`copy_prototypes`, which counts the copies declared in `Instances::declared_functions`), then its code, then every copy's definition, each guarded as its prototype is (`emit_generic_copies`).

- The names a guard covers are each module's `written_names`, which `close_written_names` ([stage 6](6-c-headers.md)) closes, after type checking, over the replacement-list identifiers of the macros of the module's C file among them (`CName::uses`) and the names their `##` form from their own tokens (`pasted_names`), so a macro a text spells reaches no name another C file defines differently;
- the resolver adds the identifiers of a macro argument kept as written and of a macro type's arguments (`note_written_text`, by `c_identifiers` in `src/support/source.cpp`, the one reader of a C text's identifiers, which skips literals and numbers), and the names a `##` forms from a call the text spells (`note_pasted_names`, `split_arguments`);
- where a `##` gets its operands from another macro's expansion (`pastes_arguments`), the resolver records it on the function (`Decl::unseen_paste`, `note_unseen_paste`), and the checker warns at each call that copies it (`warn_unseen_paste`).
