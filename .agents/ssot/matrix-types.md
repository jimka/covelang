# Matrix types

`float<C,R>`, GLSL's notation; column-major, 3 rows stored as 4; `*` the product; a pointer only to and from a pointer to its own type or `void *`; a struct of column vectors per shape in the prelude; each product in the form measured fastest per target.

## Decisions

User decisions of 2026-12-17, answering `research/vector-types.md` section 4.2 (spec 7.17):

1. `*` is the linear-algebra product: matrix × matrix and matrix × vector, as GLSL, Odin and glam have it, and vector × matrix by decision 8. `float<N> * float<N>` stays lane by lane.
2. The notation is GLSL's: `float<C,R>` is C columns by R rows, C column vectors of type `float<R>`, so GLSL's `mat3x4` is `float<3,4>`. Indexing is `m[c][r]`, and `m[c]` is column `c` as a `float<R>` vector, so it takes swizzles. Reason: it gives the same names and bytes as GLSL std140 and std430, glm and cglm, which `ext::gl`, `ext::vulkan` and shaders use, so code ports with no conversion and no renaming.
3. Storage is column-major, each column a `float<R>` vector, 3 lanes stored as 4, so a 3-row column takes 16 bytes as in std140 and std430.
4. Sizes are 2 to 4 in each dimension, square and not. A product whose dimensions do not match is a type error.
5. Identity and similar constructors are `std::math` functions, not a language rule. The literal form is a brace list of columns. A scalar operand keeps the vector meaning (`m * 2.0f` scales every element); a scalar initializer has no diagonal meaning.
6. Quaternions are no built-in type: a `std::math` struct over `float<4>` whose `*` comes from `std::ops::Mul`.
7. Padded 3-row columns stay, though glm's and cglm's packed 36-byte `mat3` and std140's 16-byte 2-row columns differ. Packing measured 40–65% slower for a 3×3 product and would only move the copy to GPU uploads. The `std::math` follow-up gets conversions between `float<3,3>` and `float[3][3]`.
8. `v * m` is GLSL's row-vector product: a `float<R>` on the left of a `float<C,R>` gives a `float<C>`, lane `c` being `dot(v, m[c])`. Reason: GLSL and HLSL allow it, and it is the implicit transpose of vᵀM.

User decision of 2026-12-18: postfix `m++` and `m--`, like the prefix forms, and an `_Atomic` matrix are Cove errors, the first since `m *= n` is one and C has no `++` on a struct, the second since C would load and store it through libatomic, which takes a hidden lock for any matrix over 16 bytes and needs `-latomic`; a mutex is the way to share one. This holds for every shape, `float<2,2>` too, although clang inlines its 16-byte atomics on AArch64 and on x86-64 from `-march=x86-64-v2` (`cmpxchg16b`): one rule over a rarely shared shape, whose four floats an `_Atomic` struct of the program's own can hold. The `src/` budget grows past 275 for them.

User decisions of 2026-12-18, on the product's lowering: the product belongs to the language, and the compiler closes the gap to cglm's AVX kernel for `float<4,4>`. Every shape whose paired form measures faster is paired too, with no change on Arm, on RISC-V or at `-O0` where that is not faster. "Pick the fastest option": speed decides each product's form and summation order per target, `m * v` and `a * b` alike. Results need not agree in the last bit between builds, between targets, or between a constant initializer and run time.

User decisions of 2026-12-19: a pointer to a matrix converts, as if by assignment, only to and from a pointer to its own type, through as many pointers as both have, qualifiers aside, and to and from `void *` one pointer level deep; every other pointer conversion with a matrix on either side, to another matrix type or to any other type (`float *f = &m;`, `float<4> *col = &m;`, `void **` from `float<4,4> **`, and back), is Cove's error at the value, as between vectors of two lane counts (spec 7.17), where clang only warned, naming the prelude's structs (`cove_float_x3x4__`). Explicit casts are not affected. Spec 7.17's layout gives a matrix the alignment of its column vector per target: a `double<3>` or `double<4>` column 32 on x86-64 and RISC-V 64 and 16 on AArch64. Answering the plan's review the same day, the user had the rule reach through arrays behind the pointers too, on either side, so `int *ip = pa;` with a `float<4,4> (*pa)[2]` is the same error, and left the rule in generic copies to a later plan.

## Plan choices

