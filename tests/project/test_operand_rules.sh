# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# C's rules for operands (spec 7.1): every operator over every pair of a header's operands, one of each kind of type,
# as a line of Cove and the same line of C. `cove check` must report the lines the C compiler rejects and no others,
# but for the differences `known` lists and what `STRICTER` names, errors in Cove, and give an expression around a macro that does not hold together clang's type.

if ! command -v python3 >/dev/null; then
    echo "python3 is not installed: the operand rules are not compared with clang's" >&2
    exit 0
fi

# The C compiler cove was built with, as cove names it where it fails.
echo 'int main() { return 0; }' >one.cove
clang=$("$COVE" run --cflag -fno-such-flag one.cove 2>&1 | grep -om1 "/[^' ]*clang")

mkdir operands
cat >operands/ops.h <<'C'
#include <stddef.h>
enum E { EA, EB };
struct Open;
struct S { int a; int bits : 3; };
struct None {};
extern struct None empty;
struct K { const int a; int b; };
typedef float V4f __attribute__((vector_size(16)));
typedef int V4i __attribute__((vector_size(16)));
typedef float X4f __attribute__((ext_vector_type(4)));
typedef int X4i __attribute__((ext_vector_type(4)));
extern _Bool b; extern int i; extern unsigned long u; extern enum E e; extern _BitInt(37) w; extern double d;
extern double _Complex z; extern _Float16 h; extern volatile int vol; extern _Atomic int ai; extern _Atomic double ad;
extern int *p; extern const int *cp; extern void *vp; extern struct Open *op; extern struct S *sp; extern int **pp;
extern int (*fp)(void); extern int (*ap)[4]; extern int *_Atomic aq; extern int *const kp; extern const struct S *csp;
extern int (*up)[]; extern _Atomic int *pa; extern enum E *ep; extern long long *lp;
extern int arr[4]; extern const int carr[4]; int fn(void); int fn2(int, int); void none(void);
extern struct S st; extern const struct S cs; extern struct K sk; extern const int ci;
static constexpr int NIL = 0;
extern V4f vf; extern V4i vi; extern const V4f cvf; extern X4f xf; extern X4i xi;
#define MZERO 0
#define MI (i)
#define ID(x) (x)
#define ALONE(x) x
#define AT(x) x[0]
#define FIELD(x) x->a
#define STAR(x) *x
#define NOT(x) !x
#define NEGATIVE(x) -x
#define CAST(x) (char *)x
#define VOID(x) (void)x
#define TIMES(x) i * x
#define LESS(x) i - x
#define GROUP(x) (i) - x
#define EQUAL(x) x == 0
#define ADD(x) x + 1
#define MOD(x) x % 2
#define ASSIGN(x) i = x
#define EITHER(x) x || i
#define ELSE(x) (i ? 1 : x)
#define THEN(x) (i ? x : 1)
#define PICK(x) x ? 1 : 2
#define CALL(x) fn2(i, x)
#define SIZE(x) sizeof x
#define TWICE(x) (x) + x
#define SCALE(x) (int){3} x
#define SHADOW(x) ({ int p = 4; x; })
#define HIDES(x) ({ int own = 4; (void)own; x; })
#define DECLARES(x) ({ int fresh = 4; (void)fresh; x; })
#define DROPS(x) 0
#define BETWEEN(x) i + x * 2
#define INDEXES(x) arr[x]
#define ITEMS(x) (struct S){ x }.a
#define ROWS i + pp
#define END i + p
#define CHOICE i ? p : p
#define BYTES (char *)p
#define LITERAL (struct S){ 1, 2 }
#define SAME p == p
#define STEP p++
#define SUM 1 + 2
#define NEGATED -1
#define WHOLE (1 + 2)
#define BOTH i | 2
C
cat >operands/table.py <<'PY'
import re, subprocess, sys

OPERANDS = """b i u e w d z h vol ai ad p cp vp op sp pp fp ap aq kp arr carr fn none() st cs sk vf vi cvf xf xi ci (*p) (*cp)
    (*vp) up pa ep lp sizeof(i) sizeof(empty) st.a st.bits csp->a sk.a sk.b carr[1] vf[1] cvf[1] fn() 0 1 2.5 nullptr NULL NIL "text" EA MZERO MI (i)""".split()
