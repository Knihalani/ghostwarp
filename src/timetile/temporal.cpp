// Compiled for AVX-512: see src/base/cpu.h for what may not be included or defined here.
#include "timetile/temporal.h"

#include <immintrin.h>
#include <string.h>

namespace gw::timetile {
namespace {

constexpr int kFloatsPerLine = 16;
constexpr int kInputStride = 128;                     // floats: a copy of an entering row
constexpr int kDelay = 3;                             // rows that finished cells wait before they are written: by then the 4-byte stores that made them have left
                                                      // the store buffer, and reading them 64 bytes at a time does not stall
constexpr int kFinishedSlots = 4, kFinishedStride = 128;
constexpr int kPrefetchRows = 12;

int smaller(int a, int b) { return a < b ? a : b; }
int larger(int a, int b) { return a > b ? a : b; }
int modulo(int a, int m) {
  a %= m;
  return a < 0 ? a + m : a;
}
// The rings of a tile stay inside the L1. Multiples of a cache line of cells.
int tile_width(int radius, int sources) {
  static_assert(kMaxRadius == 2 && kMaxSources == 2);
  static constexpr int kWidth[kMaxRadius][kMaxSources + 1] = {{64, 48, 32}, {32, 16, 16}};
  return kWidth[radius - 1][sources];
}
int widest_tile(int radius, int sources) { return tile_width(radius, sources) + 4 * radius; }
// Vectors per ring row. A little more than a multiple of 4 KB / 64, so that a store never looks like the next load to the memory unit.
int ring_stride(int radius, int sources) { return tile_width(radius, sources) + 8 * radius; }
constexpr int kRingGap = 5;                           // vectors between rings, for the same reason
int even_rows(int radius) { return 2 * radius + 2; }  // also of the rings of the source arrays
int odd_rows(int radius) { return 2 * radius + 1; }
size_t ring_bytes(int radius, int sources) {
  const int rings = 2 + sources, rows = even_rows(radius) * (1 + sources) + odd_rows(radius);
  return size_t(rows * ring_stride(radius, sources) + rings * kRingGap) * 64;
}
int first_row(int radius, int y0, int pairs) { return larger(y0 - 2 * radius * pairs, -radius); }
int last_row(int radius, int y1, int pairs) { return y1 - 1 + (2 * radius + 1) * (pairs - 1); }

// ---- lifted numbers: multiplied by 2^64, see row_code.h -------------------------------------------------------------------------

constexpr float kTinyBelow = 0x1p-39f, kHugeFrom = 0x1p50f;  // tiny: 32 launches of an average of four cells may come close to the denormals

// Neither function lets an arithmetic instruction see a denormal: those take a detour through integers.
__m512 sign_from(__m512 magnitude, __m512 sign) {
  return _mm512_castsi512_ps(_mm512_ternarylogic_epi32(_mm512_castps_si512(magnitude), _mm512_castps_si512(sign), _mm512_set1_epi32(int(0x80000000u)), 0xD8));
}
__m512 lift(__m512 v) {
  const __m512i bits = _mm512_castps_si512(_mm512_abs_ps(v));
  const __mmask16 denormal = _mm512_cmplt_epu32_mask(bits, _mm512_set1_epi32(0x00800000));
  const __m512 r = _mm512_maskz_mul_ps(__mmask16(~denormal), v, _mm512_set1_ps(0x1p64f));
  return sign_from(_mm512_mask_mul_ps(r, denormal, _mm512_cvtepi32_ps(bits), _mm512_set1_ps(0x1p-85f)), v);
}
__m512 lower(__m512 v) {
  const __m512 a = _mm512_abs_ps(v);
  const __mmask16 denormal = _mm512_cmp_ps_mask(a, _mm512_set1_ps(0x1p-62f), _CMP_LT_OQ);
  const __m512 r = _mm512_maskz_mul_ps(__mmask16(~denormal), v, _mm512_set1_ps(0x1p-64f));
  if (!denormal) return r;
  return sign_from(_mm512_castsi512_ps(_mm512_mask_cvtps_epi32(_mm512_castps_si512(r), denormal, _mm512_maskz_mul_ps(denormal, a, _mm512_set1_ps(0x1p85f)))), v);
}
void convert(float* v, int n, bool up) {     // n vectors
  for (int i = 0; i < n; i++) {
    const __m512 x = _mm512_load_ps(v + i * kLanes);
    _mm512_store_ps(v + i * kLanes, up ? lift(x) : lower(x));
  }
}

// Flags of the cells of v selected by mask.
uint8_t look_at(__m512 v, __mmask16 mask) {
  const __m512i twice = _mm512_slli_epi32(_mm512_castps_si512(v), 1);  // without the sign; as integers, larger numbers are larger, and NaNs largest
  const __m512i tiny = _mm512_castps_si512(_mm512_set1_ps(kTinyBelow)), huge = _mm512_castps_si512(_mm512_set1_ps(kHugeFrom)), one = _mm512_set1_epi32(1);
  const __mmask16 is_tiny = _mm512_mask_cmplt_epu32_mask(mask, _mm512_sub_epi32(twice, one), _mm512_sub_epi32(_mm512_slli_epi32(tiny, 1), one));  // zero is not tiny
  const __mmask16 is_huge = _mm512_mask_cmpge_epu32_mask(mask, twice, _mm512_slli_epi32(huge, 1));
  return uint8_t((is_tiny ? kTinyCells : 0) | (is_huge ? kHugeCells : 0));
}
// Several blocks may look at the same rows.
void set_flags(uint8_t* flags, uint8_t more) {
  if (more & ~__atomic_load_n(flags, __ATOMIC_RELAXED)) __atomic_fetch_or(flags, more, __ATOMIC_RELAXED);
}
int windows_across(int nx) { return (nx + kWindowColumns - 1) / kWindowColumns; }

// Adds what is found in columns [lo, hi) of a row to the flags of its windows.
void look_at_row(const float* row, int lo, int hi, uint8_t* flags) {
  for (int i = lo; i < hi;) {
    const int n = smaller(kLanes - i % kLanes, hi - i);
    const __mmask16 mask = __mmask16((1u << n) - 1);
    if (const uint8_t f = look_at(_mm512_maskz_loadu_ps(mask, row + i), mask)) set_flags(flags + i / kWindowColumns, f);
    i += n;
  }
}

// Marks the windows in which the rows differ. Once a window is marked, its old cells are not read again.
void compare_rows(const float* a, const float* b, int lo, int hi, uint8_t* flags) {
  for (int i = lo; i < hi;) {
    uint8_t* f = flags + i / kWindowColumns;
    const int end = smaller(hi, (i / kWindowColumns + 1) * kWindowColumns);
    if (__atomic_load_n(f, __ATOMIC_RELAXED) & kChangedCells) {
      i = end;
      continue;
    }
    __mmask16 differ = 0;
    for (; i < end; i += kLanes) {
      const __mmask16 mask = end - i >= kLanes ? __mmask16(0xffff) : __mmask16((1u << (end - i)) - 1);
      differ |= _mm512_mask_cmpneq_epi32_mask(mask, _mm512_maskz_loadu_epi32(mask, a + i), _mm512_maskz_loadu_epi32(mask, b + i));
    }
    i = end;
    if (differ) set_flags(f, kChangedCells);
  }
}

// ---- blocks -----------------------------------------------------------------------------------------------------------------

// One block: a rectangle of cells, 2 * pairs launches. Tiles of a few dozen columns run one after the other from left to right, each over all rows; a tile
// leaves the vectors at its right border for the next one.
class Block {
 public:
  Block(const TemporalGrid& g, int from, int x0, int x1, int y0, int y1, int pairs, char* scratch)
      : g_(g), in_(g.buffer[from]), out_(g.buffer[1 - from]), x0_(x0), x1_(x1), y0_(y0), y1_(y1), pairs_(pairs), R(g.radius), S(2 * g.radius + 1), back_(2 * g.radius * (pairs - 1)),
        first_row_(first_row(g.radius, y0, pairs)), last_row_(last_row(g.radius, y1, pairs)), stride_(ring_stride(g.radius, g.sources)) {
    scratch = reinterpret_cast<char*>((reinterpret_cast<uintptr_t>(scratch) + 63) & ~uintptr_t(63));
    even_ = reinterpret_cast<float*>(scratch);
    odd_ = even_ + (even_rows(R) * stride_ + kRingGap) * kLanes;
    source_[0] = odd_ + (odd_rows(R) * stride_ + kRingGap) * kLanes;
    source_[1] = source_[0] + (even_rows(R) * stride_ + kRingGap) * kLanes;
    scratch += ring_bytes(R, g.sources);
    entering_ = reinterpret_cast<float*>(scratch);
    finished_ = entering_ + (1 + g.sources) * kInputStride;
    scratch += ((1 + g.sources) * kInputStride + kFinishedSlots * kFinishedStride) * sizeof(float);
    border_ = reinterpret_cast<float*>(scratch);
    scratch += size_t(last_row_ - first_row_ + 1) * size_t(border_vectors()) * 64;
    partial_ = reinterpret_cast<float*>(scratch);
    scratch += size_t(y1 - y0) * 64;
    held_ = reinterpret_cast<uint8_t*>(scratch);
    memset(held_, 0, size_t(y1 - y0));
    border_lifted_ = held_ + (y1 - y0);
  }

