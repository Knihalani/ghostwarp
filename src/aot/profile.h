// profile.h - which launches a program really makes, remembered between runs. No LLVM.
//
// A small file next to the code cache, one per program, mapped shared: noting a launch is a few plain memory writes, no system call, and survives a crash. The next
// run starts compiling specialised variants before the first launch asks for them, and `gwaot --profile` (gwcc --profile-use) puts them into the executable.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "base/abi.h"
#include "base/kernel_info.h"
#include "jit/backend.h"

namespace gw::aot {

struct LaunchRecord {                // one per (kernel, block, dynamic shared memory, contract)
  static constexpr uint32_t kSlots = 18;
  uint64_t kernel = 0;               // content hash; 0 = free. Written last
  uint64_t launches = 0;             // noted, not made: callers sample
  uint64_t threads = 0, nanoseconds = 0;
  uint32_t block[3] = {}, dynamic_shared = 0, contract = 0;
  uint32_t grid_least[3] = {}, grid_most[3] = {};
  uint32_t constant = 0;             // bit s: slot s had the value slot[s] in every noted launch
  uint64_t slot[kSlots] = {};
  uint32_t slots = 0, reserved[3] = {};
};
static_assert(sizeof(LaunchRecord) == 240);

class Profile {
 public:
  // Null if the file cannot be used. dir: cache_directory(). source: what identifies the program, ImageHeader::source.
  static std::unique_ptr<Profile> open(const std::string& dir, uint64_t source, bool create);
  static std::unique_ptr<Profile> open_file(const std::string& path, bool create);
  ~Profile();

  // Thread-safe, tens of ns. Meant for the slow launch path and for one launch in 2^n on the fast one. Racing notes may lose a count, never damage a record.
  // slots: as load_slots() returns them. nanoseconds: 0 if not measured.
  void note(uint64_t kernel_content, const KernelInfo& k, const GwLaunch& launch, uint32_t contract, const uint64_t* slots, uint64_t nanoseconds);
  std::vector<LaunchRecord> records() const;  // most time first, then most launches

 private:
  Profile() = default;
  struct Table;
  Table* table_ = nullptr;
};

// What a record justifies: constant block, constant grid if it never changed, and guards on integer slots that never changed. Pointers stay free: they change from
// run to run. Empty guards and zero dimensions mean that nothing beyond a general variant is worth having.
struct Specialisation { Dim3 grid{0, 0, 0}, block{0, 0, 0}; std::vector<jit::Guard> guards; };
bool worth_specialising(const LaunchRecord& r);  // 8 launches or 20 ms
Specialisation specialise(const LaunchRecord& r, const KernelInfo& k);

}  // namespace gw::aot
