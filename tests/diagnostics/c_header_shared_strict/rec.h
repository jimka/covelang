// A guarded header that includes rec_back.h, which includes it back: the preprocessor opens a second, empty entry of
// rec.h inside the first, and the first's later #include lines still belong to the first.
#ifndef REC_H
#define REC_H

#include "rec_back.h"
#include "_rec_z.h"
#include "_rec_zz.h"

int rec_value(void);

#endif
