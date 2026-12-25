#include "test_programs.h"

#include <algorithm>

#include "planner/knowledge.h"
#include "runtime/pool.h"

namespace gwpt {
namespace {

std::unordered_map<const jit::LaunchPlan*, const TestPlan*>& plans() {
  static auto* m = new std::unordered_map<const jit::LaunchPlan*, const TestPlan*>;
  return *m;
}

void run_box(const GwLaunch* l, const uint32_t lo[3], const uint32_t hi[3]) {
  const KernelText& k = plans().at(static_cast<const jit::LaunchPlan*>(l->plan))->text();
  Args args;
  std::memcpy(&args, l->params, sizeof args);
  const int64_t w = int64_t(l->grid[0]) * l->block[0], h = int64_t(l->grid[1]) * l->block[1];
  for (int64_t y = std::max<int64_t>(lo[1], k.rim); y < std::min<int64_t>(hi[1], h - k.rim); y++) {
    for (int64_t x = std::max<int64_t>(lo[0], k.rim); x < std::min<int64_t>(hi[0], w - k.rim); x++) k.thread(args, x, y);
  }
}
void box_entry(const GwLaunch* l, WorkerCtx*, const GwBox* b) { run_box(l, b->lo, b->hi); }
void blocks_entry(const GwLaunch* l, WorkerCtx*, uint64_t begin, uint64_t end) {
  for (uint64_t i = begin; i < end; i++) {
    const uint32_t bx = uint32_t(i % l->grid[0]), by = uint32_t(i / l->grid[0]);
    const uint32_t lo[3] = {bx * l->block[0], by * l->block[1], 0}, hi[3] = {lo[0] + l->block[0], lo[1] + l->block[1], 1};
    run_box(l, lo, hi);
  }
}

KernelInfo info_of(const KernelText& text) {
  KernelInfo k;
  k.name = text.name;
  k.params = {{0, 8, 8, ParamKind::Pointer}, {8, 8, 8, ParamKind::Pointer}, {16, 8, 8, ParamKind::Pointer}, {24, 4, 4, ParamKind::Float}, {28, 4, 4, ParamKind::Int},
              {32, 4, 4, ParamKind::Int}};
  k.param_bytes = 36;
  for (uint16_t i = 0; i < 6; i++) k.slots.push_back({Slot::Param, k.params[i].kind, uint8_t(k.params[i].size), i, k.params[i].offset});
  k.gid_only = true;
  return k;
}

void footprint(const rt::LaunchOp& op, const uint64_t* slots, analysis::ConcreteFootprint* out) {
  *out = {};
  const KernelText& k = plans().at(op.plan)->text();
  out->known = k.known;
  if (!k.known) return;
  const int64_t w = int64_t(op.launch.grid[0]) * op.launch.block[0], h = int64_t(op.launch.grid[1]) * op.launch.block[1];
  const int64_t pitch = int64_t(int32_t(slots[kNx])) * 4;
  for (const CellAccess& c : k.accesses) {
    analysis::ConcreteAccess a;
    a.slot = c.slot;
    a.mode = c.mode;
    a.base = slots[c.slot] + uintptr_t(c.dy * pitch + c.dx * 4);
    a.tid_stride[0] = 4;
    a.tid_stride[1] = h > 1 ? pitch : 0;
    for (int d = 0; d < 3; d++) a.block_stride[d] = a.tid_stride[d] * op.launch.block[d];
    a.extra_hi = 4;
    const uint32_t r = uint32_t(k.rim);
    a.guard = {{r, h > 1 || r ? r : 0, 0}, {uint32_t(w) - r, uint32_t(h) - r, 1}};
    const uintptr_t first = a.base + uintptr_t(a.guard.lo[1] * a.tid_stride[1] + r * 4);
    a.hull = {first, first + uintptr_t((a.guard.hi[1] - 1 - a.guard.lo[1]) * a.tid_stride[1] + (w - 2 * r) * 4)};
    a.affine = a.gid_affine = a.exact = true;
    out->accesses.push_back(a);
    (c.mode == analysis::Mode::Read ? out->reads : out->writes).push_back(a.hull);
  }
  auto merge = [](std::vector<Range>* v) {
    planner::RangeSet s;
    for (const Range& r : *v) s.add(r);
    *v = s.ranges();
  };
  merge(&out->reads);
  merge(&out->writes);
  // Threads are independent if nobody touches what another thread writes: true unless a written array is also read at another offset.
  out->order_free = true;
  for (const auto& x : out->accesses) {
    for (const auto& y : out->accesses) if (x.mode == analysis::Mode::Write && !y.same_as(x) && y.base != x.base && y.hull.overlaps(x.hull)) out->order_free = false;
  }
}

float& cell(float* p, const Args& k, int64_t x, int64_t y) { return p[y * k.nx + x]; }

}  // namespace

const KernelText& scale() {
  static const KernelText k{"scale", [](const Args& k, int64_t x, int64_t y) { cell(k.b, k, x, y) = k.s * cell(k.a, k, x, y); },
                            {{kA, analysis::Mode::Read}, {kB, analysis::Mode::Write}}};
  return k;
}
const KernelText& axpy() {
  static const KernelText k{"axpy", [](const Args& k, int64_t x, int64_t y) { cell(k.b, k, x, y) += k.s * cell(k.a, k, x, y); },
                            {{kA, analysis::Mode::Read}, {kB, analysis::Mode::Read}, {kB, analysis::Mode::Write}}};
  return k;
}
const KernelText& add() {
  static const KernelText k{"add", [](const Args& k, int64_t x, int64_t y) { cell(k.c, k, x, y) = cell(k.a, k, x, y) + cell(k.b, k, x, y); },
                            {{kA, analysis::Mode::Read}, {kB, analysis::Mode::Read}, {kC, analysis::Mode::Write}}};
  return k;
}
const KernelText& increment() {
  static const KernelText k{"increment", [](const Args& k, int64_t x, int64_t y) { cell(k.b, k, x, y) += k.s; },
                            {{kB, analysis::Mode::Read}, {kB, analysis::Mode::Write}}};
  return k;
}
const KernelText& jacobi() {
  static const KernelText k{"jacobi",
                            [](const Args& k, int64_t x, int64_t y) {
                              cell(k.b, k, x, y) = 0.25f * (cell(k.a, k, x - 1, y) + cell(k.a, k, x + 1, y) + cell(k.a, k, x, y - 1) + cell(k.a, k, x, y + 1));
                            },
                            {{kA, analysis::Mode::Read, -1, 0}, {kA, analysis::Mode::Read, 1, 0}, {kA, analysis::Mode::Read, 0, -1}, {kA, analysis::Mode::Read, 0, 1},
                             {kB, analysis::Mode::Write}},
                            1};
  return k;
}
const KernelText& blur_x() {
  static const KernelText k{"blur_x",
                            [](const Args& k, int64_t x, int64_t y) { cell(k.b, k, x, y) = (cell(k.a, k, x - 1, y) + cell(k.a, k, x, y) + cell(k.a, k, x + 1, y)) / 3.0f; },
                            {{kA, analysis::Mode::Read, -1, 0}, {kA, analysis::Mode::Read, 0, 0}, {kA, analysis::Mode::Read, 1, 0}, {kB, analysis::Mode::Write}},
                            1};
  return k;
}
const KernelText& mystery() {
  static const KernelText k{"mystery", scale().thread, {}, 0, false};
  return k;
}

TestPlan::TestPlan(const KernelText& text, uint32_t nx_, uint32_t ny_, uint32_t block) : nx(nx_), ny(ny_), text_(text) {
  const Dim3 b(std::min(block, nx), ny > 1 ? std::min(block, ny) : 1);
  GW_CHECK_INTERNAL(nx % b.x == 0 && ny % b.y == 0);
  fake_ = std::make_unique<gwt::FakePlan>(info_of(text), Dim3(nx / b.x, ny / b.y), b, blocks_entry);
  fake_->variant.box = box_entry;
  fake_->summary.footprint.known = text.known;
  fake_->summary.order = analysis::ThreadOrder::ByLaunch;
  fake_->summary.rebasable = {1, 1, 1, 0, 0, 0};
  plans()[&fake_->plan] = this;
}

TestPlan::~TestPlan() {
  plans().erase(&fake_->plan);
  planner::Knowledge::get().forget_all();
}

GwLaunch TestPlan::record(const void* params) const {
  const jit::LaunchPlan& p = fake_->plan;
  GwLaunch l;
  l.params = params;
  for (int a = 0; a < 3; a++) {
    l.grid[a] = p.grid[a];
    l.block[a] = p.block[a];
  }
  l.nblocks = p.grid.count();
  l.threads_per_block = uint32_t(p.block.count());
  l.plan = &p;
  return l;
}

void TestPlan::run_reference(const Args& args) const {
  alignas(64) char params[256] = {};
  std::memcpy(params, &args, sizeof args);
  const GwLaunch l = record(params);
  blocks_entry(&l, nullptr, 0, l.nblocks);
}

TestFootprints::TestFootprints() { planner::set_footprints_for_tests(footprint); }
TestFootprints::~TestFootprints() { planner::set_footprints_for_tests({}); }

void TestLog::retire_to(uint64_t seq, uint64_t fault) {
  GW_CHECK_INTERNAL(seq > head_ && seq <= ops_.size());
  head_ = seq;
  retired.push_back(seq);
  if (!fault_) fault_ = fault;
}
void TestLog::run_host_fn() {
  rt::Op& op = at(head_);
  op.host.fn(op.host.user);
  retire_to(head_ + 1, 0);
}

rt::Op& TestLog::push(rt::OpKind kind) {
  ops_.push_back(std::make_unique<rt::Op>());
  rt::Op& op = *ops_.back();
  op.kind = kind;
  op.seq = op.epoch = ops_.size() - 1;
  return op;
}
void TestLog::launch(TestPlan& plan, const Args& args, uint32_t contract) {
  params_.emplace_back();
  std::memset(params_.back().bytes, 0, sizeof(Block));
  std::memcpy(params_.back().bytes, &args, sizeof args);
  rt::Op& op = push(rt::OpKind::Launch);
  op.contract = contract;
  op.launch = {plan.plan(), plan.record(params_.back().bytes)};
}
void TestLog::launch(jit::LaunchPlan* plan, Dim3 grid, const void* params, size_t bytes) {
  params_.emplace_back();
  GW_CHECK_INTERNAL(bytes <= sizeof(Block) - 64);
  std::memset(params_.back().bytes, 0, sizeof(Block));
  std::memcpy(params_.back().bytes, params, bytes);
  GwLaunch l;
  l.params = params_.back().bytes;
  for (int a = 0; a < 3; a++) {
    l.grid[a] = grid[a];
    l.block[a] = plan->block[a];
  }
  l.nblocks = grid.count();
  l.threads_per_block = uint32_t(plan->block.count());
  l.shared_bytes = plan->shared_bytes;
  l.plan = plan;
  push(rt::OpKind::Launch).launch = {plan, l};
}
void TestLog::loop(std::vector<std::pair<TestPlan*, Args>> body, std::vector<Args> second, uint64_t iters, uint64_t reps) {
  loops_.emplace_back();
  rt::LaunchLoop& l = loops_.back();
  l.period = uint32_t(body.size());
  l.iters = iters;
  l.reps = reps;
  for (size_t k = 0; k < body.size(); k++) {
    rt::LaunchLoop::Item& item = l.body[k];
    item.plan = body[k].first->plan();
    item.nwords = (sizeof(Args) + 7) / 8;
    uint64_t next[GW_FAST_WORDS] = {};
    std::memset(item.first, 0, sizeof item.first);
    std::memcpy(item.first, &body[k].second, 36);
    std::memcpy(next, &second[k], 36);
    for (uint32_t w = 0; w < GW_FAST_WORDS; w++) item.stride[w] = int64_t(next[w] - item.first[w]);
  }
  push(rt::OpKind::LaunchLoop).loop = &l;
}
void TestLog::copy(void* dst, const void* src, size_t bytes, bool staged) {
  if (staged) {
    staging_.emplace_back(static_cast<const char*>(src), static_cast<const char*>(src) + bytes);
    src = staging_.back().data();
  }
  rt::Op& op = push(rt::OpKind::Copy);
  op.staged = staged;
  op.copy = {dst, src, bytes, 0, 0, 1};
}
void TestLog::set(void* dst, uint32_t value, size_t words) { push(rt::OpKind::Set).set = {dst, value, 4, words}; }
void TestLog::free(void* p) { push(rt::OpKind::Free).free = {p}; }
void TestLog::native(gwNativeFn fn, std::vector<gwSpan> spans) {
  spans_.push_back(std::move(spans));
  push(rt::OpKind::Native).native = {fn, nullptr, spans_.back().data(), uint32_t(spans_.back().size())};
}
void TestLog::host_fn(void (*fn)(void*), void* user) { push(rt::OpKind::HostFn).host = {fn, user}; }
void TestLog::event(bool timing) {
  rt::Op& op = push(rt::OpKind::EventRecord);
  op.event_timing = timing;
  op.event = {nullptr, 0};
}

void run(TestLog& log) {
  auto executor = planner::make_executor();
  rt::Lead lead;
  executor->drain(log, log.tail(), lead.slot());
}

}  // namespace gwpt
