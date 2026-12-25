// Runs a launch specification (tests/oracle/spec.h) the way a CUDA program would: every item becomes a call of the CUDA runtime API. Compare gwrun.cpp, which
// does the same with the engine's own API.
#include "cuda_driver.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "oracle/spec.h"

namespace {

using gwspec::Place;
using gwspec::Step;

struct Symbol {
  const void* address;
  size_t bytes;
};
std::map<std::string, LaunchFunction>& kernels() {
  static std::map<std::string, LaunchFunction> all;
  return all;
}
std::map<std::string, Symbol>& variables() {
  static std::map<std::string, Symbol> all;
  return all;
}

struct Failure {
  int code;
  std::string message;
};

void check(cudaError_t e, const std::string& what) {
  if (e == cudaSuccess) return;
  const bool fault = e == cudaErrorIllegalAddress || e == cudaErrorAssert || e == cudaErrorLaunchFailure;
  throw Failure{fault ? gwspec::kFault : gwspec::kError, what + ": " + cudaGetErrorName(e) + ": " + cudaGetErrorString(e)};
}

class Program {
 public:
  explicit Program(const gwspec::Spec& spec) : spec_(spec), memory_(spec.buffers.size()) {}

  std::vector<uint8_t> run() {
    for (size_t i = 0; i < spec_.steps.size(); ++i) {
      if (spec_.steps[i].kind == Step::Kind::BeginThread) i = run_threads(i);
      else step(spec_.steps[i], nullptr);
    }
    check(cudaDeviceSynchronize(), "cudaDeviceSynchronize");
    return dump();
  }

 private:
  const gwspec::Spec& spec_;
  std::vector<uint8_t*> memory_;

  static std::string at(const Step& s) { return "specification line " + std::to_string(s.line); }

  Place place(int index) const { return spec_.buffers[size_t(index)].place; }

  uint8_t* address(int index, size_t offset, const std::string& where) const {
    if (!memory_[size_t(index)] && spec_.buffers[size_t(index)].bytes) throw Failure{gwspec::kError, where + ": the buffer is not allocated yet"};
    return memory_[size_t(index)] + offset;
  }

  static const Symbol& variable(const std::string& name, const std::string& where) {
    auto it = variables().find(name);
    if (it == variables().end()) throw Failure{gwspec::kError, where + ": no variable '" + name + "'"};
    return it->second;
  }

  void allocate(int index, const std::string& where) {
    const gwspec::Buffer& b = spec_.buffers[size_t(index)];
    void* p = nullptr;
    switch (b.place) {
      case Place::Device: check(cudaMalloc(&p, b.bytes), where + ": cudaMalloc"); break;
      case Place::Host: check(cudaMallocHost(&p, b.bytes), where + ": cudaMallocHost"); break;
      case Place::Managed: check(cudaMallocManaged(&p, b.bytes), where + ": cudaMallocManaged"); break;
      case Place::Malloc: p = std::malloc(b.bytes ? b.bytes : 1); break;
      case Place::Registered:
        p = std::aligned_alloc(4096, (b.bytes + 4096) / 4096 * 4096);
        check(cudaHostRegister(p, b.bytes, cudaHostRegisterDefault), where + ": cudaHostRegister");
        break;
    }
    memory_[size_t(index)] = static_cast<uint8_t*>(p);
    std::vector<uint8_t> contents(b.bytes);
    b.fill(contents.data());
    if (b.place == Place::Device) check(cudaMemcpy(p, contents.data(), b.bytes, cudaMemcpyHostToDevice), where + ": cudaMemcpy");
    else if (b.bytes) std::memcpy(p, contents.data(), b.bytes);
  }

  void free_buffer(int index, const std::string& where) {
    uint8_t* p = std::exchange(memory_[size_t(index)], nullptr);
    switch (place(index)) {
      case Place::Device:
      case Place::Managed: check(cudaFree(p), where + ": cudaFree"); break;
      case Place::Host: check(cudaFreeHost(p), where + ": cudaFreeHost"); break;
      case Place::Registered: check(cudaHostUnregister(p), where + ": cudaHostUnregister"); [[fallthrough]];
      case Place::Malloc:
        check(cudaDeviceSynchronize(), where + ": cudaDeviceSynchronize");
        std::free(p);
        break;
    }
  }

  void launch(const Step& s, cudaStream_t stream) {
    auto it = kernels().find(s.name);
    if (it == kernels().end()) throw Failure{gwspec::kError, at(s) + ": no kernel '" + s.name + "'"};
    // Aligned like the parameter block of a kernel: next_parameter() aligns addresses.
    alignas(64) unsigned char parameters[4096 + 64];
    if (s.params.bytes.size() > 4096) throw Failure{gwspec::kError, at(s) + ": more than 4096 bytes of parameters"};
    std::memcpy(parameters, s.params.bytes.data(), s.params.bytes.size());
    for (const gwspec::Pointer& p : s.params.pointers) {
      uint8_t* a = address(p.buffer, size_t(p.offset), at(s));
      std::memcpy(&parameters[p.at], &a, sizeof a);
    }
    // CUDA has no launch of an exact range: blocks of one thread come closest.
    it->second(dim3(s.grid[0], s.grid[1], s.grid[2]), dim3(s.block[0], s.block[1], s.block[2]), s.dynamic_shared, stream, parameters);
    check(cudaGetLastError(), at(s) + ": launch of '" + s.name + "'");
  }

