// Defines what own.h, needs.h, first.h, shape.h, handle.h, polygon.h and cursor.h test, and the struct shape,
// handle_t and cursor_p that shape.h, handle.h and cursor.h use.
#define LOWER_H
#define COUNT_DEFINED
typedef long count_t;
#define LOWER_EXTRA
struct shape {
    int sides;
};
struct handle {
    int id;
};
typedef struct handle handle_t;
#define HANDLE_T_DEFINED
struct cursor {
    int at;
};
typedef struct cursor *cursor_p;
#define CURSOR_P_DEFINED
int lower_value(void);
