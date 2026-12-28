// Lengths that a Cove declaration, or its module, does not know, but C does; `given` has no definition.
extern int given[3];
extern int aligned_items[17];
extern int tentative[3];

#define ALO(x) [__alignof__(x)] = 1

#define SLOT 2
#define ZEROS 0, 0
#define NULLS nullptr, nullptr

#define COUNTOF(a) (sizeof(a) / sizeof((a)[0]))
