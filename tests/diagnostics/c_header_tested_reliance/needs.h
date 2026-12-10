// Declares extra_value only where lower.h defined LOWER_EXTRA first, so it relies on lower.h.
#ifdef LOWER_EXTRA
int extra_value(void);
#endif
int needs_value(void);
