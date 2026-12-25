# Module verify. Benchmarks reach the engine through the public C API (and dense.h / prim.h for library kernels). Run them under tools/cpu-lock exclusive.
add_executable(gwbench gwbench.cpp)
target_link_libraries(gwbench PRIVATE gw_flags ghostwarp)
