// Images and text: a filter with a tile of structs in shared memory, a bilateral filter, numbers to text, searching, longest common subsequence, a
// sieve, CRC-32. Structs passed by value, early exits before and between barriers, 8- and 16-bit arithmetic, char arrays on the stack.
#include "program.h"
struct Config {
  int w, h, taps;
  float gain;
  int offsets[12];
  unsigned char palette[64];
};
struct Cell {
  short a;
  unsigned char b;
  float f;
};
__global__ void image_filter(const unsigned char* in, unsigned char* out, Config c) {
  __shared__ Cell cells[8][16];
  const int x = blockIdx.x * 16 + threadIdx.x, y = blockIdx.y * 8 + threadIdx.y;
  const bool inside = x < c.w && y < c.h;
  Cell& mine = cells[threadIdx.y][threadIdx.x];
  mine.a = inside ? in[y * c.w + x] : -1;
  mine.b = (unsigned char)(x * 7 + y);
  mine.f = 0;
  __syncthreads();
  int acc = 0;
  for (int k = 0; k < c.taps; k++) {
    int tx = threadIdx.x + c.offsets[k % 12], ty = threadIdx.y + c.offsets[(k + 5) % 12];
    if (tx < 0 || ty < 0 || tx > 15 || ty > 7) continue;
    if (cells[ty][tx].a < 0) break;
    acc += cells[ty][tx].a * (k + 1) - cells[ty][tx].b;
  }
  __syncthreads();
  mine.f = acc * c.gain;
  __syncthreads();
  float best = -1e30f;
  int at = 0, j = 0;
  do {
    if (cells[j / 16][j % 16].f > best) {
      best = cells[j / 16][j % 16].f;
      at = j;
    }
    j += 3;
  } while (j < 128);
  if (!inside) return;
  int v = int(mine.f) + at + int(best);
  v = v < 0 ? 0 : v > 255 ? 255 : v;
  out[y * c.w + x] = c.palette[v / 4] ^ (unsigned char)(v & 3);
}
__device__ static int digits(unsigned long long v, char* s) {
  int n = 0;
  do s[n++] = '0' + v % 10;
  while (v /= 10);
  for (int i = 0; i < n / 2; i++) {
    char t = s[i];
    s[i] = s[n - 1 - i];
    s[n - 1 - i] = t;
  }
  return n;
}
__global__ void format_numbers(const unsigned long long* v, char* text, int* len, int n) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  char s[24];
  int k = digits(v[i], s);
  for (int j = 0; j < k; j++) text[i * 24 + j] = s[j];
  len[i] = k;
}
__global__ void string_search(const char* text, int length, const char* pattern, int m, int* hits, int* first) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i + m > length) return;
  for (int j = 0; j < m; j++)
    if (pattern[j] != '?' && text[i + j] != pattern[j]) return;
  atomicAdd(hits, 1);
  atomicMin(first, i);
}
__global__ void lcs_diagonal(const char* a, const char* b, int* prev2, int* prev, int* cur, int n, int m, int d) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  int j = d - i;
  if (i > n || j < 0 || j > m) return;
  if (i == 0 || j == 0)
    cur[i] = 0;
  else if (a[i - 1] == b[j - 1])
    cur[i] = prev2[i - 1] + 1;
  else
    cur[i] = max(prev[i], prev[i - 1]);
}
__global__ void sieve(unsigned char* composite, int n, int p) {
  long long q = (long long)p * (p + blockIdx.x * blockDim.x + threadIdx.x);
  if (q < n) composite[q] = 1;
}
__global__ void crc(const unsigned char* d, unsigned* out, int len, int n) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  unsigned c = ~0u;
  for (int k = 0; k < len; k++) {
    c ^= d[(i * 31 + k) % (n * 3)];
    for (int b = 0; b < 8; b++) c = c & 1 ? (c >> 1) ^ 0xEDB88320u : c >> 1;
  }
  out[i] = ~c;
}
__global__ void bilateral(const float* in, float* out, int w, int h, int r) {
  int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= w || y >= h) return;
  float s = 0, t = 0, c = in[y * w + x];
  for (int j = -r; j <= r; j++)
    for (int i = -r; i <= r; i++) {
      int u = min(max(x + i, 0), w - 1), v = min(max(y + j, 0), h - 1);
      float q = in[v * w + u], d = q - c, g = 1.0f / (1.0f + 0.1f * (i * i + j * j) + 9.0f * d * d);
      s += q * g;
      t += g;
    }
  out[y * w + x] = s / t;
}
int main() {
  for (int n : {1, 9, 100, 1000})
    for (int h : {1, 13, 64}) {
      Random r(n * h);
      Config c = {n, h, 9, 0.37f, {0, 1, -1, 2, -2, 3, 0, -3, 1, 1, 5, -4}, {}};
      for (int i = 0; i < 64; i++) c.palette[i] = r.next();
      Buffer<unsigned char> in(make<unsigned char>(n * h, [&](size_t) { return r.next(); })), out(n * h);
      Buffer<float> f(make<float>(n * h, [&](size_t) { return r.uniform(); })), g(n * h);
      for (int k = 0; k < 4; k++) {
        c.taps = 6 + k;
        LAUNCH(image_filter, dim3(blocks_for(n, 16), blocks_for(h, 8)), dim3(16, 8), in, out, c);
        LAUNCH(bilateral, dim3(blocks_for(n, 16), blocks_for(h, 8)), dim3(16, 8), f, g, n, h, k);
        save(at("image", n, h, k), out.get(), kOnlyExact);
        save(at("bilateral", n, h, k), g.get(), 1e-5);
      }
    }
  for (int n : {1, 50, 3000}) {
    Random r(n);
    Buffer<unsigned long long> v(make<unsigned long long>(n, [&](size_t i) {
      unsigned long long x = r.next();
      return (x << 32 | r.next()) >> (i % 64);
    }));
    Buffer<char> text(n * 24);
    Buffer<int> len(n), hits(1), first(1);
    text.zero();
    LAUNCH(format_numbers, blocks_for(n, 64), 64, v, text, len, n);
    std::vector<char> t = text.get();
    save(at("text", n), std::vector<int>(t.begin(), t.end()));
    save(at("len", n), len.get());
    std::string pat = "1?3";
    Buffer<char> p(std::vector<char>(pat.begin(), pat.end()));
    hits.zero();
    CUDA(cudaMemset(first, 0x7f, 4));
    LAUNCH(string_search, blocks_for(n * 24, 128), 128, text, n * 24, p, 3, hits, first);
    save(at("hits", n), hits.get());
    save(at("first", n), first.get());
    int m = n / 2 + 1;
    Buffer<char> a(make<char>(n, [&](size_t) { return 'a' + r.below(4); })), b(make<char>(m, [&](size_t) { return 'a' + r.below(4); }));
    Buffer<int> d0(n + 1), d1(n + 1), d2(n + 1);
    d0.zero(), d1.zero(), d2.zero();
    int *x = d0, *y = d1, *z = d2;
    if (n < 1000)
      for (int d = 0; d <= n + m; d++) {
        LAUNCH(lcs_diagonal, blocks_for(n + 1, 32), 32, a, b, x, y, z, n, m, d);
        int* w = x;
        x = y;
        y = z;
        z = w;
      }
    std::vector<int> l(n + 1);
    CUDA(cudaMemcpy(l.data(), y, (n + 1) * 4, cudaMemcpyDeviceToHost));
    save(at("lcs", n), std::vector<int>{l[n]});
    int lim = n * 40;
    Buffer<unsigned char> comp(lim);
    comp.zero();
    for (int p = 2; p * p < lim; p++) LAUNCH(sieve, blocks_for(lim / p + 1, 256), 256, comp, lim, p);
    save(at("sieve", n), comp.get());
    Buffer<unsigned char> data(make<unsigned char>(3 * n, [&](size_t) { return r.next(); }));
    Buffer<unsigned> cr(n);
    for (int k = 0; k < 3; k++) LAUNCH(crc, blocks_for(n, 64), 64, data, cr, 40 + k, n);
    save(at("crc", n), cr.get());
  }
  return finish();
}
