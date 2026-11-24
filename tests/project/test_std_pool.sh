source "$(dirname "$0")/lib.sh"

# std::pool has nothing to compile, so it adds no C file of its own.
"$COVE" emit "$(dirname "$0")/../run/std_pool/main.cove" -d c
test -e c/main.c
test ! -e c/std__pool.c

# add is written inline, so its copies carry the hint (spec 8.5), which make test cannot see in the run test's output.
grep -q '^\[\[maybe_unused\]\] static inline struct std__pool__Pool__add__int__ret std__pool__Pool__add__int(' c/main.c

# at and remove reject the null handle with Vec::at's assert, in debug builds.
for use in '(void)q.at(none)' 'q.remove(none)'; do
    printf 'import std::pool { Pool, Handle };\n\nint main() {\n    Pool<int> q = {};\n    Handle<int> added, pool::Error e = q.add(1);\n    (void)added;\n\n    if (e.failed()) {\n        return 1;\n    }\n\n    Handle<int> none = {};\n    %s;\n\n    return 0;\n}\n' "$use" >null.cove
    fails "Assertion" "$COVE" run null.cove
done

# A handle is typed: one of another item type does not compile.
printf 'import std::pool { Pool, Handle };\n\nint main() {\n    Pool<int> q = {};\n    Handle<long> other = {};\n    q.remove(other);\n\n    return 0;\n}\n' >typed.cove
fails "incompatible type" "$COVE" build typed.cove -o typed

# Of stdint.h, only uint32_t is passed on.
printf 'import std::pool;\n\npool::int32_t other = 0;\n' >passed_on.cove
fails "int32_t" "$COVE" emit passed_on.cove -d c

# An item aligned above an allocator's blocks does not compile, as in a Vec.
printf 'import std::pool { Pool, Handle };\n\nstruct Wide {\n    alignas(32) char c;\n}\n\nint main() {\n    Pool<Wide> q = {};\n    Handle<Wide> added, pool::Error e = q.add((Wide){});\n    (void)added;\n\n    return e.failed();\n}\n' >wide.cove
fails "static assertion failed" "$COVE" build wide.cove -o wide
