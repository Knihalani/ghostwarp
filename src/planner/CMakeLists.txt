# Module planner. Passes link gw_plancore (graph, plain path); gw_planner links the passes and is what the API layer installs.
gw_module(plancore SOURCES graph.cpp window.cpp ranges.cpp distance.cpp tiles.cpp loop_facts.cpp knowledge.cpp bulk.cpp run.cpp exec.cpp check.cpp DEPS gw_jit gw_runtime gw_analysis gw_base)
gw_module(planner SOURCES planner.cpp builtin_passes.cpp elide.cpp loops.cpp fuse.cpp joint.cpp joint_launch.cpp place.cpp DEPS gw_plancore gw_lift gw_timetile LLVM)
gw_test(planner SOURCES tests/contract_test.cpp tests/tiles_test.cpp tests/graph_test.cpp tests/programs_test.cpp tests/joint_test.cpp tests/run_test.cpp tests/engine_test.cpp
    tests/stack_test.cpp tests/test_programs.cpp LIBS gw_planner)
if(TARGET test_planner)
  target_compile_definitions(test_planner PRIVATE GW_PLANNER_KERNELS="${CMAKE_CURRENT_SOURCE_DIR}/tests/kernels"
      GW_TIMETILE_KERNELS="${CMAKE_CURRENT_SOURCE_DIR}/../timetile/tests/kernels")
endif()
