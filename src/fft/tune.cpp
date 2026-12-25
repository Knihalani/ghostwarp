#include "fft/tune.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>

#include "base/cpu.h"
#include "base/env.h"
#include "fft/kernels.h"
#include "fft/line.h"

namespace gw::fft {
namespace {

const char* const kBuiltIn[] = {
#include "fft/wisdom.inc"
    nullptr};

std::string text(const std::vector<int>& v) { std::string s; for (int r : v) s += (s.empty() ? "" : "x") + std::to_string(r); return s; }
// "32x32" -> {32, 32}; empty unless the product is n and every factor is a possible radix.
std::vector<int> radices(const std::string& s, int64_t n) {
  std::vector<int> v;
  int64_t p = 1;
  for (const char* c = s.c_str(); *c;) {
    char* end;
    const long r = strtol(c, &end, 10);
    if (end == c || r < 2 || r > 64 || !smooth(r) || v.size() >= 4) return {};
    v.push_back(int(r)); p *= r;
    c = *end == 'x' ? end + 1 : end;
    if (end != c - 1 && *c) return {};
  }
  return p == n ? v : std::vector<int>{};
}

// Key: kind ("rowf", "cold", ..) and length; value: the rest of the line. Lines that make no sense are never used, see the parsers below.
class Wisdom {
 public:
  static Wisdom& get() { static Wisdom* w = new Wisdom; return *w; }
  bool find(const std::string& key, std::string* value) {
    std::lock_guard g(mu_);
    auto it = known_.find(key);
    if (it == known_.end()) return false;
    *value = it->second;
    return true;
  }
  void add(const std::string& key, const std::string& value) {
    std::lock_guard g(mu_);
    known_[key] = value;
    if (path_.empty()) return;
    const std::string line = key + " " + value + "\n";
    const int f = open(path_.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (f < 0) return;
    if (write(f, line.data(), line.size()) < 0) path_.clear();  // one write: lines of several processes do not mix
    close(f);
  }
  std::string dump() {
    std::lock_guard g(mu_);
    std::string s;
    for (auto& [k, v] : known_) s += "\"" + k + " " + v + "\",\n";
    return s;
  }

 private:
  std::mutex mu_;
  std::map<std::string, std::string> known_;
  std::string path_;

  Wisdom() {
    for (const char* const* l = kBuiltIn; *l; l++) line(*l);
    const std::string& dir = config().cache_dir;
    if (dir == "off") return;
    std::string d = dir;
    if (d.empty()) {
      const char *x = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
      if (x && *x) d = x; else if (h && *h) d = std::string(h) + "/.cache"; else return;
      mkdir(d.c_str(), 0755);
      d += "/ghostwarp";
    }
    mkdir(d.c_str(), 0755);
    // One file per processor model: the best plan depends on caches and ports.
    std::string cpu_name;
    for (char c : cpu().name) if (isalnum(static_cast<unsigned char>(c))) cpu_name += c;
    path_ = d + "/fft-wisdom-1-" + cpu_name + ".txt";
    if (FILE* f = fopen(path_.c_str(), "r")) {
      char buf[256];
      while (fgets(buf, sizeof buf, f)) line(buf);
      fclose(f);
    }
  }
  void line(const char* l) {
    char kind[16], n[24], rest[128];
    if (sscanf(l, "%15s %23s %127[^\n]", kind, n, rest) == 3) known_[std::string(kind) + " " + n] = rest;
  }
};

struct Memory {
  uint8_t* p;
  size_t n;
  explicit Memory(size_t bytes) : n((bytes + (4 << 20)) & ~size_t((2 << 20) - 1)) {
    void* m = mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    p = m == MAP_FAILED ? nullptr : static_cast<uint8_t*>(m);
    if (p) { madvise(p, n, MADV_HUGEPAGE); memset(p, 0, n); }
  }
  ~Memory() { if (p) munmap(p, n); }
};

// Shortest time of one call, in ns.
template <class F> double fastest(double budget_ns, F f) {
  f();
  uint64_t t = now_ns();
  f();
  const int64_t reps = std::max<int64_t>(1, int64_t(20000 / double(now_ns() - t + 1)));
  double best = 1e300;
  const uint64_t end = now_ns() + uint64_t(budget_ns);
  for (int k = 0; k < 3 || now_ns() < end; k++) {
    t = now_ns();
    for (int64_t i = 0; i < reps; i++) f();
    best = std::min(best, double(now_ns() - t) / double(reps));
  }
  return best;
}
constexpr double kBudget = 1e6;

std::string key(const char* kind, bool dbl, int64_t n) { return std::string(kind) + (dbl ? "d " : "f ") + std::to_string(n); }

BigChoice parse_big(const char* a, const char* b, int64_t n, bool dbl) {
  const int64_t W = vector_lanes(dbl);
  for (int64_t n1 = W; n1 <= n / W; n1 += W) {
    if (n % n1) continue;
    BigChoice c{radices(a, n1), radices(b, n / n1)};
    if (!c.a.empty() && !c.b.empty() && c.a[0] % W == 0 && c.a.size() <= 3 && c.b.size() <= 3) return c;
  }
  return {};
}

}  // namespace

// Pairs (n1, n2) with radices, best estimate first.
std::vector<BigChoice> big_plans(int64_t n, bool dbl, size_t max) {
  const int64_t W = vector_lanes(dbl);
  auto parts = [&](int64_t m, bool lead) {
    std::vector<int> bestv;
    double bc = 1e300;
    for (const auto& v : radix_plans(m, dbl, false, 64)) {
      if (v.size() > 3 || (lead && v[0] % W)) continue;
      double c = double(v.size()) * 10;
      for (int r : v) c += (r > 32 ? 3 : 0) + (r < 8 ? 3 : 0);
      if (c < bc) { bc = c; bestv = v; }
    }
    return std::make_pair(bc, bestv);
  };
  std::vector<std::pair<double, BigChoice>> all;
  for (int64_t n1 = W; n1 <= n / W; n1 += W) {
    if (n % n1) continue;
    const int64_t n2 = n / n1;
    if (n1 > 8192 || n2 > 8192) continue;
    auto a = parts(n1, true), b = parts(n2, false);
    if (a.second.empty() || b.second.empty()) continue;
    const double ratio = double(n1) / double(n2);
    all.push_back({a.first + b.first + 2 * std::max(ratio, 1 / ratio), {a.second, b.second}});
  }
  std::stable_sort(all.begin(), all.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
  std::vector<BigChoice> r;
  for (auto& x : all) if (r.size() < max) r.push_back(x.second);
  return r;
}

std::string export_wisdom() { return Wisdom::get().dump(); }

LineChoice choose_line(int64_t n, bool dbl, bool measure) {
  const std::string k = key("line", dbl, n);
  std::string v;
  if (Wisdom::get().find(k, &v)) {
    char x[64], y[64];
    LineChoice c;
    if (sscanf(v.c_str(), "big %63s %63s", x, y) == 2) { c.big = parse_big(x, y, n, dbl); if (c.possible()) return c; }
    else if (v == "registers" && Stack::possible_short(n, dbl)) { c.in_registers = true; return c; }
    else if (sscanf(v.c_str(), "%63s %d", x, &c.prefetch) == 2) { c.radices = radices(x, n); c.prefetch &= 7; if (c.possible()) return c; }
  }
  const size_t bytes = size_t(n) * (dbl ? 16 : 8);
  const auto rows = radix_plans(n, dbl, true, measure ? 8 : 1);
  const auto bigs = bytes > 32768 ? big_plans(n, dbl, measure ? 5 : 1) : std::vector<BigChoice>{};
  LineChoice best;
  if (!rows.empty()) best = {rows[0], bytes > 24576 ? 3 : 0, {}, false};
  if (!bigs.empty() && (rows.empty() || bytes > 65536)) best = {{}, 0, bigs[0], false};
  if (Stack::possible_short(n, dbl) && bytes <= 1024) { best = {}; best.in_registers = true; }
  if (!measure || n < 2 || bytes > (4 << 20) || !best.possible()) return best;
  Memory in(bytes), out(bytes), tmp(4 * bytes + (1 << 20));
  if (!in.p || !out.p || !tmp.p) return best;
  double t = 1e300;
  for (const auto& r : rows)
    for (int pf : {0, 1, 2, 3, 4, 7}) {
      if (pf && bytes < 8192) continue;
      if (pf > 3 && (r[0] % vector_lanes(dbl) || r.size() < 2)) continue;
      Blob b;
      RowOptions o;
      o.dbl = dbl; o.radices = r; o.prefetch = pf;
      Row f(b, n, o);
      if (!b.commit()) return best;
      f.resolve(b);
      const double x = fastest(kBudget, [&] { f.run(in.p, out.p, tmp.p + 1024); });
      if (x < t * 0.995) { t = x; best = {r, pf, {}, false}; }
    }
  for (const auto& p : bigs) {
    Blob b;
    BigOptions o;
    o.dbl = dbl; o.a = p.a; o.b = p.b;
    Big f(b, n, o);
    if (!b.commit() || f.tmp_bytes() + f.buf_bytes() + 1024 > tmp.n) continue;
    f.resolve(b);
    const double x = fastest(kBudget, [&] { f.run(in.p, out.p, tmp.p + 1024); });
    if (x < t * 0.995) { t = x; best = {{}, 0, p, false}; }
  }
  if (Stack::possible_short(n, dbl)) {
    Blob b;
    Short f(b, n, dbl, false);
    if (!b.commit()) return best;
    f.resolve(b);
    const double x = fastest(kBudget, [&] { f.run(in.p, out.p); });
    if (x < t * 0.995) { t = x; best = {}; best.in_registers = true; }
  }
  Wisdom::get().add(k, best.in_registers ? "registers" : best.big.a.empty() ? text(best.radices) + " " + std::to_string(best.prefetch) : "big " + text(best.big.a) + " " + text(best.big.b));
  return best;
}

Batch choose_batch(int64_t n, bool dbl, bool measure) {
  const std::string k = key("batch", dbl, n);
  const bool lanes = Stack::possible(n, dbl, Kind::Complex), shrt = Stack::possible_short(n, dbl);
  if (!lanes && !shrt) return Batch::Lines;
  std::string v;
  if (Wisdom::get().find(k, &v)) {
    if (v == "lanes" && lanes) return Batch::Lanes;
    if (v == "registers" && shrt) return Batch::Short;
    if (v == "lines") return Batch::Lines;
  }
  Batch best = shrt ? Batch::Short : n <= 64 || (n & (n - 1)) ? Batch::Lanes : Batch::Lines;
  if (!measure) return best;
  const int64_t bytes = n * (dbl ? 16 : 8), count = std::max<int64_t>(16, (128 << 10) / bytes) & ~int64_t(15);
  Memory in(size_t(count * bytes)), out(size_t(count * bytes)), tmp(1 << 20);
  if (!in.p || !out.p || !tmp.p) return best;
  double t = 1e300;
  for (Batch how : {Batch::Lanes, Batch::Short, Batch::Lines}) {
    if ((how == Batch::Lanes && !lanes) || (how == Batch::Short && !shrt)) continue;
    Blob b;
    std::unique_ptr<Stack> st;
    std::unique_ptr<Line> line;
    if (how == Batch::Lines) { LineOptions o; o.dbl = dbl; line = make_complex_line(b, n, o); }
    else { StackOptions o; o.dbl = dbl; o.in_dist = o.out_dist = bytes; o.prefetch = true; o.how = how; st = std::make_unique<Stack>(b, n, o); }
    if (!b.commit()) return best;
    if (st) st->resolve(b); else line->resolve(b);
    const double x = fastest(kBudget, [&] {
      if (st) st->run(in.p, out.p, count / st->width(), tmp.p + 1024);
      else for (int64_t i = 0; i < count; i++) line->run(in.p + i * bytes, out.p + i * bytes, tmp.p + 1024);
    });
    if (x < t) { t = x; best = how; }
  }
  Wisdom::get().add(k, best == Batch::Lanes ? "lanes" : best == Batch::Short ? "registers" : "lines");
  return best;
}

std::vector<int> choose_col(int64_t n, bool dbl, bool measure) {
  const std::string k = key("col", dbl, n);
  std::string v;
  if (Wisdom::get().find(k, &v)) { auto r = radices(v.substr(0, v.find(' ')), n); if (!r.empty()) return r; }
  auto plans = radix_plans(n, dbl, false, measure ? 8 : 1);
  if (plans.empty()) return {};
  std::vector<int> best = plans[0];
  if (!measure || n < 2 || n > 16384) return best;
  // The middle of a matrix with 64 columns, in place, as in a two-dimensional transform.
  const int64_t cx = dbl ? 16 : 8, row = 64 * cx;
  Memory data(size_t(n * row)), tmp(size_t(n * 128) + 65536);
  if (!data.p || !tmp.p) return best;
  double t = 1e300;
  for (const auto& r : plans) {
    Blob b;
    ColOptions o;
    o.dbl = dbl; o.radices = r; o.in_stride = o.out_stride = row; o.prefetch = n * row > 65536;
    Col f(b, n, o);
    if (!b.commit()) return best;
    f.resolve(b);
    const double x = fastest(kBudget, [&] { for (int64_t c = 0; c < row; c += 128) f.run(data.p + c, data.p + c, tmp.p + 1024); });
    if (x < t * 0.995) { t = x; best = r; }
  }
  Wisdom::get().add(k, text(best) + " 0");
  return best;
}

BigChoice choose_big(int64_t n, bool dbl, bool measure) {
  const std::string k = key("big", dbl, n);
  std::string v;
  if (Wisdom::get().find(k, &v)) {
    char a[64], b[64];
    if (sscanf(v.c_str(), "%63s %63s", a, b) == 2) { BigChoice c = parse_big(a, b, n, dbl); if (!c.a.empty()) return c; }
  }
  auto plans = big_plans(n, dbl, measure ? 6 : 1);
  if (plans.empty()) return {};
  BigChoice best = plans[0];
  const size_t bytes = size_t(n) * (dbl ? 16 : 8);
  if (!measure || bytes > (size_t(128) << 20)) return best;
  double t = 1e300;
  Memory in(bytes), out(bytes);
  for (const BigChoice& p : plans) {
    Blob b;
    BigOptions o;
    o.dbl = dbl; o.a = p.a; o.b = p.b; o.nt_tmp = o.nt_out = bytes >= (8 << 20);
    Big f(b, n, o);
    Memory tmp(f.tmp_bytes()), buf(f.buf_bytes() + 64);
    if (!in.p || !out.p || !tmp.p || !buf.p || !b.commit()) return best;
    f.resolve(b);
    const double x = fastest(4 * kBudget, [&] { f.run_a(0, f.tiles_a(), in.p, tmp.p, buf.p); f.run_b(0, f.tiles_b(), tmp.p, out.p, buf.p); });
    if (x < t * 0.99) { t = x; best = p; }
  }
  Wisdom::get().add(k, text(best.a) + " " + text(best.b));
  return best;
}

}  // namespace gw::fft
