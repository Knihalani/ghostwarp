// fatbin.h - NVIDIA's fat binary container. Written by our `fatbinary` tool, read by the runtime, the driver and NVRTC.
//
// A container is a FatHeader followed by entries, each an EntryHeader and its payload (padded to 8 bytes). Our writer and reader agree with each
// other; files produced by NVIDIA's own tools have not been tested.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gw::cuda {

inline constexpr uint32_t kContainerMagic = 0xBA55ED50;

struct FatHeader { uint32_t magic; uint16_t version, header_bytes; uint64_t body_bytes; };
static_assert(sizeof(FatHeader) == 16);

struct EntryHeader {
  uint16_t kind, version;
  uint32_t header_bytes;
  uint64_t padded_bytes;
  uint32_t compressed_bytes, options_offset;
  uint16_t minor, major;
  uint32_t arch;  // 70 for sm_70
  uint32_t name_offset, name_bytes;
  uint64_t flags, zero, uncompressed_bytes;
};
static_assert(sizeof(EntryHeader) == 64);

enum : uint16_t { kEntryPtx = 1, kEntryElf = 2 };
enum : uint64_t { kFlag64Bit = 1, kFlagLinux = 0x10, kFlagLz4 = 0x2000, kFlagZstd = 0x8000 };

struct FatImage { uint16_t kind; uint32_t arch; std::string data; };

std::string pack_fat_binary(const std::vector<FatImage>& images);

// The PTX of a container: all entries for the newest architecture in it. More than one means that they are to be linked (cuLinkComplete makes such files).
std::vector<std::string> extract_all_ptx(const void* fatbin);

// Decompresses an LZ4 block into exactly `bytes` bytes. False if the data are damaged.
bool lz4_decompress(const char* in, size_t in_bytes, char* out, size_t bytes);

}  // namespace gw::cuda
