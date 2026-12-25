// image.h - uses a code image (format.h) in this process. No LLVM. Costs at most two system calls and touches only the pages it needs.
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <span>
#include <string_view>
#include <vector>

#include "aot/codec.h"
#include "aot/format.h"
#include "base/status.h"
#include "jit/plan.h"

namespace gw::aot {

// Address of a runtime function or module variable, null if unknown.
struct Resolver {
  void* (*find)(void* user, std::string_view name) = nullptr;
  void* user = nullptr;
};
// The functions that base/abi.h promises to generated code.
void* runtime_symbol(std::string_view name);

class Image {
 public:
  // An image inside a loaded ELF object (an executable's fat binary) is made executable where it lies, if it lies in a read-only segment with enough
  // alignment. Any other memory is copied. Either way the bytes at `blob` need not outlive the call unless they belong to a loaded object.
  static Expected<std::shared_ptr<Image>> attach(const void* blob, size_t bytes);
  // An image inside a file, at a page-aligned offset. Mapped privately: its pages are shared with every process that uses the same file.
  static Expected<std::shared_ptr<Image>> map(int fd, uint64_t offset, size_t bytes);
  // An image that somebody else has mapped read+execute and keeps mapped while `owner` lives. Verifies the checksum if asked to.
  static Expected<std::shared_ptr<Image>> adopt(const void* base, size_t bytes, std::shared_ptr<void> owner, bool verify);
  ~Image();
  Image(const Image&) = delete;
  Image& operator=(const Image&) = delete;

  // Quick look at a blob without using it: size if it starts like an image of this ABI, else 0.
  static size_t probe(const void* blob, size_t available);

  const ImageHeader& header() const { return *reinterpret_cast<const ImageHeader*>(base_); }
  uint32_t kernels() const { return header().kernel_count; }
  std::string_view kernel_name(uint32_t k) const { return text(kernel(k).name, kernel(k).name_bytes); }
  uint64_t kernel_content(uint32_t k) const { return kernel(k).content; }
  int find(std::string_view name) const;                         // -1 if there is no such kernel
  bool info(uint32_t k, KernelInfo* out) const;
  std::span<const int64_t> summary(uint32_t k) const;            // for analysis::decode
  bool program(ProgramInfo* out) const;                          // false if the image does not describe a program

  // Fills the import slots. Needed before the first call of an entry unless needs_binding() is false. Thread-safe; does nothing once it has succeeded, so the first
  // caller's addresses count. On failure nothing may be called; the message names the missing symbol.
  bool needs_binding() const { return header().patch != 0; }
  gwResult bind(const Resolver& r);

  uint32_t variants() const { return header().variant_count; }
  const VariantEntry& variant(uint32_t v) const { return at<VariantEntry>(header().variants)[v]; }
  // Decodes a variant into the engine's form. false if the metadata is damaged.
  bool load(uint32_t v, jit::Variant* out) const;
  void* entry(uint32_t v, EntryPoint e) const { const uint32_t o = variant(v).entry[e]; return o ? const_cast<char*>(base_) + o : nullptr; }

  bool contains(const void* pc) const { return static_cast<const char*>(pc) >= base_ && static_cast<const char*>(pc) < base_ + bytes_; }

 private:
  Image(const char* base, size_t bytes, std::shared_ptr<void> owner) : base_(base), bytes_(bytes), owner_(std::move(owner)) {}
  static Expected<std::shared_ptr<Image>> checked(const char* base, size_t bytes, std::shared_ptr<void> owner, bool verify);
  template <class T> const T* at(uint32_t offset) const { return reinterpret_cast<const T*>(base_ + offset); }
  const KernelEntry& kernel(uint32_t k) const { return at<KernelEntry>(header().kernels)[k]; }
  std::string_view text(uint32_t offset, uint32_t n) const { return {base_ + offset, n}; }

  const char* base_;
  size_t bytes_;
  std::shared_ptr<void> owner_;      // unmaps, or null
  std::mutex binding_;
  std::atomic<bool> bound_{false};
};

// May this CPU run the variant, under the caps of GW_ISA and GW_AMX?
bool runnable(const VariantEntry& v);

}  // namespace gw::aot
