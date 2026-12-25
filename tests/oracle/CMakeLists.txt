# Module verify. gwref: the reference interpreter. It must not include, link or copy anything from src/: independence is its whole value.
add_executable(gwref main.cpp)
target_compile_features(gwref PRIVATE cxx_std_20)
target_compile_options(gwref PRIVATE -O2 -ffp-contract=off -Wall -Wextra)
set_target_properties(gwref PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
add_test(NAME oracle.selftest COMMAND gwref --selftest)
set_tests_properties(oracle.selftest PROPERTIES LABELS "verify;oracle" SKIP_RETURN_CODE 77)
