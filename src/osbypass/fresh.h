// fresh.h - memory that nobody has written yet. Module: osbypass.
//
// cudaMalloc followed by cudaMemset(p, 0, n) zeroes everything twice: the kernel does it when a page is touched first, then the fill does it again. A page that does
// not exist yet reads as zero, so there is nothing to do, and the page table knows.
#pragma once
#include <cstddef>

namespace gw::os {

// True: every byte of [p, p + bytes) is zero, because none of its pages exists yet, neither in memory nor in swap. False: unknown. Only for anonymous private
// memory, like that of the arena: absent pages of a file mapping are not zero. Costs well under a microsecond for 2 MB [see bench_osbypass fresh]. The caller
// guarantees that nobody writes meanwhile; reading and prefault_step() are harmless.
bool reads_as_zero(const void* p, size_t bytes) noexcept;

}  // namespace gw::os
