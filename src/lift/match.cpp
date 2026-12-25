// Normal form -> memory proof -> matchers. Effects that do not belong together are matched separately.
#include "lift/patterns.h"

namespace gw::lift {
namespace {

// The order matters where one algorithm is a special case of another: a sliding window is also a product of a matrix with overlapping rows and a vector.
constexpr Matcher kMatchers[] = {match_window, match_gemm, match_dft, match_scan, match_histogram, match_reduction, match_transpose, match_nbody};

std::optional<Plan> match_group(const std::vector<Store>& group, const Terms& terms, std::string* why) {
  for (const Matcher matcher : kMatchers) {
    Plan plan;
    std::vector<Store> stores = group;  // matchers may rewrite their copy
    try {
      if (matcher(stores, terms, plan)) return plan;
    } catch (const Refusal& e) {
      if (why && why->find(e.what()) == std::string::npos) *why += (why->empty() ? "" : "; ") + std::string(e.what());
    }
  }
  return std::nullopt;
}
// check_memory() has made sure that a cell which is stored to is read by the storing thread only.
bool is_repeatable(const Store& n) {
  const auto reads_target = [&n](E l) { return load_ref(l).base == n.base; };
  const std::vector<E> loads = loads_in(n.val);
  return n.kind == Effect::Set && std::none_of(loads.begin(), loads.end(), reads_target) &&
         std::all_of(n.guards.begin(), n.guards.end(), [&](E g) {
           const std::vector<E> l = loads_in(g);
           return std::none_of(l.begin(), l.end(), reads_target);
         });
}
Plan both(Plan a, Plan b) {
  a.kind += " + " + b.kind;
  a.detail += " | " + b.detail;
  a.used_contract |= b.used_contract;
  a.est_ns += b.est_ns;
  a.accesses.insert(a.accesses.end(), b.accesses.begin(), b.accesses.end());
  a.run = [first = std::move(a.run), second = std::move(b.run)](const Pointers& p) {
    const rt::Fault f = first(p);
    return f ? f : second(p);
  };
  return a;
}

}  // namespace

Plan match(const Summary& summary, const Terms& terms) {
  ctx->path.clear();
  if (summary.effects.empty()) refuse("the launch has no effect");
  std::vector<Store> all;
  for (const Effect& e : summary.effects) all.push_back(normalise(summary, e));
  for (Store& s : all) s.val = detach(s.val);
  const std::vector<Access> accesses = check_memory(all);

  std::string why;
  std::optional<Plan> plan = match_group(all, terms, &why);
  if (!plan && all.size() > 1) {  // no effect reads what another one writes, so they may run one after the other
    std::vector<Store> rest;
    for (const Store& s : all) {
      std::optional<Plan> one = match_group({s}, terms, nullptr);
      if (!one) rest.push_back(s);
      else plan = plan ? both(std::move(*plan), std::move(*one)) : std::move(*one);
    }
    if (!rest.empty()) {
      std::optional<Plan> others;
      if (plan && rest.size() > 1) others = match_group(rest, terms, &why);
      if (others) plan = both(std::move(*plan), std::move(*others));
      else plan.reset();
    }
  }
  if (!plan && why.empty()) {
    why = "no known algorithm: " + to_string(all[0].val);
    if (why.size() > 300) why = why.substr(0, 300) + " ..";
  }
  if (!plan) refuse(why);
  plan->accesses.insert(plan->accesses.end(), accesses.begin(), accesses.end());
  plan->repeatable = std::all_of(all.begin(), all.end(), is_repeatable);
  if (terms.flushes()) plan->detail += ", flush to zero";
  return std::move(*plan);
}

}  // namespace gw::lift
