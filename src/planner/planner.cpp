// Pass registry is complete; the executor is a stub. Prototypes: scratchpad runtime/gw_stream.h (grouping, tile-by-tile fusion), moonshot-launch-100ns/src/fusion.cpp (launch loops).
#include "planner/planner.h"

#include <algorithm>
#include <mutex>

#include "base/env.h"
#include "base/status.h"

namespace gw::planner {
namespace {

struct Entry { std::unique_ptr<Pass> pass; bool enabled; };
struct Registry {
  std::vector<Entry> entries;
  Registry() { for (auto& p : builtin_passes()) add(std::move(p)); }
  void add(std::unique_ptr<Pass> p) {
    const bool on = enabled_by(config().passes, *p);
    auto at = std::upper_bound(entries.begin(), entries.end(), p->order(), [](int o, const Entry& e) { return o < e.pass->order(); });
    entries.insert(at, Entry{std::move(p), on});
  }
  // "none", "only:a,b", "-a,+b"
  static bool enabled_by(std::string_view spec, const Pass& p) {
    bool on = p.default_on();
    if (spec.substr(0, 5) == "only:") { on = false; spec.remove_prefix(5); }
    while (!spec.empty()) {
      const size_t c = spec.find(',');
      std::string_view w = spec.substr(0, c);
      spec = c == spec.npos ? std::string_view{} : spec.substr(c + 1);
      if (w == "none") on = false;
      else if (!w.empty() && w[0] == '-') { if (w.substr(1) == p.name()) on = false; }
      else if ((!w.empty() && w[0] == '+' ? w.substr(1) : w) == p.name()) on = true;
    }
    return on;
  }
};
Registry& registry() { static Registry r; return r; }

class Planner final : public rt::Executor {
 public:
  void drain(rt::OpLog& log, uint64_t until, uint32_t) override { log.retire_to(until, rt::fault_trap(GW_ERROR_NOT_IMPLEMENTED)); }
  rt::Fault run_now(const rt::LaunchOp&, uint32_t, uint32_t) override { return rt::fault_trap(GW_ERROR_NOT_IMPLEMENTED); }
  rt::Admission admit(const rt::LaunchOp& op) override {
    const jit::Estimate e = jit::estimate(*op.plan, op.launch);
    return {e.ns, e.trusted, true, false};
  }
  void forget_kernel(const jit::Kernel* k) override { for (Entry& e : registry().entries) e.pass->forget_kernel(k); }
};

}  // namespace

std::unique_ptr<rt::Executor> make_executor() { return std::make_unique<Planner>(); }
std::vector<PassInfo> list_passes() {
  std::vector<PassInfo> v;
  for (const Entry& e : registry().entries) v.push_back({e.pass->name(), e.pass->order(), e.enabled});
  return v;
}
bool set_pass_enabled(std::string_view name, bool on) {
  for (Entry& e : registry().entries) if (name == e.pass->name()) return e.enabled = on, true;
  return false;
}
void add_pass(std::unique_ptr<Pass> p) { registry().add(std::move(p)); }

}  // namespace gw::planner
