# Example CUDA programs. Each checks its own results and returns 0 if they are right. They are built with gwcc, exactly as a user would, and run as
# tests with the label cuda.examples.
set(examples matmul)

file(GLOB_RECURSE toolkit_headers CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/toolkit/include/*)
set(programs)
foreach(name ${examples})
  set(program ${CMAKE_CURRENT_BINARY_DIR}/${name})
  add_custom_command(OUTPUT ${program}
    COMMAND ${CMAKE_COMMAND} -E env GW_CLANG=${GW_CLANGXX} ${GW_TOOLKIT}/bin/gwcc ${CMAKE_CURRENT_SOURCE_DIR}/${name}.cu -o ${program}
    DEPENDS ${name}.cu ${toolkit_headers} gwcc ${GW_TOOLKIT}/nvvm/libdevice/libdevice.10.bc
    COMMENT "gwcc ${name}.cu" VERBATIM)
  list(APPEND programs ${program})
  add_test(NAME cuda.examples.${name} COMMAND ${program})
  set_tests_properties(cuda.examples.${name} PROPERTIES LABELS cuda.examples TIMEOUT 120 ENVIRONMENT GW_CACHE=off)
endforeach()
add_custom_target(cuda_examples ALL DEPENDS ${programs})
add_dependencies(cuda_examples toolkit)
