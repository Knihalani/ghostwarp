# gw_lazy_llvm(<target> <static library> ...): <target> is made from the objects of these libraries and must not be linked with LLVM. It gets stubs for every LLVM
# function they use, and loads LLVM when the first one is called. See gen_lazy.py. Files tried at run time: the slim build below, then the system's library.
function(gw_lazy_llvm target)
  set(out ${CMAKE_CURRENT_BINARY_DIR}/${target}_llvm)
  set(files)
  foreach(m ${ARGN})
    list(APPEND files $<TARGET_FILE:${m}>)
  endforeach()
  add_custom_command(OUTPUT ${out}.S ${out}.map ${out}.rsp
    COMMAND ${GW_PYTHON} ${GW_LAZY_DIR}/gen_lazy.py --library $<TARGET_FILE:LLVM> --out ${out}.S --exports ${out}
            --load libgwllvm.so --load $<TARGET_SONAME_FILE_NAME:LLVM> --nm ${LLVM_TOOLS_BINARY_DIR}/llvm-nm --readelf ${LLVM_TOOLS_BINARY_DIR}/llvm-readelf ${files}
    DEPENDS ${ARGN} ${GW_LAZY_DIR}/gen_lazy.py VERBATIM)
  add_custom_target(${target}_llvm_stubs DEPENDS ${out}.S ${out}.map ${out}.rsp)
  target_sources(${target} PRIVATE ${out}.S)
  target_link_options(${target} PRIVATE -Wl,--no-relax)
  set_target_properties(${target} PROPERTIES GW_LAZY_OUT ${out})
endfunction()

# gw_slim_llvm(<name> <target>): a shared LLVM with exactly what gw_lazy_llvm(<target>) needs, from the static archives: only the x86 back end, no exported
# symbols beyond the stubs' names, relative relocations in compact form. Smaller and faster to load, and it cannot collide with another LLVM in the process.
function(gw_slim_llvm name target)
  get_target_property(out ${target} GW_LAZY_OUT)
  file(GLOB archives ${LLVM_LIBRARY_DIR}/libLLVM*.a)
  list(FILTER archives EXCLUDE REGEX "Testing|Exegesis|TableGen|gtest")
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/${name}.c "/* everything comes from archives */\n")
  add_library(${name} SHARED ${CMAKE_CURRENT_BINARY_DIR}/${name}.c)
  set_target_properties(${name} PROPERTIES LINKER_LANGUAGE CXX OUTPUT_NAME gwllvm LINK_DEPENDS "${out}.map;${out}.rsp")
  add_dependencies(${name} ${target}_llvm_stubs)
  target_link_options(${name} PRIVATE --ld-path=${GW_LLD} @${out}.rsp
    -Wl,--version-script=${out}.map,--gc-sections,-O2,--threads=2,-z,pack-relative-relocs,-z,now,--as-needed,--hash-style=gnu)
  target_link_libraries(${name} PRIVATE ${archives} z zstd tinfo)
endfunction()

# libghostwarp.so as it is when nobody has compiled anything: the same objects as target ghostwarp, but LLVM comes with the first compile. Built on demand, for
# comparison: cmake --build . --target ghostwarp_lazy. To make it the real library, the top-level CMakeLists.txt links ghostwarp this way.
function(gw_add_lazy_ghostwarp)
  get_property(engine GLOBAL PROPERTY GW_ENGINE_LIBS)
  get_property(external GLOBAL PROPERTY GW_ENGINE_EXTERNAL)
  add_library(ghostwarp_lazy SHARED EXCLUDE_FROM_ALL)
  foreach(m ${engine})
    target_sources(ghostwarp_lazy PRIVATE $<TARGET_OBJECTS:${m}>)
  endforeach()
  set_target_properties(ghostwarp_lazy PROPERTIES LINKER_LANGUAGE CXX)
  target_link_libraries(ghostwarp_lazy PRIVATE gw_flags ${external} ${CMAKE_DL_LIBS})
  target_link_options(ghostwarp_lazy PRIVATE -Wl,-z,defs,-z,pack-relative-relocs,--as-needed,-O1,--gc-sections)
  gw_lazy_llvm(ghostwarp_lazy ${engine})
  foreach(program start hello_api)
    add_executable(gw_${program}_lazy EXCLUDE_FROM_ALL ${GW_LAZY_DIR}/../bench/${program}.c)
    target_link_libraries(gw_${program}_lazy PRIVATE ghostwarp_lazy)
    target_include_directories(gw_${program}_lazy PRIVATE ${PROJECT_SOURCE_DIR}/include)
    add_executable(gw_${program}_eager EXCLUDE_FROM_ALL ${GW_LAZY_DIR}/../bench/${program}.c)
    target_link_libraries(gw_${program}_eager PRIVATE ghostwarp)
  endforeach()
endfunction()