  static size_t scratch_bytes(int radius, int sources, int rows, int pairs) {
    const size_t swept = size_t(rows) + size_t(2 * radius * pairs + (2 * radius + 1) * pairs + 1);  // at most
    return 64 + ring_bytes(radius, sources) + size_t((1 + sources) * kInputStride + kFinishedSlots * kFinishedStride) * sizeof(float) +
           swept * (size_t(2 * radius * (2 + sources)) * 64 + 1) + size_t(rows) * 65;
  }

  void run() {
    // Away from the left side of the grid, what is computed before the first launches have closed in on x0 is of no use.
    start_ = x0_ - R * (2 * pairs_ - 1);
    if (start_ < R) start_ = 0;
    const int end = x1_ + R + back_, width = tile_width(R, g_.sources), widest = widest_tile(R, g_.sources);
    for (int x = start_; x < end;) {
      // Finished cells lag behind by R + back_ columns; their tiles start at multiples of the width.
      int n = width - modulo(x - R - back_, width);
      if (n < 4 * R && n + width <= widest) n += width;
      if (end - x - n < 4 * R && end - x <= widest) n = end - x;
      n = smaller(n, end - x);
      tile(x, n);
      x += n;
    }
    _mm_sfence();
  }

 private:
  float* even(int j) const { return even_ + modulo(j, even_rows(R)) * stride_ * kLanes; }
  float* odd(int j) const { return odd_ + modulo(j, odd_rows(R)) * stride_ * kLanes; }
  float* source(int k, int j) const { return source_[k] + modulo(j, even_rows(R)) * stride_ * kLanes; }
  int border_vectors() const { return 2 * R * (2 + g_.sources); }  // per row
  bool rim_row(int y) const { return y < R || y >= g_.ny - R; }

