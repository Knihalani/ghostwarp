# Module vec.
gw_module(vec SOURCES wfv_backend.cpp scalar_backend.cpp DEPS gw_analysis gw_mathlib gw_canonical gw_base LLVM)
gw_test(vec SOURCES tests/contract_test.cpp LIBS gw_vec gw_runtime)
