// codec.h - byte streams for the metadata of an image. No LLVM.
//
// Fields are written one after the other in host byte order. Readers are bounds checked: a damaged stream turns into `ok() == false`, never into a wild
// read. There is no versioning inside a stream: the image version covers it.
#pragma once
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "base/kernel_info.h"
#include "jit/backend.h"

namespace gw::aot {

class Writer {
 public:
  template <class T> void put(const T& v) {
    static_assert(std::is_trivially_copyable_v<T> && !std::is_pointer_v<T>);
    out_.append(reinterpret_cast<const char*>(&v), sizeof v);
  }
  void bytes(const void* p, size_t n) { put(uint32_t(n)); out_.append(static_cast<const char*>(p), n); }
  void text(std::string_view s) { bytes(s.data(), s.size()); }
  std::string take() { return std::move(out_); }

 private:
  std::string out_;
};

class Reader {
 public:
  explicit Reader(std::string_view s) : p_(s.data()), end_(s.data() + s.size()) {}
  template <class T> void get(T& v) {
    if (size_t(end_ - p_) < sizeof v) return fail();
    std::memcpy(&v, p_, sizeof v);
    p_ += sizeof v;
  }
  template <class T> T get() { T v{}; get(v); return v; }
  std::string_view text() {
    const uint32_t n = get<uint32_t>();
    if (size_t(end_ - p_) < n) { fail(); return {}; }
    p_ += n;
    return {p_ - n, n};
  }
  // Number of elements that follow, each at least `least` bytes long: refuses counts that cannot be true, so nobody allocates for them.
  uint32_t count(size_t least) {
    const uint32_t n = get<uint32_t>();
    if (n > size_t(end_ - p_) / least) { fail(); return 0; }
    return n;
  }
  bool ok() const { return ok_; }
  bool done() const { return ok_ && p_ == end_; }

 private:
  void fail() { ok_ = false; p_ = end_; }
  const char *p_, *end_;
  bool ok_ = true;
};

void encode(const KernelInfo& k, Writer& w);
bool decode(Reader& r, KernelInfo* k);
void encode(const jit::CompileSpec& s, Writer& w);
bool decode(Reader& r, jit::CompileSpec* s);
void encode(const jit::CodeTraits& t, Writer& w);
bool decode(Reader& r, jit::CodeTraits* t);

// What a program offers besides code, so that loading one needs no PTX parser.
struct ProgramInfo {
  struct Variable {                  // see ptx::GlobalVar
    std::string name;
    uint64_t size = 0;
    uint32_t align = 1;
    bool is_const = false, is_managed = false;
    std::vector<char> init;          // empty = zeros
    struct Reloc { uint64_t offset; std::string symbol; int64_t addend; uint64_t token; };  // token != 0: a device function, store token + addend
    std::vector<Reloc> relocs;
  };
  uint32_t contract = 0;             // GW_CONTRACT_FMA if the kernels were lowered with it
  std::vector<std::string> kernels;  // in file order, including those without code in the image
  std::vector<Variable> variables;
};
void encode(const ProgramInfo& p, Writer& w);
bool decode(Reader& r, ProgramInfo* p);

// Hash for keys and for detecting damage. Not for hostile input: whoever can write the file can run code as this user anyway.
uint64_t checksum(const void* p, size_t n, uint64_t seed = 0);

// What identifies a kernel across processes: in images, in the cache and in launch profiles. jit::Kernel::content_hash() must be this.
inline uint64_t kernel_content(std::string_view canonical_bitcode, bool contracted) { return checksum(canonical_bitcode.data(), canonical_bitcode.size(), contracted); }

}  // namespace gw::aot
