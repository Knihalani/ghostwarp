# Module verify. gwbench reaches the engine through the public C API only. Measure with run.py, which takes tools/cpu-lock exclusive.
find_package(OpenMP QUIET COMPONENTS CXX)
find_library(BENCH_OPENBLAS openblas)
find_library(BENCH_OPENCL OpenCL)
find_library(BENCH_ONEDNN dnnl)
if(NOT OpenMP_CXX_FOUND OR NOT BENCH_OPENBLAS OR NOT BENCH_OPENCL)
  message(STATUS "gwbench: not built. It needs OpenMP, OpenBLAS and OpenCL (pocl): a comparison without strong competitors is worth nothing")
  return()
endif()

add_library(bench_scalar OBJECT baselines_scalar.cpp)
target_compile_options(bench_scalar PRIVATE -O3 -fno-vectorize -fno-slp-vectorize -fno-math-errno -ffp-contract=off -Wall -Wextra)
add_library(bench_tuned OBJECT baselines_tuned.cpp)
target_compile_options(bench_tuned PRIVATE -O3 -march=native -mprefer-vector-width=512 -ffast-math -fveclib=libmvec -Wall -Wextra)
target_link_libraries(bench_tuned PRIVATE OpenMP::OpenMP_CXX)

set(ptx ${CMAKE_CURRENT_BINARY_DIR}/kernels.ptx)
add_custom_command(OUTPUT ${ptx}
  COMMAND ${GW_CLANGXX} -x cuda --cuda-device-only -nocudainc -nocudalib --cuda-gpu-arch=sm_70 -O3 -S -Wno-unknown-cuda-version
          -Xclang -target-feature -Xclang +ptx63 ${CMAKE_CURRENT_SOURCE_DIR}/kernels.cu -o ${ptx}
  DEPENDS kernels.cu kernels.inl VERBATIM)

# Two programs, because pocl and the engine cannot live in one process: see backend.h.
add_executable(gwbench gwbench.cpp workloads.cpp engine.cpp ${ptx})
target_compile_definitions(gwbench PRIVATE BENCH_PTX="${ptx}")
target_link_libraries(gwbench PRIVATE ghostwarp)
add_executable(gwbench_pocl gwbench.cpp workloads.cpp pocl.cpp)
target_compile_definitions(gwbench_pocl PRIVATE BENCH_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(gwbench_pocl PRIVATE ${BENCH_OPENCL})
foreach(program gwbench gwbench_pocl)
  target_link_libraries(${program} PRIVATE gw_flags bench_scalar bench_tuned OpenMP::OpenMP_CXX ${BENCH_OPENBLAS} mvec m)
  if(BENCH_ONEDNN)
    target_compile_definitions(${program} PRIVATE BENCH_WITH_ONEDNN)
    target_link_libraries(${program} PRIVATE ${BENCH_ONEDNN})
  endif()
endforeach()

if(GW_BUILD_TESTS)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  # All variants of all workloads in the smallest size give the result of the scalar reference. A stub engine counts as "not available".
  add_test(NAME bench.correct COMMAND gwbench --check)
  add_test(NAME bench.correct_pocl COMMAND gwbench_pocl --check)
  add_test(NAME bench.report COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/report.py --self-check)
  set_tests_properties(bench.correct bench.correct_pocl bench.report PROPERTIES LABELS "verify;bench" TIMEOUT 300)
endif()
