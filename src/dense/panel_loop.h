// panel_loop.h - the loops around kernels that return the sum of one range of steps for a block of 32 x 32 elements.
//
// For each column range (nc) and step range (kc): one region packs B into shared panels of 32 columns; the next one has tasks that pack a block of rows of A
// (mc) into the slot's scratch memory and combine it with a part of the columns. Blocks reach C as they are finished; C holds the partial sums, or, where it
// cannot (16-bit elements), memory of the workspace does.
#pragma once
#include <cstdint>

#include "dense/product.h"

namespace gw::dense {

constexpr int64_t kLanes = 32;

// What an engine is told about the block that follows, for prefetching.
struct Ahead {
  const char* b = nullptr; int64_t b_lines = 0;
  const char* c = nullptr; int64_t c_row = 0;            // bytes per row; c == nullptr: unknown
};

// An Engine has:
//   using Element                             int32_t or float: the elements of a block
//   using Note                                what packing a panel finds out about it, trivially copyable
//   const Product& p;  int64_t kc, mc, nc;    extents of the blocks, multiples of its group of steps and of kLanes
//   int64_t panel_bytes(k)                    of k steps of a panel, linear in whole groups
//   void enter()                              on every slot, before it computes
//   Note pack_a(i, lanes, k0, k, dst), pack_b(j, lanes, k0, k, dst)
//   void block(a, note_a, b, note_b, k0, k, i, j, m, n, ahead, scratch, out)
//   void deliver(out, i, j, m, n, first, last)
//   static constexpr size_t kBlockScratch     bytes that block() needs
//   bool sums_apart                           partial sums cannot live in C
//   const char* packed_a, *packed_b; const Note *notes_a, *notes_b      operands packed before, or null: [panel][all steps], [panel][step range]
template <class Engine> class PanelLoop {
 public:
  using Element = typename Engine::Element;
  using Note = typename Engine::Note;

  PanelLoop(Engine& engine, void* workspace) : e_(engine), p_(engine.p) {
    std::fill_n(copied_a_, std::size(copied_a_), -1);
    Carver carver(workspace);
    carve(carver);
  }
  size_t workspace_bytes() {
    Carver sizes;
    carve(sizes);
    return sizes.used();
  }

  // Bytes of scratch memory besides the block of A.
  static constexpr size_t scratch_overhead(int64_t mc) { return Engine::kBlockScratch + size_t(mc / kLanes) * sizeof(Note) + 512; }

  Status run() {
    const uint32_t slots = usable_slots();
    const int64_t slab = e_.sums_apart ? sum_rows() : e_.mc * 4096;
    for (j0_ = 0; j0_ < p_.N; j0_ += n_) {
      n_ = std::min(e_.nc, p_.N - j0_);
      for (i0_ = 0; i0_ < p_.M; i0_ += m_) {
        m_ = std::min(slab, p_.M - i0_);
        for (k0_ = 0; k0_ < p_.K; k0_ += k_) {
          k_ = std::min(e_.kc, p_.K - k0_);
          if (!e_.packed_b && !run_chunks(divide_up(n_, kLanes), double(n_) * double(k_) * 0.4, [](void* self, uint32_t begin, uint32_t end, uint32_t) {
                static_cast<PanelLoop*>(self)->pack_b(begin, end);
              }, this)) return Status::FAULT;
          const double ns = e_.nanoseconds(m_, n_, k_);
          grid_ = TaskGrid(m_, n_, kLanes, kLanes, e_.mc, slots, ns);
          if (!run_chunks(grid_.count(), ns, [](void* self, uint32_t begin, uint32_t end, uint32_t slot) {
                auto& loop = *static_cast<PanelLoop*>(self);
                loop.e_.enter();
                for (uint32_t t = begin; t < end; t++) loop.task(t, slot);
              }, this)) return Status::FAULT;
        }
      }
    }
    return Status::OK;
  }

 private:
  int64_t sum_rows() const { return round_up(4096, e_.mc); }
  int64_t sums_row() const { return round_up(std::min(p_.N, e_.nc), kLanes); }
  void carve(Carver& c) {
    const int64_t panels = divide_up(std::min(p_.N, e_.nc), kLanes);
    if (!e_.packed_b) {
      shared_b_ = c.take<char>(panels * e_.panel_bytes(std::min(e_.kc, p_.K)));
      notes_b_ = c.take<Note>(panels);
    }
    if (e_.sums_apart) sums_ = c.take<Element>(sums_row() * std::min(p_.M, sum_rows()));
  }

  void pack_b(uint32_t begin, uint32_t end) {
    for (int64_t panel = begin; panel < end; panel++) {
      const int64_t j = panel * kLanes;
      notes_b_[panel] = e_.pack_b(j0_ + j, std::min(kLanes, n_ - j), k0_, k_, shared_b_ + panel * e_.panel_bytes(k_));
    }
  }

  void task(uint32_t index, uint32_t slot) {
    const auto [i, rows, j, columns] = grid_[index];
    char* const scratch = reinterpret_cast<char*>(round_up(int64_t(rt::worker_ctx(slot).scratch), 64));
    Note* const own_notes = reinterpret_cast<Note*>(scratch + round_up(Engine::kBlockScratch, 64));
    char* const own_a = scratch + round_up(int64_t(Engine::kBlockScratch) + round_up(e_.mc, kLanes) / kLanes * int64_t(sizeof(Note)), 64);

    const int64_t panel = e_.panel_bytes(k_);
    const char* a = own_a;
    int64_t a_stride = panel;
    if (e_.packed_a) {
      a_stride = e_.panel_bytes(p_.K);
      a = e_.packed_a + (i0_ + i) / kLanes * a_stride + e_.panel_bytes(k0_);
    } else if (const int64_t id = (i0_ + i) * p_.K + k0_; copied_a_[slot] != id) {
      copied_a_[slot] = -1;                                     // in case of a fault
      for (int64_t r = 0; r < rows; r += kLanes) own_notes[r / kLanes] = e_.pack_a(i0_ + i + r, std::min(kLanes, rows - r), k0_, k_, own_a + r / kLanes * panel);
      copied_a_[slot] = id;
    }
    const int64_t ranges = divide_up(p_.K, e_.kc), range = k0_ / e_.kc;

    alignas(64) Element block[kLanes * kLanes];
    const int64_t row_panels = divide_up(rows, kLanes), lines = panel / 64, piece = divide_up(lines, row_panels);
    for (int64_t jr = 0; jr < columns; jr += kLanes) {
      const int64_t b_panel = (j + jr) / kLanes, b_stride = e_.packed_b ? e_.panel_bytes(p_.K) : panel;
      const char* const b = e_.packed_b ? e_.packed_b + (j0_ / kLanes + b_panel) * b_stride + e_.panel_bytes(k0_) : shared_b_ + b_panel * b_stride;
      const Note& note_b = e_.packed_b ? e_.notes_b[(j0_ / kLanes + b_panel) * ranges + range] : notes_b_[b_panel];
      const int32_t n = int32_t(std::min(kLanes, columns - jr));
      for (int64_t q = 0; q < row_panels; q++) {
        const int64_t row = i0_ + i + q * kLanes, column = j0_ + j + jr;
        const int32_t m = int32_t(std::min(kLanes, rows - q * kLanes));
        Ahead ahead;
        if (jr + kLanes < columns && q * piece < lines) {
          ahead.b = b + b_stride + q * piece * 64;
          ahead.b_lines = std::min(piece, lines - q * piece);
        }
        const int64_t next_row = q + 1 < row_panels ? row + kLanes : i0_ + i, next_column = q + 1 < row_panels ? column : column + kLanes;
        if (const MatW& c = p_.out.mat(); c.p && c.cs == 1 && !e_.sums_apart && next_row + kLanes <= p_.M && next_column + kLanes <= j0_ + j + columns) {
          ahead.c = static_cast<const char*>(element(c, p_.out.type, next_row, next_column));
          ahead.c_row = c.rs * int64_t(size_of(p_.out.type));
        }
        const Note& note_a = e_.packed_a ? e_.notes_a[(i0_ + i + q * kLanes) / kLanes * ranges + range] : own_notes[q];
        e_.block(a + q * a_stride, note_a, b, note_b, k0_, k_, row, column, m, n, ahead, scratch, block);
        deliver(block, row, column, m, n);
      }
    }
  }

  void deliver(Element* block, int64_t i, int64_t j, int32_t m, int32_t n) {
    const bool first = k0_ == 0, last = k0_ + k_ == p_.K;
    if (!e_.sums_apart) return e_.deliver(block, i, j, m, n, first, last);
    Element* const sum = sums_ + (i - i0_) * sums_row() + (j - j0_);
    for (int32_t r = 0; r < m; r++) {
      for (int32_t c = 0; c < n; c++) {
        Element& total = sum[r * sums_row() + c];
        total = first ? block[r * kBlockRow + c] : total + block[r * kBlockRow + c];
        if (last) block[r * kBlockRow + c] = total;
      }
    }
    if (last) e_.deliver(block, i, j, m, n, true, true);
  }

  Engine& e_;
  const Product& p_;
  char* shared_b_ = nullptr;                                    // [panel][panel_bytes(k)] of one column range and step range
  Note* notes_b_ = nullptr;
  Element* sums_ = nullptr;                                     // [sum_rows][sums_row] if e_.sums_apart
  int64_t j0_ = 0, n_ = 0, i0_ = 0, m_ = 0, k0_ = 0, k_ = 0;    // the region at work
  TaskGrid grid_;
  int64_t copied_a_[rt::kMaxSlots];                             // which block of A a slot holds in its scratch memory
};

}  // namespace gw::dense
