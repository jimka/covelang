# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# outer.h includes the public inner.h and the private bits/part.h (spec 2.4).
mkdir -p source/bits
printf '#include "inner.h"\n#include "bits/part.h"\n' >source/outer.h
printf 'struct Inner { int x; };\nstruct Inner *inner_make(void);\n' >source/inner.h
printf 'struct Inner *part_make(void);\n' >source/bits/part.h
printf 'import c "outer.h";\n' >source/outer.cove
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
