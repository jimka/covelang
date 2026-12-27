# 6. C headers

**C headers** (`src/sema/c_*.cpp`): after the import pre-pass and the lexing, `CReader::read` reads the headers named by `import c` through libclang, with the C compiler's flags but those starting with `-g` (`HeaderReader`'s constructor), which change only debug information and so stay out of the cache key too.

Each file has one job, and `c_reader.h` holds what they share, the classes `HeaderReader` and `UnitReader` among it; the other stages see only `c_headers.h`:

| File | Job |
|---|---|
| `c_headers.cpp` | `CReader`, the interface; the text and the parse of each module's C file |
| `c_unit.cpp` | what the parse of one C file gives each header line: parts, visibility, reliance on other lines |
| `c_declarations.cpp` | declarations, types, tags and doc comments, from libclang's cursors to Cove's records |
| `c_macros.cpp` | macro definitions, their probes and which definition is in effect |
| `c_questions.cpp` | questions: their C, one reader per kind, the parse they share |
| `c_meaning.cpp` | what a C name means in a module, and which names it passes on |
| `c_lookups.cpp` | the files a parse looked up, by which a cached reading is still right or not |
| `c_cache.cpp` | the files of the cache, written and read |
| `c_target.cpp` | the target's triple and the limits of its number types |
| `libclang.h`, `libclang.cpp` | libclang's functions, found in the library at their first call |

cove is not linked with libclang: loading it, with the LLVM library it needs, took a quarter of the time and three quarters of the memory of a small check whose every answer the cache holds. `libclang.h` declares in `namespace cove` an object per function that cove calls, under the function's own name, so that a call reads as before; the first call of any loads the library file the Makefile names (`COVE_LIBCLANG`), and one that cannot be loaded ends cove with one error (`libclang_function`). A function missing in its list is an undefined symbol when cove is linked. Every source includes `libclang.h`, not libclang's own header.

## A module's C file

A module's C file is read as an in-memory C file, placed beside `cove_types.h` so quoted headers are found where the C compiler finds them: first a `#line` and an `#include` per line of `Program::c_headers(module.component)`, which `Module::c_file_lines` keeps: the headers of every module it imports, directly or not, then its own, each once, in the order its generated C includes them, so its headers may rely on its imports' (`headers_source`, `context_source`); the module's own preprocessor lines are no part of it, as they define no macro and include no file (spec 7.1).

Identical files are read once (`HeaderReader::context` gives the key: the headers, then the command-line lines), and every module has a C file, as Cove's `-D_DEFAULT_SOURCE` ([stage 7](7-driver.md)) puts a command-line line in each, so the modules without a header share one, or two under strict visibility, the source root's and the others'; each C file has a parse of its own, `Program::c_contexts` by key, which `Module::c_context` points to.

## Contexts and their parts

What one parse tells, and only that parse, is the state of a `UnitReader`: one reads a module's C file (`read_headers`), one a header read alone (`read_alone_keys`), one a question (`read_answer`). What all parses of a run share, the TagInfo of each tag by its key, the comments and lookups of each file and the caches, is `HeaderReader`'s.

One parse is a `Context` (`c_headers.h`): a list of parts (`CPart`), one per file its parse read (`make_parts`), each with what the file declares, a `CDeclarations`, and the lines that reach it (`CPart::reach`, `CReach`: hidden where strict visibility does not make the file visible); a `__` name belongs only to the line that first brought its file (`CPart::first`, `reach_of`). While a C file is parsed its parts are drafts (`_drafts`, `_names_of`); `seal` then writes each one's text (`part_text`) and moves it into `Program::c_parts` under the text's digest, unless another C file read the file alike, so every C file and every module holds the same records.

`Context::holders(key)` answers what each line has under a key, from the parts that have it (`Context::by_key`, filled by `Context::index`): of each kind, among the files the line reaches, the record C reads last (`CName::order`, the number of declarations of its name before it in the C file), and `replaced` only where none of them has a macro C reads. `CDeclarations::tags` are the tags with a name of their own as `TagInfo::name` spells them, each a `CTag` with the TagInfo that C file means, written as `ctag` lines.

A struct or union's children are read too, so a nested enum's constants count.

## The command line's macros and clang's own names

After the header lines come more (`ExtraEntry`): `COMMAND_LINE`, the macros of the lines the `-D` and `-U` flags amount to, and the names of the files a `-include` flag brings (`note_inclusion`) (`command_line_source`), which `HeaderReader`'s constructor writes at the top of every in-memory file in place of the flags (`_command_line`, `_command_lines`, which offset `note_inclusion`), with `CName::command_line`, which every module sees and `c_meaning` reads after the headers; then `CLANG_OWN`, the typedefs clang declares itself that the target has.

`CLANG_TYPEDEFS` lists clang 20's five and the names of its `.def` lists of SVE, PowerPC, RISC-V vector and WebAssembly types. `probe_text` ends with `typedef N __cove_clang_type_N;` per name, `read_probes` keeps each valid probe's type in `FileProbes::clang_typedefs`, and `read_macros` puts them in its part, the last `make_parts` makes. No module is given such a name (`CMeaning::visible`) but where it lists it.

## `c_meaning`: what a name or tag means in a module

`c_meaning(module, key)` is the one lookup of a module's C file, for a name or a tag, kept per module (`Module::c_meanings`): a `CMeaning` with the macro, the typedef, the value and the tag C has there after the headers, each a `CFound` with its record, the `CHeaderLine` whose header reaches it, whether that line hides it, whether the module's own headers hold it (`own`), whether a line that gives the module the name does (`given`), and whether the module sees that record (`seen`: `own`, or the module of an import that gives the name reads the same record and sees it itself), and `replaced`, what a line that gives the module the name defines and C no longer reads.

The holders are ranked: lines that give the module the name, its own first (`own_import`), then its own that hide it, the other lines, the other hidden names, then `COMMAND_LINE`, `CLANG_OWN` and the predefined macros, with no line. The first phase, `c_reading`, asks this C file alone; the second sets `seen` by a search over the imports (`sees`) that reads only first-phase answers, so import cycles have no order.

