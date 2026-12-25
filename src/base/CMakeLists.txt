# Shared vocabulary of all modules. Complete; owned by the integrator.
gw_module(base SOURCES status.cpp env.cpp cpu.cpp kernel_ir.cpp)
gw_test(base SOURCES tests/base_test.cpp LIBS gw_base)
if(GW_BUILD_TESTS)  # the test compares the compiler flags of every tier with what detection checks
  foreach(isa avx2 avx512base avx512 amx)
    gw_isa_flags(${isa} flags)
    list(JOIN flags " " flags)
    target_compile_definitions(test_base PRIVATE "GW_TEST_FLAGS_${isa}=\"${flags}\"")
  endforeach()
  target_compile_definitions(test_base PRIVATE "GW_TEST_CXX=\"${CMAKE_CXX_COMPILER}\"")
endif()
