// host.h - what cpu() found out about this machine, remembered until the next boot. No LLVM.
//
// Detection is slow for a process that wants to be done in a millisecond: CPUID leaves the virtual machine, cache sizes and topology are read from many small files,
// and the TSC is calibrated against the clock for 2 ms. The answers do not change between two processes. So the first one writes them to memory-backed storage and the
// others read 4 KB.
//
// An entry is used only if all of this still matches: CPUID leaves 1 and 7 (without the parts that name the logical CPU), the operating system's XCR0, the affinity
// mask, GW_THREADS, and the text of /proc/self/cgroup. A CPU quota that changes while the machine runs is noticed after at most ten minutes.
// GW_CACHE=off turns the file off.
#pragma once
#include <string>

#include "base/cpu.h"

namespace gw::aot {

// Fills *out from the file. false: nothing usable there; then detect and call remember_host(). Requests the permission to use AMX tiles if the entry has them, as
// detection does.
bool recall_host(CpuCaps* out);
void remember_host(const CpuCaps& c);

// Frequency of the TSC as the kernel calibrated it at boot, read from the self-monitoring page of a dummy perf event (documented in perf_event.h: time_mult and
// time_shift). Takes microseconds where measuring takes milliseconds. 0 if the system does not allow perf events or the TSC is not usable as a clock.
double kernel_tsc_ghz();

// For tests: another file. "" = the default, $XDG_RUNTIME_DIR/ghostwarp.host or /dev/shm/ghostwarp.<uid>.host.
void set_host_file(std::string path);

}  // namespace gw::aot
