# Module mathprim. Bitcode sources are compiled with gw_bitcode(gw_mathlib gw_jitlib_bc ...), see cmake/GhostwarpHelpers.cmake.
gw_module(mathlib SOURCES mathlib.cpp DEPS gw_base LLVM)
gw_test(mathlib MODULE mathprim SOURCES tests/contract_test.cpp LIBS gw_mathlib)
