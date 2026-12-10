// Declares struct polygon, and defines it only where lower.h defined LOWER_EXTRA first: read alone, the tag is
// incomplete, so a module that uses its members relies on lower.h.
struct polygon;
#ifdef LOWER_EXTRA
struct polygon {
    int corners;
};
#endif
int polygon_corners(const struct polygon *p);
