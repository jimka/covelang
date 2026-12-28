#define A_POP _Pragma("pack(pop)")
#define PAIR_SIZE sizeof(struct { char a; int b; })
#define QUIET_SIZE sizeof(struct { _Pragma("clang diagnostic push") char a; int b; _Pragma("clang diagnostic pop") })
#pragma pack(push, 2)
