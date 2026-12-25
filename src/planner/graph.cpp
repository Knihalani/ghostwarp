// Stub: graphs are empty.
#include "planner/graph.h"

namespace gw::planner {
struct PendingGraph::Impl { std::vector<Node> nodes; };
PendingGraph::PendingGraph(std::unique_ptr<Impl> i) : p_(std::move(i)) {}
PendingGraph::~PendingGraph() = default;
uint32_t PendingGraph::size() const { return uint32_t(p_->nodes.size()); }
const PendingGraph::Node& PendingGraph::node(Id i) const { return p_->nodes[i]; }
std::span<const PendingGraph::Id> PendingGraph::preds(Id) const { return {}; }
bool PendingGraph::reaches(Id, Id) const { return true; }
uint32_t PendingGraph::contract(std::span<const Id> nodes) const { uint32_t c = nodes.empty() ? 0 : ~0u; for (Id i : nodes) c &= p_->nodes[i].op->contract; return c; }
bool PendingGraph::live_after(Range, Id) const { return true; }
PendingGraph::History PendingGraph::history(std::span<const Id>) const { return {0, 0}; }
uint64_t PendingGraph::signature(std::span<const Id>) const { return 0; }
std::vector<uintptr_t> PendingGraph::pointer_binding(std::span<const Id>) const { return {}; }
std::shared_ptr<const void> PendingGraph::recipe(const char*, uint64_t) const { return nullptr; }
void PendingGraph::store_recipe(const char*, uint64_t, std::shared_ptr<const void>) {}
gwResult PendingGraph::replace(std::span<const Id>, std::unique_ptr<Action>) { return set_error(not_implemented("PendingGraph::replace")); }
const ActionInfo* PendingGraph::covered_by(Id) const { return nullptr; }
std::span<const PendingGraph::Id> PendingGraph::group(Id) const { return {}; }
gwResult PendingGraph::expand(Id, uint64_t) { return set_error(not_implemented("PendingGraph::expand")); }
gwResult PendingGraph::kill(std::span<const Id>, const char*) { return set_error(not_implemented("PendingGraph::kill")); }
}  // namespace gw::planner
