#include "base/cpu.h"

#include <cpuid.h>
#include <immintrin.h>
#include <sched.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include "base/env.h"

namespace gw {
namespace {

struct Leaf { uint32_t a = 0, b = 0, c = 0, d = 0; };
Leaf cpuid(uint32_t leaf, uint32_t sub = 0) {
  Leaf r;
  if (__get_cpuid_max(leaf & 0x80000000u, nullptr) >= leaf) __cpuid_count(leaf, sub, r.a, r.b, r.c, r.d);
  return r;
}
__attribute__((target("xsave"))) uint64_t xcr0() { return _xgetbv(0); }
bool bit(uint32_t v, int i) { return v >> i & 1; }

// CPU limit of one cgroup directory, or infinity. v2: "quota period" in cpu.max. v1: two files, quota -1 = none.
double limit_of(const std::string& dir) {
  long long quota = 0, period = 0;
  auto read = [&](const char* file, const char* format, long long* x, long long* y) {
    FILE* f = std::fopen((dir + file).c_str(), "r");
    if (!f) return 0;
    const int n = std::fscanf(f, format, x, y);
    std::fclose(f);
    return n;
  };
  const bool found = read("/cpu.max", "%lld %lld", &quota, &period) == 2 ||
                     (read("/cpu.cfs_quota_us", "%lld", &quota, nullptr) == 1 && read("/cpu.cfs_period_us", "%lld", &period, nullptr) == 1);
  return found && quota > 0 && period > 0 ? double(quota) / double(period) : INFINITY;
}

// The tightest limit on the path from this process's cgroup to the root of the hierarchy. /proc/self/cgroup has lines "id:controllers:path", v2 without
// controllers. In a container the path may not exist below the mount point: missing directories are skipped, and the root is always looked at.
double cgroup_cpus() {
  std::ifstream lines("/proc/self/cgroup");
  double limit = INFINITY;
  for (std::string line; std::getline(lines, line);) {
    const size_t c1 = line.find(':'), c2 = c1 == line.npos ? c1 : line.find(':', c1 + 1);
    if (c2 == line.npos) continue;
    const std::string controllers = "," + line.substr(c1 + 1, c2 - c1 - 1) + ",";
    const bool v2 = controllers == ",,";
    if (!v2 && controllers.find(",cpu,") == controllers.npos) continue;
    for (const char* mount : v2 ? std::array{"/sys/fs/cgroup", "/sys/fs/cgroup/unified"} : std::array{"/sys/fs/cgroup/cpu", "/sys/fs/cgroup/cpu,cpuacct"}) {
      std::string path = line.substr(c2 + 1);
      while (true) {
        limit = std::min(limit, limit_of(mount + path));
        if (path.empty()) break;
        path.resize(path.rfind('/') == path.npos ? 0 : path.rfind('/'));
      }
    }
  }
  return limit;
}

// Physical cores among the usable CPUs, and hardware threads per core, from the kernel's topology files.
void count_cores(const cpu_set_t& usable, CpuCaps* c) {
  std::set<std::string> cores;
  for (int i = 0; i < CPU_SETSIZE; i++) {
    if (!CPU_ISSET(i, &usable)) continue;
    std::ifstream f("/sys/devices/system/cpu/cpu" + std::to_string(i) + "/topology/thread_siblings_list");
    std::string siblings;
    if (!std::getline(f, siblings)) siblings = "cpu" + std::to_string(i);  // unknown: count it as a core of its own
    cores.insert(siblings);
    uint32_t threads = 0;  // "0,64" or "0-1"
    for (size_t at = 0; at != siblings.npos && siblings[0] != 'c';) {
      int lo = 0, hi = 0;
      const int n = std::sscanf(siblings.c_str() + at, "%d-%d", &lo, &hi);
      threads += n == 2 ? uint32_t(hi - lo + 1) : 1;
      at = siblings.find(',', at);
      if (at != siblings.npos) at++;
    }
    c->smt = std::max(c->smt, threads);
  }
  c->physical_cores = std::max<uint32_t>(1, uint32_t(cores.size()));
}

double measure_tsc_ghz() {
  Leaf l = cpuid(0x15);
  if (l.a && l.b && l.c) return double(l.c) * l.b / l.a * 1e-9;
  uint64_t n0 = now_ns(), t0 = tsc();
  while (now_ns() - n0 < 2000000) _mm_pause();
  uint64_t t1 = tsc(), n1 = now_ns();
  return double(t1 - t0) / double(n1 - n0);
}

struct Detection { CpuCaps caps; std::vector<IsaFeature> features; };

Detection detect() {
  Detection r;
  CpuCaps& c = r.caps;
  const Leaf l1 = cpuid(1), l7 = cpuid(7), l71 = cpuid(7, 1), x1 = cpuid(0x80000001u);
  const uint64_t x = bit(l1.c, 27) ? xcr0() : 0;
  const bool ymm = (x & 6) == 6, zmm = (x & 0xe6) == 0xe6;
  // The kernel must grant tile state to the process before first use: ARCH_REQ_XCOMP_PERM, XTILEDATA.
  const bool tiles = (x & 0x60000) == 0x60000 && bit(l7.d, 24) && syscall(SYS_arch_prctl, 0x1023, 18) == 0;
  r.features = {
    {"__AVX__", Isa::Avx2, ymm && bit(l1.c, 28)}, {"__AVX2__", Isa::Avx2, ymm && bit(l7.b, 5)}, {"__FMA__", Isa::Avx2, ymm && bit(l1.c, 12)},
    {"__F16C__", Isa::Avx2, ymm && bit(l1.c, 29)}, {"__MOVBE__", Isa::Avx2, bit(l1.c, 22)}, {"__BMI__", Isa::Avx2, bit(l7.b, 3)},
    {"__BMI2__", Isa::Avx2, bit(l7.b, 8)}, {"__LZCNT__", Isa::Avx2, bit(x1.c, 5)},
    {"__AVX512F__", Isa::Avx512Base, zmm && bit(l7.b, 16)}, {"__AVX512CD__", Isa::Avx512Base, zmm && bit(l7.b, 28)},
    {"__AVX512BW__", Isa::Avx512Base, zmm && bit(l7.b, 30)}, {"__AVX512DQ__", Isa::Avx512Base, zmm && bit(l7.b, 17)},
    {"__AVX512VL__", Isa::Avx512Base, zmm && bit(l7.b, 31)},
    {"__AVX512VBMI__", Isa::Avx512, zmm && bit(l7.c, 1)}, {"__AVX512VBMI2__", Isa::Avx512, zmm && bit(l7.c, 6)},
    {"__AVX512VNNI__", Isa::Avx512, zmm && bit(l7.c, 11)}, {"__AVX512BITALG__", Isa::Avx512, zmm && bit(l7.c, 12)},
    {"__AVX512VPOPCNTDQ__", Isa::Avx512, zmm && bit(l7.c, 14)}, {"__AVX512IFMA__", Isa::Avx512, zmm && bit(l7.b, 21)},
    {"__GFNI__", Isa::Avx512, zmm && bit(l7.c, 8)},
    {"__AMX_TILE__", Isa::Amx, tiles}, {"__AMX_INT8__", Isa::Amx, tiles && bit(l7.d, 25)}, {"__AMX_BF16__", Isa::Amx, tiles && bit(l7.d, 22)},
    {"__AVX512BF16__", Isa::Amx, zmm && bit(l71.a, 5)},
  };
  for (Isa tier : {Isa::Avx2, Isa::Avx512Base, Isa::Avx512, Isa::Amx}) {  // a tier counts only if all lower ones are complete
    if (!std::all_of(r.features.begin(), r.features.end(), [&](const IsaFeature& f) { return f.tier != tier || f.present; })) break;
    c.best = tier;
  }
  c.avx512_fp16 = zmm && bit(l7.d, 23);
  c.avx512_bf16 = zmm && bit(l71.a, 5);
  c.fast_gather = c.best >= Isa::Avx512;

  cpu_set_t set;
  CPU_ZERO(&set);
  if (sched_getaffinity(0, sizeof set, &set) != 0) for (long i = 0; i < sysconf(_SC_NPROCESSORS_ONLN) && i < CPU_SETSIZE; i++) CPU_SET(size_t(i), &set);
  c.cores = uint32_t(std::max(1, CPU_COUNT(&set)));
  count_cores(set, &c);
  const double limit = cgroup_cpus();
  if (std::isfinite(limit)) c.quota = limit;
  c.slots = uint32_t(std::max(1.0, std::min<double>(c.physical_cores, std::ceil(limit))));

  if (long v = sysconf(_SC_LEVEL1_DCACHE_SIZE); v > 0) c.l1d = uint64_t(v);
  if (long v = sysconf(_SC_LEVEL2_CACHE_SIZE); v > 0) c.l2 = uint64_t(v);
  if (long v = sysconf(_SC_LEVEL3_CACHE_SIZE); v > 0) c.l3 = uint64_t(v);
  if (config().threads > c.physical_cores) { c.l1d /= c.smt; c.l2 /= c.smt; }
  c.tsc_ghz = measure_tsc_ghz();
  char brand[49] = {};
  if (cpuid(0x80000000u).a >= 0x80000004u) for (uint32_t i = 0; i < 3; i++) { Leaf l = cpuid(0x80000002u + i); std::memcpy(brand + 16 * i, &l, 16); }
  c.name = brand;
  return r;
}
const Detection& detected() { static const Detection d = detect(); return d; }

}  // namespace

const char* isa_name(Isa i) { constexpr const char* n[] = {"generic", "avx2", "avx512base", "avx512", "amx"}; return n[uint8_t(i)]; }
const CpuCaps& cpu() { return detected().caps; }
std::span<const IsaFeature> isa_features() { return detected().features; }
Isa isa() {
  Isa r = cpu().best;
  const Config& c = config();
  if (!c.amx) r = std::min(r, Isa::Avx512);
  for (Isa i : {Isa::Generic, Isa::Avx2, Isa::Avx512Base, Isa::Avx512, Isa::Amx}) if (c.isa == isa_name(i)) r = std::min(r, i);
  return r;
}
bool use_fp16() { return cpu().avx512_fp16 && isa() >= Isa::Avx512; }
bool use_bf16() { return cpu().avx512_bf16 && isa() >= Isa::Avx512; }
uint64_t now_ns() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return uint64_t(t.tv_sec) * 1000000000u + uint64_t(t.tv_nsec); }
double tsc_to_ns(uint64_t ticks) { return double(ticks) / cpu().tsc_ghz; }

}  // namespace gw