`expands`, `used` and `reads` say which kind C reads at a use, `visible` whether the module sees the name, `in_file` whether the C file has it. A macro that expands to its own name leaves C the declaration (`names_itself`), so it replaces nothing.

`Program::c_macros` holds every macro of every part, the command-line lines' too, and the built-in ones; `Program::predefined_macros` the built-in and predefined ones, which every translation unit sees, from the macros without a file (`read_declaration`), cached as `pmacro` lines. The macros of the headers' parts are those the headers leave defined, each by its definition in effect after the headers, which the module's `.c` and every header Cove prints for it read alike.

## Whether two modules read a name alike

`difference` compares two modules' records for `sees` and `passed_other`, its answer kept in `Module::c_differing` by the other module and the two records. `same_reading` settles constants, types and declarations.

Two macros read the same when no name reached (`names_through`) has another definition or declaration in the other C file, or is a macro in one of them only, which asks nothing; else `expanded` asks libclang, through the reader that `Context::program` leads to, for the expansion in each C file, a function-like macro's of a call with the arguments `_0`, `_1`, and different tokens (`c_tokens`) differ. `__LINE__`, whose value is only the place of the probe, stays as written. An expansion in the other C file that still names a macro only this one has does not compile there, so nothing differs.

Under equal texts a declaration named there that differs counts where `CName::references` has it, or, where the macro's type probe does not hold, as for a function-like one, is `PassedOther::untold`, which `sees` takes as the same and the warning words as what Cove cannot tell. `passed_other` compares what C reads at a use with what the import that gives the name reads there: the import of `m::name`, or for a bare name that no own header holds each that gives it.

## Which names a module sees and passes on

- Each file belongs to every header line whose header reaches it, counting every `#include` directive, guarded ones too (`attribute_files`, `_reaching_lines_of`, spec 2.4), walked over the parse's entries into files, not its files, so a header the preprocessor enters once per `#include`, as clang's `stddef.h` with its `__need_` macros, reaches through each entry only what that entry includes:
    - `include_graph` (`IncludeGraph`) lists the entries `clang_getInclusions` reports and the `#include` directives of the preprocessing record (`of_kind` of the unit's `top_level`, `visit_entry`, `Inclusion`), both in the order the preprocessor met them, and a directive opens the next entry when it names that entry's file from its place, else a guard skipped it and it names its file's first entry, and belongs to its file's first entry when it lies there (its place equals the one `clang_getLocation` gives for its file, line and column, which lies in the first entry, asked only for a file entered more than once), so a guarded header that re-enters itself while open keeps its later directives, else to the latest entry of its own file, each directive's file matched to the unit's by `clang_getFileUniqueID`, as the two may spell one file differently;
- in a module of the source root (`Module::in_source_root`), unless `[build] c_visibility` or `--c-visibility` is `transitive` (`Program::strict_c_visibility`), a line makes the file visible only through private files (`is_private`: a `bits` directory, a leading `_`, the header's own name; `make_parts`), and the other lines that reach it hold its names as hidden (`CReach::hidden`);
- names starting with `__` belong to the line whose `#include` first brought in their file (`clang_getInclusions`, `_lines_of`);
- what the lines of the module's own headers bring, also of an own header a module below includes too, are its own names (`owns`, `each_own_key`, spec 2.4), private to the module;
- `Module::c_exposed` holds the keys the module passes on (spec 2.2, 2.5), each with the headers it comes through: those of each own header an `export c` line names (`Import::passes_whole`), with the `__` names that line lists, and each bare export list entry no import line gives (`expose_own_names`), then what the import lines its export lines name pass on (`merge_reexported`), all of their module's, tags included, or the names a list gives, which names no tag, folded until nothing grows, so importers see those C names and `m::name` reaches them.

A key means what the C file of the module that uses it makes of it, so `c_exposed` holds no records. What a module sees is its own names, what its direct imports pass on (`gives`) and the command line's (`c_keys` lists them; spec 2.2). `Module::c_listed`, folded in the same loop by `add_listed`, holds the C names a module passes on through an export list, its own headers' names listed bare among them (`expose_own_names`), or by passing on whole a module that does.

Names starting with `__` are left out, unless one of the module's `import c` lines lists them (`import c "h" { __foo };`, `Import::names`, spec 2.4); a listed name that the module's C file does not declare, counting every entry of its context, what the headers of the modules below brought first, the `-D` flags' macros and clang's own typedefs, and the macros clang predefines for the target and flags, but those a `-U` flag removes (`Program::predefined_macros`, `read_declaration`; `read_exports`), stops the build (`check_listed`); for a name of `CLANG_TYPEDEFS`, the error says that clang does not declare it for the target.

A module's `ModuleTypeOracle`, in both passes, reads a name as a type when what `meaning` gives for it is a Cove type, or the C name its C file reads there names one (`CMeaning::used`, `CName::is_type`: a typedef, or a macro naming one, which hides a typedef; a function-like macro only before `(`), also one the module does not see, as its generated C includes that file. `NameMeaning::c_type` falls back the same way for an unqualified impl head.

Name resolution binds a name that no module or local declares to the declaration or macro a visible header gives it (`NamePath::c_decl`); a macro hides a declaration of its name, as a type name too, where `lower_named` gives a macro that does not name a type the unknown type. The header cache keeps `params` and `variadic` on each `macro` line; `m::name` reaches a declaration or macro m exports when m declares no `name`, and drops `m::`, so it prints as C spells it.

## Header lines that rely on other lines

- `Context::relies` gives each header line of a source-root module the other lines whose files the files it reaches rely on (`UnitReader::read_reliance`, after `read_macros`): a line's reach is every file its headers include, every `#include` counting (`_reaching_lines_of`), and a declaration that an entry of the reach holds (`IncludeGraph::entry_of`: its file's only entry, else its first where it lies there, else the last opened before it, by `clang_isBeforeInTranslationUnit` over `IncludeGraph::opened`) references (`visit_references`: each `DeclRefExpr` and `TypeRef`), or a macro an entry of the reach expands, `#if` and `#ifdef` included (`include_graph` places each expansion in its entry as it places directives, `IncludeGraph::expansions`, and `attribute_files` gives each entry the lines that reach it, `entry_lines`), with the definitions its `uses` reach (`macro_files`), whose file lies outside the reach is relied on through the line that first brought that file (`_lines_of`);
- unused imports keeps the pairs whose relied line is another module's.

For a guarded line (below), a conditional's test of another line's macro, and a reference of a declaration outside its reach with a key, wait in `read_reliance`'s result (`GuardedLines`); `rely_where_needed` adds them to `Context::relies` only where the line's header does not compile alone, or its alone reading lacks the reference's key, complete for a tag or typedef (`AloneRead::complete`: a type `clang_Type_getSizeOf` gives a size, void apart), or, for a test, a name or tag that the line has, hidden ones included, `__` names apart, complete for a tag the C file defines.

- `read_reliance` also returns every line, of any module, whose reach's entries test a macro that a file outside it defines on an `#if`, `#ifdef`, `#ifndef` or `#elif` line, continued or not (`on_conditional_line`, which reads the expansion's line in the file's text), as only a conditional can skip a declaration, which a header line brought (each definition's `macro_files` kept once, `macro_files_at`);
- each such line's header is read alone, after the command line's lines only, once a run per header (`read_alone`, `_alone`, `AloneRead`: two parses, `alone_unit`, the second with an `#ifdef` per macro the first found its files define, `defined_probes`, so the preprocessing record references the definition still in effect; its declarations' kinds and files, `declared_keys`, and its macros' shapes and tokens, with whether a file it reaches through private files declares them, `read_alone_keys`), and each key the line lacks and the C file has through another line goes into a part that this line alone reaches, with strict visibility only where a private file declares it (`give_alone_names`): as the record the C file holds, a macro only where its tokens are those of the one C reads (`UnitReader::_tokens`), else what the header has alone, in `replaced`, while its hidden names stay those of the files it reaches, which the warning that a header includes a name's file names;
- a header that does not compile alone gets libclang's first error (`report_header_errors`' `first`) as `Context::unreadable`, written as `cunreadable` lines, and `report_finding` then warns that Cove cannot tell for each name its module cannot see, when the line is the module's own (`own_import`, declared in `c_headers.h`).

