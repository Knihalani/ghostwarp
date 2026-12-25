/* startbench - how long complete processes take.
 *
 *   startbench RUNS [-w N] COMMAND ARG ...
 *
 * wall: from vfork() to the end of the child, as the parent sees it. first: from vfork() to the moment that the child reports by writing CLOCK_MONOTONIC in
 * nanoseconds (8 bytes) to file descriptor 3 when its first kernel has completed; programs that never write there have no such column. N runs come first and do not
 * count. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static uint64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec; }
static int by_value(const void* a, const void* b) { const uint64_t x = *(const uint64_t*)a, y = *(const uint64_t*)b; return (x > y) - (x < y); }
static void show(const char* what, uint64_t* v, int n) {
  if (!n) return;
  qsort(v, (size_t)n, sizeof *v, by_value);
  printf("  %s best %8.1f  median %8.1f  p90 %8.1f us", what, (double)v[0] * 1e-3, (double)v[n / 2] * 1e-3, (double)v[n * 9 / 10] * 1e-3);
}

int main(int argc, char** argv) {
  int at = 2, warm = 3, k = 0, reported = 0;
  if (argc > 4 && !strcmp(argv[2], "-w")) { warm = atoi(argv[3]); at = 4; }
  if (argc <= at) { fprintf(stderr, "usage: startbench RUNS [-w N] COMMAND ARG ...\n"); return 2; }
  const int runs = atoi(argv[1]);
  uint64_t *wall = malloc(sizeof *wall * (size_t)runs), *first = malloc(sizeof *first * (size_t)runs);
  int p[2];
  if (pipe2(p, O_NONBLOCK) != 0) return 1;
  if (p[1] != 3) { if (p[0] == 3) { p[0] = dup(3); } dup2(p[1], 3); close(p[1]); }
  fcntl(3, F_SETFD, 0);
  fcntl(p[0], F_SETFD, FD_CLOEXEC);
  const int null = open("/dev/null", O_WRONLY | O_CLOEXEC);
  for (int i = -warm; i < runs; i++) {
    uint64_t done = 0;
    int status;
    const uint64_t t0 = now();
    const pid_t pid = vfork();
    if (pid == 0) { dup2(null, 1); execvp(argv[at], argv + at); _exit(127); }
    while (waitpid(pid, &status, 0) < 0) {}
    const uint64_t t1 = now();
    if (status != 0) { fprintf(stderr, "startbench: %s failed with status %#x\n", argv[at], status); return 1; }
    const ssize_t n = read(p[0], &done, 8);
    if (i < 0) continue;
    wall[k++] = t1 - t0;
    if (n == 8) first[reported++] = done - t0;
  }
  struct rusage u;
  getrusage(RUSAGE_CHILDREN, &u);
  show("wall", wall, k);
  show("| first kernel", first, reported);
  printf("  %ld faults  ", u.ru_minflt / (runs + warm));
  for (int i = at; i < argc; i++) printf(" %s", argv[i]);
  printf("\n");
  return 0;
}
