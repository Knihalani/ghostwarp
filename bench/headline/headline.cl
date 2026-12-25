// The kernels of the CUDA programs in OpenCL C, for pocl.
kernel void matmul(global const float* a, global const float* b, global float* c, int n) {
  const int row = get_global_id(1), col = get_global_id(0);
  if (row >= n || col >= n) return;
  float sum = 0;
  for (int k = 0; k < n; k++) sum += a[row * n + k] * b[k * n + col];
  c[row * n + col] = sum;
}

kernel void jacobi_step(global const float* in, global float* out, int nx, int ny) {
  const int x = get_global_id(0), y = get_global_id(1);
  if (x >= nx || y >= ny) return;
  const int i = y * nx + x;
  if (x == 0 || y == 0 || x == nx - 1 || y == ny - 1) {
    out[i] = in[i];
    return;
  }
  out[i] = 0.25f * (in[i - 1] + in[i + 1] + in[i - nx] + in[i + nx]);
}

kernel void dft(global const float2* x, global float2* y, uint n) {
  const uint i = get_global_id(0);
  if (i >= n) return;
  float re = 0, im = 0;
  for (uint k = 0; k < n; k++) {
    const float angle = -2.0f * 3.14159265358979f * (float)((i * k) % n) / (float)n;
    const float c = cos(angle), s = sin(angle);
    re += x[k].x * c - x[k].y * s;
    im += x[k].x * s + x[k].y * c;
  }
  y[i].x = re;
  y[i].y = im;
}

kernel void accelerate(global const float4* position, global float4* velocity, int n, float dt) {
  const int i = get_global_id(0);
  if (i >= n) return;
  float ax = 0, ay = 0, az = 0;
  const float4 on = position[i];
  for (int j = 0; j < n; j++) {
    const float4 from = position[j];
    const float dx = from.x - on.x, dy = from.y - on.y, dz = from.z - on.z;
    const float inverse = 1.0f / sqrt(dx * dx + dy * dy + dz * dz + 0.01f);
    const float scale = from.w * inverse * inverse * inverse;
    ax += dx * scale;
    ay += dy * scale;
    az += dz * scale;
  }
  velocity[i].x += ax * dt;
  velocity[i].y += ay * dt;
  velocity[i].z += az * dt;
}

kernel void mandelbrot(global int* image, int width, int height, int limit) {
  const int px = get_global_id(0), py = get_global_id(1);
  if (px >= width || py >= height) return;
  const double cx = -2.2 + 3.2 * px / width, cy = -1.2 + 2.4 * py / height;
  double x = 0, y = 0;
  int n = 0;
  while (n < limit && x * x + y * y <= 4.0) {
    const double t = x * x - y * y + cx;
    y = 2 * x * y + cy;
    x = t;
    n++;
  }
  image[py * width + px] = n;
}

kernel void histogram_global(global const uchar* data, global uint* bins, int n) {
  const int i = get_global_id(0);
  if (i < n) atomic_inc(&bins[data[i]]);
}

kernel void histogram_shared(global const uchar* data, global uint* bins, int n) {
  local uint own[256];
  for (int b = get_local_id(0); b < 256; b += get_local_size(0)) own[b] = 0;
  barrier(CLK_LOCAL_MEM_FENCE);
  for (int i = get_global_id(0); i < n; i += get_global_size(0)) atomic_inc(&own[data[i]]);
  barrier(CLK_LOCAL_MEM_FENCE);
  for (int b = get_local_id(0); b < 256; b += get_local_size(0))
    if (own[b]) atomic_add(&bins[b], own[b]);
}

kernel void compare_and_swap(global uint* v, int distance, int length) {
  const int i = get_global_id(0), partner = i ^ distance;
  if (partner <= i) return;
  const bool ascending = (i & length) == 0;
  const uint a = v[i], b = v[partner];
  if ((a > b) == ascending) {
    v[i] = b;
    v[partner] = a;
  }
}

kernel void empty() {}
kernel void small(global float* y, float a) { y[get_local_id(0)] = y[get_local_id(0)] * a + 1.0f; }
