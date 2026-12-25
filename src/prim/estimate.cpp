// estimate.cpp - expected times, for the planner. The constants are measurements of tests/prim_bench on a 4-core Emerald Rapids VM, scaled to other slot counts.
#include <cmath>
#include <string_view>

#include "prim/parallel.h"

namespace gw::prim {
namespace {

// Time = call_ns + n * max(cpu_ns per element and slot / slots, memory_ns per byte). `bytes` are the bytes that move per byte of the operand.
struct Cost { std::string_view op; double cpu_ns, bytes; };
constexpr double kMemoryNsPerByte = 0.02, kCallNs = 500;
constexpr Cost kCosts[] = {{"reduce", 0.05, 1},   {"scan", 0.25, 2},       {"compress", 0.35, 2},      {"partition", 0.45, 2.5}, {"sort_keys", 5.5, 8},
                           {"sort_pairs", 11, 8}, {"topk", 0.12, 1},       {"histogram_u8", 0.35, 1},  {"histogram_even", 0.9, 1}, {"histogram_index", 0.6, 1},
                           {"transpose", 0.4, 2}, {"rng_bits", 0.5, 1},    {"rng_uniform", 0.6, 1},    {"rng_normal", 1.4, 1},   {"spmv", 0.8, 2}};

}  // namespace

double estimate_ns(const char* op, size_t n, size_t element_bytes) {
  if (!op) return -1;
  const double elements = double(n), slots = rt::num_slots();
  if (std::string_view(op) == "fft") return kCallNs + elements * std::log2(elements + 2) * 0.12 * double(element_bytes) / 8 / slots;
  for (const Cost& c : kCosts) {
    if (c.op != op) continue;
    const double width = std::max(1.0, double(element_bytes) / 4);
    return kCallNs + elements * std::max(c.cpu_ns * width / slots, c.bytes * double(element_bytes) * kMemoryNsPerByte);
  }
  return -1;
}

}  // namespace gw::prim
