gw_module(ptx
  SOURCES
    addresses.cpp
    ast.cpp
    bitcode.cpp
    flush.cpp
    frontend.cpp
    kernel_view.cpp
    lexer.cpp
    link.cpp
    lower.cpp
    lower_float.cpp
    lower_function.cpp
    lower_integer.cpp
    lower_memory.cpp
    lower_sync.cpp
    lower_video.cpp
    math_names.cpp
    opcodes.cpp
    parse_const.cpp
    parse_inst.cpp
    parse_video.cpp
    parser.cpp
    special.cpp
    spin.cpp
    types.cpp
  DEPS gw_base
  LLVM)

gw_test(ptx SOURCES tests/contract_test.cpp tests/parse_test.cpp tests/lower_test.cpp tests/bitcode_test.cpp LIBS gw_ptx)
gw_test(ptx_corpus MODULE ptx SOURCES tests/corpus_test.cpp LIBS gw_ptx)
if(GW_BUILD_TESTS)
  target_compile_definitions(test_ptx_corpus PRIVATE GW_PTX_CORPUS="${CMAKE_CURRENT_SOURCE_DIR}/tests/corpus")
endif()
