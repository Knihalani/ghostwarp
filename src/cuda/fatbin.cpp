#include "cuda/fatbin.h"

#include <cstring>

#include "cuda/registry.h"

namespace gw::cuda {

std::string pack_fat_binary(const std::vector<FatImage>& images) {
  std::string body;
  for (const FatImage& i : images) {
    EntryHeader h{};
    h.kind = i.kind;
    h.version = 0x101;
    h.header_bytes = sizeof h;
    h.padded_bytes = (i.data.size() + 7) & ~size_t(7);
    h.major = 8;
    h.minor = 1;
    h.arch = i.arch;
    h.flags = kFlag64Bit | kFlagLinux;
    body.append(reinterpret_cast<const char*>(&h), sizeof h);
    body += i.data;
    body.append(h.padded_bytes - i.data.size(), '\0');
  }
  const FatHeader f{kContainerMagic, 1, sizeof(FatHeader), body.size()};
  return std::string(reinterpret_cast<const char*>(&f), sizeof f) + body;
}

bool lz4_decompress(const char* in, size_t in_bytes, char* out, size_t bytes) {
  const auto* p = reinterpret_cast<const uint8_t*>(in);
  const uint8_t* const end = p + in_bytes;
  size_t at = 0;
  // A length of 15 continues in the following bytes, until one of them is not 255.
  auto length = [&](size_t n, bool& ok) {
    if (n != 15) return n;
    for (;;) {
      if (p == end) { ok = false; return n; }
      const uint8_t b = *p++;
      n += b;
      if (b != 255) return n;
    }
  };
  bool ok = true;
  while (p < end) {
    const uint8_t token = *p++;
    const size_t literals = length(token >> 4, ok);
    if (!ok || literals > size_t(end - p) || literals > bytes - at) return false;
    std::memcpy(out + at, p, literals);
    p += literals;
    at += literals;
    if (p == end) break;  // the last sequence has no match
    if (end - p < 2) return false;
    const size_t distance = p[0] | p[1] << 8;
    p += 2;
    const size_t match = length(token & 15, ok) + 4;
    if (!ok || !distance || distance > at || match > bytes - at) return false;
    for (size_t i = 0; i < match; i++, at++) out[at] = out[at - distance];  // may overlap: byte by byte
  }
  return at == bytes;
}

std::vector<std::string> extract_all_ptx(const void* fatbin) {
  const auto* const header = static_cast<const FatHeader*>(fatbin);
  if (!header || header->magic != kContainerMagic) return {};
  const char* at = static_cast<const char*>(fatbin) + header->header_bytes;
  const char* const end = at + header->body_bytes;
  std::vector<std::string> best;
  uint32_t best_arch = 0;
  while (at + sizeof(EntryHeader) <= end) {
    const auto* const e = reinterpret_cast<const EntryHeader*>(at);
    const size_t left = size_t(end - at);
    if (e->header_bytes < sizeof(EntryHeader) || e->header_bytes > left || e->padded_bytes > left - e->header_bytes) break;
    const char* const payload = at + e->header_bytes;
    at = payload + e->padded_bytes;
    if (e->kind != kEntryPtx || e->arch < best_arch) continue;
    std::string text;
    if (e->flags & kFlagLz4) {
      if (e->compressed_bytes > e->padded_bytes) continue;
      text.resize(e->uncompressed_bytes);
      if (!lz4_decompress(payload, e->compressed_bytes, text.data(), text.size())) continue;
    } else if (e->flags & kFlagZstd) {
      continue;  // not supported: the caller sees a file without PTX
    } else {
      text.assign(payload, e->padded_bytes);
    }
    text.resize(strnlen(text.data(), text.size()));
    if (text.empty()) continue;
    if (e->arch > best_arch) best.clear();
    best_arch = e->arch;
    best.push_back(std::move(text));
  }
  return best;
}

std::string extract_ptx(const void* fatbin) {
  std::vector<std::string> all = extract_all_ptx(fatbin);
  return all.empty() ? std::string() : std::move(all.front());
}

}  // namespace gw::cuda
