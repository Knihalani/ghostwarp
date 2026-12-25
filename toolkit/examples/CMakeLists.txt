# Example CUDA programs. Each checks its own results and returns 0 if they are right. They are built with gwcc, exactly as a user would, and run as
# tests with the label cuda.examples.
set(examples matmul nbody histogram scan bitonic_sort jacobi mandelbrot reduction streams_events lambdas variables)

file(GLOB_RECURSE toolkit_headers CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/toolkit/include/*)
set(gwcc ${CMAKE_COMMAND} -E env GW_CLANG=${GW_CLANGXX} ${GW_TOOLKIT}/bin/gwcc)
set(needs ${toolkit_headers} ${CMAKE_CURRENT_SOURCE_DIR}/check.h gwcc ${GW_TOOLKIT}/.links ${GW_TOOLKIT}/nvvm/libdevice/libdevice.10.bc)
set(programs)

function(gw_example_test name)
  add_test(NAME cuda.examples.${name} COMMAND ${CMAKE_CURRENT_BINARY_DIR}/${name})
  set_tests_properties(cuda.examples.${name} PROPERTIES LABELS cuda.examples TIMEOUT 120 ENVIRONMENT GW_CACHE=off)
endfunction()

foreach(name ${examples})
  set(program ${CMAKE_CURRENT_BINARY_DIR}/${name})
  add_custom_command(OUTPUT ${program} COMMAND ${gwcc} ${CMAKE_CURRENT_SOURCE_DIR}/${name}.cu -o ${program}
    DEPENDS ${name}.cu ${needs} COMMENT "gwcc ${name}.cu" VERBATIM)
  list(APPEND programs ${program})
  gw_example_test(${name})
endforeach()

# Separate compilation: device code that refers to other files, linked by gwcc, and by the host linker after gwcc -dlink.
set(objects)
foreach(name main device)
  set(object ${CMAKE_CURRENT_BINARY_DIR}/separate_${name}.o)
  add_custom_command(OUTPUT ${object} COMMAND ${gwcc} -dc ${CMAKE_CURRENT_SOURCE_DIR}/separate/${name}.cu -o ${object}
    DEPENDS separate/${name}.cu separate/shared.h ${needs} COMMENT "gwcc -dc ${name}.cu" VERBATIM)
  list(APPEND objects ${object})
endforeach()
set(program ${CMAKE_CURRENT_BINARY_DIR}/separate)
add_custom_command(OUTPUT ${program} COMMAND ${gwcc} ${objects} -o ${program} DEPENDS ${objects} COMMENT "gwcc separate" VERBATIM)
add_custom_command(OUTPUT ${program}_hostlink
  COMMAND ${gwcc} -dlink ${objects} -o ${program}_dlink.o
  COMMAND ${GW_CLANGXX} ${objects} ${program}_dlink.o -L${GW_TOOLKIT}/lib64 -Wl,-rpath,${GW_TOOLKIT}/lib64 -lcudart -o ${program}_hostlink
  DEPENDS ${objects} COMMENT "host linker separate" VERBATIM)
list(APPEND programs ${program} ${program}_hostlink)
gw_example_test(separate)
gw_example_test(separate_hostlink)

add_custom_target(cuda_examples ALL DEPENDS ${programs})
add_dependencies(cuda_examples toolkit)
