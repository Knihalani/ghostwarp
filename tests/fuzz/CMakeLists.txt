# Module verify. Program generators and the differential driver: see run_fuzz.py, opcodes.py and score.py.
add_executable(host_leg host_leg.cpp)
target_compile_options(host_leg PRIVATE -O2 -Wall -Wextra)
target_link_libraries(host_leg PRIVATE gw_spec ${CMAKE_DL_LIBS})
set_target_properties(host_leg PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests ENABLE_EXPORTS ON) # kernels call back into it

# The engine's front end on its own.
add_executable(ptx_leg ptx_leg.cpp ${PROJECT_SOURCE_DIR}/src/ptx/tests/ir_machine.cpp)
target_link_libraries(ptx_leg PRIVATE gw_flags gw_llvm gw_spec gw_interp gw_test_support)
set_target_properties(ptx_leg PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)

set(tools ${CMAKE_COMMAND} -E env PYTHONDONTWRITEBYTECODE=1 GWREF=$<TARGET_FILE:gwref> GWREF_BUGGED=$<TARGET_FILE:gwref_bugged> GWRUN=$<TARGET_FILE:gwrun>
    HOST_LEG=$<TARGET_FILE:host_leg> PTX_LEG=$<TARGET_FILE:ptx_leg>
    GW_BUILD_DIR=${CMAKE_BINARY_DIR}
    FUZZ_CACHE=${CMAKE_BINARY_DIR}/tests/fuzz-cache python3)
function(add_fuzz_test name labels)
  add_test(NAME ${name} COMMAND ${tools} ${ARGN} WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  set_tests_properties(${name} PROPERTIES LABELS "${labels}" SKIP_RETURN_CODE 77 TIMEOUT 300)
endfunction()

# The tests of the referee itself: no engine involved.
add_fuzz_test(oracle.exact "verify;oracle" opcodes.py)
add_fuzz_test(fuzz.selfcheck "verify;fuzz" run_fuzz.py --self-check)
add_fuzz_test(fuzz.score "verify;fuzz" score.py --quick)
add_fuzz_test(fuzz.reducer "verify;fuzz" reduce.py)
# The tests of the engine.
add_fuzz_test(engine.frontend "engine" run_fuzz.py --smoke --configs frontend=interp,frontend=lower)
add_fuzz_test(engine.frontend_opcodes "engine" opcodes.py --engine --config frontend=interp,frontend=lower)
add_fuzz_test(engine.opcodes "engine" opcodes.py --engine --sample 0.3)
add_fuzz_test(engine.fuzz "engine" run_fuzz.py --smoke)
add_fuzz_test(engine.cuda "engine" run_fuzz.py --gen special --count 15 --configs cuda)
