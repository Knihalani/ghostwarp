# Module vec: the scalar and the whole-function vectorising back end. compile.cpp drives; see the comment at the top of each header.
gw_module(vec
  SOURCES
    wfv_backend.cpp scalar_backend.cpp choose.cpp compile.cpp
    ir_util.cpp tile.cpp prepare.cpp guards.cpp linear_index.cpp agree.cpp
    shape.cpp plan.cpp suspend.cpp
    emitter.cpp emit_ops.cpp emit_position.cpp emit_memory.cpp emit_fields.cpp emit_warp.cpp combine.cpp
    entries.cpp
  DEPS gw_analysis gw_mathlib gw_canonical gw_base LLVM)
gw_test(vec SOURCES tests/contract_test.cpp LIBS gw_vec gw_runtime)
gw_test(vec_regression MODULE vec SOURCES tests/regression_test.cpp tests/random_kernel.cpp tests/run_kernel.cpp LIBS gw_vec gw_runtime)
if(TARGET test_vec_regression)
  target_compile_definitions(test_vec_regression PRIVATE GW_VEC_TEST_KERNELS="${CMAKE_CURRENT_SOURCE_DIR}/tests/kernels")
endif()
# The limit is wall-clock time: tools/cpu-lock stops tests while a benchmark is running.
gw_test(vec_fuzz MODULE vec SOURCES tests/fuzz_test.cpp tests/random_kernel.cpp tests/run_kernel.cpp LIBS gw_vec gw_runtime TIMEOUT 300)
gw_test(vec_proposals MODULE vec SOURCES tests/proposals_test.cpp tests/problems.cpp LIBS gw_vec gw_runtime)
if(TARGET test_vec_proposals)
  target_compile_definitions(test_vec_proposals PRIVATE GW_VEC_TEST_KERNELS="${CMAKE_CURRENT_SOURCE_DIR}/tests/kernels")
endif()

# Speed of the generated code, see the top of the file. Built on request only.
if(TARGET test_vec)
  add_executable(vec_bench EXCLUDE_FROM_ALL tests/bench.cpp tests/problems.cpp)
  target_link_libraries(vec_bench PRIVATE gw_flags gw_vec gw_runtime gw_test_support GTest::gtest)
  target_compile_definitions(vec_bench PRIVATE GW_VEC_TEST_KERNELS="${CMAKE_CURRENT_SOURCE_DIR}/tests/kernels")
endif()
