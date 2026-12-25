// fileload.h - from a file into memory: weights, datasets. Module: osbypass.
//
// The fastest copy is none. map_file() uses the pages of the page cache as memory: from the second start of a program on, its weights are there at once.
// load_file() is for data that must end up at a given address.
//
// Not used, although it is often recommended: O_DIRECT with io_uring. Four threads that read() reach the same speed [1 GB in 306 ms, both], and afterwards the
// file is in the page cache, so that the next start does not need the disk at all.
#pragma once
#include <cstddef>
#include <cstdint>

namespace gw::os {

// Runs fn(ctx, i) for all i in [0, n), on several threads if possible, and waits. rt::parallel_for fits behind it. Null: this thread does it.
using ParallelFor = void (*)(uint32_t n, void (*fn)(void* ctx, uint32_t i), void* ctx);

// Maps [offset, offset + bytes) of a regular file; the address equals the offset modulo 4096. Writing is allowed and stays private: the file does not change, a
// first write copies one page of 4 KB. Reading is as fast as from ordinary memory once a page is there. With `parallel`, everything has been read when this
// returns, and causes no more page faults. Without, it returns at once and pages arrive when they are touched, which is slower in total if the disk has to read.
// The usual conditions of mmap apply: whoever overwrites the file in place changes pages that were not written here, and whoever truncates it causes SIGBUS.
// Null and errno on failure, EIO if the file is too short.
void* map_file(int fd, uint64_t offset, size_t bytes, ParallelFor parallel = nullptr);
void unmap_file(void* p, size_t bytes);

// Reads [offset, offset + bytes) of fd to dst. Any alignment. 0 or an errno value; EIO also if the file is too short, and then dst is undefined.
int load_file(int fd, uint64_t offset, void* dst, size_t bytes, ParallelFor parallel = nullptr);

}  // namespace gw::os
