// planner.cpp - the executor: takes windows from the log, lets the passes rewrite them, runs the result. Also the pass registry.
#include "planner/planner.h"

#include <algorithm>
#include <cstring>

#include "base/cpu.h"
#include "base/env.h"
#include "base/status.h"
#include "planner/exec.h"
#include "planner/knowledge.h"
#include "planner/window.h"
#include "runtime/arena.h"
#include "runtime/trace.h"

namespace gw::planner {
namespace {

using rt::OpKind;

// ---- registry -------------------------------------------------------------------------------------------------------------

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
  uint32_t bit(std::string_view name) const {
    for (size_t i = 0; i < entries.size() && i < 32; i++) if (name == entries[i].pass->name()) return 1u << i;
    return 0;
  }
};
Registry& registry() { static Registry r; return r; }

// ---- the executor ---------------------------------------------------------------------------------------------------------

rt::Counter g_windows("planner.windows");
rt::Counter g_plan_ns("planner.ns");
rt::Counter g_inline("launches.inline");

constexpr uint32_t kMaxWindow = 1024;        // operations looked at together
constexpr double kWorthPlanningNs = 20000;   // a window expected to be shorter than this runs as submitted
constexpr double kAloneWorthPlanningNs = 200000;  // single-core time from which a launch without neighbours is planned as well

class Planner final : public rt::Executor {
 public:
  Planner() : window_(make_graph(&w_)), rest_(make_graph(&r_)) {}

  void drain(rt::OpLog& log, uint64_t until, uint32_t slot) override {
    ExecEnv env{slot, rt::Ledger::get(), jit::Engine::get(), jit::Tuner::get()};
    while (log.head() < until) {
      const uint64_t head = log.head();
      const rt::Op& first = log.at(head);
      if (first.kind == OpKind::HostFn) {
        log.run_host_fn();           // retires it; other host threads may submit meanwhile
      } else if (log.failed()) {
        if (first.kind == OpKind::Free || first.kind == OpKind::Unregister) run_op(first, nullptr, env, nullptr);
        log.retire_to(head + 1, rt::kNoFault);
      } else {
        run_window(log, env);
      }
    }
  }

  rt::Fault run_now(const rt::LaunchOp& op, uint32_t contract, uint32_t slot) override {
    ExecEnv env{slot, rt::Ledger::get(), jit::Engine::get(), jit::Tuner::get()};
    const jit::Estimate est = jit::estimate(*op.plan, op.launch);
    const analysis::ConcreteFootprint* fp = nullptr;
    // A footprint costs about 100 ns. It tells the ledger what changes, if anybody wants to know, and gives code that relies on disjoint arrays a chance.
    if (!env.ledger.idle() || !est.trusted || est.ns > kFootprintFromNs) {
      slots_.resize(op.plan->info->slots.size());
      load_slots(*op.plan->info, op.launch.params, op.plan->globals, slots_.data());
      footprint_of_plan(op, slots_.data(), &fp_);
      fp = &fp_;
    }
    if (env.ledger.idle()) env.ledger.note_unknown();
    else announce(env.ledger, fp_);
    RunInfo info;
    const bool reporting = rt::reports_enabled();
    const uint64_t t0 = now_ns();
    const rt::Fault f = run_launch(op, fp, env, &info);
    const uint64_t ns = now_ns() - t0;
    if (f) return f;
    if (est.ns > kFootprintFromNs) Knowledge::get().record_plain(*op.plan, ns);
    if (info.slots == 1) g_inline.add();
    if (reporting) report_direct(op, info, ns);
    if (rt::tracing()) rt::trace_span("launch", "direct", t0, t0 + ns, slot, op.launch.nblocks * op.launch.threads_per_block);
    return rt::kNoFault;
  }

