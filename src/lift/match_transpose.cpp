// Copies between two layouts: b[i, j] = a[j, i], with batch axes.
#include <string.h>

#include "ghostwarp/prim.h"
#include "lift/patterns.h"

namespace gw::lift {
namespace {

// rows x cols elements: out[c * out_step + r] = in[r * in_step + c]. In tiles that fit the first-level cache and few enough pages.
template <class T>
void transpose_tile(const char* in, int64_t in_step, char* out, int64_t out_step, int64_t rows, int64_t cols) {
  constexpr int64_t kTile = 16;
  for (int64_t r0 = 0; r0 < rows; r0 += kTile)
    for (int64_t c0 = 0; c0 < cols; c0 += kTile) {
      const int64_t r1 = std::min(rows, r0 + kTile), c1 = std::min(cols, c0 + kTile);
      for (int64_t c = c0; c < c1; c++)
        for (int64_t r = r0; r < r1; r++) memcpy(out + c * out_step + r * int64_t(sizeof(T)), in + r * in_step + c * int64_t(sizeof(T)), sizeof(T));
    }
}
bool prim_works() {
  static const bool works = [] {
    const uint32_t in[4] = {1, 2, 3, 4};
    uint32_t out[4] = {};
    return prim::transpose<uint32_t>({}, in, 2, out, 2, 2, 2) == GW_OK && out[1] == 3 && out[2] == 2;
  }();
  return works;
}

}  // namespace

bool match_transpose(std::vector<Store>& stores, const Terms&, Plan& plan) {
  if (stores.size() != 1 || stores[0].kind != Effect::Set || !stores[0].guards.empty()) return false;
  const Store& n = stores[0];
  const E value = sole(n.val);
  if (value->k != Kind::Load || value->ty != n.ty || bits_of(n.ty) < 32) return false;
  const LoadRef from = load_ref(value);
  const std::vector<int> all = counters_of(n.dims);
  if (!linear(from.addr, all) || !linear(n.addr, all)) return false;
  const int64_t bytes = bits_of(n.ty) / 8;
  Axis X{}, Y{};                       // X: consecutive in the input, Y: consecutive in the output
  std::vector<Axis> batch;
  for (const Axis& d : n.dims) {
    const int64_t in = stride(from.addr, d.counter), out = stride(n.addr, d.counter);
    if (in == bytes && out == bytes) return false;  // a plain copy: nothing to gain
    if (in == bytes && !X.counter) X = d;
    else if (out == bytes && !Y.counter) Y = d;
    else batch.push_back(d);
  }
  if (!X.counter || !Y.counter) return false;
  const int64_t in_step = stride(from.addr, Y.counter), out_step = stride(n.addr, X.counter);
  if (in_step <= 0 || out_step <= 0 || in_step % bytes || out_step % bytes) return false;

  const Offsets in_batch(from.addr, batch), out_batch(n.addr, batch);
  const int64_t rows = Y.extent, cols = X.extent, batches = volume(batch);
  const double ns = double(rows * cols * batches) * double(bytes) * 0.2;
  plan.kind = "transpose";
  plan.detail = std::to_string(rows) + "x" + std::to_string(cols) + " of " + std::to_string(bytes) + " bytes" + (batches > 1 ? ", batch of " + std::to_string(batches) : "");
  plan.est_ns = shared_ns(ns);
  plan.run = [=, in_slot = from.slot, out_slot = n.slot, in_at = from.addr.constant_term(), out_at = n.addr.constant_term()](const Pointers& p) -> rt::Fault {
    const char* const in = p(in_slot) + in_at;
    char* const out = p(out_slot) + out_at;
    const auto prim = [&](int64_t b) {
      const size_t from_step = size_t(in_step / bytes), to_step = size_t(out_step / bytes);
      const char* x = in + in_batch.at(b);
      char* y = out + out_batch.at(b);
      return bytes == 4 ? prim::transpose<uint32_t>({}, reinterpret_cast<const uint32_t*>(x), from_step, reinterpret_cast<uint32_t*>(y), to_step, size_t(rows), size_t(cols))
                        : prim::transpose<uint64_t>({}, reinterpret_cast<const uint64_t*>(x), from_step, reinterpret_cast<uint64_t*>(y), to_step, size_t(rows), size_t(cols));
    };
    if (batches == 1 && !rt::in_region() && prim_works()) return rt::fault_trap(prim(0));
    // Strips of whole tiles: of the output's rows, so that no two slots share a cache line of it for long.
    const int64_t strips = (cols + 63) / 64, jobs = strips * batches, chunks = chunks_for(ns, jobs);
    return parallel(chunks, 0x1F80, [&](int64_t chunk, uint32_t) {
      for (int64_t j = jobs * chunk / chunks; j < jobs * (chunk + 1) / chunks; j++) {
        const int64_t b = j / strips, first = j % strips * 64, width = std::min<int64_t>(64, cols - first);
        const char* x = in + in_batch.at(b) + first * bytes;
        char* y = out + out_batch.at(b) + first * out_step;
        if (bytes == 4) transpose_tile<uint32_t>(x, in_step, y, out_step, rows, width);
        else transpose_tile<uint64_t>(x, in_step, y, out_step, rows, width);
      }
    });
  };
  return true;
}

}  // namespace gw::lift
