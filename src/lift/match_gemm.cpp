// Matrix-matrix and matrix-vector products over several types and semirings, with any strides, batch axes, repeated passes and an elementwise function applied to
// the result.
#include <string.h>

#include "ghostwarp/dense.h"
#include "lift/kernels/product.h"
#include "lift/patterns.h"
#include "lift/program.h"

#include "base/cpu.h"

namespace gw::lift {
namespace {

struct Pair {  // c = c <op> f(a, b)
  E a, b;
  Semiring op;
  bool negated = false;
};
// A sum of two values inside a minimum or maximum.
std::optional<Pair> tropical(const Step& n) {
  if (n.loop || n.guard) return {};
  Semiring op;
  switch (n.op) {
    case StepOp::FMin: case StepOp::IMin: op = Semiring::MinPlus; break;
    case StepOp::FMax: case StepOp::IMax: op = Semiring::MaxPlus; break;
    case StepOp::FMinX: op = Semiring::MinPlusX; break;
    case StepOp::FMinC: op = Semiring::MinPlusC; break;
    case StepOp::FMaxX: op = Semiring::MaxPlusX; break;
    case StepOp::FMaxC: op = Semiring::MaxPlusC; break;
    default: return {};
  }
  const E x = n.x;
  if (x->k == Kind::Op && x->op == Op::FAdd) return Pair{x->a[0], x->a[1], op};
  if (x->k != Kind::Int || x->ty != Ty::I32) return {};
  E summand[2];
  size_t found = 0;
  for (const auto& [factors, c] : x->p.terms) {
    if (c % (int64_t(1) << 32) == 0) continue;  // the kernel adds modulo 2^32 and compares signed numbers, see signed_value()
    if (found == 2 || c != 1 || degree(factors) != 1) return {};
    summand[found] = symbol_info(factor(factors, 0)).e;
    if (!summand[found++]) return {};
  }
  if (found != 2) return {};
  return Pair{summand[0], summand[1], op};
}
std::optional<Pair> accumulated_pair(const Step& n) {
  if (const auto t = tropical(n)) return t;
  if (const auto m = product_of(n)) return Pair{m->a, m->b, m->fused ? Semiring::Fused : Semiring::Rounded, m->negated};
  return {};
}
// The load behind an operand, and how its values become values of the accumulator's type. Every conversion here is exact.
E loaded_operand(E e, Ty accumulator, Element& type) {
  if (accumulator == Ty::F64 && e->k == Kind::Op && e->op == Op::FCast && e->a[0]->ty == Ty::F32) e = e->a[0];
  if (e->k != Kind::Load) return nullptr;
  if (accumulator == Ty::F32 && e->ty == Ty::F32) return type = Element::F32, e;
  if (accumulator == Ty::F64 && e->ty == Ty::F32) return type = Element::F32, e;
  if (accumulator == Ty::F64 && e->ty == Ty::F64) return type = Element::F64, e;
  if (accumulator != Ty::I32) return nullptr;
  if (e->ty == Ty::I32) return type = Element::I32, e;
  const bool is_signed = e->aux == 2;  // the number that a narrow load stands for is otherwise its unsigned value
  if (e->ty == Ty::I8) return type = is_signed ? Element::I8 : Element::U8, e;
  if (e->ty == Ty::I16) return type = is_signed ? Element::I16 : Element::U16, e;
  return nullptr;
}

// Everything a launch needs. Pointers in `product` are offsets until run() adds the slots.
struct Gemm {
  Product product;
  int slot[3];                          // A, B, C
  int64_t offset[3];
  std::vector<Offsets> batch, passes;   // of A, B, C; of A, B
  int64_t batches, pass_count;
  uint32_t mxcsr;
  double ns_per_product;                // of one batch, all passes, on one core
  // Elementwise function of the finished accumulation, if there is one. It runs along the columns of C (or along its rows, if the product was transposed).
  std::shared_ptr<Program> epilogue;
  std::shared_ptr<std::vector<Program::Run>> runs;
  int result = 0;
  Points batch_points{std::vector<Axis>{}};
  bool transposed = false;
};

int64_t ceil_div(int64_t a, int64_t b) { return (a + b - 1) / b; }

// One piece of one product: some rows and some columns of C, through all passes.
struct Part {
  int64_t batch, row, rows, column, columns;
};
void run_part(const Gemm& g, const Pointers& p, const Part& part, char* workspace, uint32_t slot) {
  const auto run = isa() >= Isa::Avx512Base ? product_avx512 : product_baseline;
  Product q = g.product;
  const auto base = [&](int i) { return p(g.slot[i]) + g.offset[i] + g.batch[size_t(i)].at(part.batch); };
  char* const a = base(0);
  char* const b = base(1) + part.column * q.B.cs;
  char* const c = base(2) + part.column * q.C.cs;
  q.N = part.columns;
  q.C.p = c;
  if (g.epilogue) {  // accumulate in private memory
    q.C = {workspace + kProductWorkspace - part.row * q.N * 4, q.N * 4, 4, q.C.type};
  }
  for (int64_t pass = 0; pass < g.pass_count; pass++) {
    q.A.p = a + g.passes[0].at(pass);
    q.B.p = b + g.passes[1].at(pass);
    run(q, part.row, part.row + part.rows, workspace);
    q.keep = true;
  }
  if (!g.epilogue) return;
  Program::Run& elementwise = (*g.runs)[slot];
  int64_t outer[kMostAxes];
  g.batch_points.values(part.batch, outer + 1);
  for (int64_t i = part.row; i < part.row + part.rows; i++) {
    outer[0] = i;
    elementwise.bind(p, outer);
    for (int64_t j = 0; j < part.columns; j += kBlock) {
      const int n = int(std::min<int64_t>(kBlock, part.columns - j));
      const float* const input = reinterpret_cast<const float*>(q.C.p + i * q.C.rs + j * 4);
      elementwise.block(part.column + j, n, &input);
      const char* from = reinterpret_cast<const char*>(elementwise.reg(g.result));
      char* to = c + i * g.product.C.rs + j * g.product.C.cs;
      if (g.product.C.cs == 4) memmove(to, from, size_t(n) * 4);
      else
        for (int k = 0; k < n; k++) memcpy(to + k * g.product.C.cs, from + k * 4, 4);
    }
  }
}
rt::Fault run_own(const Gemm& g, const Pointers& p) {
  constexpr int64_t kColumns = 4096, kEpilogueRows = 84;  // per part: multiples of every vector length, and of the pieces below
  const int64_t rows = g.epilogue ? kEpilogueRows : kProductRows, M = g.product.M, N = g.product.N;
  const double total = g.ns_per_product * double(g.batches);
  int64_t row_parts = ceil_div(M, rows), column_parts = ceil_div(N, kColumns);
  // More parts for few big products. Splitting columns repeats the packing of A, splitting rows that of B: split the longer side.
  const int64_t wanted = total < rt::parallel_threshold_ns() ? 1 : 3 * int64_t(rt::num_slots());
  if (const int64_t have = g.batches * row_parts * column_parts; have < wanted) {
    const int64_t more = ceil_div(wanted, have);
    if (M >= N) row_parts = std::min(row_parts * more, ceil_div(M, 14));
    else column_parts = std::min(column_parts * more, ceil_div(N, 32));
  }
  const int64_t parts = g.batches * row_parts * column_parts, chunks = total < rt::parallel_threshold_ns() ? 1 : std::min<int64_t>(parts, 60000);
  const Workspace workspace(kProductWorkspace + (g.epilogue ? size_t(kEpilogueRows * kColumns * 4 + 64) : 0));
  if (!workspace.ok()) return out_of_memory();
  return parallel(chunks, g.mxcsr, [&](int64_t chunk, uint32_t slot) {
    for (int64_t i = parts * chunk / chunks; i < parts * (chunk + 1) / chunks; i++) {
      const int64_t in_batch = i % (row_parts * column_parts);
      const Piece r = piece(M, 14, row_parts, in_batch / column_parts), c = piece(N, 32, column_parts, in_batch % column_parts);
      if (r.begin < r.end && c.begin < c.end)
        run_part(g, p, {i / (row_parts * column_parts), r.begin, r.end - r.begin, c.begin, c.end - c.begin}, workspace.of(slot), slot);
    }
  });
}

// The tuned kernel of module dense, for single large float products. It has the same contract: bit-identical to the loop over k.
bool dense_works() {
  static const bool works = [] {
    float a = 3, b = 5, c = 7;
    dense::GemmDesc d;
    d.M = d.N = d.K = 1;
    d.accum = dense::Accum::INTO_C;
    d.A = dense::src(&a, 1, 1), d.B = dense::src(&b, 1, 1), d.C = dense::dst(&c, 1, 1);
    d.beta = 1;
    std::vector<char> memory(dense::gemm_workspace(d) + 64);
    void* aligned = reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(memory.data()) + 63) & ~uintptr_t(63));
    return dense::gemm(d, aligned, memory.size() - 64) == dense::Status::OK && c == 22;
  }();
  return works;
}
rt::Fault run_dense(const Gemm& g, const Pointers& p) {
  const Product& q = g.product;
  const auto base = [&](int i) { return p(g.slot[i]) + g.offset[i]; };
  if (!q.keep) {
    const int64_t chunks = chunks_for(double(q.M * q.N) * 0.1, q.M);
    const rt::Fault f = parallel(chunks, 0x1F80, [&](int64_t chunk, uint32_t) {
      const Piece r = piece(q.M, 1, chunks, chunk);
      for (int64_t i = r.begin; i < r.end; i++)
        for (int64_t j = 0; j < q.N; j++) memcpy(base(2) + i * q.C.rs + j * q.C.cs, &q.start.f32, 4);
    });
    if (f) return f;
  }
  for (int64_t pass = 0; pass < g.pass_count; pass++) {
    dense::GemmDesc d;
    d.M = q.M, d.N = q.N, d.K = q.K;
    d.accum = dense::Accum::INTO_C;
    d.rounding = q.op == Semiring::Fused ? dense::Rounding::FMA : dense::Rounding::MUL_ADD;
    d.A = dense::src(base(0) + g.passes[0].at(pass), q.A.rs / 4, q.A.cs / 4);
    if (q.negate) d.A.t[0].coef = -1;
    d.B = dense::src(base(1) + g.passes[1].at(pass), q.B.rs / 4, q.B.cs / 4);
    d.C = dense::dst(base(2), q.C.rs / 4, q.C.cs / 4);
    d.beta = 1;
    const size_t bytes = dense::gemm_workspace(d);
    static thread_local std::vector<char> memory;
    if (memory.size() < bytes + 64) memory.resize(bytes + 64);
    void* aligned = reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(memory.data()) + 63) & ~uintptr_t(63));
    switch (dense::gemm(d, aligned, bytes)) {
      case dense::Status::OK: break;
      case dense::Status::FAULT: return rt::fault_trap(GW_ERROR_ILLEGAL_ADDRESS);
      default:
        if (pass == 0) return run_own(g, p);
        return rt::fault_trap(GW_ERROR_UNKNOWN);
    }
  }
  return rt::kNoFault;
}

}  // namespace

