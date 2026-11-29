# Generic C names

`[[export("c_name")]]` prefixes copies and instances; a nested instance ends in `_end`.

## Decisions

Generic C names (spec 3.6, 8.5, user decisions 2026-11-22): `[[export("c_name")]]` on a generic sets the prefix of the C names of both its outputs, a generic function's copies (`c_name__int`, still `static` in each module) and a generic struct's instances (`struct c_name__int` in `cove_types.h`, usable from C), the attribute following `struct` as C places a struct's attributes; an instance inside another mangled form ends in `_end` (`part_form` in `src/sema/types.cpp`), so `Box<P> *` (`…Box__P_end_ptr`) and `Box<P *>` (`…Box__P_ptr`) differ in impl symbols, copy names and instance names.
