// A C header for the c_header_name_list run test: reserved names that lw.cove lists.
typedef struct LwPt {
    int x;
} LwPt;

static inline LwPt *__lw_get(void) {
    static LwPt point = {12};

    return &point;
}

#define __LW_MAX 5
