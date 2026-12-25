// The planner pass: offers the plans of lift() as replacements for launches.
//
// What lift() finds out about a launch depends on its signature only: kernel, shape, scalars, contract. So every signature is lifted once, on the compile thread or, if the
// launch is expensive, right before it runs. After that it costs a table look-up and the check of the pointers. Refusals are remembered too.
//
// With GW_CHECK everything that can be lifted is lifted, at once and whatever it costs, because the planner then compares it with the launches as submitted.
//
// Launches that are steps of a sorting network are followed through the window. When the steps of one array add up to a sort, all of them are replaced together.
#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <atomic>
#include <chrono>
#include <list>
#include <mutex>
#include <unordered_map>

#include "base/env.h"
#include "lift/canary.h"
#include "lift/lift_with_slots.h"
#include "lift/patterns.h"
#include "lift/sort_action.h"
#include "planner/planner.h"

namespace gw::lift {
namespace {

// The launches of one kernel, whatever their arguments.
struct KernelRecord {
  double seen_ns = 0;                            // time of all its launches that were not lifted
  int asked = 0;                                 // signatures that were looked at
  std::atomic<int> useful{0}, useless{0};        // and gave something, or nothing
  // Kernels that gave nothing so often, and never anything, are left alone. A program that passes the number of the frame has a new signature with every launch, and
  // all of them would be analysed: a compile thread that is always busy, and a queue that grows until the process ends.
  static constexpr int kMostUseless = 8;
  bool hopeless() const { return !useful.load(std::memory_order_relaxed) && useless.load(std::memory_order_relaxed) >= kMostUseless; }
};
// What is known about a signature.
struct Entry {
  enum State : int { Unknown, Refused, Ready, Step };
  std::atomic<int> state{Unknown};
  LiftedPlan plan;                               // fixed once Ready
  SortStep step;                                 // fixed once Step
  std::shared_ptr<KernelRecord> kernel;
  double plain_ns = 0;                           // of the launch as written: measured, or guessed
  std::atomic<double> best_ns{0};                // of the runs so far; 0: never ran
  std::atomic<uint64_t> runs{0};
};

// Copies of everything that lift() needs, so that nothing refers to the program, which may be unloaded before the compile thread gets here.
struct Request {
  std::shared_ptr<const std::string> bitcode;
  KernelInfo info;
  GwLaunch launch;
  std::vector<uint64_t> slots;
  uint32_t contract;
  std::shared_ptr<Entry> entry;
};
const llvm::Function* kernel_in(const llvm::Module& m, const std::string& name) {
  const llvm::Function* f = m.getFunction(name);
  return f && !f->isDeclaration() ? f : nullptr;
}
void resolve(const Request& r) {
  llvm::LLVMContext context;
  auto module = llvm::parseBitcodeFile(llvm::MemoryBufferRef(*r.bitcode, r.info.name), context);
  Reading reading;
  if (!module) llvm::consumeError(module.takeError());
  else if (const llvm::Function* f = kernel_in(**module, r.info.name)) reading = read_launch(*f, r.info, r.launch, r.slots.data(), r.contract);
  int state = Entry::Refused;
  if (reading.plan) {
    log(2, "lift: %s is %s (%s)", r.info.name.c_str(), reading.plan->kind.c_str(), reading.plan->detail.c_str());
    r.entry->plan = std::move(*reading.plan);
    state = Entry::Ready;
  } else if (reading.step) {
    log(2, "lift: %s compares and exchanges 2^%d keys at distance 2^%d", r.info.name.c_str(), reading.step->log_n, reading.step->distance);
    r.entry->step = *reading.step;
    state = Entry::Step;
  } else {
    log(2, "lift: %s stays as it is: %s", r.info.name.c_str(), reading.why.empty() ? "its bitcode cannot be read" : reading.why.c_str());
  }
  (state == Entry::Refused ? r.entry->kernel->useless : r.entry->kernel->useful).fetch_add(1, std::memory_order_relaxed);
  r.entry->state.store(state, std::memory_order_release);
}

// Requests that wait for the compile thread. Dropped ones, at the end of the process, still count.
std::atomic<int> g_waiting{0};
void resolve_later(std::unique_ptr<Request> request) {
  g_waiting.fetch_add(1, std::memory_order_relaxed);
  jit::Engine::get().submit_background([r = std::shared_ptr<Request>(std::move(request))] {
    g_waiting.fetch_sub(1, std::memory_order_relaxed);
    if (r->entry->kernel->hopeless()) r->entry->state.store(Entry::Refused, std::memory_order_release);
    else resolve(*r);
  });
}

// Replaces one launch. An action with a request belongs to an expensive launch of a new signature: a pass may not hold up the window to lift it, but the time of the
// launch itself is large enough to do it right before, and to run the launch as submitted if that fails.
class LiftAction final : public planner::Action {
 public:
  LiftAction(std::shared_ptr<Entry> entry, const rt::LaunchOp& op, std::vector<uint64_t> slots, double plain_ns, std::unique_ptr<Request> request)
      : entry_(std::move(entry)), op_(op), slots_(std::move(slots)), plain_ns_(plain_ns), request_(std::move(request)) {}
  ~LiftAction() override {                       // outbid before it ran: the next launch of this signature still wants an answer
    if (request_) resolve_later(std::move(request_));
  }
  planner::ActionInfo info() const override {
    planner::ActionInfo i;
    i.pass = "lift";
    i.backend = "lifted";
    i.threads = op_.launch.nblocks * op_.launch.threads_per_block;
    if (entry_->state.load(std::memory_order_acquire) != Entry::Ready) {
      i.backend = "plain";
      i.detail = "expensive and new: tried right before it runs";
      i.est_ns = plain_ns_ / 2;                  // a guess, so that anybody who knows more outbids it
      return i;
    }
    i.detail = entry_->plan.kind + ": " + entry_->plan.detail;
    i.used_contract = entry_->plan.used_contract;
    i.threads_skipped = i.threads;
    const double measured = entry_->best_ns.load(std::memory_order_relaxed);
    i.est_ns = config().check ? 0 : measured > 0 ? measured : entry_->plan.est_ns;
    return i;
  }
  rt::Fault run(planner::ExecEnv& env) override {
    if (request_) {
      resolve(*request_);
      request_.reset();
    }
    if (entry_->state.load(std::memory_order_acquire) != Entry::Ready || !bindable(entry_->plan, slots_.data())) return planner::run_launch(op_, nullptr, env);
    const uint64_t run = entry_->runs.fetch_add(1, std::memory_order_relaxed) + 1;
    return (run & (run - 1)) == 0 ? run_checked(run, env) : run_lifted();  // the 1st, 2nd, 4th, 8th, ..
  }

