# 3. Declaration collection and name resolution

**Declaration collection** (`src/sema/collect.cpp`): gather all top-level declarations across all modules first, so cycles and use-before-declaration work. Also binds the names imports give (`bind_imports`, which last checks each export list entry, `m::n` through `lookup_exported` and a bare entry no import gives by `owns`, with what to write, `check_exported_names`; each import's qualifier is bound before pass 1, `bind_import_modules`), collects traits and impl blocks into `Program::impls` (`src/sema/collect_impls.cpp`, spec 3.2, 3.3, 3.5), and assigns mangled names, impl functions included.

## One declaration per name

A name is declared once per module: `collect_decl` reports a second file-scope declaration of a function or variable, a prototype before its definition included, and two definitions by `report_redefinition` (spec 7.1), so a symbol's `decl` is its one declaration. An enumerator's symbol points to its `Enumerator` (`Symbol::enumerator`, set in `declare_enumerators`), whose `owner` the parser sets to its enum (`parse_enum_body`), so the checker's constant evaluator finds an enumerator's place in its enum.

## C names and their clashes

`claim_symbol_names` records each symbol's C name, a typedef's as a tag too where the generated C gives it to a tag without a name (`TagDecl::typedef_sym`, which `collect_decl` sets for a typedef that declares the tag as itself or through pointers), and the results struct `<C name>__ret` of a function with several results, in `Program::printed_names` (`PrintedNames::claim`, in `src/sema/symbols.h`, tags apart from other names, as C keeps them) and reports a second owner of one name (spec 3.6); the backend claims each new copy and instance into the same table ([stage 5](5-backend.md)), and `printed_symbols` lists the symbols by module and source order for it and for the checker's `check_c_names`.

## Name resolution

**Name resolution** (`src/sema/resolve.cpp`) then binds every name to `NamePath::sym` (a module-level symbol), `NamePath::local`, or `NamePath::c_decl` (a declaration or macro of a C header the module sees, [stage 6](6-c-headers.md)); the backend prints a symbol's C name and anything else as written. `lookup_file_scope`, `read_head` and `bind_trait_path` keep in `NamePath::import`, and `resolve_impl_path` in the `Qualifier::import` of the segment where the trait of `T::Tr::f` starts, the `ImportBinding` that gave the segment (`NamePath::import_at`), which unused imports and the editor index ([stage 7](7-driver.md)) read.

`resolve_params` resolves a parameter's default after its type, before declaring the parameter, so a default sees the parameters before it (spec 7.15). `resolve_tag` resolves an enum's underlying type (`TagDecl::enum_base`) like any type name, so a Cove typedef there prints by its C name. Block-scope names record their declaration in `NamePath::local`. The resolver leaves a path whose last segment is empty unbound, with no finding, as the parser reported it.

`check_printed_name` takes every name the generated C prints other than as written, a C declaration's `m::name` and a symbol's `[[export]]` name (`check_printed_symbol`; any other C name holds `__`, as no local may): it notes the printed name for pending `defer`s, and reports it where a local, or for a tag a block's tag, would capture it, but not under a local with linkage (`has_linkage`; `CName::linked` for a macro call's), in a default (`_in_default`) or in a type argument, which print no such name (spec 2.5).

## Names from `m::name` and `import m { * }`

`m::name` names m's own declaration, else searches by depth the modules its export lines pass on (an import line export lists name only for some names only for those, `Import::passes_on`; `meaning_in`, `lookup_exported` in `src/sema/lookup.cpp`, where `meaning` and `meaning_in` give what `name` and `m::name` mean, the Cove declarations or else the C name (`NameMeaning`), spec 2.5); an impl is in scope also when a directly imported module re-exports its module (`impl_in_scope`, spec 3.5).

