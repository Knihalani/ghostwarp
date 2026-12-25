// The special registers of PTX.
#include "ptx/parser.h"

namespace gw::ptx {
namespace {

using K = SpecialKind;
struct Named {
  std::string_view name;
  Special value;
};

// Vector registers: .x .y .z of the axes, .w is 0.
constexpr Named kVectors[] = {
    {"%tid", {K::Tid}}, {"%ntid", {K::Ntid}}, {"%ctaid", {K::Ctaid}}, {"%nctaid", {K::Nctaid}},
    // Nothing launches clusters of blocks: every block is a cluster of its own.
    {"%clusterid", {K::Ctaid}}, {"%nclusterid", {K::Nctaid}},
    {"%cluster_ctaid", {K::Constant, 0, Type::U32, 0}}, {"%cluster_nctaid", {K::Constant, 0, Type::U32, 1}},
};

constexpr Named kScalars[] = {
    {"%laneid", {K::LaneId}}, {"%warpid", {K::WarpId}}, {"%nwarpid", {K::NWarpId}},
    {"%gridid", {K::GridId, 0, Type::U64}},
    {"%lanemask_eq", {K::LanemaskEq}}, {"%lanemask_le", {K::LanemaskLe}}, {"%lanemask_lt", {K::LanemaskLt}},
    {"%lanemask_ge", {K::LanemaskGe}}, {"%lanemask_gt", {K::LanemaskGt}},
    {"%clock", {K::Clock}}, {"%clock_hi", {K::ClockHi}}, {"%clock64", {K::Clock64, 0, Type::U64}},
    {"%globaltimer", {K::GlobalTimer, 0, Type::U64}},
    {"%globaltimer_lo", {K::GlobalTimerLo}}, {"%globaltimer_hi", {K::GlobalTimerHi}},
    {"%total_smem_size", {K::TotalShared}}, {"%aggr_smem_size", {K::TotalShared}},
    {"%dynamic_smem_size", {K::DynamicShared}},
    {"%smid", {K::Constant, 0, Type::U32, 0}}, {"%nsmid", {K::Constant, 0, Type::U32, 1}},
    {"%cluster_ctarank", {K::Constant, 0, Type::U32, 0}}, {"%cluster_nctarank", {K::Constant, 0, Type::U32, 1}},
    {"%is_explicit_cluster", {K::Constant, 0, Type::Pred, 0}},
    {"%current_graph_exec", {K::Constant, 0, Type::U64, 0}},
    {"%reserved_smem_offset_begin", {K::Constant, 0, Type::U32, 0}},
    {"%reserved_smem_offset_end", {K::Constant, 0, Type::U32, 0}},
};

// %envreg3, %pm0, %pm0_64: counters nobody programs. They read as 0.
bool is_counter(std::string_view name, Special* out) {
  const auto number = [](std::string_view s, unsigned limit) {
    unsigned n = 0;
    for (char c : s) {
      if (c < '0' || c > '9') return false;
      n = n * 10 + unsigned(c - '0');
    }
    return !s.empty() && s.size() <= 2 && n < limit;
  };
  *out = {K::Constant, 0, Type::U32, 0};
  if (name.starts_with("%envreg")) return number(name.substr(7), 32);
  if (!name.starts_with("%pm")) return false;
  name.remove_prefix(3);
  if (name.ends_with("_64")) {
    out->type = Type::U64;
    name.remove_suffix(3);
  }
  return number(name, 8);
}

}  // namespace

bool find_special(std::string_view name, std::vector<Special>* elements) {
  elements->clear();
  if (name.empty() || name[0] != '%') return false;
  for (const Named& v : kVectors) {
    if (v.name != name) continue;
    for (uint8_t axis = 0; axis < 3; axis++) {
      elements->push_back(v.value);
      elements->back().axis = axis;
    }
    elements->push_back({K::Constant, 0, Type::U32, 0});
    return true;
  }
  for (const Named& s : kScalars) {
    if (s.name != name) continue;
    elements->push_back(s.value);
    return true;
  }
  Special counter;
  if (!is_counter(name, &counter)) return false;
  elements->push_back(counter);
  return true;
}

}  // namespace gw::ptx
