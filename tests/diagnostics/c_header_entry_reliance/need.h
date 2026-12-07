// Entered once per #include, as clang's stddef.h with its __need_ macros: declares need_x only for an includer that
// defines NEED_X first.
#ifdef NEED_X
int need_x(void);
#endif
#undef NEED_X
