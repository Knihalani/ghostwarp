#include "jit/engine/disk_cache.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "base/status.h"
#include "base/types.h"

namespace gw::jit {

namespace {

constexpr uint64_t kMagic = 0x3165646f63776721ull;  // "!gwcode1"
constexpr uint64_t kMaxBytes = 512ull << 20;
struct Header { uint64_t magic, key_a, key_b, size, checksum; };

// Creates the directory and its parents. The code in it will run with our rights, so it must belong to us and nobody else may write to it.
bool make_private_directory(const std::string& path) {
  for (size_t at = 1; at <= path.size(); at++) {
    if (at == path.size() || path[at] == '/') mkdir(path.substr(0, at).c_str(), 0700);
  }
  struct stat s;
  return !stat(path.c_str(), &s) && S_ISDIR(s.st_mode) && s.st_uid == geteuid() && !(s.st_mode & (S_IWGRP | S_IWOTH)) && !access(path.c_str(), R_OK | W_OK | X_OK);
}

bool read_file(const std::string& path, std::string* out) {
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  struct stat s;
  bool ok = !fstat(fd, &s) && S_ISREG(s.st_mode) && uint64_t(s.st_size) <= kMaxBytes;
  if (ok) {
    out->resize(size_t(s.st_size));
    size_t at = 0;
    while (at < out->size()) {
      const ssize_t n = read(fd, out->data() + at, out->size() - at);
      if (n <= 0) break;
      at += size_t(n);
    }
    ok = at == out->size();
    futimens(fd, nullptr);  // recently used
  }
  close(fd);
  return ok;
}

}  // namespace

CacheKey CacheKey::mix(uint64_t v) const { return {hash_combine(a, v), hash_combine(b ^ 0x5bd1e9955bd1e995ull, v)}; }

DiskCache::DiskCache(const std::string& directory) {
  if (directory == "off") return;
  std::string d = directory;
  if (d.empty()) {
    const char* base = std::getenv("XDG_CACHE_HOME");  // not ours, so not in config()
    const char* home = std::getenv("HOME");
    if (base && *base == '/') d = std::string(base) + "/ghostwarp";
    else if (home && *home == '/') d = std::string(home) + "/.cache/ghostwarp";
    else return;
  }
  if (!make_private_directory(d)) {
    log(1, "no code cache: %s is not a private, writable directory", d.c_str());
    return;
  }
  dir_ = d;
  prune();
}

std::string DiskCache::path(const CacheKey& k) const {
  char name[48];
  std::snprintf(name, sizeof name, "/%016llx%016llx.gw", static_cast<unsigned long long>(k.a), static_cast<unsigned long long>(k.b));
  return dir_ + name;
}

bool DiskCache::contains(const CacheKey& k) const { return enabled() && !access(path(k).c_str(), R_OK); }

std::optional<std::string> DiskCache::load(const CacheKey& k) const {
  if (!enabled()) return std::nullopt;
  const std::string file = path(k);
  std::string data;
  if (!read_file(file, &data)) return std::nullopt;
  Header h{};
  if (data.size() >= sizeof h) std::memcpy(&h, data.data(), sizeof h);
  const bool good = h.magic == kMagic && h.key_a == k.a && h.key_b == k.b && h.size == data.size() - sizeof h &&
                    h.checksum == hash_bytes(data.data() + sizeof h, data.size() - sizeof h, k.a);
  if (!good) {
    log(2, "code cache: %s is damaged, removed", file.c_str());
    unlink(file.c_str());
    return std::nullopt;
  }
  data.erase(0, sizeof h);
  return data;
}

void DiskCache::store(const CacheKey& k, std::string_view payload) const {
  if (!enabled()) return;
  static std::atomic<uint32_t> serial{0};
  const std::string file = path(k), temporary = file + "." + std::to_string(getpid()) + "." + std::to_string(serial++) + ".tmp";
  const int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  if (fd < 0) return;
  const Header h{kMagic, k.a, k.b, payload.size(), hash_bytes(payload.data(), payload.size(), k.a)};
  auto put = [&](const char* p, size_t n) {
    while (n) {
      const ssize_t w = write(fd, p, n);
      if (w <= 0) return false;
      p += w;
      n -= size_t(w);
    }
    return true;
  };
  const bool written = put(reinterpret_cast<const char*>(&h), sizeof h) && put(payload.data(), payload.size());
  if (close(fd) || !written || rename(temporary.c_str(), file.c_str())) unlink(temporary.c_str());
}

// Keeps the directory below kMaxBytes by dropping what was not used for longest. Also removes temporary files of processes that died.
void DiskCache::prune() const {
  struct Entry { std::string path; uint64_t bytes; time_t used; };
  std::vector<Entry> entries;
  uint64_t total = 0;
  DIR* d = opendir(dir_.c_str());
  if (!d) return;
  const time_t now = time(nullptr);
  while (dirent* e = readdir(d)) {
    const std::string_view name = e->d_name;
    const std::string file = dir_ + "/" + e->d_name;
    struct stat s;
    if (!(name.ends_with(".gw") || name.ends_with(".tmp")) || lstat(file.c_str(), &s) || !S_ISREG(s.st_mode)) continue;
    if (name.ends_with(".tmp")) {
      if (now - s.st_mtime > 3600) unlink(file.c_str());
      continue;
    }
    entries.push_back({file, uint64_t(s.st_size), s.st_mtime});
    total += uint64_t(s.st_size);
  }
  closedir(d);
  if (total <= kMaxBytes) return;
  std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.used < b.used; });
  for (const Entry& e : entries) {
    if (total <= kMaxBytes / 4 * 3) break;
    if (!unlink(e.path.c_str())) total -= e.bytes;
  }
}

}  // namespace gw::jit
