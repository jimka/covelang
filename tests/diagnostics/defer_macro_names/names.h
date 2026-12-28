#include <stdio.h>
#include <strings.h>

#define LENGTH kd
#define TWICE (2 * LENGTH)
#define NOTE(format, ...) fprintf(log_file, "note: " format, __VA_ARGS__)
#define REPEAT(i, n) for (int i = 0, i##_end = (n); i < i##_end; i++)
#define HOLD(x) int *x##_ref = &(x)
#define LINK(n) { .value = (n), .next = first_link }
#define LOG(text) fputs(text, log_file)
#define SIZE_OF(name) sizeof(name##_t)
#define PACKET_SIZE sizeof(struct packet)
#define ITEM_LEN(p) ((p)->len)

#define WORDS(n) ((n) * sizeof(wire_word))
#define RESET(p) ((p)->len = 0)
#define SET(p, field) ((p)->field = 0)
#define SET_INDEX(p) SET(p, index)
#define TAKEN(p, of) ((p)->of##_taken)
#define ENTRY_SIZE sizeof(entry)
#define CLEAR_ALL(p, n) do { for (int index = 0; index < (n); index++) (p)[index].len = 0; } while (0)
#define CLEAR_CELLS do { for (int index = 0; index < 4; index++) cells[index] = 0; } while (0)
#define TOTAL(v) ({ int total = 0; for (int index = 0; index < 4; index++) total += (v)[index]; total; })
#define SWAP(a, b) do { int tmp = (a); (a) = (b); (b) = tmp; } while (0)
#define NOWHERE ((struct point *)0)
#define POINT_SIZE sizeof(struct point)
#define CALL_IT(n) (cove_twice(n))
#define SHAPE_SIZE sizeof(struct shape)
#define READOUT() do { int before = level; int level = 0; (void)(before + level); } while (0)
#define SWAP_ALL do { int *swapped = pair; pair = other; other = swapped; } while (0)
#define SMALLER(a, b) ({ __typeof__(a) _a = (a); __typeof__(b) _b = (b); _a < _b ? _a : _b; })
#define OFFSET(member) __builtin_offsetof(struct list, member)
#define CONTAINER(ptr, type, member) ({ const __typeof__(((type *)0)->member) *inner = (ptr); \
                                        (type *)((char *)inner - __builtin_offsetof(type, member)); })
#define EACH_CELL(at) for (int at = 0; at < cell_count; at++)
#define TICK do { ticks++; } while (0)
#define NEXT() (ticks++)
#define ERROR (*error_place())
#define AS_WIRE(x) ((wire_t)(x))
#define FILLED(x) sizeof((int[]){ [0 ... LAST] = 1 })

extern FILE *log_file;
extern int cells[4];
extern int cell_count;
int *error_place(void);
static int ticks;
enum { LAST = 3 };
typedef long wire_t;
struct packet { int v; };
struct list { int len; int index; int cells_taken; };
typedef int entry;
struct link { int value; struct link *next; };
extern struct link *first_link;