 private:
  rt::Fault run_lifted() {
    const auto start = std::chrono::steady_clock::now();
    const rt::Fault f = entry_->plan.run(slots_.data());
    const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count();
    const double best = entry_->best_ns.load(std::memory_order_relaxed);
    if (!f && (best == 0 || ns < best)) entry_->best_ns.store(ns, std::memory_order_relaxed);
    return f;
  }
  rt::Fault run_checked(uint64_t seed, planner::ExecEnv& env) {
    Canary canary(entry_->plan, slots_.data(), op_, entry_->plain_ns);
    if (canary.affordable())
      if (const rt::Fault f = canary.before()) return f;
    if (const rt::Fault f = run_lifted()) return f;
    if (!canary.affordable()) return rt::kNoFault;
    bool right = true;
    if (const rt::Fault f = canary.check(env, seed, &right)) return f;
    if (right) return rt::kNoFault;
    entry_->state.store(Entry::Refused, std::memory_order_release);
    log(0, "lift: %s is not %s (%s): some of its blocks disagree. It runs as submitted from now on. Please report this", op_.plan->info->name.c_str(),
        entry_->plan.kind.c_str(), entry_->plan.detail.c_str());
    if (const rt::Fault f = canary.undo()) return f;
    return planner::run_launch(op_, nullptr, env);
  }

  std::shared_ptr<Entry> entry_;
  rt::LaunchOp op_;                              // its parameters stay valid until the launch has retired
  std::vector<uint64_t> slots_;
  double plain_ns_;
  std::unique_ptr<Request> request_;
};

class LiftPass final : public planner::Pass {
 public:
  const char* name() const override { return "lift"; }
  int order() const override { return planner::kOrderLift; }
  uint32_t contracts() const override { return GW_CONTRACT_REASSOC | GW_CONTRACT_SPECTRAL | GW_CONTRACT_ALGEBRAIC | GW_CONTRACT_TOLERANCE; }
  bool run(planner::PendingGraph& g) override {
    bool changed = false;
    std::unordered_map<uintptr_t, Network> networks;
    for (planner::PendingGraph::Id i = 0; i < g.size(); i++) {
      // What is left of the loop follows its first launches, and is planned in the next windows. If no launch is replaced, the graph restores the loop.
      if (g.node(i).op->kind == rt::OpKind::LaunchLoop && worth_expanding(g.node(i)) && g.expand(i, kMostExpanded) != GW_OK) continue;
      changed |= consider(g, i, networks);
    }
    return changed;
  }

