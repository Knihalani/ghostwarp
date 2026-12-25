#include "aot/lazy/lazy.h"

#include <dlfcn.h>
#include <link.h>
#include <sys/mman.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

extern "C" {
struct GwLazyTable {
  uint64_t functions, variables;
  void** slots;
  const char* function_names;        // zero-terminated, one after the other
  char* placeholders;
  const uint64_t* offsets;           // of each placeholder, then the total size
  const char* variable_names;
  const char* load;                  // file names to try, then an empty one
};
extern const GwLazyTable gw_lazy_table __attribute__((weak, visibility("hidden")));
__attribute__((visibility("hidden"))) void* gw_lazy_resolve(uint64_t index);
}

namespace gw::aot {
namespace {

std::atomic<void*> library{nullptr};
std::mutex loading;
std::vector<const char*>* names;     // index -> name; made when the library is loaded

// The relocated constants of the object that contains this code: its global offset table and constant data with addresses. Read-only by now.
struct Relro { char* lo = nullptr; char* hi = nullptr; };
Relro own_relro() {
  Relro r;
  dl_iterate_phdr([](dl_phdr_info* info, size_t, void* out) {
    const uintptr_t here = reinterpret_cast<uintptr_t>(&gw_lazy_table);
    bool mine = false;
    for (int i = 0; i < info->dlpi_phnum; i++) {
      const auto& h = info->dlpi_phdr[i];
      const uintptr_t lo = info->dlpi_addr + h.p_vaddr;
      mine |= h.p_type == PT_LOAD && here >= lo && here < lo + h.p_memsz;
    }
    if (!mine) return 0;
    for (int i = 0; i < info->dlpi_phnum; i++) {
      const auto& h = info->dlpi_phdr[i];
      if (h.p_type == PT_GNU_RELRO) *static_cast<Relro*>(out) = {reinterpret_cast<char*>(info->dlpi_addr + h.p_vaddr), reinterpret_cast<char*>(info->dlpi_addr + h.p_vaddr + h.p_memsz)};
    }
    return 1;
  }, &r);
  return r;
}

// Replaces every address of a placeholder in the relocated constants. A vtable pointer is "address of the table + 16", so offsets into an object are kept.
bool patch_variables(void* handle, std::string* why) {
  const GwLazyTable& t = gw_lazy_table;
  std::vector<char*> real(t.variables);
  const char* name = t.variable_names;
  for (uint64_t i = 0; i < t.variables; i++, name += std::strlen(name) + 1) {
    real[i] = static_cast<char*>(dlsym(handle, name));
    if (!real[i]) { *why = std::string("missing variable ") + name; return false; }
  }
  const Relro r = own_relro();
  if (!r.lo) { *why = "no PT_GNU_RELRO segment"; return false; }
  const uintptr_t page = 4095, first = reinterpret_cast<uintptr_t>(r.lo) & ~page, last = (reinterpret_cast<uintptr_t>(r.hi) + page) & ~page;
  if (mprotect(reinterpret_cast<void*>(first), last - first, PROT_READ | PROT_WRITE) != 0) { *why = "mprotect failed"; return false; }
  const uintptr_t lo = reinterpret_cast<uintptr_t>(t.placeholders), size = t.offsets[t.variables];
  for (char* p = r.lo; p + 8 <= r.hi; p += 8) {
    uintptr_t v;
    std::memcpy(&v, p, 8);
    if (v - lo >= size) continue;
    if (p >= reinterpret_cast<const char*>(&t) && p < reinterpret_cast<const char*>(&t + 1)) continue;  // our own table keeps the placeholder's address
    const size_t i = size_t(std::upper_bound(t.offsets, t.offsets + t.variables, v - lo) - t.offsets) - 1;
    v = reinterpret_cast<uintptr_t>(real[i]) + (v - lo - t.offsets[i]);
    std::memcpy(p, &v, 8);
  }
  // Pages that hold ordinary data next to the segment's end stay writable, as the dynamic linker leaves them.
  const uintptr_t sealed = reinterpret_cast<uintptr_t>(r.hi) & ~page;
  if (sealed > first) mprotect(reinterpret_cast<void*>(first), sealed - first, PROT_READ);
  return true;
}

void* load(std::string* why) {
  std::lock_guard lock(loading);
  if (void* h = library.load(std::memory_order_acquire)) return h;
  const GwLazyTable& t = gw_lazy_table;
  std::string reasons;
  for (const char* file = t.load; *file; file += std::strlen(file) + 1) {
    void* h = dlopen(file, RTLD_LAZY | RTLD_LOCAL);
    if (!h) { const char* e = dlerror(); reasons += std::string(reasons.empty() ? "" : "; ") + (e ? e : file); continue; }
    std::string reason;
    if (!patch_variables(h, &reason)) { reasons += std::string(reasons.empty() ? "" : "; ") + file + ": " + reason; break; }
    auto* list = new std::vector<const char*>;
    const char* name = t.function_names;
    for (uint64_t i = 0; i < t.functions; i++, name += std::strlen(name) + 1) list->push_back(name);
    names = list;
    library.store(h, std::memory_order_release);
    return h;
  }
  if (why) *why = reasons;
  return nullptr;
}

}  // namespace

bool library_loaded() { return !&gw_lazy_table || library.load(std::memory_order_acquire) != nullptr; }
bool require_library(std::string* why) { return library_loaded() || load(why) != nullptr; }

}  // namespace gw::aot

void* gw_lazy_resolve(uint64_t index) {
  std::string why;
  void* h = gw::aot::library.load(std::memory_order_acquire);
  if (!h) h = gw::aot::load(&why);
  void* f = h ? dlsym(h, (*gw::aot::names)[index]) : nullptr;
  if (!f) {
    std::fprintf(stderr, "ghostwarp: the compiler library is needed but cannot be used: %s\n", h ? (*gw::aot::names)[index] : why.c_str());
    std::abort();
  }
  __atomic_store_n(&gw_lazy_table.slots[index], f, __ATOMIC_RELEASE);
  return f;
}
