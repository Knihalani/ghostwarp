// Linked into test_runtime_crowded: more slots than CPUs, and workers that go to sleep almost at once.
#include <cstdlib>
namespace { [[maybe_unused]] const int g_env = setenv("GW_THREADS", "7", 0) + setenv("GW_SPIN_US", "1", 0); }
