// Kernels for sort_test.cpp, which reads the PTX:
//   clang++-18 -x cuda --cuda-device-only -nocudainc -nocudalib --cuda-gpu-arch=sm_70 -O2 -S sort.cu -o sort.ptx
#define KERNEL extern "C" __attribute__((global)) void

__attribute__((device)) static int gx() { return __nvvm_read_ptx_sreg_ctaid_x() * __nvvm_read_ptx_sreg_ntid_x() + __nvvm_read_ptx_sreg_tid_x(); }

// ---- steps of bitonic networks ----------------------------------------------------------------------------------------------------------------
// The textbook form: one thread per key, j is the distance, k the size of the blocks whose number tells the direction.
KERNEL textbook(int* a, int j, int k) {
  const int i = gx(), p = i ^ j;
  if (p <= i) return;
  const int x = a[i], y = a[p];
  if ((i & k) == 0 ? x > y : x < y) a[i] = y, a[p] = x;
}
KERNEL textbook_float(float* a, int j, int k) {
  const int i = gx(), p = i ^ j;
  if (p <= i) return;
  const bool up = (i & k) == 0;
  if ((a[i] > a[p]) == up) {
    const float t = a[i];
    a[i] = a[p], a[p] = t;
  }
}
// One thread per pair.
KERNEL pairs(unsigned* a, unsigned stage, unsigned pass) {
  const unsigned t = gx(), h = 1u << pass, i = ((t >> pass) << (pass + 1)) + (t & (h - 1)), p = i + h;
  const unsigned x = a[i], y = a[p], low = x < y ? x : y, high = x < y ? y : x;
  const bool down = (i >> stage) & 1;
  a[i] = down ? high : low;
  a[p] = down ? low : high;
}
// All blocks in one direction: the first step of every merge is mirrored. With a check of the size.
KERNEL mirrored(long long* a, int block, int n) {
  const int i = gx(), p = i ^ (block - 1);
  if (p > i && p < n && a[i] > a[p]) {
    const long long t = a[i];
    a[i] = a[p], a[p] = t;
  }
}
KERNEL one_way(long long* a, int h, int n) {
  const int i = gx();
  if (i + h < n && (i & h) == 0 && a[i] > a[i + h]) {
    const long long t = a[i];
    a[i] = a[i + h], a[i + h] = t;
  }
}

// ---- almost ---------------------------------------------------------------------------------------------------------------------------------------
KERNEL low_bytes(int* a, int j, int k) {  // compares only a part of the key
  const int i = gx(), p = i ^ j;
  if (p <= i) return;
  const int x = a[i], y = a[p];
  if ((i & k) == 0 ? (x & 255) > (y & 255) : (x & 255) < (y & 255)) a[i] = y, a[p] = x;
}
KERNEL loses_equals(int* a, int j, int k) {  // clears equal keys
  const int i = gx(), p = i ^ j;
  if (p <= i) return;
  const int x = a[i], y = a[p];
  if (x == y) a[p] = 0;
  else if ((i & k) == 0 ? x > y : x < y) a[i] = y, a[p] = x;
}
KERNEL loses_keys(int* a, int j, int k) {  // the smaller key goes to both places
  const int i = gx(), p = i ^ j;
  if (p <= i) return;
  const int x = a[i], y = a[p], low = x < y ? x : y;
  a[i] = low, a[p] = (i & k) == 0 ? low : y;
}
KERNEL skips_one(int* a, int j, int k) {  // thread 1 does nothing
  const int i = gx(), p = i ^ j;
  if (p <= i || i == 1) return;
  const int x = a[i], y = a[p];
  if ((i & k) == 0 ? x > y : x < y) a[i] = y, a[p] = x;
}
KERNEL odd_even(int* a, int phase, int n) {  // neighbours: sorts too, in n steps, but is no bitonic network
  const int i = gx();
  if ((i & 1) != phase || i + 1 >= n) return;
  const int x = a[i], y = a[i + 1];
  if (x > y) a[i] = y, a[i + 1] = x;
}
KERNEL touch(int* a, int at, int by) { if (gx() == 0) a[at] += by; }
