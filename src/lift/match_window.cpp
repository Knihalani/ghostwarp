// Sliding windows:  b[y, x] = f( op_{dy, dx} [w(dy, dx) *] a[row(y + dy), column(x + dx)] )
//
// Any address and guard is accepted in which every window counter occurs only together with one output coordinate, as d + l or d - l. The remaining functions row()
// and column() are tabulated with concrete numbers, so clamped, mirrored, wrapped and zero-padded borders need no special recognition. Without weights the cost per
// element does not depend on the size of the window along y and grows with its logarithm along x.
#include <string.h>

#include "base/cpu.h"
#include "lift/combine.h"
#include "lift/kernels/convolve.h"
#include "lift/program.h"

namespace gw::lift {
namespace {

constexpr int64_t kOutside = INT64_MIN;

// One output axis with the window counter that moves along it.
struct Slide {
  Axis out{0, 1};
  int loop = 0;                       // 0: none
  int64_t size = 1;
  bool flipped = false;               // the address contains out - loop
  int position = 0;                   // symbol for out + offset in the window: 0 <= position < positions()
  int64_t positions() const { return out.extent + size - 1; }
};

// The input as lines of 32-bit elements: line d, position x is a[row(d), column(x)], or the fill value outside of the image.
struct Image {
  int slot = 0;
  int bytes = 4;                      // per element; 1 and 2 are extended
  bool is_signed = false;
  std::vector<int64_t> row, column;   // byte offsets, or kOutside
  int64_t run_begin = 0, run_end = 0; // columns in this range are inside, and consecutive in memory
  uint32_t fill = 0;