  void step(const Step& s, cudaStream_t stream) {
    switch (s.kind) {
      case Step::Kind::Allocate: allocate(s.buffer, at(s)); break;
      case Step::Kind::Launch:
      case Step::Kind::Range: launch(s, stream); break;
      case Step::Kind::Copy:
        check(cudaMemcpyAsync(address(s.buffer, s.offset, at(s)), address(s.source, s.source_offset, at(s)), s.bytes, cudaMemcpyDefault, stream), at(s) + ": cudaMemcpyAsync");
        break;
      case Step::Kind::Free: free_buffer(s.buffer, at(s)); break;
      case Step::Kind::SetGlobal: {
        std::vector<uint8_t> data = s.data;
        if (s.source >= 0) {
          uint8_t* a = address(s.source, s.source_offset, at(s));
          std::memcpy(data.data(), &a, sizeof a);
        }
        check(cudaMemcpyToSymbol(variable(s.name, at(s)).address, data.data(), data.size(), s.offset, cudaMemcpyHostToDevice), at(s) + ": cudaMemcpyToSymbol");
        break;
      }
      case Step::Kind::HostWrite: {
        uint8_t* to = address(s.buffer, s.offset, at(s));
        if (place(s.buffer) == Place::Device) {
          check(cudaMemcpy(to, s.data.data(), s.data.size(), cudaMemcpyHostToDevice), at(s) + ": cudaMemcpy");
        } else {
          check(cudaDeviceSynchronize(), at(s) + ": cudaDeviceSynchronize");
          std::memcpy(to, s.data.data(), s.data.size());
        }
        break;
      }
      case Step::Kind::Sync: check(cudaDeviceSynchronize(), at(s) + ": cudaDeviceSynchronize"); break;
      case Step::Kind::BeginThread:
      case Step::Kind::Join: break;
    }
  }

  // Runs everything between the first `thread` and `join`; returns the index of the `join`. Every host thread has a stream of its own.
  size_t run_threads(size_t first) {
    std::map<int, std::vector<const Step*>> work;
    size_t i = first;
    for (int current = 0; spec_.steps[i].kind != Step::Kind::Join; ++i) {
      if (spec_.steps[i].kind == Step::Kind::BeginThread) current = spec_.steps[i].thread;
      else work[current].push_back(&spec_.steps[i]);
    }
    std::vector<std::thread> threads;
    std::vector<Failure> failures(work.size(), Failure{0, ""});
    size_t k = 0;
    for (auto& [id, steps] : work) {
      threads.emplace_back([this, &list = steps, &failure = failures[k++]] {
        try {
          cudaStream_t stream;
          check(cudaStreamCreate(&stream), "cudaStreamCreate");
          for (const Step* s : list) step(*s, stream);
          check(cudaStreamDestroy(stream), "cudaStreamDestroy");
        } catch (const Failure& f) {
          failure = f;
        }
      });
    }
    for (std::thread& t : threads) t.join();
    for (const Failure& f : failures)
      if (f.code) throw f;
    return i;
  }

  std::vector<uint8_t> dump() {
    std::vector<uint8_t> out;
    auto grow = [&out](size_t bytes) {
      out.resize(out.size() + bytes);
      return out.data() + out.size() - bytes;
    };
    for (size_t i = 0; i < memory_.size(); ++i) {
      const size_t bytes = spec_.buffers[i].bytes;
      if (!memory_[i] || !bytes) continue;
      if (place(int(i)) == Place::Device) check(cudaMemcpy(grow(bytes), memory_[i], bytes, cudaMemcpyDeviceToHost), "read buffer '" + spec_.buffers[i].name + "'");
      else std::memcpy(grow(bytes), memory_[i], bytes);
    }
    for (const std::string& name : spec_.dumped_globals) {
      const Symbol& v = variable(name, "dump");
      check(cudaMemcpyFromSymbol(grow(v.bytes), v.address, v.bytes, 0, cudaMemcpyDeviceToHost), "read variable '" + name + "'");
    }
    return out;
  }
};

}  // namespace

RegisterKernel::RegisterKernel(const char* name, LaunchFunction f) { kernels()[name] = f; }
RegisterVariable::RegisterVariable(const char* name, const void* symbol, size_t bytes) { variables()[name] = {symbol, bytes}; }

int main(int argc, char** argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: %s SPEC DUMP\n", argv[0]);
    return gwspec::kUsage;
  }
  try {
    gwspec::Spec spec = gwspec::parse(gwspec::read_file(argv[1]));
    std::vector<uint8_t> bytes = Program(spec).run();
    std::ofstream out(argv[2], std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!out) throw Failure{gwspec::kError, std::string("cannot write ") + argv[2]};
  } catch (const Failure& f) {
    std::fprintf(stderr, "%s\n", f.message.c_str());
    return f.code;
  } catch (const gwspec::SpecError& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return gwspec::kError;
  }
  return 0;
}
