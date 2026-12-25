# Module ptx.
gw_module(interp SOURCES decode.cpp float.cpp integer.cpp interp.cpp machine.cpp memory.cpp DEPS gw_ptx gw_mathlib gw_runtime gw_base)
gw_test(interp MODULE ptx SOURCES tests/contract_test.cpp LIBS gw_interp)
if(GW_BUILD_TESTS)
  # Runs a kernel both ways: in the interpreter and as machine code of its lowered form.
  add_library(gw_experiment STATIC tests/experiment.cpp ../ptx/tests/ir_machine.cpp)
  target_link_libraries(gw_experiment PUBLIC gw_interp gw_test_support)
endif()
gw_test(interp_ops MODULE ptx SOURCES tests/ops_test.cpp LIBS gw_experiment)
gw_test(interp_machine MODULE ptx SOURCES tests/machine_test.cpp LIBS gw_experiment)
gw_test(interp_fuzz MODULE ptx SOURCES tests/fuzz_test.cpp LIBS gw_experiment)
