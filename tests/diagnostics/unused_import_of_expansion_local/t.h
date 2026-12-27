struct rec { int x; };
typedef struct rec rec_t;
static inline rec_t make_rec(void) { return (rec_t){ 1 }; }
