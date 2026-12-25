// trace.h - counters, per-launch reports, trace events. FROZEN CONTRACT. Module: runtime. Usable from every module that runs code.
#pragma once
#include <atomic>
#include <cstdint>
#include <string_view>

#include "ghostwarp/ghostwarp.h"

namespace gw::rt {

// Named monotone counter; create as a function-local or namespace static. Names are listed by gwCounterGet.
class Counter {
 public:
  explicit Counter(const char* name);
  void add(uint64_t n = 1) { v_.fetch_add(n, std::memory_order_relaxed); }
  uint64_t value() const { return v_.load(std::memory_order_relaxed); }
  void reset() { v_.store(0, std::memory_order_relaxed); }
  const char* name() const { return name_; }

 private:
  const char* name_;
  std::atomic<uint64_t> v_{0};
  Counter* next_;
  friend Counter* counter_list();
  friend Counter* counter_next(const Counter*);
};
Counter* counter_list();
Counter* counter_next(const Counter*);
bool counter_find(std::string_view name, uint64_t* value);

// Called by the executor once per finished launch when reporting is on.
bool reports_enabled();
void enable_reports(bool on);
void report_launch(uint32_t stream, const gwLaunchReport& r);
bool last_report(uint32_t stream, gwLaunchReport* out);

// Spans for GW_TRACE. `name` must be a static string. Cost when off: one load and a branch.
bool tracing();
void trace_span(const char* category, const char* name, uint64_t begin_ns, uint64_t end_ns, uint32_t slot, uint64_t arg);

}  // namespace gw::rt
