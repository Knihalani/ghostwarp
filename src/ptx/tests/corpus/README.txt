PTX that clang 18 wrote for 26 CUDA programs (matmul, nbody, reduce, histogram, scan, bitonic sort, path tracing, warp operations, conversions, ...), in several
flavours, plus files written by hand that use the instructions compilers rarely emit. Identical files are kept once.

  O3_sm70      clang++ -x cuda --cuda-device-only -S -O3 --cuda-gpu-arch=sm_70
  O0_sm70      the same with -O0: everything through memory, in the depot
  O1_g         -O1 -g: line tables and DWARF sections in the text
  O3_fast      -ffast-math -fcuda-flush-denormals-to-zero, where that changed anything
  O3_half      -O3 with _Float16 enabled
  O3_rdc       -fgpu-rdc: extern functions and variables
  regressions  kernels that this front end once got wrong
  handwritten  redux, carry chains, math functions, one warp at a time, and a zoo of rare instructions
