#define NAME(p) \
    _Generic((p), struct lib_forward *: "forward", struct lib_alias *: "alias", struct lib_first *: "first", \
        default: "mangled")
