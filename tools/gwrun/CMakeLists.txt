# Module verify. gwrun PTX SPEC DUMP: run a launch specification on the engine and dump all buffers. Uses the public C API only.
if(NOT TARGET gw_spec) # without the tests
  add_subdirectory(${PROJECT_SOURCE_DIR}/tests/oracle ${CMAKE_BINARY_DIR}/tests/oracle)
endif()
add_executable(gwrun gwrun.cpp)
target_link_libraries(gwrun PRIVATE gw_flags ghostwarp gw_spec)
if(GW_BUILD_TESTS)
  add_test(NAME gwrun.usage COMMAND gwrun)
  set_tests_properties(gwrun.usage PROPERTIES LABELS "verify;gwrun" PASS_REGULAR_EXPRESSION "usage")
endif()
