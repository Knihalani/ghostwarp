#include "base/status.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "base/env.h"
#include "base/types.h"

namespace gw {
namespace {
thread_local std::string t_detail;
}  // namespace

void set_error_detail(std::string_view text) { t_detail.assign(text); }
gwResult set_error(const Error& e) { t_detail = e.detail; return e.code; }
std::string_view error_detail() { return t_detail; }

void internal_error(const char* file, int line, const char* what) {
  std::fprintf(stderr, "ghostwarp: internal error at %s:%d: %s\n", file, line, what);
  std::abort();
}

bool log_enabled(int level) { return level <= config().log; }
void log(int level, const char* fmt, ...) {
  if (!log_enabled(level)) return;
  char buf[2048];
  int n = std::snprintf(buf, sizeof buf, "ghostwarp: ");
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf + n, sizeof buf - n - 1, fmt, ap);
  va_end(ap);
  std::strcat(buf, "\n");
  std::fputs(buf, stderr);  // one call, so lines of different threads do not mix
}

uint64_t hash_bytes(const void* p, size_t n, uint64_t seed) {
  const auto* b = static_cast<const unsigned char*>(p);
  uint64_t h = hash_combine(seed, n);
  for (; n >= 8; n -= 8, b += 8) { uint64_t w; std::memcpy(&w, b, 8); h = hash_combine(h, w); }
  if (n) { uint64_t w = 0; std::memcpy(&w, b, n); h = hash_combine(h, w); }
  return h;
}

}  // namespace gw
