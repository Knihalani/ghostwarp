// workloads.h - what is measured. A workload is a set of buffers, a sequence of launches for the engine, and baselines that compute the same result.
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace bench {

// Kernel parameters. The engine takes them packed at their natural alignment, OpenCL one by one.
class Arguments {
 public:
  struct Entry {
    size_t offset, bytes;
    bool is_pointer;
  };
  template <class T>
  Arguments& operator<<(const T& v) {
    size_t at = (bytes.size() + alignof(T) - 1) / alignof(T) * alignof(T);
    bytes.resize(at + sizeof(T));
    std::memcpy(&bytes[at], &v, sizeof(T));
    entries.push_back({at, sizeof(T), std::is_pointer_v<T>});
    return *this;
  }
  std::vector<uint8_t> bytes;
  std::vector<Entry> entries;
};

struct Launch {
  std::string kernel;
  std::array<uint32_t, 3> grid, block;
  Arguments arguments;
  bool needs_block = false;       // the kernel depends on the block size; otherwise OpenCL may choose its own
};

struct Variant {
  std::string name;               // scalar, omp, OpenBLAS ...
  std::function<void()> run;
};

struct Buffer {
  std::shared_ptr<void> data;
  size_t bytes;
};

// A result to compare with the scalar reference. Floats: largest difference relative to the largest magnitude of the array; integers: share of elements that
// differ. 0: equal bits.
struct Output {
  const void* data;
  size_t count;
  bool is_float;
  double tolerance;
};

struct Workload {
  std::string name, size, item;   // item: what is counted, "cell updates"
  double items = 0;
  double fp32_operations = 0, int32_operations = 0;
  double bytes = 0;               // distinct bytes that every launch has to touch, summed over the launches
  std::vector<Buffer> buffers;
  std::vector<Launch> launches;   // followed by one synchronisation
  std::vector<Variant> baselines; // the first one is the scalar reference
  std::function<void()> prepare;  // before every sample: resets or changes the input. May be empty. Without it, a sample may start where the last one ended
  std::vector<Output> outputs;
};

using Allocator = std::function<std::shared_ptr<void>(size_t bytes)>;

struct Recipe {
  const char* name;
  std::vector<long> sizes;        // the first one is quick: for tests
  Workload (*make)(long size, const Allocator&);
};
const std::vector<Recipe>& recipes();

// Huge pages, touched by the threads that will use them. Consecutive buffers start at different offsets within a page: otherwise stores to one block
// loads from another (4K aliasing), and a baseline loses for no reason of its own.
std::shared_ptr<void> allocate_coloured(size_t bytes);

}  // namespace bench
