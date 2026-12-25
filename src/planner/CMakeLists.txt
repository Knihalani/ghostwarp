# Module planner. Passes link gw_plancore (graph, plain path); gw_planner links the passes and is what the API layer installs.
gw_module(plancore SOURCES graph.cpp run.cpp DEPS gw_jit gw_runtime gw_analysis gw_base)
gw_module(planner SOURCES planner.cpp builtin_passes.cpp DEPS gw_plancore gw_lift gw_timetile)
gw_test(planner SOURCES tests/contract_test.cpp LIBS gw_planner)
