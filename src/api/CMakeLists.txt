# Module runtime. Glue between the C API and rt::Device / jit::Program; holds no policy.
gw_module(api SOURCES api.cpp errors.cpp DEPS gw_planner gw_jit gw_runtime gw_base)
gw_test(api MODULE runtime SOURCES tests/contract_test.cpp LIBS gw_api)
