# Module runtime. Links neither jit nor planner: executors are installed from above.
gw_module(runtime
  SOURCES pool.cpp lead.cpp team.cpp service.cpp fault.cpp worker_memory.cpp memops.cpp arena.cpp registry.cpp scratch.cpp ledger.cpp ops.cpp ring_log.cpp device.cpp inorder.cpp
          fastpath.cpp fast_paths.cpp launch_history.cpp rtcalls.cpp trace.cpp errors.cpp
  DEPS gw_base)

gw_test(runtime SOURCES tests/contract_test.cpp tests/pool_test.cpp tests/arena_test.cpp tests/ledger_test.cpp tests/device_test.cpp tests/fast_path_test.cpp tests/tsan_suppressions.cpp LIBS gw_runtime)
gw_test(runtime_fork MODULE runtime SOURCES tests/fork_test.cpp LIBS gw_runtime)
# The same tests of the pool and the device under other schedules.
foreach(variant random crowded single)
  gw_test(runtime_${variant} MODULE runtime SOURCES tests/env_${variant}.cpp tests/pool_test.cpp tests/device_test.cpp tests/fast_path_test.cpp tests/tsan_suppressions.cpp LIBS gw_runtime)
endforeach()

# Not part of the default build: cmake --build --preset release --target runtime_bench
add_executable(runtime_bench EXCLUDE_FROM_ALL tests/runtime_bench.cpp)
target_include_directories(runtime_bench PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(runtime_bench PRIVATE gw_runtime)
