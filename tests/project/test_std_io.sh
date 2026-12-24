# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# std::io's files by path (docs/std/io.md): each of open_file's modes as fopen's, then std::fs's rename and remove,
# each reporting an Error. The WRITE_NEW modes are tested in tests/std/source/fs_test.cove.
cat >source/main.cove <<'COVE'
import std::io;
import std::fs;
import std::string { Str };

/** Print the lines of the file at path, or "missing" when it cannot be opened for reading in mode. */
void show_in(Str path, io::Mode mode) {
    io::File *file, io::Error e = io::open_file(path, mode);

    if (e.failed()) {
        io::write_line("missing");

        return;
    }

    char line[16];

    while (true) {
        Str got, _ = file.read_line(line, sizeof line);

        if (got.len == 0) {
            break;
        }

        io::write(got);
    }

    (void)file.close();
}

/** Print the lines of the file at path, or "missing" when it cannot be opened for reading. */
void show(Str path) { show_in(path, io::READ); }

/** Write text to the file at path, opened in mode. */
void put(Str path, io::Mode mode, Str text) {
    io::File *file, _ = io::open_file(path, mode);
    file.write(text);
    (void)file.close();
}

/** Write text at the start of the file at path, opened in an update mode, then print its lines from the start. */
void update(Str path, io::Mode mode, Str text) {
    io::File *file, _ = io::open_file(path, mode);
    (void)file.seek(0, io::FROM_START);
    file.write(text);
    (void)file.seek(0, io::FROM_START);

    char line[16];

    while (true) {
        Str got, _ = file.read_line(line, sizeof line);

        if (got.len == 0) {
            break;
        }

        io::write(got);
    }

    (void)file.close();
}

int main() {
    show("notes.txt");
    put("notes.txt", io::WRITE, "one\n");
    put("notes.txt", io::APPEND, "two\n");
    show("notes.txt");
    put("notes.txt", io::READ_UPDATE, "ONE\n");
    show("notes.txt");
    put("notes.txt", io::WRITE_BINARY, "three\n");
    show("notes.txt");
    put("notes.txt", io::APPEND_BINARY, "four\n");
    show_in("notes.txt", io::READ_BINARY);
    update("notes.txt", io::WRITE_UPDATE, "w+\n");          // truncates
    update("notes.txt", io::APPEND_UPDATE, "a+\n");         // writes at the end, wherever the stream is
    update("notes.txt", io::READ_UPDATE_BINARY, "R+\n");    // writes over the start
    update("notes.txt", io::APPEND_UPDATE_BINARY, "ab\n");
    update("notes.txt", io::WRITE_UPDATE_BINARY, "wb\n");
    show_in("missing.txt", io::READ_UPDATE_BINARY);         // r+ does not create the file
    io::printf("%d\n", fs::rename("notes.txt", "moved.txt").failed());
    show("notes.txt");
    show("moved.txt");
    io::printf("%d\n", fs::remove("moved.txt").failed());
    io::printf("%d\n", fs::remove("moved.txt").failed());

    return 0;
}
COVE
prints "$(printf 'missing\none\ntwo\nONE\ntwo\nthree\nthree\nfour\nw+\nw+\na+\nR+\na+\nR+\na+\nab\nwb\nmissing\n0\nmissing\nwb\n0\n1')" \
    "$COVE" run
test ! -e missing.txt
test ! -e notes.txt
test ! -e moved.txt
