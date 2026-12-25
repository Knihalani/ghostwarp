#include "aot/profile.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>

#include "base/types.h"

namespace gw::aot {

struct Profile::Table {
  static constexpr uint32_t kMagic = 0x46505747, kVersion = 1, kRecords = 255;  // "GWPF"; a prime-sized-enough table in 64 KB
  uint32_t magic, version;
  uint64_t reserved[29];
  LaunchRecord record[kRecords];
};

std::unique_ptr<Profile> Profile::open(const std::string& dir, uint64_t source, bool create) {
  if (dir.empty()) return nullptr;
  char name[32];
  std::snprintf(name, sizeof name, "/%016llx.gwprof", static_cast<unsigned long long>(source));
  return open_file(dir + name, create);
}

std::unique_ptr<Profile> Profile::open_file(const std::string& path, bool create) {
  const int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW | (create ? O_CREAT : 0), 0600);
  if (fd < 0) return nullptr;
  struct stat s;
  bool usable = fstat(fd, &s) == 0 && S_ISREG(s.st_mode) && s.st_uid == geteuid() && !(s.st_mode & 022);
  if (usable && s.st_size == 0) usable = create && ftruncate(fd, sizeof(Table)) == 0;  // sparse: only touched records take space
  else if (usable) usable = size_t(s.st_size) == sizeof(Table);
  void* m = usable ? mmap(nullptr, sizeof(Table), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
  close(fd);
  if (m == MAP_FAILED) return nullptr;
  std::unique_ptr<Profile> p(new Profile);
  p->table_ = static_cast<Table*>(m);
  uint32_t fresh = 0;
  if (__atomic_compare_exchange_n(&p->table_->magic, &fresh, Table::kMagic, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) p->table_->version = Table::kVersion;
  else if (fresh != Table::kMagic || (p->table_->version != Table::kVersion && p->table_->version != 0)) return nullptr;
  return p;
}
Profile::~Profile() { if (table_) munmap(table_, sizeof(Table)); }

void Profile::note(uint64_t kernel, const KernelInfo& k, const GwLaunch& launch, uint32_t contract, const uint64_t* slots, uint64_t nanoseconds) {
  uint64_t key = hash_combine(kernel, contract);
  for (uint32_t b : launch.block) key = hash_combine(key, b);
  key = hash_combine(key, launch.dynamic_shared) | 1;
  const uint32_t n = std::min<uint32_t>(uint32_t(k.slots.size()), LaunchRecord::kSlots);
  for (uint32_t probe = 0; probe < 16; probe++) {
    LaunchRecord& r = table_->record[(key + probe) % Table::kRecords];
    uint64_t owner = __atomic_load_n(&r.kernel, __ATOMIC_ACQUIRE);
    if (owner == 0) {                // claim it with an odd marker, fill it in, then publish
      if (!__atomic_compare_exchange_n(&r.launches, &owner, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return;  // somebody else is filling it in: skip this note
      for (int a = 0; a < 3; a++) { r.block[a] = launch.block[a]; r.grid_least[a] = r.grid_most[a] = launch.grid[a]; }
      r.dynamic_shared = launch.dynamic_shared;
      r.contract = contract;
      r.slots = n;
      r.constant = n == 0 ? 0 : (1u << n) - 1;
      for (uint32_t s = 0; s < n; s++) r.slot[s] = slots[s];
      r.threads = launch.nblocks * launch.threads_per_block;
      r.nanoseconds = nanoseconds;
      __atomic_store_n(&r.kernel, kernel, __ATOMIC_RELEASE);
      return;
    }
    if (owner != kernel || r.contract != contract || r.dynamic_shared != launch.dynamic_shared || !std::equal(launch.block, launch.block + 3, r.block)) continue;
    auto add = [](uint64_t& to, uint64_t v) { __atomic_store_n(&to, __atomic_load_n(&to, __ATOMIC_RELAXED) + v, __ATOMIC_RELAXED); };
    add(r.launches, 1);
    add(r.threads, launch.nblocks * launch.threads_per_block);
    add(r.nanoseconds, nanoseconds);
    for (int a = 0; a < 3; a++) {
      if (launch.grid[a] < r.grid_least[a]) r.grid_least[a] = launch.grid[a];
      if (launch.grid[a] > r.grid_most[a]) r.grid_most[a] = launch.grid[a];
    }
    uint32_t changed = 0;
    for (uint32_t s = 0; s < std::min(n, r.slots); s++) changed |= uint32_t(r.slot[s] != slots[s]) << s;
    if (changed & r.constant) __atomic_fetch_and(&r.constant, ~changed, __ATOMIC_RELAXED);
    return;
  }
}

std::vector<LaunchRecord> Profile::records() const {
  std::vector<LaunchRecord> v;
  for (const LaunchRecord& r : table_->record) if (__atomic_load_n(&r.kernel, __ATOMIC_ACQUIRE)) v.push_back(r);
  std::sort(v.begin(), v.end(), [](const LaunchRecord& a, const LaunchRecord& b) { return a.nanoseconds != b.nanoseconds ? a.nanoseconds > b.nanoseconds : a.launches > b.launches; });
  return v;
}

bool worth_specialising(const LaunchRecord& r) { return r.launches >= 8 || r.nanoseconds >= 20'000'000; }

Specialisation specialise(const LaunchRecord& r, const KernelInfo& k) {
  Specialisation s;
  s.block = {r.block[0], r.block[1], r.block[2]};
  if (std::equal(r.grid_least, r.grid_least + 3, r.grid_most)) s.grid = {r.grid_least[0], r.grid_least[1], r.grid_least[2]};
  for (uint32_t i = 0; i < std::min<uint32_t>(r.slots, uint32_t(k.slots.size())); i++) {
    const ParamKind kind = k.slots[i].kind;
    if (!(r.constant >> i & 1) || (kind != ParamKind::Int && kind != ParamKind::UInt)) continue;
    s.guards.push_back({jit::Guard::SlotEquals, uint16_t(i), 0, r.slot[i], 0});
  }
  return s;
}

}  // namespace gw::aot
