# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# Target files (spec 2.7). The C compiler's answer to -dumpmachine with the build's flags picks the architecture. The
# host's compiler answers for the host; target-cc stands for a compiler of another target, answering with the triple of
# its last --target= flag, and compiles as cc does, without those flags, which gcc rejects.
host=$(uname -m)
other=$([ "$host" = x86_64 ] && echo aarch64 || echo x86_64)
cat >target-cc <<'SH'
#!/bin/sh
triple=$(cc -dumpmachine)
for arg; do
    case $arg in --target=*) triple=${arg#--target=} ;; esac
done
for arg; do
    shift
    case $arg in
    -dumpmachine) echo "$triple"; exit 0 ;;
    --target=*) ;;
    *) set -- "$@" "$arg" ;;
    esac
done
exec cc "$@"
SH
chmod +x target-cc
tcc=(--cc "$PWD/target-cc")
foreign=("${tcc[@]}" --cflag "--target=$other-linux-gnu")

# exits CODE CMD...: CMD must exit with status CODE.
exits() {
    local code=$1 status=0
    shift
    "$@" >/dev/null || status=$?

    if [ "$status" -ne "$code" ]; then
        echo "expected $* to exit with $code, got $status" >&2
        return 1
    fi
}

printf 'int width() { return 8; }\n' >source/group.cove
printf 'int width() { return 16; }\n' >"source/group.$host.cove"
printf 'import group;\n\nint main() { return group::width(); }\n' >source/main.cove
printf 'int main() { return 3; }\n' >"source/main.$host.cove"

# The host's target file replaces group.cove; an entry file has no target file.
exits 16 "$COVE" run
deps=$("$COVE" deps)
[[ $deps == *"group (source/group.$host.cove)"* && $deps == *"main (source/main.cove)"* ]]

# The compiler's answer picks another architecture; it sees the flags in order, the command line's after the
# project's.
[[ $("$COVE" deps "${foreign[@]}") == *"group (source/group.cove)"* ]]
[[ $("$COVE" deps "${foreign[@]}" --cflag "--target=$host-linux-gnu") == *"group (source/group.$host.cove)"* ]]
cp cove.project cove.project.saved
printf '[build]\ncflags = ["--target=%s-linux-gnu"]\n' "$other" >>cove.project
[[ $("$COVE" deps "${tcc[@]}") == *"group (source/group.cove)"* ]]
[[ $("$COVE" deps "${tcc[@]}" --cflag "--target=$host-linux-gnu") == *"group (source/group.$host.cove)"* ]]

# The selected profile's cflags come after [build] cflags, and --release selects the release profile's.
cp cove.project.saved cove.project
printf '[profile.release]\ncflags = ["--target=%s-linux-gnu"]\n' "$other" >>cove.project
[[ $("$COVE" deps "${tcc[@]}") == *"group (source/group.$host.cove)"* ]]
[[ $("$COVE" deps "${tcc[@]}" --release) == *"group (source/group.cove)"* ]]
printf '[build]\ncflags = ["--target=%s-linux-gnu"]\n[profile.debug]\ncflags = ["--target=%s-linux-gnu"]\n' \
    "$other" "$host" >>cove.project
[[ $("$COVE" deps "${tcc[@]}") == *"group (source/group.$host.cove)"* ]]
mv cove.project.saved cove.project

# A single file has only its --cflags.
[[ $("$COVE" deps source/main.cove "${foreign[@]}") == *"group (source/group.cove)"* ]]

# A change of target writes other C under the same names, and changing back compiles nothing.
generated=$(cat build/debug/c/cove-generated)
"$COVE" emit "${foreign[@]}"
grep -q '"source/group.cove"' build/debug/c/group.c
test "$(cat build/debug/c/cove-generated)" = "$generated"
test -z "$(rebuilt "$COVE" build)"
exits 16 "$COVE" run

# A module may have target files only, and is then missing on other targets.
mv source/group.cove "source/group.$other.cove"
[[ $("$COVE" deps "${foreign[@]}") == *"group (source/group.$other.cove)"* ]]
rm "source/group.$host.cove"
fails "cannot find module 'group'" "$COVE" build
fails "is not a valid module name segment" "$COVE" emit "source/group.$other.cove" --root source

# A target file in a later search directory loses to the module's file in the source root.
mkdir -p lib
cp "source/group.$other.cove" "lib/group.$host.cove"
cp "source/group.$other.cove" source/group.cove
[[ $(COVE_PATH=lib "$COVE" deps) == *"group (source/group.cove)"* ]]
rm -r lib source/group.cove

# The system directory's modules have target files too.
printf 'import std::text;\n\nint main() {\n    text::hello();\n\n    return 0;\n}\n' >source/main.cove
cp home/std/text.cove "home/std/text.$host.cove"
[[ $(COVE_HOME=home "$COVE" deps) == *"home/std/text.$host.cove"* ]]

# The header cache follows the target: each file reads its own header, and only must.h's hint must be used.
rm "source/group.$other.cove"
printf '[[nodiscard]] int hint(void);\n' >source/must.h
printf 'int hint(void);\n' >source/plain.h
printf 'import c "plain.h";\n\nint width() { hint(); return 8; }\n' >source/group.cove
printf 'import c "must.h";\n\nint width() { hint(); return 16; }\n' >"source/group.$host.cove"
printf 'import group;\n\nint main() { return group::width(); }\n' >source/main.cove

test "$(warns hint "$COVE" emit)" = yes
test "$(warns hint "$COVE" emit "${foreign[@]}")" = no
test "$(warns hint "$COVE" emit)" = yes
test -s build/debug/c/cove-c-headers.cache