  rt::Admission admit(const rt::LaunchOp& op) override {
    const jit::Estimate e = jit::estimate(*op.plan, op.launch);
    rt::Admission a;
    a.est_ns = e.ns;
    a.trusted = e.trusted;
    a.writes_host = rt::arena_stats().host_allocations != 0 && may_write_host(op);
    // Fusion and tiling need launches whose threads can be regrouped freely and whose memory accesses are known.
    a.wants_company = op.plan->info->free_iteration_space() && op.plan->summary->footprint.known && !op.plan->info->host_visible_effects;
    // An estimate that is not trusted may be far too low, in particular if a parameter decides how often a loop runs.
    const double guess = double(op.launch.nblocks) * op.launch.threads_per_block * (op.plan->summary->trip_slots.empty() ? 5 : 200);
    a.worth_planning = registry_wants_single_launches() && (e.trusted ? e.ns : std::max(e.ns, guess)) >= kAloneWorthPlanningNs;
    return a;
  }

  // More launches can only help if there are some to join, and only as long as the window has room.
  bool wants_more(rt::OpLog& log) override {
    const uint64_t n = log.tail() - log.head();
    if (n == 0 || n >= kMaxWindow) return false;
    const rt::Op& last = log.at(log.tail() - 1);
    const jit::LaunchPlan* plan = last.kind == OpKind::Launch ? last.launch.plan : last.kind == OpKind::LaunchLoop ? last.loop->body[0].plan : nullptr;
    return plan && plan->info->free_iteration_space() && plan->summary->footprint.known;
  }

  void forget_kernel(const jit::Kernel* k) override {
    w_->clear();
    r_->clear();
    for (Entry& e : registry().entries) e.pass->forget_kernel(k);
    Knowledge::get().forget_all();
  }

 private:
  static constexpr double kFootprintFromNs = 2000;

  static std::unique_ptr<PendingGraph> make_graph(PendingGraph::Impl** impl) {
    auto i = std::make_unique<PendingGraph::Impl>();
    *impl = i.get();
    return std::make_unique<PendingGraph>(std::move(i));
  }

  bool may_write_host(const rt::LaunchOp& op) {
    constexpr uint32_t kMaxRanges = 16;
    Range r[kMaxRanges];
    if (!op.plan->footprint) return true;
    slots_.resize(op.plan->info->slots.size());
    load_slots(*op.plan->info, op.launch.params, op.plan->globals, slots_.data());
    const Dim3 grid(op.launch.grid[0], op.launch.grid[1], op.launch.grid[2]);
    const int n = analysis::write_hulls(*op.plan->footprint, {slots_.data(), op.plan->globals, grid}, rt::arena_range, r, kMaxRanges);
    if (n < 0) return true;
    for (int i = 0; i < n; i++) if (host_may_watch(r[i])) return true;
    return false;
  }

  void report_direct(const rt::LaunchOp& op, const RunInfo& info, uint64_t ns) {
    gwLaunchReport r = {};
    r.struct_size = sizeof r;
    r.used_contract = info.used_contract;
    r.lanes = info.lanes;
    r.slots = info.slots;
    r.flags = info.denormals ? uint32_t(GW_REPORT_DENORMALS) : 0;
    r.threads = op.launch.nblocks * op.launch.threads_per_block;
    r.exec_ns = ns;
    std::strncpy(r.backend, info.backend, sizeof r.backend - 1);
    rt::report_launch(0, r);         // the direct path does not know stream and epoch: the device fills them in
  }

  // Lets the passes loose on the graph. False if nothing was worth the trouble.
  bool plan(PendingGraph* graph, PendingGraph::Impl* g) {
    double expected_ns = 0;
    uint64_t launches = 0;
    bool known = true;
    for (size_t i = 0; i < g->nodes.size(); i++) {
      const rt::Op& op = *g->nodes[i].op;
      if (op.kind == OpKind::Launch) launches++;
      else if (op.kind == OpKind::LaunchLoop) launches += op.loop->period * op.loop->iters * op.loop->reps;
      else continue;
      expected_ns += g->items[i]->plain_ns;
      known &= g->items[i]->plain_ns > 0;
    }
    if (!launches || (known && expected_ns < kWorthPlanningNs && !config().check)) return false;
    const uint64_t t0 = now_ns();
    g->link();
    for (Entry& e : registry().entries) {
      if (!e.enabled || launches < e.pass->min_launches()) continue;
      const uint64_t t1 = now_ns();
      const bool changed = e.pass->run(*graph);
      g->undo_unused_expansions();   // the next pass should see loops as loops
      if (rt::tracing()) rt::trace_span("plan", e.pass->name(), t1, now_ns(), rt::current_slot(), launches);
      if (changed) log(3, "%s rewrote a window of %zu operations in %.0f us", e.pass->name(), g->nodes.size(), double(now_ns() - t1) * 1e-3);
    }
    g_windows.add();
    g_plan_ns.add(now_ns() - t0);
    return true;
  }

