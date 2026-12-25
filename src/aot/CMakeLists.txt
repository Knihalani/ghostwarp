# Module aot: code that exists before the process does.
#   gw_aot        images, the mappable cache, launch profiles. No LLVM: part of what a program loads at start-up
#   gw_aot_build  kernel IR -> images. LLVM: used by gwaot and by whoever compiles at run time
gw_module(aot SOURCES codec.cpp link.cpp image.cpp cache.cpp profile.cpp store.cpp object.cpp embed.cpp host.cpp service/service.cpp lazy/lazy.cpp lazy/lazy_call.S DEPS gw_runtime gw_base)
add_library(gw_aot_build STATIC compile.cpp direct.cpp service/serve.cpp)
set_target_properties(gw_aot_build PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(gw_aot_build PUBLIC gw_aot gw_jit gw_ptx gw_vec gw_reform gw_mathlib gw_analysis gw_llvm)

add_executable(gwaot tool/gwaot.cpp)
target_link_libraries(gwaot PRIVATE gw_aot_build)

# The compiler as a program. With LLVM's static libraries it becomes one file at a fixed address: no dynamic linking, no relocation, only what is used.
set(compiler_parts gw_base gw_runtime gw_analysis gw_canonical gw_ptx gw_mathlib gw_vec gw_reform gw_jit gw_interp gw_tier0 gw_aot gw_aot_build)
find_program(GW_LLD NAMES ld.lld-18 ld.lld HINTS ${LLVM_TOOLS_BINARY_DIR})
option(GW_STATIC_COMPILER "Link gw-compiler statically if LLVM's static libraries are installed" ON)
if(GW_STATIC_COMPILER AND GW_LLD AND EXISTS ${LLVM_LIBRARY_DIR}/libLLVMX86CodeGen.a AND NOT GW_SANITIZE)
  set(objects)
  foreach(m ${compiler_parts})
    list(APPEND objects $<TARGET_OBJECTS:${m}>)
  endforeach()
  add_executable(gw-compiler tool/gw_compiler.cpp ${objects})
  file(GLOB llvm_archives ${LLVM_LIBRARY_DIR}/libLLVM*.a)
  list(FILTER llvm_archives EXCLUDE REGEX "Testing|Exegesis|TableGen|gtest")
  target_link_options(gw-compiler PRIVATE -static -no-pie --ld-path=${GW_LLD} -Wl,--gc-sections,--threads=2,-O2)
  target_link_libraries(gw-compiler PRIVATE gw_flags ${llvm_archives} z zstd tinfo)
else()
  add_executable(gw-compiler tool/gw_compiler.cpp)
  target_link_libraries(gw-compiler PRIVATE gw_aot_build)
endif()

gw_test(aot SOURCES tests/image_test.cpp tests/cache_test.cpp tests/profile_test.cpp tests/host_test.cpp tests/service_test.cpp tests/store_test.cpp LIBS gw_aot_build)
if(GW_BUILD_TESTS)
  target_compile_definitions(test_aot PRIVATE "GW_TEST_COMPILER=\"$<TARGET_FILE:gw-compiler>\"")
  add_dependencies(test_aot gw-compiler)
endif()

# The smallest complete program, for bench/startbench: static, instant and dynamic.
add_executable(gwaot_make_hello bench/make_hello.cpp)
target_link_libraries(gwaot_make_hello PRIVATE gw_aot_build gw_test_support)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/hello_image.o COMMAND gwaot_make_hello ${CMAKE_CURRENT_BINARY_DIR}/hello_image.o DEPENDS gwaot_make_hello VERBATIM)
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/hello_image.o PROPERTIES EXTERNAL_OBJECT ON GENERATED ON)
add_executable(gw_startbench bench/startbench.c)
foreach(b aotbench hello_jit)
  add_executable(gw_${b} bench/${b}.cpp)
  target_link_libraries(gw_${b} PRIVATE gw_aot_build gw_test_support)
endforeach()

# Instant start of static executables: start.c is linked in, gwinstant patches the result.
add_library(gwinstant_start STATIC instant/start.c)
target_compile_options(gwinstant_start PRIVATE -O2 -fno-stack-protector -fno-builtin -fno-tree-vectorize -mno-avx -mno-avx2)
set_target_properties(gwinstant_start PROPERTIES OUTPUT_NAME gwinstant)
add_executable(gwinstant instant/gwinstant.cpp instant/cpuid_blob.S)
target_link_libraries(gwinstant PRIVATE gw_flags gw_llvm)

# Loading LLVM late.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(GW_PYTHON ${Python3_EXECUTABLE} CACHE INTERNAL "")  # lazy.cmake is also used from other directories
set(GW_LAZY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lazy CACHE INTERNAL "")
include(lazy/lazy.cmake)
if(NOT GW_SANITIZE)
  cmake_language(DEFER DIRECTORY ${PROJECT_SOURCE_DIR} CALL gw_add_lazy_ghostwarp)  # when all modules are known
