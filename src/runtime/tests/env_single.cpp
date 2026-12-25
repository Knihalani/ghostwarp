// Linked into test_runtime_single: no worker threads.
#include <cstdlib>
namespace { [[maybe_unused]] const int g_env = setenv("GW_THREADS", "1", 0); }
