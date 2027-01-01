#!/usr/bin/env bash
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Tests protoc-gen-cove: tests/protoc_gen_cove.sh COVE WORK PART [FLAG ...], from the repository's root. It builds the
# plugin with COVE in WORK, a new directory for each part, and ends with status 1 after the first part of it that is
# wrong. FLAGs are for every build. The parts:
#
#   recordings    the recorded requests give the checked-in modules, wrong requests give their errors, and the modules
#                 are formatted and without warnings
#   '<set> ...'   protoc gives the checked-in modules of those sets of tools/protoc-gen-cove/generate.sh

set -Eeuo pipefail    # -E, so that the trap reports a line in a function too
trap 'echo "tests/protoc_gen_cove.sh: failed at line $LINENO" >&2' ERR

COVE=$1
work=$2
part=$3
shift 3

project=tools/protoc-gen-cove
mkdir -p "$work/plugin"
cp -r $project/cove.project $project/source "$work/plugin/"
(cd "$work/plugin" && "$COVE" build --release -Werror --warn-unused-imports "$@")
plugin=$work/plugin/build/release/protoc-gen-cove

if [ "$part" != recordings ]; then
    $project/generate.sh "$plugin" "$work/out" $part    # unquoted on purpose: it holds one or more names

    while read -r module; do
        cmp "$work/out/$module" "$module"
    done < <(cd "$work/out" && find . -name '*.cove')

    exit
fi

cp tests/protobuf/unpack.cove "$work/plugin/source/"
"$COVE" build "$work/plugin/source/unpack.cove" -d "$work/unpack-c" -o "$work/unpack" -Werror "$@"

# expect TEXT: the plugin answers $work/request with status 0 and a response that unpack prints as TEXT.
expect() {
    "$plugin" <"$work/request" >"$work/response"
    "$work/unpack" <"$work/response" >"$work/answer"
    diff <(echo -n "$1") "$work/answer"
}

# modules SET DIRECTORY NAME...: the recording of SET gives the files NAME, as they are below DIRECTORY.
modules() {
    local set=$1 directory=$2 name
    shift 2
    cp "tests/protobuf/$set.request" "$work/request"
    expect "$(printf '%s\n' "$@")"$'\n'

    for name; do
        "$work/unpack" "$name" <"$work/response" | diff "$directory/$name" -
        "$COVE" check --root "$directory" -Werror --warn-unused-imports "$directory/$name" >/dev/null
        "$COVE" fmt --check --root "$directory" "$directory/$name"
    done
}

modules schema $project/source schema.cove
modules fixtures tests/std/source protobuf/{shop,old,kinds}.cove
modules editions tests/std/source protobuf/{switch_,awkward}.cove

# fails CMD...: CMD ends with a status other than 0. A `!` before a command would not end this script.
fails() {
    if "$@"; then
        return 1
    fi
}

# altered SET SCRIPT TEXT: the recording of SET, changed by the sed SCRIPT, gives TEXT. The bytes are no text, so LC_ALL
# is C, and a replacement is as long as what it replaces, as the lengths before both stay.
altered() {
    LC_ALL=C sed "$2" "tests/protobuf/$1.request" >"$work/request"
    fails cmp -s "$work/request" "tests/protobuf/$1.request"
    expect "$3"$'\n'
}

altered schema 's/schema\.proto/sche-a.proto/g' 'error: sche-a.proto: a module cannot have the name sche-a'
altered schema 's/schema\.proto/sch__a.proto/g' 'error: sch__a.proto: a module cannot have the name sch__a'
altered schema '0,/schema\.proto/s//other1.proto/' 'error: other1.proto: the request does not describe the file'
altered schema 's/proto3/proto9/' 'error: schema.proto: this plugin does not know the edition of the file'
# In the options of Owner's `name`: the features (field 21), and in them field_presence (1), LEGACY_REQUIRED (3).
altered editions 's/\xaa\x01\x02\x08\x03/\xaa\x01\x02\x08\x04/' \
    'error: protobuf/awkward.proto: a feature has a value that this plugin does not know'
altered editions 's/\.Switch/.Swatch/' \
    'error: protobuf/awkward.proto: this plugin does not know the type of the field .Awkward.switch'
# In Names: field 1 has the name that field 2, a keyword, would get. A name's tag, 0x0a, is a line's end to sed.
altered editions 's/a__b/if_2/; s/^\x02_1/\x02if/' \
    'error: protobuf/awkward.proto: no name is left for the field .Names.if'

# A comment with carriage returns, which Cove does not take, as in a file with lines that end in CRLF.
altered schema 's/ CodeGeneratorRequest\./\rCodeGen\rratorRequest\r/; s/ FileOptions\./ FileOptions\r/' schema.cove
"$work/unpack" schema.cove <"$work/response" >"$work/module"
fails grep $'\r' "$work/module"
grep -q '^ \* CodeGen ratorRequest$' "$work/module"

{ cat tests/protobuf/schema.request; printf '\x12\x06tables'; } >"$work/request"
expect $'error: unknown parameter: tables\n'

: >"$work/request"
expect ''

echo garbage >"$work/request"
fails "$plugin" <"$work/request" >"$work/response" 2>"$work/message"
[ ! -s "$work/response" ]
grep -q 'no CodeGeneratorRequest, at byte ' "$work/message"

# The words that the plugin never gives a declaration are those that the lexer does not take for a name, but for those
# with an `_` in front or a `__`, which no name of a generated module has.
words() { grep -oE '"[A-Za-z][A-Za-z0-9_]*"' | grep -v __ | sort -u; }
diff <(sed -n '/ KEYWORDS = /,/^});/p; / UNSUPPORTED_WORDS = /,/^});/p' src/lex/lexer.cpp | words) \
    <(sed -n '/ KEYWORDS\[\] = /,/^};/p' $project/source/names.cove | words)
