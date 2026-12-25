// spec.h - launch specifications: the input that gwref and gwrun share. No dependency on the engine or on the interpreter.
//
// One item per line, executed in order; '#' starts a comment. Items marked + extend the grammar of docs/ARCHITECTURE.md section 14.
//
//   buf NAME BYTES KIND SEED [PLACE]    KIND: zero u8 i32 i32s iota f32 f32x f64 f64x   (x: rich in NaN, Inf, subnormals, huge values)
//   bufhex NAME HEX [PLACE]             PLACE +: device (default) host managed malloc registered
//   arg buf NAME [BYTE_OFFSET]          parameters of the next launch, in order; an offset equal to the size of the buffer gives an end pointer
//   arg u32|s32|u64|s64 V | arg f32|f64 0xBITS
//   arg struct ITEM...                + one parameter passed by value; ITEM is TYPE:VALUE or buf:NAME[:BYTE_OFFSET], laid out as a C struct
//   shared BYTES                      + dynamic shared memory of the next launch
//   launch KERNEL GX GY GZ BX BY BZ
//   range KERNEL X Y Z                + exactly X*Y*Z threads, for kernels that use only the global index (gwLaunchRange)
//   copy DST DOFF SRC SOFF BYTES
//   free NAME                           a freed buffer is left out of the dump
//   global VAR OFFSET HEX             + write a module variable, in the order of the launches (cudaMemcpyToSymbol)
//   globalbuf VAR OFFSET NAME [BYTE_OFFSET]  + store the address of a buffer in a module variable
//   dumpglobal VAR                    + append the final contents of a module variable to the dump
//   hostwrite NAME OFFSET HEX         + the host itself writes into the buffer, after everything before it and before everything after it
//   sync                              + the host waits for everything
//   thread N ... join                 + the items after `thread N` are submitted by host thread N at the same time as those of the other threads. The program
//                                       must be such that the order between the threads does not matter
//
// The dump holds the remaining buffers in the order of their declaration, then the variables named by dumpglobal.
#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace gwspec {

struct SpecError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// Exit codes of gwref and gwrun.
enum ExitCode {
  kOk = 0,
  kError = 1,          // bad PTX, bad specification, unsupported construct
  kUsage = 2,
  kRace = 3,           // gwref only: the program has a data race
  kFault = 4,          // the program failed while running: bad address, trap, assertion, deadlock
  kWrongReport = 5,    // gwrun only: the engine used a relaxation that nobody allowed, or damaged memory next to a buffer
};

enum class Place { Device, Host, Managed, Malloc, Registered };

struct Buffer {
  std::string name;
  size_t bytes = 0;
  std::string kind = "zero";  // empty: `contents` holds the bytes
  uint64_t seed = 0;
  std::vector<uint8_t> contents;
  Place place = Place::Device;
  void fill(uint8_t* to) const;
};

// Bytes with addresses of buffers in them.
struct Pointer {
  size_t at;           // offset in the parameter block
  int buffer;          // index into Spec::buffers
  int64_t offset;
};
struct Parameters {
  std::vector<uint8_t> bytes;
  std::vector<size_t> starts;    // offset of each parameter
  std::vector<Pointer> pointers;
};

struct Step {
  enum class Kind { Allocate, Launch, Range, Copy, Free, SetGlobal, HostWrite, Sync, BeginThread, Join };
  Kind kind;
  int line;
  Step(Kind k, int l) : kind(k), line(l) {}
  int buffer = -1, source = -1;         // Allocate, Copy, Free, HostWrite, SetGlobal with an address
  size_t offset = 0, source_offset = 0, bytes = 0;
  std::string name;                     // kernel or module variable
  uint32_t grid[3] = {1, 1, 1}, block[3] = {1, 1, 1};
  uint32_t dynamic_shared = 0;
  Parameters params;
  std::vector<uint8_t> data;            // SetGlobal, HostWrite
  int thread = 0;                       // BeginThread
};

struct Spec {
  std::vector<Buffer> buffers;
  std::vector<Step> steps;
  std::vector<std::string> dumped_globals;
};

Spec parse(const std::string& text);
std::string read_file(const std::string& path);  // throws SpecError

// Lines of a batch file: PTX SPEC DUMP [OUTPUT], where OUTPUT receives what the program prints.
struct BatchItem {
  std::string ptx, spec, dump, output;
};
std::vector<BatchItem> read_batch(const std::string& path);

}  // namespace gwspec
