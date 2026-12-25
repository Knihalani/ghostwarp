// disk_cache.h - finished code between processes. Private to module jit.
//
// One file per entry, written to a temporary name and renamed, so concurrent processes see whole files only. Every file carries its key and a checksum: a
// damaged or foreign file is deleted and counts as a miss. Nothing here ever fails loudly; without a usable directory every lookup is a miss.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace gw::jit {

// 128 bits, so that accidental collisions are out of the question.
struct CacheKey {
  uint64_t a = 0, b = 0;
  CacheKey mix(uint64_t v) const;
  bool operator==(const CacheKey&) const = default;
};

class DiskCache {
 public:
  // directory: "" = the user's cache directory, "off" = none.
  explicit DiskCache(const std::string& directory);
  bool enabled() const { return !dir_.empty(); }
  bool contains(const CacheKey& k) const;
  std::optional<std::string> load(const CacheKey& k) const;
  void store(const CacheKey& k, std::string_view payload) const;
  const std::string& directory() const { return dir_; }
  std::string path(const CacheKey& k) const;

 private:
  void prune() const;
  std::string dir_;
};

// Little helpers to flatten and read back records.
class Writer {
 public:
  template <class T> void pod(const T& v) { out_.append(reinterpret_cast<const char*>(&v), sizeof v); }
  void bytes(std::string_view s) { pod(uint64_t(s.size())); out_.append(s); }
  std::string take() { return std::move(out_); }

 private:
  std::string out_;
};
class Reader {
 public:
  explicit Reader(std::string_view in) : in_(in) {}
  template <class T> T pod() {
    T v{};
    if (in_.size() < sizeof v) { ok_ = false; return v; }
    __builtin_memcpy(&v, in_.data(), sizeof v);
    in_.remove_prefix(sizeof v);
    return v;
  }
  std::string_view bytes() {
    const uint64_t n = pod<uint64_t>();
    if (n > in_.size()) { ok_ = false; return {}; }
    std::string_view s = in_.substr(0, n);
    in_.remove_prefix(n);
    return s;
  }
  // A count of records that take at least `least` bytes each: refuses numbers that cannot be true, so a caller may reserve memory.
  uint64_t count(size_t least) {
    const uint64_t n = pod<uint64_t>();
    if (n > in_.size() / least) { ok_ = false; return 0; }
    return n;
  }
  bool ok() const { return ok_; }
  bool done() const { return ok_ && in_.empty(); }

 private:
  std::string_view in_;
  bool ok_ = true;
};

}  // namespace gw::jit
