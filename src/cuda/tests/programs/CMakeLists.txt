# CUDA programs that test what the examples in toolkit/examples have no reason to show.
set(gwcc ${CMAKE_COMMAND} -E env GW_CLANG=${GW_CLANGXX} ${GW_TOOLKIT}/bin/gwcc -I${GW_TOOLKIT_SOURCE}/examples)
file(GLOB_RECURSE toolkit_headers CONFIGURE_DEPENDS ${GW_TOOLKIT_SOURCE}/include/*)
set(needs ${toolkit_headers} ${GW_TOOLKIT_SOURCE}/examples/check.h gwcc ${GW_TOOLKIT}/.links ${GW_TOOLKIT}/nvvm/libdevice/libdevice.10.bc)
set(programs)
foreach(name faults threads runtime_calls batches)
  set(program ${CMAKE_CURRENT_BINARY_DIR}/${name})
  add_custom_command(OUTPUT ${program} COMMAND ${gwcc} -I${PROJECT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/${name}.cu -o ${program} -lghostwarp
    DEPENDS ${name}.cu ${needs} COMMENT "gwcc ${name}.cu" VERBATIM)
  list(APPEND programs ${program})
  add_test(NAME cuda.programs.${name} COMMAND ${program})
endforeach()

set(plugin ${CMAKE_CURRENT_BINARY_DIR}/libplugin.so)
add_custom_command(OUTPUT ${plugin} COMMAND ${gwcc} -shared ${CMAKE_CURRENT_SOURCE_DIR}/plugin.cu -o ${plugin}
  DEPENDS plugin.cu ${needs} COMMENT "gwcc -shared plugin.cu" VERBATIM)
add_executable(cuda_plugin_host plugin_host.cpp)
target_link_libraries(cuda_plugin_host PRIVATE gw_flags ${CMAKE_DL_LIBS})
set_target_properties(cuda_plugin_host PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME cuda.programs.plugin COMMAND cuda_plugin_host ${plugin})

# The end of a program whose kernels come from the disk cache while better code is still being compiled in the background.
add_test(NAME cuda.programs.warm_cache COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/warm_cache_test.sh ${CMAKE_BINARY_DIR}/examples/lambdas)
set_tests_properties(cuda.programs.warm_cache PROPERTIES LABELS cuda.programs TIMEOUT 120)

set_tests_properties(cuda.programs.faults cuda.programs.threads cuda.programs.runtime_calls cuda.programs.batches cuda.programs.plugin PROPERTIES LABELS cuda.programs TIMEOUT 120 ENVIRONMENT GW_CACHE=off)
add_custom_target(cuda_test_programs ALL DEPENDS ${programs} ${plugin})
add_dependencies(cuda_test_programs toolkit)
