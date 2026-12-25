// Functions that generated code calls: base/abi.h.
#include <sched.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "base/abi.h"
#include "base/cpu.h"
#include "runtime/arena.h"
#include "runtime/pool_internal.h"

namespace gw {
namespace {

using rt::fault_trap;

// Formats like CUDA's vprintf: `args` is the buffer that the kernel has filled, each argument at its natural alignment, integers of up to 32 bits as 4 bytes,
// floating point as double. Works on any thread and allocates only for long output.
class Formatter {
 public:
  Formatter(const char* format, const void* args) : f_(format), args_(static_cast<const char*>(args)) {}

  // Returns the number of arguments, -1 for a format that is not understood.
  int run(std::string* out) {
    while (*f_) {
      if (*f_ != '%') {
        out->push_back(*f_++);
        continue;
      }
      if (f_[1] == '%') {
        out->push_back('%');
        f_ += 2;
        continue;
      }
      if (!conversion(out)) return -1;
      count_++;
    }
    return count_;
  }

 private:
  template <class T> T next() {
    offset_ = (offset_ + sizeof(T) - 1) / sizeof(T) * sizeof(T);
    T v;
    std::memcpy(&v, args_ + offset_, sizeof v);
    offset_ += sizeof v;
    return v;
  }
  template <class T> void print(std::string* out, const std::string& spec, T v) {
    char small[128];
    const int n = std::snprintf(small, sizeof small, spec.c_str(), v);
    if (n < 0) return;
    if (size_t(n) < sizeof small) {
      out->append(small, size_t(n));
      return;
    }
    const size_t at = out->size();
    out->resize(at + size_t(n) + 1);
    std::snprintf(out->data() + at, size_t(n) + 1, spec.c_str(), v);
    out->pop_back();
  }
  // One conversion: % flags width .precision length letter
  bool conversion(std::string* out) {
    std::string spec(1, *f_++);
    while (*f_ && std::strchr("-+ #0123456789.*", *f_)) {
      if (*f_ == '*') spec += std::to_string(next<int32_t>()), count_++;
      else spec += *f_;
      f_++;
    }
    int longs = 0;
    for (; *f_ && std::strchr("hlLqjzt", *f_); f_++) longs += *f_ == 'l' ? 1 : *f_ == 'h' ? 0 : 2;
    const char letter = *f_;
    if (!letter) return false;
    f_++;
    switch (letter) {
      case 'd': case 'i': case 'u': case 'o': case 'x': case 'X':
        if (longs) print(out, spec + "ll" + letter, next<long long>());
        else print(out, spec + letter, next<int>());
        return true;
      case 'c': print(out, spec + letter, next<int>()); return true;
      case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': print(out, spec + letter, next<double>()); return true;
      case 'p': print(out, spec + letter, next<void*>()); return true;
      case 's': {
        const char* s = next<const char*>();
        print(out, spec + letter, s ? s : "(null)");
        return true;
      }
      default: return false;
    }
  }

  const char* f_;
  const char* args_;
  size_t offset_ = 0;
  int count_ = 0;
};

}  // namespace

extern "C" {

void gw_rt_trap(const GwLaunch*, WorkerCtx*, uint32_t code, uint64_t thread) {
  char text[96];
  std::snprintf(text, sizeof text, "%s in thread %llu", gwErrorString(gwResult(code)), static_cast<unsigned long long>(thread));
  rt::set_trap_text(text);
  rt::abandon(fault_trap(code ? gwResult(code) : GW_ERROR_LAUNCH_FAILURE));
}

void gw_rt_assert(const char* message, const char* file, uint32_t line, const char* function) {
  char text[256];
  std::snprintf(text, sizeof text, "%s:%u: %s: Assertion `%s' failed", file, line, function, message);
  std::fprintf(stderr, "%s.\n", text);  // CUDA prints it as well
  rt::set_trap_text(text);
  rt::abandon(fault_trap(GW_ERROR_ASSERT));
}

void gw_rt_spin(const GwLaunch*, WorkerCtx*) {
  if (const rt::Fault f = rt::Pool::get().failure()) rt::abandon(f);
  sched_yield();
}

int gw_rt_vprintf(const char* format, const void* args) {
  // The string must not be lost to a longjmp, so a bad %s pointer is a leak of a few bytes at worst: the fault ends the launch anyway.
  std::string out;
  const int n = Formatter(format, args).run(&out);
  if (n < 0) return -1;
  std::fwrite(out.data(), 1, out.size(), stdout);  // one call, and stdio locks the stream: no interleaving
  std::fflush(stdout);
  return n;
}

void* gw_rt_malloc(size_t bytes) { return bytes ? rt::arena_alloc(bytes) : nullptr; }
void gw_rt_free(void* p) { if (p) rt::arena_free(p); }

uint64_t gw_rt_clock64() { return tsc(); }
uint64_t gw_rt_globaltimer() { return now_ns(); }

}  // extern "C"
}  // namespace gw
