#include "aot/cache.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "base/env.h"

namespace gw::aot {
namespace {

constexpr size_t page_up(size_t n) { return (n + kPage - 1) & ~size_t(kPage - 1); }

bool write_all(int fd, const void* p, size_t n, off_t at) {
  const char* c = static_cast<const char*>(p);
  while (n) {
    const ssize_t w = pwrite(fd, c, n, at);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) return false;
    c += w; n -= size_t(w); at += w;
  }
  return true;
}

std::string file_of(const std::string& dir, uint64_t key) {
  char name[32];
  std::snprintf(name, sizeof name, "/%016llx.gwpack", static_cast<unsigned long long>(key));
  return dir + name;
}

// mkdir -p for the last two components: ~/.cache/ghostwarp on a fresh account.
bool make_directory(const std::string& d) {
  if (mkdir(d.c_str(), 0700) == 0 || errno == EEXIST) return true;
  if (errno != ENOENT) return false;
  const size_t slash = d.rfind('/');
  return slash != 0 && slash != d.npos && (mkdir(d.substr(0, slash).c_str(), 0700) == 0 || errno == EEXIST) && (mkdir(d.c_str(), 0700) == 0 || errno == EEXIST);
}

}  // namespace

std::string cache_directory() {
  std::string d = config().cache_dir;
  if (d == "off") return {};
  if (d.empty()) {
    const char *x = std::getenv("XDG_CACHE_HOME"), *h = std::getenv("HOME");
    if (x && x[0] == '/') d = std::string(x) + "/ghostwarp";
    else if (h && h[0] == '/') d = std::string(h) + "/.cache/ghostwarp";
    else return {};
  }
  struct stat s;
  if (stat(d.c_str(), &s) != 0 && (!make_directory(d) || stat(d.c_str(), &s) != 0)) return {};
  if (!S_ISDIR(s.st_mode) || s.st_uid != geteuid() || (s.st_mode & 022)) {
    log(1, "code cache %s is not used: it must be a directory of this user that nobody else can write to", d.c_str());
    return {};
  }
  return d;
}

Pack::File::~File() { if (fd >= 0) close(fd); }
Pack::Mapping::~Mapping() { if (p) munmap(p, bytes); }

std::shared_ptr<Pack::Mapping> Pack::map(int fd, size_t offset, size_t bytes) {
  void* p = mmap(nullptr, page_up(bytes), PROT_READ | PROT_EXEC, MAP_PRIVATE, fd, off_t(offset));
  if (p == MAP_FAILED) return nullptr;
  auto m = std::make_shared<Mapping>();
  m->p = static_cast<char*>(p);
  m->bytes = page_up(bytes);
  return m;
}

