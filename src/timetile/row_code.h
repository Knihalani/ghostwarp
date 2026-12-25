// row_code.h - vector code that computes a row of cells for sixteen points in time at once. Private to time tiling.
//
// The idea (temporal vectors). One vector holds sixteen cells that are two launches and S = 2 R + 1 rows apart, R being the radius of the stencil: lane l belongs to
// launch t + 2 l and row j - S l. All neighbours of such a vector are vectors with the same arrangement, so the kernel's formula is used as it is. Each row step takes
// every lane two launches forward: one new cell per column enters lane 0, one finished cell per column leaves lane 15, and in between are 32 updates. Only
// 4 R + 3 rows of such vectors have to stay in the L1; the grids keep their layout.
//
//   even(j)[x][l] = the cell (x - 2 R l, j - S l) after launch t + 2 l          a ring of 2 R + 2 rows
//   odd(j)[x][l]  = the cell (x - 2 R l, j - S l) after launch t + 2 l + 1      a ring of 2 R + 1 rows
//   phase A:  odd(j + R)[x] = f(even(j .. j + 2 R)[x - R .. x + R])
//   phase B:  v = f(odd(j - R .. j + R)[x - R .. x + R]);  even(j + S)[x + 2 R] = (cell entering, v[0 .. 14]);  v[15] leaves
//
// Source arrays, which no launch changes, are kept in a ring of their own, so that lane l of a vector holds the cell that lane l computes:
//   source(j)[x][l] = the cell (x - 2 R l, j - S l)                             a ring of 2 R + 2 rows
//   phase A uses source(j + R)[x], phase B uses source(j)[x] and passes it on:  source(j + S)[x + 2 R] = (cell entering, source(j)[x][0 .. 14])
//
// In memory the order of the lanes is reversed: lane l is element 15 - l, so that the finished cell is element 0, which is cheap to extract.
//
// Lifted arithmetic. A field that spreads into zeros carries a wide front of denormals, and each instruction that touches one takes about 150 cycles longer. For
// formulas that are linear in the cells there is a second version of the code, which works on cells multiplied by 2^64 and rounds results in the denormal
// range by hand, with a few ordinary instructions. Its results are the same bits.
#pragma once
#include <stdint.h>

namespace gw::timetile { enum { kLanes = 16, kMaxRadius = 2, kMaxSources = 2 }; }
namespace llvm { class LLVMContext; class Module; }

namespace gw::timetile {

// What a row function needs. Rings hold one vector per column; the first one belongs to column first - 2 R of the tile. Columns i = 0 .. columns - 1 of phase A
// are vectors 2 R + i of their rows; phase B lags R columns behind, and what it computes goes to vector 3 R + i of `next`.
struct RowArgs {
  const float* even[2 * kMaxRadius + 1];     // rows j .. j + 2 R
  float* odd[2 * kMaxRadius + 1];            // rows j - R .. j + R; the last one is written by phase A
  float* next;                               // even row j + S, written by phase B
  const float* in;                           // cells that enter
  float* out;                                // cells that leave
  const float* uniforms;                     // one per slot of the kernel
  struct Source {
    const float *a, *b;                      // rows j + R and j
    float* next;                             // row j + S
    const float* in;                         // cells that enter
  } source[kMaxSources];
  int64_t columns;                           // at least 1
};
typedef void (*RowFn)(const RowArgs*);
struct RowCode {
  RowFn a, b;                                // one phase each: needed where cells of the rim have to be set in between
  RowFn both;                                // both in one sweep
};

struct Stencil;
// The functions called kRowNames: a, b, both, and the same with lifted arithmetic if the formula is linear. For CPUs with 512-bit vectors.
// Returns how many there are, 3 or 6.
int add_row_code(llvm::Module& m, const Stencil& s);
inline constexpr const char* kRowNames[6] = {"gw_row_a", "gw_row_b", "gw_row_both", "gw_row_a_lifted", "gw_row_b_lifted", "gw_row_both_lifted"};

// May the lifted code be used with these parameter values, for cells below 2^50 in magnitude? Only if the values stay in range: they do if the coefficients add up
// to no more than 1. False also if the formula is not linear.
bool can_lift(const Stencil& s, const float* uniforms);

}  // namespace gw::timetile
