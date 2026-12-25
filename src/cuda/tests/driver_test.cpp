// The driver API and NVRTC together: compile a string, load it, launch it.
#include <dlfcn.h>

#include <numeric>
#include <string>
#include <vector>

#include "cuda.h"
#include "nvrtc.h"
#include "support/gw_test.h"

namespace {

#define OK(call) ASSERT_EQ(call, CUDA_SUCCESS)

constexpr char kSource[] = R"(
#include "factor.h"
__constant__ int bias = 5;
namespace app {
template <class T, int N> __global__ void scale(T* p, T f, int n) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) p[i] = p[i] * f + N * FACTOR + bias;
}
}
extern "C" __global__ void plain(int* p, char a, double b) { p[threadIdx.x] = a + (int)b + threadIdx.x; }
)";

struct Compiled { std::string ptx, scale, bias; std::vector<char> cubin; };

void compile(Compiled* out) {
  nvrtcProgram p;
  const char *header = "#define FACTOR SCALE\n", *name = "factor.h";
  ASSERT_EQ(nvrtcCreateProgram(&p, kSource, "test.cu", 1, &header, &name), NVRTC_SUCCESS);
  ASSERT_EQ(nvrtcAddNameExpression(p, "app::scale<float, 3>"), NVRTC_SUCCESS);
  ASSERT_EQ(nvrtcAddNameExpression(p, "&bias"), NVRTC_SUCCESS);
  const char* unready;
  EXPECT_EQ(nvrtcGetLoweredName(p, "&bias", &unready), NVRTC_ERROR_NO_LOWERED_NAMES_BEFORE_COMPILATION);
  const char* options[] = {"--gpu-architecture=compute_75", "--std=c++17", "-D", "SCALE=100", "-default-device"};
  const nvrtcResult r = nvrtcCompileProgram(p, 5, options);
  size_t n;
  ASSERT_EQ(nvrtcGetProgramLogSize(p, &n), NVRTC_SUCCESS);
  std::string log(n, 0);
  ASSERT_EQ(nvrtcGetProgramLog(p, log.data()), NVRTC_SUCCESS);
  ASSERT_EQ(r, NVRTC_SUCCESS) << log;
  const char *scale, *bias;
  ASSERT_EQ(nvrtcGetLoweredName(p, "app::scale<float, 3>", &scale), NVRTC_SUCCESS);
  ASSERT_EQ(nvrtcGetLoweredName(p, "&bias", &bias), NVRTC_SUCCESS);
  EXPECT_EQ(nvrtcGetLoweredName(p, "app::scale<int, 3>", &unready), NVRTC_ERROR_NAME_EXPRESSION_NOT_VALID);
  out->scale = scale;
  out->bias = bias;
  ASSERT_EQ(nvrtcGetPTXSize(p, &n), NVRTC_SUCCESS);
  out->ptx.resize(n);
  ASSERT_EQ(nvrtcGetPTX(p, out->ptx.data()), NVRTC_SUCCESS);
  ASSERT_EQ(nvrtcGetCUBINSize(p, &n), NVRTC_SUCCESS);
  out->cubin.resize(n);
  ASSERT_EQ(nvrtcGetCUBIN(p, out->cubin.data()), NVRTC_SUCCESS);
  ASSERT_EQ(nvrtcDestroyProgram(&p), NVRTC_SUCCESS);
}
const Compiled& compiled() {
  static Compiled c;
  if (c.ptx.empty()) compile(&c);
  return c;
}

}  // namespace

TEST(Nvrtc, ReportsCompilationErrorsWithTheProgramsName) {
  nvrtcProgram p;
  ASSERT_EQ(nvrtcCreateProgram(&p, "__global__ void k() { undeclared(); }", "mistake.cu", 0, nullptr, nullptr), NVRTC_SUCCESS);
  EXPECT_EQ(nvrtcCompileProgram(p, 0, nullptr), NVRTC_ERROR_COMPILATION);
  size_t n = 0;
  ASSERT_EQ(nvrtcGetProgramLogSize(p, &n), NVRTC_SUCCESS);
  std::string log(n, 0);
  ASSERT_EQ(nvrtcGetProgramLog(p, log.data()), NVRTC_SUCCESS);
  EXPECT_NE(log.find("mistake.cu:1:"), std::string::npos) << log;
  EXPECT_NE(log.find("undeclared"), std::string::npos) << log;
  EXPECT_EQ(nvrtcGetPTXSize(p, &n), NVRTC_ERROR_INVALID_PROGRAM);
  nvrtcDestroyProgram(&p);
}

