# tests/support is shared and frozen; tests/oracle and tests/fuzz belong to module verify. Unit tests live next to their module.
add_library(gw_test_support STATIC support/mini_jit.cpp support/samples.cpp support/reference.cpp)
target_include_directories(gw_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(gw_test_support PUBLIC gw_flags GTest::gtest PRIVATE gw_llvm)
gw_test(support SOURCES support/samples_test.cpp LIBS gw_base)

gw_header_check(
  ghostwarp/ghostwarp.h ghostwarp/ghostwarp.hpp ghostwarp/fastpath.h ghostwarp/dense.h ghostwarp/prim.h ghostwarp/llm.h
  base/types.h base/status.h base/env.h base/cpu.h base/kernel_info.h base/kernel_ir.h base/abi.h
  ptx/frontend.h interp/interp.h analysis/footprint.h analysis/summary.h mathlib/mathlib.h
  jit/canonical.h jit/backend.h jit/plan.h jit/engine.h vec/vec.h reform/reform.h tier0/tier0.h
  runtime/pool.h runtime/arena.h runtime/ledger.h runtime/op.h runtime/device.h runtime/trace.h
  planner/graph.h planner/pass.h planner/planner.h lift/lift.h timetile/timetile.h cuda/registry.h)

add_test(NAME contract.frozen_headers COMMAND ${PROJECT_SOURCE_DIR}/tools/frozen-headers check)
set_tests_properties(contract.frozen_headers PROPERTIES LABELS contract)

# The whole engine through the public API: is every part used where it should be?
gw_test(fires MODULE integration SOURCES integration/fires_test.cpp LIBS ghostwarp)
if(TARGET test_fires)
  target_compile_definitions(test_fires PRIVATE GW_CORPUS="${PROJECT_SOURCE_DIR}/src/ptx/tests/corpus")
endif()

add_subdirectory(oracle)
add_subdirectory(fuzz)
