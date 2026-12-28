struct pt { int x; int y; };
#define MANY 1, 2, 3
#define PAIR 1, 2
#define ENTRY(x) { #x, x }
#define TWICE(x) x, x
#define PT(a) { a, a }
#define VERSION "1.2"
#define CALLS twice(1), 2
#define CALLBACK on_event
struct packet { char payload[4]; };
#define PAYLOAD_SIZE sizeof(((struct packet *)0)->payload)
#define BOTH name(), name()
#define CALL_IT(n) (cove_twice(n))
