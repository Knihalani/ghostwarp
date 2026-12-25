// ledger_internal.h - private to src/runtime.
#pragma once
#include <cstdint>

#include "base/types.h"

namespace gw::rt {

// Anything may be read and written now, by an operation whose footprint is unknown. Works in every state, unlike Ledger::note_unknown. Leader only.
void ledger_note_everything();
// The host wants to read r: brings memory up to date, but leaves permissions to write alone that the host has. Leader only.
void ledger_materialise_for_host(Range r);
// The registration with this id is gone or has changed its extent: forget what is known about it. Any thread, also with the registry locked.
void ledger_abandon(uint64_t alloc_id);

}  // namespace gw::rt
