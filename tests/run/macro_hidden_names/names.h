struct packet { char bytes[5]; };
typedef struct { char bytes[7]; } wire_size;
enum { wire_KIND = 7 };

#define SIZE_OF(name) sizeof(name##_size)
#define KIND_OF(name) name##_KIND
#define TAG_SIZE(name) sizeof(struct name)
#define PASSED(name) SIZE_OF(name)
