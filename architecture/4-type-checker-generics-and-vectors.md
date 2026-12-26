# 4. Type checker: generics, bounds, vectors and matrices

This page continues [the type checker](4-type-checker.md).

## Type parameters and instances

Generics (spec 8): a type parameter lowers to an opaque `SemKind::Param` type (`TypeTable::type_param`); semantic types are interned by structure (`TypeTable::make`, a hash set over the types themselves), so pointer identity is type identity, and `make` records each type's unqualified form, its nesting (`SemType::nesting`, which `nests_too_deep` reads) and whether it holds a C tag; `same_type` compares `SemType::plain`, the unqualified forms without `ext`, and one walk, `compatible_as`, answers every looser question by its `Rule`: C's compatibility (`compatible`), a trait's signature (`matches_trait_type`), one C type (`same_c_type`) and an `[[exact]]` parameter's (`matches_exactly`); a generic struct with its arguments lowers to the instance `TypeTable::instance_tag` makes, one `TagInfo` per generic and argument list, whose `sym` is the generic's and `type_args` its arguments, whose name `TagInfo::name()` spells on first use, with fields `TypeTable::instance_fields` substitutes (`TypeTable::substitute`, `bind_type_params`); a generic function's name has its declared type substituted (`Checker::generic_function_type`).

## Type arguments, inference and the needs of a copy

