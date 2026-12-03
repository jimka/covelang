// The header module low imports, for the module_c_visibility test: it includes a public file, low_part.h.
#ifndef LOW_H
#define LOW_H

#include "low_part.h"

struct low_pt { int x; };
typedef struct low_pt low_pt_t;
struct low_box { struct low_inner { int y; } inner; };
struct low_opaque;
union low_u { int a; };
enum low_e { LOW_A };
struct __low_reserved { int z; };
int low_value(void);
int low_scaled(int v);
#define low_scaled(v) (4 * (v))
#define LOW_LIMIT 3

#endif
