# Module reform.
gw_module(reform SOURCES reform.cpp DEPS gw_analysis gw_mathlib gw_canonical gw_base LLVM)
gw_test(reform SOURCES tests/contract_test.cpp LIBS gw_reform gw_runtime)
