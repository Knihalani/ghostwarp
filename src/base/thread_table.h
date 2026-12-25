// thread_table.h - tables that each thread has one of, kept on the heap.
//
// glibc reserves only about 1.6 KB of static thread-local storage for all libraries that are loaded with dlopen, which is how Python and plugins
// load this one. A large thread_local array makes the whole library fail to load ("cannot allocate memory in static TLS block"); the test
// api.dlopen notices. A pointer costs eight bytes, and reading it costs one load and one well predicted branch.
#pragma once
#include <utility>

namespace gw {

// ThreadTable<T>::get() is this thread's T: value-initialised on first use, deleted when the thread ends. One table per type.
template <class T> class ThreadTable {
 public:
  static T& get() {
    if (T* t = table_) [[likely]] return *t;
    return make();
  }

 private:
  [[gnu::noinline, gnu::cold]] static T& make() {
    static thread_local struct Owner {
      ~Owner() { delete std::exchange(table_, nullptr); }
    } owner;
    (void)&owner;  // now constructed, so that its destructor runs at the end of the thread
    return *(table_ = new T());
  }
  static inline constinit thread_local T* table_ = nullptr;
};

}  // namespace gw
