#define FORI(i, n) for (int i = 0; i < (n); i++)
#define FORB(i, n) \
    int i##_e = (n); \
    for (int i = 0; i < i##_e; i++)
#define WHILEP(p) while ((p) != 0)
#define REG(n) regs[n]
