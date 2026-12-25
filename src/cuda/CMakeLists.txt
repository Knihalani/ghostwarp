# Module cuda. Everything here sees the engine only through the public C API.
add_library(gw_cuda_registry STATIC registry.cpp fatbin.cpp)
set_target_properties(gw_cuda_registry PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(gw_cuda_registry PUBLIC gw_flags ghostwarp ${CMAKE_DL_LIBS})

# The toolkit directory that build systems see: <build>/toolkit/{bin,include,lib64,nvvm}. The libraries find each other through $ORIGIN.
set(GW_TOOLKIT ${CMAKE_BINARY_DIR}/toolkit)
set(GW_TOOLKIT_SOURCE ${PROJECT_SOURCE_DIR}/toolkit)

function(gw_cuda_library target)
  add_library(${target} SHARED ${ARGN})
  target_include_directories(${target} SYSTEM PRIVATE ${GW_TOOLKIT_SOURCE}/include)
  target_link_libraries(${target} PRIVATE gw_cuda_registry ${CMAKE_DL_LIBS})
  target_link_options(${target} PRIVATE LINKER:-z,nodelete)  # its threads may outlive the dlclose of the last library that uses it
  set_target_properties(${target} PROPERTIES INSTALL_RPATH "$ORIGIN")
endfunction()

gw_cuda_library(cudart cudart.cpp)
set_target_properties(cudart PROPERTIES SOVERSION 12 VERSION 12.1.0)
gw_cuda_library(cuda_driver cudadrv.cpp)
set_target_properties(cuda_driver PROPERTIES OUTPUT_NAME cuda SOVERSION 1 VERSION 1.0)
gw_cuda_library(nvrtc nvrtc.cpp)
set_target_properties(nvrtc PROPERTIES SOVERSION 12 VERSION 12.1.0)

add_library(cudadevrt STATIC cudadevrt.cpp)
set_target_properties(cudadevrt PROPERTIES ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_LIBRARY_OUTPUT_DIRECTORY})

add_executable(gwcc gwcc.cpp fatbin.cpp)
target_link_libraries(gwcc PRIVATE gw_flags)
set_target_properties(gwcc PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${GW_TOOLKIT}/bin)

find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_custom_command(OUTPUT ${GW_TOOLKIT}/nvvm/libdevice/libdevice.10.bc
  COMMAND ${CMAKE_COMMAND} -E make_directory ${GW_TOOLKIT}/nvvm/libdevice
  COMMAND Python3::Interpreter ${GW_TOOLKIT_SOURCE}/libdevice/build_libdevice.py ${GW_CLANGXX} ${LLVM_TOOLS_BINARY_DIR}/llvm-as
          ${GW_TOOLKIT}/nvvm/libdevice/libdevice.10.bc
  DEPENDS ${GW_TOOLKIT_SOURCE}/libdevice/build_libdevice.py VERBATIM)

# Tool names that share one binary, and everything that is a link in the build directory and a copy in an installation.
set(tool_links)
foreach(tool nvcc ptxas fatbinary)
  list(APPEND tool_links COMMAND ${CMAKE_COMMAND} -E create_symlink gwcc ${GW_TOOLKIT}/bin/${tool})
endforeach()
add_custom_command(OUTPUT ${GW_TOOLKIT}/.links
  COMMAND ${CMAKE_COMMAND} -E make_directory ${GW_TOOLKIT}/bin
  ${tool_links}
  COMMAND ${CMAKE_COMMAND} -E create_symlink ${GW_TOOLKIT_SOURCE}/include ${GW_TOOLKIT}/include
  COMMAND ${CMAKE_COMMAND} -E create_symlink ${GW_TOOLKIT_SOURCE}/version.json ${GW_TOOLKIT}/version.json
  COMMAND ${CMAKE_COMMAND} -E create_symlink ${GW_TOOLKIT_SOURCE}/version.txt ${GW_TOOLKIT}/version.txt
  COMMAND ${CMAKE_COMMAND} -E create_symlink ${CMAKE_LIBRARY_OUTPUT_DIRECTORY} ${GW_TOOLKIT}/lib64
  COMMAND ${CMAKE_COMMAND} -E touch ${GW_TOOLKIT}/.links VERBATIM)
add_custom_target(toolkit ALL DEPENDS ${GW_TOOLKIT}/.links ${GW_TOOLKIT}/nvvm/libdevice/libdevice.10.bc)
add_dependencies(toolkit gwcc cudart cuda_driver nvrtc cudadevrt)

gw_test(cuda SOURCES tests/contract_test.cpp tests/fatbin_test.cpp LIBS gw_cuda_registry)
if(GW_BUILD_TESTS)
  gw_test(cuda_driver MODULE cuda SOURCES tests/driver_test.cpp LIBS cuda_driver nvrtc ${CMAKE_DL_LIBS})
  target_include_directories(test_cuda_driver SYSTEM PRIVATE ${GW_TOOLKIT_SOURCE}/include)
  add_dependencies(test_cuda_driver toolkit)  # NVRTC runs gwcc
  add_test(NAME cuda.gwcc COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/gwcc_test.sh ${GW_TOOLKIT}/bin/gwcc)
  set_tests_properties(cuda.gwcc PROPERTIES LABELS cuda.gwcc TIMEOUT 120 ENVIRONMENT "GW_CACHE=off;GW_CLANG=${GW_CLANGXX}")
  add_test(NAME cuda.cmake_project COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake_project_test.sh ${GW_TOOLKIT} ${GW_CLANGXX})
  set_tests_properties(cuda.cmake_project PROPERTIES LABELS cuda.gwcc TIMEOUT 120 ENVIRONMENT GW_CACHE=off)
  add_subdirectory(${GW_TOOLKIT_SOURCE}/examples ${CMAKE_BINARY_DIR}/examples)
  add_subdirectory(tests/programs)
  add_subdirectory(${PROJECT_SOURCE_DIR}/tests/programs ${CMAKE_BINARY_DIR}/tests/cuda_programs)
endif()

# cmake --install: <prefix>/toolkit is complete and can be moved.
set(to toolkit)  # relative, so that cmake --install --prefix works
install(TARGETS ghostwarp cudart cuda_driver nvrtc LIBRARY DESTINATION ${to}/lib64)
install(TARGETS cudadevrt ARCHIVE DESTINATION ${to}/lib64)
install(TARGETS gwcc RUNTIME DESTINATION ${to}/bin)
foreach(tool nvcc ptxas fatbinary)
  install(FILES ${GW_TOOLKIT}/bin/${tool} DESTINATION ${to}/bin)
endforeach()
install(DIRECTORY ${GW_TOOLKIT_SOURCE}/include ${GW_TOOLKIT_SOURCE}/examples DESTINATION ${to})
install(FILES ${GW_TOOLKIT_SOURCE}/version.json ${GW_TOOLKIT_SOURCE}/version.txt DESTINATION ${to})
install(FILES ${GW_TOOLKIT}/nvvm/libdevice/libdevice.10.bc DESTINATION ${to}/nvvm/libdevice)
