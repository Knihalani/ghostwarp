/* hello_cl - the program of hello.cpp for OpenCL, to compare with pocl. Compile it by hand: cc -O2 hello_cl.c -lOpenCL. pocl keeps compiled kernels in
 * $POCL_CACHE_DIR: use an empty directory for the first run of a program and a kept one for later runs. */
#define CL_TARGET_OPENCL_VERSION 120
#include <CL/cl.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

static const char* source =
    "kernel void saxpy(int n, global float* restrict y, global const float* restrict x, float a) { int i = get_global_id(0); if (i < n) y[i] = a * x[i] + y[i]; }";
static float x[1024], y[1024];
#define CHECK(call) do { cl_int e_ = (call); if (e_) { fprintf(stderr, "%s: %d\n", #call, e_); return 1; } } while (0)

int main(void) {
  cl_platform_id platform;
  cl_device_id device;
  cl_int e;
  for (int i = 0; i < 1024; i++) { x[i] = (float)i; y[i] = 1; }
  CHECK(clGetPlatformIDs(1, &platform, NULL));
  CHECK(clGetDeviceIDs(platform, CL_DEVICE_TYPE_ALL, 1, &device, NULL));
  cl_context context = clCreateContext(NULL, 1, &device, NULL, NULL, &e);
  CHECK(e);
  cl_command_queue queue = clCreateCommandQueue(context, device, 0, &e);
  CHECK(e);
  cl_program program = clCreateProgramWithSource(context, 1, &source, NULL, &e);
  CHECK(e);
  CHECK(clBuildProgram(program, 1, &device, "", NULL, NULL));
  cl_kernel kernel = clCreateKernel(program, "saxpy", &e);
  CHECK(e);
  cl_mem bx = clCreateBuffer(context, CL_MEM_USE_HOST_PTR, sizeof x, x, &e), by = clCreateBuffer(context, CL_MEM_USE_HOST_PTR, sizeof y, y, &e);
  const int n = 1024;
  const float a = 2;
  CHECK(clSetKernelArg(kernel, 0, sizeof n, &n));
  CHECK(clSetKernelArg(kernel, 1, sizeof by, &by));
  CHECK(clSetKernelArg(kernel, 2, sizeof bx, &bx));
  CHECK(clSetKernelArg(kernel, 3, sizeof a, &a));
  const size_t global = 1024, local = 256;
  CHECK(clEnqueueNDRangeKernel(queue, kernel, 1, NULL, &global, &local, 0, NULL, NULL));
  CHECK(clFinish(queue));
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  const uint64_t done = (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
  CHECK(clEnqueueReadBuffer(queue, by, CL_TRUE, 0, sizeof y, y, 0, NULL, NULL));
  for (int i = 0; i < 1024; i++) if (y[i] != 2 * (float)i + 1) { fprintf(stderr, "wrong result\n"); return 1; }
  (void)!write(3, &done, 8);
  return 0;
}
