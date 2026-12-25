// Counters are complete; reports and spans are stubs.
#include "runtime/trace.h"

namespace gw::rt {
namespace { std::atomic<Counter*> g_head{nullptr}; }
Counter::Counter(const char* name) : name_(name) { next_ = g_head.load(); while (!g_head.compare_exchange_weak(next_, this)) {} }
Counter* counter_list() { return g_head.load(); }
Counter* counter_next(const Counter* c) { return c->next_; }
bool counter_find(std::string_view name, uint64_t* value) {
  uint64_t sum = 0; bool hit = false;
  for (Counter* c = counter_list(); c; c = counter_next(c)) if (name == c->name()) sum += c->value(), hit = true;
  if (hit) *value = sum;
  return hit;
}
bool reports_enabled() { return false; }
void enable_reports(bool) {}
void report_launch(uint32_t, const gwLaunchReport&) {}
bool last_report(uint32_t, gwLaunchReport*) { return false; }
bool tracing() { return false; }
void trace_span(const char*, const char*, uint64_t, uint64_t, uint32_t, uint64_t) {}
}  // namespace gw::rt
