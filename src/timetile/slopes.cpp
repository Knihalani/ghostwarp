#include "timetile/slopes.h"

#include <algorithm>
#include <cstdlib>

#include "planner/distance.h"

namespace gw::timetile {

using planner::DistanceBox;

Slopes slopes_of(std::span<const analysis::ConcreteFootprint* const> launches) {
  constexpr int64_t kVector = 16;            // threads: lags along x keep chunks aligned as they were
  Slopes s;
  const size_t n = launches.size();
  // Launches that share a footprint form a class; every pair of classes is related once.
  std::vector<const analysis::ConcreteFootprint*> classes;
  std::vector<size_t> class_of(n);
  for (size_t k = 0; k < n; k++) {
    class_of[k] = size_t(std::find(classes.begin(), classes.end(), launches[k]) - classes.begin());
    if (class_of[k] == classes.size()) classes.push_back(launches[k]);
  }
  const size_t c = classes.size();
  std::vector<DistanceBox> distance(c * c);  // [from * c + to]
  bool far[3] = {false, false, false};
  for (size_t from = 0; from < c; from++) {
    for (size_t to = 0; to < c; to++) {
      DistanceBox& d = distance[from * c + to] = planner::dependence_between(*classes[from], *classes[to]);
      if (d.status == DistanceBox::Unknown) {
        s.why = "distances between threads are unknown";
        return s;
      }
      if (d.status == DistanceBox::None) continue;
      for (int a = 0; a < 3; a++) far[a] |= std::max(std::abs(d.lo[a]), std::abs(d.hi[a])) > kMaxDistance;
    }
  }
  s.left.assign(n, Slopes::Offsets{});
  s.right = s.lag = s.left;
  constexpr size_t kNever = ~size_t(0);
  std::vector<size_t> latest(c, kNever);     // per class: its last launch so far. Offsets never decrease, so the earlier ones ask for less
  for (size_t j = 0; j < n; j++) {
    for (int a = 0; a < 3 && j > 0; a++) {
      int64_t left = s.left[j - 1][a], right = s.right[j - 1][a], lag = s.lag[j - 1][a];
      for (size_t from = 0; from < c && !far[a]; from++) {
        const DistanceBox& d = distance[from * c + class_of[j]];
        const size_t i = latest[from];
        if (i == kNever || d.status == DistanceBox::None) continue;
        left = std::max(left, s.left[i][a] + d.hi[a]);
        right = std::max(right, s.right[i][a] - d.lo[a]);
        lag = std::max(lag, s.lag[i][a] - d.lo[a]);
        s.reach[a] = std::max({s.reach[a], std::abs(d.lo[a]), std::abs(d.hi[a])});
      }
      s.left[j][a] = left;
      s.right[j][a] = right;
      s.lag[j][a] = a == 0 ? (lag + kVector - 1) / kVector * kVector : lag;
    }
    latest[class_of[j]] = j;
  }
  for (int a = 0; a < 3; a++) s.tileable[a] = !far[a];
  s.ok = true;
  return s;
}

}  // namespace gw::timetile