  // The cells of row y that enter lane 0, as an array indexed by column, valid for columns [x - R, x + n + R). The rim is that of an even number: a block
  // starts after an even number of launches. Cells outside the grid are 0; nothing that matters is computed from them.
  const float* entering(int y, int x, int n) {
    const int lo = x - R, hi = x + n + R;
    if (!rim_row(y) && lo >= R && hi <= g_.nx - R) return in_ + int64_t(y) * g_.pitch;
    float* row = entering_ - lo;
    memset(row + lo, 0, size_t(hi - lo) * sizeof(float));
    if (y < 0 || y >= g_.ny) return row;
    const float *rim = g_.rim[0] + int64_t(y) * g_.pitch, *inner = rim_row(y) ? rim : in_ + int64_t(y) * g_.pitch;
    for (int i = larger(lo, 0); i < smaller(hi, g_.nx); i++) row[i] = i < R || i >= g_.nx - R ? rim[i] : inner[i];
    return row;
  }

  // Like entering(), of source array k. Only the thread's own cells are ever read, so there is no rim.
  const float* entering_source(int k, int y, int x, int n) {
    const int lo = x - R, hi = x + n + R;
    const float* cells = g_.source[k] + int64_t(y) * g_.source_pitch[k];
    if (!rim_row(y) && lo >= R && hi <= g_.nx - R) return cells;
    float* row = entering_ + (1 + k) * kInputStride - lo;
    memset(row + lo, 0, size_t(hi - lo) * sizeof(float));
    if (!rim_row(y)) for (int i = larger(lo, R); i < smaller(hi, g_.nx - R); i++) row[i] = cells[i];
    return row;
  }

