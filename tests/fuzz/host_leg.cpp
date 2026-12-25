// host_leg: the third opinion. Runs a kernel source that the host compiler has turned into a shared object, one fiber per GPU thread, so neither the PTX
// front end of clang nor any PTX interpreter is involved.  usage: host_leg KERNELS.so SPEC DUMP
#include <dlfcn.h>
#include <ucontext.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <vector>

#include "cuda_shim.h"
#include "oracle/spec.h"

HostThread* host_thread;

namespace {

constexpr size_t kStackBytes = 128 << 10;
constexpr u32 kWarp = 32;

enum class State { Running, AtBarrier, AtWarpOp, Finished };

struct Fiber {
  ucontext_t context;
  HostThread thread;
  State state;
  u32 value;  // what the lane contributes to a warp operation
  std::vector<char> stack = std::vector<char>(kStackBytes);
};

std::vector<Fiber> fibers;
size_t current;
ucontext_t scheduler;
std::function<void()> kernel;

void leave(State s) {
  fibers[current].state = s;
  swapcontext(&fibers[current].context, &scheduler);
}

void fiber_main() {
  kernel();
  leave(State::Finished);
}

// Warp operations take two steps: everybody shows its value, then everybody reads.
Fiber& lane(u32 warp, u32 k) { return fibers[warp * kWarp + k]; }

bool release(State waiting) {
  bool any = false;
  for (Fiber& f : fibers)
    if (f.state == waiting) f.state = State::Running, any = true;
  return any;
}

// Lets the lanes of each warp go whose lanes have all arrived.
bool release_warps() {
  bool any = false;
  for (size_t base = 0; base < fibers.size(); base += kWarp) {
    size_t end = std::min(fibers.size(), base + kWarp);
    size_t waiting = 0, elsewhere = 0;
    for (size_t i = base; i < end; ++i) {
      waiting += fibers[i].state == State::AtWarpOp;
      elsewhere += fibers[i].state == State::AtBarrier;
    }
    if (!waiting || elsewhere) continue;
    for (size_t i = base; i < end; ++i)
      if (fibers[i].state == State::AtWarpOp) fibers[i].state = State::Running;
    any = true;
  }
  return any;
}

void run_block(const u32* grid, const u32* block, const u32* id) {
  fibers.resize(size_t(block[0]) * block[1] * block[2]);
  for (u32 i = 0; i < fibers.size(); ++i) {
    Fiber& f = fibers[i];
    f.thread = {{i % block[0], i / block[0] % block[1], i / block[0] / block[1]}, {block[0], block[1], block[2]}, {id[0], id[1], id[2]},
                {grid[0], grid[1], grid[2]}, i % kWarp, i / kWarp};
    f.state = State::Running;
    getcontext(&f.context);
    f.context.uc_stack.ss_sp = f.stack.data();
    f.context.uc_stack.ss_size = f.stack.size();
    f.context.uc_link = nullptr;
    makecontext(&f.context, fiber_main, 0);
  }
  while (true) {
    bool progress = false;
    for (current = 0; current < fibers.size(); ++current) {
      if (fibers[current].state != State::Running) continue;
      progress = true;
      host_thread = &fibers[current].thread;
      swapcontext(&scheduler, &fibers[current].context);
    }
    if (progress || release_warps()) continue;
    for (Fiber& f : fibers)
      if (f.state == State::AtWarpOp) throw gwspec::SpecError("host leg: deadlock at a warp operation");
    if (!release(State::AtBarrier)) return;
  }
}

struct Memory {
  std::unique_ptr<uint8_t[]> storage;
  uint8_t* data = nullptr;
};

void* find(void* library, const std::string& name) {
  void* p = dlsym(library, name.c_str());
  if (!p) throw gwspec::SpecError("host leg: no symbol '" + name + "'");
  return p;
}

std::vector<uint8_t> run(void* library, const gwspec::Spec& spec) {
  using Kind = gwspec::Step::Kind;
  std::vector<Memory> memory(spec.buffers.size());
  auto address = [&](int buffer, size_t offset) { return memory[size_t(buffer)].data + offset; };
  for (const gwspec::Step& s : spec.steps) {
    switch (s.kind) {
      case Kind::Allocate: {
        const gwspec::Buffer& b = spec.buffers[size_t(s.buffer)];
        Memory& m = memory[size_t(s.buffer)];
        m.storage.reset(new uint8_t[b.bytes + 128]);
        m.data = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(m.storage.get()) + 63) & ~uintptr_t(63));
        b.fill(m.data);
        break;
      }
      case Kind::Launch: {
        auto call = reinterpret_cast<void (*)(const u8*)>(find(library, "call_" + s.name));
        alignas(16) uint8_t params[4096] = {};
        if (s.params.bytes.size() > sizeof params) throw gwspec::SpecError("host leg: too many parameters");
        std::copy(s.params.bytes.begin(), s.params.bytes.end(), params);
        for (const gwspec::Pointer& p : s.params.pointers) {
          uint8_t* a = address(p.buffer, size_t(p.offset));
          std::memcpy(params + p.at, &a, sizeof a);
        }
        kernel = [&] { call(params); };
        u32 id[3];
        for (id[2] = 0; id[2] < s.grid[2]; ++id[2])
          for (id[1] = 0; id[1] < s.grid[1]; ++id[1])
            for (id[0] = 0; id[0] < s.grid[0]; ++id[0]) run_block(s.grid, s.block, id);
        break;
      }
      case Kind::Copy: std::memcpy(address(s.buffer, s.offset), address(s.source, s.source_offset), s.bytes); break;
      case Kind::Free: memory[size_t(s.buffer)] = {}; break;
      case Kind::SetGlobal: {
        std::vector<uint8_t> data = s.data;
        if (s.source >= 0) {
          uint8_t* a = address(s.source, s.source_offset);
          std::memcpy(data.data(), &a, sizeof a);
        }
        std::memcpy(static_cast<uint8_t*>(find(library, s.name)) + s.offset, data.data(), data.size());
        break;
      }
      case Kind::HostWrite: std::memcpy(address(s.buffer, s.offset), s.data.data(), s.data.size()); break;
      case Kind::Range: throw gwspec::SpecError("host leg: 'range' is not supported");
      case Kind::Sync: case Kind::BeginThread: case Kind::Join: break;
    }
  }
  if (!spec.dumped_globals.empty()) throw gwspec::SpecError("host leg: 'dumpglobal' is not supported");
  std::vector<uint8_t> dump;
  for (size_t i = 0; i < memory.size(); ++i)
    if (memory[i].data) dump.insert(dump.end(), memory[i].data, memory[i].data + spec.buffers[i].bytes);
  return dump;
}

}  // namespace

