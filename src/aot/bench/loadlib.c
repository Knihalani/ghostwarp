/* loadlib LIBRARY - how long dlopen takes in a fresh process, best and median of 21 processes. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e6 + (double)t.tv_nsec * 1e-3; }
static int by_value(const void* a, const void* b) { const double x = *(const double*)a, y = *(const double*)b; return (x > y) - (x < y); }

int main(int argc, char** argv) {
  double v[21];
  int p[2];
  struct rusage u;
  if (argc != 2 || pipe(p) != 0) return 2;
  for (int i = -1; i < 21; i++) {
    double t = 0;
    if (fork() == 0) {
      t = now();
      if (!dlopen(argv[1], RTLD_LAZY | RTLD_LOCAL)) { fprintf(stderr, "%s\n", dlerror()); _exit(1); }
      t = now() - t;
      _exit(write(p[1], &t, sizeof t) != sizeof t);
    }
    int status;
    wait(&status);
    if (status != 0 || read(p[0], &t, sizeof t) != sizeof t) return 1;
    if (i >= 0) v[i] = t;
  }
  getrusage(RUSAGE_CHILDREN, &u);
  qsort(v, 21, sizeof *v, by_value);
  printf("dlopen best %8.1f  median %8.1f us  %ld faults  max RSS %ld MB  %s\n", v[0], v[10], u.ru_minflt / 22, u.ru_maxrss / 1024, argv[1]);
  return 0;
}
