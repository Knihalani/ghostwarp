// Regenerates lines of wisdom.inc on this machine:  tune_wisdom line|batch|col|big f|d SECONDS n...   (run alone; GW_CACHE=off)
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "base/cpu.h"
#include "fft/kernels.h"
#include "fft/tune.h"

int main(int argc, char** argv) {
  if (argc < 5) return 1;
  const bool dbl = argv[2][0] == 'd';
  const uint64_t end = gw::now_ns() + uint64_t(atof(argv[3]) * 1e9);
  for (int i = 4; i < argc && gw::now_ns() < end; i++) {
    const int64_t n = atol(argv[i]);
    if (!gw::fft::smooth(n)) continue;
    if (!strcmp(argv[1], "line")) gw::fft::choose_line(n, dbl, true);
    if (!strcmp(argv[1], "batch")) gw::fft::choose_batch(n, dbl, true);
    if (!strcmp(argv[1], "col")) gw::fft::choose_col(n, dbl, true);
    if (!strcmp(argv[1], "big")) gw::fft::choose_big(n, dbl, true);
  }
  fputs(gw::fft::export_wisdom().c_str(), stdout);
}
