struct P {
    int v;
};

typedef struct P Thing;
#define Thing(x) ((struct P){ (x) })
