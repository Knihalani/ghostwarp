// container_test.cpp - fat binaries.
#include <cstring>

#include "jit/engine/fatbin.h"
#include "support/gw_test.h"

using namespace gw;

namespace {
template <class T> void put(std::string& s, T v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); }
std::string entry(uint16_t kind, uint32_t arch, uint64_t flags, std::string stored, uint64_t unpacked) {
  std::string s;
  const uint64_t padded = (stored.size() + 7) & ~uint64_t(7);
  put<uint16_t>(s, kind); put<uint16_t>(s, 0x101); put<uint32_t>(s, 64); put<uint64_t>(s, padded);
  put<uint32_t>(s, flags & 0xA000 ? uint32_t(stored.size()) : 0); put<uint32_t>(s, 0); put<uint16_t>(s, 1); put<uint16_t>(s, 8);
  put<uint32_t>(s, arch); put<uint32_t>(s, 0); put<uint32_t>(s, 0); put<uint64_t>(s, flags); put<uint64_t>(s, 0); put<uint64_t>(s, unpacked);
  stored.resize(padded);
  return s + stored;
}
std::string container(const std::string& body) {
  std::string s;
  put<uint32_t>(s, 0xBA55ED50); put<uint16_t>(s, 1); put<uint16_t>(s, 16); put<uint64_t>(s, body.size());
  return s + body;
}
}  // namespace

TEST(Fatbin, NewestPtxWins) {
  const std::string old_ptx = ".version 6.0 // old", new_ptx = ".version 7.0 // new", other = ".version 7.0 // more";
  const std::string image = container(entry(2, 90, 0x11, "ELF", 0) + entry(1, 70, 0x11, old_ptx, 0) + entry(1, 80, 0x11, new_ptx, 0) + entry(1, 80, 0x11, other, 0));
  ASSERT_TRUE(jit::is_fatbin(image));
  auto ptx = jit::ptx_in_fatbin(image);
  ASSERT_TRUE(ptx.ok()) << ptx.error().detail;
  EXPECT_EQ(*ptx, (std::vector<std::string>{new_ptx, other}));
  struct { uint32_t magic, version; const char* data; void* rest; } wrapper{0x466243B1, 1, image.data(), nullptr};
  auto wrapped = jit::ptx_in_fatbin({reinterpret_cast<const char*>(&wrapper), sizeof wrapper});
  ASSERT_TRUE(wrapped.ok());
  EXPECT_EQ(wrapped->size(), 2u);
  for (size_t n = 16; n < image.size(); n += 5) EXPECT_FALSE(jit::ptx_in_fatbin(std::string_view(image).substr(0, n)).ok()) << n;
  EXPECT_FALSE(jit::ptx_in_fatbin(container(entry(2, 90, 0x11, "ELF", 0))).ok());
  EXPECT_FALSE(jit::is_fatbin(".version 7.0\n.target sm_70\n"));
}

TEST(Fatbin, Lz4) {
  // "abcabcabcabcabcabcX" + 5 literals: a match that overlaps itself, then the obligatory literals at the end.
  const std::string text = "abcabcabcabcabcabcXYZUVW";
  std::string packed = "\x3B" "abc";      // 3 literals, match of 11 + 4
  packed += '\x03'; packed += '\0';       // distance 3
  packed += "\x60" "XYZUVW";
  std::string out(text.size(), '\0');
  ASSERT_TRUE(jit::lz4_decompress(packed, &out));
  EXPECT_EQ(out, text);
  auto ptx = jit::ptx_in_fatbin(container(entry(1, 80, 0x2011, packed, text.size())));
  ASSERT_TRUE(ptx.ok()) << ptx.error().detail;
  EXPECT_EQ((*ptx)[0], text);
  // Long lengths, and damage of every byte: no crash, no overrun.
  std::string longer = "\xFF" + std::string(1, char(255)) + std::string(1, char(5)) + std::string(275, 'q') + std::string("\x01\x00", 2) + std::string(1, char(10));
  std::string big(275 + 15 + 10 + 4, '\0');
  ASSERT_TRUE(jit::lz4_decompress(longer + "\x10" + "q", &(big += 'x')));
  EXPECT_EQ(big, std::string(305, 'q'));
  for (size_t i = 0; i < packed.size(); i++) {
    for (int bit = 0; bit < 8; bit++) {
      std::string bad = packed;
      bad[i] = char(bad[i] ^ (1 << bit));
      std::string buffer(text.size(), '\0');
      (void)jit::lz4_decompress(bad, &buffer);
    }
    std::string buffer(text.size(), '\0');
    EXPECT_FALSE(jit::lz4_decompress(std::string_view(packed).substr(0, i), &buffer));
  }
}
