// Dynamic programming, graphs and dense factorisations in the style of Rodinia: pathfinder, bfs, Needleman-Wunsch, LU decomposition, Gaussian
// elimination, Floyd-Warshall, k-means, nearest neighbours, sparse matrix times vector.
#include "program.h"

// Several rows of the table per launch; each block computes a trapezoid whose borders it recomputes.
constexpr int kPathBlock = 64;
__global__ void pathfinder(int steps, const int* wall, int cols, int rows, const int* from, int* to, int start, int halo) {
  __shared__ int a[kPathBlock], b[kPathBlock];
  const int t = threadIdx.x, small = kPathBlock - 2 * halo;
  const int left = small * blockIdx.x - halo, x = left + t;
  const bool valid = x >= 0 && x < cols;
  int *prev = a, *next = b;
  if (valid) prev[t] = from[x];
  __syncthreads();
  for (int i = 0; i < steps; i++) {
    if (t >= i + 1 && t <= kPathBlock - 2 - i && valid) {
      int best = prev[t];
      if (x > 0) best = min(best, prev[t - 1]);
      if (x < cols - 1) best = min(best, prev[t + 1]);
      next[t] = best + wall[(start + i) * cols + x];
    }
    __syncthreads();
    int* swap = prev;
    prev = next, next = swap;
  }
  if (valid && t >= halo && t < kPathBlock - halo) to[x] = prev[t];
}

struct Node { int start, edges; };
__global__ void bfs_expand(const Node* nodes, const int* edges, bool* frontier, bool* next, const bool* visited, int* cost, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n || !frontier[i]) return;
  frontier[i] = false;
  for (int e = nodes[i].start; e < nodes[i].start + nodes[i].edges; e++) {
    const int to = edges[e];
    if (!visited[to]) {
      cost[to] = cost[i] + 1;
      next[to] = true;
    }
  }
}
__global__ void bfs_commit(bool* frontier, bool* next, bool* visited, bool* again, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n && next[i]) {
    frontier[i] = visited[i] = true;
    *again = true;
    next[i] = false;
  }
}

// One 16x16 tile of the score matrix, by anti-diagonals in shared memory.
__global__ void needleman_wunsch(int* score, const int* reference, int cols, int penalty, int diagonal, int first) {
  __shared__ int s[17][17], r[16][16];
  const int t = threadIdx.x, bx = blockIdx.x + first, by = diagonal - bx;
  const int base = cols * 16 * by + 16 * bx;
  if (t == 0) s[0][0] = score[base];
  for (int j = 0; j < 16; j++) r[j][t] = reference[base + cols * (j + 1) + t + 1];
  __syncthreads();
  s[t + 1][0] = score[base + cols * (t + 1)];
  s[0][t + 1] = score[base + t + 1];
  __syncthreads();
  for (int m = 0; m < 31; m++) {
    const int count = m < 16 ? m + 1 : 31 - m;
    if (t < count) {
      const int x = (m < 16 ? t : t + m - 15) + 1, y = (m < 16 ? m - t : 15 - t) + 1;
      s[y][x] = max(s[y - 1][x - 1] + r[y - 1][x - 1], max(s[y][x - 1] - penalty, s[y - 1][x] - penalty));
    }
    __syncthreads();
  }
  for (int j = 0; j < 16; j++) score[base + cols * (j + 1) + t + 1] = s[j + 1][t + 1];
}

__global__ void lu_scale(double* a, int n, int k) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x + k + 1;
  if (i < n) a[i * n + k] /= a[k * n + k];
}
__global__ void lu_update(double* a, int n, int k) {
  const int i = blockIdx.y * blockDim.y + threadIdx.y + k + 1, j = blockIdx.x * blockDim.x + threadIdx.x + k + 1;
  if (i < n && j < n) a[i * n + j] -= a[i * n + k] * a[k * n + j];
}

__global__ void gauss_multipliers(float* m, const float* a, int size, int t) {
  const int i = threadIdx.x + blockIdx.x * blockDim.x;
  if (i >= size - 1 - t) return;
  m[size * (i + t + 1) + t] = a[size * (i + t + 1) + t] / a[size * t + t];
}
__global__ void gauss_eliminate(const float* m, float* a, float* b, int size, int t) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= size - 1 - t || y >= size - t) return;
  a[size * (x + 1 + t) + (y + t)] -= m[size * (x + 1 + t) + t] * a[size * t + (y + t)];
  if (y == 0) b[x + 1 + t] -= m[size * (x + 1 + t) + t] * b[t];
}

__global__ void floyd_warshall(int* d, int n, int k) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n * n) return;
  const int row = i / n, col = i % n, through = d[row * n + k] + d[k * n + col];
  if (through < d[i]) d[i] = through;
}