SINGLE = ["ID(i)", "ID(p)", "ID(ci)", "ID(st)"]  # a macro's call, which Cove asks libclang about, takes no second operand
MACROS = """ALONE AT FIELD STAR NOT NEGATIVE CAST VOID TIMES LESS GROUP EQUAL ADD MOD ASSIGN EITHER ELSE THEN PICK CALL SIZE
    TWICE SCALE SHADOW ID DROPS BETWEEN INDEXES ITEMS HIDES DECLARES ALONE(AT) ALONE(STAR)""".split()
OBJECTS = "ROWS END CHOICE BYTES LITERAL SAME STEP".split()  # macros whose expansions an operator may split
AROUND = ["* %s", "- %s", "! %s", "~ %s", "& %s", "%s[0]", "%s++", "2 * %s", "%s + 1", "%s % 2", "%s == 0", "%s ? 1 : 2", "%s = 0",
          "(char)%s", "(char *)%s", "sizeof %s", "(%s)", "%s->a"]
# The shapes of macro whose argument is every operator over every kind of operand; `own`, `two` and `at` are the program's.
SHAPES = "ID CALL DECLARES ADD AT NEGATIVE STAR SIZE BETWEEN TWICE EQUAL ITEMS SCALE HIDES DROPS".split()
WHOLE = ["ID", "CALL", "DECLARES"]  # those that leave the argument's operators their operands
KINDS = "d p st own two at".split()
PLACES = ["(%s)", "2 * %s", "*%s", "%s[0]", "%s = 1"]  # of a macro's call, whose ends an operator beside it may take
ARGUMENTS = ["2 * p", "p * 2", "-p", "~p", "!p", "d % 2", "p + 1", "p + p", "up + 1", "op + 1", "1 + *i", "(double)p", "&fn()",
             "&st.bits", "p = i % d", "ci = 1", "kp = p", "i ? st : 1", "st ? 1 : 2", "*i", "i++ + p * 2", "st.a++", "p++", "fn()++",
             "-st", "*sp", "*st", "i < p * 2", "ci += i", "pp + 1", "*pp", "-*sp", "none() + 1"]
OPERATORS = "* % + - < && [] +=".split()
SINGLES = ["*%s", "&%s", "-%s", "~%s", "!%s", "++%s", "%s--", "%s ? 1 : 2", "%s->a", "(char *)%s", "(double)%s", "sizeof %s"]
BINARY = "* / % + - << >> < <= > >= == != & ^ | && ||".split()
COMPOUND = "*= /= %= += -= <<= >>= &= ^= |=".split()
CASTS = ["int", "double", "int *", "_Bool", "void", "enum E", "int (*)(void)", "double _Complex", "_BitInt(37)",
         "nullptr_t"]
COVE = {"_Bool": "bool", "double _Complex": "complex double", "_BitInt(37)": "bitint(37)"}
VECTORS = {"vf", "vi", "cvf", "xf", "xi"}
UNLIKE_LANES = VECTORS | {"d", "ad", "h", "2.5", "vf[1]", "cvf[1]"}  # real numbers, and vectors of two lane types

# Each case: the operator, its operands, and the expression in C.
cases = []
for x in OPERANDS + SINGLE:
    cases += [(op, [x], op + " " + x) for op in ["*", "&", "+", "-", "~", "!", "++", "--", "sizeof"]]
    cases += [("post" + op, [x], x + op) for op in ["++", "--"]]
    cases += [("?:", [x], x + " ? 1 : 2"), ("->", [x], x + "->a"), ("=", [x], x + " = " + x)]
    cases += [("cast", [x], f"({type}){x}") for type in CASTS]

for x in OPERANDS:
    cases += [(op, [x, y], f"{x} {op} {y}") for y in OPERANDS for op in BINARY + COMPOUND]
    cases += [("[]", [x, y], f"{x}[{y}]") for y in OPERANDS]

