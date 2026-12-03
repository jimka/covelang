#ifndef STAMP_H
#define STAMP_H
struct stamp {
    long tv_sec;
};
struct file_times {
    struct stamp st_mtim;
};
#define st_mtime st_mtim.tv_sec
#endif
