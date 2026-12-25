// The same kernels (headline.cl) through pocl 5 on the same CPU. --variant PROBLEM or PROBLEM:KERNEL. A program of its own, because pocl brings its own LLVM.
// scan and reduction have no twin: they were not translated.
#define CL_TARGET_OPENCL_VERSION 120
#include <CL/cl.h>

#include <algorithm>
#include <fstream>
#include <sstream>

#include "problem.h"
using namespace headline;

namespace {

void must(cl_int code, const char* what) {
  if (code != CL_SUCCESS) fail(std::string("OpenCL: ") + what + " failed with " + std::to_string(code));
}

struct OpenCl {
  cl_context context;
  cl_command_queue queue;
  cl_program program;

  OpenCl() {
    cl_platform_id platform;
    cl_device_id device;
    cl_int code;
    must(clGetPlatformIDs(1, &platform, nullptr), "clGetPlatformIDs");
    must(clGetDeviceIDs(platform, CL_DEVICE_TYPE_ALL, 1, &device, nullptr), "clGetDeviceIDs");
    context = clCreateContext(nullptr, 1, &device, nullptr, nullptr, &code), must(code, "clCreateContext");
    queue = clCreateCommandQueue(context, device, 0, &code), must(code, "clCreateCommandQueue");
    std::stringstream text;
    text << std::ifstream(HEADLINE_SOURCE_DIR "/headline.cl").rdbuf();
    const std::string source = text.str();
    const char* s = source.c_str();
    program = clCreateProgramWithSource(context, 1, &s, nullptr, &code), must(code, "clCreateProgramWithSource");
    if (clBuildProgram(program, 1, &device, "-cl-mad-enable", nullptr, nullptr) != CL_SUCCESS) {
      char log[4096] = "";
      clGetProgramBuildInfo(program, device, CL_PROGRAM_BUILD_LOG, sizeof log - 1, log, nullptr);
      fail(log);
    }
  }
  cl_mem buffer(const Array& a) const {
    cl_int code;
    cl_mem m = clCreateBuffer(context, CL_MEM_USE_HOST_PTR | CL_MEM_READ_WRITE, a.bytes, a.p, &code);
    must(code, "clCreateBuffer");
    return m;
  }
  template <class... Args>
  cl_kernel kernel(const char* name, Args... args) const {
    cl_int code;
    cl_kernel k = clCreateKernel(program, name, &code);
    must(code, "clCreateKernel");
    cl_uint i = 0;
    (must(clSetKernelArg(k, i++, sizeof args, &args), "clSetKernelArg"), ...);
    return k;
  }
  void launch(cl_kernel k, size_t x, size_t y, size_t block_x, size_t block_y) const {
    const size_t global[2] = {x, y}, local[2] = {block_x, block_y};
    must(clEnqueueNDRangeKernel(queue, k, y ? 2 : 1, nullptr, global, local, 0, nullptr, nullptr), "clEnqueueNDRangeKernel");
  }
  void finish() const { must(clFinish(queue), "clFinish"); }
};

int launches(const Options& o, const OpenCl& cl, bool is_small) {  // as in launch.cu
  Array y(256 * 4);
  cl_mem buffer = cl.buffer(y);
  const cl_kernel k = is_small ? cl.kernel("small", buffer, 0.5f) : cl.kernel("empty");
  auto batch = [&] {
    for (long i = 0; i < o.size; i++) cl.launch(k, 256, 0, 256, 0);
    cl.finish();
  };
  Timing t;
  double start = now();
  batch();
  t.first = now() - start;
  for (double end = now() + o.seconds; now() < end;) batch();
  const long repeat = 1 + 2000 / o.size;
  for (double end = now() + o.seconds; now() < end;) {
    start = now();
    for (long i = 0; i < repeat; i++) batch();
    t.samples.push_back((now() - start) / double(repeat * o.size));
  }
  for (int i = 0; is_small && i < 256; i++)
    if (y.as<float>()[i] != 2) fail("launch: wrong result");  // y -> y / 2 + 1, very often
  std::printf("{");
  print_samples(t);
  std::printf(", \"error\": 0, \"same_bits\": true}\n");
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  const Options o(argc, argv);
  const std::string name = o.variant.substr(0, o.variant.find(':')), kernel = name.size() == o.variant.size() ? "" : o.variant.substr(name.size() + 1);
  const OpenCl cl;
  if (name == "launch") return launches(o, cl, kernel == "small");
  Problem p = make_problem(name, o.size);
  const int n = int(p.n), w = p.width, h = p.height;
  Runner r;
  const cl_mem out = cl.buffer(p.out);
  std::vector<cl_mem> in;
  for (const Array& a : p.in) in.push_back(cl.buffer(a));
  if (name == "matmul") {
    r.run = [&, k = cl.kernel("matmul", in[0], in[1], out, n)] { cl.launch(k, size_t(n), size_t(n), 16, 16), cl.finish(); };
  } else if (name == "jacobi") {
    static Array second(p.out.bytes);
    const cl_mem other = cl.buffer(second);
    r.prepare = [&p] { std::memcpy(p.out.p, p.in[0].p, p.out.bytes); };
    r.run = [&, there = cl.kernel("jacobi_step", out, other, w, h), back = cl.kernel("jacobi_step", other, out, w, h)] {
      for (int s = 0; s < p.steps; s++) cl.launch(s % 2 ? back : there, size_t(w), size_t(h), 32, 16);
      cl.finish();
    };
  } else if (name == "dft") {
    r.run = [&, k = cl.kernel("dft", in[0], out, n)] { cl.launch(k, size_t(n), 0, 128, 0), cl.finish(); };
  } else if (name == "nbody") {
    r.prepare = [&p] { std::memset(p.out.p, 0, p.out.bytes); };
    r.run = [&, k = cl.kernel("accelerate", in[0], out, n, kTimeStep)] { cl.launch(k, size_t(n), 0, 128, 0), cl.finish(); };
  } else if (name == "mandelbrot") {
    r.run = [&, k = cl.kernel("mandelbrot", out, w, h, kMandelbrotLimit)] { cl.launch(k, size_t(w + 15) / 16 * 16, size_t(h + 15) / 16 * 16, 16, 16), cl.finish(); };
  } else if (name == "histogram") {
    const bool shared = kernel == "shared";
    r.prepare = [&p] { std::memset(p.out.p, 0, p.out.bytes); };
    r.run = [&, shared, k = cl.kernel(shared ? "histogram_shared" : "histogram_global", in[0], out, n)] {
      cl.launch(k, shared ? 64 * 256 : size_t(n + 255) / 256 * 256, 0, 256, 0), cl.finish();
    };
  } else if (name == "sort") {
    r.prepare = [&p] { std::memcpy(p.out.p, p.in[0].p, p.out.bytes); };
    r.run = [&, k = cl.kernel("compare_and_swap", out, 0, 0)] {
      for (int length = 2; length <= n; length *= 2)
        for (int distance = length / 2; distance > 0; distance /= 2) {
          must(clSetKernelArg(k, 1, sizeof distance, &distance), "clSetKernelArg"), must(clSetKernelArg(k, 2, sizeof length, &length), "clSetKernelArg");
          cl.launch(k, size_t(n), 0, 256, 0);
        }
      cl.finish();
    };
  } else {
    fail("no OpenCL twin of " + name);
  }
  return run_problem(p, o, r);
}
