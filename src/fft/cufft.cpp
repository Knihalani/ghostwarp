// libcufft: argument checking, handles and stream order. Uses only the public C API (ghostwarp.h, gwfft.h), so the transforms run on the engine's threads.
#include "fft/cufft.h"

#include <memory>
#include <mutex>
#include <vector>

#include "fft/gwfft.h"

namespace {

struct Handle {
  gwFftPlan* plan = nullptr;
  cufftType type = CUFFT_C2C;
  gwStream stream = nullptr;
  void* work = nullptr;
  ~Handle() { gwFftDestroy(plan); }
};

std::mutex g_mu;
std::vector<std::shared_ptr<Handle>>& table() { static auto* t = new std::vector<std::shared_ptr<Handle>>; return *t; }
std::shared_ptr<Handle> find(cufftHandle h) {
  std::lock_guard g(g_mu);
  return h >= 0 && size_t(h) < table().size() ? table()[size_t(h)] : nullptr;
}

// gwFftType has the order of gw::fft::Type.
bool to_type(cufftType t, uint32_t* out) {
  switch (t) {
    case CUFFT_C2C: *out = GW_FFT_C2C; return true;
    case CUFFT_R2C: *out = GW_FFT_R2C; return true;
    case CUFFT_C2R: *out = GW_FFT_C2R; return true;
    case CUFFT_Z2Z: *out = GW_FFT_Z2Z; return true;
    case CUFFT_D2Z: *out = GW_FFT_D2Z; return true;
    case CUFFT_Z2D: *out = GW_FFT_Z2D; return true;
  }
  return false;
}

cufftResult from_gw(gwResult r) {
  return r == GW_OK ? CUFFT_SUCCESS : r == GW_ERROR_OUT_OF_MEMORY ? CUFFT_ALLOC_FAILED : r == GW_ERROR_INVALID_VALUE ? CUFFT_INVALID_SIZE : CUFFT_INTERNAL_ERROR;
}

cufftResult make(cufftHandle plan, int rank, const long long* n, const long long* inembed, long long istride, long long idist, const long long* onembed, long long ostride,
                 long long odist, cufftType type, long long batch, size_t* work) {
  auto h = find(plan);
  if (!h || h->plan) return CUFFT_INVALID_PLAN;
  if (!n || !work || rank < 1 || rank > 3) return CUFFT_INVALID_VALUE;
  uint32_t t;
  if (!to_type(type, &t)) return CUFFT_INVALID_TYPE;
  if (batch < 1) return CUFFT_INVALID_SIZE;
  int64_t len[3], ie[3], oe[3];
  // The advanced layout is used only if both embed arrays are given; otherwise strides and distances are ignored.
  const bool embed = inembed && onembed;
  if (embed && (istride < 1 || ostride < 1 || idist < 0 || odist < 0)) return CUFFT_INVALID_VALUE;
  for (int a = 0; a < rank; a++) {
    if (n[a] < 1) return CUFFT_INVALID_SIZE;
    len[a] = n[a];
    if (embed) { ie[a] = inembed[a]; oe[a] = onembed[a]; }
  }
  const cufftResult r = from_gw(gwFftPlanMany(&h->plan, uint32_t(rank), len, embed ? ie : nullptr, istride, idist, embed ? oe : nullptr, ostride, odist, t, batch));
  if (r != CUFFT_SUCCESS) return r;
  h->type = type;
  *work = gwFftScratchBytes(h->plan);
  return CUFFT_SUCCESS;
}
cufftResult make32(cufftHandle plan, int rank, const int* n, const int* inembed, int istride, int idist, const int* onembed, int ostride, int odist, cufftType type, int batch,
                   size_t* work) {
  if (!n || rank < 1 || rank > 3) return CUFFT_INVALID_VALUE;
  long long a[3], b[3], c[3];
  for (int i = 0; i < rank; i++) { a[i] = n[i]; b[i] = inembed ? inembed[i] : 0; c[i] = onembed ? onembed[i] : 0; }
  return make(plan, rank, a, inembed ? b : nullptr, istride, idist, onembed ? c : nullptr, ostride, odist, type, batch, work);
}
template <class F> cufftResult create_and(cufftHandle* plan, F f) {
  cufftResult r = cufftCreate(plan);
  if (r != CUFFT_SUCCESS) return r;
  r = f(*plan);
  if (r != CUFFT_SUCCESS) { cufftDestroy(*plan); *plan = CUFFT_PLAN_NULL; }
  return r;
}
template <class F> cufftResult estimate(size_t* work, F f) {
  cufftHandle h;
  cufftResult r = cufftCreate(&h);
  if (r != CUFFT_SUCCESS) return r;
  r = f(h, work);
  cufftDestroy(h);
  return r;
}

struct Op { const gwFftPlan* plan; const void* in; void* out; void* work; size_t work_bytes; int inverse; };

cufftResult submit(cufftHandle plan, cufftType type, void* in, void* out, bool inverse) {
  auto h = find(plan);
  if (!h || !h->plan) return CUFFT_INVALID_PLAN;
  if (type != h->type) return CUFFT_INVALID_TYPE;
  if (!in || !out) return CUFFT_INVALID_VALUE;
  Op op{h->plan, in, out, h->work, h->work ? gwFftScratchBytes(h->plan) : 0, inverse};
  size_t in_bytes, out_bytes;
  gwFftSpans(h->plan, in == out, &in_bytes, &out_bytes);
  // A layout with gaps leaves part of its output span alone, so the output counts as read too.
  const gwSpan spans[3] = {{in, in_bytes, GW_READ}, {out, out_bytes, GW_READ_WRITE}, {op.work, op.work_bytes, GW_WRITE}};
  const gwResult r = gwLaunchNative([](void* c) -> gwResult {
    const Op& o = *static_cast<const Op*>(c);
    return gwFftExec(o.plan, o.in, o.out, o.inverse, o.work_bytes ? o.work : nullptr, o.work_bytes);
  }, &op, sizeof op, spans, op.work_bytes ? 3 : 2, h->stream);
  return r == GW_OK ? CUFFT_SUCCESS : CUFFT_EXEC_FAILED;
}

}  // namespace