 private:
  // Launches below this time are not worth a look, unless they happen again and again.
  static constexpr double kWorthLiftingNs = 1e6;
  // Lifting takes a few milliseconds: at most 5% of what it saves for launches that take this long.
  static constexpr double kWorthWaitingNs = 1e8;
  static constexpr size_t kMostEntries = 4096;
  static constexpr int kMostUseless = 4;       // of a kernel whose launches are not worth a look on their own
  static constexpr int kMostWaiting = 512;     // requests at a time; others have to ask again. Enough for all steps of a sorting network, each of which is one
  // Launches of a LaunchLoop that are looked at in one window: enough for a sorting network of 2^21 keys.
  static constexpr uint64_t kMostExpanded = 256;
  static constexpr double kWorthExpandingNs = 1e5;

  // The steps so far of a sorting network on one array.
  struct Network {
    SortSequence sequence;
    std::vector<planner::PendingGraph::Id> nodes;
    std::vector<rt::LaunchOp> launches;
  };

  // The runtime records launches that come again and again as one LaunchLoop. Is there a kernel in it that has been lifted before, or that may be?
  bool worth_expanding(const planner::PendingGraph::Node& n) {
    if (n.state != planner::PendingGraph::State::Pending || n.fence) return false;
    const rt::LaunchLoop& loop = *n.op->loop;
    for (uint32_t k = 0; k < loop.period; k++) {
      const jit::LaunchPlan& plan = *loop.body[k].plan;
      if (!plan.kernel) continue;
      const std::shared_ptr<KernelRecord> kernel = record_of(plan.kernel->content_hash());
      const bool useful = kernel->useful.load(std::memory_order_relaxed) > 0, useless = kernel->useless.load(std::memory_order_relaxed) > 0;
      const double threads = double(plan.grid.x) * plan.grid.y * plan.grid.z * plan.block.x * plan.block.y * plan.block.z;
      if (useful || (!useless && (config().check || threads * rough_ns_per_thread(plan) >= kWorthExpandingNs))) return true;
    }
    return false;
  }