void host_barrier() { leave(State::AtBarrier); }

u32 host_shuffle(u32 value, int source) {
  u32 warp = host_thread->warp;
  fibers[current].value = value;
  leave(State::AtWarpOp);
  u32 r = lane(warp, u32(source) & 31).value;
  leave(State::AtWarpOp);
  return r;
}

u32 host_ballot(bool p) {
  u32 warp = host_thread->warp, r = 0;
  fibers[current].value = p;
  leave(State::AtWarpOp);
  for (u32 k = 0; k < kWarp && warp * kWarp + k < fibers.size(); ++k)
    if (lane(warp, k).state != State::Finished) r |= lane(warp, k).value << k;
  leave(State::AtWarpOp);
  return r;
}

int main(int argc, char** argv) {
  if (argc != 4) return std::fprintf(stderr, "usage: host_leg KERNELS.so SPEC DUMP\n"), gwspec::kUsage;
  try {
    void* library = dlopen(argv[1], RTLD_NOW);
    if (!library) throw gwspec::SpecError(dlerror());
    std::vector<uint8_t> dump = run(library, gwspec::parse(gwspec::read_file(argv[2])));
    std::ofstream out(argv[3], std::ios::binary);
    out.write(reinterpret_cast<const char*>(dump.data()), std::streamsize(dump.size()));
    return out ? 0 : gwspec::kError;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return gwspec::kError;
  }
}
