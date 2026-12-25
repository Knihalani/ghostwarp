# Module runtime. Links neither jit nor planner: executors are installed from above.
gw_module(runtime SOURCES pool.cpp arena.cpp ledger.cpp device.cpp inorder.cpp trace.cpp rtcalls.cpp fastpath.cpp DEPS gw_base)
gw_test(runtime SOURCES tests/contract_test.cpp LIBS gw_runtime)
