// env.h - every environment variable the engine reads. FROZEN CONTRACT. docs/ARCHITECTURE.md section 13 lists them by topic.
//
// Read once, on first use of config(). Unknown GW_* variables and unparsable values produce one warning each. No module may call
// getenv() for a GW_* name itself. Tests in the same process change behaviour through config_for_tests().
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace gw {

struct Config {
  // Execution
  uint32_t threads = 0;            // GW_THREADS      worker slots including the host thread; 0 = cpu().slots (one per usable physical core)
  double spin_us = 20;             // GW_SPIN_US      idle workers spin (then yield) this long before sleeping, x50 before futex
  bool pin = false;                // GW_PIN          1: pin workers to cores. For dedicated machines only: processes that pin to the same cores fight
  bool eager = false;              // GW_EAGER        1: no deferral, every operation runs at submission; planner passes see one op at a time
  bool lazy_sync = false;          // GW_LAZY_SYNC    1: gwDeviceSync may return before device-only memory has been computed
  uint32_t devices = 1;            // GW_DEVICES      devices reported to CUDA programs; all share one pool and memory
  // Accuracy
  uint32_t contract = 0;           // GW_CONTRACT     comma list: exact,fma,approx,fp32faithful,reassoc,bf16,spectral,algebraic,tolerance,ftz,all,
                                   //                 or a number
  // Compilation
  std::string isa;                 // GW_ISA          generic|avx2|avx512base|avx512|amx: cap the instruction set ("" = best)
  bool amx = true;                 // GW_AMX          0: never touch tiles
  uint32_t width = 0;              // GW_WIDTH        128|256|512: force the vector width of generated code
  uint32_t jam = 0;                // GW_JAM          1..8: force the number of interleaved vectors
  int32_t variant = -1;            // GW_VARIANT      force tuner variant number n (modulo the number proposed)
  std::string backend;             // GW_BACKEND      wfv|reform|tier0|scalar|interp: force one back end ("" = choose)
  bool tune = true;                // GW_TUNE         0: never race variants
  bool background = true;          // GW_BACKGROUND   0: compile better variants synchronously (deterministic tests)
  std::string cache_dir;           // GW_CACHE        directory of the on-disk code cache; "" = $XDG_CACHE_HOME/ghostwarp; "off" = none
  bool strict = false;             // GW_STRICT       1: a back end failure is an error instead of a fallback
  std::string clang;               // GW_CLANG        clang used by gwcc and NVRTC ("" = search PATH for clang++-18, clang++)
  // Planner
  std::string passes;              // GW_PASSES       comma list; "-name" disables, "+name" enables an off-by-default pass, "none" disables all, "only:a,b"
  uint32_t check = 0;              // GW_CHECK        0 off; n: re-run 1/n of planner decisions through the plain path and compare. 1 also disables the inline fast path
  // Memory
  uint64_t mem_limit = 0;          // GW_MEM_LIMIT    bytes (suffix K, M, G); 0 = 75% of RAM
  bool guard = false;              // GW_GUARD        1: allocations end at an unmapped page, fresh memory is filled with 0xA5
  // Testing
  uint32_t chunk = 0;              // GW_CHUNK        force the number of blocks per chunk
  uint64_t sched_seed = 0;         // GW_SCHED_SEED   nonzero: random chunk order and random steals
  // Observation
  int log = 1;                     // GW_LOG          0 silent, 1 warnings, 2 decisions, 3 everything
  bool profile = false;            // GW_PROFILE      1: per-launch reports and per-kernel totals, table at exit
  std::string trace;               // GW_TRACE        file: Chrome trace JSON written at exit
  std::string dump_dir;            // GW_DUMP         directory: PTX, canonical IR, vector IR and assembly of every compile
};

const Config& config();
// Parses "NAME=value" the way config() would. Returns false and fills *why if the name or value is bad.
bool config_set(Config& c, std::string_view name, std::string_view value, std::string* why);
// Mutable access for tests. Only before the subsystem that reads the value has started, or with everything quiescent.
Config& config_for_tests();

// Bits for GW_CONTRACT, or nullopt-like failure (returns false).
bool parse_contract(std::string_view text, uint32_t* bits);
std::string contract_string(uint32_t bits);  // "exact" or "fma,reassoc"

}  // namespace gw
