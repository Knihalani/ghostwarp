// C++ in kernels: recursion, virtual functions, function pointers, templates, classes with operators, arrays on the stack, unions, switch, 64-bit
// integers, vector types, 3-D launches, large and odd blocks, and irregular control flow (n-queens, Collatz, a ray tracer, an expression evaluator).
#include "program.h"

__device__ int fibonacci(int n) { return n < 2 ? n : fibonacci(n - 1) + fibonacci(n - 2); }
__device__ int ackermann(int m, int n) { return m == 0 ? n + 1 : n == 0 ? ackermann(m - 1, 1) : ackermann(m - 1, ackermann(m, n - 1)); }
__global__ void recursion(int* out, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) out[i] = fibonacci(i % 15) * 1000 + ackermann(i % 3, i % 4);
}

struct Shape {
  __device__ virtual float area() const = 0;
  __device__ virtual ~Shape() {}
};
struct Square : Shape {
  float side;
  __device__ explicit Square(float s) : side(s) {}
  __device__ float area() const override { return side * side; }
};
struct Circle : Shape {
  float radius;
  __device__ explicit Circle(float r) : radius(r) {}
  __device__ float area() const override { return 3.0f * radius * radius; }
};
__global__ void shapes(float* out, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  Square square(float(i % 100));
  Circle circle(float(i % 50));
  const Shape* s = i % 3 ? static_cast<const Shape*>(&square) : &circle;
  out[i] = s->area();
}

using Operation = int (*)(int, int);
__device__ __noinline__ int op_add(int a, int b) { return a + b; }
__device__ __noinline__ int op_sub(int a, int b) { return a - b; }
__device__ __noinline__ int op_mul(int a, int b) { return int(unsigned(a) * unsigned(b)); }
__global__ void function_pointers(const int* a, int* out, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  Operation table[3] = {op_add, op_sub, op_mul};
  int x = a[i];
  for (int k = 0; k < 4; k++) x = table[unsigned(x + k) % 3](x & 0xffff, a[(i + k) % n] & 0xffff);
  out[i] = x;
}

template <class T, int N>
struct Vec {
  T v[N];
  __device__ __host__ T& operator[](int i) { return v[i]; }
  __device__ __host__ T operator[](int i) const { return v[i]; }
  __device__ __host__ Vec operator*(const Vec& o) const {
    Vec r;
    for (int i = 0; i < N; i++) r[i] = v[i] * o[(i + 1) % N];
    return r;
  }
  __device__ __host__ T sum() const {
    T s = 0;
    for (T x : v) s += x;
    return s;
  }
};
template <class T, int N>
__global__ void templates(const T* in, T* out, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  Vec<T, N> a, b;
  for (int k = 0; k < N; k++) a[k] = in[(i + k) % n], b[k] = in[(i + 2 * k) % n];
  out[i] = (a * b * a).sum();
}

__device__ int queens(int n, unsigned columns, unsigned left, unsigned right, int row) {  // iterative, with its own stack
  unsigned stack[16][4];
  const unsigned all = (1u << n) - 1;
  int depth = 0, found = 0;
  stack[0][0] = columns, stack[0][1] = left, stack[0][2] = right, stack[0][3] = all & ~(columns | left | right);
  while (depth >= 0) {
    unsigned* s = stack[depth];
    if (row + depth == n) { found++, depth--; continue; }
    if (!s[3]) { depth--; continue; }
    const unsigned bit = s[3] & (0u - s[3]);
    s[3] ^= bit;
    unsigned* t = stack[++depth];
    t[0] = s[0] | bit, t[1] = (s[1] | bit) << 1, t[2] = (s[2] | bit) >> 1, t[3] = all & ~(t[0] | t[1] | t[2]);
  }
  return found;
}
__global__ void n_queens(int* out, int n) {  // one thread per position of the first two queens
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n * n) return;
  const unsigned a = 1u << (i / n), b = 1u << (i % n);
  const bool attacked = (b & (a | a << 1 | a >> 1)) != 0;
  out[i] = attacked ? 0 : queens(n, a | b, (a << 2) | (b << 1), (a >> 2) | (b >> 1), 2);
}
__global__ void collatz(int* steps, unsigned long long* peak, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  unsigned long long x = i + 1, top = x;
  int k = 0;
  for (; x != 1; k++) {
    x = x & 1 ? 3 * x + 1 : x / 2;
    if (x > top) top = x;
  }
  steps[i] = k, peak[i] = top;
}

