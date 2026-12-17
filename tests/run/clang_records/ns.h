#ifndef NS_H
#define NS_H
/* clang declares struct __NSConstantString_tag itself; C source reaches it only through clang's __NSConstantString */
typedef typeof(*(__NSConstantString *)0) ns_tag_t;
#define ID(x) x
#define NS_LENGTH (ns.length)
#define ns_count length
long ns_length(ns_tag_t *p);
#endif
