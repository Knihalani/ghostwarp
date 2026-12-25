// Races that thread sanitizer reports and that are intended.
//
// FastPaths::disarm and FastPaths::rests end the fast path of a thread that is asleep in the kernel. They store, atomically, into words that the inline functions of
// ghostwarp/fastpath.h read without atomics, because an atomic load of all words of a launch would keep the compiler from vectorising the comparison. A thread that
// wakes up at that moment reads the old or the new value of an aligned word. With the old one it launches as before, and detach_sleeper() finds it awake and gives up;
// with the new one it takes the slow path. FastPaths::set_lazy is like that, too: what another thread submits counts for a sync only if the program has made sure that it
// comes first, and then the store comes first as well.
#if defined(__has_feature)
#if __has_feature(thread_sanitizer)
extern "C" const char* __tsan_default_suppressions() { return "race:gw::rt::FastPaths::disarm\nrace:gw::rt::FastPaths::rests\nrace:gw::rt::FastPaths::set_lazy\n"; }
#endif
#endif
