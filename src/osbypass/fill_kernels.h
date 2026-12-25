// fill_kernels.h - fills per instruction set. Private to src/osbypass. Included by files compiled for a higher ISA: declarations only.
#pragma once
#include <cstddef>
#include <cstdint>

namespace gw::os {
void fill_cached_avx2(char* d, uint32_t pattern, size_t n) noexcept;
void fill_stream_avx2(char* d, uint32_t pattern, size_t n) noexcept;
void fill_cached_avx512(char* d, uint32_t pattern, size_t n) noexcept;
void fill_stream_avx512(char* d, uint32_t pattern, size_t n) noexcept;
}  // namespace gw::os