Plan choices of `plans/implemented/matrix-types.md`, not the user's and open to change: a struct of column vectors over clang's `matrix_type`, which packs 3-row matrices, indexes rows first and has no column subscript or matrix × vector operator, and over `float[4][4]`, half the speed at `-O2`; the 18 structs declared in the prelude, named `cove_<element>_x<C>x<R>__` with the member `c`, so no record of the shapes a program uses is needed; `v * m` lowered by gathering the matrix's rows from its columns, as fast as or faster than a dot product per lane at every optimized setting; `float` and `double` only, written as keywords, a typedef element a parse error, since the printer spells the struct from the AST; `+` and `-` between matrices of one type, unary `-` and `+`, and scalars on either side of `+`, `-`, `*` and `/`; no `==`, no `/` between matrices, no compound assignment; a scalar converted to the element type as by assignment, through its temporary; operands held as vectors' are, a variable that is not `volatile` read directly, a scalar always held; brace lists as an array of columns; impls and type arguments, mangled `float_x4x4`, but no operator traits; conversions only to and from the same type; casts and conditions errors, as for a struct.

Plan choices of `plans/implemented/avx-matrix-product.md`, not the user's and open to change:

- **Measure.** "Fastest" is the throughput of independent products, and, where that ties within 3%, the latency of a chain of dependent ones; where both tie, today's text stays. AArch64 and RISC-V are judged by `llvm-mca`'s models (Neoverse N1, Cortex-A76, SiFive U74 and X280).
- **Mechanism.** One rule in the printer, `paired_text`, over a macro per shape. The prelude's `cove_x86__` (`__OPTIMIZE__` with `__SSE2__`) and `cove_avx__` (`__OPTIMIZE__` with `__AVX__`) pick the first argument there and the second elsewhere.
- **Paired forms.** 16-byte column pairs under `cove_x86__` and 32-byte ones under `cove_avx__`, a matrix times a vector included. With AVX but not AVX2, `float<2,3>` and `float<2,4>` times `float<2,2>` tie at 0.63 against 0.64 ns. There are no pairs of 64 bytes.
- **Halved sums.** Every sum over four columns prints `(t0 + t2) + (t1 + t3)` beside `t0 + t1 + t2 + t3` under `cove_x86__`. It is as fast in throughput on x86-64, with a 7–29% shorter chain, and it ties at `-O0`. It loses throughput on Cortex-A76 and SiFive X280 and latency on SiFive U74.
- **`w * a`.** Unpaired: with AVX2 it is slower paired, except for 2×2.
- **Constants.** The checker's `Expr::pairable` excludes file scope and `static`, `thread_local` and `constexpr` initializers, where a union read is no constant.
- **Measured** 2026-12-18 on a Ryzen 9 7900 with clang 20, `-march=x86-64-v3`: `float<4,4>` 2.09 → 1.28 ns (cglm 1.54), `float<3,3>` 1.32 → 0.97, `float<2,2>` 0.63 → 0.39, and at `-O2` `float<2,2>` 0.75 → 0.50; `float<4,4> * float<4>` 0.82 → 0.59; a chain of `double<4,4>` products 4.48 → 3.16.

Plan choices of `plans/implemented/matrix-pointer-shapes.md`, not the user's and open to change: the element type counts with the shape; the value rule of `check_conversion` looked through pointers, with its message, and a matrix behind more pointers or arrays on either side found through them (`int *` from `float<4,4> **`).

## Known gaps

- `0[m]` is left to the C compiler, which names the struct `cove_float_x4x4__`.
- `atomic T` in a generic whose argument is a matrix is left to the C compiler, as `_Atomic` is checked where it is written (`lower_type`).
- A column index computed at run time is not checked, and `m[c][3]` of a 3-row matrix with a run-time index reads a hidden lane, as for vectors.
- An operation that needs a temporary is an error outside a function body, and inside `sizeof` or `typeof` it assigns in an operand that is not evaluated, as for vectors.
- A write to an element of a `const` matrix, `m[c][r] = x`, is reported by the C compiler, as a lane write of a `const` vector is. Cove reports a method that is not `const` on a column of a `const` matrix, also of one a `const` struct holds (`object_quals`); a column of a qualified matrix value has the matrix's qualifiers, but a member's type does not carry its struct's, so a swizzle write into a column of a `const` struct's matrix gets only clang's warning, as one into a `const` struct's vector member does.
- An enum value that writes `-m`, `+m` or `m[c]` inside `sizeof`, `typeof` or `alignof` is asked of libclang with C's operator, which a struct does not take.
- Three pointer conversions are left to the C compiler, whose warning names the prelude's struct, `cove_float_x4x4__`: a pointer that drops a qualifier; in a generic copy, a `T *` whose T is a matrix converted to `float *`, since spec 8.4's copy check judges qualifiers only (a later plan checks the rule in generic copies, user decision 2026-12-19); and an argument of a function-like C macro. A pointer to an array of matrices converted to one to an array of another length (`float<4,4> (*)[3]` from `float<4,4> (*)[2]`) is the C compiler's too, as for every element type.