TEST(Driver, RunsWhatNvrtcCompiled) {
  const Compiled& c = compiled();
  ASSERT_FALSE(c.ptx.empty());
  OK(cuInit(0));
  CUdevice device;
  CUcontext context, current;
  OK(cuDeviceGet(&device, 0));
  OK(cuCtxCreate(&context, 0, device));
  OK(cuCtxGetCurrent(&current));
  EXPECT_EQ(current, context);
  for (const void* image : {static_cast<const void*>(c.ptx.data()), static_cast<const void*>(c.cubin.data())}) {
    CUmodule m;
    CUfunction scale;
    CUdeviceptr bias, p;
    size_t bytes;
    OK(cuModuleLoadData(&m, image));
    OK(cuModuleGetFunction(&scale, m, c.scale.c_str()));
    OK(cuModuleGetGlobal(&bias, &bytes, m, c.bias.c_str()));
    EXPECT_EQ(bytes, 4u);
    const int n = 1000;
    std::vector<float> v(n), got(n);
    std::iota(v.begin(), v.end(), 0.0f);
    OK(cuMemAlloc(&p, n * 4));
    OK(cuMemcpyHtoD(p, v.data(), n * 4));
    float f = 2;
    int count = n;
    void* params[] = {&p, &f, &count};
    OK(cuLaunchKernel(scale, 8, 1, 1, 128, 1, 1, 0, nullptr, params, nullptr));
    OK(cuMemsetD32(bias, 7, 1));  // after the first launch and before the second
    struct { CUdeviceptr p; float f; int n; } packed{p, 1, n};
    size_t size = sizeof packed;
    void* extra[] = {CU_LAUNCH_PARAM_BUFFER_POINTER, &packed, CU_LAUNCH_PARAM_BUFFER_SIZE, &size, CU_LAUNCH_PARAM_END};
    OK(cuLaunchKernel(scale, 8, 1, 1, 128, 1, 1, 0, nullptr, nullptr, extra));
    OK(cuMemcpyDtoH(got.data(), p, n * 4));
    for (int i = 0; i < n; i++) ASSERT_EQ(got[i], 2.0f * i + 305 + 307) << i;

    CUfunction plain;
    OK(cuModuleGetFunction(&plain, m, "plain"));
    char a = 3;
    double b = 40.5;
    void* plain_params[] = {&p, &a, &b};
    CUstream s;
    CUevent e;
    OK(cuStreamCreate(&s, 0));
    OK(cuEventCreate(&e, 0));
    OK(cuLaunchKernel(plain, 1, 1, 1, 64, 1, 1, 0, s, plain_params, nullptr));
    OK(cuEventRecord(e, s));
    OK(cuEventSynchronize(e));
    std::vector<int> ints(64);
    OK(cuMemcpyDtoH(ints.data(), p, 64 * 4));
    for (int i = 0; i < 64; i++) ASSERT_EQ(ints[i], 43 + i);
    OK(cuEventDestroy(e));
    OK(cuStreamDestroy(s));
    OK(cuMemFree(p));
    EXPECT_EQ(cuModuleGetFunction(&plain, m, "missing"), CUDA_ERROR_NOT_FOUND);
    OK(cuModuleUnload(m));
  }
  OK(cuCtxDestroy(context));
}