- `import m { * };` (`Import::is_wildcard`) binds, after every list, what `m::name` names for each name of m and the modules it re-exports, but a static or a name starting with `_` (`add_wildcard_names`, `bind_wildcard_names` in `src/sema/collect.cpp`);
- a module's name is an `ImportBinding` without a symbol in `ModuleScope::module_bindings`, and each name a list or `*` binds is one in `ModuleScope::imported`, its symbol with the list entry that bound it, or for a `*` name every import whose `*` brings that symbol, which unused imports and the index read;
- a declaration of the module or a name a list names, Cove or C, hides one, and a name two different declarations give goes to `ModuleScope::ambiguous_imports`, which `lookup_module_level` reports where it is used, `lookup_trait`, `resolve_impl_struct`, `Resolver::resolve_impl_path` and `Resolver::resolve_type_args` then adding no error of their own, as the `NameMeaning` it returns, the one answer of a lookup, says that an error is out (`reported`), beside the Cove symbol, the C meaning (`c_type`, a type it names) and the import's binding (`resolve_impl_struct` records in `ImplDecl::head` what the head's name names as written, the typedef or the generic, which `target.sym`, the struct behind it or the instance, does not keep, and which the resolver's head binding, the index and unused imports read), and `ModuleTypeOracle::names_type` reads as a type when any of them is one (spec 2.5).

## Binding a C name

An unqualified name that no local and no Cove declaration gives, or an `m::name` that `m` passes on, is placed by `Resolver::bind_c_name` from what the module's C file makes of it (`c_meaning`, [stage 6](6-c-headers.md); spec 2.4), the first row that applies deciding:

- a type for a value or a value for a type, a macro's expansion included, is a `WrongKind` finding;
- what C reads there (`CMeaning::used`: the macro that expands, else the typedef or the value) is bound, typed, with a `Replaced` warning where the module does not see that record but sees another in its place (`CMeaning::replaced_name`), or a `NotVisible` one where it sees none of the name;
- only a function-like macro, which does not expand there, is an `Unexpanded` one;
- one that starts with `__` and that the module does not list is left to C (`NamePath::left_to_c`);
- the C symbol of a function or variable of the module or of an import that the generated C declares, an `[[export]]` name (`exported_c_symbol` in `src/sema/lookup.cpp`), binds it, `NamePath::by_c_name` set, so its calls are checked as the Cove name's, and is an error as a type (`bind_export_name`);
- anything else is an `Unknown` finding ([stage 6](6-c-headers.md)).

An unqualified impl head that no Cove declaration names goes through `bind_c_name` like any C name. After `bind_c_name`, a value name bound to an object-like macro, or a call's callee bound to a function-like one, records the locals and parameters its expansion names there (`note_expansion_locals`: each identifier of `CName::uses` that `find_local` finds, and those of the macros in effect there it reaches, by `c_meaning`; where an expansion pastes an argument with `##`, also each local and tag of a block that hides a C declaration, and each such tag where it takes an argument kept as tokens, `note_hiding_locals`; for a call that names a type, `TypeKind::Macro`, also the names of its arguments, and the exported Cove objects and types of those C names, `note_exported_name`), which type checking declares to libclang ([stage 4](4-type-checker-constants-and-c-names.md)).

With `Program::warn_c_names` (`--warn-c-names`, `[build] warn_c_names`), `bind_c_name` warns at each C name it binds in a module of the source root that is not a test file, unless `is_quiet_c_name` finds it in the module's `c_listed` or an import target's `c_listed`, or for `m::name` in m's `c_listed`; it takes the name's place and spelling before it sets `NamePath::from_c`, by which `loc` and `spelling` give the C name without its `m::`, as messages and the generated C show it; the segments stay as written.

