// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "support/heap.h"

#include <malloc.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

#include <cstdint>
#include <cstdlib>

namespace cove {

void use_huge_pages() {
#if !__has_feature(address_sanitizer)
    // How far the heap grows at once: address space, of which only what is touched takes memory. More than the 220 MB
    // that a check of all of std's tests uses; 64 MB gained less there, and 512 MB no more.
    constexpr int HEAP_GROWTH = 256 << 20;

    // Blocks up to this size come from the heap and not from a mapping of their own; the largest that glibc accepts.
    constexpr int LARGEST_HEAP_BLOCK = 32 << 20;

    // More than the heap can hold unused when `main` starts (glibc returns what passes 128 KB), so that it must grow.
    constexpr size_t FIRST_BLOCK = 1 << 20;

    rlimit space;

    // Under a limit on address space, what the heap reserves would be missing elsewhere.
    if (getrlimit(RLIMIT_AS, &space) != 0 || space.rlim_cur != RLIM_INFINITY) {
        return;
    }

    mallopt(M_TOP_PAD, HEAP_GROWTH);
    mallopt(M_MMAP_THRESHOLD, LARGEST_HEAP_BLOCK);

    const auto page = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
    const uintptr_t start = (reinterpret_cast<uintptr_t>(sbrk(0)) + page - 1) / page * page;
    void *volatile block = std::malloc(FIRST_BLOCK);  // volatile: the compiler may drop a malloc that is only freed
    const auto end = reinterpret_cast<uintptr_t>(sbrk(0));

    if (end > start) {
        madvise(reinterpret_cast<void *>(start), end - start, MADV_HUGEPAGE);
    }

    std::free(block);
#endif
}

}  // namespace cove
