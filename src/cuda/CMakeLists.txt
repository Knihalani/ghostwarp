# Module cuda. Everything here sees the engine only through the public C API.
add_library(gw_cuda_registry STATIC registry.cpp)
set_target_properties(gw_cuda_registry PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(gw_cuda_registry PUBLIC gw_flags ghostwarp)

add_library(cudart SHARED cudart.cpp)
target_link_libraries(cudart PRIVATE gw_cuda_registry)
set_target_properties(cudart PROPERTIES SOVERSION 12 VERSION 12.1.0)

add_library(cuda_driver SHARED cudadrv.cpp)
target_link_libraries(cuda_driver PRIVATE gw_cuda_registry)
set_target_properties(cuda_driver PROPERTIES OUTPUT_NAME cuda SOVERSION 1 VERSION 1.0)

add_library(nvrtc SHARED nvrtc.cpp)
target_link_libraries(nvrtc PRIVATE gw_cuda_registry)
set_target_properties(nvrtc PROPERTIES SOVERSION 12 VERSION 12.1.0)

add_executable(gwcc gwcc.cpp)
target_link_libraries(gwcc PRIVATE gw_flags)

gw_test(cuda SOURCES tests/contract_test.cpp LIBS gw_cuda_registry)
