# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# bad SECTION LINE MESSAGE: with LINE as line 4, in [SECTION], building fails with MESSAGE about line 4.
bad() {
    printf '[project]\nname = "app"\n[%s]\n%s\n' "$1" "$2" >cove.project
    fails "cove: error: cove.project:4: $3" "$COVE" build
    [ "$status" -eq 1 ]
}

sections='the sections are [project], [build], [profile.debug], [profile.release] and [pkg.<name>]'
bad build '[profile.fast]' "unknown section [profile.fast]; $sections"
bad build '[pkg.]' "unknown section [pkg.]; $sections"
bad build '[pkg.""]' "unknown section [pkg.\"\"]; $sections"
bad pkg.fake 'libs = []' "unknown key 'libs' in [pkg.fake]"
bad build 'cflag = []' "unknown key 'cflag' in [build]"
bad build 'cflags = "-Wall"' "'cflags' must be a list of strings, like [\"-Wall\"]"
bad build 'c_visibility = "loose"' "'c_visibility' must be \"strict\" or \"transitive\""
bad project 'name = ["x"]' "'name' must be a string, like \"text\""
bad project 'name = demo' "expected a \"string\", a [list], true or false after '='"
bad project 'name = "demo' "missing closing '\"'"
bad project 'name = "a\tb"' "unknown escape '\\t'; only \\\" and \\\\ are allowed"
bad project 'name = "x" y' "unexpected text after the value"
bad build 'cflags = ["a" "b"]' "expected ',' or ']' in the list"
bad build 'cflags = [,]' 'expected a "string" in the list'
bad build 'hello' "expected '[section]' or 'key = value'"
bad profile.release 'lto = "yes"' "'lto' must be true or false"
bad build 'lto = true' "unknown key 'lto' in [build]"
bad profile.release 'lto = truex' "unexpected text after the value"
bad profile.release 'asserts = "no"' "'asserts' must be true or false"
bad build 'asserts = false' "unknown key 'asserts' in [build]"
bad profile.release 'debug_info = "no"' "'debug_info' must be true or false"
bad build 'debug_info = false' "unknown key 'debug_info' in [build]"
bad project 'name = true' "'name' must be a string, like \"text\""
bad build 'cflags = false' "'cflags' must be a list of strings, like [\"-Wall\"]"
bad project 'name = "my app"' \
    "'my app' cannot be a project name; use letters, digits, '_' and '-', and not 'c' or 'obj'"

printf 'name = "x"\n' >cove.project
fails "cove: error: cove.project:1: 'name' must come after a section header such as [project]" "$COVE" build
[ "$status" -eq 1 ]

printf '[project]\r\nname = "app"\r\n' >cove.project
fails "cove: error: 'cove.project' contains a carriage return; it must use LF line endings, not CRLF" "$COVE" build
[ "$status" -eq 1 ]

printf '[build]\n' >cove.project
fails "cove: error: cove.project: missing 'name' in [project]" "$COVE" build
[ "$status" -eq 1 ]

# A repeated key's later value wins.
printf '[project]\nname = "x"\nname = "app"\n' >cove.project
"$COVE"
test -x build/debug/app

# Every key, comments, blank lines, a trailing comment, both escapes and an empty list.
cat >cove.project <<'END'
# The fixture with every setting.

[project]  # the name is required
name = "app"

[build]
cc = "cc"
cflags = ["-DGREETING=\"back\\\\slash\"", "-Wall"]  # a trailing comment
ldflags = []
libs = ["m",]
c_visibility = "transitive"

[profile.debug]
cflags = ["-g"]
ldflags = []
lto = true
asserts = false
debug_info = false

[profile.release]
cflags = []
ldflags = []
lto = false
asserts = true
debug_info = true
END
prints 'back\slash from greet' "$COVE" run
