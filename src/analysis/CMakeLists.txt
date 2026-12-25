# Module analysis. expr.cpp, bind.cpp and footprint.cpp stay free of LLVM: the planner's evaluation path is cheap to build and to test.
gw_module(analysis SOURCES bind.cpp expr.cpp footprint.cpp summary.cpp symbolic.cpp DEPS gw_base LLVM)
gw_test(analysis SOURCES tests/contract_test.cpp LIBS gw_analysis)
gw_test(footprint MODULE analysis SOURCES tests/cases_test.cpp tests/footprint_test.cpp tests/random_kernel.cpp tests/timing_test.cpp LIBS gw_analysis)
