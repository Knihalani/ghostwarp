// copy_kernels.h - one set of routes per instruction set. Private to src/osbypass. Included by files compiled for a higher ISA: declarations only.
#pragma once
#include <cstddef>
#include <cstdint>

namespace gw::os {
void copy_cached_avx2(char* d, const char* s, size_t n) noexcept;
void copy_stream_avx2(char* d, const char* s, size_t n) noexcept;
void fill_cached_avx2(char* d, uint32_t pattern, size_t n) noexcept;
void fill_stream_avx2(char* d, uint32_t pattern, size_t n) noexcept;
void copy_cached_avx512(char* d, const char* s, size_t n) noexcept;
void copy_stream_avx512(char* d, const char* s, size_t n) noexcept;
void copy_far_avx512(char* d, const char* s, size_t n) noexcept;
void fill_cached_avx512(char* d, uint32_t pattern, size_t n) noexcept;
void fill_stream_avx512(char* d, uint32_t pattern, size_t n) noexcept;
}  // namespace gw::os
