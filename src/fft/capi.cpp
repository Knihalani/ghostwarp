#include "fft/fft.h"
#include "fft/gwfft.h"

// gwFftPlan is gw::fft::Plan under another name.
namespace {
gw::fft::Plan* cpp(gwFftPlan* p) { return reinterpret_cast<gw::fft::Plan*>(p); }
const gw::fft::Plan* cpp(const gwFftPlan* p) { return reinterpret_cast<const gw::fft::Plan*>(p); }
static_assert(int(gw::fft::Type::Z2D) == GW_FFT_Z2D && int(gw::fft::Type::R2C) == GW_FFT_R2C && int(gw::fft::Type::Z2Z) == GW_FFT_Z2Z);
}  // namespace

extern "C" {
gwResult gwFftPlanMany(gwFftPlan** out, uint32_t rank, const int64_t* n, const int64_t* inembed, int64_t istride, int64_t idist, const int64_t* onembed, int64_t ostride,
                       int64_t odist, uint32_t type, int64_t batch) {
  if (!out || type > GW_FFT_Z2D) return GW_ERROR_INVALID_VALUE;
  gw::fft::Plan* p = nullptr;
  const gwResult r = gw::fft::plan_many(&p, rank, n, inembed, istride, idist, onembed, ostride, odist, gw::fft::Type(type), batch);
  *out = reinterpret_cast<gwFftPlan*>(p);
  return r;
}
void gwFftDestroy(gwFftPlan* p) { gw::fft::destroy(cpp(p)); }
size_t gwFftScratchBytes(const gwFftPlan* p) { return gw::fft::scratch_bytes(cpp(p)); }
void gwFftSpans(const gwFftPlan* p, int in_place, size_t* in_bytes, size_t* out_bytes) { gw::fft::span_bytes(cpp(p), in_place != 0, in_bytes, out_bytes); }
gwResult gwFftExec(const gwFftPlan* p, const void* in, void* out, int inverse, void* scratch, size_t scratch_bytes) {
  return gw::fft::exec(cpp(p), in, out, inverse != 0, scratch, scratch_bytes);
}
}
