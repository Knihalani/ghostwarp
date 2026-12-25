// format.h - the ghostwarp code image: machine code of kernels plus everything the engine must know to launch them, in one flat blob.
//
// One format for every way in which code reaches a process: embedded in an executable by gwcc, inside a fat binary, or in the on-disk cache.
// The blob is position independent. Using it takes an mmap (file) or an mprotect (embedded), no linker, no parser, no allocation.
//
//   +--------------------------------+ 0          the base is page aligned in memory
//   | ImageHeader                    |
//   | KernelEntry[]  VariantEntry[]  |
//   | ImportEntry[]  FixupEntry[]    |            all references are byte offsets from the base
//   | metadata streams, names        |            see codec.h
//   | constants (.rodata)            |
//   | code (.text)                   |
//   +--------------------------------+ patch      page aligned; absent if nothing needs an address
//   | import slots, .data.rel.ro     |            the only bytes that are ever written, once, by Image::bind
//   +--------------------------------+ bytes
//
// Everything below `patch` is mapped read+execute and stays shared between processes. Little endian, x86-64 only.
#pragma once
#include <cstdint>

namespace gw::aot {

inline constexpr uint32_t kImageMagic = 0x4D495747;  // "GWIM"
inline constexpr uint16_t kImageVersion = 1;
inline constexpr uint32_t kPage = 4096;

struct ImageHeader {
  uint32_t magic;
  uint16_t version, code_abi;        // kImageVersion, GW_CODE_ABI
  uint64_t bytes;                    // size of the whole blob
  uint64_t checksum;                 // checksum() of bytes [24, bytes). Verified for files, not for embedded images
  // ---- covered by the checksum from here on
  uint64_t source;                   // hash of what the image was made from, chosen by the producer
  uint32_t patch;                    // offset of the writable part, 0 = none
  uint32_t code, code_bytes;
  uint32_t kernels, kernel_count;    // offset and length of each table
  uint32_t variants, variant_count;
  uint32_t imports, import_count;
  uint32_t fixups, fixup_count;
  uint32_t program, program_bytes;   // ProgramInfo stream, 0 = none
  uint32_t align;                    // strictest alignment of anything inside: what an in-place use must respect
};
static_assert(sizeof(ImageHeader) == 88);

struct KernelEntry {
  uint32_t name, name_bytes;
  uint32_t info, info_bytes;         // KernelInfo stream
  uint32_t summary, summary_words;   // analysis::encode(KernelSummary), 8-byte aligned; opaque to this module
  uint64_t content;                  // jit::Kernel::content_hash()
};
static_assert(sizeof(KernelEntry) == 32);

enum EntryPoint : uint32_t { kEntryBlocks, kEntryBox, kEntryInline, kEntryThreads, kEntryLogBlocks, kEntryPoints };

struct VariantEntry {
  uint32_t kernel;                   // index of its KernelEntry
  uint32_t spec, spec_bytes;         // CompileSpec, then CodeTraits
  uint8_t isa, fp16, bf16, reserved; // what the CPU must have; readable without decoding the spec
  uint64_t key;                      // CompileSpec::key()
  float cost;                        // expected ns per thread: orders variants that were never measured
  uint32_t code_bytes;
  uint32_t entry[kEntryPoints];      // offsets, 0 = not available
  uint32_t reserved2;
};
static_assert(sizeof(VariantEntry) == 56);

// A symbol outside the image: a runtime function of base/abi.h or a module variable. Its address goes into the 8-byte slot.
struct ImportEntry { uint32_t name, name_bytes, slot; };
// 8 bytes at `at` := base of the image + value (import < 0), or address of import + value.
struct FixupEntry { uint32_t at; int32_t import; int64_t value; };
static_assert(sizeof(ImportEntry) == 12 && sizeof(FixupEntry) == 16);

}  // namespace gw::aot