cases += [("macro", [macro, x], place % f"{macro}({x})") for macro in MACROS for x in ARGUMENTS for place in PLACES]
FORMS = [single % x for single in SINGLES for x in KINDS + ["vf", "up", "fn", "none()", "nullptr"]]
FORMS += [f"{x}[{y}]" if op == "[]" else f"{x} {op} {y}" for op in OPERATORS for x in KINDS for y in KINDS]
cases += [("bare", [x], x) for x in dict.fromkeys(ARGUMENTS + FORMS)]
cases += [("macro", [macro, x], f"({macro}({x}))") for macro in SHAPES for x in FORMS]
cases += [("macro", [macro], outer.replace("%s", inner.replace("%s", macro))) for macro in OBJECTS for inner in AROUND
          for outer in AROUND + ["(%s)[0]", "*(%s)", "(%s) % 2"]
          if not (outer.startswith("sizeof") and inner.startswith("("))]  # `sizeof (char)SAME` does not parse


def known(operator, operands, text, by_cove, message):
    """Why Cove's verdict on this case may differ from clang's, `message`: `by_cove` for an error only Cove reports; else ''."""
    vectors = VECTORS.intersection(re.findall(r"\w+", text))

    if operator == "whole":
        return ""

    if operator == "macro":
        return "" if by_cove else "clang's error is in another operator than Cove's, which a macro takes apart"

    if by_cove and set(operands) == {"xf", "xi"}:
        return "clang takes two vectors of 'ext_vector_type' with different lanes under every flag"

    if by_cove:
        # clang orders a complex number and a vector's lanes.
        return "complex lanes" if vectors and "z" in operands and operator[0] in "<>" else ""

    if vectors and (operator == "cast" or text[:4] in ("(cha", "(dou") or
                    (len(operands) == 2 and (not VECTORS.issuperset(operands) if operator not in ("&&", "||")
                                            else UNLIKE_LANES.issuperset(operands)))):
        return "whether a number converts to a lane is the C compiler's"

    if operator == "[]" and operands[0] in ("MZERO", "MI"):
        return "clang's error is in the brackets, not at the operator, which only matters beside a macro"

    if "NULL" in operands and message.startswith("comparison of distinct"):
        return "a null pointer constant is ordered against any pointer, as '0' is"

    if {"ci", "carr[1]"}.intersection(operands) and ("nullptr" in operands or re.match(STRICTER, message)):
        return "whether a header declares a 'const' object 'constexpr' is the C compiler's"

    return ""


def errors(command, name):
    """The lines of `name` that `command` reports an error at, with its first message."""
    run = subprocess.run(command, capture_output=True, text=True)
    found = {}

    for line, message in re.findall(rf"^{re.escape(name)}:(\d+):\d+: (?:fatal )?error: (.*)", run.stderr, re.M):
        found.setdefault(int(line), message)

    assert run.returncode == 1 and found, run.stderr[:2000]
    return found