The alone reading's files join `Context::files`.

## How the macros of headers are read

`read_macros` records every macro of a file as its headers leave it: it lists the file's macro definitions in the order libclang's preprocessing record holds them, takes every macro by its last definition (`probed_macros`), and parses the file again, without function bodies, with one batch after it (`probe_text`), per macro under `#ifdef` three probes for an object-like one, `static __auto_type __cove_macro_EOF = (EOF);`, `static __typeof__(&(EOF)) __cove_addr_EOF;` and `typedef EOF __cove_type_EOF;`, and under `#else` a gone probe, `static int __cove_gone_EOF;`, so a macro a later header removes is not recorded; a macro whose replacement list does not balance its brackets gets neither.

A macro with several definitions is also expanded in its last definition's form, the value probe or `__cove_call_F(,)`, with the preprocessing record on, and the definition in effect is the one that expansion references (`clang_getCursorReferenced`), else, as after a header's `#pragma pop_macro` that restores a definition libclang records no expansion of, the last one with `CName::shape_unknown` (`read_probes`). `place_macros` puts every definition in the part of its file: one with the tokens of the definition in effect (`MacroShape::tokens`, so spacing and comments do not tell two apart) in `macros`, with that definition's types and its own place, any other in `replaced`, where the part has no definition in effect.

- A macro whose first probe is a valid declaration gets the type of its parenthesized initializer, one whose address probe is valid is an lvalue C takes the address of, `CName::addressable` (spec 3.4 step 6), one whose typedef probe is valid names a type, `CName::names_type`, with the typedef's type (spec 2.4), and a valid first probe of integer type its value, `CName::constant`, from clang's constant evaluator (`probe_value`, `clang_Cursor_Evaluate`, spec 7.13), as `record` gives a header's enumeration constant its own (`enum_constant_value`) and its enum's type (`CName::enum_type`);
- every macro gets a `CName`, with `CName::function_like` from its tokens, of unknown type for a function-like macro or one that is neither;
- a function-like one gets `CName::parenthesized` when its replacement is empty or one parenthesized group, and `CName::params` and `CName::variadic`, and every macro `CName::uses`, the identifiers of its replacement list other than its parameters, `CName::pastes`, its `##` operators by their operands, and `CName::definition`, its text on one line, which the header cache keeps with the name's other fields (`name_fields`). `macro_shape` reads them from the definition's tokens, and whether the replacement list balances its brackets, once per definition (`MacroDefinition::shape`), and each file's text is kept while the parse is read (`FileTexts`, `text_of`).

An object-like macro's `CName::references` are the declarations outside the C file its value or type probe references (`read_probes`, `MacroProbes::references`), by key (`reference_key`: `struct tm` for a named tag, else the spelling), which the header cache writes after `uses` (`to_word`, which writes a key's space as `:`). `CDeclarations::replaced` holds what a header line gives and C no longer reads after the headers, a macro another header defines anew or undefines, so that the warning about another module's macro ([stage 3](3-declaration-collection.md)) has what the module sees.

## How a macro call uses its arguments

Every call's roles, how it uses each argument (`MacroRole`), are a question, `CReader::macro_roles` (`ask` with a `RoleProbe`, whose answer's `MacroAnswer::roles` the answers cache keeps), asked when a call needs it:

- after the marker structs (`marker_structs`), `role_probes` writes three functions on three lines that call the macro as a statement with the markers `__cove_arg_<i>__` undeclared, declared as values of `struct __cove_of_<i>` and as its typedefs, and three that initialize an object with the call, which decide a piece not looked up where all three statements have a syntax error (`MacroRole::perhaps`, for which `Parser::parses_as` tries the argument in a copy of the parser, whose nodes and type words it drops again, and keeps one that does not parse as `MacroRole::Other`), parsed with `-ferror-limit=0` and `-fno-spell-checking` (`ROLE_FLAGS`, which the probe parse passes too);
- `read_roles` reads libclang 20's diagnostics on those lines, by their presumed line and fixed texts: `unknown type name` a Type, `use of undeclared identifier`, `call to undeclared function` or, in the typedef view, `unexpected type name` a Value, `no member named '<marker>' in '…__cove_of_<k>'` a Member of argument `k`, none Other, and the callee itself undeclared Unknown for every piece.

## The expansion of a macro call

A macro call's expansion is a question too, `CReader::macro_uses`:

- it takes the call as the backend prints it, with the place of each name it asks about, its index after a raw newline and a control byte, which no C token holds, as a line mark starts (`expansion_leaf`, `LEAF_START`), and the names, and after `EXPANSION_MACROS`, which stringize what they are passed after expanding it, defines an alias of each name, `<prefix>name_<i>__`, as `<prefix>called__` and the name's call, the prefix the first of `__cove_`, `__cove__`, … that the call's expansion with every name spelled does not hold, asked again with the next where it does, so that nothing the call or a macro holds, as a string, is taken for a name of the question;
- each call, with the places spelled as the names (`spelled_leaves`) and once per name with only its alias kept, stands at a `#line` of the C file's line that holds the call's end, which `settled_text` gets by writing the call from its start as the C file does (`CWriter::line`), so `__LINE__`, which clang takes from a macro call's end, expands in each as in the C file, while `__FILE__`, a string that decides no use, stays the question's, `cove-question`, by which `read_answer` tells the question's errors apart, as `_Static_assert(0, "__cove_expansion <i> " __cove_x((<call>)));`, whose failure `read_answer` reads, `static assertion failed: `, `EXPANSION_TAG`, the call's index and the expansion, into `MacroAnswer::expansions`;
- `copy_uses` reads each name's copies: `Bare` for the alias (by `c_identifiers`), `Called` for each `<prefix>called__`, and `Untold` where libclang gives no expansion or where the expansion without the markers is not the real one, also beside `Bare` where the name and `(` follow the marker.

## Results and members the checker reads

The checker types such a name from `CName::type`, and warns about an ignored call of a function the header marks `[[nodiscard]]` or `warn_unused_result` (`CName::must_use`, spec 6.1).

A C struct member that an object-like macro of the module's C file replaces at the use, its headers', the compiler's or a `-D` flag's (POSIX `sa_handler`, `CMeaning::expands` in `lookup_unpromoted`), is the field C types at the use, `__typeof__((((struct stat *)0)->st_mtime))`, kept by `TypeTable::keep_field` (`macro_member`) with the macro's place as its `c_place` and `Field::is_macro` set, so the index records its use as a use of the macro, as C's tools do, targeting the `#define` and named by the macro's bare name, so hover and `cove query` show the macro's doc statement, or left to C, like a member of a struct whose members are unknown, where C gives it no type Cove models.

## Structs, unions and other tags

A tag has one TagInfo per definition (`tag_of`, `_tags` by USR and place):

- the first definition of a kind and name is the tag `TypeTable::c_tag` shares with Cove source, a later one a `distinct_c_tag`, one without a name of its own an `anonymous_c_tag`, named by its typedef, each with the members of its definition in `TagInfo::fields` and, for a union, whether clang keeps `transparent_union` on its definition (`TagInfo::transparent`, `MetTag::transparent`, `is_transparent_union`: libclang exposes the attribute only as an unexposed one, so its printing of the definition with `TerseOutput`, which spells each attribute by its canonical name, is read), and whether libclang gives the definition the size 0 (`TagInfo::size_zero`, which `Checker::has_size_zero` reads);
- a record clang declares itself, with a name of its own and no file, is made by `register_tag` from `CLANG_RECORDS` as an `anonymous_c_tag`, never shared and never among `_definitions`, named by the typedef clang declares for it where that typedef names it, `__NSConstantString` or AArch64's `__builtin_va_list`, else by its own name, x86-64's `struct __va_list_tag`, with `TagInfo::c_spelling` the array element's `typeof(**(__builtin_va_list *)0)`, which `spelled` prints wherever Cove writes the type in C (`convert` reads a pointer's, array's or function's parts from the written type, so their typedefs stay), the same whichever path reaches it and also for one read from the header cache;
- a tag that a question defines without a name, or inside a function, told by its place in the in-memory C file while a question is read, whatever `#line` calls its lines (`tag_of`), is that question's alone (`MetTag::question`, part of `tag_key`), as libclang gives such tags of two questions one USR and place; several tags without a name that one macro call makes, in a header too, also have one USR and place, so `MetTag::usr` ends in a digest of their members' names, kinds and sizes (`members_digest`); one with a name has its C spelling, `struct foo`, as `TagInfo::c_spelling`, by which it counts as a block's tag (`is_block_tag`) that later questions define in their function; one without a name has a `TagInfo::c_spelling` by which later questions define it from its fields (`is_unnamed`, `add_cove_tags`), and where the question holds Cove tags, whose sizes it may have wrong, its arrays' lengths are left to the C compiler (`UnitReader::_untold_lengths`);
- one the table lacks gets `TagInfo::type`, a type Cove cannot tell, which `tag_type` returns;
- a parse that only declares a tag gets one `declared_c_tag` per USR, `TagInfo::c_declared_only`, whose `c_definitions` lists every definition of its kind and name read (`_definitions`).

`c_tag_in(module, kind, name)` gives the TagInfo a module's C file means, which resolution binds to `struct X` (`check_c_tag`, `NamePath::c_tag`, read by `lower_tag`) and which `struct_reference_type`, the impl heads and the index look up first.