- A macro replaces a name where `CMeaning::expands` gives it, a function-like one only where `(` follows the name (`bind_c_name`'s `expanded`: the callee, or a name in an expansion call's argument (`Resolver::_macro_argument`, `is_expansion_call`), or before a type macro's arguments);
- such a binding records the declaration the macro hides (`NameDetails::c_hidden`), and a name in an expansion call's argument bound to a function-like macro, not the callee, gets `NamePath::printing_settles`, which printing settles ([stage 5](5-backend.md)), and every expression in such an argument, at any depth, outside type arguments, which C never sees, `Expr::in_expansion` (`Resolver::_in_expansion`, `_type_arguments`);
- each argument of a declaring macro call is resolved in a scope of its own (`push_call_scope`), with the declared names it reads by `MacroAnswer::Declared::args`, one that may be either declaration with a type Cove cannot tell, and an `m::name` for a name the call declares is an error there (`Resolver::_declaring_call`, `reject_hidden_by_local`).

`bind_c_name` also notes every C name, bound or left to C, in `written_names`.

## C tags

`struct X` with no Cove declaration or local, also as an `impl struct X` head, is placed by `check_c_tag`: a tag the module sees (`CMeaning::visible`); one the module's C file declares but does not make visible, a `NotVisible` finding unless reserved; one only other modules' C files declare (`declared_in_some_c_file`), a `NotInCFile` error; one no header declares keeps C's meaning.

Before `check_c_tag`, `resolve_tag_reference` binds a tag whose module's C file has no definition of it to the Cove tag or typedef that `printed_c_tag` finds by its C name in the modules the module's imports reach at any depth, whose types headers its C includes, setting `NamePath::sym`, `c_tag` and `by_c_name`; `resolve_impl_struct` and `struct_reference_type` bind an impl head the same way; `check_c_tag` records no finding for a generated C name (`generated_c_name`).

A block-scope `struct X;` is a local tag of its block unless the block has one (`resolve_group`), which a later definition there completes (`TagDecl::completed_by`, which `lower_tag` follows); a reference `struct X` in a function that sees no tag X and that the module's C file does not declare is recorded in the block C declares it in (`BlockScope::declared_tags`, `innermost_block`, which skips member lists), and a later definition in that block binds it (`NamePath::local`).

## Arguments of a macro call

`resolve_call_arguments` resolves a call's arguments by their roles (`resolve_macro_argument`): a value or a type as any argument, a `Type` one that is a name as a type name, only the index expressions of a `Member` one's chain, nothing of an `Other` one; an `Unknown` one records an `UntoldArgument` finding with the callee (`NameFinding::callee`) and is bound as a value, what binding it would report dropped, as the callee may be a macro: if type checking finds that nothing declares the callee (`CAnswer::Unknown`), it checks the argument as a value ([stage 4](4-type-checker-constants-and-c-names.md)). A call of a bare name that has an Unknown finding, with a name or chain argument, first asks `CReader::macro_roles` of the callee as written (`assign_untold_roles`), so a builtin's member name is a Member. A name a macro call declares (`Stmt::macro_answer`, or `TypeDetails::macro_answer` of a type in a body) is a C local: a `CName` in `Module::c_locals`, with the call's place and no type yet, listed in `Stmt::declared` or `TypeDetails::declared` for type checking to type (`make_call_names`). `bind_block_names` gives those of the call's own level to its block, and those of a loop macro's head to the scope of its `For` (`Stmt::heads_loop`), before which the call is resolved, as `LocalRef::c_name`, which `resolve_value_name` and a type name bind as `NamePath::c_decl`, a tag as a `TagDecl` of `Module::c_local_tags` whose name's `c_decl` is the `CName`; a `TypeKind::Macro` type's name resolves as a C name (spec 2.4).

## Names that a macro replaces

`check_written_name` notes each local, parameter (from `declare_local`, `called` for a `name(…)` declarator), label (`resolve_stmt`) and field (`resolve_tag`) in `Module::written_names` and records a `MacroReplacesName` finding (`NameFinding::macro`, `field`, `called`) when a macro replaces it (`CMeaning::expands`, [stage 6](6-c-headers.md)), unless `Resolver::_printed`, the `Printed` place where the generated C prints what is being resolved (`program.h`, `printed_place`), is a trait's declarations, which print nothing.

## The order and the place of constants

While `resolve_definitions` resolves a file-scope or impl function's or variable's group, not its body, `Resolver::_declaring` holds its symbol and `_initializer` tells its initializer apart, so `note_declaration_use` records each function and variable it names, constants included, in `Symbol::declaration_uses` (`DeclarationUse::initializer`), the backend's order of declarations ([stage 5](5-backend.md)), and a constant's first name that is no constexpr object in `Symbol::object_use`. A constant's group is `Printed::Constant`, which counts as printed in a header, and its header warnings (`header_warning`, from `warn_unknown_definition` and `note_unseen_paste`) wait in `Program::placed_diagnostics`.

Collection gives every constant its group as `Symbol::type_group`; once the checker has checked every constant ([stage 4](4-type-checker.md)), `Checker::place_constants` gives each constant that names one with an `object_use`, at any depth, that one's, until no more change, each answer from what the constants name alone, so the constants of a cycle agree; a constant with none is in its types header (`Symbol::is_types_header_constant`). It then reports the waiting warnings of the constants the types header defines.

## Findings and how they are reported

Findings go to `Module::name_findings`; an unplaced one leaves the name unbound, so the checker gives it the unknown type; `resolve_names` still means that resolution reported no error, so type checking and the index run while a name is unknown. `c_name_answer` (`src/sema/names.cpp`) asks libclang about an Unknown name where its answer is needed, by its name after the module's C file (`CReader::name_question`, [stage 6](6-c-headers.md)), so that type checking gives a name C knows, or of which it cannot tell, its reason (`Checker::c_name_type`); the names a destructuring assignment discards are asked too.

After type checking, which drops the finding of such a `_` (`check_destructuring_assignment`), `report_names` (`src/sema/names.cpp`) reports every finding:

- WrongKind, NotInCFile and MacroReplacesName (`macro_collision_message`) as errors,
- NotVisible and Replaced as warnings (`report_replaced`, and first `report_passed_other`, where the module that passes the name on reads another record; a Replaced one of a `printing_settles` name waits for `settle_expansion`, as only the printing tells whether C expands it),
- an UntoldArgument as a warning when its callee is a C macro or a name the compiler knows (`report_untold`),
- an Unknown one by the compiler's answer: nothing when it knows the name, but the error that it is not a type for a builtin used as a type, a warning when it cannot tell, else an error with the notes of `note_declaring_modules` (`src/sema/fixes.cpp`) and a spelling suggestion (`suggest_name`, with the similar locals in scope that `bind_c_name` keeps in `NameFinding::near`, as the scopes are gone when `report_names` runs, an empty one for a local that cannot stand there, such as a variable in its own initializer, since it hides a file-scope name all the same), and, for a value use of a C library function, one naming the header clang records (`INCLUDE_HEADER`, in the question's `MacroAnswer::note`) when the C-name question, asked again with that header included after the module's C file (`CReader::name_question`), finds the name known, a question asked only for such an error.

