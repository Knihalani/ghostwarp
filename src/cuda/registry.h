// registry.h - CUDA registration state shared by the runtime, driver and NVRTC faces of the shim. FROZEN CONTRACT. Module: cuda.
//
// libcudart.so.12, libcuda.so.1 and libnvrtc.so.12 are built from this module on top of the public C API; they contain no engine code. Error
// codes are passed through unchanged (gwResult values below 10000 are cudaError_t values); codes from 10000 up become cudaErrorUnknown.
#pragma once
#include <cstdint>
#include <string>

#include "ghostwarp/ghostwarp.h"

namespace gw::cuda {

// __cudaRegisterFatBinary data: { 0x466243b1, version, image, null }.
struct FatWrapper { int magic, version; const void* image; void* reserved; };
inline constexpr int kFatMagic = 0x466243b1;

// Handle for a fat binary; parsed lazily (at the first launch or lookup, or in register_end if it has registered variables).
void** register_fat_binary(const FatWrapper* w);
void register_end(void** handle);
void unregister(void** handle);
void register_function(void** handle, const void* host_stub, const char* device_name);
enum class VarKind : uint8_t { Global, Constant, Managed };
void register_var(void** handle, void* host_shadow, const char* device_name, size_t size, VarKind kind);  // host shadow = device storage

gwResult module_of(void** handle, gwModule* out);     // forces the load
gwResult last_error();                                // cudaGetLastError semantics are built on this
void set_last_error(gwResult r);

// PTX text inside a fat binary, decompressed if needed; empty if there is none. Pure function.
std::string extract_ptx(const void* fatbin);

}  // namespace gw::cuda
