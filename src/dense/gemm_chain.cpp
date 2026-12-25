// gemm_chain.cpp - matrix products by ordinary fp32 or fp64 multiply-adds: the exact contract, and what serves the others where they have nothing better.
//
// Loops, outside in: column range (nc), rows of the shared partial sums (slab), steps (kc), tasks of one row block (mc) times a column part, blocks of
// mr x nr elements. Partial sums are carried from one step range to the next, so every element is one chain over k = 0 .. K-1, whatever the blocking is.
#include <cstring>

#include "dense/product.h"

namespace gw::dense {
namespace {

struct Blocking {
  int64_t mr, nr, kc, mc, nc, slab;
};

template <class T> constexpr Dtype kNative = sizeof(T) == 4 ? Dtype::F32 : Dtype::F64;    // the type sums have
template <class T> const ChainKernel& kernel_for(Arithmetic a) { return sizeof(T) == 4 ? chain_kernels().f32[a] : chain_kernels().f64[a]; }

// Where partial sums live between step ranges.
enum class Sums { None, InC, Apart };

template <class T> Sums place_of_sums(const Product& p, int64_t kc) {
  if (p.K <= kc) return Sums::None;
  const bool finished_in_c = p.out.natural() && p.out.type == kNative<T> && p.out.alpha == 1 && !p.out.epilogue && (p.out.beta == 0 || p.into_c);
  return finished_in_c ? Sums::InC : Sums::Apart;
}

template <class T> Blocking blocking(const Product& p, Arithmetic arithmetic) {
  const ChainKernel& kernel = kernel_for<T>(arithmetic);
  Blocking b{kernel.mr, kernel.nr, 0, 0, 0, 0};
  // A panel of B fills L1 (half of it for fp64), a block of A a sixth of L2: measured optima, scaled with the caches. kc is a multiple of the sum length, so
  // that kFmaSums starts its sums at the same steps on every machine.
  const int64_t in_l1 = int64_t(cpu().l1d) / (b.nr * int64_t(sizeof(T))) * 4 / int64_t(sizeof(T));
  b.kc = std::clamp<int64_t>(in_l1 / kSumLength, 1, 5) * kSumLength;
  b.mc = std::max(b.mr, int64_t(cpu().l2) / 6 / (b.kc * int64_t(sizeof(T))) / b.mr * b.mr);
  const bool apart = place_of_sums<T>(p, b.kc) == Sums::Apart;
  b.nc = round_up(apart ? 1024 : 4096, b.nr);
  b.slab = b.mc * (apart ? divide_up(4096, b.mc) : 8192);
  return b;
}

template <class T> struct Run {
  const Product& p;
  const Arithmetic arithmetic;
  const ChainKernel& kernel = kernel_for<T>(arithmetic);
  const Blocking b = blocking<T>(p, arithmetic);
  const Sums sums_place = place_of_sums<T>(p, b.kc);
  Operand b_lanes = p.B.transposed();                      // lanes: columns, steps: rows
  T* shared_b = nullptr;                                   // [panel][kc][nr], one (column range, step range) at a time
  T* sums = nullptr;                                       // [slab][sums_row] if Sums::Apart
  const int64_t sums_row = round_up(std::min(p.N, b.nc), b.nr);

  enum class Where { InPlace, OwnCopy, SharedCopy, Packed } a_where, b_where;

  // The region at work.
  int64_t j0, n, i0, m, k0, k;
  TaskGrid grid;
  int64_t copied_a[rt::kMaxSlots];                         // which block of A a slot holds in its scratch memory

  Run(const Product& product, Arithmetic a, void* workspace) : p(product), arithmetic(a) {
    Carver carver(workspace);
    carve(carver);
    std::fill_n(copied_a, std::size(copied_a), -1);
  }
  void carve(Carver& c) {
    if (!p.pB) shared_b = c.take<T>(sums_row * std::min(p.K, b.kc));
    if (sums_place == Sums::Apart) sums = c.take<T>(sums_row * std::min(p.M, b.slab));
  }

  static constexpr bool native(Dtype t) { return t == kNative<T>; }
  double nanoseconds(int64_t rows, int64_t columns, int64_t steps) const { return double(rows) * double(columns) * double(steps) / (double(b.nr) * 2 * 2.5); }

  void choose_places(uint32_t slots) {
    const int64_t size = sizeof(T);
    const bool small = p.K * std::max(p.M, p.N) * size <= int64_t(cpu().l1d) * 4 && p.K <= b.kc;
    a_where = p.pA ? Where::Packed : native(p.A.type) && p.A.plain() && (small || p.N <= 2 * b.nr) ? Where::InPlace : Where::OwnCopy;
    if (p.pB) b_where = Where::Packed;
    else if (native(p.B.type) && p.B.plain() && b_lanes.mat().rs == 1 && (small || p.M <= b.mr)) b_where = Where::InPlace;
    else b_where = p.M <= std::max<int64_t>(slots, 2) * b.mr ? Where::OwnCopy : Where::SharedCopy;
  }

  Status run() {
    const uint32_t slots = usable_slots();
    choose_places(slots);
    for (j0 = 0; j0 < p.N; j0 += n) {
      n = std::min(b.nc, p.N - j0);
      for (i0 = 0; i0 < p.M; i0 += m) {
        m = std::min(b.slab, p.M - i0);
        for (k0 = 0; k0 == 0 || k0 < p.K; k0 += b.kc) {     // once even if K == 0
          k = std::min(b.kc, p.K - k0);
          if (b_where == Where::SharedCopy) {
            const int64_t panels = divide_up(n, b.nr);
            if (!run_chunks(panels, double(n) * double(k) * 0.3, [](void* self, uint32_t begin, uint32_t end, uint32_t) { static_cast<Run*>(self)->copy_b(begin, end); }, this)) return Status::FAULT;
          }
          // With its own copy of a panel of B, a slot should use it for all rows.
          grid = TaskGrid(m, n, b.mr, b.nr, b.mc, slots, nanoseconds(m, n, k), b_where != Where::OwnCopy);
          if (!run_chunks(grid.count(), nanoseconds(m, n, k), [](void* self, uint32_t begin, uint32_t end, uint32_t slot) {
                for (uint32_t t = begin; t < end; t++) static_cast<Run*>(self)->task(t, slot);
              }, this)) return Status::FAULT;
        }
      }
    }
    return Status::OK;
  }

  void copy_b(uint32_t begin, uint32_t end) {
    for (int64_t panel = begin; panel < end; panel++) {
      const int64_t j = panel * b.nr;
      read_panel(b_lanes, j0 + j, std::min(b.nr, n - j), k0, k, int32_t(b.nr), shared_b + j * k);
    }
  }

  void task(uint32_t index, uint32_t slot) {
    const auto [i, rows, j, columns] = grid[index];
    T* const own_b = reinterpret_cast<T*>(round_up(int64_t(rt::worker_ctx(slot).scratch), 64));
    T* const own_a = own_b + (b.nr * b.kc + 64);

    ChainBlock c{};
    c.steps = k;
    const T* a = own_a;                                    // panels of mr rows, or the matrix itself
    int64_t a_panel = b.mr * k;                            // from one panel to the next
    c.a_row = 1;
    c.a_step = b.mr;
    if (a_where == Where::InPlace) {
      const Mat& mat = p.A.mat();
      a = static_cast<const T*>(element(mat, p.A.type, i0 + i, k0));
      a_panel = b.mr * mat.rs;
      c.a_row = mat.rs;
      c.a_step = mat.cs;
    } else if (a_where == Where::Packed) {
      a = static_cast<const T*>(p.pA->data) + (i0 + i) * p.K + k0 * b.mr;
      a_panel = b.mr * p.K;
    } else if (const int64_t id = (i0 + i) * p.K + k0; copied_a[slot] != id) {
      copied_a[slot] = -1;                                 // in case of a fault
      for (int64_t r = 0; r < rows; r += b.mr) read_panel(p.A, i0 + i + r, std::min(b.mr, rows - r), k0, k, int32_t(b.mr), own_a + r * k);
      copied_a[slot] = id;
    }

    for (int64_t jr = 0; jr < columns; jr += b.nr) {
      const int64_t nr = std::min(b.nr, columns - jr);
      const T* next = nullptr;
      c.b_step = b.nr;
      switch (b_where) {
        case Where::InPlace:
          c.b = element(p.B.mat(), p.B.type, k0, j0 + j + jr);
          c.b_step = p.B.mat().rs;
          break;
        case Where::OwnCopy:
          read_panel(b_lanes, j0 + j + jr, nr, k0, k, int32_t(b.nr), own_b);
          c.b = own_b;
          break;
        case Where::SharedCopy:
          c.b = shared_b + (j + jr) * k;
          next = shared_b + (j + jr + b.nr) * k;
          break;
        case Where::Packed:
          c.b = static_cast<const T*>(p.pB->data) + (j0 + j + jr) * p.K + k0 * b.nr;
          next = static_cast<const T*>(c.b) + b.nr * p.K;
          break;
      }
      const bool in_place = a_where == Where::InPlace || b_where == Where::InPlace;
      const int64_t next_piece = divide_up(k, 4) * 64 / int64_t(sizeof(T)), next_size = b.nr * k;
      for (int64_t ir = 0; ir < rows; ir += b.mr) {
        c.m = int32_t(std::min(b.mr, rows - ir));
        c.n = int32_t(nr);
        c.a = a + ir / b.mr * a_panel;
        const int64_t ahead = ir / b.mr * next_piece;
        c.next = next && jr + b.nr < columns && ahead < next_size ? next + ahead : nullptr;
        finish_block(c, in_place ? kernel.direct : kernel.packed, i0 + i + ir, j0 + j + jr);
      }
    }
  }

  // Sets the source of the old partial sums and the target of the new ones, and completes the block after the last step.
  void finish_block(ChainBlock& c, void (*compute)(const ChainBlock&), int64_t i, int64_t j) {
    const bool first = k0 == 0, last = k0 + k == p.K;
    alignas(64) T block[kBlockRow * kBlockRow];            // enough for mr x nr on every tier
    T* const kept = sums_place == Sums::Apart ? sums + (i - i0) * sums_row + (j - j0) : nullptr;
    const bool native_c = native(p.out.type) && p.out.natural();
    T* const in_c = native_c ? static_cast<T*>(element(p.out.mat(), p.out.type, i, j)) : nullptr;

    if (!first) {
      c.from = kept ? kept : in_c;
      c.from_row = kept ? sums_row : p.out.mat().rs;
    } else if (!p.into_c || p.out.beta == 0) {
      c.from = nullptr;
    } else if (native_c && p.out.beta == 1) {
      c.from = in_c;
      c.from_row = p.out.mat().rs;
    } else {
      p.out.start(block, i, j, c.m, c.n);
      c.from = block;
      c.from_row = kBlockRow;
    }

    const bool store_in_c = in_c && !p.out.epilogue && p.out.alpha == 1 && (p.out.beta == 0 || p.into_c);
    if (!last && kept) {
      c.to = kept;
      c.to_row = sums_row;
      compute(c);
    } else if (store_in_c) {
      c.to = in_c;
      c.to_row = p.out.mat().rs;
      compute(c);
    } else {
      c.to = block;
      c.to_row = kBlockRow;
      compute(c);
      p.out.deliver(block, i, j, c.m, c.n, p.into_c ? T(0) : T(p.out.beta), true);
    }
  }
};

template <class T> size_t workspace_bytes(const Product& p, Arithmetic a) {
  Run<T> run(p, a, nullptr);
  Carver sizes;
  run.carve(sizes);
  return sizes.used();
}

}  // namespace

size_t chain_workspace(const Product& p, Arithmetic a) { return p.A.type == Dtype::F64 ? workspace_bytes<double>(p, a) : workspace_bytes<float>(p, a); }

Status chain_product(const Product& p, Arithmetic a, void* workspace) {
  return p.A.type == Dtype::F64 ? Run<double>(p, a, workspace).run() : Run<float>(p, a, workspace).run();
}

void chain_block(const Product& p, int64_t i, int64_t j, int32_t m, int32_t n, int64_t k0, int64_t k, void* scratch, float* block) {
  const ChainKernel& kernel = chain_kernels().f32[kFmaSums];
  float* const a = static_cast<float*>(scratch);             // [k][mr]
  float* const b = a + 32 * k + 64;                          // [nr columns at a time][k][nr]
  const Operand b_lanes = p.B.transposed();
  for (int64_t jr = 0; jr < n; jr += kernel.nr) read_panel(b_lanes, j + jr, std::min<int64_t>(kernel.nr, n - jr), k0, k, kernel.nr, b + jr * k);
  ChainBlock c{};
  c.steps = k;
  c.to_row = kBlockRow;
  for (int64_t ir = 0; ir < m; ir += kernel.mr) {
    c.m = int32_t(std::min<int64_t>(kernel.mr, m - ir));
    read_panel(p.A, i + ir, c.m, k0, k, kernel.mr, a);
    for (int64_t jr = 0; jr < n; jr += kernel.nr) {
      c.n = int32_t(std::min<int64_t>(kernel.nr, n - jr));
      c.a = a;
      c.b = b + jr * k;
      c.to = block + ir * kBlockRow + jr;
      kernel.packed(c);
    }
  }
}

// ---- packed operands: panels of mr rows or nr columns over all K steps ----------------------------------------------------------

size_t chain_packed_bytes(bool is_a, int64_t rows, int64_t cols, Dtype type) {
  const bool f64 = type == Dtype::F64;
  const ChainKernel& kernel = f64 ? chain_kernels().f64[kFma] : chain_kernels().f32[kFma];
  const int64_t elements = is_a ? round_up(rows, kernel.mr) * cols : round_up(cols, kernel.nr) * rows;
  return size_t(elements) * (f64 ? 8 : 4) + 256;
}

Status chain_pack(PackedMatrix* out, const Operand& x) {
  struct Context { const PackedMatrix& to; Operand lanes; int64_t width, count, steps; };
  const bool f64 = x.type == Dtype::F64;
  const ChainKernel& kernel = f64 ? chain_kernels().f64[kFma] : chain_kernels().f32[kFma];
  Context c{*out, out->is_a ? x : x.transposed(), out->is_a ? kernel.mr : kernel.nr, out->is_a ? out->rows : out->cols, out->is_a ? out->cols : out->rows};
  const int64_t panels = divide_up(c.count, c.width);
  // Panels are independent; groups of them keep the chunk number within limits.
  struct Groups { const Context& c; int64_t panels, per_chunk; } g{c, panels, divide_up(std::max<int64_t>(panels, 1), kMaxChunks)};
  const bool ok = run_chunks(divide_up(panels, g.per_chunk), double(c.count) * double(c.steps) * 0.3, [](void* ctx, uint32_t begin, uint32_t end, uint32_t) {
    const Groups& g = *static_cast<const Groups*>(ctx);
    const Context& c = g.c;
    for (int64_t panel = begin * g.per_chunk; panel < std::min(end * g.per_chunk, g.panels); panel++) {
      const int64_t lane = panel * c.width, lanes = std::min(c.width, c.count - lane);
      if (c.lanes.type == Dtype::F64) read_panel(c.lanes, lane, lanes, 0, c.steps, int32_t(c.width), static_cast<double*>(c.to.data) + lane * c.steps);
      else read_panel(c.lanes, lane, lanes, 0, c.steps, int32_t(c.width), static_cast<float*>(c.to.data) + lane * c.steps);
    }
  }, &g);
  return ok ? Status::OK : Status::FAULT;
}

void deliver_block(const Output& out, float* block, int64_t i, int64_t j, int32_t m, int32_t n, bool first, bool last) {
  const bool plain = out.natural() && out.type == Dtype::F32 && out.alpha == 1 && !(out.epilogue && last) && (!first || out.beta == 0 || out.beta == 1);
  if (!plain) return out.deliver(block, i, j, m, n, first ? float(out.beta) : 1.0f, last);
  chain_kernels().sum_block({static_cast<float*>(element(out.mat(), Dtype::F32, i, j)), out.mat().rs, block, m, n, !first || out.beta != 0});
}

uint32_t amx_configuration() {
  static const uint32_t id = [] {
    alignas(64) uint8_t config[64] = {1};                       // palette 1
    for (int tile = 0; tile < 8; tile++) { config[16 + 2 * tile] = 64; config[48 + tile] = 16; }
    return rt::amx_register_config(config);
  }();
  return id;
}

const ChainKernels& chain_kernels() {
  return isa() >= Isa::Avx512Base ? kChainAvx512 : isa() == Isa::Avx2 ? kChainAvx2 : kChainGeneric;
}

}  // namespace gw::dense