For a NotVisible or NotInCFile name, `report_finding` first notes the imported modules that declare one of that name (`note_imported_declaration`), then offers the import of the module that exposes the C name.

## Spelling suggestions

`suggest_spelling` (`src/sema/fixes.cpp`) makes every spelling suggestion: of the names in the text of the modules in reach (`reached_modules`), those the imports bind, the C names the module sees and those its caller adds, it takes the ones `is_misspelling` accepts and suggests those that `fits`, the lookup that has just failed, finds, so no list of candidates exists per kind of error; each error for a name that does not exist calls it, a member's through `Checker::suggest_member`, and that of `m::name` in `lookup_exported`. Each is told by a `NameUse` what the name is used as (called, read, a type, before `::`, an impl's struct or trait, a list's entry), which decides what is suggested: `names_use` for a name on its own and `exports_use` for `m::name`, both by `can_stand` (`src/sema/lookup.cpp`). A variable can be called if its checked type can (`is_callable`); an error at `m::name` comes before the types are, so there its declarator or its typedef tells.

## Imports that a message offers

A message about a name or tag a module cannot see names the module to import, whose import is its fix (`offer_import`, `exposing_module`: the first module of the C file's header lines, else the first in build order, whose `c_exposed` holds it, but none the module imports, which exposes another record of the name), else, for a name another module's header line brings, which makes it visible to this module as this module reads that header (not `CFound::hidden`), so that importing it helps, that module and the lines to write, `import c` here or, for a module of the source root this module imports directly whose own headers bring the name (`owns`), `export c` there, else the file that declares it by its last path component and the header line that brings it (`where_to_find`, `last_part`).

An unknown module in `m::name` (`error_unknown_module`) offers each module of `importable_modules` whose path ends as the written one does (`offer_matching_modules`), and its first name may be a type or trait that is not imported (`note_declaring_modules`), as may an impl's or bound's unknown trait (`lookup_trait`).

`note_declaring_modules` takes how the name is used (`NameUse`, whose fitting declaration kinds `fits` tells): a note for each imported module that declares it (`meaning_in`; `offer_declared_name` gives the fixes, that list and qualify the name), one note for all other modules that do, with a fix each by `reach_name`, which gives how a file comes to write a name of a module, else a note about modules that cannot be read. The other modules are those of `ModuleNames` (`src/sema/module_names.cpp`, `Program::module_names`), which reads nothing until the first question.

## `ModuleNames`: what modules outside the check declare

It answers for the source root's modules that the check loaded from the check's own program, once its names are bound (`Program::names_bound`), and has two lists for the rest, the modules outside the source root and those in it. Each is read by a forked child, which keeps its errors and memory out of the check: `load_modules` loads them into a `Program` of their own, `read_declarations` runs the stages of every check up to collection, and `write_names` (`src/sema/index.cpp`) writes the lines. Modules that do not read together are read in two parts, those that need a missing package apart from the others at first, down to one, which gets an `unread` line with the names its tokens may declare (`possible_names`).

A list is kept with the stamps of the files and packages it depends on and of its C files' lookups, by what they find (`CReader::lookups` and `found`, [stage 6](6-c-headers.md); for a header whose text does not tell them, the names of the files in the directories searched, `unknown_lookup_dirs` and `header_names_digest`), and is valid while every stamp is the same.

## Locals and blocks

`declare_local` reports a second declaration of an ordinary identifier in the innermost block, `'x' is already declared in this block, on line 3 (C23 6.7.1)`, at the second name, keeping the first binding (`redeclares`: variables, functions, typedefs, parameters and enumeration constants, unless both have linkage, `extern` or a block-scope function, or both are typedefs, which C allows for the same type and the C compiler judges); tags and type parameters are left alone. A destructuring declaration's typed discard is resolved without `declare_local`, so it declares nothing (spec 6.3).

A function's parameters and its body's outermost block are one scope (C23 6.2.1): `resolve_function_body` pushes it and `resolve_stmt` adds none for the body, so a local named like a parameter, or a second parameter of one name, is reported as `'x' is already a parameter of this function`. A deferred statement's names from outside it (`note_deferred_use`, from `resolve_value_name`, `resolve_type_name`, `resolve_tag_reference` and `check_printed_name` for the C name printed; a tag as `struct T`, apart from the other names) go into `BlockScope::deferred` of the block holding the `defer` (`resolve_defer`), and `reject_capture` reports a later block-scope declaration of one of them (spec 7.12), but for one with linkage where no local has its name, which is the same object. What a macro in it uses only its question tells, so `resolve_defer` keeps the statement's macro uses (`note_deferred_macro`) in a `MacroDefer` of `Module::macro_defers`, to which `reject_capture` adds each later declaration, for the checker's `check_captures` ([stage 4](4-type-checker.md)).

## `Self`, `T::f` and `T::Tr::f`

`Self` resolves to the impl's struct (in a trait, to the trait), with the impl in `NameDetails::self_impl` for the editor index, and `T::f` and `T::Tr::f` resolve to impl functions, `T` a struct, a Cove typedef or a C typedef, on the type `T` names (`qualifier_type`: the type `Self`'s impl is on, a C typedef's type, or what `bound_type` in `src/sema/lookup.cpp` reads for what `read_head` found, a block's typedef first (`Qualifier::local`), then a C typedef, then a file-scope declaration: a typedef's type, a generic struct's instance its arguments give, else the generic's own type, else the struct's; it reads a bound name by what it is bound to, so `resolve_names` binds every module's file-scope typedefs before all else, and `resolve_value_name` the arguments before `::` before it looks the function up; a type it cannot read is an error that gives the `HeadProblem`, unless the generic's own impls give the function) through `functions_of`, with what each segment before the last names as written, a struct, typedef, generic or trait, or a C typedef, and the type it names (`Qualifier::type`), in `NameDetails::qualifiers` (`resolve_impl_path`, `resolve_trait_function_of_type`, and `record_unfinished_head` for `T::` with nothing typed after it yet), a module's entry empty; `Tr::m` is left to the type checker.

