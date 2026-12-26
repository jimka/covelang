# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# outer.h includes the public inner.h and the private bits/part.h (spec 2.4).
mkdir -p source/bits
printf '#include "inner.h"\n#include "bits/part.h"\n' >source/outer.h
printf 'struct Inner { int x; };\nstruct Inner *inner_make(void);\n' >source/inner.h
printf 'struct Inner *part_make(void);\n' >source/bits/part.h
printf 'import c "outer.h";\nexport c "outer.h";\n' >source/outer.cove
main='import outer;
int main() { inner_make().nope; return 0; }'
printf '%s\n' "$main" >source/main.cove
member="'struct Inner' has no member named 'nope'"
hidden="'inner_make' is not visible here"

# hides CMD...: with main calling inner_make, CMD must succeed with the warning that inner_make is not visible.
hides() {
    local err
    printf 'import outer;\nint main() { inner_make(); return 0; }\n' >source/main.cove
    err=$("$@" 2>&1 >/dev/null)
    printf '%s\n' "$main" >source/main.cove
    [[ $err == *"$hidden"* ]]
}

# Strict by default: outer.h does not make inner.h's names visible, so inner_make warns (spec 2.4).
hides "$COVE" emit
# Transitive visibility brings inner.h's names, which main sees through outer, so it is typed without a warning.
fails "$member" "$COVE" emit --c-visibility transitive
[[ $stderr != *"$hidden"* ]]

# The project can choose transitive, and the command line wins over it.
printf '[build]\nc_visibility = "transitive"\n' >>cove.project
fails "$member" "$COVE" emit
[[ $stderr != *"$hidden"* ]]
hides "$COVE" emit --c-visibility strict

# A single file does not read cove.project, so it is strict unless the command line says otherwise.
hides "$COVE" emit source/main.cove -d out
fails "$member" "$COVE" emit source/main.cove -d out --c-visibility transitive

# Back to the default: bits/part.h is private, so part of outer.h.
printf '[project]\nname = "app"\n' >cove.project
sed -i 's/inner_make()/part_make()/' source/main.cove
fails "$member" "$COVE" emit

# outer does not export inner.h's names, so outer::inner_make does not resolve.
printf 'import outer;\nint main() { outer::inner_make(); return 0; }\n' >source/main.cove
fails "module 'outer' has no declaration named 'inner_make'" "$COVE" emit

# A module from COVE_PATH is transitive in a strict project, and its importer sees what its header brings.
printf '%s\n' "$main" >source/main.cove
mv source/outer.cove source/outer.h source/inner.h source/bits path/
export COVE_PATH=path
fails "$member" "$COVE" emit

# A strict source-root module with the same header list as the COVE_PATH one does not share its reading, in either
# order: app does not export inner.h's names, outer does.
printf 'import c "outer.h";\n' >source/app.cove
printf 'import app;\nimport outer;\nint main() { outer::inner_make().nope; return 0; }\n' >source/main.cove
fails "$member" "$COVE" emit
printf 'import outer;\nimport app;\nint main() { app::inner_make(); return 0; }\n' >source/main.cove
fails "module 'app' has no declaration named 'inner_make'" "$COVE" emit

# A name of another module's own header that it does not pass on warns with that module and the line to write here; a
# library module, not the user's to edit, gets no `export c` fix (spec 2.2). A name the header would not make visible
# here, as a public file it includes, which strict visibility hides, gets the file's reason instead, whether or not the
# file imports the header itself, since that line would not help (spec 2.4).
printf '#include "wrap_part.h"\nint wrap_value(void);\n' >path/wrap.h
printf 'int part_value(void);\n' >path/wrap_part.h
printf 'import c "wrap.h";\n' >path/wrap.cove
printf 'import wrap;\nint main() { return wrap_value(); }\n' >source/main.cove
"$COVE" emit 2>warnings.txt
grep -qxF "source/main.cove:2:21: warning: 'wrap_value' is not visible here; module 'wrap' imports \"wrap.h\" but does not export it: write 'import c \"wrap.h\";' here (spec 2.2)" warnings.txt
printf 'import wrap;\nint main() { return part_value(); }\n' >source/main.cove
"$COVE" emit 2>warnings.txt
grep -qxF "source/main.cove:2:21: warning: 'part_value' is not visible here: 'wrap_part.h' declares it, which 'wrap.h' includes but does not make visible (spec 2.4)" warnings.txt
printf 'import wrap;\nimport c "wrap.h";\nint main() { return part_value(); }\n' >source/main.cove
"$COVE" emit 2>warnings.txt
grep -qxF "source/main.cove:3:21: warning: 'part_value' is not visible here: 'wrap_part.h' declares it, which 'wrap.h' includes but does not make visible (spec 2.4)" warnings.txt
# Whether writing `import c` helps is judged by this module's reading of the header: here strict visibility gives sx to
# a's x.h line through the header's own name, not to d.h's, which reaches it first (spec 2.4).
mkdir -p path/sub
printf 'int sx(void);\n' >path/sub/x.h
printf '#include "sub/x.h"\n' >path/d.h
printf '#include "sub/x.h"\n' >path/x.h
printf 'import c "d.h";\n' >path/d.cove
printf 'import d;\nimport c "x.h";\n' >path/a.cove
printf 'import a;\nint main() { return sx(); }\n' >source/main.cove
"$COVE" emit 2>warnings.txt
grep -qxF "source/main.cove:2:21: warning: 'sx' is not visible here; module 'a' imports \"x.h\" but does not export it: write 'import c \"x.h\";' here (spec 2.2)" warnings.txt
# X, which wrap.h's sub.h gives by a macro another module's private header defines, is hidden in main's C file and
# visible through the library module, whose own C file reads the other definition: main reads its own, with a warning
# (spec 2.4).
printf '#ifdef WIDE\n#define X 1\n#else\n#define X 2\n#endif\n' >path/sub.h
printf '#include "sub.h"\n' >path/wrap.h
printf 'import c "wrap.h";\nexport c "wrap.h";\n' >path/wrap.cove
printf '#define WIDE\n' >source/wide.h
printf 'import c "wide.h";\n' >source/a.cove
printf 'import a;\nimport wrap;\nint main() { return X - 1; }\n' >source/main.cove
"$COVE" emit 2>warnings.txt
grep -qxF "source/main.cove:3:21: warning: 'X' reads 'X 1' in 'sub.h', not 'X 2' in 'sub.h' as module 'wrap' does: this module's C holds only one of them (spec 2.4)" warnings.txt
"$COVE" run
