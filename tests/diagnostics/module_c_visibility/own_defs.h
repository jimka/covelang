#define OWN_SIZE 4
#ifdef OWN_BIG
#define OWN_LEN 64
#else
#define OWN_LEN 16
#endif
#define own_twice(x) (2 * (x))
#define own_pick(x) (x)
// It pastes its argument into a name, so C cannot type a call with stand-ins (spec 2.4).
#define own_ref(name) own_##name
