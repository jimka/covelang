enum c_color { C_RED, C_GREEN };
#define C_ONE ((enum c_color)1)
struct c_box { enum { C_SMALL } kind; };
enum c_big { C_LITTLE = 1, C_LARGE = 3000000000 };
