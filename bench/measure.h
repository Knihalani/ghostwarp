// measure.h - timing one function in a process of its own.
//
// Every sample is stamped with the time that threads of this process spent waiting for a CPU (/proc/self/task/*/schedstat). Samples that other processes
// disturbed are recognised by this cause, never by being slow. The statistics are the business of report.py: here the samples are only collected.
#pragma once
#include <dirent.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace bench {

inline uint64_t now_ns() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC_RAW, &t);
  return uint64_t(t.tv_sec) * 1'000'000'000 + uint64_t(t.tv_nsec);
}

// Time that all threads of this process have spent runnable but not running.
class RunQueue {
 public:
  RunQueue() {
    DIR* d = opendir("/proc/self/task");
    while (dirent* e = d ? readdir(d) : nullptr) {
      if (e->d_name[0] == '.') continue;
      int f = open((std::string("/proc/self/task/") + e->d_name + "/schedstat").c_str(), O_RDONLY | O_CLOEXEC);
      if (f >= 0) files_.push_back(f);
    }
    if (d) closedir(d);
  }
  ~RunQueue() {
    for (int f : files_) close(f);
  }
  RunQueue(const RunQueue&) = delete;

  uint64_t waited_ns() const {
    uint64_t sum = 0;
    for (int f : files_) {
      char text[96];
      ssize_t n = pread(f, text, sizeof text - 1, 0);
      unsigned long long ran = 0, waited = 0;
      if (n <= 0) continue;
      text[n] = 0;
      if (std::sscanf(text, "%llu %llu", &ran, &waited) == 2) sum += waited;
    }
    return sum;
  }
  size_t threads() const { return files_.size(); }

 private:
  std::vector<int> files_;
};

// Share of all CPU time that other processes used since construction. The kernel counts in 10 ms ticks: meaningful from 0.3 s on.
class OtherLoad {
 public:
  double share() const {
    double all = double(machine() - machine0_), own = double(process() - process0_), wall = double(now_ns() - start_);
    return std::max(0.0, (all - own) / (wall * double(sysconf(_SC_NPROCESSORS_ONLN))));
  }

 private:
  static uint64_t machine() {
    unsigned long long v[8] = {};
    if (FILE* f = std::fopen("/proc/stat", "r")) {
      if (std::fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7) != 8) v[0] = 0;
      std::fclose(f);
    }
    return (v[0] + v[1] + v[2] + v[5] + v[6]) * 10'000'000ull;  // user nice system irq softirq
  }
  static uint64_t process() {
    rusage u;
    getrusage(RUSAGE_SELF, &u);
    return uint64_t(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1'000'000'000 + uint64_t(u.ru_utime.tv_usec + u.ru_stime.tv_usec) * 1000;
  }
  uint64_t machine0_ = machine(), process0_ = process(), start_ = now_ns();
};

struct Timing {
  std::vector<double> samples;      // seconds per call, undisturbed samples only, unless there are too few of them
  size_t taken = 0, undisturbed = 0, calls_per_sample = 1;
  double other_load = 0;            // OtherLoad::share() over the measurement
};

// `prepare` runs before every sample and is not timed. Without it, short functions are called several times per sample. `once`: a first idea of the time.
inline Timing measure(const std::function<void()>& run, const std::function<void()>& prepare, double seconds, double once) {
  constexpr double kShortestSample = 200e-6, kDisturbed = 0.005;
  constexpr size_t kMost = 2000;
  Timing t;
  for (int warm_up = 0; warm_up < 3 && once < 0.3; ++warm_up) {
    if (prepare) prepare();
    uint64_t start = now_ns();
    run();
    once = double(now_ns() - start) * 1e-9;
  }
  if (!prepare && once < kShortestSample) t.calls_per_sample = size_t(kShortestSample / std::max(once, 20e-9)) + 1;

  const size_t fewest = once > 0.5 ? 2 : 5;

  RunQueue queue;
  OtherLoad others;
  const double parallelism = std::clamp(double(queue.threads()), 1.0, double(sysconf(_SC_NPROCESSORS_ONLN)));
  std::vector<double> all;
  for (double spent = 0; all.size() < fewest || (spent < seconds && all.size() < kMost);) {
    if (prepare) prepare();
    uint64_t waited = queue.waited_ns(), start = now_ns();
    for (size_t i = 0; i < t.calls_per_sample; ++i) run();
    double elapsed = double(now_ns() - start);
    waited = queue.waited_ns() - waited;
    spent += elapsed * 1e-9;
    all.push_back(elapsed * 1e-9 / double(t.calls_per_sample));
    if (double(waited) <= kDisturbed * parallelism * elapsed) t.samples.push_back(all.back());
  }
  t.other_load = others.share();
  t.taken = all.size();
  t.undisturbed = t.samples.size();
  // Some variants always wait, because they have more threads than CPUs. Their samples are all there is; the numbers above say so.
  if (t.samples.size() < 3 || t.samples.size() * 4 < all.size()) t.samples = all;
  return t;
}

}  // namespace bench
