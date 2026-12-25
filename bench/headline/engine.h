// engine.h - runs the kernels of toolkit/examples, unchanged, on inputs that are large enough to time. Each .cu file here includes one example, with its main
// renamed, and says how to launch its kernels for a given size.
#pragma once
#include <cuda_runtime.h>
#include <ghostwarp/ghostwarp.h>

#include "problem.h"

namespace headline {

inline void must(cudaError_t e, const char* what) {
  if (e != cudaSuccess) fail(std::string(what) + ": " + cudaGetErrorName(e) + ": " + cudaGetErrorString(e));
}
#define MUST(call) ::headline::must(call, #call)

template <class T>
T* on_device(size_t count) {
  T* p = nullptr;
  MUST(cudaMalloc(&p, count * sizeof(T)));
  return p;
}
inline void upload(void* device, const Array& a) { MUST(cudaMemcpy(device, a.p, a.bytes, cudaMemcpyHostToDevice)); }
inline void download(const Array& a, const void* device) { MUST(cudaMemcpy(a.p, device, a.bytes, cudaMemcpyDeviceToHost)); }
// Writes the first bytes of an input again. The engine may skip a launch whose inputs have not changed; this makes every timed launch a real one.
inline void touch(void* device, const Array& a) { MUST(cudaMemcpy(device, a.p, 4, cudaMemcpyHostToDevice)); }
inline void synchronize() {
  MUST(cudaDeviceSynchronize());
  MUST(cudaGetLastError());
}

inline uint64_t counter(const char* name) {
  uint64_t v = 0;
  return gwCounterGet(name, &v) == GW_OK ? v : 0;
}

inline void settle() {
  if (gwQuiesce() != GW_OK || gwCounterResetAll() != GW_OK) fail("gwQuiesce failed");
}

// What the engine counted during the timed runs, that is, since settle(). `launch` then runs once more with reports switched on. That is a separate experiment:
// with reports every launch goes through the planner, while otherwise a short launch that finds the machine idle starts at once and no pass sees it.
inline std::string describe(const std::function<double()>& launch) {
  std::string text = ", \"counters\": {";
  bool first = true;
  for (const char* name : {"launches", "launches.direct", "launches.inline", "launches.deferred", "launches.recorded", "launches.fused", "launches.elided",
                           "threads.skipped", "fuse.joint_launches", "timetile.launches", "timetile.vector_launches"}) {
    if (const uint64_t v = counter(name)) text += std::string(first ? "" : ", ") + "\"" + name + "\": " + std::to_string(v), first = false;
  }
  text += "}, \"allowed_contract\": " + std::to_string(gwGetContract());
  if (!launch) return text;
  gwEnableReports(1);
  launch();
  const double seconds = launch();
  gwLaunchReport r{};
  r.struct_size = sizeof r;
  if (gwGetLaunchReport(nullptr, &r) != GW_OK) return text;
  std::string passes;
  for (uint32_t bit = 0; bit < 32; bit++)
    if (r.passes >> bit & 1) passes += (passes.empty() ? "" : ",") + std::string(gwPassName(bit) ? gwPassName(bit) : "?");
  return text + ", \"with_reports\": {\"seconds\": " + std::to_string(seconds) + ", \"backend\": \"" + std::string(r.backend, strnlen(r.backend, sizeof r.backend)) +
         "\", \"passes\": \"" + passes + "\", \"lanes\": " + std::to_string(r.lanes) + ", \"slots\": " + std::to_string(r.slots) + ", \"used_contract\": " +
         std::to_string(r.used_contract) + ", \"denormals\": " + std::to_string(r.flags & GW_REPORT_DENORMALS) + ", \"skipped_threads\": " +
         std::to_string(r.threads_skipped) + "}";
}

inline int run_on_engine(Problem& p, const Options& o, std::function<void()> prepare, std::function<void()> launch, const void* result) {
  Runner r;
  r.prepare = [=] { prepare(), synchronize(); };
  r.fetch = [&p, result] { download(p.out, result); };
  r.settle = settle;
  double slowest = 0;
  r.describe = [&] { return describe(slowest > 5 ? std::function<double()>() : [&r] { return timed(r); }); };
  if (o.reports) gwEnableReports(1);
  r.run = [&, launch] {
    const double start = now();
    launch(), synchronize();
    slowest = std::fmax(slowest, now() - start);
  };
  return run_problem(p, o, r);
}

}  // namespace headline
