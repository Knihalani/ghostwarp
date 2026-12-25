// The launches of a workload through OpenCL: pocl compiles the same kernels_ for the same CPU.
#define CL_TARGET_OPENCL_VERSION 120
#include <CL/cl.h>

#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>

#include "backend.h"

namespace bench {

namespace {

void check(cl_int code, const std::string& what) {
  if (code != CL_SUCCESS) throw std::runtime_error("OpenCL: " + what + " failed with " + std::to_string(code));
}

class Pocl final : public Backend {
 public:
  explicit Pocl(const Workload& w) {
    cl_platform_id platform;
    cl_uint platforms = 0;
    check(clGetPlatformIDs(1, &platform, &platforms), "clGetPlatformIDs");
    cl_device_id device;
    check(clGetDeviceIDs(platform, CL_DEVICE_TYPE_ALL, 1, &device, nullptr), "clGetDeviceIDs");
    cl_int code;
    context_ = clCreateContext(nullptr, 1, &device, nullptr, nullptr, &code);
    check(code, "clCreateContext");
    queue_ = clCreateCommandQueue(context_, device, 0, &code);
    check(code, "clCreateCommandQueue");

    std::stringstream text;
    text << std::ifstream(BENCH_SOURCE_DIR "/kernels.cl").rdbuf();
    const std::string source = text.str();
    const char* s = source.c_str();
    cl_program program = clCreateProgramWithSource(context_, 1, &s, nullptr, &code);
    check(code, "clCreateProgramWithSource");
    if (clBuildProgram(program, 1, &device, "-cl-mad-enable -I" BENCH_SOURCE_DIR, nullptr, nullptr) != CL_SUCCESS) {
      char log[4096] = "";
      clGetProgramBuildInfo(program, device, CL_PROGRAM_BUILD_LOG, sizeof log - 1, log, nullptr);
      throw std::runtime_error(std::string("OpenCL: ") + log);
    }

    for (const Buffer& b : w.buffers) {
      buffers_.push_back(clCreateBuffer(context_, CL_MEM_USE_HOST_PTR | CL_MEM_READ_WRITE, b.bytes, b.data.get(), &code));
      check(code, "clCreateBuffer");
    }
    for (const Launch& l : w.launches) {
      cl_kernel k = clCreateKernel(program, l.kernel.c_str(), &code);
      check(code, "clCreateKernel " + l.kernel);
      for (cl_uint i = 0; i < l.arguments.entries.size(); ++i) {
        const auto& e = l.arguments.entries[i];
        const void* value = &l.arguments.bytes[e.offset];
        if (e.is_pointer) {
          size_t b = 0;
          void* p;
          std::memcpy(&p, value, sizeof p);
          while (b < w.buffers.size() && w.buffers[b].data.get() != p) ++b;
          check(clSetKernelArg(k, i, sizeof(cl_mem), &buffers_.at(b)), "clSetKernelArg");
        } else {
          check(clSetKernelArg(k, i, e.bytes, value), "clSetKernelArg");
        }
      }
      kernels_.push_back(k);
      ranges_.push_back({size_t(l.grid[0]) * l.block[0], l.needs_block ? l.block[0] : 0});
    }
  }

  ~Pocl() override {
    for (cl_kernel k : kernels_) clReleaseKernel(k);
    for (cl_mem m : buffers_) clReleaseMemObject(m);
    clReleaseCommandQueue(queue_);
    clReleaseContext(context_);
  }

  void run() override {
    for (size_t i = 0; i < kernels_.size(); ++i)
      check(clEnqueueNDRangeKernel(queue_, kernels_[i], 1, nullptr, &ranges_[i].first, ranges_[i].second ? &ranges_[i].second : nullptr, 0, nullptr, nullptr), "clEnqueueNDRangeKernel");
    check(clFinish(queue_), "clFinish");
  }

 private:
  cl_context context_ = nullptr;
  cl_command_queue queue_ = nullptr;
  std::vector<cl_kernel> kernels_;
  std::vector<cl_mem> buffers_;
  std::vector<std::pair<size_t, size_t>> ranges_;  // global, local (0: let OpenCL choose)
};

}  // namespace

const char* const Backend::kName = "pocl";

std::unique_ptr<Backend> Backend::make(const Workload& w) { return std::make_unique<Pocl>(w); }

std::shared_ptr<void> Backend::allocate(size_t bytes) { return allocate_coloured(bytes); }

}  // namespace bench
