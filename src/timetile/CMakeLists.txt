# Module planner.
gw_module(timetile SOURCES timetile.cpp slopes.cpp trapezoids.cpp DEPS gw_plancore gw_analysis gw_base LLVM)
gw_test(timetile MODULE planner SOURCES tests/contract_test.cpp tests/tiles_test.cpp LIBS gw_timetile)
