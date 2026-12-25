# Module osbypass: what the engine and user programs use instead of libc and default kernel behaviour. Depends on no other module, because malloc sits on top of
# it, and the runtime may link it.
gw_module(osbypass SOURCES copy.cpp copy_avx512.cpp bigheap.cpp dirty.cpp fileload.cpp prefault.cpp fresh.cpp EXTERNAL ${CMAKE_DL_LIBS})
gw_isa_sources(gw_osbypass avx512base copy_avx512.cpp)

# malloc replacement for user programs: link with -lgwhost or start with LD_PRELOAD.
add_library(gwhost SHARED interpose.cpp bigheap.cpp copy.cpp copy_avx512.cpp)
gw_isa_flags(avx512base gwhost_isa)
set_source_files_properties(copy_avx512.cpp PROPERTIES COMPILE_OPTIONS "${gwhost_isa}")
target_link_libraries(gwhost PRIVATE gw_flags ${CMAKE_DL_LIBS})
target_compile_options(gwhost PRIVATE -fno-builtin -fno-exceptions -fno-rtti)
target_link_options(gwhost PRIVATE -static-libstdc++ -static-libgcc -Wl,-z,defs)

gw_test(osbypass SOURCES tests/copy_test.cpp tests/bigheap_test.cpp tests/dirty_test.cpp tests/fileload_test.cpp tests/prefault_test.cpp LIBS gw_osbypass)
gw_test(gwhost MODULE osbypass SOURCES tests/interpose_test.cpp LIBS gwhost gw_osbypass)

# NumPy arrays on the same heap.
set(Python3_FIND_STRATEGY LOCATION) # as in python/
find_package(Python3 QUIET COMPONENTS Interpreter Development.Module NumPy)
if(Python3_Development.Module_FOUND AND Python3_NumPy_FOUND AND Python3_NumPy_VERSION VERSION_GREATER_EQUAL 1.22)
  Python3_add_library(gw_numpy_heap MODULE WITH_SOABI numpy_heap.cpp)
  set_target_properties(gw_numpy_heap PROPERTIES OUTPUT_NAME _gwheap)
  target_link_libraries(gw_numpy_heap PRIVATE gw_osbypass Python3::NumPy)
  if(GW_BUILD_TESTS AND NOT GW_SANITIZE)
    add_test(NAME osbypass.NumpyHeap COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/numpy_heap_test.py $<TARGET_FILE_DIR:gw_numpy_heap>)
    set_tests_properties(osbypass.NumpyHeap PROPERTIES LABELS osbypass)
  endif()
endif()

if(GW_BUILD_BENCH)
  add_executable(bench_osbypass tests/bench.cpp)
  target_link_libraries(bench_osbypass PRIVATE gw_flags gw_osbypass)
endif()
