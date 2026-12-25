// Loads libghostwarp.so the way Python and plugins do. This fails with "cannot allocate memory in static TLS block" when the library
// has more thread-local data than glibc reserves for libraries that arrive after program start.
#include <dlfcn.h>
#include <stdio.h>

int main(int argc, char** argv) {
  void* library = argc == 2 ? dlopen(argv[1], RTLD_NOW | RTLD_LOCAL) : NULL;
  if (!library) {
    printf("%s\n", argc == 2 ? dlerror() : "usage: dlopen_test LIBRARY");
    return 1;
  }
  if (!dlsym(library, "gwLaunchStub")) {
    printf("%s\n", dlerror());
    return 1;
  }
  return 0;
}
