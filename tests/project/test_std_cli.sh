# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# parse picks the stream and the exit status; tests/std/source/cli/parser_test.cove checks the texts.
cat >greet.cove <<'COVE'
import std::cli::parser { Item, Parser, Str };
import std::list { List };
import std::mem;

int main(int argc, char **argv) {
    int times = 1;
    List<Str> names = List<Str>::make(&mem::failing);
    Item items[] = { Item::option("-n", &times, "N", "how many times"), Item::repeated("--name", &names) };
    Parser greet = { .name = "greet", .about = "Greets.", .items = items };
    int status, bool run = greet.parse(argc, argv);

    return run ? 10 + times : status;
}
COVE
"$COVE" build greet.cove -o greet

# ends STATUS STDOUT STDERR ARGS...: greet ARGS must end with STATUS and print exactly these texts.
ends() {
    local status=0 want=$1 out=$2 err=$3
    shift 3
    ./greet "$@" >out.txt 2>err.txt || status=$?

    if [ "$status" != "$want" ] || [ "$(cat out.txt)" != "$out" ] || [ "$(cat err.txt)" != "$err" ]; then
        printf 'greet %s ended with %s and printed:\n%s\n%s\n' "$*" "$status" "$(cat out.txt)" "$(cat err.txt)" >&2
        return 1
    fi
}

help='usage: greet [options]

Greets.

options:
  -n N              how many times
  --name VALUE
  -h, --help        print this help'
ends 0 "$help" '' --help
ends 0 "$help" '' -n 2 -h
ends 2 '' "greet: '-n' needs a value
try 'greet --help'" -n
ends 1 '' "greet: '--name' cannot take 'Ada': out of memory" --name Ada
ends 13 '' '' -n 3

# declared ITEMS: writes mistake.cove, a program with ITEMS that is run without arguments.
declared() {
    cat >mistake.cove <<COVE
import std::cli::parser { Item, Parser, Str };

enum Mode {
    FAST,
}

int main(int argc, char **argv) {
    [[maybe_unused]] bool quiet = false;
    [[maybe_unused]] double scale = 1;
    [[maybe_unused]] Mode mode = FAST;
    Item items[] = { $1 };
    Parser tool = { .name = "tool", .about = "", .items = items };
    int status, bool run = tool.parse(argc, argv);

    return run ? 0 : status;
}
COVE
}

# mistaken ITEMS MESSAGE: a debug build must name the item, then fail its assertion; NDEBUG drops the check.
mistaken() {
    declared "$1"
    "$COVE" build mistake.cove -o mistake
    fails "std::cli::parser: $2" ./mistake
    [[ $stderr == *"is_well_declared"* ]]
    "$COVE" build mistake.cove -o mistake --cflag -DNDEBUG --cflag -Werror --cflag -Wall --cflag -Wextra
    ./mistake >out.txt 2>&1
    test ! -s out.txt
}

mistaken 'Item::flag("--quiet", &quiet), Item::option("-q --quiet", &scale)' "'-q --quiet' is declared twice"
mistaken 'Item::option("--scale", &scale, .commands = "init")' "'--scale' is for a command not declared"
mistaken 'Item::flag("quiet", &quiet)' "'quiet' is an option whose name does not start with '-'"
mistaken 'Item::flag("--help", &quiet)' "'--help' is the parser's own"

# A target must be of a type that implements Value, and only repeated and positionals take a list.
declared 'Item::option("--mode", &mode)'
fails "does not satisfy the bound 'Value'" "$COVE" check mistake.cove

cat >list.cove <<'COVE'
import std::cli::parser { Item, Str };
import std::list { List };

Item files_item(List<Str> *files) {
    return Item::positional("files", files);
}
COVE
fails "does not satisfy the bound 'Value'" "$COVE" check list.cove
