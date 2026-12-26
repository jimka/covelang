#define TWINS struct { struct { int a; } x; struct { char b[3]; } y; }
#define KINDS struct { enum { LOW = 1 } low; enum { HIGH = 5000000000 } high; }

struct held { TWINS t; };
