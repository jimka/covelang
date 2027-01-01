# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# The warnings of cove check at functions without a doc comment (docs/build/projects.md, warn_missing_docs): methods and
# a trait's functions too, but not `main`, a type, a variable, a trait impl's function, which has the trait's, or a
# function of std.
# test_index_missing.sh checks their fixes.

mkdir -p alone app/source
cat >alone/main.cove <<'COVE'
import std::io;
import shapes;

struct Square {
    int side;
}

trait Area {
    /** The area. */
    int area() const;
    int corners() const;
}

impl Square {
    Square grown(int by) const {
        return (Square){ self.side + by };
    }

    int main() const {
        return self.side;
    }

    /** The square of side 1. */
    static Square unit() {
        return (Square){ 1 };
    }
}

impl Area for Square {
    int area() const {
        return self.side * self.side;
    }

    int corners() const {
        return 4;
    }
}

int limit = 3;

int (*chosen)(int) = nullptr;

static T first<T>(T a, T b) {
    return sizeof(a) > 0 ? a : b;
}

// A line comment directly above is a doc comment.
static int above() {
    return 1;
}

static int beside() {    // So is one on the signature's line.
    return 2;
}

/** Not directly above. */

static int apart() {
    return 3;
}

int main() {
    Square s = Square::unit().grown(first(limit, 2));
    io::printf("%d %d\n", s.area() + s.corners(), above() + beside() + apart() + shapes::sides());

    return chosen != nullptr;
}
COVE
cat >alone/shapes.cove <<'COVE'
int sides() {
    return 4;
}
COVE
cat >expected.txt <<'TEXT'
main.cove:11:9: warning: 'corners' has no doc comment (warn_missing_docs)
main.cove:15:12: warning: 'grown' has no doc comment (warn_missing_docs)
main.cove:19:9: warning: 'main' has no doc comment (warn_missing_docs)
main.cove:43:10: warning: 'first' has no doc comment (warn_missing_docs)
main.cove:58:12: warning: 'apart' has no doc comment (warn_missing_docs)
shapes.cove:1:5: warning: 'sides' has no doc comment (warn_missing_docs)
TEXT

# missing CMD...: CMD's warnings about doc comments; any other diagnostic is printed too.
missing() {
    "$@" 2>&1 >/dev/null | grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' || true
}

# A single file: on by default, off with the option.
(cd alone && missing "$COVE" check main.cove) | diff - expected.txt
[ -z "$(cd alone && missing "$COVE" check --no-warn-missing-docs main.cove)" ]
(cd alone && fails "'sides' has no doc comment (warn_missing_docs) [-Werror]" "$COVE" check -Werror main.cove)

# Only a check warns.
[ -z "$(cd alone && missing "$COVE" build -Werror main.cove -o main)" ]
fails "'--no-warn-missing-docs' belongs to 'cove check'" "$COVE" build --no-warn-missing-docs alone/main.cove

# A project: on by default, off by its key or the option, and beside an error.
cp alone/*.cove app/source
printf '[project]\nname = "app"\n' >app/cove.project
(cd app && missing "$COVE" check) | diff - <(sed 's|^|source/|' expected.txt)
[ -z "$(cd app && missing "$COVE" check --no-warn-missing-docs)" ]
sed -i 's/return 4;/return four;/' app/source/shapes.cove
(cd app && missing "$COVE" check) | grep -F "'four' is not declared" >/dev/null
(cd app && missing "$COVE" check) | grep -F "'sides' has no doc comment" >/dev/null
sed -i 's/return four;/return 4;/' app/source/shapes.cove
printf '\n[build]\nwarn_missing_docs = false\n' >>app/cove.project
[ -z "$(cd app && missing "$COVE" check)" ]

# A new project has none.
"$COVE" init fresh >/dev/null
[ -z "$(cd fresh && missing "$COVE" check)" ]
