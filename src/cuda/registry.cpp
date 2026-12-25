// Stub. Prototype: scratchpad ptx-cuda/src/{stub_cudart.cpp,fatbin.h}.
#include "cuda/registry.h"

namespace gw::cuda {
namespace { thread_local gwResult t_last = GW_OK; }
void** register_fat_binary(const FatWrapper* w) { return new void*(const_cast<FatWrapper*>(w)); }
void register_end(void**) {}
void unregister(void** h) { delete h; }
void register_function(void**, const void*, const char*) {}
void register_var(void**, void*, const char*, size_t, VarKind) {}
gwResult module_of(void**, gwModule*) { return GW_ERROR_NOT_IMPLEMENTED; }
gwResult last_error() { return t_last; }
void set_last_error(gwResult r) { t_last = r; }
std::string extract_ptx(const void*) { return {}; }
}  // namespace gw::cuda
