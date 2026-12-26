// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

namespace cove {

/**
 * Ask the kernel to back the heap with huge pages, before the program allocates much.
 *
 * A check touches its heap once and keeps nearly all of it, so with 4 KB pages about a sixth of its time goes to page
 * faults. Where huge pages are off the heap is backed as before, and under a limit on address space this does nothing.
 */
void use_huge_pages();

}  // namespace cove
