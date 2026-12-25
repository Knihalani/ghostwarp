# Build helpers for module CMakeLists.txt files. Module teams call these; nobody but the integrator edits this file.

add_library(gw_flags INTERFACE)
target_compile_features(gw_flags INTERFACE cxx_std_20)
target_compile_options(gw_flags INTERFACE
  -march=${GW_BASELINE} -fvisibility=hidden $<$<COMPILE_LANGUAGE:CXX>:-fvisibility-inlines-hidden>
  -fno-math-errno -ffp-contract=off -fno-semantic-interposition
  -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
  $<$<BOOL:${GW_WERROR}>:-Werror>)
target_include_directories(gw_flags INTERFACE ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(gw_flags INTERFACE Threads::Threads)
if(GW_SANITIZE)
  target_compile_options(gw_flags INTERFACE -fsanitize=${GW_SANITIZE} -fno-omit-frame-pointer -g)
  target_link_options(gw_flags INTERFACE -fsanitize=${GW_SANITIZE})
endif()

# LLVM headers as system headers, code from the shared libLLVM. Link this only in modules that include llvm/ headers.
add_library(gw_llvm INTERFACE)
target_include_directories(gw_llvm SYSTEM INTERFACE ${LLVM_INCLUDE_DIRS})
target_compile_definitions(gw_llvm INTERFACE ${GW_LLVM_DEFS})
target_link_libraries(gw_llvm INTERFACE LLVM)

# gw_module(<name> SOURCES a.cpp ... [DEPS gw_x ...] [EXTERNAL lib ...] [LLVM])
# Static library gw_<name>. All its objects also go into libghostwarp.so. List sources explicitly: no globs. DEPS are other modules, EXTERNAL
# libraries that do not belong to this project.
function(gw_module name)
  cmake_parse_arguments(M "LLVM" "" "SOURCES;DEPS;EXTERNAL" ${ARGN})
  add_library(gw_${name} STATIC ${M_SOURCES})
  set_target_properties(gw_${name} PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_link_libraries(gw_${name} PUBLIC gw_flags ${M_DEPS} ${M_EXTERNAL})
  if(M_LLVM)
    target_link_libraries(gw_${name} PUBLIC gw_llvm)
  endif()
  set_property(GLOBAL APPEND PROPERTY GW_ENGINE_LIBS gw_${name})
  if(M_EXTERNAL)
    set_property(GLOBAL APPEND PROPERTY GW_ENGINE_EXTERNAL ${M_EXTERNAL})
  endif()
endfunction()

# Compiler flags of one ISA tier of src/base/cpu.h. Features are listed one by one and not taken from -march=<cpu>: a CPU name also enables instructions that
# detection does not test (icelake-server gave vpopcntd for a plain loop, sapphirerapids gave AVX512-FP16), which is a SIGILL on a virtual machine that masks
# one of them. avx512fp16 is not a tier: dispatch to such files with gw::use_fp16().
function(gw_isa_flags isa out)
  set(base -march=x86-64-v4 -mprefer-vector-width=512)
  set(icl ${base} -mavx512vbmi -mavx512vbmi2 -mavx512vnni -mavx512bitalg -mavx512vpopcntdq -mavx512ifma -mgfni)
  if(isa STREQUAL "avx2")
    set(flags -march=x86-64-v3)
  elseif(isa STREQUAL "avx512base")
    set(flags ${base} -mtune=skylake-avx512)
  elseif(isa STREQUAL "avx512")
    set(flags ${icl} -mtune=icelake-server)
  elseif(isa STREQUAL "avx512fp16")
    set(flags ${icl} -mavx512fp16 -mtune=sapphirerapids)
  elseif(isa STREQUAL "amx")
    set(flags ${icl} -mavx512bf16 -mamx-tile -mamx-int8 -mamx-bf16 -mtune=sapphirerapids)
  else()
    message(FATAL_ERROR "unknown ISA ${isa}")
  endif()
  set(${out} "${flags}" PARENT_SCOPE)
endfunction()

# gw_isa_sources(<target> <avx2|avx512base|avx512|avx512fp16|amx> file.cpp ...): compile these files for a higher instruction set. See the rules in
# src/base/cpu.h.
function(gw_isa_sources target isa)
  gw_isa_flags(${isa} flags)
  set_source_files_properties(${ARGN} PROPERTIES COMPILE_OPTIONS "${flags}")
endfunction()

# gw_bitcode(<target> <symbol> file.cpp ... [FLAGS ...]): compile C++ to LLVM bitcode at build time and embed it in <target> as
#   extern "C" const unsigned char <symbol>[]; extern "C" const unsigned long <symbol>_size;
function(gw_bitcode target symbol)
  cmake_parse_arguments(B "" "" "FLAGS" ${ARGN})
  set(bcs)
  foreach(f ${B_UNPARSED_ARGUMENTS})
    get_filename_component(stem ${f} NAME_WE)
    set(bc ${CMAKE_CURRENT_BINARY_DIR}/${symbol}.${stem}.bc)
    add_custom_command(OUTPUT ${bc}
      COMMAND ${GW_CLANGXX} -std=c++20 -O2 -fno-vectorize -fno-slp-vectorize -fno-math-errno -ffp-contract=off -fno-exceptions -emit-llvm -c
              ${B_FLAGS} -I${PROJECT_SOURCE_DIR}/src -I${PROJECT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/${f} -o ${bc} -MD -MF ${bc}.d
      DEPENDS ${f} DEPFILE ${bc}.d VERBATIM)
    list(APPEND bcs ${bc})
  endforeach()
  set(all ${CMAKE_CURRENT_BINARY_DIR}/${symbol}.bc)
  set(asm ${CMAKE_CURRENT_BINARY_DIR}/${symbol}.S)
  add_custom_command(OUTPUT ${all} COMMAND ${LLVM_TOOLS_BINARY_DIR}/llvm-link ${bcs} -o ${all} DEPENDS ${bcs} VERBATIM)
  file(GENERATE OUTPUT ${asm} CONTENT
    ".section .rodata\n.balign 16\n.globl ${symbol}\n${symbol}:\n.incbin \"${all}\"\n1:\n.balign 8\n.globl ${symbol}_size\n${symbol}_size:\n.quad 1b - ${symbol}\n.section .note.GNU-stack,\"\",@progbits\n")
  set_source_files_properties(${asm} PROPERTIES OBJECT_DEPENDS ${all} GENERATED ON)
  target_sources(${target} PRIVATE ${asm})
endfunction()

# gw_test(<name> [MODULE <m>] SOURCES a.cpp ... [LIBS gw_x ...] [TIMEOUT s]): a gtest executable. Its tests are called <name>.Suite.Test and carry
# the ctest label <m>.<name>, so "ctest -L <m>" runs all tests of a module.
function(gw_test name)
  if(NOT GW_BUILD_TESTS)
    return()
  endif()
  cmake_parse_arguments(T "" "TIMEOUT;MODULE" "SOURCES;LIBS" ${ARGN})
  if(NOT T_MODULE)
    set(T_MODULE ${name})
  endif()
  if(NOT T_TIMEOUT)
    set(T_TIMEOUT 120)
  endif()
  add_executable(test_${name} ${T_SOURCES})
  target_link_libraries(test_${name} PRIVATE gw_flags ${T_LIBS} gw_test_support GTest::gtest_main)
  set_target_properties(test_${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
  gtest_discover_tests(test_${name} TEST_PREFIX "${name}." DISCOVERY_MODE PRE_TEST DISCOVERY_TIMEOUT 60
    PROPERTIES LABELS "${T_MODULE}.${name}" TIMEOUT ${T_TIMEOUT} ENVIRONMENT "GW_CACHE=off")
endfunction()

# Every frozen header must compile on its own.
function(gw_header_check)
  set(files)
  foreach(h ${ARGN})
    string(MAKE_C_IDENTIFIER ${h} id)
    set(f ${CMAKE_BINARY_DIR}/header_check/${id}.cpp)
    file(CONFIGURE OUTPUT ${f} CONTENT "#include \"${h}\"\n#include \"${h}\"\n" @ONLY)
    list(APPEND files ${f})
  endforeach()
  set(c ${CMAKE_BINARY_DIR}/header_check/public_c.c)  # the C API headers must be C
  file(CONFIGURE OUTPUT ${c} CONTENT "#include \"ghostwarp/ghostwarp.h\"\n#include \"ghostwarp/fastpath.h\"\n#include \"ghostwarp/llm.h\"\n" @ONLY)
  add_library(gw_header_check OBJECT ${files} ${c})
  target_link_libraries(gw_header_check PRIVATE gw_flags)
endfunction()
