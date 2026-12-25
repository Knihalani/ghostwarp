// A program that knows nothing about CUDA and loads a library that does, several times. Each load starts with fresh device variables.
// usage: plugin_host <library>
#include <dlfcn.h>

#include <cstdio>

int main(int, char** argv) {
  for (int round = 0; round < 5; round++) {
    void* const library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) {
      std::printf("%s\n", dlerror());
      return 1;
    }
    const auto sum_of_multiples = reinterpret_cast<int (*)(int)>(dlsym(library, "sum_of_multiples"));
    for (int factor = 4; factor < 6; factor++) {
      const int got = sum_of_multiples(1000), expected = factor * 999 * 500;
      if (got != expected) {
        std::printf("round %d: %d instead of %d\n", round, got, expected);
        return 1;
      }
    }
    dlclose(library);
  }
  std::puts("ok");
  return 0;
}
