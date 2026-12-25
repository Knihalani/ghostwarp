# Module analysis.
gw_module(lift SOURCES lift.cpp DEPS gw_plancore gw_analysis gw_dense gw_prim gw_base LLVM)
gw_test(lift MODULE analysis SOURCES tests/contract_test.cpp LIBS gw_lift)
