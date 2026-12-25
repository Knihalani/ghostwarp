// Stub: checks that the engine loads and prints what it is. The spec grammar is in docs/ARCHITECTURE.md section 14.
#include <cstdio>

#include "ghostwarp/ghostwarp.h"

int main(int argc, char** argv) {
  gwDeviceInfo info{};
  info.struct_size = sizeof info;
  if (gwDeviceGetInfo(&info) != GW_OK) { std::fprintf(stderr, "gwrun: %s\n", gwErrorString(gwPeekError())); return 1; }
  if (argc != 4) { std::printf("usage: gwrun PTX SPEC DUMP    (%s, %u-bit SIMD)\n", info.name, info.simd_bits); return argc == 1 ? 0 : 2; }
  std::fprintf(stderr, "gwrun: not implemented\n");
  return 77;
}