## Header enums

An enum's `underlying` is libclang's integer type, or `TypeTable::too_large_enum`'s cannot-tell type for one whose location is among those of the `-Wenum-too-large` warnings of the header parse (`_too_large`, filled by `report_header_errors`, which skips an error a warning makes in a system header, as the build hides it), which takes `-Wsystem-headers` and that warning in place of `-w`, with the flags that make warnings errors or hide them left out (`HeaderReader`'s constructor); the cache writes it as its `tag` line's too-large flag.

A header enum's underlying type is `clang_getEnumDeclIntegerType` of its definition, else its declaration, set in `tag_of` and kept on its `tag` line in the header cache; an enumeration constant has the enum's type when the enum is fixed (`enum_is_fixed`: a `:` token before its `{`) or libclang types the constant other than `int`, else `int` (C23 6.7.3.3, `UnitReader::record`), and a constant of an enum clang truncates has the enum's type and the value clang truncates it to.

## C types that map to Cove types

libclang's `CXType_Vector` and `CXType_ExtVector` map to `SemKind::Vector` when `valid_vector` accepts them (`convert_unqualified`), `CXType_Complex` to a complex kind by its element type, and a type libclang spells `_BitInt(N)` to its width; the cache's `type` lines carry the lane count and the width. libclang's `CXType_Int128` and `CXType_UInt128` map to the 128-bit built-in types (`BUILTIN_KINDS`).

## `assert`, places and doc comments

- `UnitReader::record` sets `CName::system` on each name a system header declares (`clang_Location_isInSystemHeader`), and, at the first macro `assert` it marks so, `Program::c_assert_file`, the file that defines `assert` in a parse of `#include <assert.h>` alone with the same flags (`HeaderReader::find_assert_file`), whose files join the file list of each section whose C file has a system `assert`, which keeps it as an `assert_file` line;
- the two tell the C implementation's `assert` from any other ([stage 4](4-type-checker.md)), and, for the editor index, `CName::first_line` and `last_line` from the declaration's extent (`clang_getCursorExtent`) and `CName::type_place`, the declaration of its type, a function's result or a typedef's underlying type, through pointers and arrays (`HeaderReader::type_place`, `clang_getTypeDeclaration`), a function's prototype in `CName::definition`, from the types libclang spells, with `@` for each parameter's name (`prototype_of`), as `collect_fields` gives each member `Field::c_type_place`, and each field an anonymous struct or union member gives that member's tag, and the doc comment of each declaration, member and tag (`CName::doc`, `CPlace::doc`: `documented`, by the rule of `doc_comment` in `src/support/source.cpp` over the comments of its file, which `comments_of` reads once a run from libclang's tokens, `clang_tokenize` over the whole file, with whether only blanks stand before and after each on its lines), read through `tag_of` (`Field::anonymous`, the index of its tag on the cache's member line);
- a tag that a question's macro call makes and its members have the place where the macro's replacement list writes them (`HeaderReader::declared_at`, by `clang_getSpellingLocation`), and one whose name is an argument or a `##` makes the name in the macro's definition, of the innermost call in the text of the question or the probe that holds it (`clang_getFileLocation`); every place of a tag, a member or a type goes through it, so none is in the in-memory C file, which no editor can open, and one that a `-D` flag's macro makes has none;
- `convert_unqualified` keeps a constant array's length (`clang_getArraySize`, `SemType::length`, `-` for none on a cache `type` line);
- the cache keeps them, each type place's file on a line of its own, and whether a member is a bit-field (`Field::bit_field`, `clang_Cursor_isBitField`; `Checker::collect_fields` sets it for a Cove struct) on its `fields` line.

## The header cache

`HeaderReader::_key` is the header cache's key (`flags_key`: the identity of libclang and cove (`reader_identity`), libclang's flags but the `-I` ones, and `C_INCLUDE_PATH`, whose directories hold system headers), empty when the cache is off; `ContextRecord::digest` digests that key, the context's key, each file of its section with its digest and what its lookups found (`ContextRecord::found`), empty for a context the cache does not keep (`ContextRecord::cached`), and the answers cache keeps each answer about that C file under it. `reader_identity`, the path, size and time of libclang's library file, which tell its version without loading it, and the build ID the linker wrote into cove's executable (the Makefile's `--build-id`), or the executable's digest where it has none, starts the key of every cache of libclang's answers.

What every parse of a run gave (`Program::c_contexts`, the C tags with their members, the places of both, `Program::c_macros`) is kept in a directory every cove process shares, `<cache home>/cove/c-headers/` (`cache_home`, `HeaderReader::_cache_dir`), else the generated C's directory, a section file per context at `cache_path` (the digest of the key and the context's key, `.section`):

- the digest of the rest, the key, the predefined macros (`pmacro`), `looks <count> <found digest>` with two lines per lookup, then the section (`context_section`): its files, its parts by digest with their lines, its tags in the order its parse met them, with their members, and what else is of that C file alone;
- and a part file per digest (`<digest>.part`): the key, a `key` line per tag its names name, by its key in `_tags` (`tag_key`), their types and the names in order (`read_entries` reads both files).

Each cache record has one list of its fields, a function that a `FieldWriter` writes by and a `FieldReader` reads by: `name_fields` of a `CName`, `tag_fields` of a `MetTag`, `member_fields` of its members and `answer_fields` of a `MacroAnswer`. `to_word` and `from_word` write and read a field that is no number.

A lookup (`Look`) is a directory and a name:

