// Stub that knows nothing: every version is 0 ("changed"), no facts, no shadows. Correct, useless.
#include "runtime/ledger.h"

#include <atomic>

namespace gw::rt {
Ledger& Ledger::get() { static Ledger l; return l; }
uint64_t Ledger::version(Range) const { return 0; }
void Ledger::note_write(Range, bool) {}
void Ledger::note_free(Range) {}
bool Ledger::idle() const { return true; }
void Ledger::note_unknown() {}
void Ledger::begin_host_write(Range) {}
std::shared_ptr<const void> Ledger::find(const FactKey&) const { return nullptr; }
void Ledger::put(const FactKey&, std::shared_ptr<const void>, size_t) {}
uint32_t Ledger::new_kind(const char*) { static std::atomic<uint32_t> n{0}; return ++n; }
void Ledger::set_shadow(std::shared_ptr<Shadow> s) { s->materialise(); }
std::shared_ptr<Ledger::Shadow> Ledger::shadow(Range) const { return nullptr; }
void Ledger::watch(Range range, std::shared_ptr<Watch> w) { w->before_change(range); }
void Ledger::materialise(Range) {}
Ledger::Counters Ledger::counters() const { return {}; }
}  // namespace gw::rt
