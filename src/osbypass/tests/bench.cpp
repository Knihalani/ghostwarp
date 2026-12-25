// bench_osbypass <section> ... : what the incumbent costs and what the replacement costs, side by side. Run it alone on the machine (tools/cpu-lock exclusive).
//   heap [MB]     a host array is allocated, written, read and freed, three times over: glibc against bigheap
//   copy [threads], fill [threads]    glibc against the routes, by size
//   dirty [MB]    cost of write tracking
//   fresh [MB]    memset of memory that nobody has written yet; faults taken by idle threads
//   load FILE     read() against load_file and map_file, cached and not cached
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "osbypass/bigheap.h"
#include "osbypass/copy.h"
#include "osbypass/dirty.h"
#include "osbypass/fileload.h"
#include "osbypass/fresh.h"
#include "osbypass/prefault.h"

using namespace gw::os;

namespace {

constexpr size_t MB = 1u << 20;
double now_us() { return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
double timed(const std::function<void()>& f) { const double t = now_us(); f(); return now_us() - t; }
double best_of(int n, const std::function<void()>& f) { double b = 1e30; for (int i = 0; i < n; i++) b = std::min(b, timed(f)); return b; }

// Spinning threads: the cost of waking them up is not the subject here.
class Crew {
 public:
  explicit Crew(unsigned n) : n_(n) { for (unsigned i = 1; i < n; i++) t_.emplace_back([this, i] { serve(i); }); }
  ~Crew() { stop_ = true; gen_++; for (auto& x : t_) x.join(); }
  void run(const std::function<void(unsigned)>& f) {
    f_ = &f;
    left_ = n_ - 1;
    gen_++;
    f(0);
    while (left_.load()) __builtin_ia32_pause();
  }
  unsigned size() const { return n_; }

 private:
  void serve(unsigned i) {
    for (unsigned seen = 0;;) {
      while (gen_.load() == seen) __builtin_ia32_pause();
      seen++;
      if (stop_) return;
      (*f_)(i);
      left_--;
    }
  }
  unsigned n_;
  std::vector<std::thread> t_;
  const std::function<void(unsigned)>* f_ = nullptr;
  std::atomic<unsigned> gen_{0}, left_{0};
  std::atomic<bool> stop_{false};
};
Crew* g_crew;
void on_crew(uint32_t n, void (*fn)(void*, uint32_t), void* ctx) {
  std::atomic<uint32_t> next{0};
  g_crew->run([&](unsigned) { for (uint32_t i; (i = next.fetch_add(1)) < n;) fn(ctx, i); });
}

void heap(size_t mb) {
  const size_t n = mb * MB;
  struct Way { const char* name; std::function<void*(size_t)> get; std::function<void(void*)> put; };
  const Way ways[] = {{"glibc malloc", [](size_t n) { return malloc(n); }, [](void* p) { free(p); }},
                      {"big_alloc", [](size_t n) { return big_alloc(n); }, [](void* p) { big_free(p); }}};
  std::printf("host array of %zu MB, one thread, ms        alloc+write      read     free\n", mb);
  for (const Way& w : ways) {
    for (int round = 0; round < 3; round++) {
      float* a = nullptr;
      const double t0 = timed([&] {
        a = static_cast<float*>(w.get(n));
        for (size_t i = 0; i < n / 4; i++) a[i] = float(i) * 0.5f;
      });
      float s = 0;
      const double t1 = timed([&] { for (size_t i = 0; i < n / 4; i += 16) s += a[i]; });
      const double t2 = timed([&] { w.put(a); });
      std::printf("  %-14s round %d                 %10.2f %10.2f %8.3f%s\n", w.name, round, t0 / 1e3, t1 / 1e3, t2 / 1e3, s == 1 ? "!" : "");
    }
  }
  // Growing, as std::vector and realloc do.
  for (int which = 0; which < 2; which++) {
    const double t = timed([&] {
      char* p = static_cast<char*>(which ? big_alloc(8 * MB) : malloc(8 * MB));
      std::memset(p, 1, 8 * MB);
      for (size_t m = 16 * MB; m <= n; m *= 2) {
        p = static_cast<char*>(which ? big_realloc(p, m) : realloc(p, m));
        std::memset(p + m / 2, 1, m / 2);
      }
      which ? big_free(p) : free(p);
    });
    std::printf("  %-14s realloc 8 MB -> %zu MB, writing the new half: %.2f ms\n", which ? "big_realloc" : "glibc", mb, t / 1e3);
  }
}

void routes(bool filling, unsigned threads) {
  Crew crew(threads);
  const size_t max = 256 * MB;
  char* m = static_cast<char*>(big_alloc_at(2 * max + 8 * MB, 0));
  std::memset(m, 1, 2 * max + 8 * MB);
  char *d = m, *s = m + max + 2 * MB + 4096 + 1536;
  struct Way { const char* name; std::function<void(char*, char*, size_t)> f; };
  std::vector<Way> ways;
  if (filling) {
    ways = {{"glibc memset", [](char* d, char*, size_t n) { std::memset(d, 0, n); }},
            {"cached", [](char* d, char*, size_t n) { fill(Route::Cached, d, 0, n); }},
            {"stream", [](char* d, char*, size_t n) { fill(Route::Stream, d, 0, n); }},
            {"chosen", [=](char* d, char*, size_t n) { fill(fill_route(n * threads, threads), d, 0, n); }}};
  } else {
    ways = {{"glibc memcpy", [](char* d, char* s, size_t n) { std::memcpy(d, s, n); }},
            {"cached", [](char* d, char* s, size_t n) { copy(Route::Cached, d, s, n); }},
            {"stream", [](char* d, char* s, size_t n) { copy(Route::Stream, d, s, n); }},
            {"far", [](char* d, char* s, size_t n) { copy(Route::Far, d, s, n); }},
            {"chosen", [=](char* d, char* s, size_t n) { copy(copy_route(n * threads, threads), d, s, n); }}};
  }
  std::printf("%s, %u thread(s), GB/s, best of 5\n%-14s", filling ? "fill" : "copy", threads, "KB");
  std::vector<size_t> sizes;
  for (size_t n = 4096; n <= max; n *= 4) sizes.push_back(n);
  for (const size_t n : sizes) std::printf("%9zu", n >> 10);
  std::puts("");
  std::vector<std::vector<double>> best(ways.size(), std::vector<double>(sizes.size(), 1e30));
  for (int round = 0; round < 5; round++) {
    for (size_t k = 0; k < sizes.size(); k++) {
      const size_t n = sizes[k], reps = std::max<size_t>(1, 16 * MB / n);
      for (size_t w = 0; w < ways.size(); w++) {
        auto once = [&] {
          crew.run([&](unsigned i) {
            const size_t a = n * i / threads & ~size_t(63), b = i + 1 == threads ? n : n * (i + 1) / threads & ~size_t(63);
            ways[w].f(d + a, s + a, b - a);
          });
        };
        once();                      // each way finds the caches as it leaves them itself
        const double t = timed([&] { for (size_t r = 0; r < reps; r++) once(); });
        best[w][k] = std::min(best[w][k], t / double(reps));
      }
    }
  }
  for (size_t w = 0; w < ways.size(); w++) {
    std::printf("%-14s", ways[w].name);
    for (size_t k = 0; k < sizes.size(); k++) std::printf("%9.1f", double(sizes[k]) / best[w][k] / 1e3);
    std::puts("");
  }
  big_free(m);
}

void dirty(size_t mb) {
  const size_t n = mb * MB;
  std::printf("write tracking of %zu MB (available: %d)\n", mb, dirty_tracking_available());
  for (const bool huge : {true, false}) {
    char* p = static_cast<char*>(mmap(nullptr, n + 2 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    madvise(p, n + 2 * MB, huge ? MADV_HUGEPAGE : MADV_NOHUGEPAGE);
    std::memset(p, 1, n + 2 * MB);
    auto touch = [&](size_t step) { for (size_t i = 0; i < n; i += step) p[i]++; };
    const double plain = best_of(3, [&] { std::memset(p, 2, n); });
    std::unique_ptr<DirtyTracker> t;
    std::vector<Span> w;
    std::printf("%s pages\n  start                          %9.1f us\n", huge ? "2 MB" : "4 KB", timed([&] { t = DirtyTracker::start(p, n); }));
    if (!t) return;
    std::printf("  collect, nothing written       %9.1f us\n", best_of(5, [&] { w.clear(); t->collect(&w); }));
    const double sparse = timed([&] { touch(16 * MB); });
    std::printf("  write 1 page in 4096           %9.1f us, %.2f us per write\n", sparse, sparse / double(n / (16 * MB)));
    std::printf("  collect after that             %9.1f us\n", timed([&] { w.clear(); t->collect(&w); }));
    const double first = timed([&] { touch(4096); });
    std::printf("  write every page               %9.1f us, %.3f us per page\n", first, first / double(n / 4096));
    std::printf("  collect after that             %9.1f us\n", timed([&] { w.clear(); t->collect(&w); }));
    std::printf("  memset of everything           %9.1f us, untracked %.1f us\n", timed([&] { std::memset(p, 3, n); }), plain);
    t.reset();
    std::printf("  memset after tracking ended    %9.1f us\n", best_of(3, [&] { std::memset(p, 3, n); }));
    munmap(p, n + 2 * MB);
  }
}

void load(const char* path) {
  const int fd = open(path, O_RDONLY);
  struct stat st;
  if (fd < 0 || fstat(fd, &st) != 0) return std::perror(path);
  const size_t n = size_t(st.st_size);
  Crew crew(4);
  g_crew = &crew;
  std::atomic<uint64_t> sink{0};
  auto sum = [&](const char* p) {
    crew.run([&](unsigned i) {
      uint64_t s = 0;
      for (size_t k = n / 8 * i / 4, e = n / 8 * (i + 1) / 4; k < e; k++) s += reinterpret_cast<const uint64_t*>(p)[k];
      sink += s;
    });
  };
  auto evict = [&] { posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED); };
  std::printf("%zu MB file, memory allocated as part of the job, 4 threads         load ms   + reading all of it once\n", n / MB);
  for (const bool warm : {false, true}) {
    for (int way = 0; way < 3; way++) {
      double best_load = 1e30, best_all = 1e30;
      for (int round = 0; round < 3; round++) {
        if (warm) { std::vector<char> b(MB); for (size_t o = 0; o < n; o += MB) if (pread(fd, b.data(), MB, off_t(o)) < 0) return std::perror("pread"); }
        else evict();
        char* p = nullptr;
        const double t0 = now_us();
        if (way == 2) {
          p = static_cast<char*>(map_file(fd, 0, n, on_crew));
        } else {
          p = static_cast<char*>(mmap(nullptr, n + 2 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
          madvise(p, n + 2 * MB, MADV_HUGEPAGE);
          if (way == 0) { for (size_t o = 0; o < n;) { const ssize_t r = pread(fd, p + o, n - o, off_t(o)); if (r <= 0) return std::perror("pread"); o += size_t(r); } }
          else if (load_file(fd, 0, p, n, on_crew)) return std::perror("load_file");
        }
        const double t1 = now_us();
        sum(p);
        const double t2 = now_us();
        way == 2 ? unmap_file(p, n) : void(munmap(p, n + 2 * MB));
        best_load = std::min(best_load, t1 - t0);
        best_all = std::min(best_all, t2 - t0);
      }
      std::printf("  %-14s %-44s %10.1f %10.1f\n", warm ? "in page cache" : "on disk", way == 0 ? "read()" : way == 1 ? "load_file" : "map_file", best_load / 1e3, best_all / 1e3);
    }
  }
  close(fd);
}

// What cudaMalloc + cudaMemset(0) + a kernel that writes everything cost, with and without knowing that fresh memory is zero, and with idle threads that
// prefault while the host prepares its data for 30 ms.
void fresh(size_t mb) {
  const size_t n = mb * MB, chunk = 2 * MB;
  Crew crew(4);
  std::printf("%zu MB of fresh memory, 4 threads, ms            memset(0)   first kernel   sum\n", mb);
  for (int way = 0; way < 3; way++) {
    double a = 1e30, b = 1e30, c = 1e30;
    for (int round = 0; round < 3; round++) {
      char* m = static_cast<char*>(mmap(nullptr, n + 2 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
      char* p = reinterpret_cast<char*>((uintptr_t(m) + 2 * MB - 1) & ~(2 * MB - 1));
      madvise(p, n, MADV_HUGEPAGE);
      auto over = [&](const std::function<void(char*)>& f) {
        std::atomic<size_t> next{0};
        crew.run([&](unsigned) { for (size_t o; (o = next.fetch_add(chunk)) < n;) f(p + o); });
      };
      if (way == 2) {
        prefault_request(p, n);
        const double until = now_us() + 30000;
        crew.run([&](unsigned i) { if (i) while (prefault_step()) {} else while (now_us() < until) {} });
      }
      const double t0 = timed([&] { over([&](char* q) { if (way == 0 || !reads_as_zero(q, chunk)) fill(Route::Stream, q, 0, chunk); }); });
      const double t1 = timed([&] { over([&](char* q) { fill(Route::Stream, q, 0x3F800000, chunk); }); });
      a = std::min(a, t0), b = std::min(b, t1), c = std::min(c, t0 + t1);
      munmap(m, n + 2 * MB);
    }
    const char* names[] = {"always fill", "reads_as_zero", "prefaulted in 30 ms of host work"};
    std::printf("  %-44s %10.2f %10.2f %10.2f\n", names[way], a / 1e3, b / 1e3, c / 1e3);
  }
  char* m = static_cast<char*>(mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  int yes = 0;
  std::printf("  reads_as_zero of 2 MB: %.2f us\n", best_of(20, [&] { yes += reads_as_zero(m + 8 * MB, 2 * MB); }));
  munmap(m, n);
}

}  // namespace

int main(int argc, char** argv) {
  const std::string what = argc > 1 ? argv[1] : "";
  const char* arg = argc > 2 ? argv[2] : nullptr;
  if (what == "heap") heap(arg ? size_t(std::atoi(arg)) : 256);
  else if (what == "copy" || what == "fill") routes(what == "fill", arg ? unsigned(std::atoi(arg)) : 1);
  else if (what == "dirty") dirty(arg ? size_t(std::atoi(arg)) : 256);
  else if (what == "fresh") fresh(arg ? size_t(std::atoi(arg)) : 512);
  else if (what == "load" && arg) load(arg);
  else return std::puts("usage: bench_osbypass heap [MB] | copy [threads] | fill [threads] | fresh [MB] | dirty [MB] | load FILE"), 1;
}
