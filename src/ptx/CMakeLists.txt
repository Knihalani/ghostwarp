# Module ptx.
gw_module(ptx SOURCES frontend.cpp DEPS gw_base LLVM)
gw_test(ptx SOURCES tests/contract_test.cpp LIBS gw_ptx)