struct Sphere { float3 centre; float radius; float3 colour; float mirror; };
__device__ __host__ float3 operator+(float3 a, float3 b) { return make_float3(a.x + b.x, a.y + b.y, a.z + b.z); }
__device__ __host__ float3 operator-(float3 a, float3 b) { return make_float3(a.x - b.x, a.y - b.y, a.z - b.z); }
__device__ __host__ float3 operator*(float3 a, float s) { return make_float3(a.x * s, a.y * s, a.z * s); }
__device__ __host__ float dot(float3 a, float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
__device__ __host__ float3 unit(float3 a) { return a * (1.0f / sqrtf(dot(a, a))); }
__device__ float3 trace(const Sphere* s, int count, float3 from, float3 way, int depth) {
  float near = 1e20f;
  int hit = -1;
  for (int i = 0; i < count; i++) {
    const float3 d = s[i].centre - from;
    const float b = dot(d, way), q = b * b - dot(d, d) + s[i].radius * s[i].radius;
    if (q < 0) continue;
    const float t = b - sqrtf(q);
    if (t > 1e-3f && t < near) near = t, hit = i;
  }
  if (hit < 0) return make_float3(0.2f, 0.3f, 0.5f + 0.5f * way.y);
  const float3 p = from + way * near, normal = unit(p - s[hit].centre);
  const float light = fmaxf(dot(normal, make_float3(0.57735f, 0.57735f, -0.57735f)), 0.1f);
  float3 c = s[hit].colour * light;
  if (depth < 3 && s[hit].mirror > 0) c = c * (1 - s[hit].mirror) + trace(s, count, p, way - normal * (2 * dot(way, normal)), depth + 1) * s[hit].mirror;
  return c;
}
__global__ void ray_tracer(uchar4* image, float* depth_free, const Sphere* s, int count, int w, int h) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= w || y >= h) return;
  const float3 way = unit(make_float3((float(x) - float(w) / 2) / float(w), (float(h) / 2 - float(y)) / float(h), 1));
  const float3 c = trace(s, count, make_float3(0, 0, -5), way, 0);
  image[y * w + x] = make_uchar4((unsigned char)(fminf(c.x, 1) * 200), (unsigned char)(fminf(c.y, 1) * 200), (unsigned char)(fminf(c.z, 1) * 200), 255);
  depth_free[y * w + x] = c.x + c.y + c.z;
}

__global__ void evaluator(const char* text, int length, const int* x, int* out, int n) {  // reverse Polish notation
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  int stack[8], top = 0;
  for (int k = 0; k < length; k++) {
    const char c = text[k];
    switch (c) {
      case 'x': stack[top++] = x[i]; break;
      case 'i': stack[top++] = i; break;
      case '+': top--, stack[top - 1] += stack[top]; break;
      case '-': top--, stack[top - 1] -= stack[top]; break;
      case '*': top--, stack[top - 1] = int(unsigned(stack[top - 1]) * unsigned(stack[top])); break;
      case '/': top--, stack[top - 1] = stack[top] ? stack[top - 1] / stack[top] : 0; break;
      case '%': top--, stack[top - 1] = stack[top] ? stack[top - 1] % stack[top] : 0; break;
      case '?': top -= 2, stack[top - 1] = stack[top - 1] > 0 ? stack[top] : stack[top + 1]; break;
      default: stack[top++] = c - '0';
    }
  }
  out[i] = stack[0];
}

union Bits { float f; unsigned u; struct { unsigned char b[4]; } parts; };
struct Mixed { char c; double d; short s; long long l; unsigned flags : 5, rest : 11; };
__global__ void integers(const long long* in, long long* out, Mixed* mixed, int n, Mixed parameter) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  const long long a = in[i], b = in[(i + 1) % n] >> (i % 40) | 1;
  Bits bits;
  bits.u = unsigned(a);
  long long r = a / b + a % b;
  r ^= (unsigned long long)a / (unsigned long long)b;
  r += (long long)__umulhi(unsigned(a), unsigned(b)) + __popc(unsigned(a)) + __clz(int(b)) + (int)__brev(unsigned(a >> 7));
  r = r << (i & 7) | (unsigned long long)r >> (64 - 9);
  out[i] = r + bits.parts.b[1] + (short)a + (signed char)b;
  Mixed m = parameter;
  m.c += char(i), m.d *= i, m.s = short(a), m.l = (a >> 1) - parameter.l, m.flags = unsigned(i) + parameter.flags, m.rest = unsigned(a);
  mixed[i] = m;
}
__global__ void box(int* out, int nx, int ny, int nz) {  // every index register
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y, z = blockIdx.z * blockDim.z + threadIdx.z;
  if (x < nx && y < ny && z < nz) out[(z * ny + y) * nx + x] = x + 100 * y + 10000 * z + 1000000 * int(gridDim.x + 2 * gridDim.y + 3 * gridDim.z);
}
__global__ void rotate_block(const int* in, int* out) {  // any block size; every thread reads what another one wrote
  DYNAMIC_SHARED(int, s);
  const int t = threadIdx.x, base = blockIdx.x * blockDim.x;
  s[t] = in[base + t];
  for (int k = 0; k < 3; k++) {
    __syncthreads();
    const int next = s[(t + k + 1) % blockDim.x];
    __syncthreads();
    s[t] = next * 3 + k;
  }
  __syncthreads();
  out[base + t] = s[blockDim.x - 1 - t];
}

