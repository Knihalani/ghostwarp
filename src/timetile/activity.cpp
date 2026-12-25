#include "timetile/activity.h"

#include <algorithm>
#include <cmath>

namespace gw::timetile {
namespace {

constexpr size_t kMaxRects = 256;            // more would cost more to find than they save

double cost(const Rect& r, double extra_x, double extra_y) { return (r.x1 - r.x0 + extra_x) * (r.y1 - r.y0 + extra_y); }

struct Run { int x0, x1; };
// Active windows of a row; gaps up to `gap` are filled, they are cheaper to compute than to go around.
std::vector<Run> runs_of(std::span<const uint8_t> row, double gap) {
  std::vector<Run> runs;
  for (int x = 0; x < int(row.size()); x++) {
    if (!row[size_t(x)]) continue;
    if (!runs.empty() && x - runs.back().x1 <= gap) runs.back().x1 = x + 1;
    else runs.push_back({x, x + 1});
  }
  return runs;
}

}  // namespace

std::vector<uint8_t> spread(const WindowGrid& g, std::span<const uint8_t> flags, uint8_t bit, int rx, int ry) {
  std::vector<uint8_t> across(g.size(), 0), all(g.size(), 0);
  const size_t w = size_t(g.across);
  for (int y = 0; y < g.down; y++) {
    for (int x = 0; x < g.across; x++) {
      if (!(flags[size_t(y) * w + size_t(x)] & bit)) continue;
      for (int i = std::max(0, x - rx); i <= std::min(g.across - 1, x + rx); i++) across[size_t(y) * w + size_t(i)] = 1;
    }
  }
  for (int y = 0; y < g.down; y++) {
    for (int k = std::max(0, y - ry); k <= std::min(g.down - 1, y + ry); k++) {
      for (size_t x = 0; x < w; x++) all[size_t(y) * w + x] |= across[size_t(k) * w + x];
    }
  }
  return all;
}

// One pass over the rows. The runs of a row extend a rectangle that ends just above them, or start a new one, whichever costs less.
std::vector<Rect> cover(const WindowGrid& g, std::span<const uint8_t> active, double extra_x, double extra_y) {
  const Rect whole{0, 0, g.across, g.down};
  const size_t count = size_t(std::count_if(active.begin(), active.end(), [](uint8_t a) { return a != 0; }));
  if (count == 0) return {};
  if (count >= g.size() * 9 / 10) return {whole};
  std::vector<Rect> rects;
  for (int y = 0; y < g.down; y++) {
    for (const Run& run : runs_of(active.subspan(size_t(y) * size_t(g.across), size_t(g.across)), extra_x)) {
      const Rect alone{run.x0, y, run.x1, y + 1};
      double best = cost(alone, extra_x, extra_y);
      size_t choice = rects.size();
      Rect chosen = alone;
      bool blocked = false;                  // the run touches a rectangle that already covers this row
      for (size_t i = 0; i < rects.size(); i++) {
        const Rect& r = rects[i];
        blocked |= r.overlaps(alone);
        if (r.x1 < run.x0 || r.x0 > run.x1 || y - r.y1 > extra_y) continue;
        const Rect grown{std::min(r.x0, run.x0), r.y0, std::max(r.x1, run.x1), std::max(r.y1, y + 1)};
        const double more = cost(grown, extra_x, extra_y) - cost(r, extra_x, extra_y);
        if (more >= best) continue;
        const bool free = std::none_of(rects.begin(), rects.end(), [&](const Rect& o) { return &o != &r && o.overlaps(grown); });
        if (!free) continue;
        best = more;
        choice = i;
        chosen = grown;
      }
      if (choice == rects.size() && blocked) return {whole};  // would need more than one pass; happens for shapes that fill most of the grid anyway
      if (choice == rects.size()) rects.push_back(chosen);
      else rects[choice] = chosen;
      if (rects.size() > kMaxRects) return {whole};
    }
  }
  double sum = 0;
  for (const Rect& r : rects) sum += cost(r, extra_x, extra_y);
  return sum > 0.95 * cost(whole, extra_x, extra_y) ? std::vector<Rect>{whole} : rects;
}

void share_out(std::vector<Rect>* rects, int workers, int min_rows, int max_rows, double extra_x, double extra_y) {
  double total = 0;
  for (const Rect& r : *rects) total += cost(r, extra_x, extra_y);
  // One rectangle: a band per worker, as every band costs extra. Several: pieces small enough to even out.
  const double piece = rects->size() == 1 ? total / workers : total / (3 * workers);
  std::vector<Rect> out;
  for (const Rect& r : *rects) {
    const int rows = r.y1 - r.y0, wanted = int(std::ceil(cost(r, extra_x, extra_y) / piece - 1e-6));
    const int bands = std::max(std::clamp(wanted, 1, std::max(1, rows / min_rows)), (rows + max_rows - 1) / max_rows);
    for (int k = 0; k < bands; k++) out.push_back({r.x0, r.y0 + int(int64_t(rows) * k / bands), r.x1, r.y0 + int(int64_t(rows) * (k + 1) / bands)});
  }
  std::stable_sort(out.begin(), out.end(), [&](const Rect& a, const Rect& b) { return cost(a, extra_x, extra_y) > cost(b, extra_x, extra_y); });
  *rects = std::move(out);
}

}  // namespace gw::timetile
