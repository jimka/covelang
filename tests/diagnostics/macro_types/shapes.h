#define BUFFER(n) struct { int len; char bytes[n]; }
#define SIZED(T) struct { char d[sizeof(T)]; }
#define PAIR(A, B) struct { A first; B second; }
#define NAMED(tag, T) struct tag { T x; }
