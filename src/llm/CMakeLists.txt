# Module python.
gw_module(llm SOURCES llm.cpp DEPS gw_dense gw_runtime gw_base)
gw_test(llm MODULE python SOURCES tests/contract_test.cpp LIBS gw_llm)
