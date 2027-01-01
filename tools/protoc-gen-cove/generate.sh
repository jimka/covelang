#!/usr/bin/env bash
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Generates the modules that the repository holds: tools/protoc-gen-cove/generate.sh PLUGIN OUT [SET ...]
#
# OUT is laid out as the repository, so OUT `.` renews the checked-in files. Each set is one run of protoc, whose
# request to PLUGIN is recorded as OUT/tests/protobuf/<set>.request: tests/protoc_gen_cove.sh feeds it to the plugin
# where there is no protoc. The sets, all of them unless named:
#
#   schema      the plugin's own request and response
#   fixtures    the schemas of std::protobuf::message's tests
#   editions    the schemas that use an edition, which takes protoc 27

set -euo pipefail

plugin=$(realpath "$1")
mkdir -p "$2"
out=$(realpath "$2")
shift 2
cd "$(dirname "$0")/../.."

command -v protoc >/dev/null || { echo "generate.sh: protoc is not installed, or not on PATH" >&2; exit 1; }

# protoc runs a plugin without arguments, so this one names its files itself.
recorder=$(mktemp)
trap 'rm -f "$recorder"' EXIT
chmod +x "$recorder"

# generate SET DIRECTORY FILES...: the modules of FILES, which lie below DIRECTORY, go below OUT/DIRECTORY.
generate() {
    local set=$1 directory=$2
    shift 2
    mkdir -p "$out/$directory" "$out/tests/protobuf"
    printf '#!/bin/sh\ntee "%s" | "%s"\n' "$out/tests/protobuf/$set.request" "$plugin" >"$recorder"
    protoc --plugin=protoc-gen-cove="$recorder" --cove_out="$out/$directory" -I "$directory" "$@"
}

[ $# -gt 0 ] || set -- schema fixtures editions

for set; do
    case $set in
    schema) generate schema tools/protoc-gen-cove/source schema.proto ;;
    fixtures) generate fixtures tests/std/source protobuf/{shop,old,kinds}.proto ;;
    editions) generate editions tests/std/source protobuf/{awkward,switch}.proto ;;
    *) echo "generate.sh: there is no set '$set'" >&2; exit 2 ;;
    esac
done