extern "C" {

cufftResult cufftCreate(cufftHandle* handle) {
  if (!handle) return CUFFT_INVALID_VALUE;
  std::lock_guard g(g_mu);
  auto& t = table();
  size_t i = 0;
  while (i < t.size() && t[i]) i++;
  if (i == t.size()) t.emplace_back();
  t[i] = std::make_shared<Handle>();
  *handle = cufftHandle(i);
  return CUFFT_SUCCESS;
}
cufftResult cufftDestroy(cufftHandle plan) {
  auto h = find(plan);
  if (!h) return CUFFT_INVALID_PLAN;
  if (h->plan) gwDeviceSync();                          // submitted transforms still use the plan
  std::lock_guard g(g_mu);
  table()[size_t(plan)] = nullptr;
  return CUFFT_SUCCESS;
}

cufftResult cufftMakePlan1d(cufftHandle plan, int nx, cufftType type, int batch, size_t* w) { return make32(plan, 1, &nx, nullptr, 1, 0, nullptr, 1, 0, type, batch, w); }
cufftResult cufftMakePlan2d(cufftHandle plan, int nx, int ny, cufftType type, size_t* w) { int n[2] = {nx, ny}; return make32(plan, 2, n, nullptr, 1, 0, nullptr, 1, 0, type, 1, w); }
cufftResult cufftMakePlan3d(cufftHandle plan, int nx, int ny, int nz, cufftType type, size_t* w) {
  int n[3] = {nx, ny, nz};
  return make32(plan, 3, n, nullptr, 1, 0, nullptr, 1, 0, type, 1, w);
}
cufftResult cufftMakePlanMany(cufftHandle plan, int rank, int* n, int* inembed, int istride, int idist, int* onembed, int ostride, int odist, cufftType type, int batch, size_t* w) {
  return make32(plan, rank, n, inembed, istride, idist, onembed, ostride, odist, type, batch, w);
}
cufftResult cufftMakePlanMany64(cufftHandle plan, int rank, long long* n, long long* inembed, long long istride, long long idist, long long* onembed, long long ostride, long long odist,
                                cufftType type, long long batch, size_t* w) {
  return make(plan, rank, n, inembed, istride, idist, onembed, ostride, odist, type, batch, w);
}

cufftResult cufftPlan1d(cufftHandle* plan, int nx, cufftType type, int batch) { size_t w; return create_and(plan, [&](cufftHandle h) { return cufftMakePlan1d(h, nx, type, batch, &w); }); }
cufftResult cufftPlan2d(cufftHandle* plan, int nx, int ny, cufftType type) { size_t w; return create_and(plan, [&](cufftHandle h) { return cufftMakePlan2d(h, nx, ny, type, &w); }); }
cufftResult cufftPlan3d(cufftHandle* plan, int nx, int ny, int nz, cufftType type) {
  size_t w;
  return create_and(plan, [&](cufftHandle h) { return cufftMakePlan3d(h, nx, ny, nz, type, &w); });
}
cufftResult cufftPlanMany(cufftHandle* plan, int rank, int* n, int* inembed, int istride, int idist, int* onembed, int ostride, int odist, cufftType type, int batch) {
  size_t w;
  return create_and(plan, [&](cufftHandle h) { return cufftMakePlanMany(h, rank, n, inembed, istride, idist, onembed, ostride, odist, type, batch, &w); });
}

cufftResult cufftEstimate1d(int nx, cufftType type, int batch, size_t* w) { return estimate(w, [&](cufftHandle h, size_t* s) { return cufftMakePlan1d(h, nx, type, batch, s); }); }
cufftResult cufftEstimate2d(int nx, int ny, cufftType type, size_t* w) { return estimate(w, [&](cufftHandle h, size_t* s) { return cufftMakePlan2d(h, nx, ny, type, s); }); }
cufftResult cufftEstimate3d(int nx, int ny, int nz, cufftType type, size_t* w) { return estimate(w, [&](cufftHandle h, size_t* s) { return cufftMakePlan3d(h, nx, ny, nz, type, s); }); }
cufftResult cufftEstimateMany(int rank, int* n, int* inembed, int istride, int idist, int* onembed, int ostride, int odist, cufftType type, int batch, size_t* w) {
  return estimate(w, [&](cufftHandle h, size_t* s) { return cufftMakePlanMany(h, rank, n, inembed, istride, idist, onembed, ostride, odist, type, batch, s); });
}
cufftResult cufftGetSize(cufftHandle plan, size_t* w) {
  auto h = find(plan);
  if (!h || !h->plan) return CUFFT_INVALID_PLAN;
  if (!w) return CUFFT_INVALID_VALUE;
  *w = gwFftScratchBytes(h->plan);
  return CUFFT_SUCCESS;
}
cufftResult cufftSetWorkArea(cufftHandle plan, void* work) {
  auto h = find(plan);
  if (!h) return CUFFT_INVALID_PLAN;
  h->work = work;
  return CUFFT_SUCCESS;
}
cufftResult cufftSetAutoAllocation(cufftHandle plan, int) { return find(plan) ? CUFFT_SUCCESS : CUFFT_INVALID_PLAN; }  // memory is leased per call if no work area is set

cufftResult cufftExecC2C(cufftHandle p, cufftComplex* i, cufftComplex* o, int dir) {
  if (dir != CUFFT_FORWARD && dir != CUFFT_INVERSE) return CUFFT_INVALID_VALUE;
  return submit(p, CUFFT_C2C, i, o, dir == CUFFT_INVERSE);
}
cufftResult cufftExecZ2Z(cufftHandle p, cufftDoubleComplex* i, cufftDoubleComplex* o, int dir) {
  if (dir != CUFFT_FORWARD && dir != CUFFT_INVERSE) return CUFFT_INVALID_VALUE;
  return submit(p, CUFFT_Z2Z, i, o, dir == CUFFT_INVERSE);
}
cufftResult cufftExecR2C(cufftHandle p, cufftReal* i, cufftComplex* o) { return submit(p, CUFFT_R2C, i, o, false); }
cufftResult cufftExecC2R(cufftHandle p, cufftComplex* i, cufftReal* o) { return submit(p, CUFFT_C2R, i, o, true); }
cufftResult cufftExecD2Z(cufftHandle p, cufftDoubleReal* i, cufftDoubleComplex* o) { return submit(p, CUFFT_D2Z, i, o, false); }
cufftResult cufftExecZ2D(cufftHandle p, cufftDoubleComplex* i, cufftDoubleReal* o) { return submit(p, CUFFT_Z2D, i, o, true); }

cufftResult cufftSetStream(cufftHandle plan, cudaStream_t stream) {
  auto h = find(plan);
  if (!h) return CUFFT_INVALID_PLAN;
  // cudaStreamLegacy (1) and cudaStreamPerThread (2) both mean the default stream here.
  h->stream = reinterpret_cast<uintptr_t>(stream) <= 2 ? nullptr : reinterpret_cast<gwStream>(stream);
  return CUFFT_SUCCESS;
}
cufftResult cufftGetVersion(int* v) { if (!v) return CUFFT_INVALID_VALUE; *v = 11000; return CUFFT_SUCCESS; }
cufftResult cufftGetProperty(cufftProperty t, int* v) {
  if (!v) return CUFFT_INVALID_VALUE;
  switch (t) { case CUFFT_VERSION_MAJOR: *v = 11; return CUFFT_SUCCESS; case CUFFT_VERSION_MINOR: case CUFFT_VERSION_PATCH: *v = 0; return CUFFT_SUCCESS; }
  return CUFFT_INVALID_TYPE;
}

}  // extern "C"