  // ---- which arithmetic ----

  // To be called with the rows in the order in which they enter. Rows of the tile compute with cells up to this one, and down to cone_rows() above it.
  void look_ahead(const float* cells, int y, int x, int n) {
    if (!g_.lifted.a || y < 0 || y >= g_.ny) return;
    const int across = windows_across(g_.nx);
    uint8_t* flags = g_.seen + int64_t(y / kWindowRows) * across;
    if (g_.look && !rim_row(y)) look_at_row(cells, larger(x - R, R), smaller(x + n + R, g_.nx - R), flags);
    uint8_t found = 0;
    const int first = larger(x - R - 4 * R * pairs_, 0) / kWindowColumns, last = smaller(x + n + R - 1, g_.nx - 1) / kWindowColumns;
    for (int w = first; w <= last; w++) found |= __atomic_load_n(flags + w, __ATOMIC_RELAXED);
    const int until = y - S + (S + 2 * R) * pairs_;  // the last step whose lanes may depend on this row
    if (found & kTinyCells) tiny_until_ = until;
    if (found & kHugeCells) huge_until_ = until;
  }

  // Changes the rings to the other scale.
  void set_lifted(bool lifted) {
    if (lifted == lifted_) return;
    lifted_ = lifted;
    convert(even_, even_rows(R) * stride_, lifted);
    convert(odd_, odd_rows(R) * stride_, lifted);
  }

  // ---- the rim ----

  // Sets the lanes >= first_lane of a ring row that stand for cells of the rim, in columns [lo, hi) of the tile that starts at column x.
  void set_rim(float* ring, int row, int first_lane, int lo, int hi, const float* buffer, int x) const {
    for (int l = first_lane; l < pairs_; l++) {
      const int y = row - S * l, shift = 2 * R * l;
      if (y < 0 || y >= g_.ny) continue;
      float* lane = ring + (2 * R - x) * kLanes + (kLanes - 1 - l);  // indexed by column * kLanes
      const float* cells = buffer + int64_t(y) * g_.pitch - shift;
      const auto copy = [&](int from, int to) {
        for (int i = larger(lo, from + shift); i < smaller(hi, to + shift); i++) lane[int64_t(i) * kLanes] = lifted_ ? _mm512_cvtss_f32(lift(_mm512_set1_ps(cells[i]))) : cells[i];
      };
      if (rim_row(y)) {
        copy(0, g_.nx);
      } else {
        copy(0, R);
        copy(g_.nx - R, g_.nx);
      }
    }
  }

  static void copy_vectors(float* to, const float* from, int n) {
    for (int i = 0; i < n; i++) _mm512_store_ps(to + i * kLanes, _mm512_load_ps(from + i * kLanes));
  }