- `Checker::type_arguments` lowers and keeps the arguments in `NamePath::type_arg_types` (with `Param` types inside a generic), with the defaults of those left out (`fill_type_defaults`, as `generic_function_type` does for a function's own and its struct's arguments and `generic_call_type` for a member call's, whose `own_type_arguments` accepts the same range of counts), and rejects an unusable one (`unusable_type_argument`);
- a call that leaves out a function's own arguments has them inferred instead (spec 8.3, `src/sema/check_infer.cpp`): `generic_function_type`, for the callee, parentheses aside (`Checker::call_of`), of the call `call_type` puts in `Place::called_by`, `generic_call_type` and `bound_method_call_type` call `infer_type_args`, which checks the call's arguments, matches each one's type with its parameter's part by part (`match_type_args`), the constants that `decides_late` tells after the others, after each pass `decide_by_bounds`, shared with `impl_arguments`, which fills a parameter still open from a decided one's bound and the arguments its type implements the trait with, an unknown decided type giving its unknown, recording that parameter and the bound's trait in `InferredTypeArgs::via` for the fitting message and the argument that decided it, and `settle_type_args`, which takes the defaults, reports a clash, a parameter nothing decides, with the reason `undecided_by_bounds` reads from the bounds, or the reason the bound's question left in `ImplTable::cut_off`, such as a cut-off's, or an unusable type, and fills `NamePath::type_arg_types` as a written list does, so every later step sees an explicit call;
- each constant held to a type the other arguments chose is kept in `Checker::_fitting_constants` with the ending of its error, which `check_call_arguments` takes out and passes to `check_exact_argument` as `ExactNames::fix`;
- `check_type_defaults`, from `check_tag` and `check_group`, checks each default at its declaration as a usable argument and against its bounds;
- a generic body is checked once, `Checker::reject_type_parameter` rejecting an operation on a `T` and `check_type_parameter_conversion` a conversion between a `T` and another type;
- the body's needs of its arguments (`CopyNeed`: `note_assigned` from `assign_type` and `check_destructuring_assignment`, the pointer rule of `check_type_parameter_conversion`, `note_self_pointers` from `bound_method_call_type`, for each `Self *` or `const Self *` of the bound's method, `CopyNeed::trait`, which holds only where `bound_callee` finds an impl's function, and a conversion `shape_rule` answers Undecided for in `check_conversion`, `CopyNeed::value`, which `broken_need` asks `shape_rule` again with the copy's arguments put in, for spec 7.11's and 7.17's rules, and each `static_assert` of the body, `CopyNeed::assertion` from `check_group`, whose condition `broken_need` values with `constant_value` while `Place::copy_args` holds the copy's arguments, a `sizeof` having the value 0 for a type `has_size_zero` finds of size 0 and none for any other) are recorded per body in `Checker::_copy_needs`, by which `Checker::list_copies` judges each copy (`broken_need`, `modifiable`, `held_types`, `src/sema/check_copies.cpp`, spec 8.4) for `find_copies`;
- `copy_blocker` applies the copy rules to a generic (`check_generic_function`), a generic impl's functions included.

## The copies and instances of a program

`find_copies` (`src/sema/copies.cpp`) fills `Program::copies` once every body is checked, whatever errors came before: the copies of generic functions (`Copies::listed`), the instances of generic structs (`Copies::instances`) and what each call, operator and name calls in each copy (`Copies::callees`), which the [backend](5-backend.md) looks up.

- `UseWalk` walks each body once and collects its uses (`CopyUse`): its sites, which are the calls, operators and names whose callee a copy's type arguments or functions may decide, and the types C spells. It follows the printer, so what C does not spell is no use. It also reports a mocked C function in a static initializer (`is_mocked_c_function`, spec 7.9) and collects the outermost macro calls (`Copies::expansions`), which `cove check` prints.
- `CopyFinder::called` resolves a site with a copy's arguments put in: a bound's through `bound_callee`, any other through `copied_function`, which gives the function that hides a generic impl's (spec 8.6). A call of a generic with `inline` parameters makes the copy for the functions its arguments name (`passed_functions`, `PassedFunction`), and an `[[inline]]` call the always-inline copy. A site whose callee no type parameter decides is resolved once and kept under no copy (`CopyUse::concrete`).
- `check_root` walks the copies each such site leads to depth-first (`walk`, `enter`), each copy once, and reports the first too deep (spec 8.5) at the generic `endless_generic_of` names, given the chain of copies to it. When none is and one breaks a need, `report_nearest` walks them again breadth-first and reports the nearest (spec 8.4).
- Then the uses of ordinary code are listed, and those of each copy and instance they lead to, while there are more. Only a copy that led to no error is listed, and it gets its C name then, since the names of an endless generic can double with each copy.
- `InstanceList` registers an instance unless it nests too deep or reaches through its definition one that does (`endless_generic` over `followed_types`, each type once per walk; the types found to end are kept in `_ends`). What an instance's members measure, as `sizeof(G<Pair<T, T>> *)` in an array's length, is followed as their types are. `claim_names` and `CopyFinder::claim_name` claim the C names last (`Program::printed_names`), so two that mangle alike, `Box<int *>` and `Box<struct int_ptr>` with a C tag `int_ptr`, are an error.

`endless_generic_of` (`src/sema/types.cpp`) holds spec 8.5's naming rule for both: for each generic from its last copy on the chain, back over the chain, a stretch from an earlier copy of it recurs when repeating its steps from the last copy makes a new copy too deep before one already made, and, where the steps go through from type parameters, the written types they compose to (`TypeTable::substitute`) put a parameter strictly inside its own image through a cycle (`nests_ever_deeper`); the generic whose last copy is nearest the end is named, else the copy too deep's own.

## Functions of generic impls

Member lookup of an instance searches its own impls, then its generic's (`Checker::lookup_type_impls`, which takes any type with impls: a struct, an instance, a built-in or a pointer type), and records the receiver's type, an instance or a family's member, in `MemberLookup::owner` (`lookup_impl_member`, `lookup_unpromoted`); a call of a generic impl's method binds the arguments `impl_arguments` reads from it, then its own (`Checker::generic_call_type`, `bind_function_type_args`, M1 and M2 for a wrong count), and records the instance in `CallDetails::receiver_type`.

`impl_type` (`src/sema/impls.cpp`) is the type an impl's functions belong to and `Self` names, for the checker, name resolution's `qualifier_type` and the printer alike, `owner_instance` of its symbol with the impl's own parameters, `check_impls` runs `check_decided_parameters` on each impl, and `generic_call_type` and `generic_function_type` report a use whose type leaves an impl's parameter undecided (`report_undecided_parameter`), the latter storing the impl's full list in `NameDetails::head_type_arg_types`; `check_impls` requires a function of an impl on one instance or family member that hides a generic impl's, where that impl decides its parameters for the instance, to have its signature (`Checker::same_signature`, G5) and its own type parameters' defaults (`TypeParam::default_sem`).

## Impls on built-in and pointer types

Impls on built-in and pointer types (spec 3.8): `Checker::find_member`'s `called` member through `.` first looks for a method in the impls of each pointer level of the receiver, outermost first, recording the depth in `Expr::auto_derefs`, and a built-in target looks in its type's impls, falling back to a static function for the caller's hint, and where no impl in scope or out defines the member reports it as for a type without impls; `method_call_type`'s owner is then null.

## Bounds and trait conformance

Bounds (spec 8.7):

- a trait's `Self` lowers to the `Param` of `TraitDecl::self_param`, so conformance is `same_signature` with `Self` and the trait's parameters substituted (`bind_trait_params`, which a bound's method call and the index's `bound_methods` read too), plus `Checker::same_bounds` for a trait function's own parameters, each bound with its arguments, compared by `same_arguments` (T1);
- `Checker::lower_trait_arguments`, the first step of `check_types` after `open_enums`, lowers every impl head's and bound's list of trait arguments (`lower_trait_list`), the bound checks that lowering a type makes waiting in `_waiting_bounds` until every list is lowered;
- the arguments a type implements a trait with are `implemented_arguments`, a type parameter's bound's or `TraitFunctions::arguments` of its entry, or for std::ops' `Key` (`is_key_trait`) with neither, or with an entry whose impl's bounds fail (`applying_entry`), the type itself, its own key, which `satisfies` accepts with no impl to record, a generic impl's parameters bound by `impl_arguments`;
- `satisfies(table, types, type, trait, args)` decides a bound by them (`same_arguments`; `satisfies_intrinsically` for an operator trait, a generic trait impl's bounds checked for the arguments `impl_arguments` gives);
- `check_replaced_arguments` requires an own trait impl on an instance or family member to give the trait the generic impl's arguments (`replaced_trait`, which `hidden_function` reads too);
- `check_trait_conformance` lets an own trait impl leave out a function the replaced entry gives when `impl_applies`, the bound loop `satisfies` also runs, holds for the impl's type, and reports the functions that are missing before it checks those the impl defines, so that the fix that adds them (`offer_missing_functions`, whose `DeclarationWriter` writes the trait's text with the names the impl's file needs) follows the last of their errors;
- where a type has no impl of the trait, `report_missing_trait_impl` and `check_bounds` offer one (`offer_impl`), and an undeclared callee (`report_unknown`) and an unknown method (`Checker::report_member_lookup`) offer the function (`offer_function`): its `FunctionWriter` takes the parameters from the arguments' types, which are checked before such an error is reported, and the result from what the statement or expression around the call does with it, each as its declaration writes it where it has one (`declared_around` in `src/sema/extract.cpp`), else from its type (`type_text`);
- these four are free functions of `src/sema/impls.cpp`, beside `functions_of`, so the index asks the same rule (`impl_applies`, which its `member`, `static` and `alias` lines read);
- and `check_bounds` reports B2 where type arguments are given: `generic_function_type` and `generic_call_type` (`check_function_bounds`), `lower_named` for a generic struct once per name and not for `Self`, and `check_impls` once per impl head, where it also lowers the head's written type arguments, or a type-name head whole, which the resolver resolves too, so each instance they name is checked at its name, once, since `Self` and `Self::f` share those nodes.

`satisfies` records each trait impl a bound found in the set the checker passes, `Program::bound_impls` of the module being checked (`Checker::module_bound_impls`).

## Methods called on a bounded type parameter

`.m` on a bounded `T` is `MemberLookup::Outcome::Bound` (`Checker::bound_member`, B3, B5), called through `bound_method_call_type` (B4, B6), and recorded as a `Bound` `Callee` of the trait with the `T` in `Callee::receiver_type`; an operator trait's method there is an error unless `callable_on_bound` (`src/sema/impls.cpp`) allows it, as it does `Ord`'s `compare` alone, which holds two temporaries of the `T` (`hold_temporary`, levels `VALUE_TEMPORARY` and `ADDRESS_TEMPORARY`) and is an error outside a function body, as is `Key`'s `compare_key`, a three-way compare in a copy where the key is its own form, which also needs its form to satisfy `Ord`; `generic_call_type` and `own_type_arguments` serve method calls, `Tr::m(p)` and bound calls.

## Type parameters bounded by `ops::Float`

A type parameter with the bound std::ops' `Float` (`is_float_param`, `is_float_trait` beside `find_operator_trait`) is a real floating type, spec 8.4:

- `is_floating` answers yes for it, so `is_arithmetic`, `promoted`, `common_arithmetic` and `holds_integer` (as `float`) treat it as one;
- `satisfies_intrinsically(type, trait)` gives `Float` to unqualified `float`, `double` and such a `T`, which satisfies the operator traits too, and `collect_impl` rejects an impl of it;
- `reject_type_parameter` lets the operations of its table `FLOAT_OPERATIONS` through with an arithmetic, vector or matrix partner, which the conversion or the vector or matrix rule that follows judges, and `binary_type` sends only a `T` without the bound to `bounded_operator_type`;
- `convert_to_float_param` converts the operand beside such a `T` to it for binary operators and `?:` (`branches_type`), and `assign_type` a compound assignment's value alone, and `convert_to_item` gives a number literal that `float` holds (`adoptable_literal`, `adopt_literal`, `float_keeps_literal`) the type `T`, which `check_adopted_literal` judges as `float` for an `[[exact]]` parameter or a default;
- `lane_bytes` sizes a lane, such a `T` as `double`, for `valid_vector`, `vector_type`, `vector_attribute_type`, `lane_mask` and the printer, and `matrix_type` takes it as a matrix's element and rejects an element written as a typedef name;
- `vector_operator_type` and `matrix_operator_type` convert a scalar to the lane or element type, `vector_operator_type` rejects comparisons on `T<N>`, and `reject_vector_cast` a cast that keeps a vector's bytes where a side is `T` or `T<N>`.

## Operator traits

Operator traits (spec 8.8):

- the `OperatorTrait` table in `src/sema/impls.cpp` (`find_operator`, `find_operator_trait` recognises `std::ops`'s traits by module and name, `find_operator_functions` a type's entry of one, `find_as_str_functions` its entry of std::string's `AsStr`);
- `binary_type` sends an operator on a `T` to `bounded_operator_type` (O1, O2) and one with a struct operand, which `operator_struct` picks for it, to `struct_operator_type` (O3), which first asks `compared_struct` whether a comparison of string types compares `Str`s, making each other string operand its view by `view_as_str`, which makes the call `x.as_str()` (`made_expr`) with its `Callee` set to the `AsStr` impl's function, which `member_call_type` then calls without looking up the name, reporting at the value, naming the impl's module, an impl `impl_in_scope` does not find in scope, then converts the other operand to the struct by `convert_value`, and `record_operator` sets a `Method` `Callee` for a struct or a `Bound` one for a `T`, and how each operand is passed (`Expr::receiver`, `Expr::rhs_receiver`): by address when it is an lvalue qualified at most `const`, else copied.

## Vector types

Vector types (spec 7.11):

- `SemKind::Vector`, its lane type in `SemType::base` and its count in `SemType::lanes`, made by `TypeTable::vector` from a type's `<n>` (`Checker::lower_vector`, `vector_type` in `src/sema/types.cpp`, in impl heads `head_type` in `src/sema/lookup.cpp`) or a typedef's `[[gnu::vector_size(n)]]` (`vector_attribute_type`, applied in `decl_type` and, for an unused typedef, `check_group`) or from a header;
- `SemType::ext` marks a vector a header declares with `ext_vector_type`, which only the operand rules of `!`, `&&`, `||` and `?:` read (`EXT_LANES`) and `spelled` prints; C counts both kinds as one type, so `make` gives each type its `plain` form with no part marked, which `same_type`, `compatible_as` and `ImplTable::type_symbols` go by, and `TypeTable::type_argument` puts into every type argument;
- `binary_type` sends an operator with a vector operand to `vector_operator_type` (lane counts must agree; `==` and `!=` give `bool`, ordering comparisons the lane mask `TypeTable::lane_mask`);
- `find_member` reads a swizzle as a field (`swizzle_member`, `Expr::swizzle`, the fields kept by `TypeTable::keep_field`, which outlives the checker for the index) before impl methods;
- `assign_type` hands a write of several lanes to `swizzle_write`;
- `check_vector_list` spreads a vector item of a vector brace list (`Initializer::spread_type`);
- `hold_temporary` records each value read more than once in `ExprDetails::temporary_types` by `VectorTemporary` level and notes it as `??`'s are;
- `check_type_parameter_conversion` also rejects converting between vectors of different lane counts, also through pointers (`shape_rule`);
- `is_lvalue` counts a vector's lane as having no address, so a method on one gets a copy.

## Matrix types

Matrix types (spec 7.17):

- `SemKind::Matrix`, its column vector in `SemType::base` and its column count in `SemType::lanes`, made by `TypeTable::matrix` from a type's `<c,r>` (`matrix_type`, called where `vector_type` is);
- `binary_type` sends an operator with a matrix operand to `matrix_operator_type`, before the vector case, which gives the product, GLSL's row-vector product or the element-wise type, and `hold_matrix_operand` holds each operand read more than once, a scalar always with the element type;
- it marks a matrix times a matrix or vector `Expr::pairable` unless C wants a constant there, at file scope (`Place::statement` null) or in a `static`, `thread_local` or `constexpr` declaration;
- `operands_type` takes `-` and `+` and rejects the other unary and postfix operators and a condition, by its table, `lower_type` rejects `atomic` written on a matrix, `assign_type` rejects compound assignment, `index_type` a constant column past the last and gives a column its matrix's qualifiers, `check_conversion` any conversion but to the same type (`shape_rule`), also behind as many pointers and arrays as both types have, qualifiers aside, or behind more on either side, a pointer to a matrix to and from `void *` apart, and `check_record_cast` a cast, as for a struct;
- `frame_for` gives a matrix the frame of an array of its columns, `designated_type` walks `[c]` into it, and `check_initializer_list` sets `Initializer::columns`.
