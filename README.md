# Cove

A C dialect: C23 with modules, methods and traits, auto-deref on `.`, struct composition, must-use return values and multiple return values. Everything lowers to plain C.

- [Language specification](docs/spec.md)
- [A Tour of Cove](docs/tour.md)
- [Building Cove programs](docs/build.md)

Status: early scaffold. `cove` compiles modules, impl blocks, traits, struct composition, multiple return values and the C23 core to C, auto-derefs `.` on pointers, warns about ignored results, and hands the result to a C compiler.

```
make                          # builds build/debug_checked/cove
make test                     # runs tests/run.sh
make PROFILE=release install  # installs /usr/local/bin/cove and the standard library; set PREFIX to change
build/debug_checked/cove run tests/run/shapes/main.cove
```

A program with several files is a project ([Building Cove programs](docs/build.md)):

```
export PATH="$PWD/build/debug_checked:$PATH"
cove init hello && cd hello && cove run
```