constexpr int kFeatures = 5;
__global__ void kmeans_assign(const float* points, const float* centres, int* member, int* changed, int n, int k) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  int best = -1;
  float least = 3.4e38f;
  for (int c = 0; c < k; c++) {
    float d = 0;
    for (int f = 0; f < kFeatures; f++) {
      const float x = points[f * n + i] - centres[c * kFeatures + f];
      d += x * x;
    }
    if (d < least) least = d, best = c;
  }
  if (member[i] != best) atomicAdd(changed, 1);
  member[i] = best;
}
// Sums in fixed point, so that the order of the atomics does not matter.
__global__ void kmeans_sum(const float* points, const int* member, long long* sums, int* counts, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  for (int f = 0; f < kFeatures; f++) atomicAdd(&sums[member[i] * kFeatures + f], (long long)(points[f * n + i] * 65536.0f));
  atomicAdd(&counts[member[i]], 1);
}

struct Place { float latitude, longitude; };
__global__ void distances(const Place* p, float* d, int n, float lat, float lng) {
  const int i = blockDim.x * blockIdx.x + threadIdx.x;
  if (i < n) d[i] = sqrtf((lat - p[i].latitude) * (lat - p[i].latitude) + (lng - p[i].longitude) * (lng - p[i].longitude));
}

__global__ void spmv_csr(const int* start, const int* col, const float* value, const float* x, float* y, int rows) {
  const int r = blockIdx.x * blockDim.x + threadIdx.x;
  if (r >= rows) return;
  float sum = 0;
  for (int i = start[r]; i < start[r + 1]; i++) sum += value[i] * x[col[i]];
  y[r] = sum;
}
__global__ void spmv_ell(const int* col, const float* value, const float* x, float* y, int rows, int width) {
  const int r = blockIdx.x * blockDim.x + threadIdx.x;
  if (r >= rows) return;
  float sum = 0;
  for (int k = 0; k < width; k++) {
    const int c = col[k * rows + r];
    if (c >= 0) sum += value[k * rows + r] * x[c];
  }
  y[r] = sum;
}

