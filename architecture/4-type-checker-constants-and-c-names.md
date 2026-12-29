# 4. Type checker: constants, macros and C names

This page continues [the type checker](4-type-checker.md).

## The value of a constant expression

- `check_constant.cpp` holds the evaluator of integer constant expressions, `constant_value`, Known, None, or why a constant has no value Cove can give, Undefined, Implementation or Unevaluated (`ConstantValue::State`, each with its message), unsigned arithmetic wrapping on the bits (`fit_bits`), over literals, `true` and `false`, character constants, enumerators (`enum_values` builds each enum's values once, in `_enum_values`; an `EnumeratorValue` holds the value every reader takes, Cove's or, where that is `exact`, libclang's, the one the C compiler computes, `in_c`, and the constant's type by C23 6.7.3.3, which `enumerator_value` and `enumerator_type` give; a C name's type is `c_value_type`, its `CName::type` viewed in the module that spells it, which the header reader sets for an enumeration constant by C23, [stage 6](6-c-headers.md)), `constexpr` objects (`object_value` keeps each one's value, by whether an array's length is computed, and `_constants_in_progress` cuts cycles), C names with a `CName::constant`, casts and the operators, in `WideInt` (`__int128`), an unsigned type's operands and results as its bits, an enum computing as its underlying type, `TagInfo::underlying` (the free `integer_type_of`, through `computing`; `fit_bits` gives an enum Cove cannot tell Unevaluated), but `!`, `&&` and `||` on the values as they are (`logical_constant`);
- `record_index` and `index_type`'s lane check read it too.

## The underlying type of an enum

Every enum outside a function body has its underlying type recorded before any module is checked (`check_types` opens the enums first, `Checker::open_enums`, then reads the traits' type arguments and checks the impls, whose lookups a value's check uses, then calls `decide_enums`, spec 7.4), and one in a body at its declaration (`check_tag`), where the locals its values name are typed. A header enum's was read with its declaration ([stage 6](6-c-headers.md)).

Each Cove enum definition with a body, of a module's `ast.all<TagDecl>()`, is open (`_open_enums`) until `TypeTable::tag_type` first makes its type, which calls the hook `TypeTable::decide_enum`; `open_enums` sets the hook to `Checker::decide_enum`, `decide_enums` lowers the tag of every open enum outside a body in module order, and `check_types` has it do so for those in bodies that no check reached, once every module is checked, and clears the hook.

- `decide_enum` takes the enum from the open ones first, so an enum whose type needs its own sees the silent unknown, then sets `underlying` to its fixed type as written, a built-in integer that is not bit-precise, or else to the type libclang gives an enum of values as wide: `enum_question` writes a typedef of an enum with its attributes (`attributes_text`) and one enumerator that needs as many bits, and a sign, as its values do (`value_of_width`), then a `_Generic` over pointers to each integer type from `bool` to `uint128_t` (`builtin_spelling`), whose value's type is the answer (`CReader::ask`, [stage 6](6-c-headers.md));
- the question holds no Cove tag, so it is asked without headers, once per width and attributes, unless a header's macro replaces a name in it (`needs_headers`, [stage 6](6-c-headers.md)).

The values come from `enum_values`, in order: `next_value` continues the one before, and `written_value` takes the value `constant_value` gives, else has `check_expr` check the expression and asks libclang for that one value, as the value of an enumerator, whether it is constant, and whether it is the program's (`EnumeratorValue::exact`): the same after `refused_names`, and accepted as a `constexpr` object's initializer, which C refuses on overflow. An exact one is the enumerator's value. So a later value, enum or macro question writes it as a number. A name of an enumerator C has not declared yet, which `built_value` notes in `_named_early` while the value is checked, blocks the question with that reason, also between two enums whose values name each other.

## Writing a checked expression as C

`written_constant` writes a checked expression as C, for this question, for a macro's use, and for an operator beside a macro (`MacroQuestion::standing`, below), through `written_form`, with the program's own parentheses and no others, as a macro's expansion shows them (`-SUM` is `-1 + 2`):

- an enumerator as its value cast to its type and a `constexpr` object as the value Cove knows, else as the constant the question declares for it once, with its initializer, a brace list too, and its lengths as written, as the list completes `[]` (`written_name`, `written_object`, `written_initializer`, `MacroQuestion::constants`);
- a C name as written, after the locals its expansion names, and so a macro argument C does not look up or that is not checked by its role (`kept_as_written`, shared with `question_argument`);
- a C call through `written_call`, whose callee may be a macro's call, as `ID(f)(x)`;
- a type through `written_type` and `add_value_tags`, its tags defined through pointers and arrays too, as `sizeof(*p)` needs;
- any other Cove name as a variable the question declares once, `extern T __cove_value_<n>;` (`MacroQuestion::objects`), whose address and size are the program's, or, under `sizeof`, as a stand-in `(*(__cove_value_<n> *)0)` of its type (`written_stand_in`, `declared_type`).

The question writes each type with the layout it has in the generated C:

- `written_declarator` writes a declaration by the source's `Type`, not only by its checked type: a C typedef by its name, as only the name has the alignment that its attributes give, and an array's length as a number or by `written_count`;
- `written_members` writes a Cove struct's members from its definition, with their attributes, `alignas`, bit widths, unnamed bit-fields and anonymous members, a generic's type parameters replaced; `Decl::sem`, set by `collect_fields`, is each member's checked type;
- what they cannot write so clears `MacroQuestion::exact`, and a question not `written_exactly` says so (`CQuestion::untold_lengths`), by which the header reader leaves the lengths of the answer's arrays untold (`UnitReader::_untold_lengths`);
- `MacroQuestion::told_exactly` also refuses an answer with an error before the probes, after which clang goes on with another layout, and one to a question that asks `__builtin_constant_p` (`NamePath::asks_constant`) and holds a stand-in, which has no initializer.

What C does not have as written (`own_form`: a swizzle, a sub-slice, `??`, `?.`, a call of a Cove function, which an index of a type of `std_subscripts` is too once checked, a conversion to a slice or `Str`, an operator trait's operator, `==` and `!=` on vectors, an operator on a matrix) is a stand-in of its checked type, and so is a member access of an operand whose type a type parameter decides, where only its type is needed, under a `sizeof` Cove reads (`MacroQuestion::unevaluated`) or with an operand that keeps it from being constant (`runtime_operand`).

A `standing` question (`Checker::as_c_reads`) is asked while the operator is being checked, so the expressions around it have no type yet. `standing_operand` decides what differs there:

- a local keeps its name, declared by `declare_expansion_local`, as the macro may declare that name anew;
- what is not checked yet, or has a type Cove cannot tell without a macro in it, is `__cove_any__`, a value of unknown type (`UNTOLD_VALUE`), about which clang reports nothing;
- a form C does not have as written is its stand-in, `(0, …)` where it is a value (`is_value`); around the operator it is the operand that holds the operator, alone;
- in a generic body, an operand of a known type with a type parameter in its parts, as `self.len` of a `Box<T>` or `sizeof(T)`, is its stand-in too (`names_param`), as C has no `self` to ask about, unless an operator beside it can take a macro in it apart (`holds_together`), as `self.len * SUM`, or it is an operator in an argument that a macro takes apart (`MacroQuestion::split`), which are written by their parts. So is every operand in a question about a copy (`Place::copy_args`), where each type is the copy's.

The question about a number beside a vector (`MacroQuestion::folds`, spec 7.11) needs what clang folds, which is more than C's constant expressions. So a `const` number it names, or an array of them, is declared with its initializer (`folded_value`), once (`MacroQuestion::objects`), a file's only where it stands before the use in the same file, as clang reads it. Any other `const` object, whose C is not what the source says, as a `Str`'s, blocks the question, and so does a stand-in for what clang may fold (`runtime_operand` with `folds`), as `sizeof(T)` or a `const` vector's lane. The C compiler then judges the operand.

Any other stand-in of such a form is noted in `MacroQuestion::unwritten`: none is constant to C either, but only C knows whether it evaluates it, so the note is the reason where libclang finds no constant. Such a reason, a type Cove cannot tell, or libclang's error is the `type` of a value without `in_c`, and the first one's gives `underlying`, after which `, so Cove cannot ask libclang …` follows for one Cove does not write, and `TypeTable::too_large_enum`'s type stands where clang warns that the values exceed every integer type.

## Where an enum's type is read

Every type `_decl_types`, `_enum_values` and an expression's `sem` hold was computed after the enums it reads were decided, so nothing is forgotten, and an error reported while an enum is decided uses final types. A tag starts an enum's `underlying` at the silent unknown (`TypeTable::make_tag`), so no enum's type is null and each test reads `is_integer`. `TypeTable::promoted` and `common_arithmetic` read the type too, the enum's unknown type for one Cove cannot tell, so `check_exact_branches` takes the `?:`'s own type; `check_tag` reports an enumerator its fixed type does not hold, and `add_cove_tags` declares a Cove enum with its underlying type in a libclang question.

## `?:` and `??`

`?:` and `??` are typed by C23 6.5.16 (`branches_type`, `pointer_branches_type`):

- an unknown branch's type,
- the usual arithmetic conversions,
- two compatible branches that are no pointers, unqualified, any other such pair an error,
- a string literal beside a `Str` an error in `??` and in `?:` a reported unknown that a `Str` target types again (`convert_to_item`), and else, at the statement's end, an error (`Place::waiting_conditionals`, `settle_conditionals`),
- a pointer beside a null pointer constant (`null_pointer_constant`, three-valued: a `nullptr_t` value, a macro by libclang's value question where it is used (`macro_value`, `MacroAnswer::null_pointer`), a macro call or a macro with expansion locals by `Expr::null_pointer`, a `NullAnswer` whose no cannot tell where the question wrote a stand-in for an operand that may be a constant, one `runtime_operand` does not rule out (`MacroQuestion::stand_ins`, `null_answer`), a constant 0 that `constant_value` evaluates, or one cast to `void *`; nullopt for an integer Cove gives no value without an operand that `runtime_operand` finds no integer constant expression may have, C23 6.6, a type Cove cannot tell beside a pointer),
- two pointers by C's compatibility of their pointees (the free `compatible`, C23 6.2.7, `Compatibility` ordered so the least wins),
- and an error for two incompatible pointers or a pointer beside anything else.

A value question's snippet (`value_question`) adds the line `__typeof__(nullptr) __cove_null__ = (text);`, which `read_answer` reads into `MacroAnswer::null_pointer`, and `macro_call_type` into `Expr::null_pointer`.

## `[[exact]]`, defaults and `inline` on parameters

`check_derived_exprs`, which also reaches the type arguments a name spells in an expression (`check_type_args`, from `generic_function_type` and `own_type_arguments`), reports `[[exact]]` on a parameter of anything but a function declared at file scope, in an impl or in a trait (`declares_function` from `check_group`), and `check_trait_function` an impl function whose `[[exact]]` parameters differ from the trait's.

It also calls `check_default` for each parameter, which reports a default outside the own layer of a function at file scope or in an inherent impl without `...` (`takes_defaults` from `check_group`), checks it with `Place::in_header` cleared, as a call prints its value and never the module's header, requires a constant (`passed_default`, which sets `Param::default_arg`: the literal itself, or an `IntLiteral` of `c_integer_text`'s value, of `src/sema/types.cpp`), one C gives no value (`constant_value`'s `Undefined` or `Implementation`) by `report_no_value`, whose message `fits_as_constant` gives too and says why, nothing more for one that holds a name nothing declares, which `report_names` reports (`holds_undeclared`, by `c_name_answer`, libclang's answer for a name with a `NameProblem::Unknown` finding, which `c_name_type` reads too), and judges any other by `check_exact_argument`, whose messages take their names from `ExactNames` (spec 7.15).

It also reports a parameter written `inline` (`Param::is_inline`, which the parser keeps from a parameter's specifiers with the token's place, `Param::inline_loc`, reporting `[[inline]]` before a parameter at `AttributePlace::Parameter`) anywhere but on such a function that is generic and outside a trait and a trait impl (`splits_copies` from `check_group`), and one there whose adjusted type (`param_type`) is not a pointer to a function (spec 8.1). `check_group` reports `alignas` on a function.

## Array lengths

`check_derived_exprs` also judges each array layer's length (`check_array_length`, spec 7.1):

- `[*]` (`TypeDetails::star_loc`) is an error,
- and so is a length whose operand `length_operand` finds no integer constant expression by C23 6.6's operand rules, each name by what resolution bound it to, but for a name C gives or a call of one, which `constant_answer` asks libclang about: `(use) ? 1 : 1` as the length of `__cove_constant__`'s array, constant or variable as the use is, and `__cove_integer__`, on a line after definitions that make each name whose value depends on its place an error (`refused_names`), with the question's locals declared again there, so that a `constexpr` one that reaches such a name has no value either, whose value `called_constant` gives `constant_value` for a call, each constant argument written as one by `written_constant` (`MacroQuestion::subject` set; `constant_answer` checks the use first) so that a C name stays itself and what is no constant is a stand-in, and each local the expansion names declared first, a `constexpr` one with its value (`declare_expansion_local`).

A third probe, `__cove_fixed__`, asks whether clang knows the value of a use that is no constant, as one that reads a `const` object. Then, and wherever the question cannot be asked or is not exactly the program's (`MacroQuestion::told_exactly`), `length_operand` sets `Type::computed_length`, and `declarator_text` prints the whole length as the `sizeof` of `computed_length_type`'s struct, which the C compiler computes, or rejects where it is not constant.

`called_constant`, through `asked_constant`, gives a value only where the question writes all it holds as the program has it (`MacroQuestion::told_exactly`); for an array's length (`Place::in_length`) it gives an object-like macro's value too. `length_operand` reports a macro whose expansion libclang finds to name what the question, asked exactly, does not declare.

## Member names and locals that a macro replaces

`check_written_member` notes every member name the module prints as written in `Module::written_names`, and reports one that a macro of the using module's C file replaces (`CMeaning::expands`):

- a called member that a function-like macro replaces, whatever its type, a C struct's too (a function-like member macro of a C struct is an Incomplete lookup in `lookup_unpromoted`, with no type);
- else one of a Cove struct, or of a type that is unknown itself, unless the field's definition was reported already (the defining module's `Types` scope gives the macro): from `find_member` and `designated_field` for a member that prints as written (`MemberLookup::prints_as_written`: a field or a member of a type whose members are unknown, never a method or an outcome that is already an error) and a field's composed path, on an unknown type, called or not (`find_member`) and any designator (`designated_type`), and from `check_designator`;
- a called local whose name a function-like macro replaces is reported in `call_type`, which then takes the call as the macro's, as the parser read it: its arguments are checked by their roles, and the call has the silent unknown type, with no argument checked against the local's parameters.

## The arguments of a macro call

A `preprocessor_split` call of a function-like macro, or a call with an argument whose role is no value, goes to `Checker::check_macro_call` (`check_macros.cpp`), after `call_type` checks only its value and type arguments: it counts the pieces, the sum of `macro_span`, by C23's rule against `CName::params` and `variadic` through `report_argument_count`, and asks no value question after a wrong count; then reports a `Type` argument that is no type, and walks a `Member` one with `check_designator` from the argument it names (`macro_argument_at`), a sub-slice `x[a:b]` in it an error, its pointer levels removed, each name a field as C declares it (`lookup_member`, a composed path an error naming it, spec 5.1), each `[]` an array, stopping at an unknown type or a type parameter.

## The type of a macro call

- A call of a function-like macro has the type libclang gives its value (`Checker::macro_call_type`, `src/sema/check_macros.cpp`), and a call that is its statement's whole expression asks a statement question, `void __cove_stmt__(void) { { call; } }`, whose type is not used;
    - its answer types what the call declares, `StmtDetails::declared` (`type_call_names`), which holds the one rule for an answer with an error or an argument of unknown type, written `__cove_any__` (`MacroQuestion::declaring`): it tells only a type that stands alone (`stands_alone`), and any other name gets the argument's reason or libclang's error. `call_type` checks the arguments that read a declared name last (`Expr::reads_declared`), after a first question that types it;
- every question's function has the parameter list `question_parameters` gives, `...` where the C function the checked body is printed into ends in `...`, so `va_start` reads as there, else `void`: a question writes each argument as it stands, a literal, a name nothing binds or one naming a C declaration, or a `MacroTokens` one or one its role leaves unchecked, as written, a type that holds no tag as C spells it (`holds_tag`), so `unsigned T` reads, another type as a stand-in typedef `__cove_arg_<n>`, a value as a stand-in lvalue of its Cove type, `(*(__cove_arg_<n> *)0)`, `n` the argument's index among the call's, each typedef written after the definitions (`MacroQuestion::stand_ins`), so that a type only an argument's stand-in gives is no reference of the expansion's, and one whose type is unknown or depends on a type parameter as `0`, with the reason (`question_argument`),
    - defines the Cove structs and unions the arguments hold by value or reach through their own pointers from their members (`add_value_tags`, `written_members`) and declares any other they reach, a Cove enum with its fixed type,
    - declares a struct, union or enum without a tag that a file-scope typedef declares, as itself or through pointers (`TagDecl::typedef_sym`, set by `collect_decl`), by the tag the generated C gives it, the typedef's C name (`c_tag_spelling`), with `typedef struct main__Pair main__Pair;` where C spells the type by the typedef (`TagInfo::c_spelling`, which `TypeTable::tag_for_definition` sets),
    - and defines any other without a tag wherever it is held, as `typedef struct { … } __cove_anonymous_<n>;`, a name only questions use;
    - an enum with its underlying type and one enumerator, and where Cove cannot tell that type none, recording the type in `MacroQuestion::blocking`, which then gives the call that type, as it gives `expansion_type`'s use, and keeps `check_c_name` from asking (`add_cove_tags`, `MacroQuestion`), asks `CReader::ask` ([stage 6](6-c-headers.md)) for `__typeof__((call))`, and keeps the answer in `ExprDetails::macro_answer`;
- the function around every question's probe is written by `MacroQuestion::in_function`, which writes the types the probe names and the stand-ins' typedefs before it, but a block's tags, those made of them and the stand-ins of their types (`needs_block_tag`, `MacroQuestion::block_declarations`) first in it, where they hide a header's of their names, then in it the stand-ins of the locals the expansion names, those in arguments kept as written too (`MacroQuestion::locals`, `declare_expansion_locals`; what a module declares, and any array of no length, as `extern`, since C defines none without a length), and a local that has none, as one whose type depends on `T`, is declared `__unavailable__`, so each use of it is an error and the answer has a value only where C does not read it;
- a value call it cannot type has an unknown type with the reason, C's problem for the call with stand-ins, an argument's own unknown type passed on, or a type parameter an argument's type depends on (`blocked_call_type`), except a call C reads as a statement but not as an expression, which two statement questions tell, `call;` valid and `(void)0, call;` not, so `do … while (0)` but not an expression that ends in `;`: it is an error where a value is needed and has type `void`, except as a whole argument of another function-like macro's call, which `call_type` marks while it checks it (`Place::macro_argument`), where the outer macro places it, so its type is one Cove cannot tell, with that reason.

A macro's name or call that C cannot type, where an aggregate is initialized, is judged by an initializer question, `T __cove_object__ = use;` (`initializer_answer`), from `check_initializer`, `fills_whole` and `cast_type`, which makes `(T)MACRO` a `CompoundLiteral` where C accepts it. `fills_whole` alone also asks about an expression of an array's type with a macro in it, for an array of integers other than `bool`, since C takes a string literal there and no other array: the question holds the expression as the program writes it (`written_constant`, `standing`), and where none can be asked, the expression counts as such a literal, since C refuses any other array there. A `TypeKind::Macro` type lowers to what `macro_type` tells: the parser's answer, `TypeDetails::macro_answer`, or that of a question of its own, which then takes its place; for a call that declares names in a body always a question of its own, in one `__cove_stmt__` block with the names, so that a tag it defines is one tag in both.

## Unknown types and their reasons

Every unknown type is one `SemType` per spelling and reason (`SemType::reason`, a clause after "Cove cannot tell …: "; `TypeTable::unknown(spelling)` names the C type Cove does not model, `untold(reason)` any other, `unknown()` the silent one an error that Cove or the C compiler reports leaves), and `SemType::scalar` marks a spelled one libclang reads as a scalar, which takes a brace list item without braces (`is_unseen`).

The producers that cannot tell give their reason:

- `c_name_type` for a C name (an object-like macro whose batch probe gave no type, typed where it is used by `macro_value`'s value question, or with libclang's error there; by `c_name_answer`, a name only the compiler knows or of which it cannot tell, and for a clang builtin (`CAnswer::Builtin`) used as a value that is neither the callee of `Place::called_by` (`call_of`) nor in a function-like macro's argument (`Place::macro_argument`, which a function's call in it clears), the error that it must be called, then the silent unknown; a builtin used as a type, which `lower_named` keeps from it and gives the silent unknown, as `report_names` reports it; `NamePath::left_to_c`, which `bind_c_name` sets, a reserved or `[[export]]` name; an object-like macro whose expansion names locals, parameters or Cove declarations at the use, which `note_expansion_locals` in the resolver records (`NameDetails::expansion_locals`, through the macros in effect there that the expansion reaches), is typed there by `expansion_type`, a value question whose function body first declares a stand-in of each local's Cove type (`declare_expansion_local`, `MacroQuestion::locals`), which also gives the use's `Expr::addressable` and `Expr::null_pointer`; the silent unknown for a name with a finding), as is a macro call that names a type, unless `parsed_macro_type` says that the parser's answer stands (`macro_type`), also for an unbound type name (`lower_named`);
- `type_call_names` for a name a macro call declares whose type the answer does not tell, and the resolver for one an argument reads that may be the declared one or the one outside;
- `macro_member` for a member macro C cannot type;
- `integer_literal_type` and `float_literal_type` for a literal whose type the implementation chooses or Cove does not model, a `bitint` literal getting its least width (`integer_literal_value` reads the `wb` suffix);
- a prefixed character constant has libclang's type for `<prefix>'\\0'`, asked once per prefix and module (`prefixed_character_type`, `_prefixed_types`), and its value from its one character (`prefixed_character`, `prefixed_constant`, sharing `next_character`, the escape and UTF-8 decoding, with `single_character`);
- `string_literal_type` passes on the unknown type of a piece that binds nothing;
- the enum reasons above.

