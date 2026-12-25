// N bodies attracting each other, all pairs, two time steps. The host computes the same in the same order.
#include <cuda_runtime.h>

#include <vector>

#include "check.h"

constexpr float kSoftening = 0.01f;

// Used on both sides, so that host and device cannot disagree about the formula.
__host__ __device__ inline float3 attraction(float4 on, float4 from, float3 sum) {
  const float dx = from.x - on.x, dy = from.y - on.y, dz = from.z - on.z;
  const float d2 = dx * dx + dy * dy + dz * dz + kSoftening;
  const float inverse = 1.0f / sqrtf(d2);
  const float scale = from.w * inverse * inverse * inverse;
  return make_float3(sum.x + dx * scale, sum.y + dy * scale, sum.z + dz * scale);
}

__global__ void accelerate(const float4* position, float4* velocity, int n, float dt) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  float3 a = make_float3(0, 0, 0);
  for (int j = 0; j < n; j++) a = attraction(position[i], position[j], a);
  velocity[i].x += a.x * dt;
  velocity[i].y += a.y * dt;
  velocity[i].z += a.z * dt;
}

__global__ void move(float4* position, const float4* velocity, int n, float dt) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  position[i].x += velocity[i].x * dt;
  position[i].y += velocity[i].y * dt;
  position[i].z += velocity[i].z * dt;
}

int main() {
  const int n = 1000, block = 128, steps = 2;
  const float dt = 0.01f;
  std::vector<float4> p(n), v(n, make_float4(0, 0, 0, 0));
  unsigned seed = 1;
  auto random = [&] { return float((seed = seed * 1664525u + 1013904223u) >> 8) / float(1 << 24) * 2 - 1; };
  for (float4& q : p) {
    q.x = random(), q.y = random(), q.z = random();
    q.w = 1.0f / n;
  }

  float4 *dp, *dv;
  CUDA(cudaMalloc(&dp, n * sizeof(float4)));
  CUDA(cudaMalloc(&dv, n * sizeof(float4)));
  CUDA(cudaMemcpy(dp, p.data(), n * sizeof(float4), cudaMemcpyHostToDevice));
  CUDA(cudaMemset(dv, 0, n * sizeof(float4)));
  const int grid = (n + block - 1) / block;
  for (int s = 0; s < steps; s++) {
    accelerate<<<grid, block>>>(dp, dv, n, dt);
    move<<<grid, block>>>(dp, dv, n, dt);
  }
  std::vector<float4> gp(n);
  CUDA(cudaMemcpy(gp.data(), dp, n * sizeof(float4), cudaMemcpyDeviceToHost));

  for (int s = 0; s < steps; s++) {
    for (int i = 0; i < n; i++) {
      float3 a = make_float3(0, 0, 0);
      for (int j = 0; j < n; j++) a = attraction(p[i], p[j], a);
      v[i].x += a.x * dt, v[i].y += a.y * dt, v[i].z += a.z * dt;
    }
    for (int i = 0; i < n; i++) p[i].x += v[i].x * dt, p[i].y += v[i].y * dt, p[i].z += v[i].z * dt;
  }
  std::vector<float> got, expected;
  for (int i = 0; i < n; i++) {
    got.insert(got.end(), {gp[i].x, gp[i].y, gp[i].z});
    expected.insert(expected.end(), {p[i].x, p[i].y, p[i].z});
  }
  check_close("positions", got, expected, 2e-6);  // the device fuses multiply and add
  CUDA(cudaFree(dp));
  CUDA(cudaFree(dv));
  return finish();
}