  // Columns [x, x + n) of phase A, all rows.
  void tile(int x, int n) {
    const bool first = x == start_;
    const bool at_side = x - R - back_ < R || x + n + R > g_.nx - R;  // some lanes may stand for the rim at the left or right
    memset(even_, 0, ring_bytes(R, g_.sources));
    lifted_ = false;
    tiny_until_ = huge_until_ = first_row_ - 1;
    for (int j = first_row_; j <= first_row_ + 2 * R; j++) {
      const float* cells = entering(j, x, n);
      look_ahead(cells, j, x, n);
      load_lane_0(even(j), cells, x, x - R, x + n + R);
      for (int k = 0; k < g_.sources; k++) load_lane_0(source(k, j), entering_source(k, j, x, n), x, x - R, x + n + R);
    }
    next_finished_ = first_row_;
    for (int j = first_row_; j <= last_row_; j++) {
      const int entering_row = j + S;
      const float* cells = entering(entering_row, x, n);
      look_ahead(cells, entering_row, x, n);
      set_lifted(j <= tiny_until_ && j > huge_until_);
      if (lifted_) cells = lifted_copy(cells, x, n);
      const RowCode& code = lifted_ ? g_.lifted : g_.code;
      float *newest = odd(j + R), *next = even(entering_row);
      float* border = border_ + int64_t(j - first_row_) * border_vectors() * kLanes;
      if (first) {
        load_lane_0(next, cells, x, x - R, x + R);
      } else {
        if (border_lifted_[j - first_row_] != lifted_) convert(border, 4 * R, lifted_);
        copy_vectors(newest, border, 2 * R);
        copy_vectors(next + R * kLanes, border + 2 * R * kLanes, 2 * R);
      }
      prefetch(entering_row + kPrefetchRows, x, n);

      RowArgs a;
      for (int d = 0; d <= 2 * R; d++) {
        a.even[d] = even(j + d);
        a.odd[d] = odd(j - R + d);
      }
      a.next = next;
      a.in = cells + x + R;
      a.out = finished_ + (j & (kFinishedSlots - 1)) * kFinishedStride;
      a.uniforms = g_.uniforms;
      a.columns = n;
      for (int k = 0; k < g_.sources; k++) {
        const float* own = entering_source(k, entering_row, x, n);
        a.source[k] = {source(k, j + R), source(k, j), source(k, entering_row), own + x + R};
        if (first) load_lane_0(a.source[k].next, own, x, x - R, x + R);
        else copy_vectors(a.source[k].next + R * kLanes, border + 2 * R * (2 + k) * kLanes, 2 * R);
      }
      const bool rim = at_side || j + R - S * (pairs_ - 1) < R || entering_row >= g_.ny - R;
      if (rim) {
        code.a(&a);
        set_rim(newest, j + R, 0, x, x + n, g_.rim[1], x);
        code.b(&a);
      } else {
        code.both(&a);
      }
      // With fewer launches than lanes, the last lane in use is somewhere inside the vectors just written.
      if (pairs_ < kLanes) for (int i = 0; i < n; i++) a.out[i] = next[(3 * R + i) * kLanes + kLanes - 1 - pairs_];
      if (rim) set_rim(next, entering_row, 1, x + R, x + n + R, g_.rim[0], x);

      copy_vectors(border, newest + n * kLanes, 2 * R);
      copy_vectors(border + 2 * R * kLanes, next + (n + R) * kLanes, 2 * R);
      for (int k = 0; k < g_.sources; k++) copy_vectors(border + 2 * R * (2 + k) * kLanes, a.source[k].next + (n + R) * kLanes, 2 * R);
      border_lifted_[j - first_row_] = lifted_;
      finished_lifted_[j & (kFinishedSlots - 1)] = lifted_;
      write_finished(j - kDelay, x, n);
    }
    write_finished(last_row_, x, n);
  }

  // The entering cells, columns [x - R, x + n + R), multiplied by 2^64.
  const float* lifted_copy(const float* cells, int x, int n) {
    float* row = entering_ - (x - R);
    for (int i = x - R; i < x + n + R; i += kLanes) {
      const int left = x + n + R - i;
      const __mmask16 mask = left >= kLanes ? __mmask16(0xffff) : __mmask16((1u << left) - 1);
      _mm512_mask_storeu_ps(row + i, mask, lift(_mm512_maskz_loadu_ps(mask, cells + i)));
    }
    return row;
  }

  void load_lane_0(float* ring, const float* cells, int x, int lo, int hi) const {
    float* lane = ring + (2 * R - x) * kLanes + kLanes - 1;
    for (int i = lo; i < hi; i++) lane[int64_t(i) * kLanes] = cells[i];
  }

  void prefetch(int y, int x, int n) const {
    if (y < 0 || y >= g_.ny) return;
    const auto fetch = [&](const float* row) {
      for (int i = larger(x + R, 0); i < smaller(x + R + n + kFloatsPerLine - 1, g_.nx); i += kFloatsPerLine) _mm_prefetch(reinterpret_cast<const char*>(row + i), _MM_HINT_T1);
    };
    fetch(in_ + int64_t(y) * g_.pitch);
    for (int k = 0; k < g_.sources; k++) fetch(g_.source[k] + int64_t(y) * g_.source_pitch[k]);
  }

