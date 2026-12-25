#include "aot/image.h"

#include <link.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

#include "base/abi.h"
#include "base/cpu.h"

namespace gw::aot {
namespace {

constexpr uintptr_t page_floor(uintptr_t v) { return v & ~uintptr_t(kPage - 1); }
constexpr uintptr_t page_ceil(uintptr_t v) { return page_floor(v + kPage - 1); }
Error damaged(const char* what) { return {GW_ERROR_INVALID_IMAGE, std::string("code image: ") + what}; }
Error failed(const char* call) { return {GW_ERROR_OUT_OF_MEMORY, std::string("code image: ") + call + ": " + std::strerror(errno)}; }

// Does [p, p + n) lie in a segment of a loaded object that is not writable? Then nobody can change it, and it stays until dlclose.
bool in_read_only_segment(const void* p, size_t n) {
  struct Query { uintptr_t lo, hi; bool found; } q{reinterpret_cast<uintptr_t>(p), reinterpret_cast<uintptr_t>(p) + n, false};
  dl_iterate_phdr([](dl_phdr_info* info, size_t, void* data) {
    auto& want = *static_cast<Query*>(data);
    for (int i = 0; i < info->dlpi_phnum; i++) {
      const ElfW(Phdr)& h = info->dlpi_phdr[i];
      const uintptr_t lo = info->dlpi_addr + h.p_vaddr;
      if (h.p_type != PT_LOAD || want.lo < lo || want.hi > lo + h.p_filesz) continue;
      want.found = !(h.p_flags & PF_W);
      return 1;
    }
    return 0;
  }, &q);
  return q.found;
}

// Images that are used in place and have import slots. The slots can hold the addresses of one program only, so a second program that attaches the same blob, for
// example by loading a module twice, gets a copy.
std::mutex g_claims_mutex;
std::vector<const void*>& claims() { static auto* v = new std::vector<const void*>; return *v; }  // never destroyed: images may outlive static objects
bool claim(const void* blob) {
  std::lock_guard lock(g_claims_mutex);
  if (std::find(claims().begin(), claims().end(), blob) != claims().end()) return false;
  claims().push_back(blob);
  return true;
}
struct Unclaim { void operator()(void* blob) const { std::lock_guard lock(g_claims_mutex); std::erase(claims(), blob); } };

struct Unmap { size_t bytes; void operator()(void* p) const { munmap(p, bytes); } };

// Every table and entry must lie inside the blob. Metadata streams are checked when they are read.
bool plausible(const char* base, size_t bytes) {
  const auto& h = *reinterpret_cast<const ImageHeader*>(base);
  auto inside = [&](uint64_t offset, uint64_t n) { return offset <= bytes && n <= bytes - offset; };
  if (!inside(h.kernels, uint64_t(h.kernel_count) * sizeof(KernelEntry)) || !inside(h.variants, uint64_t(h.variant_count) * sizeof(VariantEntry)) ||
      !inside(h.imports, uint64_t(h.import_count) * sizeof(ImportEntry)) || !inside(h.fixups, uint64_t(h.fixup_count) * sizeof(FixupEntry)) ||
      !inside(h.code, h.code_bytes) || !inside(h.program, h.program_bytes) || !inside(h.patch, 0) || h.patch % kPage) {
    return false;
  }
  const auto* k = reinterpret_cast<const KernelEntry*>(base + h.kernels);
  for (uint32_t i = 0; i < h.kernel_count; i++) {
    if (!inside(k[i].name, k[i].name_bytes) || !inside(k[i].info, k[i].info_bytes) || !inside(k[i].summary, uint64_t(k[i].summary_words) * 8)) return false;
  }
  const auto* v = reinterpret_cast<const VariantEntry*>(base + h.variants);
  for (uint32_t i = 0; i < h.variant_count; i++) {
    if (v[i].kernel >= h.kernel_count || !inside(v[i].spec, v[i].spec_bytes) || !v[i].entry[kEntryBlocks]) return false;
    for (uint32_t e : v[i].entry) if (e && (e < h.code || e >= h.code + h.code_bytes)) return false;
  }
  return true;
}

}  // namespace

void* runtime_symbol(std::string_view name) {
  static const struct { std::string_view name; void* address; } table[] = {
#define GW_SYMBOL(f) {#f, reinterpret_cast<void*>(&f)}
    GW_SYMBOL(gw_rt_trap), GW_SYMBOL(gw_rt_assert), GW_SYMBOL(gw_rt_spin), GW_SYMBOL(gw_rt_vprintf), GW_SYMBOL(gw_rt_malloc), GW_SYMBOL(gw_rt_free),
    GW_SYMBOL(gw_rt_clock64), GW_SYMBOL(gw_rt_globaltimer), GW_SYMBOL(memcpy), GW_SYMBOL(memset), GW_SYMBOL(memmove),
#undef GW_SYMBOL
  };
  for (const auto& s : table) if (s.name == name) return s.address;
  return nullptr;
}

size_t Image::probe(const void* blob, size_t available) {
  ImageHeader h;
  if (available < sizeof h) return 0;
  std::memcpy(&h, blob, sizeof h);
  const bool ours = h.magic == kImageMagic && h.version == kImageVersion && h.code_abi == GW_CODE_ABI && h.bytes >= sizeof h && h.bytes <= available;
  return ours ? size_t(h.bytes) : 0;
}

Expected<std::shared_ptr<Image>> Image::checked(const char* base, size_t bytes, std::shared_ptr<void> owner, bool verify) {
  if (probe(base, bytes) != bytes) return damaged("not an image of this version");
  if (verify && checksum(base + 24, bytes - 24) != reinterpret_cast<const ImageHeader*>(base)->checksum) return damaged("checksum mismatch");
  if (!plausible(base, bytes)) return damaged("inconsistent tables");
  return std::shared_ptr<Image>(new Image(base, bytes, std::move(owner)));
}

Expected<std::shared_ptr<Image>> Image::attach(const void* blob, size_t available) {
  const size_t bytes = probe(blob, available);
  if (!bytes) return damaged("not an image of this version");
  const uintptr_t lo = reinterpret_cast<uintptr_t>(blob);
  ImageHeader h;                     // the blob itself may be unaligned
  std::memcpy(&h, blob, sizeof h);
  if (lo % (h.patch ? kPage : std::max(h.align, 64u)) == 0 && in_read_only_segment(blob, bytes) && (!h.patch || claim(blob))) {
    std::shared_ptr<void> place(h.patch ? const_cast<void*>(blob) : nullptr, [](void* p) { if (p) Unclaim{}(p); });
    const uintptr_t first = page_floor(lo);
    if (mprotect(reinterpret_cast<void*>(first), page_ceil(lo + bytes) - first, PROT_READ | PROT_EXEC) == 0) {
      return checked(static_cast<const char*>(blob), bytes, std::move(place), false);
    }
  }
  void* copy = mmap(nullptr, page_ceil(bytes), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (copy == MAP_FAILED) return failed("mmap");
  std::shared_ptr<void> owner(copy, Unmap{page_ceil(bytes)});
  std::memcpy(copy, blob, bytes);
  if (mprotect(copy, page_ceil(bytes), PROT_READ | PROT_EXEC) != 0) return failed("mprotect");
  return checked(static_cast<const char*>(copy), bytes, std::move(owner), false);
}

Expected<std::shared_ptr<Image>> Image::map(int fd, uint64_t offset, size_t bytes) {
  void* p = mmap(nullptr, page_ceil(bytes), PROT_READ | PROT_EXEC, MAP_PRIVATE, fd, off_t(offset));
  if (p == MAP_FAILED) return failed("mmap");
  return checked(static_cast<const char*>(p), bytes, std::shared_ptr<void>(p, Unmap{page_ceil(bytes)}), true);
}

Expected<std::shared_ptr<Image>> Image::adopt(const void* base, size_t bytes, std::shared_ptr<void> owner, bool verify) {
  return checked(static_cast<const char*>(base), bytes, std::move(owner), verify);
}

Image::~Image() = default;

int Image::find(std::string_view name) const {
  for (uint32_t k = 0; k < kernels(); k++) if (kernel_name(k) == name) return int(k);
  return -1;
}
bool Image::info(uint32_t k, KernelInfo* out) const { Reader r(text(kernel(k).info, kernel(k).info_bytes)); return decode(r, out) && r.done(); }
std::span<const int64_t> Image::summary(uint32_t k) const { return {at<int64_t>(kernel(k).summary), kernel(k).summary_words}; }
bool Image::program(ProgramInfo* out) const {
  if (!header().program) return false;
  Reader r(text(header().program, header().program_bytes));
  return decode(r, out) && r.done();
}

gwResult Image::bind(const Resolver& resolver) {
  const ImageHeader& h = header();
  if (!h.patch || bound_.load(std::memory_order_acquire)) return GW_OK;
  std::lock_guard lock(binding_);
  if (bound_.load(std::memory_order_relaxed)) return GW_OK;
  const size_t bytes = bytes_ - h.patch;
  // Ask first, write afterwards: a missing symbol must not leave a half-patched image.
  std::vector<uint64_t> address(h.import_count);
  const auto* imports = at<ImportEntry>(h.imports);
  for (uint32_t i = 0; i < h.import_count; i++) {
    if (uint64_t(imports[i].name) + imports[i].name_bytes > bytes_ || imports[i].slot < h.patch || uint64_t(imports[i].slot) + 8 > bytes_) return set_error(damaged("import"));
    const std::string_view name = text(imports[i].name, imports[i].name_bytes);
    address[i] = reinterpret_cast<uint64_t>(resolver.find ? resolver.find(resolver.user, name) : nullptr);
    if (!address[i]) address[i] = reinterpret_cast<uint64_t>(runtime_symbol(name));
    if (!address[i]) return set_error({GW_ERROR_NOT_FOUND, "code image refers to unknown symbol " + std::string(name)});
  }
  const auto* fixups = at<FixupEntry>(h.fixups);
  for (uint32_t i = 0; i < h.fixup_count; i++) {
    if (fixups[i].at < h.patch || uint64_t(fixups[i].at) + 8 > bytes_ || fixups[i].import >= int64_t(h.import_count)) return set_error(damaged("fixup"));
  }
  char* writable = const_cast<char*>(base_) + h.patch;
  if (mprotect(writable, page_ceil(bytes), PROT_READ | PROT_WRITE) != 0) return set_error(failed("mprotect"));
  auto put = [&](uint32_t at, uint64_t v) { std::memcpy(const_cast<char*>(base_) + at, &v, 8); };
  for (uint32_t i = 0; i < h.import_count; i++) put(imports[i].slot, address[i]);
  for (uint32_t i = 0; i < h.fixup_count; i++) {
    const FixupEntry& f = fixups[i];
    put(f.at, (f.import < 0 ? reinterpret_cast<uint64_t>(base_) : address[size_t(f.import)]) + uint64_t(f.value));
  }
  if (mprotect(writable, page_ceil(bytes), PROT_READ) != 0) return set_error(failed("mprotect"));
  bound_.store(true, std::memory_order_release);
  return GW_OK;
}

bool Image::load(uint32_t v, jit::Variant* out) const {
  if (v >= variants()) return false;
  const VariantEntry& e = variant(v);
  Reader r(text(e.spec, e.spec_bytes));
  if (!decode(r, &out->spec) || !decode(r, &out->traits) || !r.done()) return false;
  out->blocks = reinterpret_cast<GwBlocksFn>(entry(v, kEntryBlocks));
  out->box = reinterpret_cast<GwBoxFn>(entry(v, kEntryBox));
  out->inlined = reinterpret_cast<gwInlineEntry>(entry(v, kEntryInline));
  out->threads = reinterpret_cast<GwThreadsFn>(entry(v, kEntryThreads));
  out->log_blocks = reinterpret_cast<GwLogBlocksFn>(entry(v, kEntryLogBlocks));
  out->code_bytes = e.code_bytes;
  return true;
}

bool runnable(const VariantEntry& v) {
  return v.isa <= uint8_t(isa()) && (!v.fp16 || use_fp16()) && (!v.bf16 || use_bf16());
}

}  // namespace gw::aot
