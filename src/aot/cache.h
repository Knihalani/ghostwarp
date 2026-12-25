// cache.h - the mappable code cache. No LLVM.
//
// One file, a pack, per program (or any other owner of code: a fused launch group, a Python session). A pack is a directory page range followed by page-aligned
// code images. A process maps the whole pack once, read+execute and private; from then on a hit is a table lookup plus one checksum: no system call, no linking,
// no parsing. Pages are shared between all processes that run the same program.
//
//   0        PackHeader, PackEntry[kPackEntries]
//   16384    image, image, ...                         each at a multiple of the page size, never moved or changed
//
// Writers append under flock() and publish an entry by raising PackHeader::count last, so readers need no lock. A torn or damaged image fails its checksum and is
// treated as a miss. Packs are never truncated or rewritten in place, so a mapped page cannot vanish: old packs are unlinked.
//
// The directory must belong to this user and must not be writable by others: code from it is executed.
#pragma once
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "aot/image.h"

namespace gw::aot {

struct PackEntry {
  uint64_t key;                      // of the content: kernel content hash and CompileSpec::key(), see image_key()
  uint64_t bytes;
  uint32_t page, kind;               // file offset / 4096; EntryKind
  uint64_t owner;                    // images: content hash of the kernel, so that all code of a kernel is found without touching the images
};
struct PackHeader {
  uint32_t magic, version;
  uint64_t key;                      // the pack's own key: detects renamed files
  uint32_t count, reserved0;         // published entries
  uint64_t reserved1;
};
inline constexpr uint32_t kPackMagic = 0x4B505747, kPackVersion = 1;  // "GWPK"
inline constexpr size_t kPackDirectory = 16384, kPackEntries = (kPackDirectory - sizeof(PackHeader)) / sizeof(PackEntry);
static_assert(sizeof(PackEntry) == 32 && sizeof(PackHeader) == 32);

enum EntryKind : uint32_t { kImageEntry = 1, kNoteEntry = 2 /* arbitrary bytes: tuner decisions, launch profiles */ };

inline uint64_t image_key(uint64_t kernel_content, uint64_t spec_key) { return hash_combine(kernel_content, spec_key); }

class Pack {
 public:
  // Opens or, with `create`, makes the pack for `key` in `dir`. Null if there is none, or if the cache is off or unusable: never an error, since a cache may be absent.
  static std::shared_ptr<Pack> open(const std::string& dir, uint64_t key, bool create);

  // The image for `key`, verified, not yet bound. Null on a miss. Thread-safe; the same key gives the same image for the life of the pack.
  std::shared_ptr<Image> find(uint64_t key);
  // Keys of all images, or of all images of one kernel, in the order in which they were stored. Reads the directory only.
  std::vector<uint64_t> keys(uint64_t owner = 0) const;
  // Appends. false if the pack is full, the key exists already, or the file system refuses; the caller then goes on without a cache. Slow (I/O): call it from the
  // compile thread.
  bool store(uint64_t key, std::string_view image, uint64_t owner = 0) { return append(key, image, kImageEntry, owner); }

  bool store_note(uint64_t key, std::string_view bytes) { return append(key, bytes, kNoteEntry, 0); }
  // The newest note with this key.
  bool find_note(uint64_t key, std::string* out);

  // Unlinks packs that were not used for the longest time until the directory holds at most `bytes`.
  static void trim(const std::string& dir, uint64_t bytes);

 private:
  Pack() = default;
  struct File { int fd = -1; ~File(); };
  struct Mapping { char* p = nullptr; size_t bytes = 0; ~Mapping(); };
  struct View { std::string_view bytes; std::shared_ptr<Mapping> owner; };
  static std::shared_ptr<Mapping> map(int fd, size_t offset, size_t bytes);
  bool append(uint64_t key, std::string_view bytes, EntryKind kind, uint64_t owner);
  const PackHeader* header() const { return reinterpret_cast<const PackHeader*>(main_->p); }
  const PackEntry* entries() const { return reinterpret_cast<const PackEntry*>(main_->p + sizeof(PackHeader)); }
  uint32_t count() const;
  View view(const PackEntry& e) const;

  std::string path_;
  uint64_t key_ = 0;
  File file_;                        // read-only; kept to map images that arrive later
  std::shared_ptr<Mapping> main_;    // the file as it was when the pack was opened. Images share ownership, so they may outlive the pack
  std::mutex mu_;
  std::unordered_map<uint64_t, std::shared_ptr<Image>> images_;
};

// config().cache_dir resolved and created with mode 0700. Empty if the cache is off or the directory cannot be trusted.
std::string cache_directory();

}  // namespace gw::aot
