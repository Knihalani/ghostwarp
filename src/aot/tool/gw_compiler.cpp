// gw-compiler: see service/service.h. Started by programs, not by people: gw-compiler --socket=N
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "aot/service/service.h"

int main(int argc, char** argv) {
  if (argc != 2 || std::strncmp(argv[1], "--socket=", 9) != 0) { std::fprintf(stderr, "gw-compiler is started by ghostwarp programs when they need new code\n"); return 2; }
  return gw::aot::serve_requests(std::atoi(argv[1] + 9));
}
