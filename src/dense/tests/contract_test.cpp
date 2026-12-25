#include <cmath>
#include <vector>

#include "ghostwarp/dense.h"
#include "runtime/arena.h"
#include "support/gw_test.h"

using namespace gw;
using namespace gw::dense;

TEST(DenseContract, ExactGemmMatchesTheScalarLoop) {
  const int64_t M = 37, N = 21, K = 50;
  std::vector<float> a(M * K), b(K * N), c(M * N, 3.0f), want(M * N);
  for (size_t i = 0; i < a.size(); i++) a[i] = std::sin(float(i));
  for (size_t i = 0; i < b.size(); i++) b[i] = std::cos(float(3 * i));
  for (int64_t i = 0; i < M; i++) for (int64_t j = 0; j < N; j++) { float s = 0; for (int64_t k = 0; k < K; k++) s = std::fma(a[i * K + k], b[k * N + j], s); want[i * N + j] = s; }
  GemmDesc d;
  d.M = M; d.N = N; d.K = K; d.A = src(a.data(), K, 1); d.B = src(b.data(), N, 1); d.C = dst(c.data(), N, 1);
  rt::ScratchLease ws(gemm_workspace(d));
  const Status s = gemm(d, ws.data(), ws.size());
  GW_SKIP_IF_STUB(to_result(s));
  ASSERT_EQ(s, Status::OK);
  EXPECT_EQ(c, want);
}
TEST(DenseContract, NnOpsAreAccurate) {
  float x[5] = {-3, -0.5f, 0, 0.7f, 4}, y[5];
  softmax_f32(x, y, 5);
  EXPECT_NEAR(y[0] + y[1] + y[2] + y[3] + y[4], 1.0, 1e-6);
  exp_f32(x, y, 5);
  for (int i = 0; i < 5; i++) EXPECT_NEAR(y[i] / std::exp(double(x[i])), 1.0, 2.5e-7);
  gelu_erf_f32(x, y, 5);
  EXPECT_NEAR(y[3], 0.7 * 0.5 * std::erfc(-0.7 / std::sqrt(2.0)), 2e-7);
}