## Type parameters

A generic's type parameters resolve to `NamePath::local.type_param` (`LocalRef::type_param`), `Symbol::type_params()` and `Symbol::is_generic()` tell a generic function or struct, and `resolve_type_args` checks that a generic is named with as many type arguments as it has parameters and nothing else with any (spec 8.3), except that a call's callee, parentheses aside, which `Resolver::_callee` marks, may leave out a function's own, and that a name nothing binds keeps its own error, lookup's or `report_names`', which also reports type arguments on a name only the C compiler declares, and an impl function's `head_type_args` against its impl's; collection rejects a second declaration of a generic function.

## Type-parameter defaults

Type-parameter defaults (spec 8.2) are lowered once, in their generic's module, before the impls are collected (`lower_type_defaults` in `src/sema/collect.cpp`, over each module's tags and its file-scope and impl functions, `type_default` in `src/sema/lookup.cpp`, as an impl head's argument, `TypeParam::default_read` once it is read).

- `lower_type_defaults` first reports each default that spells `Self` or a type parameter of the generic or of its impl (`named_type_param`), then reads the others;
- `type_default` reports one that fails by its cause, the `HeadProblem` (a place and a clause) that `head_type` leaves in its `HeadRead`: a name that is no declared type or no module-level name, a tag no Cove type the file sees and no C file or header declares, a generic or other name spelled as a tag (`struct_reference_type`), an instance given the wrong number of arguments, a `typeof`, a type macro written directly (`NameMeaning::c_type`), a form an impl head cannot take (`HeadProblem::form`), a default it takes that failed, named, or a cycle;
- `typedef_type` makes a failure inside a typedef the problem of what takes it, at the take site, apart from a vector attribute that fails, which it reports at the attribute as `head_type` reports lanes.

