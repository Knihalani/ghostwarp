#!/bin/bash
# Options of gwcc that the example programs do not use. usage: gwcc_test.sh <gwcc>
set -u
gwcc=$1
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
cd "$dir"
failed=0
check() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "WRONG $1: got '$2', expected '$3'"; failed=1; fi; }

mkdir inc sys "with space"
echo '#define FROM_INC 1' > inc/a.h
echo '#define FROM_SYS 2' > sys/b.h
cat > k.cu <<'CU'
#include <cuda_runtime.h>
#include <stdio.h>
#include "a.h"
#include <b.h>
__global__ void k(float* p) { p[0] = sinf(p[0]) / p[1] + FROM_INC + FROM_SYS + EXTRA; }
int from_host();
int main() {
  float *d, h[2] = {0, 1};
  cudaMalloc(&d, sizeof h);
  cudaMemcpy(d, h, sizeof h, cudaMemcpyHostToDevice);
  k<<<1, 1>>>(d);
  cudaMemcpy(h, d, sizeof h, cudaMemcpyDeviceToHost);
  printf("%g\n", h[0] + from_host());
  return cudaGetLastError();
}
CU
echo 'int from_host() { return 100; }' > host.cpp

"$gwcc" -I inc -isystem sys -D EXTRA=4 -gencode arch=compute_70,code=sm_70 -gencode 'arch=compute_80,code=\"sm_80,compute_80\"' -O2 --std=c++20 \
  -Xcompiler -Wall,-Wno-unused --extended-lambda -Xptxas -v -Wno-deprecated-gpu-targets k.cu host.cpp -o "with space/one"
check "cu and cpp in one command" "$("with space/one")" 107

"$gwcc" -Iinc -isystem sys -DEXTRA=4 -use_fast_math -c k.cu -o k.o && "$gwcc" -c host.cpp && "$gwcc" k.o host.o -o two
check "compile, then link" "$(./two)" 107

"$gwcc" -Iinc -isystem sys -DEXTRA=4 -MD -MF k.d -c k.cu -o k.o
check "dependency file" "$(grep -c 'inc/a.h' k.d)" 1

"$gwcc" -Iinc -isystem sys -DEXTRA=4 -shared -DFROM_LIBRARY k.cu host.cpp -o libk.so
check "shared library" "$(nm -D --defined-only libk.so | grep -c ' T main')" 1

"$gwcc" -Iinc -isystem sys -DEXTRA=4 -arch=sm_80 -ptx k.cu
check "PTX" "$(grep -c '^\.target sm_80' k.ptx)" 1

# The headers for files that are not CUDA: plain C and C++ with the host compiler.
include=$(dirname "$gwcc")/../include
printf '#include <cuda.h>\n#include <cuda_runtime.h>\n#include <nvrtc.h>\nfloat f(void) { float4 v = make_float4(1, 2, 3, 4); return v.y; }\n' > plain.c
cp plain.c plain.cpp
"$GW_CLANG" -x c -Wall -Werror -fsyntax-only -I"$include" plain.c && "$GW_CLANG" -x c++ -Wall -Werror -fsyntax-only -I"$include" plain.cpp
check "headers in C and C++" "$?" 0

check "version" "$("$gwcc" --version | grep -o 'release [0-9.]*')" "release 12.1"
"$gwcc" -lib k.o -o k.a 2> message; check "refuses -lib" "$?" 1
echo 'int main() { return not_declared; }' > bad.cu
"$gwcc" bad.cu -o bad 2> message; status=$?
check "compile errors are errors" "$((status != 0)) $(grep -c 'not_declared' message) $(ls bad 2>/dev/null)" "1 2 "
exit $failed
