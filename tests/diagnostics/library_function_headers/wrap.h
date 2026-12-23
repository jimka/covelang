// Reaches the C library's unistd.h, which declares vfork only under a feature macro, as _DEFAULT_SOURCE, which this
// test's flags undefine.
#include <unistd.h>
