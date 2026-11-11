source "$(dirname "$0")/lib.sh"

cat >>cove.project <<'END'
[profile.release]
cflags = ["-O2", "-DGREETING=\"release\""]
END
prints "hello from greet" "$COVE" run
prints "release from greet" "$COVE" run --release
test -x build/release/app
prints "cli from greet" "$COVE" run --cflag '-DGREETING="cli"'

cat >cove.project <<'END'
[project]
name = "app"
[build]
cflags = ["-DGREETING=\"file\""]
END
prints "file from greet" "$COVE" run

cat >cove.project <<'END'
[project]
name = "app"
[build]
cc = "nosuchcc"
END
fails "C compiler 'nosuchcc' failed" "$COVE" build
"$COVE" build --cc cc

cat >cove.project <<'END'
[project]
name = "app"
[build]
libs = ["nosuchlib"]
END
fails "nosuchlib" "$COVE" build
