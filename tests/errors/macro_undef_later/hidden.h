#ifndef HIDDEN_H
#define HIDDEN_H
[[nodiscard]] int hidden_len(int v);
#define hidden_len(v) ((int)sizeof #v)
#endif
