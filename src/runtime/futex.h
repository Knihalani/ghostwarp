// futex.h - the one system call that waiting threads sleep in. Private to src/runtime.
#pragma once
#include <linux/futex.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <climits>
#include <cstdint>

namespace gw::rt {

// Returns when woken, when *word != expected, after timeout_ns (0 = never), or for no reason: callers loop.
inline void futex_wait(std::atomic<uint32_t>* word, uint32_t expected, uint64_t timeout_ns = 0) {
  const timespec t{time_t(timeout_ns / 1000000000), long(timeout_ns % 1000000000)};
  syscall(SYS_futex, word, FUTEX_WAIT_PRIVATE, expected, timeout_ns ? &t : nullptr, nullptr, 0);
}
inline void futex_wake(std::atomic<uint32_t>* word, int count = INT_MAX) { syscall(SYS_futex, word, FUTEX_WAKE_PRIVATE, count, nullptr, nullptr, 0); }

}  // namespace gw::rt
