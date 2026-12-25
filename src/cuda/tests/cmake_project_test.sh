#!/usr/bin/env bash
# A CMake project with LANGUAGES CUDA, configured, built and run with the toolkit. usage: cmake_project_test.sh TOOLKIT CLANG++
set -euo pipefail
toolkit=$1 clang=$(command -v "$2")
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
cat > "$dir/CMakeLists.txt" <<'END'
cmake_minimum_required(VERSION 3.20)
project(demo LANGUAGES CXX CUDA)
add_executable(demo main.cpp kernel.cu)
target_compile_features(demo PRIVATE cxx_std_17)
set_target_properties(demo PROPERTIES LINKER_LANGUAGE CUDA)
END
cat > "$dir/kernel.cu" <<'END'
__global__ void square(int* p) { p[threadIdx.x] = threadIdx.x * threadIdx.x; }
int run() {
  int* p;
  cudaMallocManaged(&p, 64 * sizeof(int));
  square<<<1, 64>>>(p);
  cudaDeviceSynchronize();
  return cudaGetLastError() == cudaSuccess ? p[63] : -1;
}
END
echo 'int run(); int main() { return run() == 63 * 63 ? 0 : 1; }' > "$dir/main.cpp"
cmake -S "$dir" -B "$dir/build" -DCMAKE_CXX_COMPILER="$clang" -DCMAKE_CUDA_COMPILER="$clang" -DCUDAToolkit_ROOT="$toolkit" \
  -DCMAKE_CUDA_RUNTIME_LIBRARY=Shared -DCMAKE_CUDA_ARCHITECTURES=70 -DCMAKE_BUILD_RPATH="$toolkit/lib64"
cmake --build "$dir/build"
"$dir/build/demo"
echo ok
