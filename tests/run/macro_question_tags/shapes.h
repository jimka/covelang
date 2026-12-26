#define BUFFER(n) struct { int len; char bytes[n]; }
#define PAIR(A, B) struct { A first; B second; }
#define SAME(x) (x)
#define ITEM(p, i) ((p)[(i)])