- `note_unit`, which every parse calls, notes each file the unit read (`note_contents`, which also adds the names its text tests with `__has_include` and `__has_include_next` to `_looks` as lookups from its directory, `tested_names`, and puts it into `_unknown_lookups` where its text, once the lines a `\` joins are joined (`unspliced`), does not tell what it looks up: a test that is not a plain one on an `#if` or `#elif` line after no macro call and no `*/`, `$`, `\`, control or non-ASCII byte before it, or one of the words `embed`, `__has_embed`, `dependency`, `include_alias` or the trigraph `??/`, anywhere) and each `#include` directive's name as a lookup of its including file, from that file's directory, into `_looks` (a `-include` flag's from `.`, under `""`);
- `flags_key` gives an empty key, which turns the cache off, when the flags, the `-D` lines included, spell a test or such a word or name a `--config` file, a VFS overlay, modules or MSVC's rules;
- `looks_of` gives a context's, its files' with `""`'s, a lookup from no directory per header line and `assert.h`'s with a system `assert`, and `found_digest` digests the paths that exist for each, in its directory and then in each `-I` directory of the flags (`include_dirs`) and each of `CPATH` and `C_INCLUDE_PATH` (`_include_dirs`), memoized in `_exists`.

- `read_exports` reads each new context from its section file (`load_context`) when the file is whole and under this key, `found_digest` of its lookups is the stored one, and every file the section lists, with the digest of the text libclang read (`clang_getFileContents`), still has that digest, or that of its `--unsaved` text (`file_digest`, the run's one table of digests, below), and the file of each part this run does not hold yet is whole, and otherwise parses it;
- `file_digest` (`src/support/source.cpp`) keeps each file's digest for the run by its path without a leading `./`, which libclang's names keep and the dependency files leave out (`digest_key`), and the first reading counts: the section check's, a parse's, which `note_contents` tells it of (`note_read`), or the build's ([stage 5](5-backend.md)). A file whose text in a parse differs from it joins `_unknown_lookups`, as a section would hold one text's names under the other's digest;
- the first section read gives the predefined macros when no parse did;
- `save_cache` writes the parts (`_unwritten`), then the section file, of each context this run parsed (`ContextRecord::parsed`) none of whose files is in `_unknown_lookups` (`ContextRecord::cached`);
- `write_cache_file` writes each cache file through `<file>.<pid>.tmp` and a rename, silently skipping one it cannot write, and `prune_cache`, after a run that wrote one, removes the oldest written `.section`, `.part`, `.answers`, `.names`, `.target` and `.tmp` files once they hold more than `CACHE_LIMIT` (1 GiB), down to `CACHE_KEEP`;
- the cache files are read by `Words` (`std::from_chars`), not `std::istream`.

`read_kept` and `keep` hold a text of another stage, `ModuleNames`' lists ([stage 3](3-declaration-collection.md)), in the same directory under a key of its own, after its digest.

## The lines of a cache file

- The cache's `typedef`, `value`, `macro` and `replaced` lines carry `must_use`, `function_like`, `names_type`, `parenthesized`, `params`, `variadic`, `system`, `kind` (`CKind`, the cursor's declaration kind, which `names_variable` and `is_lvalue` read), `addressable`, `command_line`, `shape_unknown`, `uses` (the identifiers of the replacement list, comma-separated, `-` for none), the pastes (each operand after its length), the constant and the enum type, then the name, its place and its doc comment's range (`-` for none), then a line with a macro's definition;
- a section starts with its files, then a `tag` line per `MetTag` of its `ContextRecord`: kind, whether defined, whether it has a name of its own, an enum's integer type, the too-large, transparent and size-0 flags, place, doc comment and USR, then lines with its name and file;
- types and members name a tag by its index there, and in a part, `ctag` lines too, by its `key` line;
- each context's parse records every tag it meets, in the order it first meets it, with the members and enum type it reads, also of a tag an earlier context built (`tag_of`, `_met`), and `register_tag` makes or finds its TagInfo by key (`tag_key`), so a section read back in module order registers its tags as its parse would;
- `crelies <line> <relied line>` lines give `Context::relies`, `cmacro` lines the macros of its C file that no part holds, and an `assert_file` line marks a context with a system `assert`, whose `<assert.h>` files its section lists;
- a `type` line ends with an unknown type's C spelling (`SemType::spelling`), or the reason of one Cove cannot tell, marked `2` in its scalar word.

## Questions to libclang: `CReader::ask`

After the headers, `CReader` keeps the `HeaderReader` (`CReader::State`) for questions. A question is a `CQuestion`: its kind, its C, the Cove tags that C declares, and what else its answer depends on, as clang's warnings. `question_digest`, by which the caches keep an answer, takes it apart by a structured binding, so a member it leaves out does not compile. `UnitReader::read_answer` reads the errors of every question (`read_errors`) and then what its kind asks:

| Kind | Asked by | Read by |
|---|---|---|
| `Check` | `name_question`, `check_c_names` | `read_errors` alone |
| `Value` | `value_question`, `Checker::constant_answer`, `enum_question` and others, by `probe_question` | `read_value` |
| `Statement` | `Checker::macro_call_type`, `Checker::macro_type` | `read_call` |
| `Names` | `ModuleTypeOracle::macro_call` | `read_call` |
| `FileScope` | `ModuleTypeOracle::macro_declares_at_file_scope` | `read_file_scope` |
| `Roles` | `macro_roles` | `read_roles` |
| `Expansions` | `macro_uses`, `expanded` | `read_expansions` |
| `Returns` | `returns` | `read_errors` alone |
| `Conditionals` | `decide_lines` | `read_file_scope` |

How a question is asked and read:

- `ask(module, question)` parses the module's C file, or for a question no header can influence a C file without headers (`needs_headers`, below) (`context_source`, then `c_prelude()`, which ends the preamble), a `#line 1 "cove-question"` and the question's C, once per digest of the context's key and the question, and per Cove tags, as two blocks' tags may have one C text (`_answers`), the last context's unit, and beside it that of the C file without headers (`_questions`), kept and reparsed for the next question of that context (`question_unit`), from a precompiled preamble of its headers that libclang builds on the first parse and keeps in memory, only of a main file it finds on disk, so `ask` puts an empty file at `_path`, in a directory it makes if it must, while it parses a question and reads the answer;
- `needs_headers` alone decides which of the two C files a question is asked of. It needs its module's when it holds a Cove tag, an `include`, a name that a C file of the program declares or defines as a macro (`Program::c_identifiers`, the command line's and the predefined macros among them) or a clang built-in whose type clang takes from a header's typedef (`typed_by_header`, from LLVM's `Builtins.inc`: `__builtin_fprintf` exists only after `FILE`), or asks for a module's conditionals, which a poisoned name or `__COUNTER__` decides too and the C compiler never sees. So does every question under a flag that brings a file into each C file (`-include`, `-imacros`). The C file without headers has a record of its own, `_headerless`, so an answer about `__builtin_clzll` or an enum's width is asked once and kept in one answers file for every module and program with the same flags;
- as the preamble names the files it read by their absolute paths without `.` parts, which libclang's messages and the places of what a question reads then spell, `ask` asks for one (`question_unit`'s `preamble`) only when the C file's parse names each of its files (`ContextRecord::files`) so, as it does a system or std header, and a C file whose headers a relative `-I` directory names, as a project's own, parses each question in full;
- `generate_c` frees both units before it writes the index (`CReader::free_parses`), whose lines are a cold check's peak of memory; the few names the index still asks about are parsed anew;
- the question index excludes the preamble's declarations, so a visit of the unit (`read_answer`) meets only what follows it;
- and reads `__cove_type__`,
    - the declarations of the block in `__cove_stmt__` or `__cove_names__`, at any depth, as `MacroAnswer::declares` (`read_declares`, `read_block`: each variable, function, typedef, enumerator and tag with a definition, its `CKind`, whether the block itself, a statement around the call's `;` or another inner one holds it, `Declared::scope`), and in a `__cove_names__` which statement of the expansion takes the one after the call, `MacroAnswer::heads`, by the statements around the empty one of the question's own `;`, the only one on a later line than the macro's name to `written_line` (`BlockNames::around`), typed in a `__cove_stmt__` only, whose `__cove_result__` it reads too,
    - for a question that is the call alone, `<call>;`, which `ModuleTypeOracle::macro_declares_at_file_scope` asks only where only a type may come, whether a variable or function of `cove-question` other than a probe is valid with no error on its line, so declared at file scope (`declares_at_file_scope`),
    - and the pointee of `__cove_value__`'s `__cove_result__`, whether its `__cove_address__`, `__typeof__(&(call)) *`, is valid, both read only with no error on their line, since libclang recovers from `("x" name)` with a type (`MacroAnswer::addressable`, copied to `Expr::addressable` by `macro_call_type`), with `__cove_object__`'s type as `MacroAnswer::value`, unless its line declares a second object,
    - `__cove_constant__`'s kind of array as `MacroAnswer::constant` and `__cove_integer__`'s value (`probe_value`) as `MacroAnswer::integer`, dropped for a use with effects that is no constant, with the first error in `cove-question`, or a fatal error in any file, after which clang reads no more, as `MacroAnswer::problem` (`read_answer`), with only the question's own lines among the error lines that void its value probes, the first note libclang attaches to that error as `MacroAnswer::note`,
    - and `MacroAnswer::references`, the keys of the declarations outside `cove-question` that the call in the probes `__cove_type__`, `__cove_stmt__` and `__cove_value__` references, from its first statement past the stand-ins (`call_start`), with those of the stand-ins it references apart in `stand_ins`, and, as `macro T`, the macros `cove-question`'s own text expands (`read_references`, for which `question_unit` keeps the detailed preprocessing record),
    - and `MacroAnswer::accesses`, how the expansion uses each stand-in, read from `__cove_stmt__` without an error and from a typed `__cove_result__` (`read_accesses`: the `*` over each cast to `__cove_arg_<n> *`, walked up through parentheses, implicit conversions, each `*` and each subscript of which it is the array, `stand_in_access`: a call's callee `c`, past a `*` or subscript `r`, `&`'s operand `a`, `++`, `--` and an assignment's left operand `w`, else `r`, the first of `w`, `c`, `a`, `r` for several uses, `?` for none), written as an `accesses` line,
    - and `MacroAnswer::effects`, whether the expansion may do more than give its value (`has_effects`: a call, an assignment, `++`, `--`, a volatile read, or `va_arg` or an atomic operation, for which libclang has no cursor kind and which the token the cursor starts at names, `is_unexposed_operation`, or a jump out of the expansion, a `return`, a `goto` to a label it does not hold or a computed `goto`, `add_labels`; not under `alignof`, nor under a `sizeof` libclang evaluates, which only one of a variable-length array is not, nor in a `_Generic`'s controlling expression, as a header's macro may hold them, the question's own address and null pointer probes left out, `probe_only`), as each object-like macro's value probe gives `CName::effects`, a word of the cache's `macro` lines;
- `returns(module, name, function)` asks whether `int __cove_returns__(void) { name(stand-ins); }` falls off its end, parsed with `WARNING_FLAGS` in place of `-w` (`CQuestion::warnings`, which `enum_question` also sets, whose `-Wenum-too-large` warning, `ENUM_TOO_LARGE` by its text, `read_answer` takes as its problem and `decide_enum` reads), by clang's warning `FALLS_OFF` at any severity (`MacroAnswer::falls_off`);
- while it converts, `tag_of` gives each of `CQuestion::tags` for its C tag spelling (`c_tag_spelling`), one of a block (`is_block_tag`) only for a tag the question's own C declares, as a header's may have its name.

`name_question` (spec 2.4) asks about a name no header declares:

- a function that uses it in `__typeof__(name) *` under `#if !defined(name) && __is_identifier(name)`, else, for a keyword `__has_builtin` is true for, an `#error` of `BUILTIN_NOT_CALLED`, so a macro and a keyword are known, a builtin answers clang's error for a builtin used without a call, and a library function no header declares, as `memcpy`, an undeclared call;
- `c_name_answer` reads no problem as `CAnswer::Known`, `BUILTIN_NOT_CALLED` as `Builtin`, which means `Known` everywhere but in the index, `UNPARSED_FLAGS` as `CannotTell`, and any other problem as `Unknown`, a library function with no declaration among them, whose answer's note, clang 20's `include the header <…>` (`INCLUDE_HEADER`), gives the header.

`ModuleTypeOracle::macro_call` (`src/sema/collect.cpp`) writes the names question of a call, which the parser asks before any type of Cove's is known:

- `typedef <call> __cove_type__;` at file scope, the type of a call that needs nothing of Cove's;
- then, in the file `cove-names`, whose errors are no problem of the call's, `__cove_names__`: stand-ins of the names that a block declares or C does not, an `int *`, which an argument may index or dereference, an `int` for one only the macro's own text names, or a typedef of `int`, then the call in a block per way to write it, each argument on a line of its own, whose names and uses `read_declares` joins;
- first with a value argument as its names and a value of unknown type, `((void)_Generic(n, default: 0), __cove_any__)`, and a type argument as `__typeof__` of its names and a struct's value, since clang drops a loop or a cast around an operand it cannot type with a stand-in, and the declarations and references in it, but keeps one of an incomplete struct type (`UNTOLD_VALUE`), then with the arguments as written, which a `##` or a designator may need;
- the spelling line of a reference, or of the declared name itself, tells its argument, which gives `Declared::args` (`argument_uses`): per argument `d` for the declared name, `o` for another, `?` for both and `-` for no use told;
- a last block, `typedef <call> __cove_type__;`, tells whether the call names a type over the stand-ins, which gives `MacroAnswer::type` as one Cove cannot tell, for `Checker::macro_type` to ask about.

## The answers cache

Answers go to an answers file per context, `<ContextRecord::digest>.answers` beside the sections (`encoded`, `decoded`, `answers_of`, which reads it on the context's first question, `save_answers`):

- per answer, by the digest of the context's key, its `ContextRecord::digest` and the question, its types, written by `write_type` with header tags by their index in the asking module's section (`ContextRecord::tags`) and Cove tags as `c<k>`, then its fields (`answer_fields`); the file gives each answer's digest and the size of its text before it;
- an answer with another tag, and one `CReader::name_question` asks after a header (`CQuestion::lasting`), which reads files the C file need not read, are kept for the run only, as are the answers about a context the cache does not keep, and `CReader::save` writes each file to which this run added an answer (`_grown_answers`), with the answers it read, and prunes the directory.

`HeaderReader::ask` adds the files such an answer's parse included, by its `#include` directives, as `clang_getInclusions` leaves out every file included after a precompiled preamble, to `Program::preprocessed_files`, which `--watch` watches (`write_watch_list`).

## Errors libclang reports

A libclang error with a location, an `#include` of a missing header included, stops the build at its `.cove` line; an `#error` of the module's own lines is libclang's too, reported by `CReader::decide_lines` (below). A libclang error with a location stops the build, reported at the `import c` line for a missing header.

## Conditionals: which lines a module keeps

`CReader::decide_lines` asks which lines the conditionals of a module keep, once the headers are read, when its own preprocessor lines hold a conditional (`is_conditional_directive`) or an `#error` (`is_decided`), so that `cove check` reports an `#error` that applies, and drops the others (`drop_skipped_lines`, [stage 2](2-parser.md)).

`conditionals_question` writes each of those lines at its column, followed by a marker, `extern int __cove_kept_<i>__;`, with the line's index in `Module::directive_lines`: the lines after it are kept exactly when `read_answer` finds the marker declared (`MacroAnswer::kept`), and the lines after a `#pragma` or `#warning`, which decide nothing and are left out, as those before it. The plain form of the question holds no line numbers, so an answer serves while the lines only move.

The placed form, asked when the plain answer has a problem, and in place of it when a line reaches the macro `__LINE__` (`names_through`), puts each directive on its own line of the file by empty lines, since clang ignores a `#line` among skipped lines, so each of libclang's errors (`MacroAnswer::errors`, which the cache leaves out) has its place in the file; it is never kept across runs.

Nor is an answer whose lines test for a file with `__has_include` or `__has_embed`, or may (`tested_names`): `HeaderReader::note_own_tests` tells, and adds the tests to the lookups under the key `_path`, or `_path` to `_unknown_lookups`, for the stamps of the names lists (`CReader::lookups`, `unknown_lookup_dirs`).

## `link` and `pkg`

`import c "h" link "a";` also names libraries to link, and `pkg "p"` pkg-config packages, whose compile flags go to libclang and every compile and whose link flags take a `link` library's place (spec 2.4).

## Unsaved headers and the files a parse read

Every parse, the context's, the macro probes' and the questions' with their reparse, passes libclang the unsaved texts of files that are no Cove source after its in-memory file (`HeaderReader::unsaved_c_files`), each named as an `-I` directory of the flags under which it lies spells it, the name libclang gives the saved file found there, else by its canonical path (`name_unsaved_headers`), so Cove reads an editor's unsaved header. Each context records the files its parse read (`Context::files`, as libclang names them, kept in its section of the header cache as `cfile` lines), which the index's `header` lines list.

## The target and its number types

`c_target` parses an empty unsaved file (`TARGET_FILE`) with the build's flags and reads the triple of `clang_getTranslationUnitTargetInfo`; flags libclang cannot parse give none, with a fixed problem. `number_limits` parses, by the same `ask_target`, C that declares a variable of each number type and a string of each floating type's limits (`number_probes`), and gives each type's size and limits as text for the index's `limits` lines. Every command that loads modules needs the target, and an index the limits, so `kept_for_target` keeps both in the header cache, under the question's C and `flags_key` of the flags; not an answer whose parse entered a file, as one a flag brings, or missed one, nor for a target libclang cannot parse for. `brings_file` asks by the same parse whether the flags bring a file into each C file, whatever their spelling (`-include`, `--imacros=`, `-Wp,-include,`), which `needs_headers` goes by.
