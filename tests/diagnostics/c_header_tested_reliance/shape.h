// Forward-declares struct shape, which lower.h defines, and tests lower.h's LOWER_H: read alone, it declares the tag
// but not its definition, so a module that uses the tag's members relies on lower.h.
struct shape;
#ifndef LOWER_H
int shape_fallback(void);
#endif
int shape_sides(const struct shape *s);