`TypeTable::promoted` and `common_arithmetic` return an unknown operand as it is, as do `operands_type`, for every operator, and `function_result`, so a reason reaches its use, and `Checker::note_unknown` warns there, once, for a type with a reason that no warning gave yet (`SemType::reported`, `TypeTable::reported`, which `coalesce_type` returns after its warning, `find_member` for the member, through `MemberLookup::untold`, and `c_name_type` for a name `report_names` warns about), while `check_exact_argument` reports any type with a reason:

- `find_member` for `.`, `?.` and a method call, after `check_written_member`, which reports a macro that replaces the member with the reason in place of that warning and returns whether it reported;
- `coalesce_type` for `??`;
- `chain_type` for a chain's value where only a pointer may stand;
- `check_conversion` for a value converted to or from a structure or union;
- `check_exact_argument` gives the reason in its error, and `unusable_type_argument` in its own.

A string literal of unprefixed literals alone has C23's type, `char[]`; any other, with a `u`, `U` or `L` prefix or a name piece, has the type libclang gives its C text, asked the same way at the literal's line (`Checker::string_literal_type`, `value_question`, which `macro_call_type` shares), each name piece an object-like macro or a name nothing binds, with no error where a piece binds nothing (spec 2.4).

## Clashes between Cove and C declarations

