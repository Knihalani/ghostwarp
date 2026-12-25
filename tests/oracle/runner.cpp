#include "runner.h"

#include <cstdlib>
#include <cstring>
#include <utility>

#include "planted_bugs.h"

namespace gwref {

namespace {

using gwspec::Step;

class Runner {
 public:
  Runner(Module& module, const gwspec::Spec& spec, const Options& options) : spec_(spec), machine_(module), memory_(spec.buffers.size()) {
    machine_.options = options;
    machine_.print = [this](const std::string& s) { result_.printed += s; };
  }

  RunResult run() {
    for (size_t i = 0; i < spec_.steps.size(); ++i) {
      if (swaps_with_next(i)) {  // only with a planted bug
        step(i + 1);
        step(i++);
      } else {
        step(i);
      }
    }
    for (size_t i = 0; i < spec_.buffers.size(); ++i)
      if (memory_[i]) result_.dump.insert(result_.dump.end(), memory_[i].get(), memory_[i].get() + spec_.buffers[i].bytes);
    for (const std::string& name : spec_.dumped_globals) {
      const Variable& v = variable(name);
      result_.dump.insert(result_.dump.end(), v.storage, v.storage + v.bytes);
    }
    result_.stats = std::move(machine_.stats);
    return std::move(result_);
  }

 private:
  struct Release {
    void operator()(uint8_t* p) const { std::free(p); }
  };
  const gwspec::Spec& spec_;
  Machine machine_;
  std::vector<std::unique_ptr<uint8_t, Release>> memory_;  // by buffer; null before `buf` and after `free`
  RunResult result_;

  // State of the planted bugs.
  std::unordered_map<std::string, Dim3> first_grid_;
  std::unordered_map<std::string, std::vector<uint8_t>> first_params_;
  std::string last_launch_;
  std::vector<std::function<void()>> delayed_;

  const Variable& variable(const std::string& name) const {
    auto it = machine_.module.variables.find(name);
    if (it == machine_.module.variables.end() || !it->second.storage) throw Error("no module variable '" + name + "'");
    return it->second;
  }

  uint64_t address(int buffer, int64_t offset) const {
    const auto& b = spec_.buffers[size_t(buffer)];
    if (!memory_[size_t(buffer)]) throw Error("buffer '" + b.name + "' is used before it is allocated");
    if (planted(Bug::EndPointer) && b.bytes && size_t(offset) == b.bytes) offset = 0;
    return uint64_t(memory_[size_t(buffer)].get()) + uint64_t(offset);
  }

  void allocate(const Step& s) {
    // A gap behind each buffer keeps end pointers out of the next one.
    constexpr size_t kAlign = 256;
    const gwspec::Buffer& b = spec_.buffers[size_t(s.buffer)];
    auto* p = static_cast<uint8_t*>(std::aligned_alloc(kAlign, (b.bytes + 2 * kAlign - 1) / kAlign * kAlign));
    if (!p) throw Error("out of memory for buffer '" + b.name + "'");
    b.fill(p);
    memory_[size_t(s.buffer)].reset(p);
    if (b.bytes) machine_.add_region(p, b.bytes, b.name);
  }

  void set_global(const Step& s) {
    const Variable& v = variable(s.name);
    std::vector<uint8_t> data = s.data;
    if (s.source >= 0) {
      uint64_t a = address(s.source, int64_t(s.source_offset));
      std::memcpy(data.data(), &a, 8);
    }
    if (s.offset + data.size() > v.bytes) throw Error("write outside module variable '" + s.name + "'");
    auto store = [at = v.storage + s.offset, data] { std::memcpy(at, data.data(), data.size()); };
    if (planted(Bug::StaleConstant)) delayed_.push_back(store);
    else store();
  }