std::shared_ptr<Pack> Pack::open(const std::string& dir, uint64_t key, bool create) {
  if (dir.empty()) return nullptr;
  std::shared_ptr<Pack> p(new Pack);
  p->path_ = file_of(dir, key);
  p->key_ = key;
  int& fd = p->file_.fd;
  fd = ::open(p->path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (fd < 0) {
    if (!create) return nullptr;
    // Written completely under a private name first: a pack that exists has a valid directory.
    std::string temp = p->path_ + ".XXXXXX";
    File fresh{mkostemp(temp.data(), O_CLOEXEC)};
    if (fresh.fd < 0) return nullptr;
    const PackHeader h{kPackMagic, kPackVersion, key, 0, 0, 0};
    const bool made = ftruncate(fresh.fd, off_t(kPackDirectory)) == 0 && write_all(fresh.fd, &h, sizeof h, 0) && link(temp.c_str(), p->path_.c_str()) == 0;
    const bool lost = !made && errno == EEXIST;  // another process was faster: use its file
    unlink(temp.c_str());
    if (!made && !lost) return nullptr;
    fd = ::open(p->path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return nullptr;
  }
  struct stat s;
  if (fstat(fd, &s) != 0 || !S_ISREG(s.st_mode) || s.st_uid != geteuid() || (s.st_mode & 022) || size_t(s.st_size) < kPackDirectory) return nullptr;
  p->main_ = map(fd, 0, size_t(s.st_size));
  if (!p->main_) return nullptr;
  const PackHeader& h = *p->header();
  if (h.magic != kPackMagic || h.version != kPackVersion || h.key != key) return nullptr;
  return p;
}

// The directory pages are never written through this mapping, so they show what other processes append.
uint32_t Pack::count() const { return std::min<uint32_t>(__atomic_load_n(&header()->count, __ATOMIC_ACQUIRE), kPackEntries); }

// Bytes of an entry: inside the main mapping, or mapped now if the entry is younger than that.
Pack::View Pack::view(const PackEntry& e) const {
  const size_t at = size_t(e.page) * kPage;
  if (at < kPackDirectory || e.bytes == 0 || e.bytes > (size_t(1) << 31)) return {};
  if (at + e.bytes <= main_->bytes) return {{main_->p + at, e.bytes}, main_};
  struct stat s;
  if (fstat(file_.fd, &s) != 0 || at + e.bytes > size_t(s.st_size)) return {};  // never touch a page beyond the end of the file
  auto m = map(file_.fd, at, e.bytes);
  if (!m) return {};
  return {{m->p, e.bytes}, m};
}

std::shared_ptr<Image> Pack::find(uint64_t key) {
  std::lock_guard lock(mu_);
  if (const auto it = images_.find(key); it != images_.end()) return it->second;
  for (uint32_t i = 0, n = count(); i < n; i++) {
    const PackEntry& e = entries()[i];
    if (e.key != key || e.kind != kImageEntry) continue;
    const View v = view(e);
    if (v.bytes.empty()) continue;
    auto image = Image::adopt(v.bytes.data(), v.bytes.size(), v.owner, true);
    if (!image.ok()) { log(1, "%s: entry %u ignored: %s", path_.c_str(), i, image.error().detail.c_str()); continue; }
    return images_[key] = *image;
  }
  return nullptr;
}

std::vector<uint64_t> Pack::keys(uint64_t owner) const {
  std::vector<uint64_t> r;
  for (uint32_t i = 0, n = count(); i < n; i++) if (entries()[i].kind == kImageEntry && (owner == 0 || entries()[i].owner == owner)) r.push_back(entries()[i].key);
  return r;
}

bool Pack::find_note(uint64_t key, std::string* out) {
  std::lock_guard lock(mu_);
  for (uint32_t i = count(); i-- > 0;) {
    const PackEntry& e = entries()[i];
    if (e.key != key || e.kind != kNoteEntry) continue;
    const View mapped = view(e);
    const std::string_view v = mapped.bytes;
    if (v.size() < 8) continue;
    uint64_t sum;
    std::memcpy(&sum, v.data(), 8);
    if (sum != checksum(v.data() + 8, v.size() - 8)) continue;
    *out = v.substr(8);
    return true;
  }
  return false;
}

bool Pack::append(uint64_t key, std::string_view bytes, EntryKind kind, uint64_t owner) {
  std::string note;
  if (kind == kNoteEntry) {          // images carry their checksum themselves
    const uint64_t sum = checksum(bytes.data(), bytes.size());
    note.assign(reinterpret_cast<const char*>(&sum), 8);
    note += bytes;
    bytes = note;
  }
  const File file{::open(path_.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW)};
  const int fd = file.fd;
  if (fd < 0) return false;
  while (flock(fd, LOCK_EX) != 0) if (errno != EINTR) return false;
  PackHeader h;                      // read again: other processes append too
  struct stat s;
  if (pread(fd, &h, sizeof h, 0) != ssize_t(sizeof h) || h.magic != kPackMagic || h.key != key_ || h.count >= kPackEntries || fstat(fd, &s) != 0) return false;
  if (kind == kImageEntry) {
    for (uint32_t i = 0; i < h.count; i++) {
      PackEntry e;
      const off_t at = off_t(sizeof(PackHeader) + i * sizeof e);
      if (pread(fd, &e, sizeof e, at) == ssize_t(sizeof e) && e.key == key && e.kind == kind) return false;
    }
  }
  const size_t at = page_up(std::max<size_t>(size_t(s.st_size), kPackDirectory));
  const PackEntry e{key, bytes.size(), uint32_t(at / kPage), kind, owner};
  // Whole pages, so that a mapping never ends inside a page that a later append extends.
  if (!write_all(fd, bytes.data(), bytes.size(), off_t(at)) || ftruncate(fd, off_t(at + page_up(bytes.size()))) != 0) return false;
  if (!write_all(fd, &e, sizeof e, off_t(sizeof(PackHeader) + h.count * sizeof e))) return false;
  const uint32_t n = h.count + 1;
  return write_all(fd, &n, sizeof n, offsetof(PackHeader, count));
}

void Pack::trim(const std::string& dir, uint64_t limit) {
  DIR* d = opendir(dir.c_str());
  if (!d) return;
  struct File { timespec used; uint64_t bytes; std::string path; };
  std::vector<File> files;
  uint64_t total = 0;
  while (const dirent* e = readdir(d)) {
    const std::string name = e->d_name;
    struct stat s;
    if (name.size() < 7 || name.compare(name.size() - 7, 7, ".gwpack") != 0 || fstatat(dirfd(d), e->d_name, &s, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(s.st_mode)) continue;
    const timespec used = s.st_atim.tv_sec > s.st_mtim.tv_sec ? s.st_atim : s.st_mtim;
    files.push_back({used, uint64_t(s.st_blocks) * 512, dir + "/" + name});
    total += files.back().bytes;
  }
  closedir(d);
  std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.used.tv_sec != b.used.tv_sec ? a.used.tv_sec < b.used.tv_sec : a.used.tv_nsec < b.used.tv_nsec; });
  for (const File& f : files) {
    if (total <= limit) break;
    if (unlink(f.path.c_str()) == 0) total -= f.bytes;
  }
}

}  // namespace gw::aot
