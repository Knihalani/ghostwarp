# Module analysis. footprint.cpp stays free of LLVM so that the planner's evaluation path is cheap to build and test.
gw_module(analysis SOURCES footprint.cpp summary.cpp DEPS gw_base LLVM)
gw_test(analysis SOURCES tests/contract_test.cpp LIBS gw_analysis)
