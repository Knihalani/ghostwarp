# Module verify. gwrun PTX SPEC DUMP: run a launch specification on the engine and dump all buffers. Uses the public C API only.
add_executable(gwrun gwrun.cpp)
target_link_libraries(gwrun PRIVATE gw_flags ghostwarp)
if(GW_BUILD_TESTS)
  add_test(NAME gwrun.usage COMMAND gwrun)
  set_tests_properties(gwrun.usage PROPERTIES LABELS "verify;gwrun" SKIP_RETURN_CODE 77 PASS_REGULAR_EXPRESSION "usage")
endif()
