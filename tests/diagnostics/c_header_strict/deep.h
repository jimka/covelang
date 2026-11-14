// A public header that outer.h reaches only through its private file _outer_detail.h, for the c_header_strict test.
#pragma once

int deep_value(void);
#define deep_alias deep_field  // a member macro, as POSIX's sa_handler
