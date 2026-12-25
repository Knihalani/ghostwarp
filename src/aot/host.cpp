#include "aot/host.h"

#include <cpuid.h>
#include <fcntl.h>
#include <immintrin.h>
#include <linux/perf_event.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "base/env.h"
#include "base/types.h"

namespace gw::aot {
namespace {

constexpr uint32_t kMagic = 0x54485747, kSlots = 16;  // "GWHT"
constexpr int64_t kMaxAge = 600;     // seconds

struct Identity {                    // what makes facts valid
  uint32_t leaf1[4], leaf7[4];
  uint64_t xcr0, affinity, cgroup;
};
struct Facts {
  uint32_t magic, bytes;
  uint64_t check;                    // hash of everything behind it
  Identity id;
  int64_t written;                   // CLOCK_REALTIME seconds; also orders the slots for replacement
  uint32_t best, fp16, bf16, gather, cores, physical_cores, smt, slots;
  double quota, tsc_ghz;
  uint64_t l1d, l2, l3;
  char name[104];
};
static_assert(sizeof(Facts) == 256);
uint64_t check_of(const Facts& f) { return hash_bytes(&f.id, sizeof f - offsetof(Facts, id)); }

std::string& override_path() { static std::string s; return s; }
// The checks of open_file() make it harmless that others can create files in /dev/shm.
void path_of(char* out, size_t n) {
  if (!override_path().empty()) { std::snprintf(out, n, "%s", override_path().c_str()); return; }
  const char* runtime = std::getenv("XDG_RUNTIME_DIR");
  if (runtime && runtime[0] == '/') std::snprintf(out, n, "%s/ghostwarp.host", runtime);
  else std::snprintf(out, n, "/dev/shm/ghostwarp.%u.host", unsigned(geteuid()));
}
int open_file(int flags) {
  if (override_path().empty() && config().cache_dir == "off") return -1;  // the user wants no files
  char path[512];
  path_of(path, sizeof path);
  const int fd = open(path, flags | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (fd < 0) return -1;
  struct stat s;
  if (fstat(fd, &s) == 0 && S_ISREG(s.st_mode) && s.st_uid == geteuid() && !(s.st_mode & 022)) return fd;
  close(fd);
  return -1;
}

__attribute__((target("xsave"))) uint64_t read_xcr0() { return _xgetbv(0); }

// Named so that gwinstant recognises it: in a patched program these two CPUIDs come from memory, after the patch has compared them with the hardware.
extern "C" __attribute__((noinline)) void gw_startup_identity(uint32_t* leaf1, uint32_t* leaf7) {
  __cpuid(1, leaf1[0], leaf1[1], leaf1[2], leaf1[3]);
  __cpuid_count(7, 0, leaf7[0], leaf7[1], leaf7[2], leaf7[3]);
}

Identity identity() {
  Identity id{};
  gw_startup_identity(id.leaf1, id.leaf7);
  id.leaf1[1] &= 0x0000ff00;         // the rest names the logical CPU
  if (id.leaf1[2] >> 27 & 1) id.xcr0 = read_xcr0();
  cpu_set_t set;
  CPU_ZERO(&set);
  sched_getaffinity(0, sizeof set, &set);
  id.affinity = hash_combine(hash_bytes(&set, sizeof set), config().threads);  // l1d and l2 depend on GW_THREADS
  char text[2048];
  const int fd = open("/proc/self/cgroup", O_RDONLY | O_CLOEXEC);
  if (fd >= 0) {
    const ssize_t n = read(fd, text, sizeof text);
    id.cgroup = hash_bytes(text, n > 0 ? size_t(n) : 0);
    close(fd);
  }
  return id;
}
int64_t wall_seconds() { timespec t; clock_gettime(CLOCK_REALTIME_COARSE, &t); return t.tv_sec; }

int read_slots(int fd, Facts (&slots)[kSlots]) { std::memset(slots, 0, sizeof slots); return int(pread(fd, slots, sizeof slots, 0)); }
bool valid(const Facts& f) { return f.magic == kMagic && f.bytes == sizeof f && f.check == check_of(f); }

}  // namespace

void set_host_file(std::string path) { override_path() = std::move(path); }

double kernel_tsc_ghz() {
  perf_event_attr a{};
  a.type = PERF_TYPE_SOFTWARE;
  a.size = sizeof a;
  a.config = PERF_COUNT_SW_DUMMY;
  a.exclude_kernel = a.exclude_hv = 1;
  const int fd = int(syscall(SYS_perf_event_open, &a, 0, -1, -1, PERF_FLAG_FD_CLOEXEC));
  if (fd < 0) return 0;
  double ghz = 0;
  void* m = mmap(nullptr, size_t(sysconf(_SC_PAGESIZE)), PROT_READ, MAP_SHARED, fd, 0);
  if (m != MAP_FAILED) {
    const auto* p = static_cast<const perf_event_mmap_page*>(m);
    if (p->cap_user_time && p->time_mult) ghz = double(1ull << p->time_shift) / double(p->time_mult);  // ns = ticks * mult >> shift
    munmap(m, size_t(sysconf(_SC_PAGESIZE)));
  }
  close(fd);
  return ghz > 0.1 && ghz < 20 ? ghz : 0;
}

bool recall_host(CpuCaps* out) {
  const int fd = open_file(O_RDONLY);
  if (fd < 0) return false;
  Facts slots[kSlots];
  read_slots(fd, slots);
  close(fd);
  const Identity id = identity();
  const int64_t now = wall_seconds();
  for (const Facts& f : slots) {
    if (!valid(f) || std::memcmp(&f.id, &id, sizeof id) != 0 || now - f.written > kMaxAge || f.written > now + 5) continue;
    if (f.best == uint32_t(Isa::Amx) && syscall(SYS_arch_prctl, 0x1023 /* ARCH_REQ_XCOMP_PERM */, 18) != 0) return false;
    CpuCaps& c = *out;
    c.best = Isa(f.best);
    c.avx512_fp16 = f.fp16;
    c.avx512_bf16 = f.bf16;
    c.fast_gather = f.gather;
    c.cores = f.cores;
    c.physical_cores = f.physical_cores;
    c.smt = f.smt;
    c.slots = f.slots;
    c.quota = f.quota;
    c.tsc_ghz = f.tsc_ghz;
    c.l1d = f.l1d;
    c.l2 = f.l2;
    c.l3 = f.l3;
    c.name.assign(f.name, strnlen(f.name, sizeof f.name));
    return true;
  }
  return false;
}

void remember_host(const CpuCaps& c) {
  const int fd = open_file(O_RDWR | O_CREAT);
  if (fd < 0) return;
  Facts slots[kSlots];
  read_slots(fd, slots);
  Facts f{};
  f.magic = kMagic;
  f.bytes = sizeof f;
  f.id = identity();
  f.written = wall_seconds();
  f.best = uint32_t(c.best);
  f.fp16 = c.avx512_fp16;
  f.bf16 = c.avx512_bf16;
  f.gather = c.fast_gather;
  f.cores = c.cores;
  f.physical_cores = c.physical_cores;
  f.smt = c.smt;
  f.slots = c.slots;
  f.quota = c.quota;
  f.tsc_ghz = c.tsc_ghz;
  f.l1d = c.l1d;
  f.l2 = c.l2;
  f.l3 = c.l3;
  std::snprintf(f.name, sizeof f.name, "%s", c.name.c_str());
  f.check = check_of(f);
  // The slot of the same situation, else a damaged or empty one, else the oldest.
  uint32_t at = 0;
  int64_t least = INT64_MAX;
  for (uint32_t i = 0; i < kSlots; i++) {
    const bool good = valid(slots[i]);
    if (good && std::memcmp(&slots[i].id, &f.id, sizeof f.id) == 0) { at = i; break; }
    const int64_t age = good ? slots[i].written : 0;
    if (age < least) { least = age; at = i; }
  }
  // Two writers may choose the same slot: one of them wins, or the checksum fails and the next process detects again.
  if (pwrite(fd, &f, sizeof f, off_t(at) * off_t(sizeof f)) != ssize_t(sizeof f)) { /* tmpfs is full: no harm */ }
  close(fd);
}

}  // namespace gw::aot
