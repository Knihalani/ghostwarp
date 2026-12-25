# Module verify. Program generators and the differential driver: gwref against gwrun under every configuration.
add_test(NAME fuzz.smoke COMMAND ${CMAKE_COMMAND} -E env GWREF=$<TARGET_FILE:gwref> GWRUN=$<TARGET_FILE:gwrun> python3 ${CMAKE_CURRENT_SOURCE_DIR}/run_fuzz.py --smoke)
set_tests_properties(fuzz.smoke PROPERTIES LABELS "verify;fuzz" SKIP_RETURN_CODE 77 TIMEOUT 300)
