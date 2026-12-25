// ghostwarp.hpp - header-only C++20 convenience layer over ghostwarp.h. FROZEN CONTRACT.
// Adds ownership, typed arguments and exceptions; it holds no state and calls nothing but the C API.
#pragma once
#include <array>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "ghostwarp.h"

namespace ghostwarp {

class Error : public std::runtime_error {
 public:
  explicit Error(gwResult r) : std::runtime_error(text(r)), code(r) {}
  gwResult code;

 private:
  static std::string text(gwResult r) {
    std::string s = gwErrorString(r), d(gwGetLastErrorDetail(nullptr, 0), '\0');
    if (!d.empty()) { gwGetLastErrorDetail(d.data(), d.size() + 1); s += ": " + d; }
    return s;
  }
};
inline void check(gwResult r) { if (r != GW_OK) throw Error(r); }

inline gwDim3 dim(uint32_t x, uint32_t y = 1, uint32_t z = 1) { return {x, y, z}; }

// Typed device array. Freeing is asynchronous, so a Buffer may go out of scope while launches that use it are pending.
template <class T> class Buffer {
  static_assert(std::is_trivially_copyable_v<T>);
 public:
  Buffer() = default;
  explicit Buffer(size_t n, uint32_t flags = GW_MEM_DEVICE) : n_(n) { void* p; check(gwMemAlloc(&p, n * sizeof(T), flags)); p_ = static_cast<T*>(p); }
  explicit Buffer(const std::vector<T>& v) : Buffer(v.size()) { upload(v.data()); }
  Buffer(Buffer&& o) noexcept : p_(std::exchange(o.p_, nullptr)), n_(std::exchange(o.n_, 0)) {}
  Buffer& operator=(Buffer&& o) noexcept { std::swap(p_, o.p_); std::swap(n_, o.n_); return *this; }
  ~Buffer() { if (p_) gwMemFreeAsync(p_, nullptr); }
  T* data() const { return p_; }
  size_t size() const { return n_; }
  void upload(const T* src, gwStream s = GW_STREAM_BLOCKING) { check(gwMemcpy(p_, src, n_ * sizeof(T), s)); }
  void download(T* dst, gwStream s = GW_STREAM_BLOCKING) const { check(gwMemcpy(dst, p_, n_ * sizeof(T), s)); }
  std::vector<T> host() const { std::vector<T> v(n_); download(v.data()); return v; }

 private:
  T* p_ = nullptr;
  size_t n_ = 0;
};

class Stream {
 public:
  Stream() { check(gwStreamCreate(&s_)); }
  Stream(Stream&& o) noexcept : s_(std::exchange(o.s_, nullptr)) {}
  Stream& operator=(Stream&& o) noexcept { std::swap(s_, o.s_); return *this; }
  ~Stream() { if (s_) gwStreamDestroy(s_); }
  operator gwStream() const { return s_; }
  void sync() { check(gwStreamSync(s_)); }

 private:
  gwStream s_ = nullptr;
};

class Kernel {
 public:
  explicit Kernel(gwFunction f = nullptr) : f_(f) {}
  gwFunction handle() const { return f_; }
  // Arguments must have exactly the C types of the kernel's parameters: float for float, uint32_t for unsigned, T* or Buffer<T>.
  template <class... A> void operator()(gwDim3 grid, gwDim3 block, const A&... a) const { launch(nullptr, grid, block, 0, a...); }
  template <class... A> void launch(gwStream s, gwDim3 grid, gwDim3 block, uint32_t dynamic_shared, const A&... a) const {
    auto raw = std::make_tuple(arg(a)...);
    std::apply([&](const auto&... v) {
      const std::array<const void*, sizeof...(v) + 1> p{static_cast<const void*>(&v)..., nullptr};
      check(gwLaunchArgs(f_, grid, block, dynamic_shared, const_cast<void* const*>(p.data()), s));
    }, raw);
  }

 private:
  template <class T> static T* arg(const Buffer<T>& b) { return b.data(); }
  template <class T> static T arg(const T& v) { return v; }
  gwFunction f_;
};

class Module {
 public:
  explicit Module(std::string_view image) { check(gwModuleLoadData(&m_, image.data(), image.size(), nullptr)); }
  Module(Module&& o) noexcept : m_(std::exchange(o.m_, nullptr)) {}
  Module& operator=(Module&& o) noexcept { std::swap(m_, o.m_); return *this; }
  ~Module() { if (m_) gwModuleUnload(m_); }
  Kernel kernel(const char* name) const { gwFunction f; check(gwModuleGetFunction(&f, m_, name)); return Kernel(f); }
  gwModule handle() const { return m_; }

 private:
  gwModule m_ = nullptr;
};

}  // namespace ghostwarp
