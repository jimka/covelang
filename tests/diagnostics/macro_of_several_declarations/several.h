#define REDEFINED 0
#undef REDEFINED
#define REDEFINED int a; int
#define END ;
#define JOINED int a END int
#define DIGRAPHS int a; struct <% int q; %> b; int
#define UNNAMED struct { int a; } END int
#define LIST int a,
