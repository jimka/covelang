// The header mid.cove imports, for the c_header_strict test: it includes a public header and two private files.
#ifndef OUTER_H
#define OUTER_H

#include "inner.h"
#include "bits/outer_part.h"
#include "_outer_detail.h"

int outer_value(void);
#define OUTER_LIMIT 7
struct Deep { int deep_field; };
struct Deep *deep_get(void);

#endif