  // Writes the finished rows up to step j to the output buffer.
  void write_finished(int j, int x, int n) {
    for (; next_finished_ <= j; next_finished_++) {
      const int y = next_finished_ - S * (pairs_ - 1);
      if (y < y0_ || y >= y1_) continue;
      const int first = x - R - back_, lo = larger(first, x0_), hi = smaller(first + n, x1_);
      if (lo >= hi) continue;
      const int slot = next_finished_ & (kFinishedSlots - 1);
      float* cells = finished_ + slot * kFinishedStride;
      if (finished_lifted_[slot]) for (int i = 0; i < n; i += kLanes) _mm512_storeu_ps(cells + i, lower(_mm512_loadu_ps(cells + i)));
      uint8_t* flags = g_.made + int64_t(y / kWindowRows) * windows_across(g_.nx);
      if (g_.lifted.a) look_at_row(cells - first, lo, hi, flags);
      compare_rows(cells - first, in_ + int64_t(y) * g_.pitch, lo, hi, flags);
      write_cells(out_ + int64_t(y) * g_.pitch, lo, hi, cells + (lo - first), partial_ + (y - y0_) * kFloatsPerLine, &held_[y - y0_], hi == x1_);
    }
  }

  // out[lo, hi) = cells. Whole cache lines are streamed: a line that the next tile will complete is held back, *held cells of it in `partial`.
  void write_cells(float* out, int lo, int hi, const float* cells, float* partial, uint8_t* held, bool last) const {
    for (int i = lo - *held; i < hi;) {
      const int phase = int(reinterpret_cast<uintptr_t>(out + i) / sizeof(float) % kFloatsPerLine);
      const int n = smaller(kFloatsPerLine - phase, hi - i), old = larger(0, lo - i);
      const __mmask16 mask = __mmask16((1u << n) - 1), old_mask = __mmask16((1u << old) - 1);
      __m512 v = old ? _mm512_mask_loadu_ps(_mm512_maskz_expandloadu_ps(__mmask16(mask & ~old_mask), cells), old_mask, partial)
                     : _mm512_maskz_loadu_ps(mask, cells + (i - lo));
      const bool open = phase + n < kFloatsPerLine && i + n == hi && !last;
      if (open && phase == 0) {
        _mm512_mask_storeu_ps(partial, mask, v);
        *held = uint8_t(n);
        return;
      }
      if (n == kFloatsPerLine && g_.stream) _mm512_stream_ps(out + i, v);
      else _mm512_mask_storeu_ps(out + i, mask, v);
      i += n;
    }
    *held = 0;
  }

  const TemporalGrid& g_;
  const float* in_;
  float* out_;
  const int x0_, x1_, y0_, y1_, pairs_, R, S;
  const int back_;                           // columns by which the last lane lags behind the first one
  const int first_row_, last_row_;           // of the sweep, as rows of lane 0
  const int stride_;                         // vectors from ring row to ring row
  int start_ = 0;                            // first column of the first tile
  int next_finished_ = 0;
  bool lifted_ = false;                      // the scale of the rings
  int tiny_until_ = 0, huge_until_ = 0;      // steps up to which lanes may meet such cells
  bool finished_lifted_[kFinishedSlots] = {};
  float *even_, *odd_, *source_[kMaxSources];  // rings
  float *entering_, *finished_, *partial_;
  float* border_;                            // per row: vectors that the next tile needs, 2 R each of the odd row, the even row and the rows of the source arrays
  uint8_t* held_;                            // per output row: cells in `partial_`
  uint8_t* border_lifted_;                   // per row: the scale of `border_`
};

}  // namespace

size_t window_flags(int nx, int ny) { return size_t(windows_across(nx)) * size_t((ny + kWindowRows - 1) / kWindowRows); }

void mark_rim(const TemporalGrid& g, uint8_t* flags) {
  const int R = g.radius;
  for (int k = 0; k < 2; k++) {
    for (int y = 0; y < g.ny; y++) {
      const float* row = g.rim[k] + int64_t(y) * g.pitch;
      uint8_t* f = flags + int64_t(y / kWindowRows) * windows_across(g.nx);
      if (y < R || y >= g.ny - R) {
        look_at_row(row, 0, g.nx, f);
      } else {
        look_at_row(row, 0, R, f);
        look_at_row(row, g.nx - R, g.nx, f);
      }
    }
  }
}

size_t block_scratch_bytes(int radius, int sources, int rows, int pairs) { return Block::scratch_bytes(radius, sources, rows, pairs); }

void sweep_block(const TemporalGrid& grid, int from, int x0, int x1, int y0, int y1, int pairs, void* scratch) {
  Block(grid, from, x0, x1, y0, y1, pairs, static_cast<char*>(scratch)).run();
}

}  // namespace gw::timetile
