#define push 1
#define pop 7
#define A_PACK _Pragma("pack(1)")
#define PAIR_SIZE sizeof(struct { char a; int b; })
#define QUIET_SIZE sizeof(struct { _Pragma("clang diagnostic ignored \"-Wall\"") char a; int b; })
#define PUSHED (push + pop)
