// Uses strlen in an inline function's body without including <string.h>: it relies on an import of its module.
static inline int inl_length(void) {
    return (int)strlen("ab");
}