TEST(Driver, LinksSeveralPtxFiles) {
  char one[] = ".version 7.0\n.target sm_70\n.address_size 64\n"
               ".extern .func (.param .b32 r) twice(.param .b32 x);\n"
               ".visible .entry k(.param .u64 p) {\n .reg .b64 %rd<2>; .reg .b32 %r<4>;\n ld.param.u64 %rd1, [p];\n mov.u32 %r1, 21;\n"
               " { .param .b32 a; .param .b32 b; st.param.b32 [a], %r1; call (b), twice, (a); ld.param.b32 %r2, [b]; }\n"
               " st.global.u32 [%rd1], %r2;\n ret;\n}\n";
  char two[] = ".version 7.0\n.target sm_70\n.address_size 64\n"
               ".visible .func (.param .b32 r) twice(.param .b32 x) {\n .reg .b32 %r<3>;\n ld.param.u32 %r1, [x];\n add.u32 %r2, %r1, %r1;\n"
               " st.param.b32 [r], %r2;\n ret;\n}\n";
  CUlinkState link;
  void* image;
  size_t bytes;
  OK(cuLinkCreate(0, nullptr, nullptr, &link));
  OK(cuLinkAddData(link, CU_JIT_INPUT_PTX, one, sizeof one, "one", 0, nullptr, nullptr));
  OK(cuLinkAddData(link, CU_JIT_INPUT_PTX, two, sizeof two, "two", 0, nullptr, nullptr));
  OK(cuLinkComplete(link, &image, &bytes));
  CUmodule m;
  CUfunction k;
  CUdeviceptr p;
  OK(cuModuleLoadData(&m, image));
  OK(cuLinkDestroy(link));
  OK(cuModuleGetFunction(&k, m, "k"));
  OK(cuMemAlloc(&p, 4));
  void* params[] = {&p};
  OK(cuLaunchKernel(k, 1, 1, 1, 1, 1, 1, 0, nullptr, params, nullptr));
  int got = 0;
  OK(cuMemcpyDtoH(&got, p, 4));
  EXPECT_EQ(got, 42);
  OK(cuMemFree(p));
  OK(cuModuleUnload(m));
}

TEST(Driver, SaysWhatIsWrong) {
  CUmodule m;
  char log[512] = "";
  CUjit_option options[] = {CU_JIT_ERROR_LOG_BUFFER, CU_JIT_ERROR_LOG_BUFFER_SIZE_BYTES};
  void* values[] = {log, reinterpret_cast<void*>(sizeof log)};
  const std::string head = ".version 7.0\n.target sm_70\n.address_size 64\n";
  EXPECT_EQ(cuModuleLoadDataEx(&m, (head + ".visible .entry k() {\n.reg .b32 %r<3>;\nadd.u32 %r1 %r2;\nret; }\n").c_str(), 2, options, values),
            CUDA_ERROR_INVALID_PTX);
  EXPECT_NE(std::string(log).find("6"), std::string::npos) << "no line number in: " << log;
  EXPECT_EQ(cuModuleLoadData(&m, (head + ".visible .entry k() { nonsense.u32 %r1; ret; }\n").c_str()), CUDA_ERROR_NOT_SUPPORTED);  // an unknown opcode
  EXPECT_EQ(cuModuleLoadData(&m, "\177ELF, and then nothing that we could use"), CUDA_ERROR_NO_BINARY_FOR_GPU);
  EXPECT_EQ(cuModuleLoad(&m, "/no/such/file.ptx"), CUDA_ERROR_FILE_NOT_FOUND);
  CUdevice d;
  EXPECT_EQ(cuDeviceGet(&d, 1), CUDA_ERROR_INVALID_DEVICE);
  const char* name;
  OK(cuGetErrorName(CUDA_ERROR_INVALID_PTX, &name));
  EXPECT_STREQ(name, "CUDA_ERROR_INVALID_PTX");
  int value;
  EXPECT_EQ(cuDeviceGetAttribute(&value, CU_DEVICE_ATTRIBUTE_MAXIMUM_SURFACE1D_WIDTH, 0), CUDA_ERROR_NOT_SUPPORTED);
}

TEST(Driver, ExportsNamesWithAndWithoutSuffix) {
  for (const char* n : {"cuMemAlloc", "cuMemAlloc_v2", "cuMemcpyHtoD_v2", "cuLaunchKernel", "cuStreamDestroy_v2", "cuLinkCreate_v2"}) {
    EXPECT_NE(dlsym(RTLD_DEFAULT, n), nullptr) << n;
  }
}