endif()

# Proof that it works: the tests of this module again, in a program that is not linked with LLVM. Everything they need is linked as objects: the libraries would
# bring LLVM along.
if(GW_BUILD_TESTS)
  set(parts gw_base gw_runtime gw_analysis gw_canonical gw_ptx gw_mathlib gw_vec gw_reform gw_jit gw_interp gw_tier0 gw_aot gw_aot_build gw_test_support)
  set(objects)
  foreach(m ${parts})
    list(APPEND objects $<TARGET_OBJECTS:${m}>)
  endforeach()
  add_executable(test_aot_lazy tests/lazy_test.cpp tests/image_test.cpp tests/cache_test.cpp ${objects})  # not gw_test(): its helper library links LLVM
  target_link_libraries(test_aot_lazy PRIVATE gw_flags GTest::gtest_main ${CMAKE_DL_LIBS})
  set_target_properties(test_aot_lazy PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
  gtest_discover_tests(test_aot_lazy TEST_PREFIX "aot_lazy." DISCOVERY_MODE PRE_TEST DISCOVERY_TIMEOUT 60 PROPERTIES LABELS "aot.aot_lazy" TIMEOUT 240 ENVIRONMENT "GW_CACHE=off")
  gw_lazy_llvm(test_aot_lazy ${parts})
  if(TARGET gw-compiler AND GW_LLD AND EXISTS ${LLVM_LIBRARY_DIR}/libLLVMX86CodeGen.a AND NOT GW_SANITIZE)
    gw_slim_llvm(gw_llvm_slim test_aot_lazy)
    set_target_properties(gw_llvm_slim PROPERTIES EXCLUDE_FROM_ALL ON)
  endif()
  target_include_directories(test_aot_lazy PRIVATE ${PROJECT_SOURCE_DIR}/tests)
endif()

if(NOT GW_SANITIZE)
  set(GW_INSTANT_LINK -static -Wl,--eh-frame-hdr -Wl,--wrap=__tunables_init -Wl,--wrap=__register_frame_info -Wl,--wrap=__deregister_frame_info
      -Wl,-u,__wrap___tunables_init -Wl,-u,__wrap___register_frame_info -Wl,-u,__wrap___deregister_frame_info CACHE INTERNAL "")
  foreach(kind dynamic static instant)
    add_executable(gw_hello_${kind} bench/hello.cpp ${CMAKE_CURRENT_BINARY_DIR}/hello_image.o)
    target_link_libraries(gw_hello_${kind} PRIVATE gw_aot)
  endforeach()
  target_link_options(gw_hello_static PRIVATE -static)
  target_link_options(gw_hello_instant PRIVATE ${GW_INSTANT_LINK})
  target_link_libraries(gw_hello_instant PRIVATE gwinstant_start)
  set_target_properties(gw_hello_instant PROPERTIES LINK_DEPENDS $<TARGET_FILE:gwinstant>)
  add_custom_command(TARGET gw_hello_instant POST_BUILD COMMAND gwinstant $<TARGET_FILE:gw_hello_instant> VERBATIM)
  add_dependencies(gw_hello_instant gwinstant)
endif()

if(GW_BUILD_TESTS AND NOT GW_SANITIZE)
  add_executable(gw_instant_check tests/instant_check.cpp)
  target_link_options(gw_instant_check PRIVATE ${GW_INSTANT_LINK})
  target_link_libraries(gw_instant_check PRIVATE gwinstant_start)
  set_target_properties(gw_instant_check PROPERTIES LINK_DEPENDS $<TARGET_FILE:gwinstant>)
  add_custom_command(TARGET gw_instant_check POST_BUILD COMMAND gwinstant -v $<TARGET_FILE:gw_instant_check> VERBATIM)
  add_dependencies(gw_instant_check gwinstant)
  add_test(NAME aot.instant.cpuid COMMAND gw_instant_check)
  add_test(NAME aot.instant.again COMMAND sh -c "$<TARGET_FILE:gwinstant> -v -o again $<TARGET_FILE:gw_instant_check> && cmp again $<TARGET_FILE:gw_instant_check> && ./again")
  foreach(kind dynamic static instant)
    add_test(NAME aot.hello.${kind} COMMAND gw_hello_${kind})
    set_tests_properties(aot.hello.${kind} PROPERTIES LABELS aot.instant TIMEOUT 20)
  endforeach()
  set_tests_properties(aot.instant.cpuid aot.instant.again PROPERTIES LABELS aot.instant TIMEOUT 60)
endif()
