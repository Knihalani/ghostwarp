// The right answers, computed as plainly as possible: one thread, no fast-math, no vector code by hand. Floating-point sums are done in double.
#include <algorithm>

#include "problem.h"
using namespace headline;

static int escape(int px, int py, int width, int height, int limit) {
  const double cx = -2.2 + 3.2 * px / width, cy = -1.2 + 2.4 * py / height;
  double x = 0, y = 0;
  int n = 0;
  while (n < limit && x * x + y * y <= 4.0) {
    const double t = x * x - y * y + cx;
    y = 2 * x * y + cy, x = t, n++;
  }
  return n;
}

int main(int argc, char** argv) {
  const Options o(argc, argv);
  Problem p = make_problem(o.variant, o.size);
  const long n = p.n;
  if (p.name == "matmul") {
    const float *a = p.in[0].as<float>(), *b = p.in[1].as<float>();
    std::vector<double> row(static_cast<size_t>(n));
    for (long i = 0; i < n; i++) {
      std::fill(row.begin(), row.end(), 0.0);
      for (long k = 0; k < n; k++)
        for (long j = 0; j < n; j++) row[size_t(j)] += double(a[i * n + k]) * double(b[k * n + j]);
      for (long j = 0; j < n; j++) p.out.as<float>()[i * n + j] = float(row[size_t(j)]);
    }
  } else if (p.name == "jacobi") {
    float *from = p.in[0].as<float>(), *to = p.out.as<float>();
    const long w = p.width, h = p.height;
    std::memcpy(to, from, p.out.bytes);  // the edge stays as it is
    for (int s = 0; s < p.steps; s++, std::swap(from, to))
      for (long y = 1; y < h - 1; y++)
        for (long i = y * w + 1; i < y * w + w - 1; i++) to[i] = 0.25f * (from[i - 1] + from[i + 1] + from[i - w] + from[i + w]);
    if (from != p.out.as<float>()) std::memcpy(p.out.p, from, p.out.bytes);
  } else if (p.name == "dft") {
    const float* x = p.in[0].as<float>();
    std::vector<double> c(static_cast<size_t>(n)), s(static_cast<size_t>(n));
    for (long i = 0; i < n; i++) c[size_t(i)] = std::cos(-2 * M_PI * double(i) / double(n)), s[size_t(i)] = std::sin(-2 * M_PI * double(i) / double(n));
    for (long i = 0; i < n; i++) {
      double re = 0, im = 0;
      for (long k = 0; k < n; k++) {
        const size_t t = size_t(i * k % n);
        re += x[2 * k] * c[t] - x[2 * k + 1] * s[t], im += x[2 * k] * s[t] + x[2 * k + 1] * c[t];
      }
      p.out.as<float>()[2 * i] = float(re), p.out.as<float>()[2 * i + 1] = float(im);
    }
  } else if (p.name == "nbody") {
    const float* q = p.in[0].as<float>();
    for (long i = 0; i < n; i++) {
      double a[3] = {};
      for (long j = 0; j < n; j++) {
        double d[3], d2 = double(0.01f);
        for (int k = 0; k < 3; k++) d[k] = double(q[4 * j + k]) - double(q[4 * i + k]), d2 += d[k] * d[k];
        const double inverse = 1 / std::sqrt(d2), scale = q[4 * j + 3] * inverse * inverse * inverse;
        for (int k = 0; k < 3; k++) a[k] += d[k] * scale;
      }
      for (int k = 0; k < 3; k++) p.out.as<float>()[4 * i + k] = float(a[k] * double(kTimeStep));
    }
  } else if (p.name == "mandelbrot") {
    for (int y = 0; y < p.height; y++)
      for (int x = 0; x < p.width; x++) p.out.as<int>()[long(y) * p.width + x] = escape(x, y, p.width, p.height, kMandelbrotLimit);
  } else if (p.name == "histogram") {
    for (long i = 0; i < n; i++) p.out.as<unsigned>()[p.in[0].as<uint8_t>()[i]]++;
  } else if (p.name == "scan") {
    int sum = 0;
    for (long i = 0; i < n; i++) p.out.as<int>()[i] = sum, sum += p.in[0].as<int>()[i];
  } else if (p.name == "sort") {
    std::memcpy(p.out.p, p.in[0].p, p.out.bytes);
    std::sort(p.out.as<uint32_t>(), p.out.as<uint32_t>() + n);
  } else if (p.name == "reduction") {
    for (long i = 0; i < n; i++) *p.out.as<int64_t>() += p.in[0].as<int>()[i];
  }
  const std::string path = o.references + "/" + p.name + "-" + std::to_string(n);
  FILE* f = std::fopen((path + ".new").c_str(), "wb");
  if (!f || std::fwrite(p.out.p, 1, p.out.bytes, f) != p.out.bytes || std::fclose(f)) fail("cannot write " + path);
  return std::rename((path + ".new").c_str(), path.c_str());
}