  bool consider(planner::PendingGraph& g, planner::PendingGraph::Id i, std::unordered_map<uintptr_t, Network>& networks) {
    const planner::PendingGraph::Node& n = g.node(i);
    if (n.op->kind != rt::OpKind::Launch || n.state != planner::PendingGraph::State::Pending || n.fence || !n.kernel) return false;
    const KernelInfo& info = n.kernel->info();
    if (info.host_visible_effects || info.uses_warp_ops || info.may_spin) return false;
    const std::span<const planner::PendingGraph::Id> self(&i, 1);
    const rt::LaunchOp& op = n.op->launch;
    std::vector<uint64_t> slots(n.slots, n.slots + info.slots.size());
    const uint64_t signature = g.signature(self);
    std::shared_ptr<Entry> entry = find(signature);
    std::unique_ptr<Request> request;
    double plain_ns = 0;
    if (!entry) {
      const planner::PendingGraph::History history = g.history(self);
      plain_ns = history.runs ? history.mean_ns : first_guess(op);
      const std::shared_ptr<KernelRecord> kernel = record_of(n.kernel->content_hash());
      kernel->seen_ns += plain_ns;
      // A kernel may do its work in many short launches with different arguments, like a sorting network.
      const double worth_asking_ns = kernel->useful.load(std::memory_order_relaxed) ? kWorthLiftingNs / 5 : kWorthLiftingNs;
      const bool worth_it = config().check || (plain_ns * double(history.runs + 1) >= kWorthLiftingNs && !kernel->hopeless()) ||
                            (kernel->seen_ns >= worth_asking_ns * (kernel->asked + 1) && kernel->useless.load(std::memory_order_relaxed) < kMostUseless);
      if (!worth_it || (!config().check && g_waiting.load(std::memory_order_relaxed) >= kMostWaiting)) return false;
      kernel->asked++;
      const std::shared_ptr<const std::string> bitcode = n.kernel->bitcode();
      entry = add(signature);
      entry->kernel = kernel;
      entry->plain_ns = plain_ns;
      if (!bitcode) {
        entry->state.store(Entry::Refused, std::memory_order_release);
        return false;
      }
      request = std::make_unique<Request>(Request{bitcode, info, op.launch, slots, g.contract(self), entry});
      request->launch.params = nullptr;
      request->launch.plan = nullptr;
      if (config().check) {
        resolve(*request);
        request.reset();
      } else if (plain_ns < kWorthWaitingNs) {
        resolve_later(std::move(request));
        return false;
      }
    }
    if (request) {
      // Nothing is known yet: decided right before it runs.
    } else if (entry->state.load(std::memory_order_acquire) == Entry::Step) {
      return follow(g, i, entry->step, slots, networks);
    } else if (entry->state.load(std::memory_order_acquire) != Entry::Ready || !bindable(entry->plan, slots.data())) {
      return false;
    }
    return g.replace(self, std::make_unique<LiftAction>(std::move(entry), op, std::move(slots), plain_ns, std::move(request))) == GW_OK;
  }
  // One more step of a sorting network. If it completes the sort: offers to replace all of it. That there is nothing else between the steps that looks at the keys or
  // changes them is checked by the graph: such a launch would depend on one step, and the next step on it.
  bool follow(planner::PendingGraph& g, planner::PendingGraph::Id i, const SortStep& step, const std::vector<uint64_t>& slots, std::unordered_map<uintptr_t, Network>& networks) {
    const uintptr_t keys = uintptr_t(slots[size_t(step.slot)]) + uintptr_t(step.at);
    if (keys % uintptr_t(bytes_of(step.key)) != 0) return false;
    Network& n = networks[keys];
    if (!n.sequence.add(step)) {
      n = {};
      if (!n.sequence.add(step)) {
        networks.erase(keys);
        return false;
      }
    }
    n.nodes.push_back(i);
    n.launches.push_back(g.node(i).op->launch);
    if (!n.sequence.sorted()) return false;
    const uint64_t signature = g.signature(n.nodes);
    SortJob job{std::move(n.launches), keys, step.key, step.log_n, n.sequence.descending(), nullptr};
    {
      const std::lock_guard<std::mutex> lock(mutex_);
      if (sorts_.size() >= kMostEntries) sorts_.clear();
      std::shared_ptr<SortRecord>& record = sorts_[signature];
      if (!record) record = std::make_shared<SortRecord>();
      job.record = record;
    }
    const bool wrong = job.record->state.load(std::memory_order_relaxed) == SortRecord::Wrong;
    const bool replaced = !wrong && g.replace(n.nodes, make_sort_action(std::move(job))) == GW_OK;
    networks.erase(keys);
    return replaced;
  }

  // Expected wall time of a launch that never ran.
  static double first_guess(const rt::LaunchOp& op) {
    const jit::Estimate e = jit::estimate(*op.plan, op.launch);
    return shared_ns(e.trusted ? e.ns : double(op.launch.nblocks) * op.launch.threads_per_block * rough_ns_per_thread(*op.plan));
  }
  // Without a cost expression: a loop that depends on a parameter makes a thread expensive.
  static double rough_ns_per_thread(const jit::LaunchPlan& plan) { return plan.summary->trip_slots.empty() ? 5 : 200; }

  std::shared_ptr<Entry> find(uint64_t signature) {
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto it = entries_.find(signature);
    return it == entries_.end() ? nullptr : it->second;
  }
  std::shared_ptr<Entry> add(uint64_t signature) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (order_.size() >= kMostEntries) {
      entries_.erase(order_.front());
      order_.pop_front();
    }
    order_.push_back(signature);
    return entries_[signature] = std::make_shared<Entry>();
  }

  std::shared_ptr<KernelRecord> record_of(uint64_t kernel) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (kernels_.size() >= kMostEntries) kernels_.clear();
    std::shared_ptr<KernelRecord>& record = kernels_[kernel];
    if (!record) record = std::make_shared<KernelRecord>();
    return record;
  }

  std::mutex mutex_;
  std::unordered_map<uint64_t, std::shared_ptr<KernelRecord>> kernels_;
  std::unordered_map<uint64_t, std::shared_ptr<SortRecord>> sorts_;
  std::unordered_map<uint64_t, std::shared_ptr<Entry>> entries_;
  std::list<uint64_t> order_;                    // oldest first
};

}  // namespace

std::unique_ptr<planner::Pass> make_lift_pass() { return std::make_unique<LiftPass>(); }

}  // namespace gw::lift