int main() {
  const int walls[][2] = {{2, 1}, {5, 3}, {30, 63}, {100, 64}, {41, 1000}, {101, 5000}};
  for (auto [rows, cols] : walls) {
    Random r(rows + cols);
    Buffer<int> wall(make<int>(rows * cols, [&](size_t) { return r.below(10); })), a(make<int>(cols, [&](size_t) { return r.below(10); })), b(cols);
    int *from = a, *to = b;
    for (int row = 0; row < rows; row += 8) {
      LAUNCH(pathfinder, blocks_for(cols, kPathBlock - 16), kPathBlock, std::min(8, rows - row), wall, cols, rows, from, to, row, 8);
      std::swap(from, to);
    }
    std::vector<int> out(cols);
    CUDA(cudaMemcpy(out.data(), from, cols * sizeof(int), cudaMemcpyDeviceToHost));
    save(at("pathfinder", rows, cols), out);
  }
  for (int n : {1, 2, 17, 300, 20000}) {
    Random r(n);
    std::vector<Node> nodes(n);
    std::vector<int> edges;
    for (Node& v : nodes) {
      v = {int(edges.size()), r.below(6)};
      for (int e = 0; e < v.edges; e++) edges.push_back(r.below(n));
    }
    Buffer<Node> dnodes(nodes);
    Buffer<int> dedges(edges), cost(make<int>(n, [](size_t i) { return i ? -1 : 0; }));
    Buffer<char> frontier(make<char>(n, [](size_t i) { return i == 0; })), next(n), visited(make<char>(n, [](size_t i) { return i == 0; })), again(1);
    next.zero();
    int levels = 0;
    for (bool more = true; more; levels++) {
      again.zero();
      LAUNCH(bfs_expand, blocks_for(n, 256), 256, dnodes, dedges, (bool*)frontier.p, (bool*)next.p, (bool*)visited.p, cost, n);
      LAUNCH(bfs_commit, blocks_for(n, 256), 256, (bool*)frontier.p, (bool*)next.p, (bool*)visited.p, (bool*)again.p, n);
      more = again.get()[0];
    }
    save(at("bfs", n), cost.get());
    save(at("bfs_levels", n), std::vector<int>{levels});
  }
  for (int tiles : {1, 2, 5, 12}) {
    const int cols = tiles * 16 + 1;
    Random r(tiles);
    std::vector<int> start(cols * cols);
    for (int i = 0; i < cols; i++) start[i] = start[i * cols] = -10 * i;
    Buffer<int> score(start), reference(make<int>(cols * cols, [&](size_t) { return r.below(21) - 10; }));
    for (int d = 0; d < 2 * tiles - 1; d++) {
      const int first = std::max(0, d - tiles + 1), last = std::min(d, tiles - 1);
      LAUNCH(needleman_wunsch, last - first + 1, 16, score, reference, cols, 10, d, first);
    }
    save(at("needleman_wunsch", tiles), score.get());
  }
  for (int n : {1, 2, 3, 16, 45, 130}) {
    Random r(n);
    Buffer<double> a(make<double>(n * n, [&](size_t i) { return r.uniform() + (i % (n + 1) == 0 ? n : 0); }));
    for (int k = 0; k < n - 1; k++) {
      LAUNCH(lu_scale, blocks_for(n - k - 1, 64), 64, a, n, k);
      LAUNCH(lu_update, dim3(blocks_for(n - k - 1, 16), blocks_for(n - k - 1, 8)), dim3(16, 8), a, n, k);
    }
    save(at("lu", n), a.get(), 1e-13);
    Buffer<float> f(make<float>(n * n, [&](size_t i) { return r.uniform() + (i % (n + 1) == 0 ? n : 0); })), m(n * n), b(make<float>(n, [&](size_t) { return r.uniform(); }));
    m.zero();
    for (int t = 0; t < n - 1; t++) {
      LAUNCH(gauss_multipliers, blocks_for(n, 128), 128, m, f, n, t);
      LAUNCH(gauss_eliminate, dim3(blocks_for(n, 4), blocks_for(n, 4)), dim3(4, 4), m, f, b, n, t);
    }
    save(at("gauss_a", n), f.get(), 1e-5);
    save(at("gauss_b", n), b.get(), 1e-5);
    Buffer<int> d(make<int>(n * n, [&](size_t i) { return i % (n + 1) == 0 ? 0 : r.below(4) ? 100000 : 1 + r.below(100); }));
    for (int k = 0; k < n; k++) LAUNCH(floyd_warshall, blocks_for(n * n, 256), 256, d, n, k);
    save(at("floyd_warshall", n), d.get());
  }
  for (int n : {1, 10, 777, 10000}) {
    const int k = std::min(n, 7);
    Random r(n);
    std::vector<float> points = make<float>(n * kFeatures, [&](size_t) { return r.uniform() * 10; }), centres(k * kFeatures);
    for (int c = 0; c < k; c++)
      for (int f = 0; f < kFeatures; f++) centres[c * kFeatures + f] = points[f * n + c];
    Buffer<float> dpoints(points), dcentres(centres);
    Buffer<int> member(make<int>(n, [](size_t) { return -1; })), changed(1), counts(k);
    Buffer<long long> sums(k * kFeatures);
    std::vector<int> history;
    for (int round = 0; round < 15; round++) {
      changed.zero(), sums.zero(), counts.zero();
      LAUNCH(kmeans_assign, blocks_for(n, 256), 256, dpoints, dcentres, member, changed, n, k);
      LAUNCH(kmeans_sum, blocks_for(n, 256), 256, dpoints, member, sums, counts, n);
      const std::vector<long long> s = sums.get();
      const std::vector<int> c = counts.get();
      history.push_back(changed.get()[0]);
      for (int i = 0; i < k * kFeatures; i++) centres[i] = c[i / kFeatures] ? float(double(s[i]) / 65536 / c[i / kFeatures]) : 0;
      dcentres.set(centres);
    }
    save(at("kmeans_member", n), member.get());
    save(at("kmeans_changed", n), history);
    save(at("kmeans_centres", n), centres, 1e-6);
    Buffer<Place> places(make<Place>(n, [&](size_t) { return Place{r.uniform() * 90, r.uniform() * 180}; }));
    Buffer<float> dist(n);
    for (int i = 0; i < 4; i++) LAUNCH(distances, blocks_for(n, 512), 512, places, dist, n, 30.0f + i, 90.0f);
    save(at("distances", n), dist.get(), 1e-5);
    std::vector<int> start{0}, col, ell(n * 9, -1);
    std::vector<float> value, ellv(n * 9);
    for (int row = 0; row < n; row++) {
      const int width = r.below(10);
      for (int e = 0; e < width; e++) {
        col.push_back(r.below(n)), value.push_back(r.uniform());
        ell[e * n + row] = col.back(), ellv[e * n + row] = value.back();
      }
      start.push_back(int(col.size()));
    }
    Buffer<int> dstart(start), dcol(col), dell(ell);
    Buffer<float> dvalue(value), dellv(ellv), x(make<float>(n, [&](size_t) { return r.uniform(); })), y(n), z(n);
    for (int i = 0; i < 5; i++) {
      LAUNCH(spmv_csr, blocks_for(n, 128), 128, dstart, dcol, dvalue, x, y, n);
      LAUNCH(spmv_ell, blocks_for(n, 128), 128, dell, dellv, y, z, n, 9);
      LAUNCH(spmv_csr, blocks_for(n, 128), 128, dstart, dcol, dvalue, z, x, n);
    }
    save(at("spmv_csr", n), x.get(), 1e-5);
    save(at("spmv_ell", n), z.get(), 1e-5);
  }
  return finish();
}
