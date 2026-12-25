// experiment.h - runs a kernel in the interpreter and as machine code of its lowered form, on copies of the same data.
#pragma once
#include <cstring>
#include <string>
#include <vector>

#include "interp/interp.h"
#include "ptx/frontend.h"

namespace gwt {

struct Launch {
  gw::Dim3 grid{1, 1, 1}, block{1, 1, 1};
  uint32_t dynamic_shared = 0;       // bytes
};

// One argument: a value, or memory whose address is passed.
struct Argument {
  std::vector<char> bytes;
  bool is_buffer = false;

  template <class T> static Argument value(T v) {
    Argument a;
    a.bytes.resize(sizeof v);
    std::memcpy(a.bytes.data(), &v, sizeof v);
    return a;
  }
  template <class T> static Argument buffer(const std::vector<T>& v) {
    Argument a;
    a.is_buffer = true;
    a.bytes.resize(v.size() * sizeof(T));
    if (!v.empty()) std::memcpy(a.bytes.data(), v.data(), a.bytes.size());
    return a;
  }
};

struct Outcome {
  std::string error;                 // empty if the launch completed
  gwResult code = GW_OK;        // of the interpreter
  std::vector<std::vector<char>> buffers;  // contents afterwards, one per argument (empty for values)
  uint64_t steps = 0;                // of the interpreter

  template <class T> std::vector<T> read(size_t argument) const {
    std::vector<T> r(buffers[argument].size() / sizeof(T));
    std::memcpy(r.data(), buffers[argument].data(), r.size() * sizeof(T));
    return r;
  }
};

class Experiment {
 public:
  explicit Experiment(std::string_view ptx);  // a failure to parse is a test failure
  explicit operator bool() const { return source_ != nullptr; }
  const gw::ptx::Source& source() const { return *source_; }

  Outcome interpret(const std::string& kernel, const Launch& launch, const std::vector<Argument>& arguments);
  Outcome execute(const std::string& kernel, const Launch& launch, const std::vector<Argument>& arguments, bool optimise = true);
  // Both, and expects the same bytes everywhere. Returns the outcome of the interpreter.
  Outcome compare(const std::string& kernel, const Launch& launch, const std::vector<Argument>& arguments);

 private:
  struct Prepared;
  std::shared_ptr<const gw::ptx::Source> source_;
};

}  // namespace gwt