After the bodies and the `[[inline]]` calls, `Checker::check_c_names` (`src/sema/check_c_names.cpp`) checks each non-generic symbol whose C name `Program::c_identifiers` holds (every name a C file declares, defines as a macro or tags, and the predefined macros, filled by `CReader::read`) against each module:

- where the module's generated C declares it (`prints`: its own module, the importers that include its header for an exported function or variable, by `add_imports` in `src/modules/module_graph.cpp`, those whose types header includes its module's, `Program::includes_types_of`, for a type, an enumerator or a types-header constant), a macro of the name (`c_meaning`) is the error of `macro_collision_message`, and a C declaration of it (`CMeaning::in_file`, `value`) asks libclang, after `#undef` of the name, about the declaration `standing_declaration` writes for Cove's (`c_declaration` with array lengths, after the Cove tags `add_cove_tags` declares, and after the `#undef` those without a tag it defines; none for a type `spellable` refuses);
- elsewhere a function or variable with external linkage asks the same where the C file declares the name as a function or variable with external linkage too (`CName::internal`, from `clang_getCursorLinkage`).

libclang's error is the clash, and so is a `static` C declaration, `CName::internal`, where the module prints an external symbol's; a compatible declaration of an `import c` header of the symbol's own module sets `Symbol::c_declared`, unless the symbol is a function whose prototype carries an attribute or `_Noreturn`, so `emit_declarations` leaves the header's declaration to C's.

