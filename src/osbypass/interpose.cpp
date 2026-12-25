// libgwhost.so: malloc for programs that move large arrays. Blocks of at least 4 MB come from bigheap.h, everything else from glibc. Link it into a program (gwcc
// does), or start any program with LD_PRELOAD=libgwhost.so. Large static arrays of the program get 2 MB pages too.
//
// memcpy and memset stay with glibc. Streaming copies for calls of 8 MB and more, chosen by three instructions of assembly in front of glibc's, gained 15% for 8 to
// 64 MB and nothing for a program that then reads the copy, while every small memcpy took 0.7 ns longer [2.0 to 2.7 ns for 100 bytes].
#include <dlfcn.h>
#include <errno.h>
#include <link.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "osbypass/bigheap.h"

using namespace gw::os;

namespace {
// `static float a[1 << 26]` lies in the zero-initialised part of the program's data segment, which the kernel fills with 4 KB pages unless told otherwise.
__attribute__((constructor)) void huge_static_arrays() {
  dl_iterate_phdr([](dl_phdr_info* info, size_t, void*) {
    for (int i = 0; i < info->dlpi_phnum; i++) {
      const ElfW(Phdr)& h = info->dlpi_phdr[i];
      if (h.p_type != PT_LOAD || !(h.p_flags & PF_W) || h.p_memsz - h.p_filesz < kBigBlock) continue;
      const uintptr_t lo = (info->dlpi_addr + h.p_vaddr + h.p_filesz + 4095) & ~uintptr_t(4095), hi = (info->dlpi_addr + h.p_vaddr + h.p_memsz) & ~uintptr_t(4095);
      madvise(reinterpret_cast<void*>(lo), hi - lo, MADV_HUGEPAGE);
    }
    return 1;                        // only the first object, which is the program
  }, nullptr);
}

// Blocks below 4 MB: glibc returns the end of its heap to the kernel as soon as two of the largest blocks seen so far are free there, and takes it back, zeroed page
// by page, a moment later. Keeping up to 256 MB made a loop over three vectors of 1 MB 1.6 times faster, and of 3 MB 1.4 times.
__attribute__((constructor)) void keep_glibc_warm() {
  const char* tunables = getenv("GLIBC_TUNABLES");
  if (getenv("MALLOC_TRIM_THRESHOLD_") || getenv("MALLOC_MMAP_THRESHOLD_") || (tunables && strstr(tunables, "glibc.malloc."))) return;   // somebody knows better
  const size_t ram = size_t(sysconf(_SC_PHYS_PAGES)) * size_t(sysconf(_SC_PAGESIZE));
  mallopt(M_MMAP_THRESHOLD, int(kBigBlock));
  mallopt(M_TRIM_THRESHOLD, int(ram / 32 < 256u << 20 ? ram / 32 : 256u << 20));
}
}  // namespace

extern "C" {
void* __libc_malloc(size_t);
void __libc_free(void*);
void* __libc_calloc(size_t, size_t);
void* __libc_realloc(void*, size_t);
void* __libc_memalign(size_t, size_t);

#define GW_EXPORT __attribute__((visibility("default")))
#define GW_BIG(n) __builtin_expect((n) >= kBigBlock, 0)

GW_EXPORT void* malloc(size_t n) {
  if (GW_BIG(n)) if (void* p = big_alloc(n)) return p;
  return __libc_malloc(n);
}

GW_EXPORT void free(void* p) {
  if (__builtin_expect(big_owns(p), 0)) return big_free(p);
  __libc_free(p);
}

GW_EXPORT void* calloc(size_t a, size_t b) {
  size_t n;
  if (!__builtin_mul_overflow(a, b, &n) && GW_BIG(n)) if (void* p = big_alloc(n, 64, true)) return p;
  return __libc_calloc(a, b);
}

GW_EXPORT size_t malloc_usable_size(void* p) {
  if (big_owns(p)) return big_size(p);
  static size_t (*real)(void*) = nullptr;
  if (!real) real = reinterpret_cast<size_t (*)(void*)>(dlsym(RTLD_NEXT, "malloc_usable_size"));
  return real ? real(p) : 0;
}

GW_EXPORT void* realloc(void* p, size_t n) {
  const bool big = big_owns(p);
  if (!big && !(p && GW_BIG(n))) return __libc_realloc(p, n);
  if (big && n == 0) {
    big_free(p);
    return nullptr;
  }
  if (big && GW_BIG(n)) if (void* q = big_realloc(p, n)) return q;
  const size_t have = malloc_usable_size(p);
  if (!big && have >= kBigBlock) return __libc_realloc(p, n);  // glibc made it: it moves page tables too
  void* q = malloc(n);
  if (!q) return nullptr;
  memcpy(q, p, have < n ? have : n);
  free(p);
  return q;
}

GW_EXPORT void* memalign(size_t align, size_t n) {
  if (GW_BIG(n) && (align & (align - 1)) == 0) if (void* p = big_alloc(n, align)) return p;
  return __libc_memalign(align, n);
}
GW_EXPORT void* aligned_alloc(size_t align, size_t n) {
  if (align == 0 || (align & (align - 1))) {
    errno = EINVAL;
    return nullptr;
  }
  return memalign(align, n);
}
GW_EXPORT int posix_memalign(void** out, size_t align, size_t n) {
  if (align < sizeof(void*) || (align & (align - 1))) return EINVAL;
  const int e = errno;
  void* p = memalign(align, n);
  errno = e;
  if (!p) return ENOMEM;
  *out = p;
  return 0;
}
// For the engine: who takes page faults in advance? See bigheap.h and prefault.h.
GW_EXPORT void gw_host_hook(void (*fn)(void* p, size_t bytes, bool fresh)) { big_set_hook(fn); }

GW_EXPORT void* valloc(size_t n) { return memalign(size_t(sysconf(_SC_PAGESIZE)), n); }
GW_EXPORT void* pvalloc(size_t n) {
  const size_t page = size_t(sysconf(_SC_PAGESIZE));
  return memalign(page, (n + page - 1) & ~(page - 1));
}
}