def types_unlike():
    """How many expressions around a macro, valid C, have another type to Cove than to clang (taken_apart)."""
    places = AROUND[:-1] + ["(%s) + 1", "-%s", "%s * 2.5", "1 | %s", "arr[%s]", "%s == 1 ? p : 0"]
    assert AROUND[-1] == "%s->a"  # whose own error is the one this looks for
    texts = [outer.replace("%s", inner.replace("%s", macro)) for macro in OBJECTS + ["SUM", "NEGATED", "WHOLE", "BOTH"]
             for inner in places for outer in ["%s", "(%s)", "(char)%s", "2 * %s", "%s + 1", "fn2(1, %s)"]]
    LEFT_OUT = ["FIELD"]  # whose own error is the one this looks for
    # The call of a macro that may take its argument apart, alone, beside an operator and as another macro's argument.
    texts += [outer.replace("%s", f"{macro}({x})") for macro in MACROS if macro not in LEFT_OUT for x in ARGUMENTS + ["i + 1", "(i + 1)", "i ? i : 2.5"]
              if not (macro.startswith("ALONE(") and x == "p++")  # whose type Cove says it cannot tell
              for outer in ["%s", "ID(%s)", "(char)%s", "%s + 1", "%s[0]", "fn2(1, %s)"]]
    # A macro's use as the argument of another, which is as loose as what it expands to.
    NESTED = "ALONE AT STAR NEGATIVE CAST NOT TIMES LESS EQUAL ADD PICK TWICE SIZE ID".split()
    texts += [outer.replace("%s", f"{one}({two})") for one in NESTED
              for two in [f"{macro}({x})" for macro in NESTED for x in ["i", "p", "d + 1", "SUM"]] + OBJECTS + ["NEGATED", "BOTH"]
              for outer in ["%s", "%s * 2.5", "ALONE(%s)", "ID(%s)"]]

    with open("types.c", "w") as c, open("types.cove", "w") as own:
        c.write('#include "ops.h"\nvoid types(void) {\n' + "".join(f"{{ __typeof__(({x})) a; a.none; }}\n" for x in texts) + "}\n")
        own.write('import c "ops.h";\nvoid types(void) {\n' + "".join(f"{{ auto a = {x}; a.none; }}\n" for x in texts) + "}\n")

    theirs = errors(CLANG + ["types.c"], "types.c")
    ours = errors([cove, "check", "types.cove"], "types.cove")
    unlike = 0

    for line, text in enumerate(texts, 3):
        # An error clang has in the expression itself comes before the member's; Cove is stricter than it on `?:` and
        # on comparisons of a pointer.
        type_of = re.match(r"member reference base type (?:'typeof .*?' [(]aka )?'([^']*)'.*is not a", theirs[line])
        given = re.match("'.none' needs a struct or union, but the operand has type '([^']*)'", ours.get(line, ""))
        stricter = re.search("^a branch of this '[?]:'|cast one first", ours.get(line, ""))

        if type_of and not stricter and (not given or given[1].replace("* *", "**") != type_of[1].replace("_Bool", "bool")):
            unlike += 1
            print(f"{text}: cove: {ours.get(line, 'no error')}; clang: {type_of[1]}")

    return unlike


with open("table.c", "w") as c, open("table.cove", "w") as cove:
    c.write('#include "ops.h"\nvoid table(void) {\nint own = 1; int *two = 0; const int at = 2;\n')
    cove.write('import c "ops.h";\nvoid table(void) {\nint own = 1; int *two = nullptr; const int at = 2;\n')

    for _, _, text in cases:
        c.write(f"(void)({text});\n")

        for theirs, ours in COVE.items():
            text = text.replace(f"({theirs})", f"({ours})")

        cove.write(f"(void)({text});\n")

    c.write("}\n")
    cove.write("}\n")

clang, cove = sys.argv[1:]
CLANG = [clang, "-std=c23", "-fsyntax-only", "-w", "-ferror-limit=0", "-fno-caret-diagnostics"]
theirs = errors(CLANG + ["table.c"], "table.c")

# What clang only warns about, or takes without a word as two vectors of different lanes, and Cove refuses (user
# decisions, 2026-12-26).
warned = subprocess.run(CLANG[:3] + ["-Weverything", "-fno-lax-vector-conversions"] + CLANG[4:] + ["table.c"], capture_output=True, text=True).stderr
STRICTER = "cannot convert between vector type|(?:ordered )?comparison between pointer and integer|comparison of distinct pointer types"
theirs |= {int(line): text for line, text in re.findall(rf"^table.c:(\d+):\d+: (?:warning|error): ({STRICTER}.*)", warned, re.M)
           if int(line) not in theirs}
ours = errors([cove, "check", "table.cove"], "table.cove")
wrong = types_unlike()
refused = {text for number, (_, _, text) in enumerate(cases) if number + 4 in ours}

for number, (operator, operands, text) in enumerate(cases):
    line = number + 4
    differ = (line in ours) != (line in theirs)

    # A macro that keeps its argument whole changes no verdict on it, whatever C says of what it does with the value.
    if operator == "macro" and operands[0] in WHOLE and text == f"({operands[0]}({operands[-1]}))":
        differ = (text in refused) != (operands[-1] in refused)
        operator = "whole"

    if differ and not known(operator, operands, text, line in ours, theirs.get(line, "")):
        wrong += 1
        print(f"{text}: cove: {ours.get(line, 'accepted')}; clang: {theirs.get(line, 'accepted')}")

