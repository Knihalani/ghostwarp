#include "cuda/fatbin.h"

#include <cstring>

#include "cuda/registry.h"
#include "support/gw_test.h"

using namespace gw::cuda;

TEST(FatBinary, ReaderFindsTheNewestPtx) {
  const std::string f = pack_fat_binary({{kEntryPtx, 70, "old"}, {kEntryElf, 90, "\177ELF"}, {kEntryPtx, 80, "new"}, {kEntryPtx, 75, "between"}});
  EXPECT_EQ(extract_ptx(f.data()), "new");
}
TEST(FatBinary, EntriesOfOneArchitectureBelongTogether) {
  const std::string f = pack_fat_binary({{kEntryPtx, 70, "one"}, {kEntryPtx, 70, "two"}});
  EXPECT_EQ(extract_all_ptx(f.data()), (std::vector<std::string>{"one", "two"}));
}
TEST(FatBinary, NoPtxIsEmpty) {
  const std::string f = pack_fat_binary({{kEntryElf, 90, "\177ELF"}});
  EXPECT_EQ(extract_ptx(f.data()), "");
  EXPECT_EQ(extract_ptx("something else, long enough"), "");
}
TEST(FatBinary, DamagedSizesAreNotFollowed) {
  std::string f = pack_fat_binary({{kEntryPtx, 70, "text"}});
  reinterpret_cast<EntryHeader*>(f.data() + sizeof(FatHeader))->padded_bytes = ~uint64_t(0);
  EXPECT_EQ(extract_ptx(f.data()), "");
}

// Written by hand after the description of the format: 5 literals "abcab", then 9 bytes from 3 back, then the literals "xyz".
constexpr char kBlock[] = {0x55, 'a', 'b', 'c', 'a', 'b', 3, 0, 0x30, 'x', 'y', 'z'};
TEST(Lz4, OverlappingMatch) {
  char out[17];
  ASSERT_TRUE(lz4_decompress(kBlock, sizeof kBlock, out, sizeof out));
  EXPECT_EQ(std::string(out, sizeof out), "abcabcabcabcabxyz");
}
TEST(Lz4, LongLiteralRun) {
  std::string block = {char(0xf0), char(255), 10};  // 15 + 255 + 10 literals
  block += std::string(280, 'q');
  std::string out(280, 0);
  ASSERT_TRUE(lz4_decompress(block.data(), block.size(), out.data(), out.size()));
  EXPECT_EQ(out, std::string(280, 'q'));
}
TEST(Lz4, DamagedDataFail) {
  char out[17];
  for (size_t n = 0; n < sizeof kBlock; n++) EXPECT_FALSE(lz4_decompress(kBlock, n, out, sizeof out)) << n;
  char far[] = {0x10, 'a', 9, 0};  // refers to before the beginning
  EXPECT_FALSE(lz4_decompress(far, sizeof far, out, 5));
  EXPECT_FALSE(lz4_decompress(kBlock, sizeof kBlock, out, 16));  // too small
}
TEST(FatBinary, CompressedEntry) {
  std::string f = pack_fat_binary({{kEntryPtx, 70, std::string(kBlock, sizeof kBlock)}});
  auto* e = reinterpret_cast<EntryHeader*>(f.data() + sizeof(FatHeader));
  e->flags |= kFlagLz4;
  e->compressed_bytes = sizeof kBlock;
  e->uncompressed_bytes = 17;
  EXPECT_EQ(extract_ptx(f.data()), "abcabcabcabcabxyz");
}