  void launch(const Step& s) {
    Dim3 grid{s.grid[0], s.grid[1], s.grid[2]}, block{s.block[0], s.block[1], s.block[2]};
    std::vector<uint8_t> params = s.params.bytes;
    if (planted(Bug::StaleScalar)) params = first_params_.emplace(s.name, params).first->second;
    if (planted(Bug::ShortStruct)) forget_struct_tails(s, params);
    for (const gwspec::Pointer& p : s.params.pointers) {
      uint64_t a = address(p.buffer, p.offset);
      std::memcpy(&params[p.at], &a, 8);
    }
    if (planted(Bug::StaleGrid)) {
      Dim3 first = first_grid_.emplace(s.name, grid).first->second;
      if (first.volume() <= grid.volume()) grid = first;
    }
    if (planted(Bug::ElideRepeat)) {
      std::string key = s.name + std::string(params.begin(), params.end()) + std::to_string(grid.volume());
      if (std::exchange(last_launch_, key) == key) return;
    }
    machine_.launch(s.name, grid, block, params, s.dynamic_shared);
    for (auto& f : std::exchange(delayed_, {})) f();
  }

  static void forget_struct_tails(const Step& s, std::vector<uint8_t>& params) {
    for (size_t k = 0; k < s.params.starts.size(); ++k) {
      size_t begin = s.params.starts[k] + 16, end = k + 1 < s.params.starts.size() ? s.params.starts[k + 1] : params.size();
      for (size_t i = begin; i < end; ++i) params[i] = 0;
    }
  }

  void host_write(const Step& s) {
    auto store = [to = reinterpret_cast<uint8_t*>(address(s.buffer, int64_t(s.offset))), &data = s.data] { std::memcpy(to, data.data(), data.size()); };
    if (planted(Bug::LostHostWrite)) delayed_.push_back(store);
    else store();
  }

  void step(size_t i) {
    const Step& s = spec_.steps[i];
    switch (s.kind) {
      case Step::Kind::Allocate: return allocate(s);
      case Step::Kind::Launch:
      case Step::Kind::Range:
        if (planted(Bug::PartialOverwrite) && overwritten_later(i)) return;
        if (planted(Bug::EarlyFree) && next_is(i, Step::Kind::Free)) recycle(spec_.steps[i + 1].buffer);
        return launch(s);
      case Step::Kind::Copy: {
        void *to = reinterpret_cast<void*>(address(s.buffer, int64_t(s.offset))), *from = reinterpret_cast<void*>(address(s.source, int64_t(s.source_offset)));
        std::memcpy(to, from, s.bytes);
        return;
      }
      case Step::Kind::Free:
        machine_.remove_region(memory_[size_t(s.buffer)].get());
        memory_[size_t(s.buffer)].reset();
        return;
      case Step::Kind::SetGlobal: return set_global(s);
      case Step::Kind::HostWrite: return host_write(s);
      case Step::Kind::Sync:
      case Step::Kind::BeginThread:  // threads are independent of each other, so any order will do
      case Step::Kind::Join: return;
    }
  }

  // ---- planted bugs that need to look ahead ----
  bool next_is(size_t i, Step::Kind kind) const { return i + 1 < spec_.steps.size() && spec_.steps[i + 1].kind == kind; }
  bool is_launch(size_t i) const { return i < spec_.steps.size() && spec_.steps[i].kind == Step::Kind::Launch; }

  bool swaps_with_next(size_t i) const {
    return planted(Bug::EarlyCopy) && is_launch(i) && next_is(i, Step::Kind::Copy);
  }

  void recycle(int buffer) { std::memset(memory_[size_t(buffer)].get(), 0, spec_.buffers[size_t(buffer)].bytes); }

  bool overwritten_later(size_t i) const {
    if (!is_launch(i) || !is_launch(i + 1)) return false;
    const auto &a = spec_.steps[i].params.pointers, &b = spec_.steps[i + 1].params.pointers;
    return !a.empty() && !b.empty() && a[0].buffer == b[0].buffer && a[0].offset == b[0].offset;
  }
};

}  // namespace

RunResult run_spec(Module& module, const gwspec::Spec& spec, const Options& options) { return Runner(module, spec, options).run(); }

}  // namespace gwref
