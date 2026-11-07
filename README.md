# Cove

A C dialect: C23 with modules, methods and traits, auto-deref on `.`, struct composition, and must-use return values. Everything lowers to plain C.

- [Language specification](docs/spec.md)
- [A Tour of Cove](docs/tour.md)

Status: early scaffold. `cove` compiles modules and the C23 core to C, auto-derefs `.` on pointers, warns about ignored results, and hands the result to a C compiler. Impl blocks, traits and composition are not implemented yet.

```
make                          # builds build/debug_checked/cove
make test                     # runs tests/run.sh
build/debug_checked/cove run tests/run/shapes/main.cove
```
