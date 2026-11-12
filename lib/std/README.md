# The Cove standard library

Each `.cove` file here is a module named `std::<path>`: `lib/std/io.cove` is `std::io` (spec 2.6). `lib/` is the
system directory, installed as `<prefix>/lib/cove/`. `make` links `build/lib/cove` to it, so the compiler built in
this repo finds these modules without `COVE_HOME`.
