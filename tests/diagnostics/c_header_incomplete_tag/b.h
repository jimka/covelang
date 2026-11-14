// A C header for the c_header_incomplete_tag test: it defines struct foo, which a.h only declares.
struct bar { int y; };
struct foo { struct bar *inner; };
