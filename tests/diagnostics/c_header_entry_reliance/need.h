// Entered once per #include, as clang's stddef.h with its __need_ macros: declares need_x, which uses its includer's
// lower_t, only for an includer that defines NEED_X first.
#ifdef NEED_X
lower_t need_x(void);
#endif
#undef NEED_X
