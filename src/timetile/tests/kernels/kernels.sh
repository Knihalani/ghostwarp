#!/bin/bash
# Compiles stencils.cu to the PTX that the tests load. Needs clang with the NVPTX target; no CUDA installation.
cd "$(dirname "$0")" || exit 1
for level in O0 O1 O3; do
  clang++ -x cuda --cuda-device-only --cuda-gpu-arch=sm_70 -nocudainc -nocudalib -fdeclspec -$level -S stencils.cu -o stencils_$level.ptx || exit 1
done
