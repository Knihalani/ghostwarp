// Counters, launch reports, per-kernel totals and the Chrome trace.
#include "runtime/trace.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "base/cpu.h"
#include "base/env.h"
#include "base/status.h"
#include "runtime/profile.h"
#include "runtime/trace_internal.h"

namespace gw::rt {

// ---- counters ----------------------------------------------------------------------------------------------------------------

namespace { std::atomic<Counter*> g_counters{nullptr}; }

Counter::Counter(const char* name) : name_(name), next_(g_counters.load(std::memory_order_relaxed)) {
  while (!g_counters.compare_exchange_weak(next_, this, std::memory_order_acq_rel)) {}
}
Counter* counter_list() { return g_counters.load(std::memory_order_acquire); }
Counter* counter_next(const Counter* c) { return c->next_; }
bool counter_find(std::string_view name, uint64_t* value) {
  uint64_t sum = 0;
  bool found = false;
  for (const Counter* c = counter_list(); c; c = counter_next(c)) {  // several modules may count under one name
    if (name != c->name()) continue;
    sum += c->value();
    found = true;
  }
  if (found) *value = sum;
  return found;
}

// ---- reports -------------------------------------------------------------------------------------------------------------------

namespace {

struct Reports {
  std::atomic<bool> on{config().profile};
  std::mutex mu;
  std::unordered_map<uint32_t, gwLaunchReport> last;  // by stream
};
Reports& reports() { static Reports* r = new Reports; return *r; }

struct KernelTotals { uint64_t launches = 0, ns = 0, threads = 0, skipped = 0; };
struct Profile {
  std::mutex mu;
  std::map<std::string, KernelTotals, std::less<>> kernels;
};
Profile& profile() { static Profile* p = new Profile; return *p; }

void print_profile() {
  Profile& p = profile();
  std::lock_guard lock(p.mu);
  std::vector<std::pair<std::string_view, KernelTotals>> rows(p.kernels.begin(), p.kernels.end());
  std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second.ns > b.second.ns; });
  std::fprintf(stderr, "ghostwarp: %12s %10s %12s %16s %8s  kernel\n", "total ms", "launches", "us/launch", "threads", "skipped");
  for (const auto& [name, t] : rows) {
    std::fprintf(stderr, "ghostwarp: %12.3f %10llu %12.3f %16llu %7.1f%%  %.*s\n", double(t.ns) * 1e-6, static_cast<unsigned long long>(t.launches),
                 double(t.ns) * 1e-3 / double(t.launches), static_cast<unsigned long long>(t.threads), t.threads ? 100.0 * double(t.skipped) / double(t.threads) : 0.0,
                 int(name.size()), name.data());
  }
}

}  // namespace

bool reports_enabled() { return reports().on.load(std::memory_order_relaxed); }
void enable_reports(bool on) { reports().on.store(on || config().profile, std::memory_order_relaxed); }
void report_launch(uint32_t stream, const gwLaunchReport& r) {
  static Counter skipped("threads.skipped");
  skipped.add(r.threads_skipped);
  if (!reports_enabled()) return;
  Reports& s = reports();
  std::lock_guard lock(s.mu);
  s.last[stream] = r;
}
bool last_report(uint32_t stream, gwLaunchReport* out) {
  Reports& s = reports();
  std::lock_guard lock(s.mu);
  const auto it = s.last.find(stream);
  if (it == s.last.end()) return false;
  *out = it->second;
  out->struct_size = sizeof *out;
  return true;
}
void forget_reports(uint32_t stream) {
  Reports& s = reports();
  std::lock_guard lock(s.mu);
  s.last.erase(stream);
}

void profile_launch(std::string_view kernel, uint64_t exec_ns, uint64_t threads, uint64_t threads_skipped) {
  if (!config().profile) return;
  static const int registered = std::atexit(print_profile);
  (void)registered;
  Profile& p = profile();
  std::lock_guard lock(p.mu);
  auto it = p.kernels.find(kernel);
  if (it == p.kernels.end()) it = p.kernels.emplace(kernel, KernelTotals{}).first;
  KernelTotals& t = it->second;
  t.launches++;
  t.ns += exec_ns;
  t.threads += threads;
  t.skipped += threads_skipped;
}

const char* permanent_name(std::string_view name) {
  static std::mutex mu;
  static auto* names = new std::set<std::string, std::less<>>;
  std::lock_guard lock(mu);
  auto it = names->find(name);
  if (it == names->end()) it = names->emplace(name).first;
  return it->c_str();
}

// ---- trace ---------------------------------------------------------------------------------------------------------------------

namespace {

struct Span { const char *category, *name; uint64_t begin_ns, end_ns, arg; uint32_t slot; };

// Every thread writes into a buffer of its own. The locks are free except when the file is written.
struct SpanBuffer { std::mutex mu; std::vector<Span> spans; };
struct Trace {
  static constexpr size_t kMaxSpansPerThread = 4u << 20;
  std::mutex mu;
  std::vector<std::shared_ptr<SpanBuffer>> buffers;
  uint64_t start_ns = now_ns();
};
Trace& trace() { static Trace* t = new Trace; return *t; }

void write_string(std::FILE* f, const char* s) {
  std::fputc('"', f);
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') std::fputc('\\', f);
    if (static_cast<unsigned char>(*s) >= 0x20) std::fputc(*s, f);
  }
  std::fputc('"', f);
}

// The format of chrome://tracing and Perfetto.
void write_trace() {
  std::FILE* f = std::fopen(config().trace.c_str(), "w");
  if (!f) return log(1, "cannot write the trace to %s", config().trace.c_str());
  Trace& t = trace();
  std::lock_guard lock(t.mu);
  std::fputs("{\"traceEvents\":[\n", f);
  const char* separator = "";
  for (const auto& buffer : t.buffers) {
    std::lock_guard buffer_lock(buffer->mu);
    for (const Span& s : buffer->spans) {
      std::fprintf(f, "%s{\"ph\":\"X\",\"pid\":1,\"tid\":%u,\"ts\":%.3f,\"dur\":%.3f,\"args\":{\"n\":%llu},\"cat\":", separator, s.slot,
                   double(int64_t(s.begin_ns - t.start_ns)) * 1e-3, double(s.end_ns - s.begin_ns) * 1e-3, static_cast<unsigned long long>(s.arg));
      write_string(f, s.category);
      std::fputs(",\"name\":", f);
      write_string(f, s.name);
      std::fputc('}', f);
      separator = ",\n";
    }
  }
  std::fputs("\n]}\n", f);
  std::fclose(f);
}

}  // namespace

bool tracing() {
  static const bool on = [] {
    if (config().trace.empty()) return false;
    trace();                         // time starts now
    std::atexit(write_trace);
    return true;
  }();
  return on;
}

void trace_span(const char* category, const char* name, uint64_t begin_ns, uint64_t end_ns, uint32_t slot, uint64_t arg) {
  if (!tracing()) return;
  thread_local std::shared_ptr<SpanBuffer> mine;
  if (!mine) {
    mine = std::make_shared<SpanBuffer>();
    Trace& t = trace();
    std::lock_guard lock(t.mu);
    t.buffers.push_back(mine);
  }
  std::lock_guard lock(mine->mu);
  if (mine->spans.size() < Trace::kMaxSpansPerThread) mine->spans.push_back({category, name, begin_ns, end_ns, arg, slot});
}

}  // namespace gw::rt