  GraphRunner runner(PendingGraph::Impl* g, ExecEnv& env) {
    return {*g, env,
            [](std::string_view pass) { return registry().bit(pass); },
            [](const ActionInfo& info, uint64_t ns) {
              for (Entry& e : registry().entries) if (std::string_view(info.pass) == e.pass->name()) e.pass->feedback(info, ns);
            },
            [](uint32_t) {}, {}};
  }

  // What expand() left over of a loop: planned again, piece by piece, instead of being run launch by launch.
  rt::Fault run_rest(const rt::Op& loop, ExecEnv& env) {
    struct Piece { rt::Op op; std::unique_ptr<rt::LaunchLoop> loop; };
    auto own = [](const rt::Op& o) {  // the graph that owns the loop is about to be reused
      Piece p{o, std::make_unique<rt::LaunchLoop>(*o.loop)};
      p.op.loop = p.loop.get();
      return p;
    };
    std::vector<Piece> todo;         // last one first
    todo.push_back(own(loop));
    while (!todo.empty()) {
      const Piece piece = std::move(todo.back());
      todo.pop_back();
      r_->clear();
      GW_CHECK_INTERNAL(r_->add(piece.op, 0));
      plan(rest_.get(), r_);
      std::vector<Piece> left;
      GraphRunner run = runner(r_, env);
      run.rest = [&](const rt::Op& o) {
        left.push_back(own(o));      // nothing but other pieces of the same loop can come after it: do it in the next round
        return rt::kNoFault;
      };
      if (const rt::Fault f = run.run()) return f;
      while (!left.empty()) {
        todo.push_back(std::move(left.back()));
        left.pop_back();
      }
    }
    return rt::kNoFault;
  }

  void run_window(rt::OpLog& log, ExecEnv& env) {
    const uint64_t head = log.head(), limit = std::min(log.tail(), head + kMaxWindow);
    w_->clear();
    uint64_t end = head;
    for (; end < limit && log.at(end).kind != OpKind::HostFn; end++) if (!w_->add(log.at(end), end)) break;
    GW_CHECK_INTERNAL(end > head);
    if (end - head > 1 || log.at(head).kind == OpKind::LaunchLoop || registry_wants_single_launches()) plan(window_.get(), w_);

    // Operations retire in order, each as soon as everything up to it is done.
    std::vector<uint32_t> open(end - head, 0);
    for (const auto& item : w_->items) open[item->seq - head]++;
    std::vector<uint8_t> finished(w_->nodes.size(), 0);
    uint64_t retired = head;
    GraphRunner run = runner(w_, env);
    run.rest = [&](const rt::Op& o) { return run_rest(o, env); };
    run.done = [&](uint32_t i) {
      finished[i] = 1;
      open[w_->items[i]->seq - head]--;
      const uint64_t before = retired;
      while (retired < end && open[retired - head] == 0) retired++;
      if (retired != before) log.retire_to(retired, rt::kNoFault);
    };
    const rt::Fault fault = run.run();
    if (!fault) return;
    // The rest of the window is dropped, except for what gives memory back.
    for (uint32_t i = 0; i < w_->nodes.size(); i++) {
      const rt::Op& op = *w_->nodes[i].op;
      if (!finished[i] && (op.kind == OpKind::Free || op.kind == OpKind::Unregister)) run_op(op, nullptr, env, nullptr);
    }
    log.retire_to(end, fault);
  }

  static bool registry_wants_single_launches() {
    for (const Entry& e : registry().entries) if (e.enabled && e.pass->min_launches() <= 1 && e.pass->order() >= kOrderReuse) return true;
    return false;
  }

  PendingGraph::Impl *w_ = nullptr, *r_ = nullptr;  // owned by the graphs below; kept between windows for their storage
  std::unique_ptr<PendingGraph> window_, rest_;
  analysis::ConcreteFootprint fp_;   // of run_now, reused
  std::vector<uint64_t> slots_;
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
