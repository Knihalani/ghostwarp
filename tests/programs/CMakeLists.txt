# Whole CUDA programs, of the kind found in tutorials and benchmark suites, with results known from elsewhere: every .cu file here is also compiled as
# plain C++ with cuda_host.h, without any part of ghostwarp, and compare.py compares what the two programs computed. Three builds per file:
#   host    clang++, the reference
#   exact   gwcc -fmad=false: every bit has to match, except after calls of exp, sin and the like
#   fused   gwcc as users call it: a*b+c is fused, results within the tolerance that the program states
# Included by src/cuda, which defines the toolkit.
set(gwcc ${CMAKE_COMMAND} -E env GW_CLANG=${GW_CLANGXX} ${GW_TOOLKIT}/bin/gwcc -w)
file(GLOB_RECURSE toolkit_headers CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/toolkit/include/*)
set(needs ${CMAKE_CURRENT_SOURCE_DIR}/program.h ${toolkit_headers} gwcc ${GW_TOOLKIT}/.links ${GW_TOOLKIT}/nvvm/libdevice/libdevice.10.bc)
set(outputs)

function(gw_program name source)  # further arguments: compiler options
  set(cu ${CMAKE_CURRENT_SOURCE_DIR}/${source}.cu)
  set(base ${CMAKE_CURRENT_BINARY_DIR}/${name})
  add_custom_command(OUTPUT ${base}.host COMMAND ${GW_CLANGXX} -std=c++17 -w -O2 -ffp-contract=off ${ARGN} -x c++ ${cu} -o ${base}.host
    DEPENDS ${cu} program.h cuda_host.h COMMENT "host reference of ${name}.cu" VERBATIM)
  add_custom_command(OUTPUT ${base}.exact COMMAND ${gwcc} -fmad=false ${ARGN} ${cu} -o ${base}.exact DEPENDS ${cu} ${needs} COMMENT "gwcc -fmad=false ${name}.cu" VERBATIM)
  add_custom_command(OUTPUT ${base}.fused COMMAND ${gwcc} ${ARGN} ${cu} -o ${base}.fused DEPENDS ${cu} ${needs} COMMENT "gwcc ${name}.cu" VERBATIM)
  set(outputs ${outputs} ${base}.host ${base}.exact ${base}.fused PARENT_SCOPE)
  add_test(NAME programs.${name} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/compare.py --run ${base})
  set_tests_properties(programs.${name} PROPERTIES LABELS programs TIMEOUT 240 ENVIRONMENT GW_CACHE=off)
endfunction()

foreach(name linear grids graphs parallel numerics language runtime solvers mathcalls images)
  gw_program(${name} ${name})
endforeach()
gw_program(solvers_f64 solvers -DDOUBLE)
add_custom_target(cuda_programs ALL DEPENDS ${outputs})
add_dependencies(cuda_programs toolkit)