int main() {
  for (int n : {1, 2, 13, 64, 1000, 5000}) {
    Random r(n);
    Buffer<int> a(make<int>(n, [&](size_t) { return int(r.next()); })), out(n), out2(n), steps(n);
    Buffer<float> area(n);
    Buffer<unsigned long long> peak(n);
    for (int i = 0; i < 3; i++) {
      LAUNCH(recursion, blocks_for(n, 32), 32, out, n);
      LAUNCH(shapes, blocks_for(n, 100), 100, area, n);
      LAUNCH(function_pointers, blocks_for(n, 64), 64, a, out2, n);
      LAUNCH(collatz, blocks_for(n, 256), 256, steps, peak, n);
    }
    save(at("recursion", n), out.get());
    save(at("shapes", n), area.get(), 1e-6);
    save(at("function_pointers", n), out2.get());
    save(at("collatz_steps", n), steps.get());
    save(at("collatz_peak", n), peak.get());
    Buffer<double> d(make<double>(n, [&](size_t) { return r.uniform(); })), dout(n);
    Buffer<unsigned> u(make<unsigned>(n, [&](size_t) { return r.next(); })), uout(n);
    LAUNCH((templates<double, 3>), blocks_for(n, 48), 48, d, dout, n);
    LAUNCH((templates<unsigned, 7>), blocks_for(n, 48), 48, u, uout, n);
    save(at("templates_f64", n), dout.get(), 1e-15);
    save(at("templates_u32", n), uout.get());
    for (const std::string& s : {std::string("xi+3*x7%/"), std::string("x9%4-ix3%?"), std::string("xi%x2/-x7%+5*3-")}) {
      Buffer<char> program(std::vector<char>(s.begin(), s.end()));
      LAUNCH(evaluator, blocks_for(n, 64), 64, program, int(s.size()), a, out, n);
      save(at("evaluator", n, s.size()), out.get());
    }
    Buffer<long long> l(make<long long>(n, [&](size_t) { const long long h = r.next(); return h << 32 | r.next(); })), lout(n);
    Buffer<Mixed> mixed(n);
    mixed.zero();
    for (int i = 0; i < 3; i++) LAUNCH(integers, blocks_for(n, 77), 77, l, lout, mixed, n, (Mixed{'a', 1.5, 3, 12345678901ll, 3, 5}));
    save(at("integers", n), lout.get());
    const std::vector<Mixed> m = mixed.get();
    save(at("mixed", n), make<unsigned long long>(n, [&](size_t i) { return m[i].c + m[i].s * 3 + (unsigned long long)m[i].l * 5 + m[i].flags * 7 + m[i].rest * 11; }));
    save(at("mixed_f64", n), make<double>(n, [&](size_t i) { return m[i].d; }));
  }
  for (int n : {4, 6, 9}) {
    Buffer<int> out(n * n);
    for (int i = 0; i < 2; i++) LAUNCH(n_queens, blocks_for(n * n, 16), 16, out, n);
    save(at("n_queens", n), out.get());
  }
  const std::vector<Sphere> spheres = {{{0, 0, 0}, 1, {1, 0.2f, 0.2f}, 0.3f}, {{1.5f, 0.3f, 0.6f}, 0.7f, {0.2f, 1, 0.2f}, 0.6f}, {{-1.3f, -0.4f, -0.5f}, 0.5f, {0.3f, 0.3f, 1}, 0}, {{0, -101, 0}, 100, {0.8f, 0.8f, 0.8f}, 0.2f}};
  const int images[][2] = {{1, 1}, {7, 5}, {64, 48}, {161, 121}};
  for (auto [w, h] : images) {
    Buffer<Sphere> s(spheres);
    Buffer<uchar4> image(w * h);
    Buffer<float> light(w * h);
    for (int i = 0; i < 2; i++) LAUNCH(ray_tracer, dim3(blocks_for(w, 8), blocks_for(h, 8)), dim3(8, 8), image, light, s, int(spheres.size()), w, h);
    const std::vector<uchar4> pixels = image.get();
    // Fusing a*b+c may move a colour that is next to a step to the other side of it, so the pixels are only compared without that.
    save(at("ray_tracer", w, h), std::vector<unsigned char>(&pixels[0].x, &pixels[0].x + 4 * w * h), kOnlyExact);
    save(at("ray_tracer_light", w, h), light.get(), 2e-2);
  }
  const int boxes[][3] = {{1, 1, 1}, {5, 3, 2}, {17, 9, 11}, {40, 40, 40}};
  const dim3 blocks[] = {dim3(1, 1, 1), dim3(4, 2, 3), dim3(3, 5, 7), dim3(32, 1, 4)};
  for (auto [x, y, z] : boxes) {
    for (const dim3& b : blocks) {
      if (x == 40 && b.x == 1) continue;
      Buffer<int> out(x * y * z);
      LAUNCH(box, dim3(blocks_for(x, b.x), blocks_for(y, b.y), blocks_for(z, b.z)), b, out, x, y, z);
      save(at("box", x, y, z) + "/" + std::to_string(b.x), out.get());
    }
  }
  for (int block : {1, 2, 3, 31, 33, 97, 500, 1024}) {
    const int grid = 7;
    Random r(block);
    Buffer<int> in(make<int>(block * grid, [&](size_t) { return r.below(1000); })), out(block * grid);
    for (int i = 0; i < 4; i++) LAUNCH_SHARED(block * sizeof(int), rotate_block, grid, block, in, out);
    save(at("rotate_block", block), out.get());
  }
  return finish();
}
