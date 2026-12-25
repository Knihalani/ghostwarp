// shim.h - what the libraries of this module share beyond the frozen registry.h: argument layouts of kernels, device variables, relocatable device code.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

#include "cuda/registry.h"

namespace gw::cuda {

// How the arguments of a host stub are packed. Immutable once published, never freed.
struct StubLayout {
  struct Param { uint32_t offset, bytes; };
  std::atomic<const void*> key{nullptr};  // the stub; null after its fat binary has been unregistered
  gwFunction function = nullptr;
  uint32_t nwords = 0;                    // size of the parameter block in 8-byte words
  std::vector<Param> params;

  // args[i] points at argument i, as in cudaLaunchKernel. Padding becomes zero.
  void pack(void* const* args, uint64_t* image) const {
    std::memset(image, 0, size_t(nwords) * 8);
    for (size_t i = 0; i < params.size(); i++) std::memcpy(reinterpret_cast<char*>(image) + params[i].offset, args[i], params[i].bytes);
  }
};

// Loads the device code if necessary. GW_ERROR_INVALID_DEVICE_FUNCTION: the address is no registered host stub.
gwResult layout_of(const void* stub, const StubLayout** out);
// Device storage and size of a registered variable, by the address of its host shadow.
gwResult variable_of(const void* shadow, void** storage, size_t* bytes);

// Host memory [begin, end) holds the shadows of __managed__ variables. Called before the variables are registered.
void register_managed_section(const void* begin, const void* end);
// Another image of the same program (-fgpu-rdc). Before register_end.
void add_image(void** handle, const FatWrapper* w);

// Makes the end of the process wait for submitted work and background compilation, before any static object is destroyed. After that the exit handlers that
// clang generates do nothing. Has an effect only on the main thread: call it wherever that thread is sure to come by. register_end does.
void watch_for_exit();

// cudaError_t / CUresult value of an engine result.
inline int public_error(gwResult r) { return r < 10000 ? int(r) : int(GW_ERROR_UNKNOWN); }

}  // namespace gw::cuda
