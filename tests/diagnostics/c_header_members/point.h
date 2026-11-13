// A C header for the c_header_members test: a struct, a typedef-named anonymous struct, a member reached through a
// macro, as POSIX does for `sa_handler` and `st_mtime`, and an unused static function, which -Wall -Werror reports
// only in C that does not use it.
typedef struct Point {
    int x;
    struct {
        int raw;
    } inner;
} Point;

#define alias inner.raw

typedef struct {
    int quot;
} Anon;

Anon make_anon(void);

static int unused_helper(void) {
    return 1;
}