print(f"{len(cases)} expressions, {len(theirs)} rejected by clang, {wrong} judged differently")
sys.exit(wrong != 0)
PY
(cd operands && python3 -B table.py "$clang" "$COVE") | tail -40 >report || { cat report >&2; exit 1; }
grep -q ', 0 judged differently$' report || { cat report >&2; exit 1; }

# No flag of the C compiler's and no pragma of a header turns off the errors that rest on its warnings, or adds one:
# C reads 'ANY_OF(h = p)' as '(h = p ? any : any)' and 'COLOR_OF(e = p)' as '(e = p ? by_unsigned : by_unsigned)', of
# which clang warns only with -Wpedantic and -Wincompatible-function-pointer-types-strict.
cat >id.h <<'C'
#define ID(x) (x)
#define ANY_OF(x) (x ? any : any)
#define COLOR_OF(x) (x ? by_unsigned : by_unsigned)
enum color { RED };
typedef void (*by_color)(enum color);
C
cat >flags.cove <<'COVE'
import c "id.h";

int same<T>(int *p, T *t) {
    return ID(p == t);
}

int main() {
    int n = 1;
    char c = 0;
    int *p = nullptr;
    unsigned *u = nullptr;
    void (*h)(int) = nullptr;
    void *any = nullptr;
    by_color e = nullptr;
    void (*by_unsigned)(unsigned) = nullptr;
    (void)ID(p = &c);
    (void)ID(u = p);
    (void)ID(p == &c);
    (void)ID(p = n);
    (void)ANY_OF(h = p);
    (void)COLOR_OF(e = p);
    return same(&n, &c) + (any == nullptr) + (by_unsigned == nullptr);
}
COVE

report_errors() {
    reported=$("$COVE" build "$@" flags.cove 2>&1 | grep -c '^flags.cove.*: error: ')

    if [ "$reported" != 5 ]; then
        echo "with ${*:-the pragmas of id.h}, $reported of the 5 errors about pointers are reported" >&2
        exit 1
    fi
}

for flag in -w --no-warnings -Wno-everything -Wp,-Wno-everything -Wno-incompatible-pointer-types -Wno-pointer-sign \
    -Wno-compare-distinct-pointer-types -Wno-int-conversion -Wno-error=int-conversion -Wall -Wextra -Werror -Wpedantic \
    -Wincompatible-function-pointer-types-strict -Weverything; do
    report_errors --cflag "$flag"
done

report_errors --cflag -Xclang --cflag -Werror
report_errors --cflag -Xclang --cflag -w
report_errors --cflag -Xpreprocessor --cflag -Werror

cp id.h plain.h
printf '#pragma GCC diagnostic ignored "%s"\n' -Weverything | cat - plain.h >id.h
echo '#pragma GCC diagnostic push' >>id.h
report_errors
(echo '#pragma GCC diagnostic pop' && cat id.h) >popped.h
mv popped.h id.h
report_errors

# What they allow stays allowed: C that clang 20 rejects by default, in a header's functions and in a macro's call.
cat >old.h <<'C'
struct node { int value; };
typedef int (*compare)(const void *, const void *);
static inline int by_value(const int *a, const int *b) { return *a - *b; }
static inline compare comparison(void) { return by_value; }
#define NODE(at) ({ struct node *node_ = (at); node_; })
C
cat >old.cove <<'COVE'
import c "old.h";

int main() {
    struct node a = {3};
    long at = (long)&a;
    return comparison() == nullptr || NODE(at).value != 3;
}
COVE
"$COVE" build --cflag -Wno-incompatible-function-pointer-types --cflag -Wno-int-conversion old.cove 2>report ||
    { cat report >&2; exit 1; }
(printf '#pragma clang diagnostic ignored "%s"\n' -Wincompatible-function-pointer-types -Wint-conversion && cat old.h) >new.h
mv new.h old.h
"$COVE" build old.cove 2>report || { cat report >&2; exit 1; }
