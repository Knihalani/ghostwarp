# Math functions for generated code. device/ holds the functions: they are compiled into the engine (for eval) and, as library.cpp, to the embedded bitcode.
gw_module(mathlib SOURCES mathlib.cpp host_paths.cpp link.cpp widen.cpp DEPS gw_base LLVM)
gw_bitcode(gw_mathlib gw_mathlib_bitcode device/library.cpp FLAGS -DGW_MATH_BITCODE)
gw_test(mathlib MODULE mathprim SOURCES tests/contract_test.cpp tests/identity_test.cpp tests/accuracy_test.cpp
  check/reference.cpp check/vector_code.cpp LIBS gw_mathlib)
if(GW_BUILD_TESTS)
  # Measures the functions and generates error_table.inc, see check/mathcheck.cpp.
  add_executable(mathcheck EXCLUDE_FROM_ALL check/mathcheck.cpp check/reference.cpp check/vector_code.cpp)
  target_link_libraries(mathcheck PRIVATE gw_mathlib gw_test_support)
  set_source_files_properties(check/mathcheck.cpp PROPERTIES COMPILE_OPTIONS -march=native)  # a tool for the machine it is built on
endif()
