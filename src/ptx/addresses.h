// addresses.h - makes the root of every address visible.
//
// PTX computes addresses with 64-bit integers. This pass rewrites
//     inttoptr (add (add %param, %x), 8)      to      gep (inttoptr %param), (add %x, 8)
// for every load, store, atomic and call argument, looking through phis and selects whose inputs all start from the same root, so that a
// pointer stepping through an array in a loop becomes base + changing offset. Roots are, best first: %shared, private and module variables;
// values loaded from the parameter block; other loaded or returned values. Constant-offset loads from the parameter block are moved to the entry
// block and merged on the way.
//
// lower() has run it. Whoever inlines functions afterwards should run it again: only then do addresses that were passed as arguments show
// where they come from.
#pragma once

namespace llvm { class Function; }

namespace gw::ptx {

// Returns true if anything changed. Works on any function of the canonical form; `f` may be a kernel or a device function.
bool rebuild_addresses(llvm::Function& f);

}  // namespace gw::ptx