## What a module's header can declare

What a header can declare is checked with the declarations: `report_repeated_tag` reports a function with a definition, or a variable its header declares, whose base type defines a tag, and `check_group` sets `Place::in_header` to a declaration its module's header prints (`header_declaration`) for its type's expressions and a reached `constexpr`'s initializer, where `note_static_use` reports a static no test file names; `note_static_use` and `header_declaration` leave out a constant its types header defines (`Symbol::is_types_header_constant`), which every file that reads its module's header has, so neither a header declaration nor a copy (`DeclDetails::static_name`) is blocked by it. A file-scope `constexpr` object is static from collection on (`collect_decl`), so `lookup_exported` reports `m::name` of one with C's reason.

## Unused imports

After type checking, when no error was reported and `--warn-unused-imports`, `[build] warn_unused_imports` (`Program::warn_unused_imports`) or `--index` asks, `find_unused_imports` (`src/sema/unused_imports.cpp`) judges each module import of a source-root module:

- an `ImportUses` per module, whose `export_lines` first marks the import line each export line names, and for a bare entry the list entry that binds it, marked by a walk of its arenas (`walk`) by what resolution and checking recorded, never by spelling: each segment looked up at file scope, a module, a type, a trait or a name of its own, also of an impl's head (`impl_head`), marks the `ImportBinding` that gave it (`NamePath::import_at`), its import, and its entry or the `*` of each of its imports (`binding`);
- an impl's function through `CallDetails::callee`, an operator's too, or the symbol a name is bound to, and a name bound by its C symbol (`NamePath::by_c_name`), mark each import whose module holds it or re-exports it (`brings`);
- a free trait impl a bound anywhere in the program found (`Program::bound_impls`: outside its trait's module, on a type its module does not declare) marks each import reaching its module (`needed_impls`, `free_impls`, `reaching`, which asks `Program::includes_types_of`);
- so does a Cove type a C tag binds by its C name, written, as an impl head or read by `view_in` (`Program::c_tag_owners`, `defines_c_tag`);
- a macro's expansion (`expansion`, at each `TypeKind::Macro` with `TypeDetails::macro_answer`, each function-like macro's call with `ExprDetails::macro_answer` and each name bound to an object-like macro) marks what its answer's `MacroAnswer::references`, or the macro's own `CName::references`, hold, then each macro it reaches through `CName::uses` in the `.c` (`c_meaning`), by `c_name_use`;
- a C name or tag (`c_name_use`, also for `struct X` with no symbol and an `impl struct X` head) marks what brings the record the use reads:
    - each import that gives the name and whose module's own C reads something of the same kind, beside an own header only the same macro, and the entries that list it (`exposed`);
    - for one the module does not see, `__` names included, also each import whose module reaches the module owning the header line that brought it (`reaching`), and those that give what the module sees in its place;
    - and when the C file does not declare it, as `__func__` or a member in `offsetof`, none;
- the module's own header lines mark each import reaching a module whose line they rely on (`relied_on`, `Context::relies`, [stage 6](6-c-headers.md));
- the C names of attribute arguments and of kept `#include`, `#embed`, `#line` and `#pragma` lines mark as C names and by `linked_c_names` (`c_text`, `attribute_words`, `directive_words`), and the words of the lines the build skips by their spelling (`word`, `Module::skipped_tokens`);
- and `ImportUses::last` marks, for a bare name bound to a C declaration whose spelling is the C name a Cove function or variable links by (`linked_c_names`: one not `static` nor generic, or an impl function), each import whose module reaches the defining module, since removing them would leave the definition unlinked.

Each unused import, else each unused entry or `*`, is an `UnusedImport`, `unused_import_message` and `unused_import_title` give its message and its fix's title, and `import_removal` what to delete to remove it, alone or with others of its list; the index writes them.
