// layers.cpp - interim.
#include "ghostwarp/dense.h"

namespace gw::dense {
Status gemm_batch(const BatchDesc&) { return Status::NOT_IMPLEMENTED; }
Status gemm_u32(int64_t, int64_t, int64_t, const uint32_t*, int64_t, int64_t, const uint32_t*, int64_t, int64_t, uint32_t*, int64_t, int64_t, bool, void*, size_t) { return Status::NOT_IMPLEMENTED; }
size_t gemm_u32_workspace(int64_t, int64_t, int64_t) { return 0; }
Status pack_weights_s8(PackedMatrix*, void*, size_t, int64_t, int64_t, const int8_t*, int64_t, const float*, const float*) { return Status::NOT_IMPLEMENTED; }
size_t packed_weights_s8_bytes(int64_t, int64_t) { return 0; }
Status linear_bf16(const PackedMatrix&, const uint16_t*, int64_t, float*, int64_t, int64_t, EpilogueFn, void*) { return Status::NOT_IMPLEMENTED; }
Status linear_u8s8(const PackedMatrix&, const uint8_t*, int64_t, const QuantRow*, float*, int64_t, int64_t, EpilogueFn, void*) { return Status::NOT_IMPLEMENTED; }
size_t packed_conv_bytes(const ConvDesc&) { return 0; }
Status pack_conv(PackedMatrix*, void*, size_t, const ConvDesc&, const float*, const float*) { return Status::NOT_IMPLEMENTED; }
size_t conv2d_workspace(const ConvDesc&, int64_t, int64_t) { return 0; }
Status conv2d(const ConvDesc&, const PackedMatrix&, const void*, int64_t, int64_t, int64_t, float*, void*, size_t, EpilogueFn, void*) { return Status::NOT_IMPLEMENTED; }
size_t kv_bytes(int64_t, int64_t, int64_t) { return 0; }
Status kv_append(KVCache&, int64_t, int64_t, const float*, const float*) { return Status::NOT_IMPLEMENTED; }
Status attention(const AttnDesc&, const KVCache&, const float*, int64_t, float*, int64_t) { return Status::NOT_IMPLEMENTED; }
}  // namespace gw::dense
