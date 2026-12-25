#include "jit/engine/fatbin.h"

#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/Compression.h>
#include <llvm/Support/Error.h>

#include <cstdint>
#include <cstring>

namespace gw::jit {

namespace {

constexpr uint32_t kContainerMagic = 0xBA55ED50, kWrapperMagic = 0x466243B1;
struct Wrapper { uint32_t magic, version; const char* container; void* unused; };  // what compilers put into the section .nvFatBinSegment
struct Container { uint32_t magic; uint16_t version, header_bytes; uint64_t body_bytes; };
struct Entry {
  uint16_t kind, version;
  uint32_t header_bytes;
  uint64_t padded_bytes;
  uint32_t stored_bytes, options;
  uint16_t minor, major;
  uint32_t arch, name_offset, name_bytes;
  uint64_t flags, reserved, unpacked_bytes;
};
static_assert(sizeof(Entry) == 64);
constexpr uint16_t kPtx = 1;
constexpr uint64_t kLz4 = 0x2000, kZstd = 0x8000;
constexpr uint64_t kMaxUnpacked = 1ull << 30;

uint32_t magic_of(std::string_view s) {
  uint32_t m = 0;
  if (s.size() >= sizeof(Container)) std::memcpy(&m, s.data(), sizeof m);
  return m;
}
Error damaged(const char* what) { return {GW_ERROR_INVALID_IMAGE, std::string("fat binary: ") + what}; }

Expected<std::string> unpack(std::string_view stored, const Entry& e) {
  if (!(e.flags & (kLz4 | kZstd))) return std::string(stored);
  if (e.unpacked_bytes > kMaxUnpacked) return damaged("absurd size");
  if (e.flags & kLz4) {
    std::string out(e.unpacked_bytes, '\0');
    if (!lz4_decompress(stored, &out)) return damaged("LZ4 data are damaged");
    return out;
  }
  if (!llvm::compression::zstd::isAvailable()) return unsupported("fat binary compressed with zstd: this LLVM was built without it");
  llvm::SmallVector<uint8_t, 0> out;
  if (auto error = llvm::compression::zstd::decompress(llvm::arrayRefFromStringRef({stored.data(), stored.size()}), out, e.unpacked_bytes)) {
    llvm::consumeError(std::move(error));
    return damaged("zstd data are damaged");
  }
  return std::string(out.begin(), out.end());
}

}  // namespace

bool is_fatbin(std::string_view image) { return magic_of(image) == kContainerMagic || magic_of(image) == kWrapperMagic; }

bool lz4_decompress(std::string_view in, std::string* out) {
  const auto* p = reinterpret_cast<const uint8_t*>(in.data());
  const uint8_t* const end = p + in.size();
  size_t at = 0;
  // Lengths of 15 and more continue in further bytes, the last of which is not 255.
  auto length = [&](size_t n, bool* ok) {
    if (n < 15) return n;
    uint8_t b;
    do {
      if (p == end) { *ok = false; return n; }
      n += b = *p++;
    } while (b == 255);
    return n;
  };
  while (p < end) {
    const uint8_t token = *p++;
    bool ok = true;
    const size_t literals = length(token >> 4, &ok);
    if (!ok || literals > size_t(end - p) || literals > out->size() - at) return false;
    std::memcpy(out->data() + at, p, literals);
    p += literals;
    at += literals;
    if (p == end) break;  // the last sequence has no match
    if (end - p < 2) return false;
    const size_t distance = p[0] | size_t(p[1]) << 8;
    p += 2;
    const size_t match = length(token & 15, &ok) + 4;
    if (!ok || distance == 0 || distance > at || match > out->size() - at) return false;
    for (size_t i = 0; i < match; i++, at++) (*out)[at] = (*out)[at - distance];  // source and destination may overlap
  }
  return at == out->size();
}

Expected<std::vector<std::string>> ptx_in_fatbin(std::string_view image) {
  if (magic_of(image) == kWrapperMagic) {
    Wrapper w;
    if (image.size() < sizeof w) return damaged("truncated");
    std::memcpy(&w, image.data(), sizeof w);
    Container c;
    if (!w.container) return damaged("empty wrapper");
    std::memcpy(&c, w.container, sizeof c);
    image = {w.container, size_t(c.header_bytes + c.body_bytes)};
    if (magic_of(image) != kContainerMagic) return damaged("the wrapper points to something else");
  }
  Container c;
  std::memcpy(&c, image.data(), sizeof c);
  if (c.header_bytes < sizeof c || c.header_bytes > image.size() || c.body_bytes > image.size() - c.header_bytes) return damaged("truncated");
  std::string_view body = image.substr(c.header_bytes, c.body_bytes);

  struct Found { Entry entry; std::string_view stored; };
  std::vector<Found> ptx;
  uint32_t newest = 0;
  bool other = false;
  while (body.size() >= sizeof(Entry)) {
    Entry e;
    std::memcpy(&e, body.data(), sizeof e);
    if (e.header_bytes < sizeof e || e.header_bytes > body.size() || e.padded_bytes > body.size() - e.header_bytes) return damaged("truncated entry");
    std::string_view stored = body.substr(e.header_bytes, e.padded_bytes);
    if (e.stored_bytes && e.stored_bytes <= stored.size()) stored = stored.substr(0, e.stored_bytes);
    if (e.kind == kPtx) {
      ptx.push_back({e, stored});
      newest = std::max(newest, e.arch);
    } else {
      other = true;
    }
    body.remove_prefix(e.header_bytes + e.padded_bytes);
  }
  if (ptx.empty()) return damaged(other ? "it contains machine code for GPUs but no PTX; compile with -gencode arch=...,code=compute_..." : "it is empty");
  std::vector<std::string> texts;
  for (const Found& f : ptx) {
    if (f.entry.arch != newest) continue;  // the same program for an older GPU
    Expected<std::string> text = unpack(f.stored, f.entry);
    if (!text.ok()) return text.error();
    while (!text->empty() && text->back() == '\0') text->pop_back();
    texts.push_back(std::move(*text));
  }
  return texts;
}

}  // namespace gw::jit
