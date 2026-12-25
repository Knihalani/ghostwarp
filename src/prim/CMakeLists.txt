# Module mathprim: parallel primitives. The inner loops (*.inl) are compiled for the baseline and for Isa::Avx512Base, see kernels.h and fft_kernels.h.
gw_module(prim
  SOURCES estimate.cpp fft.cpp fft_avx512.cpp fft_baseline.cpp histogram.cpp kernels_avx512.cpp kernels_baseline.cpp quicksort_avx512.cpp random.cpp reduce.cpp select.cpp sort.cpp sparse.cpp
          transpose.cpp
  DEPS gw_runtime gw_base)
gw_isa_sources(gw_prim avx512base fft_avx512.cpp kernels_avx512.cpp quicksort_avx512.cpp)
gw_test(prim MODULE mathprim SOURCES tests/contract_test.cpp tests/prim_test.cpp tests/fft_test.cpp LIBS gw_prim)
if(GW_BUILD_TESTS)
  add_executable(prim_bench EXCLUDE_FROM_ALL tests/prim_bench.cpp)
  target_link_libraries(prim_bench PRIVATE gw_prim)
  # The whole suite again with other numbers of slots and without the newer instruction sets: both are fixed when a process starts.
  foreach(setting GW_THREADS=1 GW_THREADS=3 GW_THREADS=7 GW_ISA=generic)
    add_test(NAME prim.all.${setting} COMMAND test_prim --gtest_brief=1)
    set_tests_properties(prim.all.${setting} PROPERTIES LABELS mathprim.prim TIMEOUT 120 ENVIRONMENT "GW_CACHE=off;${setting}")
  endforeach()
endif()
