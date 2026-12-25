# Module planner.
gw_module(timetile SOURCES timetile.cpp slopes.cpp trapezoids.cpp stencil.cpp row_code.cpp vector_tiles.cpp activity.cpp temporal.cpp DEPS gw_plancore gw_analysis gw_base LLVM)
gw_isa_sources(gw_timetile avx512base temporal.cpp)
gw_test(timetile MODULE planner SOURCES tests/contract_test.cpp tests/tiles_test.cpp tests/vectors_test.cpp tests/engine_test.cpp LIBS gw_timetile)
if(TARGET test_timetile)
  target_compile_definitions(test_timetile PRIVATE GW_TIMETILE_KERNELS="${CMAKE_CURRENT_SOURCE_DIR}/tests/kernels")
endif()

# Speed of the vector tiles: timetile_bench, by hand, under tools/cpu-lock exclusive.
if(GW_BUILD_BENCH AND GW_BUILD_TESTS)
  add_executable(timetile_bench EXCLUDE_FROM_ALL tests/bench.cpp)
  target_compile_definitions(timetile_bench PRIVATE GW_TIMETILE_KERNELS="${CMAKE_CURRENT_SOURCE_DIR}/tests/kernels")
  target_link_libraries(timetile_bench PRIVATE gw_flags gw_timetile)
endif()
