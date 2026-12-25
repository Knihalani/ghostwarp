// check.cpp - GW_CHECK: the plain path as a judge of every rewrite.
//
// The nodes run on the plain path first, in place; their result is copied away, memory is put back, and then the action runs. That needs no
// translation of pointers, and what stays in memory is what the action made of it.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

#include "base/env.h"
#include "planner/bulk.h"
#include "planner/exec.h"
#include "runtime/arena.h"

namespace gw::planner {
namespace {

using Id = PendingGraph::Id;
using rt::OpKind;

template <class T> T load_as(const void* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}
// Payloads of NaNs are unspecified (docs/ARCHITECTURE.md, section 8). The type of a buffer is not known here, so both widths are tried.
template <class T> bool both_nan_as(const char* a, const char* b, size_t bytes, uintptr_t address, size_t at) {
  const size_t back = (address + at) % sizeof(T);
  if (back > at || at - back + sizeof(T) > bytes) return false;
  return std::isnan(load_as<T>(a + at - back)) && std::isnan(load_as<T>(b + at - back));
}

// Largest absolute value in the range, as fp32 or fp64: the scale for tolerances.
template <class T> double scale_of(const char* p, size_t bytes) {
  double m = 0;
  for (size_t i = 0; i + sizeof(T) <= bytes; i += sizeof(T)) {
    const double v = std::fabs(double(load_as<T>(p + i)));
    if (std::isfinite(v)) m = std::max(m, v);
  }
  return m;
}
template <class T> bool close_enough(const char* got, const char* want, size_t bytes, size_t* where) {
  constexpr double kRelative = sizeof(T) == 8 ? 1e-9 : 1e-4;  // of the largest value in the range
  const double limit = kRelative * scale_of<T>(want, bytes);
  for (size_t i = 0; i + sizeof(T) <= bytes; i += sizeof(T)) {
    const double g = double(load_as<T>(got + i)), w = double(load_as<T>(want + i));
    if (g == w || (std::isnan(g) && std::isnan(w)) || std::fabs(g - w) <= limit) continue;
    *where = i;
    return false;
  }
  return true;
}

// Offset of the first wrong byte, or `bytes`.
size_t first_difference(const char* got, const char* want, size_t bytes, uintptr_t address, uint32_t contract, bool fp64) {
  if (std::memcmp(got, want, bytes) == 0) return bytes;
  if (contract) {
    size_t where = bytes;
    const bool ok = fp64 ? close_enough<double>(got, want, bytes, &where) : close_enough<float>(got, want, bytes, &where);
    return ok ? bytes : where;
  }
  for (size_t i = 0; i < bytes; i++) {
    if (got[i] == want[i]) continue;
    if (!both_nan_as<float>(got, want, bytes, address, i) && !both_nan_as<double>(got, want, bytes, address, i)) return i;
  }
  return bytes;
}

// Copies the ranges into one block, or back.
rt::Fault gather(const std::vector<Range>& ranges, char* block) {
  for (const Range& r : ranges) {
    if (const rt::Fault f = bulk_copy(block, reinterpret_cast<void*>(r.lo), r.size())) return f;
    block += r.size();
  }
  return rt::kNoFault;
}
rt::Fault scatter(const std::vector<Range>& ranges, const char* block) {
  for (const Range& r : ranges) {
    if (const rt::Fault f = bulk_copy(reinterpret_cast<void*>(r.lo), block, r.size())) return f;
    block += r.size();
  }
  return rt::kNoFault;
}

std::string describe(const PendingGraph::Impl& g, const PendingGraph::Impl::Group& group) {
  std::string s;
  for (size_t i = 0; i < group.nodes.size() && i < 12; i++) {
    const rt::Op& op = *g.nodes[group.nodes[i]].op;
    if (!s.empty()) s += ", ";
    s += "#" + std::to_string(group.nodes[i]) + " ";
    if (op.kind == OpKind::Launch) s += op.launch.plan->info->name;
    else if (op.kind == OpKind::LaunchLoop) s += "loop of " + op.loop->body[0].plan->info->name + (op.loop->period > 1 ? "..." : "");
    else s += op.kind == OpKind::Free ? "free" : op.kind == OpKind::Copy ? "copy" : op.kind == OpKind::Set ? "set" : "op";
  }
  return group.nodes.size() > 12 ? s + ", ..." : s;
}

}  // namespace

bool check_is_due() {
  static std::atomic<uint64_t> count{0};
  const uint32_t n = config().check;
  return n && count.fetch_add(1, std::memory_order_relaxed) % n == 0;
}

rt::Fault run_checked(PendingGraph::Impl& g, const PendingGraph::Impl::Group& group, ExecEnv& env) {
  auto skip = [&](const char* why) {
    log(2, "GW_CHECK: %s [%s] not checked: %s", group.info.pass, describe(g, group).c_str(), why);
    return group.action->run(env);
  };
  RangeSet written, observable;
  bool fp64 = false;
  const uint32_t index = g.items[group.nodes.front()]->group;
  for (Id i : group.nodes) {
    const PendingGraph::Node& n = g.nodes[i];
    if (n.op->kind == OpKind::Free) continue;
    if (!n.fp->known || !g.items[i]->repeatable) return skip("a node cannot be repeated");
    if (n.op->kind == OpKind::Launch) fp64 |= n.op->launch.plan->info->uses_f64;
    for (const Range& w : n.fp->writes) {
      written.add(w);
      const RangeSet live = g.live_parts(w, i, index);
      for (const Range& x : live.ranges()) observable.add(x);
    }
  }
  size_t bytes = 0;
  for (const Range& r : written.ranges()) bytes += r.size();
  if (!bytes) return group.action->run(env);
  rt::ScratchLease before(bytes), expected(bytes);
  if (!before.data() || !expected.data()) return skip("no memory for the shadow copy");
  char* want = static_cast<char*>(expected.data());

  if (const rt::Fault f = gather(written.ranges(), static_cast<char*>(before.data()))) return f;
  for (Id i : group.nodes) {
    if (g.nodes[i].op->kind == OpKind::Free) continue;
    if (const rt::Fault f = run_op(*g.nodes[i].op, g.nodes[i].fp, env, nullptr)) return f;
  }
  if (const rt::Fault f = gather(written.ranges(), want)) return f;
  if (const rt::Fault f = scatter(written.ranges(), static_cast<char*>(before.data()))) return f;
  if (const rt::Fault f = group.action->run(env)) return f;

  for (const Range& w : written.ranges()) {
    for (const Range& o : observable.ranges()) {
      const Range r{std::max(w.lo, o.lo), std::min(w.hi, o.hi)};
      if (r.lo >= r.hi) continue;
      const char *got = reinterpret_cast<const char*>(r.lo), *ref = want + (r.lo - w.lo);
      const size_t at = first_difference(got, ref, r.size(), r.lo, group.info.used_contract, fp64);
      if (at == r.size()) continue;
      const uintptr_t word = (r.lo + at) & ~uintptr_t(3);
      const Range alloc = rt::arena_range(word);
      const char* p = word >= r.lo && word + 4 <= r.hi ? reinterpret_cast<const char*>(word) : nullptr;
      log(0, "GW_CHECK: pass %s computed a wrong result (%s)", group.info.pass, group.info.detail.c_str());
      log(0, "GW_CHECK: nodes [%s]", describe(g, group).c_str());
      log(0, "GW_CHECK: first difference at %#lx, byte %lu of an allocation of %zu bytes", (unsigned long)(r.lo + at), (unsigned long)(r.lo + at - alloc.lo),
          alloc.size());
      if (p) {
        const char* q = ref + (word - r.lo);
        log(0, "GW_CHECK: got %#x (%g), the plain path gives %#x (%g)", load_as<uint32_t>(p), double(load_as<float>(p)), load_as<uint32_t>(q),
            double(load_as<float>(q)));
      }
      internal_error(__FILE__, __LINE__, "GW_CHECK found a wrong result");
    }
    want += w.size();
  }
  return rt::kNoFault;
}

}  // namespace gw::planner
