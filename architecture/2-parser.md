# 2. Parser

**Parser** (`src/lex/`, `src/parse/`): hand-written recursive descent (chibicc style) for the C of spec 7.1 plus Cove syntax, producing an AST, whose nodes hold what few of them have in records of their own (`Rare` in `src/parse/ast.h`: `NameDetails`, `TypeDetails`, `CallDetails`, `MemberDetails`, `ExprDetails`, `StmtDetails` and `DeclDetails`), made by the first write, a read of a node without one giving the defaults; a list that few nodes have anything in is a `RareList`, one pointer, made the same way. A literal's `Expr::text` is a view of the source; the `Ast` keeps a text that does not stand there (`Ast::keep_text`). It runs in two passes, because C cannot be parsed without knowing which names are types: pass 1 parses top-level declarations and records function bodies and each file-scope expression as token ranges.

## The lexer

Lexing comes first, for every module before the C headers are read (`generate_c`):

- `lex_module` fills `Module::tokens`, lexed from the end of the import section's last `;`, export lines included (`ImportSection::end`), records each preprocessor line's first and last line in `Module::directive_lines`, which [stage 6](6-c-headers.md) reads with the headers, and keeps what the lexer recorded beside them (`LexRecords`, `tokenize`'s and `Lexer`'s last parameter): every comment, with whether only blanks stand before it and after it on its lines (`Module::comments`, `Comment`, `skip_comment_or_continuation`);
- a `static_assert` checks that the lexer's `KEYWORDS` are exactly the `Keyword` entries of `WORDS`, the table of every keyword's, import line word's and attribute's explanation and of the clang builtins std calls, whose `well_formed` checks each text's form and that each entry but the shared ones and those of `NO_EXAMPLE` has an example, Cove code that `make test` runs unless `Word::runs` is false;
- it reports each token the supported C leaves out (`report_unsupported_tokens`, spec 7.1), also on a line the build skips, and then fails, so the build stops after lexing every module:
    - a word of `UNSUPPORTED_WORDS` not next to `::` (`atomic`, `bitint` and `complex` are keywords in place of C's `_Atomic`, `_BitInt` and `_Complex`, which are rejected words),
    - a preprocessor line other than the conditionals, `#error`, `#warning` and a `#pragma` but `push_macro` and `pop_macro` (`directive_error`, its messages for `#define`, `#undef`, `#include`, `#line` and `#embed`),
    - a number C23 6.4.4's grammar does not take (`integer_constant`, `floating_constant`, by `is_floating_constant`),
    - and a character constant, judged with its backslash-newlines joined, with a universal character name of too few digits (`short_universal_name`) or of several characters (`several_characters`, `one_character`, a `u8` one counted by its bytes, which also must not hold a universal character name beyond ASCII, `beyond_ascii`);
- the `Lexer` itself reports, with `error` and going on, a byte beyond ASCII or a universal character name outside a literal or comment (`Lexer::next`), a digraph (`lex_punct`), a backslash-newline outside a preprocessor line (`skip_trivia`, `lex_quoted`) and a `//` comment ending in `\`;
- `directive_name` takes the letters, digits and `_` after `#`, skipping comments, as C reads them as spaces.

A place, `Loc`, is a file and an offset; its line and column (`Loc::spot`) are looked up in the file's `line_starts`, which `make_source` fills from the text.

The lexer skips a first line starting with `#!` up to its newline (`Lexer::Lexer`, spec 2.1).

## Skipped lines and directives

`parse_module_declarations` parses the tokens. Between them, `drop_skipped_lines` (`parser.cpp`) removes from `Module::tokens`, as `CReader::decide_lines` ([stage 6](6-c-headers.md)) says, the conditional lines and the lines the build skips: a preprocessor line is kept when the lines after the one before it are, and any other token when the lines after the preprocessor line before it are; the removed tokens go to `Module::skipped_tokens`, each run of skipped lines to `Module::skipped`, and `directive_lines` then holds the kept lines, so no later stage meets a conditional or a skipped line (spec 2.4). `parse_directive` takes the kept `#error`, `#warning` and `#pragma` lines, and reports a `#pragma` outside a function body (spec 7.1).

## File-scope expressions, which pass 1 records

The expressions are an initializer (`Decl::has_init`), an array size, a bit-field width, an enumerator's value, the operand of `typeof`, `alignas` and `bitint`, and a `static_assert`'s operands (`Parser::parse_or_defer`, `Ast::deferred`, a closure that restores the parser's state at the expression, its scopes above file scope included); a parser that knows every module's type names (`Parser::_types_known`, a body's or pass 2's) parses them at once.

Pass 1 skips to the end `Parser::expression_end` finds from the tokens, with a stack of the brackets open:

- outside brackets the first `;`, closing bracket, `,` where the site ends at one, token that starts a later line and a declaration (`at_declaration_shape`), or, at a `;` or `,` site, token that starts an operand where one ends, which no expression goes on with (`starts_after_operand`: a name, constant or keyword other than a qualifier after a name, a constant other than a string literal, `true`, `false`, `nullptr`, `]`, `}` or a call's `)`);
- a closer of another kind than the innermost bracket's when it is the site's closer, else it is an error there, as a `;` inside parentheses or brackets is, so no declaration after it is skipped, and as a bracket still open at the end of the file is where it opens.

At such an end on a later line than the token before it, or the end of the file, pass 1 goes on quietly (`Parser::_missing_at`) and pass 2 reports the missing `;` there, as `expect_semicolon` did; a syntax error that stops a deferred parse stops the program after collection, as one in pass 1 stops it before: no module's bodies are parsed, resolved, checked or indexed.

Before pass 1, `bind_import_modules` ([stage 3](3-declaration-collection.md)) binds each import's qualifier, so pass 1 reads `m::NAME` as the C names and macros `m` exports. `parse_module_expressions` parses the recorded expressions once every module's declarations are collected, after asking again each answer the oracle gave pass 1 about a declaration's form (`Ast::pass_one_answers`, recorded by `Parser::note_answer` from `path_names_type` and `macro_answer`) and reporting one that changed (spec 2.3); then pass 2 parses the bodies.

## Declarations and types

`enum E :` starts a fixed type except in a member declaration with no `{` after it (`at_enum_body_after_base`, C23 6.7.3.3), `atomic(` takes a type, a declarator that must have a name, a member's included, reads `( name` as a parenthesized declarator without asking (`at_nested_declarator`), which `parse_declarator` reports as parentheses around a name (spec 7.1), and `( name ) {` reads the name as a type (`at_parenthesized_type`), as `force_type_name` does for `name name`.

`int128_t`, `uint128_t` and GCC's `__int128` are keywords and type specifiers of `BuiltinKind::Int128` and `UnsignedInt128` (spec 7.10). A return type list `(T1, T2) f(…)` is the base type `TypeKind::Results` (`Type::results`), parsed only at file scope and in impls and traits (spec 6.2). A declaration has at most one declarator, `DeclGroup::decl`: `Parser::parse_one_declarator` rejects a `,` after it (spec 7.3, `reject_declarator_list`, which also shows `b, e = f(…);` for `int b, e = f();` where `e` is declared), except at block scope before another element, where `Parser::parse_block_item` finishes a destructuring declaration, `StmtKind::Destructure` (`Stmt::elements`, null for `_`, a typed discard `T _` an element `is_typed_discard` tells; `Stmt::expr` is the call; spec 6.3). `compose T name;` in a struct body is an ordinary member group marked `DeclGroup::is_compose`.

## Parameters

Each parameter records the place of its declaration's first token (`Param::loc`, set in `Parser::parse_parameter_list`), from which cove check --extract copies its declaration; `self` and a named variadic parameter have none. `parse_parameter_list` reads a default after `=` into `Param::default_value`, an `Initializer` made at once and filled by the deferred parse (`parse_or_defer`), so the `self` a method gains later moves nothing the parse writes to (spec 7.15). `[[inline]]` before a block-scope declaration, or a destructuring declaration's first element, `_` included, moves to `Stmt::attrs` (`take_inline`, spec 7.5).

A parameter list ending in `...name` has a named variadic parameter, `TypeDetails::va_param`, of type `va_list` as written and never resolved (`Decl::has_va_param`), which the checker types as the target's `va_list`, clang's own `__builtin_va_list`, from the `CLANG_OWN` entry of the module's C file ([stage 6](6-c-headers.md)), adjusted as a parameter, when it starts the function's body (`Checker::va_list_type`), and a call's last argument `...e` forwards a `va_list` (`Expr::forwards_va`, spec 7.6).

## Attributes, lane counts and matrix sizes

`<n>` after the declaration specifiers, a number after `<` (`Parser::at_lane_count`), is a vector's lane count, `TypeDetails::lanes` (`Parser::parse_decl_specifiers`; `impl int32_t<4>` in `parse_impl_type`), and `<c,r>` a matrix's, the column count in `TypeDetails::columns` and the row count in `TypeDetails::lanes`, after any type name, whose element the checker judges (`matrix_type`, spec 7.17), and `Parser::parse_attribute` rejects `[[vector(n)]]` (spec 7.11), `[[exact]]` anywhere but before a parameter's type and `[[gnu::vector_size]]` anywhere but after a typedef's name (its `AttributePlace`, `Parameter` from `parse_decl_specifiers` for `DeclContext::Param` before any other specifier and `TypedefName` from `parse_declarator` when `DeclaratorName::typedef_name`, spec 7.11, 7.13), `[[gnu::mode]]`, `[[gnu::transparent_union]]` and `[[gnu::cleanup]]` (spec 7.1), and reports an attribute without a prefix that is neither Cove's (`is_cove_attribute`) nor C23's, the `CoveAttribute` and `Attribute` entries of `WORDS` (`src/lex/words.h`, `find_word`), by `Attribute::name`, canonical with `__name__` unwrapped in name and prefix (`canonical_attribute_name`), while `Attribute::spelling` keeps what the generated C prints and `Attribute::args` each argument, split by `comma_pieces`, which `macro_pieces` shares (spec 7.1).

A `[[cpu]]` among a file-scope or impl declaration's specifiers stands at `AttributePlace::Declaration`, anywhere else an error in `parse_attribute`; `Parser::read_cpu_sets`, called on each declaration group `parse_top_level_item` and `parse_impl_or_trait_function` parse, checks that the group is one function definition that is not generic or variadic and names every parameter, and that it has one `[[cpu]]`, and reads each string into `DeclDetails::cpu_sets`, its names sorted, known (`CPU_NAMES`), at least one and at most one level (spec 7.18).

## Impl and trait blocks

Impl and trait blocks are top-level groups (`GroupKind::Impl`, `GroupKind::Trait`); an impl's type written as a type name, starting with a keyword other than `struct`, or a name, `struct X` or `S<…>` followed by `*` (`impl unsigned long`, `impl const char *`, `impl struct tm *`), is `ImplDecl::type`, and such a head takes no `for` (`Parser::parse_impl_type`, spec 3.8). Pass 1 gives each method a generated first parameter `self` of type `Self *`, or `const Self *` for a method with `const` after its parameter list (`Decl::const_self`, which `Parser::apply_static` rejects on a static function, spec 3.1); pass 2 parses impl function bodies like other bodies.

## Type parameters and type arguments

- `<T, U>` after a file-scope function's name or a struct's tag is `Decl::type_params` or `TagDecl::type_params` (`Parser::parse_type_params`, `check_generic_declaration`, spec 8.1, 8.2), declared as type names in the parameter list, the body and the struct body;
- `<…>` after a type name, or after a name `TypeOracle::names_generic` gives as a generic function or a trait that no local hides (`Parser::at_generic_name`, which `at_generic_head` also asks, so `Matrix<float>::` puts `float` in `NameDetails::head_type_args`), is `NamePath::type_args` (`parse_type_args`), as is a bound's after its trait's name (`parse_type_params`);
- `parse_trait` reads a trait's type parameters into `TraitDecl::type_params`, type names in its block, without defaults but in `std::ops` (below), and `reject_outer_param_names` rejects a trait's or a generic impl's function's own type parameter named like one of theirs;
- and `close_angle` splits a `>>` that closes two lists (`Parser::_split_greater`, spec 8.3), also one that ends a default and its parameter list.

A struct's or function's type parameter after the first may have a default, `= type` (`TypeParam::default_type`, spec 8.2), after which every later one needs one, both orders checked in `parse_type_params`; `reject_type_defaults` rejects one on an impl's parameters (`parse_impl`) and on a trait's or trait impl's function's (`check_generic_declaration`). The traits of `std::ops` (`Parser::_is_std_ops`) alone have defaults, the first parameter's too, and may name `Self` in them (`parse_trait`, spec 8.2).

`impl<T>` is `ImplDecl::type_params`, type names in the whole impl and, through `Parser::parse_function_body`'s `impl`, in its bodies; the impl's struct may carry type arguments (`ImplDecl::target`'s `type_args`, `Parser::parse_impl_type`), and impl and trait functions may have type parameters of their own (`Parser::_impl`, spec 8.6, 8.7). A type parameter may have bounds, `T: ops::Ord + Show`, in `TypeParam::bounds` (spec 8.7), and a trait's `Self` is `TraitDecl::self_param`.

- `Stack<int>::f` keeps the struct's arguments in `NameDetails::head_type_args` (`Parser::at_generic_head`, which starts with the `<…>` and `::` that end a type-name or declaration start, `Parser::at_args_then_scope`), and `<` after `.name` or a qualified name that is not a generic function starts type arguments when the next token starts a type name and the matching `>` (`Parser::angle_list_end`) is followed by `(` (`Parser::at_call_type_args`);
- a name that nothing declares, by `TypeOracle::declares`, before a `<…>` that closes and starts with a type is a generic that is not imported (`Parser::unknown_generic_end`, in pass 2 only): a function when `(` follows, else a type, and `Name<Arg> name` starts a declaration too when nothing declares `Arg` and `name` either (`Parser::is_undeclared`), so that the error names what is missing;
- so does an undeclared name before a pointer declarator that no expression can be, `Ndoe *node = nodes;`, or whose name nothing declares either, `Ndoe *node;` (`Parser::at_pointer_declarator`, which takes none on a later line than the name, where a `;` is missing; for `name name` over two lines, `Parser::starts_statement` tells the same), and an unknown name after a qualifier or storage class, `const Ndoe *node` (`at_declaration_start`);
- a method's go in its Member expression's `Expr::name.type_args`.

## Operators and `defer`

`a ?? b` is `ExprKind::Coalesce`, parsed between `||` and `?:` (`Parser::parse_coalesce`); `?.` is a `.` member with `Expr::null_safe`, and the postfix expression from the first `?.` on is wrapped in `ExprKind::Chain` (`Parser::end_chain`); `x[a:b]` is an `Index` whose `Expr::op` is `:` and whose end is in `Expr::cond`, either bound null when left out (`parse_postfix_tail`, spec 7.14); `Expr::any_chain_value` marks the left of `??`, the operand of `&`, and a value thrown away (`Parser::throw_away`: an expression statement, a `for`'s third clause, a comma's left operand, the operand of `(void)`, and through parentheses and commas the operand that gives the value). Both are rejected outside function bodies (`Parser::_in_body`), and the lexer reads `?.` before a digit as `?` (spec 4.4). `defer` is parsed only as a block item (`Parser::parse_compound`, `parse_defer`), `StmtKind::Defer` with the deferred statement in `Stmt::body`; `reject_unsupported_keyword` rejects it elsewhere (spec 7.12).

## Nesting

`Parser::_depth` counts the levels of syntax tree around the cursor: a rule that recurses adds one for its own length (`Nested`), and a loop that builds a chain, whose tree is as deep as the chain is long (`a + b + c`, `p.a.b`, `**p`), one per link. `Parser::advance` is the one place that compares it with `NESTING_LIMIT` (spec 7.1), and stops the parse there. Every later stage recurses over the tree, so `generate_c` first raises the soft limit of the stack to 128 MB (`deepen_stack` in `src/main.cpp`), which the limit's depth fits in, in a sanitized build too, and sets the limit back before the C compiler and the program start.

## Calls

`parse_postfix_tail` reads a call's `.name = value` into `CallDetails::arg_names` (`ArgName`) through `parse_argument_name`, the value into `Expr::args` as any argument's, and only named arguments may follow one (spec 7.16); a macro call's arguments are as below. A call argument that starts a type name is `ExprKind::TypeArg`, for macros such as `va_arg` (spec 2.4), and an identifier directly before a string literal, or after one on the same line, is a `Name` piece of that literal, such as `PRId64`, which keeps its pieces in `Expr::args` (`parse_string`; `literal_text` gives its C text).

## Calls of function-like macros

A call of a function-like macro (`TypeOracle::function_macro`: the module's C file defines it, no Cove declaration names it; or, as `m::name`, the import `m` exports it and declares no `name`; the macro `c_meaning` ([stage 6](6-c-headers.md)) gives) is asked of libclang (`TypeOracle::macro_call`, [stage 6](6-c-headers.md)), as `NAME(…)` or `m::NAME(…)` (`Parser::macro_answer`), where a type may start (`Parser::at_macro_type`, from `at_type_name_start` and `at_declaration_start`), as `Parser::macro_call_text` writes it, the tokens to the matching `)` with a space where the source has one (`tokens_text`), with each argument's tokens (`comma_pieces`), whether it starts a type name, and which names are locals here (`local_is_type`), from which the oracle writes the names question ([stage 6](6-c-headers.md)); a call that names a type is `TypeKind::Macro` (`TypeDetails::macro_text`, the answer in `TypeDetails::macro_answer`, its name in `Type::name`) from `parse_explicit_type_specifier`, which also rejects one that names none where only a type may come, and an expression statement that is such a call, also a `for` loop's first clause, keeps the answer of what it declares in `StmtDetails::macro_answer` (`parse_expression_statement`). A call that heads a loop (`MacroAnswer::heads`) is parsed alone, up to its `)` (`parse_postfix_tail`'s `call_only`), so that nothing after it continues the expression; unless a `;` follows, it is the `init` of a `StmtKind::For` without `expr` and `inc`, marked `Stmt::heads_loop`, whose body is the next statement, by `parse_body` as for a `for`. `declare_call_names` declares those names, a typedef as a type, in a scope around the arguments that read them, and after the call those of its block (`Declared::scope`), or in the body of its loop those of the loop's head, also for a `TypeKind::Macro` type in a body. A type call directly followed by `;` that declares a name, `TAGDEF(foo);`, is a call statement (`at_declaration_start`).

The arguments of a call of a function-like macro are the C preprocessor's (spec 2.4): `Parser::macro_pieces` splits the tokens to the matching `)` at each `,` outside parentheses, brackets and braces counting for nothing, as `MacroPiece` token ranges, none for `F()` of a macro without parameters and one empty piece for any other `()`, and `parse_macro_arguments` (from `parse_postfix_tail`) marks the call `Expr::preprocessor_split` and parses each piece by its role, which `TypeOracle::macro_roles` gives, libclang's answer for a call with a marker per piece with tokens, and the name of a macro that a piece passes on (`passed_macro`), unless the piece count breaks C23's rule, when every piece is kept as written: an empty piece, or one C looks nothing up in (`MacroRole::Other`), is an `ExprKind::MacroTokens` argument, not parsed; a `Type` piece at an identifier a `TypeArg` of `parse_type_name(true)`; any other `parse_call_argument` (`parse_macro_argument`).

A name that is a type's starts a type argument (`parse_call_argument`), but a `Member` role makes it the member's name. A call of a `__builtin_` function splits its arguments as any call, and asks `TypeOracle::macro_roles` for the role of such a name alone (`piece_texts`), as `status` in `__builtin_offsetof(Box, status)`.

An argument Cove's grammar continues past a `,`, as a compound literal, spans several pieces (`Expr::macro_span`), and takes their role when they share one, else is a value with a warning. Each argument has `Expr::macro_role` and its text in `ExprDetails::macro_arg_text`, with one space where the source has one (`tokens_text`); `designator_head` (in `ast.h`) gives the name a `.`/`[]` chain starts with.

## Syntax errors that typing makes

These syntax errors, which typing makes, stop no body: each is reported where the next token is (`report_missing`, which remembers that token in `_missing_at`) and parsing goes on as if the missing token were there.

- A member name missing after `.`, `->` or `?.` gives a `Member` with an empty name at its operator, whose place `MemberDetails::op_loc` keeps;
- a name missing after `::` in a body, a `NamePath` whose last segment is empty (`parse_name_path`, whose tail `continue_name_path` holds, so the generic head `Stack<int>::` ends with an empty segment as `T::` does; `path_names_type` takes no path followed by `::` for a type);
- a named argument with no name or no `=` before `)` or `,`, an `ArgName` not `finished`, its name empty at the `.` when none is typed, kept with an empty `MacroTokens` value;
- a `;` missing before a token on a later line than the last one consumed (`previous_loc`), the statement ended there (`expect_semicolon`, at the ends of expression, declaration, jump, `do`-`while` and destructuring statements, quiet when that token's error was reported already);
- inside a call's arguments (`_open_calls`, which `parse_postfix_tail` counts), an operand missing before `)`, `,`, `]` or `;`, an empty `MacroTokens` (`parse_primary`), where every enclosing rule consumes that token or stops, so that parsing cannot loop;
- a call's `)` missing before `;`, the list ended there, quiet as for `;`;
- and the argument missing after a call's last `,` (spec 7.1), nothing put in its place.

These three (`report_unfinished`) give the text from the statement's first token to the missing one to `mark_unfinished` (`src/support/diag.cpp`), where later errors are counted but not printed, as what a check says of an unfinished call may be wrong only for what is missing.

After a missing name, a next token on a later line that could continue the expression, as `(`, `*` or `++`, gets a `;` before it (`end_line_at_missing`: `peek` gives `_line_end_token` at `_line_end`, which `advance` consumes without moving), unless a bracket that the innermost statement or declaration opened is still open (counted from `_statement_start`, which `StatementStart` sets for each and gives back after it), so that line parses as a statement of its own; a closing or separating token is left to what encloses the expression. A `;` missing between two tokens of one line still throws.

## GNU and K&R forms that Cove rejects

The parser reports the GNU and K&R forms the supported C leaves out where it first meets them (spec 7.1): a complex integer type and `auto` with a type (`parse_decl_specifiers`), a struct, union or enum defined in a type name or a parameter list (`parse_tag_specifier`), a K&R definition (`parse_init_declarator`), a statement expression and `&&label` (`parse_primary`, `parse_unary`), `a ?: b` (`parse_conditional`), a case range and a computed `goto` (`parse_case`, `parse_jump`), a range designator and `x: value` (`parse_designators`, `parse_initializer_list`) and `alignof` of a value (`parse_alignof`); `[*]` is parsed into `TypeDetails::star_loc`, which the checker reports.

## Doc statements

A doc statement, `[[doc(…)]];` at file scope (spec 2.8), is recognized by `Parser::at_c_doc`, `[[doc(` with `;` after its attribute specifiers, and read by `parse_c_doc` into `Ast::c_docs`, a `CDoc` with a `CDocEntry` per entry (a name, a tag with its keyword, or a member after `.`), its `optional` marker and its end; it is no `DeclGroup`, as no stage after collection reads it, and `parse_attribute` reports `doc` and `optional` anywhere else, so `[[doc(x)]] int y;` is the misplaced error.

## Places recorded for the editor

The parsers record the places editors read: `Import::list_open`, `list_close` and `end` (`parse_name_list`, `parse_import`), a call's `CallDetails::commas` and `CallDetails::close`, and a function type's `Type::commas` (`parse_parameter_list`). `Parser::finish` records where each expression begins and ends (`Expr::begin`, `end`), its parentheses belonging to the `Paren`. `written_operand` (`ast.cpp`) gives what an assignment, `++` or `--` stores into, which extract's `mark_pointers` reads ([stage 7](7-driver.md)).

For the editor index's `span` and `block` lines, the parser records the place after each declarator's last token (`Decl::signature_end`, before a body, `=`, `;` or `,`, from `previous_end_loc`) and the declaration's `;` or body's `}` (`Decl::end_loc`), a function type's `)` (`Type::end_loc`), an impl's and a trait's `}` (`ImplDecl::end_loc`, `TraitDecl::end_loc`), the place before a tag's, an impl's or a trait's `{` (`TagDecl::signature_end`, `ImplDecl::signature_end`, `TraitDecl::signature_end`) and after an enumerator's value or name (`Enumerator::end`); a compose member gets its `signature_end` and `end_loc` too.

`parse_decl_specifiers` records each keyword of a built-in type with the type its keywords make in `Module::type_words`, for the index's `number` lines ([stage 7](7-driver.md)), and `parse_attribute` each attribute's arguments in `Module::attribute_arguments`, for the unused imports.

## Token marks for `cove fmt`

For `cove fmt` ([stage 10](10-formatter.md)), the parser records what a token's spelling does not tell, one `TokenMark` per token of `Module::tokens` in `Module::token_marks`, which the constructor sizes:

- its `TokenRole` (`Parser::mark`), a `*` of a declarator (`Pointer`), a prefix operator (`Prefix`), the `)` of a cast or compound literal (`CastClose`), a `<` or `>` of type parameters, type arguments or a lane count (`Angle`), the `:` of a slice and the `,` of a matrix type (`Tight`), the `:` of `?:`, a bit-field or an enum's fixed type and the `(` of a parenthesized declarator or a return list (`Spaced`), the `{` of a compound statement or of a struct, enum, impl or trait body (`Block`), and the tokens the preprocessor reads as written, an attribute's arguments, a type macro call's and a macro argument whose role is `MacroRole::Other` (`Verbatim`, `mark_verbatim`);
- `item_start` on the first token of each statement, declaration, enumerator and item at file scope or in a body (`mark_item`, also after a case label in `parse_labeled_body`);
- and, for a body of `if`, `else`, `while`, `for` or `do` without braces, which `Parser::parse_body` parses, `body` on its first token (`BodyStart::Then`, `Do` or `Other`, or `Conditional` when a token of `Module::skipped_tokens`, a conditional line or a line the build skips, stands between the head and the body's last token, as braces would then close in one branch only) and a count in `braces_after` on its last.

The trial parse of a macro argument (`parses_as`) marks nothing.
