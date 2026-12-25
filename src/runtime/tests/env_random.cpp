// Linked into test_runtime_random: every test there runs with a random schedule.
#include <cstdlib>
namespace { [[maybe_unused]] const int g_env = setenv("GW_SCHED_SEED", "20240607", 0); }
