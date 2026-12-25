# Module verify. gwref: the reference interpreter. It must not include, link or copy anything from src/: independence is its whole value.
set(sources parser.cpp numbers.cpp executor.cpp instructions.cpp warp_ops.cpp printf.cpp runner.cpp)
set(options -O2 -frounding-math -ffp-contract=off -Wall -Wextra)

# The specification language, shared by gwref and gwrun.
add_library(gw_spec STATIC spec.cpp)
target_compile_features(gw_spec PUBLIC cxx_std_20)
target_compile_options(gw_spec PRIVATE ${options})
target_include_directories(gw_spec PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)

# As a library, for tests that want a reference in the same process: #include "oracle/machine.h" or "oracle/runner.h".
add_library(gw_oracle STATIC ${sources})
target_compile_options(gw_oracle PRIVATE ${options})
target_link_libraries(gw_oracle PUBLIC gw_spec)

add_executable(gwref main.cpp selftest.cpp)
target_compile_options(gwref PRIVATE ${options})
target_link_libraries(gwref PRIVATE gw_oracle)

# The same program with mistakes that GWREF_BUG switches on, to measure what the fuzzers find. See planted_bugs.h.
add_executable(gwref_bugged main.cpp selftest.cpp ${sources})
target_compile_options(gwref_bugged PRIVATE ${options})
target_compile_definitions(gwref_bugged PRIVATE GWREF_PLANTED_BUGS)
target_link_libraries(gwref_bugged PRIVATE gw_spec)

set_target_properties(gwref gwref_bugged PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)

add_test(NAME oracle.selftest COMMAND gwref --selftest)
set_tests_properties(oracle.selftest PROPERTIES LABELS "verify;oracle")