`HeadRead::inside` holds the typedefs and defaults being read, so meeting one again records the cycle from it, and each default on the cycle reports that it leads back to itself through the others, at the place where it takes the next; `impl_head_type` gives the same problem to `generic_impl_type`, which reports an impl head on one instance by it, and to `resolve_impl_struct`, which reads a typedef's or a written-out type's head once and attaches the impl to the symbol `type_owner` picks from the type, reporting a head that cannot be read by its cause (`report_unread_head`) unless it is only of a form no impl can be on.

After a default that fails, the impls are not collected, so a head that takes it is not reported again; `fill_type_defaults` appends the defaults a list of lowered arguments leaves out, in `named_head_type` for an impl head such as `impl Pool<char>`, which `generic_impl_type` accepts down to the required count, also for the arguments before `::` (`bound_type`), and in the checker; `check_type_arg_count` accepts a count from `required_type_args` to every parameter, its message from `expected_type_args`, and a generic impl's function counts the arguments before `::` against its struct's parameters.

## Trait arguments and bounds

Every list of trait arguments is counted in resolution, an impl head's (`resolve_impl`), a bound's (`declare_type_params`, which resolves each bound's arguments once every parameter of the list is declared and reports a trait named in two bounds of one parameter) and the one before `::` in `Tr<A>::m` (`resolve_trait_method_path`), by `check_trait_arg_count` through `check_type_arg_count`, so the checker meets only complete lists; `resolve_trait` declares a trait's type parameters in a scope around its items. Bounds resolve to their traits in `Resolver::declare_type_params` (`bind_trait_path` in `src/sema/lookup.cpp`), which then resolves each default, so the index records its names; a trait function's own type parameters' bounds resolve in `resolve_trait`, and `Tr::m<A>` leaves its count to the checker.

## Impls on C structs

An impl on a C struct names it by a C typedef or `struct tag` (spec 3.7, `TypeTable::find_c_tag`); the struct gets one tag symbol with no module in `ImplTable::c_structs` (`Symbol::is_c_struct`), attached to its `TagInfo` by `TypeTable::attach_symbol`, so impl lookup, trait conformance and `Self` work as for a Cove struct, and `Self` prints, and diagnostics name it, as its header does (`TagInfo::name`: `struct tm`, or `div_t` for a struct named only by a typedef), a spelling every module whose C file declares the struct can use.

## Impls on built-in and pointer types

Impls on built-in and pointer types (spec 3.8):

- `resolve_impl_struct` gives an impl whose `ImplDecl::type`, or whose typedef name (`impl size_t`), names a type `allowed_type` accepts (an unqualified arithmetic built-in or vector type (spec 7.11), or an unqualified pointer whose final pointee is one of those, `void` or a struct; a Cove typedef's vector type, `float<4>` or `[[gnu::vector_size(n)]]`, applies through `impl_head_type`) the symbol `type_symbol` makes for it in `ImplTable::type_symbols`, whose `Symbol::type` is that type, so `Self` lowers to it (`Checker::lower_named`) and impls named alike share it;
- `check_orphan_rule` accepts any module for a type with no module (a C struct, a built-in or a pointer type), `implements_already` keeping one impl per trait and type program-wide, and `collect_impl` rejects an impl of a `std::ops` trait for a built-in or pointer type (`find_operator_trait`).

## Generic impls

Generic impls (spec 8.6):

- `impl<T> S<T>` attaches to the generic's symbol (`generic_impl_type`, which accepts after the struct's parameters in order further ones, the checker's `check_decided_parameters` requiring a bound to decide each), whose functions have `Symbol::impl_type_params()` and so are generic (`Symbol::is_generic`);
- an impl on one instance, `impl S<int>`, gets a tag symbol with no module in `ImplTable::type_symbols`, keyed by its unqualified type and made by the first impl that names it, whose `Symbol::type` is the instance `impl_head_type` (`src/sema/lookup.cpp`) builds as the checker would lower it;
- `own_symbol` in `src/sema/impls.cpp` finds a type's own symbol: a struct's tag symbol, else the entry of its unqualified type in `type_symbols`; two functions whose types share a C name form (a struct named like part of one, `P_end`) are reported where C names are claimed (`claim_symbol_names`).

The resolver gives `Self` in such an impl the generic and the head's type arguments (`Resolver::_self_type_args`), also as `head_type_args` of `Self::f`, and looks `S<int>::f` up in the instance's own impls before the generic's, clearing `head_type_args` for a function of the instance's own. A typedef of an instance gives its type arguments, defaults filled in, as `NameDetails::head_type_arg_types` (the typedef branch of `resolve_impl_path`), as `Self` gives `head_type_args`; `resolve_type_args` counts them, and `resolve_type_path` clears both lists for a function of the instance's own.

A Cove typedef of an instance is an impl head for that instance (`resolve_impl_struct`), sharing its symbol with `impl S<int>`, and `Self` in it is the instance's symbol. `Qualifier::type` holds the type `T` names, which `resolve_type_path` reads and `record_unfinished_head` sets, and a generic impl's function found through it takes the arguments `owner_arguments` gives (`resolve_type_path`), which `generic_function_type` completes. A trait impl may cover every instance, `impl<T: B> Tr for S<T>`, attached to the generic's symbol.

## Families

Families (spec 8.6):

- `resolve_impl_struct` gives a family head, `impl<T: ops::Float> T<3>` or `T<4,4>`, whose type through pointers is an unqualified name with counts naming an impl type parameter (`family_head`; any other such form, a pointer, a qualifier or a second parameter, is an error), the symbol `family_symbol` makes in `ImplTable::families`, keyed by `family_key` (`x3`, `x4x4`), a `Family` holding an unbounded lane parameter named `T` and a symbol with no module whose type is `T<3>` over it, so two impls naming their parameter differently share it;
- `is_family` tells one, which `collect_impl` exempts from the not-generic check;
- `shared_symbol` maps a `float` or `double` vector or matrix, or one of a `Float`-bounded `T`, to its family, `owner_arguments` reads a member's lane or element for a family impl, `owner_instance` puts an argument in a family's lane (else makes a generic's instance of the struct's arguments, the decided ones left out);
- the checker's `lower_type` of the head reports a bad lane or count, which collection clamps so the family matches no real type.

A generic impl's function counts its arguments before `::` against its struct's parameters, or a family impl's own one.

## The functions a type has

Which functions a type has is answered by one table:

- `ImplTable::by_owner` holds a `TypeFunctions` per symbol impls are on, its inherent methods and static functions by name, a `TraitFunctions` per trait and the impls that contribute, which collection fills with the symbol's own impls and `add_shared_functions` completes, once after `collect_impls`, with those of its twin (`twin_symbol`), the same type by another C file's declaration or definition of its tag, and then of its shared symbol (`shared_symbol`: an instance's generic or a `float` or `double` vector or matrix type's family) that it does not hide, an inherent function of the same name and kind or a function of the same name of an own impl of the same trait, whose entry takes the shared entry's other functions (`add_unhidden`, which lists a shared impl in `TypeFunctions::impls` only when its trait entry was taken whole or one of its functions survives), program-wide;
- only a generic's or a family's functions are hidden (`shared_of`), a type and its twin sharing theirs whole;
- `twin_symbol` finds the twin among `ImplTable::c_types`, the types with a C tag that impls name, by `same_type`, so also a definition's for a type of a declared tag, unless the program defines the tag more than once (`TagInfo::c_definitions`);
- `functions_of` gives a type's entry, its own symbol's, else its twin's, else its shared symbol's, `lookup_impl_function` looks a name up in it (spec 3.4), `counterpart` names the function an entry has in another's place and `hidden_function` the shared function one stands in for, `owner_arguments` the type arguments a type gives the impl's struct or family, which name resolution reads, and `impl_arguments` those and then the parameters bounds decide (`decide_by_bounds`), or none when one stays undecided, so the impl does not apply (`impl_applies`);
- since a decided type may be the type itself or a larger one, `implemented_arguments` and `satisfies` put the questions they are answering in `ImplTable::answering` through one function, `answer_question` (with `start_answering`), a question met again, or one past `MAX_OPEN_QUESTIONS` in progress, answering not implemented and failing every question in progress for its reason (`ImplTable::failing`), which no new question starts during, until the last ends;
- `implemented_arguments` holds one such question around `ops::Key`'s applying and own key;
- `implemented_arguments` and `impl_applies` keep each finished answer no such cut-off touched in `ImplTable::answers` (`remembered`), counting cut-offs in `ImplTable::cut_offs`, and use one again only where asking afresh would not be cut off either: room under `MAX_OPEN_QUESTIONS` for the questions it needs at once (`Answer::depth`);
- `lower_trait_arguments` forgets the answers asked before every list is lowered;
- and `decide_by_bounds`, for an impl's parameters, leaves open one whose type would nest past `MAX_TYPE_ARGUMENT_DEPTH` (`nests_too_deep`), asking each decided parameter's bounds once;
- it gives each parameter left open by such a cut-off, or by a question one answered no, the reason, and `decided_arguments` sets `ImplTable::cut_off` to that of the parameter where deciding stopped (`undecided_parameter`, the first open one a decided one's bound names), empty for one left open otherwise, a cut-off sets it, `implemented_arguments` and `impl_applies` answered no set it to their reason, remembered or not, and anything else, a yes included, leaves it as it was, so `check_bounds` clears it before asking and `report_undecided_parameter` reads what `decided_arguments` set, each giving the cut-off's reason in its error;
- `trait_function` finds a type's function of a trait, whichever impl gives it.

## Doc statements

- `check_c_docs`, after every module's imports are bound, gives each doc statement its doc comment (`doc_comment`) or reports it has none, and checks each entry against what the module's own headers bring (`owns`; `find_c_doc_entry`, which `write_index` shares: a name's macro, typedef or value, a tag by its key, a member among the fields of its tag or of its typedef's struct or union), an `optional` statement's entry that the module's C file does not declare (`CMeaning::in_file`) or whose struct lacks the member documenting nothing;
- it records each found key once in `Program::documented_c` (`DocumentedC`), a member by its place and `c_doc_key`, its struct's or union's name (`TagInfo::name`) and its own, so a tag and each typedef of it name one member and two structs' members one macro call declares stay apart, a second one an error with a note at the first (spec 2.8).
