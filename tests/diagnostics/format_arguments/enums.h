enum shade { LIGHT, DARK };
union both { int i; float f; };
struct bits { unsigned long wide : 20; unsigned long whole; unsigned narrow : 3; };
int traced(const char *format, ...) __attribute__((format(printf, 1, 2)));
#define traced(...) traced_checked(1, __VA_ARGS__)
int traced_checked(int level, const char *format, ...);
int traced_at(int line, const char *format, ...) __attribute__((format(printf, 2, 3)));
#define traced_at(...) traced_at(__LINE__, __VA_ARGS__)
