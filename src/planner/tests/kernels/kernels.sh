#!/bin/bash
# Compiles vectors.cu to the PTX that stack_test.cpp loads. Needs clang with the NVPTX target; no CUDA installation.
cd "$(dirname "$0")" || exit 1
clang++ -x cuda --cuda-device-only --cuda-gpu-arch=sm_70 -nocudainc -nocudalib -fdeclspec -O3 -S vectors.cu -o vectors.ptx