bool match_gemm(std::vector<Store>& stores, const Terms& terms, Plan& plan) {
  if (stores.size() != 1 || stores[0].kind != Effect::Set || !stores[0].guards.empty()) return false;
  const Store& n = stores[0];
  const E value = sole(n.val);
  const std::vector<E> folds = folds_in(value);
  if (folds.size() != 1 || folds[0]->k != Kind::Fold) return false;
  const E sum = folds[0];
  const Nest nest = flatten(sum->steps);
  if (nest.body.size() != 1 || nest.loops.empty()) return false;
  const std::optional<Pair> pair = accumulated_pair(nest.body[0]);
  if (!pair) return false;

  Gemm g{};
  Product& q = g.product;
  const E loaded_a = loaded_operand(pair->a, sum->ty, q.A.type), loaded_b = loaded_operand(pair->b, sum->ty, q.B.type);
  if (!loaded_a || !loaded_b) return false;
  q.C.type = sum->ty == Ty::F64 ? Element::F64 : sum->ty == Ty::I32 ? Element::I32 : Element::F32;
  q.op = pair->op;
  q.negate = pair->negated;
  LoadRef A = load_ref(loaded_a), B = load_ref(loaded_b);
  const std::vector<int> outs = counters_of(n.dims);
  std::vector<int> all = outs;
  for (const auto& l : nest.loops) all.push_back(l.first);
  if (!linear(A.addr, all) || !linear(B.addr, all) || !linear(n.addr, outs)) return false;

  // Roles of the axes: k is the innermost loop, m moves only A, n moves only B, both make a batch. Outer loops repeat the product, in order.
  const int k = nest.loops.back().first;
  q.K = constant_value(nest.loops.back().second);
  std::vector<Axis> passes, batch, ms, ns;
  for (size_t i = 0; i + 1 < nest.loops.size(); i++) passes.push_back({nest.loops[i].first, constant_value(nest.loops[i].second)});
  if (!stride(A.addr, k) || !stride(B.addr, k)) return false;
  for (const Axis& d : n.dims) {
    const bool a = stride(A.addr, d.counter), b = stride(B.addr, d.counter);
    if (!a && !b) return false;
    (a && b ? batch : a ? ms : ns).push_back(d);
  }
  if (ms.empty() && ns.empty()) return false;
  const auto by_extent = [](const Axis& x, const Axis& y) { return x.extent > y.extent; };
  std::sort(ms.begin(), ms.end(), by_extent);
  std::sort(ns.begin(), ns.end(), by_extent);
  for (auto* side : {&ms, &ns})  // further axes of one side become batch axes
    for (size_t i = 1; i < side->size(); i++) batch.push_back((*side)[i]);
  Axis M = ms.empty() ? Axis{0, 1} : ms[0], N = ns.empty() ? Axis{0, 1} : ns[0];
  const auto stride_of = [](const Poly& p, const Axis& d) { return d.counter ? stride(p, d.counter) : 0; };

  // Vectors run along the columns: prefer contiguous ones, and more than a few. Products commute exactly, so the transposed product is as good.
  const int width = size_of(sum);
  const bool contiguous = stride_of(n.addr, N) == width, contiguous_rows = stride_of(n.addr, M) == width;
  if ((!contiguous && contiguous_rows && M.extent >= 8) || (N.extent < 16 && M.extent > N.extent)) {
    std::swap(M, N);
    std::swap(A, B);
    std::swap(q.A.type, q.B.type);
    g.transposed = true;
  }
  q.M = M.extent, q.N = N.extent;
  q.A.rs = stride_of(A.addr, M), q.A.cs = stride(A.addr, k);
  q.B.rs = stride(B.addr, k), q.B.cs = stride_of(B.addr, N);
  q.C.rs = stride_of(n.addr, M), q.C.cs = N.counter ? stride(n.addr, N.counter) : width;

  // Where the accumulation starts: a constant, or the previous content of the output cell.
  const bool direct = value == sum;
  const E init = sum->a[0], old = sole(init);
  q.keep = old->k == Kind::Load;
  if (q.keep) {
    const LoadRef c = load_ref(old);
    if (c.base != n.base || !(c.addr == n.addr) || c.ty != sum->ty) refuse("an accumulator that starts from another buffer");
    if (!direct) return false;
  } else if (init->k == Kind::FloatConst) {
    if (sum->ty == Ty::F64) q.start.f64 = init->c;
    else q.start.f32 = float(init->c);
  } else if (init->k == Kind::Int && init->p.is_constant()) {
    q.start.i32 = int32_t(uint32_t(uint64_t(init->p.constant_term())));
  } else {
    refuse("an accumulator that starts from a varying value");
  }
  if (direct && size_of(n.val) != width) return false;

  if (!direct) {  // scaling, bias, activation, ..
    if (width != 4 || bits_of(n.ty) != 32) return false;
    std::vector<int> outer{M.counter ? M.counter : new_symbol(SymbolKind::Free, "row", 0, 0)};
    for (const Axis& b : batch) outer.push_back(b.counter);
    g.epilogue = std::make_shared<Program>(N.counter, outer);
    g.epilogue->bind_input(sum, 0);
    g.result = g.epilogue->add(value);
    g.runs = Program::runs(g.epilogue);
  }
  g.slot[0] = A.slot, g.slot[1] = B.slot, g.slot[2] = n.slot;
  g.offset[0] = A.addr.constant_term(), g.offset[1] = B.addr.constant_term(), g.offset[2] = n.addr.constant_term();
  g.batch = {Offsets(A.addr, batch), Offsets(B.addr, batch), Offsets(n.addr, batch)};
  g.passes = {Offsets(A.addr, passes), Offsets(B.addr, passes)};
  g.batches = volume(batch), g.pass_count = volume(passes);
  g.batch_points = Points(batch);
  g.mxcsr = terms.mxcsr;

  // Speed of one core. Products with a vector are limited by memory.
  const bool vector = q.M == 1 || q.N == 1;
  const double ns_per_step = (vector ? 0.12 : isa() >= Isa::Avx512Base ? 0.016 : 0.04) * (width / 4) * (sum->ty == Ty::I32 ? 2 : 1);
  g.ns_per_product = double(g.pass_count) * double(q.M) * double(q.N) * (double(q.K) * ns_per_step + 0.5 + (g.epilogue ? g.epilogue->ns_per_element() : 0));

  static const char* const kSemiring[] = {"", "", "min-plus.", "max-plus.", "min-plus.", "min-plus.", "max-plus.", "max-plus."};
  const bool floats = terms.flushes() == false && q.C.type == Element::F32 && (q.op == Semiring::Fused || q.op == Semiring::Rounded);
  const bool use_dense = floats && !g.epilogue && !vector && g.batches == 1 && double(q.M) * double(q.N) * double(q.K) >= 1e6;
  plan.kind = std::string(kSemiring[int(q.op)]) + (vector ? "gemv" : "gemm");
  plan.detail = std::string(sum->ty == Ty::F64 ? "f64 " : sum->ty == Ty::I32 ? "i32 " : "f32 ") + std::to_string(q.M) + "x" + std::to_string(q.N) + "x" +
                std::to_string(q.K) + (g.batches > 1 ? ", batch of " + std::to_string(g.batches) : "") +
                (g.pass_count > 1 ? ", " + std::to_string(g.pass_count) + " passes" : "") + (q.keep ? ", accumulating" : "") +
                (g.epilogue ? ", elementwise function of the result" : "") + (q.op == Semiring::Fused && sum->ty != Ty::I32 ? ", fma" : "") +
                (g.transposed ? ", transposed" : "");
  plan.est_ns = shared_ns(g.ns_per_product * double(g.batches));
  plan.run = [g = std::move(g), use_dense](const Pointers& p) {
    return use_dense && !rt::in_region() && dense_works() ? run_dense(g, p) : run_own(g, p);
  };
  return true;
}

}  // namespace gw::lift