  void find_run() {
    int64_t begin = 0;
    const int64_t n = int64_t(column.size());
    for (int64_t x = 1; x <= n; x++) {
      if (x < n && column[size_t(x)] != kOutside && column[size_t(x) - 1] != kOutside && column[size_t(x)] == column[size_t(x) - 1] + bytes) continue;
      if (column[size_t(begin)] != kOutside && x - begin > run_end - run_begin) run_begin = begin, run_end = x;
      begin = x;
    }
  }
  uint32_t element(const char* p) const {
    uint32_t v = 0;
    memcpy(&v, p, size_t(bytes));
    return is_signed && bytes < 4 ? uint32_t(int32_t(v << (32 - 8 * bytes)) >> (32 - 8 * bytes)) : v;
  }
  // Positions [begin, end) of line d: in memory if possible, else copied to `buffer`.
  const uint32_t* line(const Pointers& p, int64_t d, int64_t begin, int64_t end, uint32_t* buffer) const {
    const int64_t at = row[size_t(d)];
    if (at == kOutside) {
      std::fill_n(buffer, end - begin, fill);
      return buffer;
    }
    const char* const base = p(slot) + at;
    if (bytes == 4 && begin >= run_begin && end <= run_end) return reinterpret_cast<const uint32_t*>(base + column[size_t(begin)]);
    const int64_t a = std::clamp(run_begin, begin, end), b = std::clamp(run_end, a, end);
    const auto one = [&](int64_t x) {
      const int64_t c = column[size_t(x)];
      buffer[x - begin] = c == kOutside ? fill : element(base + c);
    };
    for (int64_t x = begin; x < a; x++) one(x);
    if (a < b) {
      const char* const from = base + column[size_t(a)];
      uint32_t* const to = buffer + (a - begin);
      if (bytes == 4) memcpy(to, from, size_t(b - a) * 4);
      else if (bytes == 1 && is_signed) for (int64_t i = 0; i < b - a; i++) to[i] = uint32_t(int32_t(reinterpret_cast<const int8_t*>(from)[i]));
      else if (bytes == 1) for (int64_t i = 0; i < b - a; i++) to[i] = reinterpret_cast<const uint8_t*>(from)[i];
      else for (int64_t i = 0; i < b - a; i++) to[i] = element(from + i * bytes);
    }
    for (int64_t x = b; x < end; x++) one(x);
    return buffer;
  }
};

struct Window {
  Image image;
  int64_t h = 1, w = 1, size_y = 1, size_x = 1;  // of the output, of the window
  // Without weights: an associative operator.
  StepOp op = StepOp::Add;
  uint32_t start = 0;
  // With weights: taps in the order of the kernel, as line and column inside the window.
  bool weighted = false, skip_outside = false;   // skip_outside: taps outside of the image do not count, else they see the fill value
  Accumulate mode = Accumulate::Fused;
  bool negate = false;
  struct Place { int32_t y, x, weight; };        // weight: index in the matrix that the program computes
  std::vector<Place> taps;
  std::shared_ptr<Program> weights;              // along x of the window; outer: y
  int weight_at = 0;
  // The result.
  std::shared_ptr<Program> finish;               // along x; outer: y
  std::shared_ptr<std::vector<Program::Run>> finish_runs;
  int finish_at = 0;
  int out_slot = 0;
  int64_t out_at = 0, out_y = 0, out_x = 4;      // bytes
  uint32_t mxcsr = 0;
};

// line[x] = op over line[x .. x + size), for x < n. Doubles the window step by step: line holds windows of size `unit`, sum windows of size `done` that start at x.
template <StepOp op>
void slide_along(uint32_t* line, int64_t n, int64_t size, uint32_t* sum) {
  int64_t done = 0;
  for (int64_t unit = 1;; unit *= 2) {
    if (size & unit) {
      if (!done) memcpy(sum, line, size_t(n) * 4);
      else
        for (int64_t x = 0; x < n; x++) sum[x] = combine<op>(sum[x], line[x + done]);
      done += unit;
    }
    if (done == size) break;
    const int64_t length = n + size - 2 * unit;  // windows of the next size that fit
    for (int64_t x = 0; x < length; x++) line[x] = combine<op>(line[x], line[x + unit]);
  }
}

void store_row(const Window& w, const Pointers& p, uint32_t slot, int64_t y, int64_t x0, int64_t n, const uint32_t* values) {
  char* const out = p(w.out_slot) + w.out_at + y * w.out_y + x0 * w.out_x;
  Program::Run* const finish = w.finish ? &(*w.finish_runs)[slot] : nullptr;
  if (finish) finish->bind(p, &y);
  for (int64_t x = 0; x < n; x += kBlock) {
    const int m = int(std::min<int64_t>(kBlock, n - x));
    const float* from = reinterpret_cast<const float*>(values + x);
    if (finish) {
      const float* const input = from;
      finish->block(x0 + x, m, &input);
      from = finish->reg(w.finish_at);
    }
    if (w.out_x == 4) memmove(out + x * 4, from, size_t(m) * 4);
    else
      for (int i = 0; i < m; i++) memcpy(out + (x + i) * w.out_x, from + i, 4);
  }
}
// Rows [y0, y1), columns [x0, x1) of the output, without weights. Every line is first accumulated along x. Along y, lines are cut into blocks of size_y: a window that
// starts at line i of a block is the end of that block from line i on, and the beginning of the next one up to line i - 1.
size_t box_memory(const Window& w, int64_t columns) { return size_t((2 * w.size_y + 4) * (columns + w.size_x + 16)) * 4; }
template <StepOp op>
void box(const Window& w, const Pointers& p, uint32_t slot, int64_t y0, int64_t y1, int64_t x0, int64_t x1, uint32_t* memory) {
  const int64_t n = x1 - x0, pitch = n + w.size_x + 15, S = w.size_y;
  uint32_t *const raw = memory, *const slid = raw + pitch, *const beginning = slid + pitch, *const result = beginning + pitch;
  uint32_t *block = result + pitch, *next = block + S * pitch;
  const auto line = [&](int64_t d, uint32_t* to) {  // to[x] = op over the window along x
    const uint32_t* const in = w.image.line(p, d, x0, x1 + w.size_x - 1, raw);
    if (in != raw) memcpy(raw, in, size_t(n + w.size_x - 1) * 4);
    slide_along<op>(raw, n, w.size_x, slid);
    memcpy(to, slid, size_t(n) * 4);
  };
  for (int64_t b = y0, ready = 0; b < y1; b += S, ready = S - 1, std::swap(block, next)) {
    for (int64_t i = ready; i < S; i++) line(b + i, block + i * pitch);
    for (int64_t i = S - 2; i >= 0; i--) {          // from now on line i holds the end of the block from i on
      uint32_t* const now = block + i * pitch;
      for (int64_t x = 0; x < n; x++) now[x] = combine<op>(now[x], now[x + pitch]);
    }
    const int64_t rows = std::min(S, y1 - b);
    for (int64_t i = 0; i < rows; i++) {
      const uint32_t* const end = block + i * pitch;
      if (i) {
        const uint32_t* const fresh = next + (i - 1) * pitch;
        line(b + S + i - 1, next + (i - 1) * pitch);
        if (i == 1) memcpy(beginning, fresh, size_t(n) * 4);
        else
          for (int64_t x = 0; x < n; x++) beginning[x] = combine<op>(beginning[x], fresh[x]);
        for (int64_t x = 0; x < n; x++) result[x] = combine<op>(w.start, combine<op>(end[x], beginning[x]));
      } else {
        for (int64_t x = 0; x < n; x++) result[x] = combine<op>(w.start, end[x]);
      }
      store_row(w, p, slot, b + i, x0, n, result);
    }
  }
}
size_t weighted_memory(const Window& w, int64_t columns) {
  return size_t((w.size_y + 1) * (columns + w.size_x + 16)) * 4 + w.taps.size() * sizeof(Tap) + size_t(w.size_y) * sizeof(void*);
}
void weighted(const Window& w, const Pointers& p, uint32_t slot, const uint32_t* weight, int64_t y0, int64_t y1, int64_t x0, int64_t x1, char* memory) {
  const auto run = isa() >= Isa::Avx512Base ? convolve_avx512 : convolve_baseline;
  Tap* const taps = reinterpret_cast<Tap*>(memory);
  const uint32_t** const lines = reinterpret_cast<const uint32_t**>(taps + w.taps.size());
  uint32_t* const buffers = reinterpret_cast<uint32_t*>(lines + w.size_y);
  const int64_t n = x1 - x0, pitch = n + w.size_x + 15;
  uint32_t* const result = buffers + w.size_y * pitch;
  const auto fetch = [&](int64_t d) { lines[d % w.size_y] = w.image.line(p, d, x0, x1 + w.size_x - 1, buffers + d % w.size_y * pitch); };
  for (int64_t d = y0; d < y0 + w.size_y - 1; d++) fetch(d);
  for (int64_t y = y0; y < y1; y++) {
    fetch(y + w.size_y - 1);
    int64_t count = 0;
    const auto add = [&](const Window::Place& t, int64_t x) {
      taps[count++] = {lines[(y + t.y) % w.size_y] + t.x + x, weight[t.weight]};
    };
    if (!w.skip_outside) {
      for (const Window::Place& t : w.taps) add(t, 0);
      run(w.mode, taps, count, w.start, result, n);
    } else {  // lines outside drop out for all columns; columns outside only occur near the ends
      const auto inside = [&](const Window::Place& t) { return w.image.row[size_t(y + t.y)] != kOutside; };
      const int64_t a = std::clamp(w.image.run_begin - x0, int64_t(0), n), b = std::clamp(w.image.run_end - (w.size_x - 1) - x0, a, n);
      for (const Window::Place& t : w.taps)
        if (inside(t)) add(t, a);
      run(w.mode, taps, count, w.start, result + a, b - a);
      for (int64_t x = 0; x < n; x++) {
        if (x == a) x = b;
        if (x == n) break;
        count = 0;
        for (const Window::Place& t : w.taps)
          if (inside(t) && w.image.column[size_t(x0 + x + t.x)] != kOutside) add(t, x);
        run(w.mode, taps, count, w.start, result + x, 1);
      }
    }
    store_row(w, p, slot, y, x0, n, result);
  }
}

rt::Fault run_window(const Window& w, const Pointers& p, double ns) {
  // Pieces of whole rows, or of one row if there are not enough. A piece repeats the work of size_y - 1 lines, so it should be a few windows high.
  constexpr int64_t kColumns = 4096;
  const int64_t rows = std::max<int64_t>(16, 4 * w.size_y), row_parts = (w.h + rows - 1) / rows, column_parts = (w.w + kColumns - 1) / kColumns;
  const int64_t parts = row_parts * column_parts, chunks = chunks_for(ns, parts);
  const size_t bytes = w.weighted ? weighted_memory(w, kColumns) : box_memory(w, kColumns);
  const Workspace workspace(bytes);
  if (!workspace.ok()) return out_of_memory();
  std::vector<uint32_t> weight;
  if (w.weighted) {
    weight.resize(size_t(w.size_y * w.size_x));
    Program::Run program(*w.weights);
    const rt::Fault f = parallel(1, w.mxcsr, [&](int64_t, uint32_t) {
      for (int64_t y = 0; y < w.size_y; y++) {
        program.bind(p, &y);
        for (int64_t x = 0; x < w.size_x; x += kBlock) {
          const int n = int(std::min<int64_t>(kBlock, w.size_x - x));
          program.block(x, n);
          memcpy(&weight[size_t(y * w.size_x + x)], program.reg(w.weight_at), size_t(n) * 4);
        }
      }
    });
    if (f) return f;
    if (w.negate)
      for (uint32_t& x : weight) x = w.mode == Accumulate::Integer ? 0 - x : x ^ 0x80000000u;
  }
  return parallel(chunks, w.mxcsr, [&](int64_t chunk, uint32_t slot) {
    for (int64_t i = parts * chunk / chunks; i < parts * (chunk + 1) / chunks; i++) {
      const Piece y = piece(w.h, 1, row_parts, i / column_parts), x = piece(w.w, 16, column_parts, i % column_parts);
      if (w.weighted) weighted(w, p, slot, weight.data(), y.begin, y.end, x.begin, x.end, workspace.of(slot));
      else with_op(w.op, [&]<StepOp Op>() { box<Op>(w, p, slot, y.begin, y.end, x.begin, x.end, workspace.of<uint32_t>(slot)); });
    }
  });
}

// ---- reading the kernel --------------------------------------------------------------------------------------------------------------------------

bool is_constant(E e) { return e->k == Kind::FloatConst || (e->k == Kind::Int && e->p.is_constant()); }
uint32_t constant_bits(E e) { return e->k == Kind::FloatConst ? std::bit_cast<uint32_t>(float(e->c)) : uint32_t(uint64_t(e->p.constant_term())); }

// What one round accumulates: an element of the image, perhaps weighted, perhaps only under a condition.
struct Summand {
  StepOp op = StepOp::Add;
  E image = nullptr, weight = nullptr, inside = nullptr;
  bool has_fill = false, fused = false, negated = false, changes_zero = false;
  uint32_t fill = 0;
};
// inside ? a[..] : constant
void strip_fill(E& e, Summand& s) {
  if (e->k != Kind::Select || s.inside) return;
  for (size_t side = 1; side < 3; side++) {
    const E image = sole(e->a[side]), other = e->a[3 - side];
    if (image->k != Kind::Load || !is_constant(other)) continue;
    s.inside = side == 1 ? e->a[0] : make_not(e->a[0]);
    s.has_fill = true;
    s.fill = constant_bits(other);
    e = image;
    return;
  }
}
bool read_summand(const Step& body, const std::vector<int>& outs, Summand& s) {
  const auto moves = [&](E e) { return std::any_of(outs.begin(), outs.end(), [&](int d) { return depends_on(e, d); }); };
  s.inside = body.guard;
  E x = body.y ? nullptr : sole(body.x);
  s.op = body.op;
  if (body.op == StepOp::FMinX) s.op = StepOp::FMin, s.changes_zero = true;
  if (body.op == StepOp::FMaxX) s.op = StepOp::FMax, s.changes_zero = true;
  if (x && is_associative(s.op)) {
    strip_fill(x, s);
    if (x->k == Kind::Load) return s.image = x, moves(x);
  }
  Step plain = body;
  plain.guard = nullptr;
  const auto product = product_of(plain);
  if (!product) return false;
  E a = product->a, b = product->b;
  strip_fill(a, s);
  if (a->k != Kind::Load || !moves(a)) {
    std::swap(a, b);
    strip_fill(a, s);
  }
  if (a->k != Kind::Load || !moves(a) || moves(b)) return false;
  s.image = a, s.weight = b, s.fused = product->fused, s.negated = product->negated;
  return true;
}
// Pairs a window counter with an output axis, so that address and conditions depend on their sum or difference only.
bool pair_counter(int counter, int64_t size, std::vector<Slide>& slides, Poly& address, std::vector<E>& conditions) {
  for (Slide& s : slides)
    for (const bool flipped : {false, true}) {
      if (s.loop) continue;
      const int position = new_symbol(SymbolKind::Free, "w" + std::to_string(counter), 0, s.out.extent + size - 2);
      Substitution t;
      t.symbols[s.out.counter] = flipped ? symbol(position) - constant(size - 1) + symbol(counter) : symbol(position) - symbol(counter);
      const Poly a = substitute(address, t);
      std::vector<E> g;
      for (E c : conditions) g.push_back(substitute(c, t));
      if (uses(a, counter) || !uses(a, position) || std::any_of(g.begin(), g.end(), [&](E c) { return depends_on(c, counter); })) continue;
      address = a, conditions = g;
      s.loop = counter, s.size = size, s.flipped = flipped, s.position = position;
      return true;
    }
  return false;
}
// The byte offsets p for all positions of an axis, kOutside where a condition fails.
std::vector<int64_t> tabulate(const Slide& s, const Poly& p, const std::vector<E>& conditions, int bytes) {
  const int64_t n = s.positions(), edge = s.size + 64;
  std::vector<int64_t> table(static_cast<size_t>(n));
  int64_t begin = n, end = n;        // far from the borders the function is x + constant, which one symbolic evaluation shows
  if (s.position && n > 4 * edge) {
    const int t = new_symbol(SymbolKind::Free, "t", 0, n - 2 * edge - 1);
    Substitution interior;
    interior.symbols[s.position] = symbol(t) + constant(edge);
    const Poly inner = substitute(p, interior);
    if (linear(inner, {t}) && std::all_of(conditions.begin(), conditions.end(), [&](E c) { return substitute(c, interior)->k == Kind::True; })) {
      begin = edge, end = n - edge;
      const int64_t step = stride(inner, t);
      for (int64_t x = begin; x < end; x++) table[size_t(x)] = inner.constant_term() + step * (x - edge);
    }
  }
  IntEval eval;
  for (int64_t x = 0; x < n; x++) {
    if (x == begin) x = end;
    if (x >= n) break;
    if (s.position) eval.env[s.position] = x;
    const bool inside = std::all_of(conditions.begin(), conditions.end(), [&](E c) { return eval.truth(c); });
    table[size_t(x)] = inside ? eval.of(p) : kOutside;
  }
  for (const int64_t at : table)
    if (at != kOutside && at % bytes) refuse("a misaligned index near a border");
  return table;
}

}  // namespace

bool match_window(std::vector<Store>& stores, const Terms& terms, Plan& plan) {
  if (stores.size() != 1 || stores[0].kind != Effect::Set || !stores[0].guards.empty() || bits_of(stores[0].ty) != 32) return false;
  const Store& n = stores[0];
  if (n.dims.empty() || n.dims.size() > 2 || !linear(n.addr, counters_of(n.dims))) return false;
  const E value = sole(n.val);
  const std::vector<E> folds = folds_in(value);
  if (folds.size() != 1 || folds[0]->k != Kind::Fold) return false;
  const E sum = folds[0];
  const bool is_real = sum->ty == Ty::F32;
  if ((!is_real && sum->ty != Ty::I32) || !is_constant(sum->a[0])) return false;
  const Nest nest = flatten(sum->steps);
  if (nest.body.size() != 1 || nest.body[0].loop || nest.loops.empty() || nest.loops.size() > 2) return false;
  Summand s;
  if (!read_summand(nest.body[0], counters_of(n.dims), s)) return false;
  if (is_real ? s.image->ty != Ty::F32 : is_float(s.image->ty) || bits_of(s.image->ty) > 32) return false;
  const int bytes = size_of(s.image);
  LoadRef image = load_ref(s.image);

  // ---- geometry
  std::vector<Slide> slides;
  for (const Axis& d : n.dims) slides.push_back({d});
  std::vector<E> conditions;
  if (s.inside) conjuncts(s.inside, conditions);
  for (const auto& [counter, rounds] : nest.loops) {
    const int64_t size = constant_value(rounds);
    if (size < 1 || size > 100000 || !pair_counter(counter, size, slides, image.addr, conditions)) return false;
  }
  for (Slide& x : slides)
    if (!x.loop) x.position = x.out.counter;
  if (slides.size() == 1) slides.push_back({});
  if (stride(n.addr, slides[0].out.counter) != 4 && slides[1].out.counter && stride(n.addr, slides[1].out.counter) == 4) std::swap(slides[0], slides[1]);
  const Slide X = slides[0], Y = slides[1];
  if (X.size * Y.size < 2) return false;

  Window w;
  w.h = Y.out.extent, w.w = X.out.extent, w.size_y = Y.size, w.size_x = X.size;
  Poly row, column;
  for (const auto& t : image.addr.terms) {
    Poly one;
    one.terms.push_back(t);
    const bool by_x = uses(one, X.position), by_y = Y.position && uses(one, Y.position);
    if (by_x && by_y) return false;
    Poly& part = by_x ? column : row;
    part = part + one;
  }
  std::vector<E> row_conditions, column_conditions;
  for (E c : conditions) {
    const bool by_x = depends_on(c, X.position), by_y = Y.position && depends_on(c, Y.position);
    if (by_x && by_y) refuse("a border condition that mixes the two axes");
    (by_x ? column_conditions : row_conditions).push_back(c);
  }
  w.image.slot = image.slot, w.image.bytes = bytes, w.image.is_signed = s.image->aux == 2;
  w.image.row = tabulate(Y, row, row_conditions, bytes);
  w.image.column = tabulate(X, column, column_conditions, bytes);
  w.image.find_run();

  // ---- arithmetic
  w.start = constant_bits(sum->a[0]);
  w.op = s.op;
  w.weighted = s.weight != nullptr;
  w.mxcsr = terms.mxcsr;
  if (s.has_fill) w.image.fill = s.fill;
  else if (!w.weighted) w.image.fill = neutral(s.op);
  else w.skip_outside = !conditions.empty();
  if (!w.weighted) {
    if (s.op == StepOp::Add && !terms.allow(GW_CONTRACT_ALGEBRAIC)) refuse("a box filter; moving sums need GW_CONTRACT_ALGEBRAIC");
    if (s.changes_zero && !terms.allow(GW_CONTRACT_ALGEBRAIC)) refuse("a window minimum or maximum whose zeros may change sign; needs GW_CONTRACT_ALGEBRAIC");
    if (s.changes_zero && std::isnan(std::bit_cast<float>(w.start))) return false;
    if (s.op == StepOp::Add || s.changes_zero) plan.used_contract |= GW_CONTRACT_ALGEBRAIC;
  } else {
    w.mode = !is_real ? Accumulate::Integer : s.fused ? Accumulate::Fused : Accumulate::Rounded;
    w.negate = s.negated;
    if (bits_of(s.weight->ty) != 32 && (is_real || s.weight->k != Kind::Load)) return false;
    std::vector<int> outer{Y.loop ? Y.loop : new_symbol(SymbolKind::Free, "one", 0, 0)};
    w.weights = std::make_shared<Program>(X.loop ? X.loop : new_symbol(SymbolKind::Free, "one", 0, 0), outer);
    w.weight_at = w.weights->add(s.weight);
    const auto place = [&](int64_t y, int64_t x) {
      w.taps.push_back({int32_t(Y.flipped ? Y.size - 1 - y : y), int32_t(X.flipped ? X.size - 1 - x : x), int32_t(y * X.size + x)});
    };
    if (X.size * Y.size > 65536) refuse("a very large weighted window");
    if (nest.loops[0].first == X.loop && nest.loops.size() == 2)
      for (int64_t x = 0; x < X.size; x++)
        for (int64_t y = 0; y < Y.size; y++) place(y, x);
    else
      for (int64_t y = 0; y < Y.size; y++)
        for (int64_t x = 0; x < X.size; x++) place(y, x);
  }
  if (value != sum) {
    std::vector<int> outer{Y.out.counter ? Y.out.counter : new_symbol(SymbolKind::Free, "one", 0, 0)};
    w.finish = std::make_shared<Program>(X.out.counter, outer);
    w.finish->bind_input(sum, 0);
    w.finish_at = w.finish->add(value);
    w.finish_runs = Program::runs(w.finish);
  }
  w.out_slot = n.slot, w.out_at = n.addr.constant_term();
  w.out_x = stride(n.addr, X.out.counter), w.out_y = Y.out.counter ? stride(n.addr, Y.out.counter) : 0;

  const double per_element = w.weighted ? double(X.size * Y.size) * 0.02 + 0.5 : 2.5;
  const double ns = double(w.h * w.w) * per_element;
  plan.kind = w.weighted ? "convolution" : s.op == StepOp::Add || s.op == StepOp::IAdd ? "box" : std::string("window.") + step_name(s.op);
  plan.detail = std::to_string(w.h) + "x" + std::to_string(w.w) + ", window " + std::to_string(Y.size) + "x" + std::to_string(X.size) +
                (bytes < 4 ? ", " + std::to_string(8 * bytes) + "-bit input" : "") + (conditions.empty() ? "" : ", conditions at the border") +
                (w.finish ? ", elementwise function of the result" : "");
  plan.est_ns = shared_ns(ns);
  plan.run = [w = std::move(w), ns](const Pointers& p) { return run_window(w, p, ns); };
  return true;
}

}  // namespace gw::lift
