// libcudadevrt.a: CMake links every CUDA program with it. In NVIDIA's toolkit it is the device code behind kernels that launch kernels, which ghostwarp
// does not support (a program that uses them does not compile), so there is nothing in it.
extern "C" __attribute__((visibility("hidden"))) const char __gwNoDeviceRuntime = 0;
