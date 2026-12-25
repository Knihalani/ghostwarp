# Module runtime. Glue between the C API and rt::Device / jit::Program; holds no policy.
gw_module(api SOURCES api.cpp DEPS gw_planner gw_jit gw_runtime gw_base)
gw_test(api MODULE runtime SOURCES tests/contract_test.cpp tests/api_test.cpp LIBS gw_api)
if(GW_BUILD_TESTS AND NOT GW_SANITIZE) # sanitizers need their runtime loaded first
  add_executable(test_dlopen tests/dlopen_test.c)
  target_link_libraries(test_dlopen PRIVATE ${CMAKE_DL_LIBS})
  add_dependencies(test_dlopen ghostwarp)
  add_test(NAME api.dlopen COMMAND test_dlopen $<TARGET_FILE:ghostwarp>)
  set_tests_properties(api.dlopen PROPERTIES LABELS runtime)
endif()
