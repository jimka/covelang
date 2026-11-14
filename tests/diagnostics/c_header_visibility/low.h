// A C header for the c_header_visibility test, imported by low.cove only.
#ifndef LOW_H
#define LOW_H

typedef int __low_word;  // reserved for the implementation: not visible, but low_word's type is still int
typedef __low_word low_word;

typedef struct Pt {
    int x;
    low_word w;
} Pt;

Pt *low_pt(void);
Pt *low_shadowed(void);
Pt *__low_internal(void);  // reserved: hidden from Cove, passed to C when used

#endif
