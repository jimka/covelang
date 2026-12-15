---
depends-on: [c-name-doc-statement, doc-cost-section]
---

# Cove's own documentation for std::libc's C names — Implementation Plan

## Overview

Hover, completion and the API reference show glibc's and clang's header comments for the C names that `std::libc` passes on, or nothing where a header has none. This plan writes Cove's own text for those names. Hover on `memcpy`, `printf`, `size_t`, `FILE`, `EDOM`, `INT_MAX`, `PRId64` or `struct tm` then shows it. The text lives in the twelve topic modules of `lib/std/libc/`. Each entry is a doc comment above a C23 attribute declaration, `[[doc(names)]];`, which plan `c-name-doc-statement` implements ([plans/c-name-doc-statement.md](c-name-doc-statement.md)). Each `Cost:` section follows plan `doc-cost-section` ([plans/doc-cost-section.md](doc-cost-section.md)).

First, `std::libc` stops importing the fourteen headers itself. It becomes twelve import lines and twelve `export std::libc::<topic>;` lines ([lib/std/libc.cove:23](../lib/std/libc.cove#L23) to [:52](../lib/std/libc.cove#L52)), so the text is written once, in the topics (user decision, 2026-12-15). Then the C23 clause numbers already cited in the repository are checked against N3220. Then each topic gets its entries, one topic per step. Last, a check in `tests/project/test_vscode.sh` makes `make test` fail on any in-scope name without Cove's text.

The work is mostly text: 1,009 names in 352 entries, and 19 struct members in 15 more. Budget:

- **Source code: about 445 lines.** 24 in `lib/std/libc.cove` (12 imports and 12 export lines replacing 28 lines). About 420 for the 367 `[[doc(…)]];` declarations: most fit on one line, and the long families, such as the `E…` groups and the `PRI` formats, wrap at 120 characters.
- **Clause fixes:** each wrong C23 citation that step 4 finds among those added since keyword-hover-docs' sweep, one line each; likely none.
- **Doc comments: about 4,200 lines**, by topic in the inventory table below.
- **Tests:** about 25 lines in `tests/project/test_vscode.sh`.

---

## Architecture Decisions

### The doc declaration

Each entry is a doc comment directly above an attribute declaration that names what it documents (user decision, 2026-12-15):

| Documents | Written |
| --- | --- |
| one name | `[[doc(memcpy)]];` |
| a family | `[[doc(sin, sinf, sinl)]];` |
| a tag | `[[doc(struct tm)]];` |
| a member | `[[doc(struct tm.tm_year)]];` |
| names that some targets lack | `[[doc(FP_FAST_FMA, FP_FAST_FMAF, FP_FAST_FMAL), optional]];` |

The optional marker is for a name C23 defines that the build's headers may not declare. glibc declares `FP_FAST_FMA` and `FP_FAST_FMAF` on AArch64 and not on x86-64, and `FP_FAST_FMAL` on neither. c-name-doc-statement spells it `, optional` inside the same brackets (its decision "Names a target lacks: `, optional`"). Only the `FP_FAST_FMA` family takes it.[^optional]

### What this plan relies on from c-name-doc-statement

[plans/c-name-doc-statement.md](c-name-doc-statement.md) provides the three things the inventory needs beyond the syntax. Step 1 checks that the implemented feature does each.[^requirements]

1. **A member of a struct named through a typedef.** `div_t`, `ldiv_t`, `lldiv_t` and `imaxdiv_t` are typedefs of structs without a tag, so their members are written `div_t.quot`. That plan's entry table makes `div_t.quot` an entry (decision "The statement: `[[doc(…)]];` at file scope").
2. **A family's labels.** In a family entry, a `Returns:` item is labelled with every member's return type, in the family's order, joined by commas: `` - `double`, `float`, `long double`: ``. That plan's layout check accepts such a label (decision "`--doc-format` checks the layouts the user decided").
3. **C23's parameter names.** `Parameters:` items use the names of C23's synopsis (`s1`, `s2`, `n` for `memcpy`), not the header's reserved spellings (`__dest`, `__src`, `__n`). That plan's layout check counts a C function's `Parameters:` and `Returns:` items and does not match their labels, so C23's names pass (same decision). Where a family's members differ, as `printf` and `vprintf` do, it requires each section that any member needs and counts nothing.

### Each name is documented once, in its home topic

A second documentation of a name in one program is an error (user decision, 2026-12-15). So the text for a name lives in exactly one topic, the one whose headers declare it. Five names reach several topics:

| Name | Topics passing it on | Home topic |
| --- | --- | --- |
| `size_t`, `NULL` | `io`, `stddef`, `stdlib`, `string`, `time` | `stddef` |
| `wchar_t` | `stddef`, `stdlib` | `stddef` |
| `INFINITY`, `NAN` | `limits` (`float.h`), `math` | `math` |

A program that imports `std::libc`, or `std::types`, holds every home topic, so hover shows the text. A program that imports `std::libc::io` alone does not hold `std::libc::stddef`, so hover on `size_t` there shows clang's header, which has no comment. That gap is recorded in the ssot file.[^shared]

### What the text says about the target

The text states what C23 promises, or POSIX for a POSIX name. A value, width or sign that C leaves to the implementation is never written as a number. Hover's code block above the text shows the header's own definition for the build. The text names the macro that gives such a fact instead.[^accuracy]

| Name | The text says | Never |
| --- | --- | --- |
| `size_t` | its width is the target's; `SIZE_WIDTH` gives it in bits | "64 bits" |
| `CHAR_MIN` | 0 where `char` is unsigned, else `SCHAR_MIN` | "-128" |
| `ENOENT` | what the code reports | its value, 2 |
| `RAND_MAX` | at least 32767, by C23; the C library decides the value | glibc's 2147483647 |

Behaviour C23 leaves to the C library gets "the C library decides". A `Cost:` section states only what C23 or glibc guarantees, or what is plainly true of the operation, such as O(n) in the bytes `memcpy` copies. Where C23 sets no bound it says "C23 sets no bound; the C library decides", as for `qsort`. `Cost:` stands on its own line, with its paragraph directly below, as doc-cost-section renders it (user decision, 2026-12-15). Documented C functions and function-like macros get a `Cost:` section, extending doc-cost-section's rule for `lib/std` functions to the C names std documents (user decision, 2026-12-15).

### Original text

Every sentence is written from the meaning of the C23 clause, or the POSIX page, in new words. Nothing is copied or closely paraphrased from cppreference (CC BY-SA), the Linux man-pages, glibc's manual or headers (LGPL, GFDL), the kernel's `errno.h` comments, or ISO C's text. Citing clause numbers is fine. Step 2 saves the header comments that each entry replaces, and each topic step compares its text with them.

### Families

A family is one entry for names whose text differs only by a type, a width or a conversion letter. The description names the other members: "`sinf` and `sinl` do the same for `float` and `long double`." The `E…` codes are a family by subject. Each such entry describes the group, then gives each code a paragraph that starts with its name. A paragraph, not a list item, keeps the comment inside the API reference's Markdown rules, which allow a list only in `Parameters:` and `Returns:`.

### Layouts and references

- Functions and function-like macros use the function layout of [docs/conventions.md](../docs/conventions.md#a-functions-doc-comment): description, `Parameters:`, `Returns:`, `Cost:`, notes, then `See:` with the C23 clause.
- Types, object-like macros, tags and members use prose ending in `See:`.
- A C23 name cites the most specific clause that N3220 gives for it: `See: C23 7.26.2.1.` N3220 is the public draft of C23 on open-std.org (`https://www.open-std.org/jtc1/sc22/wg14/www/docs/n3220.pdf`). The implementer checks every number against it (user decision, 2026-12-15). Cite the number only, never its text.
- A POSIX name cites `See: POSIX.1-2024, errno.h.` A code POSIX lacks cites `See: Linux's asm-generic/errno.h.`
- WRITING.md's six rules apply to every sentence.

### std::libc passes on its topics

`lib/std/libc.cove` holds `import std::libc::<topic>;` and `export std::libc::<topic>;` for the twelve topics, in the topics table's order, and no `import c` line. This reverses the decision of 2026-11-18 that neither imports the other (user decision, 2026-12-15). The topics still import nothing.[^reexport]

The precedent is [lib/std/types.cove:21](../lib/std/types.cove#L21), which passes on its three submodules whole in the same way.

The cold header read of `import std::libc` grows, since it now reads each topic's headers too. The user accepted that (2026-12-15); step 3 measures it, and the docs get the new figure.

### The coverage check fails on any undocumented name

`make test` fails, naming each in-scope name that has no Cove text. It does so on a newer glibc too, where new names such as the `sinpi` family appear (user decision, 2026-12-15).

### Existing C23 citations are checked too

Every C23 clause number the repository cites is checked against N3220, and each wrong one is fixed (user decision, 2026-12-15). Step 10 of plan keyword-hover-docs does that for the whole repository and lands first, so this plan checks only the citations added since, and its topics' own. If keyword-hover-docs was not implemented first, step 4 does the whole sweep: 68 distinct numbers in about 280 places, counted on 2026-12-15. A fix in a diagnostic's text in `src/` updates the tests that expect that text.

---

## Inventory

The names are the `export` lines that `cove check --index` writes for each topic's file when a file imports that topic. In scope is every name that does not start with `_`, plus C23's `_Exit`, `_IOFBF`, `_IOLBF`, `_IONBF` and `_PRINTF_NAN_LEN_MAX`. The tags `struct tm` and `struct timespec` are added, and so are their members and those of the `div_t` types, 19 in all. The out-of-scope `_` names are glibc's internals, such as `_IO_EOF_SEEN`, `_ISalpha`, `_Float32` and the header guards, and on AArch64 the `_ZGV…` vector functions.[^inventory]

| Topic | Names | Entries | Doc lines, about | Step |
| --- | --- | --- | --- | --- |
| `assert` | 2 | 2 | 30 | 5 |
| `varargs` | 5 | 5 | 60 | 5 |
| `stddef` | 8 | 8 | 60 | 5 |
| `ctype` | 14 | 14 | 170 | 6 |
| `errno` | 135 | 10 | 230 | 7 |
| `time` | 20, and 11 members | 18, and 11 | 250 | 8 |
| `string` | 25 | 25 | 360 | 9 |
| `stdlib` | 49, and 6 members | 34, and 2 | 470 | 10 |
| `io` | 63 | 48 | 620 | 11 |
| `limits` | 76 | 32 | 230 | 12 |
| `stdint` | 325, and 2 members | 48, and 2 | 380 | 13 |
| `math` | 287 | 108 | 1,350 | 14, 15 |
| **Total** | **1,009, and 19 members** | **352, and 15** | **4,200** | |

Each entry below is one `[[doc(…)]];` declaration. Braces list a family's names; `{X}` stands for the members the row spells out.

### assert, varargs, stddef (step 5)

- `assert`: `assert`; `static_assert`. C23 7.2.
- `varargs`: `va_list`; `va_start`; `va_arg`; `va_end`; `va_copy`. C23 7.16.
- `stddef`: `size_t`; `ptrdiff_t`; `max_align_t`; `nullptr_t`; `wchar_t`; `NULL`; `offsetof`; `unreachable`. C23 7.21.

### ctype (step 6)

Each of the 14 is its own entry, since each class has its own meaning: `isalnum`, `isalpha`, `isblank`, `iscntrl`, `isdigit`, `isgraph`, `islower`, `isprint`, `ispunct`, `isspace`, `isupper`, `isxdigit`, `tolower`, `toupper`. glibc declares the twelve classes as macros, so each takes the function layout of a function-like macro. Each says that the argument is an `unsigned char` value or `EOF`. C23 7.4.

### errno (step 7)

`errno` is one entry. The 134 codes are nine family entries:

| Entry | Codes | Count |
| --- | --- | --- |
| C23's codes | `EDOM`, `ERANGE`, `EILSEQ` | 3 |
| Files, paths and file systems | `EACCES`, `EBADF`, `EBUSY`, `EDQUOT`, `EEXIST`, `EFBIG`, `EISDIR`, `ELOOP`, `EMFILE`, `EMLINK`, `ENAMETOOLONG`, `ENFILE`, `ENODEV`, `ENOENT`, `ENOSPC`, `ENOTBLK`, `ENOTDIR`, `ENOTEMPTY`, `ENXIO`, `EOVERFLOW`, `EROFS`, `ESPIPE`, `ESTALE`, `ETXTBSY`, `EXDEV` | 25 |
| Processes, calls and resources | `E2BIG`, `EAGAIN`, `ECANCELED`, `ECHILD`, `EFAULT`, `EINTR`, `EINVAL`, `EIO`, `ENOEXEC`, `ENOMEM`, `ENOSYS`, `ENOTSUP`, `ENOTTY`, `EOPNOTSUPP`, `EPERM`, `EPIPE`, `ERESTART`, `ESRCH`, `EWOULDBLOCK` | 19 |
| Locks and robust mutexes | `EDEADLK`, `EDEADLOCK`, `ENOLCK`, `EOWNERDEAD`, `ENOTRECOVERABLE` | 5 |
| Messages and STREAMS | `EBADMSG`, `EIDRM`, `EMULTIHOP`, `ENODATA`, `ENOLINK`, `ENOMSG`, `ENOSR`, `ENOSTR`, `EPROTO`, `ESTRPIPE`, `ETIME` | 11 |
| Sockets and networks | `EADDRINUSE`, `EADDRNOTAVAIL`, `EAFNOSUPPORT`, `EALREADY`, `ECONNABORTED`, `ECONNREFUSED`, `ECONNRESET`, `EDESTADDRREQ`, `EHOSTDOWN`, `EHOSTUNREACH`, `EINPROGRESS`, `EISCONN`, `EMSGSIZE`, `ENETDOWN`, `ENETRESET`, `ENETUNREACH`, `ENOBUFS`, `ENOPROTOOPT`, `ENOTCONN`, `ENOTSOCK`, `EPFNOSUPPORT`, `EPROTONOSUPPORT`, `EPROTOTYPE`, `ESHUTDOWN`, `ESOCKTNOSUPPORT`, `ETIMEDOUT`, `ETOOMANYREFS` | 27 |
| Linux: keys, media and devices | `EHWPOISON`, `EISNAM`, `EKEYEXPIRED`, `EKEYREJECTED`, `EKEYREVOKED`, `EMEDIUMTYPE`, `ENAVAIL`, `ENOKEY`, `ENOMEDIUM`, `ENOTNAM`, `EREMOTEIO`, `ERFKILL`, `EUCLEAN` | 13 |
| Linux: shared libraries | `ELIBACC`, `ELIBBAD`, `ELIBEXEC`, `ELIBMAX`, `ELIBSCN` | 5 |
| Linux: other codes | `EADV`, `EBADE`, `EBADFD`, `EBADR`, `EBADRQC`, `EBADSLT`, `EBFONT`, `ECHRNG`, `ECOMM`, `EDOTDOT`, `EL2HLT`, `EL2NSYNC`, `EL3HLT`, `EL3RST`, `ELNRNG`, `ENOANO`, `ENOCSI`, `ENONET`, `ENOPKG`, `ENOTUNIQ`, `EREMCHG`, `EREMOTE`, `ESRMNT`, `EUNATCH`, `EUSERS`, `EXFULL` | 26 |

An alias's paragraph names the code it equals: `EWOULDBLOCK` and `EAGAIN`, `EDEADLOCK` and `EDEADLK`, `ENOTSUP` and `EOPNOTSUPP`. glibc's headers define each pair as one value; C23 and POSIX allow them to differ, so the text says "the same value on Linux". The Linux groups say what each name stands for. They never say whether Linux still returns a code.

### time (step 8)

- Types: `time_t`; `clock_t`.
- Macros: `CLOCKS_PER_SEC`; `TIME_UTC`.
- Functions: `time`; `clock`; `difftime`; `mktime`; `timegm`; `timespec_get`; `timespec_getres`; `asctime`; `ctime`; `strftime`; {`gmtime`, `gmtime_r`}; {`localtime`, `localtime_r`}.
- Tags: `struct tm`, with its nine members `tm_sec`, `tm_min`, `tm_hour`, `tm_mday`, `tm_mon`, `tm_year`, `tm_wday`, `tm_yday` and `tm_isdst`, one entry each. `struct timespec`, with `tv_sec` and `tv_nsec`. glibc's `__tm_gmtoff` and `__tm_zone` are out of scope.

C23 7.29.

### string (step 9)

Each function is its own entry: `memcpy`, `memccpy`, `memmove`, `memchr`, `memcmp`, `memset`, `strcpy`, `strncpy`, `strdup`, `strndup`, `strcat`, `strncat`, `strcmp`, `strncmp`, `strcoll`, `strxfrm`, `strchr`, `strrchr`, `strcspn`, `strspn`, `strpbrk`, `strstr`, `strtok`, `strerror`, `strlen`. C23 7.26.

### stdlib (step 10)

- Macros: {`EXIT_SUCCESS`, `EXIT_FAILURE`}; `MB_CUR_MAX`; `RAND_MAX`.
- Types: {`div_t`, `ldiv_t`, `lldiv_t`}. Their members are two families: `[[doc(div_t.quot, ldiv_t.quot, lldiv_t.quot)]];` and the same for `rem`.
- Families: {`abs`, `labs`, `llabs`}; {`div`, `ldiv`, `lldiv`}; {`atoi`, `atol`, `atoll`}; {`strtol`, `strtoll`}; {`strtoul`, `strtoull`}; {`strtod`, `strtof`, `strtold`}; {`strfromd`, `strfromf`, `strfroml`}.
- Functions, one each: `atof`, `malloc`, `calloc`, `realloc`, `free`, `aligned_alloc`, `exit`, `_Exit`, `quick_exit`, `abort`, `atexit`, `at_quick_exit`, `getenv`, `system`, `rand`, `srand`, `qsort`, `bsearch`, `mblen`, `mbtowc`, `wctomb`, `mbstowcs`, `wcstombs`.

C23 7.24.

### io (step 11)

- Types: `FILE`; `fpos_t`.
- Macros: {`stdin`, `stdout`, `stderr`}; `EOF`; `BUFSIZ`; `FILENAME_MAX`; `FOPEN_MAX`; `L_tmpnam`; `TMP_MAX`; {`SEEK_SET`, `SEEK_CUR`, `SEEK_END`}; {`_IOFBF`, `_IOLBF`, `_IONBF`}; `_PRINTF_NAN_LEN_MAX`.
- Families of a function and its `va_list` twin: {`printf`, `vprintf`}; {`fprintf`, `vfprintf`}; {`sprintf`, `vsprintf`}; {`snprintf`, `vsnprintf`}; {`scanf`, `vscanf`}; {`fscanf`, `vfscanf`}; {`sscanf`, `vsscanf`}. Also {`getc`, `fgetc`} and {`putc`, `fputc`}.
- Functions, one each: `fopen`, `freopen`, `fclose`, `fflush`, `setbuf`, `setvbuf`, `fread`, `fwrite`, `fgets`, `fputs`, `getchar`, `putchar`, `puts`, `ungetc`, `fseek`, `ftell`, `rewind`, `fgetpos`, `fsetpos`, `clearerr`, `feof`, `ferror`, `perror`, `remove`, `rename`, `tmpfile`, `tmpnam`.

A family's `Parameters:` lists the union of its members' parameters, each item saying which member takes it: "`arg`: in `vprintf`, the arguments, started by `va_start`". C23 7.23.

### limits (step 12)

- Integers, 15 entries: `CHAR_BIT`; {`CHAR_MIN`, `CHAR_MAX`, `CHAR_WIDTH`}; and one family per type for `SCHAR`, `UCHAR`, `SHRT`, `USHRT`, `INT`, `UINT`, `LONG`, `ULONG`, `LLONG` and `ULLONG`, each holding the type's `_MIN` (signed types only), `_MAX` and `_WIDTH`; {`BOOL_MAX`, `BOOL_WIDTH`}; `MB_LEN_MAX`; `BITINT_MAXWIDTH`.
- Floating types, 17 entries: one family per property, across `FLT_`, `DBL_` and `LDBL_`, for `MANT_DIG`, `DIG`, `DECIMAL_DIG`, `EPSILON`, `MAX`, `MIN`, `TRUE_MIN`, `NORM_MAX`, `MAX_EXP`, `MIN_EXP`, `MAX_10_EXP`, `MIN_10_EXP` and `HAS_SUBNORM`; then `FLT_RADIX`, `FLT_ROUNDS`, `FLT_EVAL_METHOD` and `DECIMAL_DIG` alone.

C23 5.2.5.3 holds the values; cite its subclause for each.

### stdint (step 13)

- Types, 11 entries: {`int8_t`, `int16_t`, `int32_t`, `int64_t`}; the same for `uint`, `int_least`, `uint_least`, `int_fast` and `uint_fast`; `intptr_t`; `uintptr_t`; `intmax_t`; `uintmax_t`; `imaxdiv_t`, with its members `imaxdiv_t.quot` and `imaxdiv_t.rem`, one entry each.
- Limits, 15 entries: one family for each of `INT{N}`, `UINT{N}`, `INT_LEAST{N}`, `UINT_LEAST{N}`, `INT_FAST{N}` and `UINT_FAST{N}`, with `_MIN`, `_MAX` and `_WIDTH` for N of 8, 16, 32 and 64; one each for `INTPTR`, `UINTPTR`, `INTMAX`, `UINTMAX`, `PTRDIFF`, `SIZE`, `SIG_ATOMIC`, `WCHAR` and `WINT`.
- Constant macros, 4 entries: {`INT8_C` … `INT64_C`}; {`UINT8_C` … `UINT64_C`}; `INTMAX_C`; `UINTMAX_C`.
- Formats, 14 entries of 14 names each: `PRI{c}` for each conversion letter c of `d`, `i`, `o`, `u`, `x`, `X`, `b` and `B`, and `SCN{c}` for `d`, `i`, `o`, `u`, `x` and `b`. Each family holds the 8, 16, 32 and 64 widths, the `LEAST` and `FAST` ones, `MAX` and `PTR`: `PRId8` … `PRIdPTR`.
- Functions, 4 entries: `imaxabs`; `imaxdiv`; {`strtoimax`, `strtoumax`}; {`wcstoimax`, `wcstoumax`}.

C23 7.22 and 7.8.

### math (steps 14 and 15)

The 243 functions are 81 families. 75 are a base name with its `f` and `l` members, such as {`sin`, `sinf`, `sinl`}, listed by base. Six narrow their result, {`fadd`, `faddl`, `daddl`} and the like. The subclause headings follow N3220's order; cite the numbers it gives.

Step 14, the first 53 families:

| Group | Bases | Count |
| --- | --- | --- |
| Trigonometric | `acos`, `asin`, `atan`, `atan2`, `cos`, `sin`, `tan` | 7 |
| Hyperbolic | `acosh`, `asinh`, `atanh`, `cosh`, `sinh`, `tanh` | 6 |
| Exponential and logarithmic | `exp`, `exp10`, `exp2`, `expm1`, `frexp`, `ilogb`, `ldexp`, `llogb`, `log`, `log10`, `log1p`, `log2`, `logb`, `modf`, `scalbn`, `scalbln` | 16 |
| Power and absolute value | `cbrt`, `fabs`, `hypot`, `pow`, `sqrt` | 5 |
| Error and gamma | `erf`, `erfc`, `lgamma`, `tgamma` | 4 |
| Nearest integer | `ceil`, `floor`, `nearbyint`, `rint`, `lrint`, `llrint`, `round`, `lround`, `llround`, `roundeven`, `trunc`, `fromfp`, `ufromfp`, `fromfpx`, `ufromfpx` | 15 |

Step 15, the other 28 families and the 27 macro entries:

| Group | Entries | Count |
| --- | --- | --- |
| Remainder | `fmod`, `remainder`, `remquo` | 3 |
| Manipulation | `copysign`, `nan`, `nextafter`, `nexttoward`, `nextup`, `nextdown`, `canonicalize` | 7 |
| Maximum, minimum, difference | `fdim`, `fmax`, `fmin`, `fmaximum`, `fminimum`, `fmaximum_mag`, `fminimum_mag`, `fmaximum_num`, `fminimum_num`, `fmaximum_mag_num`, `fminimum_mag_num` | 11 |
| Fused multiply-add | `fma` | 1 |
| Narrowing | {`fadd`, `faddl`, `daddl`}, and the same for `sub`, `mul`, `div`, `fma` and `sqrt` | 6 |
| Classification macros | `fpclassify`, `isfinite`, `isinf`, `isnan`, `isnormal`, `signbit`, `iscanonical`, `issignaling`, `issubnormal`, `iszero`, `iseqsig` | 11 |
| Comparison macros | `isgreater`, `isgreaterequal`, `isless`, `islessequal`, `islessgreater`, `isunordered` | 6 |
| Value macros and types | {`FP_INFINITE`, `FP_NAN`, `FP_NORMAL`, `FP_SUBNORMAL`, `FP_ZERO`}; {`FP_ILOGB0`, `FP_ILOGBNAN`}; {`FP_LLOGB0`, `FP_LLOGBNAN`}; {`FP_INT_UPWARD`, `FP_INT_DOWNWARD`, `FP_INT_TOWARDZERO`, `FP_INT_TONEARESTFROMZERO`, `FP_INT_TONEAREST`}; {`HUGE_VAL`, `HUGE_VALF`, `HUGE_VALL`}; `INFINITY`; `NAN`; {`MATH_ERRNO`, `MATH_ERREXCEPT`, `math_errhandling`}; {`FP_FAST_FMA`, `FP_FAST_FMAF`, `FP_FAST_FMAL`}, marked optional; {`float_t`, `double_t`} | 10 |

C23 7.12.

---

## Internal Structure

The entries follow a topic's export line, each a doc comment and its `[[doc(…)]];` declaration, a blank line between entries, in the inventory's order. Four sample entries:

```cove
/**
 * Copies `n` bytes from `s2` to `s1`. The two ranges must not overlap; `memmove` copies between ranges that may.
 *
 * Parameters:
 * - `s1`: where the bytes go, with room for `n` of them.
 * - `s2`: where the bytes come from.
 * - `n`: how many bytes to copy.
 *
 * Returns:
 * - `void *`: `s1`.
 *
 * Cost:
 * O(n) in the bytes copied.
 *
 * See: C23 7.26.2.1.
 */
[[doc(memcpy)]];

/**
 * Computes the sine of `x`, an angle in radians. `sinf` and `sinl` do the same for `float` and `long double`.
 *
 * Parameters:
 * - `x`: the angle, in radians.
 *
 * Returns:
 * - `double`, `float`, `long double`: the sine, between -1 and 1.
 *
 * Cost:
 * C23 sets no bound; the C library decides.
 *
 * See: C23 7.12.4.6.
 */
[[doc(sin, sinf, sinl)]];

/**
 * The three error codes that C23 itself defines. A function of the C library stores one in `errno` when it fails
 * for that reason. Each is a positive `int` constant; the definition above shows the target's value.
 *
 * `EDOM`: an argument lies outside the values a mathematical function accepts, as for `sqrt(-1.0)`.
 *
 * `ERANGE`: a result is too large or too small for its type, as from `strtol` or `exp`.
 *
 * `EILSEQ`: bytes do not form a valid multibyte character.
 *
 * See: C23 7.5.
 */
[[doc(EDOM, ERANGE, EILSEQ)]];

/**
 * The unsigned integer type of `sizeof`, and of sizes and counts in the C library. Its width is the target's:
 * `SIZE_WIDTH` gives it in bits, and `SIZE_MAX` its largest value.
 *
 * See: C23 7.21.
 */
[[doc(size_t)]];
```

The clause numbers in these samples are for illustration; the implementer checks each against N3220.

---

## Ordered Implementation Steps

1. **Read the two plans this one depends on.** Read c-name-doc-statement and doc-cost-section, both implemented by now. Check that the implemented feature does the three things of [What this plan relies on](#what-this-plan-relies-on-from-c-name-doc-statement), with scratch entries in `lib/std/libc/stdlib.cove` and `math.cove`: `[[doc(div_t.quot, ldiv_t.quot, lldiv_t.quot)]];` passes `cove check`, and the `sin` family sample, with its three-type `Returns:` label and C23's parameter name `x`, passes `gen_api.py --doc-format`. If one fails, stop and ask the user. Check: the `size_t` sample of `## Internal Structure`, written into `lib/std/libc/stddef.cove`, passes `build/debug_checked/cove check` of a file `import std::libc::stddef;`, and hover shows it; then remove the scratch entries.

2. **Save the replaced header comments.** In the scratchpad, write a file `import std::libc;` and run `cove check --index` on it. For every in-scope name, save the header comment its `doc` line points at. Each topic step compares its new text with this file. Nothing is committed. Check: the file holds a comment for `EDOM` ("Math argument out of domain of func", from the kernel's header).

3. **Make `std::libc` pass on its topics.**
    - In [lib/std/libc.cove](../lib/std/libc.cove#L23), replace the fourteen `import c` lines with `import std::libc::assert;` to `import std::libc::varargs;`, in the order of [the topics table](../docs/std/libc.md#topics). Replace the fourteen `export c` lines with the twelve `export std::libc::<topic>;` lines, under one comment: `// Importers get every name of the twelve topics.`
    - Rewrite the module doc comment's second sentence: `std::libc` passes on its twelve topics, and each `std::libc::<topic>` holds one topic's headers. Keep the example.
    - With `make PROFILE=release`, measure the cold header read of a file holding `import std::libc;` on `main` and on the branch. Use a fresh `XDG_CACHE_HOME` per run and take the median of five `cove check` runs. Note the libclang version and the machine.
    - Update the docs of `## Documentation Impact`, items 1 to 4.
    - Check: the cases of `### Re-export` pass; `make api-docs` rewrites `docs/api/std/libc.md`; `make test` passes through the guard.

4. **Check the C23 citations added since the repository-wide fix.** Step 10 of [plans/keyword-hover-docs.md](keyword-hover-docs.md), which depends on nothing and lands first, checks and fixes every C23 citation in the repository against N3220. This step does not repeat that. It checks only the citations added to README.md, `docs/` (not `docs/api/`), `lib/`, `src/` and `.agents/ssot/` since keyword-hover-docs was merged: `git diff <its merge commit> -- README.md docs lib src .agents | grep -oE '^\+.*C23 [0-9]+(\.[0-9]+)+'`. Each topic step checks its own entries' numbers. If keyword-hover-docs was not implemented first, this step does the whole sweep instead, as its step 10 describes: list every citation with `grep -rnoE "C23 [0-9]+(\.[0-9]+)+" README.md docs lib src .agents | grep -v '^docs/api/'`, check each distinct number against N3220, fix each wrong one, update any test under `tests/` that expects a fixed diagnostic's text, run `make api-docs` when a fix touches `lib/`, and commit the fixes on their own. Check: `make test` passes through the guard, and the commit message lists each number changed, old and new, or says that none was.

5. **Document `assert`, `varargs` and `stddef`.** Write their 15 entries in `lib/std/libc/assert.cove`, `varargs.cove` and `stddef.cove`, after the export line. This step settles the shape that the other topics copy. Check with the step routine below.

6. **Document `ctype`**, 14 entries. Check with the step routine.

7. **Document `errno`**, 10 entries. Check with the step routine.

8. **Document `time`**, 18 entries and 11 members. Check with the step routine.

9. **Document `string`**, 25 entries. Check with the step routine.

10. **Document `stdlib`**, 34 entries and the two member families. Check with the step routine.

11. **Document `io`**, 48 entries. Check with the step routine.

12. **Document `limits`**, 32 entries. Check with the step routine.

13. **Document `stdint`**, 48 entries and the two members of `imaxdiv_t`. Check with the step routine.

14. **Document the first 53 function families of `math`.** Check with the step routine.

15. **Document the rest of `math`**: 28 function families and 27 macro entries, the `FP_FAST_FMA` family with the optional marker. Check with the step routine, and `cove check --cflag --target=aarch64-linux-gnu` of a file `import std::libc::math;` reports nothing.

16. **Add the coverage and hover checks** to `tests/project/test_vscode.sh`, after the check at [line 1562](../tests/project/test_vscode.sh#L1562), reading the same `everything` index.
    - Coverage: every name that an `export` line of a file under `lib/std/libc/` gives is documented from a file under `lib/std/libc/`. The exceptions are names starting with `_`, other than `_Exit`, `_IOFBF`, `_IOLBF`, `_IONBF` and `_PRINTF_NAN_LEN_MAX`. The tags `tm` and `timespec` and the 19 members count too. The check reads the index record that c-name-doc-statement defines for such a text. It fails, and so `make test` fails, naming each undocumented name, on any glibc.
    - Hover: the eight names of the user's request each show the first sentence of their entry, in a file that imports `std::libc`.
    - Check: `make test` passes through the guard. Removing one entry, such as `strlen`'s, fails the check with `strlen` named; then restore it.

17. **Update the docs**: `## Documentation Impact`, items 5 to 7. Run `make api-docs`. Check: `make test` and `make docs` pass.

**The step routine**, for each topic step:

- `build/debug_checked/cove check` of a file that imports the topic alone reports nothing.
- `python3 tools/docs/gen_api.py --doc-format build/debug_checked/cove std::libc::<topic>` reports nothing, so the layouts hold.
- The step's names, filtered from the coverage rule of step 16 by hand or with a scratch script, all have Cove text.
- Hover in VS Code on three names of the topic shows the text.
- Every clause number the step cites is checked against N3220.
- Each entry's text shares no run of six or more words with the header comment saved in step 2. A scratch script lists the shared runs, and the implementer rewrites any that is more than a name or a phrase like "the number of bytes".
- `python3 tools/docs/prose_check.py` on the `--doc-dump` output finds no sentence over 40 words.
- `make api-docs` is run, and the step's commit holds its pages.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/libc.cove` |
| Modify | `lib/std/libc/assert.cove` |
| Modify | `lib/std/libc/ctype.cove` |
| Modify | `lib/std/libc/errno.cove` |
| Modify | `lib/std/libc/io.cove` |
| Modify | `lib/std/libc/limits.cove` |
| Modify | `lib/std/libc/math.cove` |
| Modify | `lib/std/libc/stddef.cove` |
| Modify | `lib/std/libc/stdint.cove` |
| Modify | `lib/std/libc/stdlib.cove` |
| Modify | `lib/std/libc/string.cove` |
| Modify | `lib/std/libc/time.cove` |
| Modify | `lib/std/libc/varargs.cove` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/std/libc.md` |
| Modify | `docs/rationale/type-names-and-the-c-library.md` |
| Modify | `docs/rationale/c-headers.md` |
| Modify | `docs/build/compiling.md` |
| Modify | `docs/api/` (generated by `make api-docs`) |
| Modify | `.agents/ssot/c-standard-library.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | each file step 4 finds citing a wrong C23 clause among those added since keyword-hover-docs, or in the whole repository if that plan was not first, and each test under `tests/` that expects a fixed diagnostic's text |

---

## Expected Behaviour

### Re-export

Checked against a scratch copy of `lib/std` while drafting this plan; step 3 checks them again on the real change.[^reexport]

| Program | Result |
| --- | --- |
| `import std::libc;` then `strlen("abc")`, `libc::strlen("abc")`, `libc::size_t n`, `libc::NULL`, `libc::EDOM == EDOM` | compiles and runs as on `main` |
| `import std::libc;` and a Cove `int remove(int x)`, then `libc::remove(path)` | calls C's `remove` |
| `import std::libc { strlen, toupper, size_t, EDOM, FILE };` | compiles; the list checks the names |
| `import std::libc { * };` then `printf` and `strlen` | compiles |
| `import std::libc;` and `import std::libc::io as cio;` together | compiles; `cio::printf` and `printf` are one function |
| `tests/std` under `cove check --tests` | no diagnostic |

### Hover

Manual in VS Code; the coverage and hover checks of step 16 test the first six rows.

| Where | Hover on | Shows |
| --- | --- | --- |
| `import std::libc;` | `memcpy` | the header's declaration, then the `memcpy` entry, ending `See: C23 7.26.2.1.` |
| `import std::libc;` | `sinf` | the `sin` family's entry, its `Returns:` label naming `float` |
| `import std::libc;` | `ENOENT` | the files and paths entry, with `ENOENT`'s paragraph; the definition line above shows its value |
| `import std::libc;` | `INT_MAX`, `PRId64` | their families' entries |
| `import std::libc;` | `struct tm`, then `t.tm_year` | the tag's entry, then the member's |
| `import std::types;` | `size_t` | the `stddef` entry, since `std::types` imports `std::libc::stddef` |
| `import std::libc::io;` alone | `size_t` | clang's header, with no comment: the gap of [Each name is documented once](#each-name-is-documented-once-in-its-home-topic) |
| any | a `__` name or `_IO_EOF_SEEN` | the header's comment, as on `main` |
| AArch64 build | `FP_FAST_FMA` | the `FP_FAST_FMA` family's entry |
| x86-64 build, no FMA flags | `cove check` of `import std::libc::math;` | no diagnostic: the family's declaration is optional |
| a scratch `[[doc(size_t)]];` added to `std::libc::io` | `cove check` of `import std::libc;` | an error, since `std::libc::stddef` documents `size_t` too (c-name-doc-statement's message) |

---

## Verification

- `make test`, through the guard, after steps 3, 4, 16 and 17: the API reference is current, `api/examples` builds, and `test_vscode.sh` passes the new checks.
- `make test` on AArch64 in CI runs the coverage check, so the requirement on `FP_FAST_FMA` is tested there.
- The step routine for each topic step.
- `make docs` after step 17.
- Size: `git diff --stat main -- lib/std/libc.cove` shows about 24 added lines. `git diff main -- lib/std/libc/ | grep -c '^+'` counts the doc comment and declaration lines, near 4,620.

---

## Documentation Impact

1. **`docs/std/libc.md`.** The `## Topics` cost bullet ([line 43](../docs/std/libc.md#L43)) says that `std::libc` now reads each topic's headers, with the figure step 3 measured. The bullet at [line 48](../docs/std/libc.md#L48) becomes: "A topic imports no other module. `std::libc` imports the twelve topics and passes each on." The intro's sentence about `libc::name` stays true.
2. **`docs/rationale/type-names-and-the-c-library.md`.** The **Why.** says that `std::libc` imports the twelve topics, so one or two topics read less than it does. The table gets step 3's figure for `std::libc`, with its date and libclang version.
3. **`docs/rationale/c-headers.md:41`** and **`docs/build/compiling.md:125`.** Replace "about 37 ms for `std::libc`" with step 3's figure and date.
4. **`.agents/ssot/c-standard-library.md`.** Replace "and `std::libc` does not import them" in the decision with a dated sentence: on 2026-12-15 the user decided that `std::libc` imports and passes on its twelve topics, so that the C names' documentation is written once, in the topics. Update the summary line and the line in `.agents/ssot/README.md`.
5. **`docs/std/libc.md`, a new paragraph** after the topics' list: hover, completion and the API reference show Cove's own text for the C23 names and the `E…` codes, with the C23 clause. The definition above the text shows the target's values. A program that imports one topic alone sees the shared names' text only through their home topic, `stddef` or `math`.
6. **`.agents/ssot/c-standard-library.md`.** Decisions, each dated 2026-12-15: every in-scope name is documented exactly once; the coverage check fails `make test` on any undocumented name, on a newer glibc too; the slower cold read of `import std::libc` is accepted; clause numbers are checked against N3220; documented C functions and function-like macros get a `Cost:` section. Plan choices: the home topics of the shared names; the family groups of the `E…` codes; the rule on target facts; the originality rule; C23's parameter names in `Parameters:` items. Under known gaps: the shared names in a single-topic program.
7. **`docs/api/`**, by `make api-docs` after each step. What the pages show for C names is c-name-doc-statement's.

The spec, tour, README, From C to Cove and `docs/conventions.md` do not change. The statement's rules belong to c-name-doc-statement.

---

## Potential Challenges

- **A newer glibc declares more names**, such as the `sinpi` family of glibc 2.41. The coverage check then fails `make test` and names them, as the user decided; they get entries then. CI's Ubuntu 24.04 has glibc 2.39.
- **Clause numbers.** A wrong number is a wrong fact in hover. Take each from N3220 itself, not from memory or from another site. Step 4's check of the existing citations may touch diagnostics in `src/`, whose tests then change too.
- **Families with different signatures.** `{printf, vprintf}` differ in their last parameter. Their `Parameters:` items say which member takes which.
- **Size of `math.cove`.** About 1,350 lines of comments in one file. The entries follow N3220's order, so a reviewer can follow along.
- **Cold header reads.** `std::libc` now reads the twelve topics' C files as well as its own, roughly twice the cold read time of 2026-11-19. The user accepted that; the cache hides it after the first run, and step 3 measures it for the docs.

---

## Critical Files

- [plans/c-name-doc-statement.md](c-name-doc-statement.md) and [plans/doc-cost-section.md](doc-cost-section.md): the statement and the `Cost:` section.
- [plans/keyword-hover-docs.md](keyword-hover-docs.md), step 10: the repository-wide citation fix that step 4 builds on.
- [lib/std/libc.cove](../lib/std/libc.cove) and the twelve files of [lib/std/libc/](../lib/std/libc/).
- [lib/std/types.cove](../lib/std/types.cove#L21): the precedent for passing on submodules whole.
- [docs/conventions.md](../docs/conventions.md#doc-comments): the layouts.
- [WRITING.md](../WRITING.md): the six rules.
- [tests/project/test_vscode.sh:1562](../tests/project/test_vscode.sh#L1562): the std coverage check the new one sits beside.
- [tools/docs/gen_api.py](../tools/docs/gen_api.py): `--doc-format` and `--doc-dump`.
- [docs/std/libc.md](../docs/std/libc.md) and [.agents/ssot/c-standard-library.md](../.agents/ssot/c-standard-library.md).

---

## Non-Goals

- **`std::posix`'s headers**: plan `posix-hover-docs`.
- **Clang builtins**, such as `__builtin_expect` (user decision).
- **glibc's internals and extras**: `__` names, `_IO_…`, `_IS…`, `_Float32` and the other `_Float` typedefs, `_ZGV…`, `FILE`'s fields and `struct tm`'s `__tm_gmtoff` and `__tm_zone` keep their header comments (user decision).
- **C23 names that glibc 2.39 does not declare** in these headers, such as `memset_explicit`, `free_sized`, `memalignment`, `call_once` and the `sinpi` family. No target std is tested on declares them. When a newer glibc declares them, the coverage check names them and they get entries then.
- **Other headers of C23**, such as `stdbit.h`, `uchar.h` and `wchar.h`: `std::libc` does not import them.
- **Changing which names a topic passes on.** The topics still import nothing.

---

## Notes

[^requirements]: Read in plans/c-name-doc-statement.md on 2026-12-15. Its entry table lists `div_t.quot` as a member named by a typedef. Its `--doc-format` decision says that parameter names cannot be checked, since glibc writes `__dest` or none, so it counts the items instead, and that a `Returns:` label may list several types. Step 1 still checks the implemented feature, since an implementation can differ from its plan.

[^shared]: The doc text is in the program only when the module holding it is. Ways to close the gap for a single-topic import were looked at and not adopted. Making `io`, `stdlib`, `string` and `time` import `std::libc::stddef` would make `io::size_t` stop resolving, the reason the topics import nothing (plan `libc-submodules`, its note `no-nesting`). Writing the text in each topic is ruled out, since a second documentation of a name in one program is an error. The gap leaves the hover without Cove's text but not wrong.

[^optional]: Checked on 2026-12-15 by indexing `import std::libc;` with `--cflag --target=aarch64-linux-gnu` and `riscv64-linux-gnu`. Apart from `_` names, the only names declared on one target and not another are `FP_FAST_FMA` and `FP_FAST_FMAF`, on AArch64. glibc also declares them on x86-64 when the flags enable FMA, such as `-march=x86-64-v3`. Without the marker, the declaration would be an error on x86-64; without the entry, the AArch64 CI run of the coverage check would fail.

[^accuracy]: The spec's accuracy rule asks for exact text or a plain "cannot tell". A doc comment is one text for every target, so a number that varies by target cannot be exact in it. Hover's code block shows the header's definition for the build: `#define ENOENT 2` for the code. For clang's `#define INT_MAX __INT_MAX__` it shows no number, and the `Type:` line gives the type only. The text names `INT_MAX` as the largest `int`, which is exact. Naming the targets std is tested on ("64 bits on x86-64, AArch64 and RISC-V 64") was considered. It would be exact today but goes stale when a target is added, and the macro that gives the fact is always right.

[^reexport]: Checked while drafting, against a copy of `lib/std` whose `libc.cove` held the twelve imports and export lines: the programs of `### Re-export` compiled and ran, and `cove check --tests` on a copy of `tests/std` reported nothing (debug build, 2026-12-15). `libc::size_t` resolves through five topics at the same depth without a clash, because all five give the same C declaration. No module of `lib/` or `tests/std` imports `std::libc` whole, so std's own builds read the same headers as before.

[^inventory]: Counted from `cove check --index` with the debug build on x86-64, glibc 2.39, clang 20.1.2, on 2026-12-15: `import std::libc;` gives 1,064 exported names, 65 of them starting with `_`. Each topic indexed alone gave the per-topic counts; the five shared names were then moved to their home topics. With `--cflag --target=aarch64-linux-gnu` the set adds `FP_FAST_FMA`, `FP_FAST_FMAF`, `_Float128` and 60 `_ZGV…` names; with `riscv64-linux-gnu` it adds `_Float128`. `FP_FAST_FMAL` is declared on none of the three but is C23's, so its family holds it. glibc exposes `timegm`, `strdup`, `memccpy`, `exp10` and the like under its C2X switch, so they count as C23's; the step that writes each still confirms its clause in N3220, and a name N3220 lacks cites POSIX instead.
