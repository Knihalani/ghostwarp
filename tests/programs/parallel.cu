// Sorting, hashing and warp programming: radix sort, merge sort, odd-even sort, stream compaction by three methods, a hash table and linked lists built
// with atomics, md5, histograms, warp reductions and scans, run-length encoding.
#include "program.h"

__global__ void radix_histogram(const unsigned* keys, unsigned* counts, int n, int shift, int blocks) {
  __shared__ unsigned local[16];
  if (threadIdx.x < 16) local[threadIdx.x] = 0;
  __syncthreads();
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) atomicAdd(&local[(keys[i] >> shift) & 15], 1u);
  __syncthreads();
  if (threadIdx.x < 16) counts[threadIdx.x * blocks + blockIdx.x] = local[threadIdx.x];
}
__global__ void prefix_sum(unsigned* v, int n) {  // one block; Hillis and Steele, with two buffers
  __shared__ unsigned s[2][512];
  const int t = threadIdx.x;
  int from = 0;
  s[0][t] = t > 0 && t <= n ? v[t - 1] : 0;
  __syncthreads();
  for (int d = 1; d < blockDim.x; d *= 2) {
    s[1 - from][t] = t >= d ? s[from][t] + s[from][t - d] : s[from][t];
    __syncthreads();
    from = 1 - from;
  }
  if (t < n) v[t] = s[from][t];
}
__global__ void radix_scatter(const unsigned* keys, unsigned* out, const unsigned* offsets, int n, int shift, int blocks) {
  __shared__ unsigned char digit[128];
  const int t = threadIdx.x, i = blockIdx.x * blockDim.x + t;
  digit[t] = i < n ? (keys[i] >> shift) & 15 : 255;
  __syncthreads();
  if (i >= n) return;
  int before = 0;
  for (int k = 0; k < t; k++) before += digit[k] == digit[t];
  out[offsets[digit[t] * blocks + blockIdx.x] + before] = keys[i];
}

__global__ void merge_pass(const int* in, int* out, int n, int width) {  // every element finds its place by binary search
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  const int pair = i / (2 * width) * (2 * width), mid = min(pair + width, n), end = min(pair + 2 * width, n);
  const bool left = i < mid;
  int lo = left ? mid : pair, hi = left ? end : mid;
  const int first = lo, x = in[i];
  while (lo < hi) {
    const int m = (lo + hi) / 2;
    if (left ? in[m] < x : in[m] <= x) lo = m + 1;
    else hi = m;
  }
  out[left ? i + (lo - first) : pair + (i - mid) + (lo - first)] = x;
}
__global__ void odd_even(short* v, int n, int phase) {
  const int i = 2 * (blockIdx.x * blockDim.x + threadIdx.x) + phase;
  if (i + 1 >= n) return;
  if (v[i] > v[i + 1]) {
    const short x = v[i];
    v[i] = v[i + 1], v[i + 1] = x;
  }
}

// Keeps the elements that are not multiples of 3. Every warp reserves its part of the output with one atomic; sorted afterwards on the host.
__global__ void compact(const int* in, int* out, int* count, int n) {
  const int t = threadIdx.x, i = blockIdx.x * blockDim.x + t;
  const bool keep = i < n && in[i] % 3 != 0;
  const unsigned mask = __ballot_sync(0xffffffffu, keep);
  const int lane = t % 32;
  int base = 0;
  if (lane == 0) base = atomicAdd(count, __popc(mask));
  base = __shfl_sync(0xffffffffu, base, 0);
  if (keep) out[base + __popc(mask & ((1u << lane) - 1))] = in[i];
}
__global__ void warp_operations(const int* in, int* sum, int* scan, unsigned* votes, float* neighbours, int n) {
  const int t = threadIdx.x, i = blockIdx.x * blockDim.x + t, lane = t % warpSize;
  const int x = i < n ? in[i] % 1000 : 0;
  int s = x;
  for (int d = 16; d; d >>= 1) s += __shfl_xor_sync(~0u, s, d);
  int p = x;
  for (int d = 1; d < 32; d *= 2) {
    const int y = __shfl_up_sync(~0u, p, d);
    if (lane >= d) p += y;
  }
  const float next = __shfl_down_sync(~0u, float(x), 3);
  const unsigned odd = __ballot_sync(~0u, x & 1);
  const int some = __any_sync(~0u, x == 7), all = __all_sync(~0u, x < 990);
  if (i >= n) return;
  sum[i] = s, scan[i] = p, neighbours[i] = next;
  votes[i] = odd ^ (some ? 0x80000000u : 0) ^ (all ? 1u : 0) ^ unsigned(__ffs(odd) << 8) ^ unsigned(__clz(odd));
}

struct Entry { unsigned key, count; };
__device__ unsigned mix(unsigned h) {
  h ^= h >> 16, h *= 0x85ebca6bu, h ^= h >> 13, h *= 0xc2b2ae35u;
  return h ^ h >> 16;
}
__global__ void hash_insert(const unsigned* keys, Entry* table, int capacity, int n) {  // open addressing; key 0 means free
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  const unsigned key = keys[i];
  for (unsigned slot = mix(key) % capacity;; slot = (slot + 1) % capacity) {
    const unsigned old = atomicCAS(&table[slot].key, 0u, key);
    if (old == 0 || old == key) {
      atomicAdd(&table[slot].count, 1u);
      return;
    }
  }
}
__global__ void hash_lookup(const unsigned* keys, const Entry* table, unsigned* counts, int capacity, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  unsigned slot = mix(keys[i]) % capacity;
  while (table[slot].key != keys[i] && table[slot].key) slot = (slot + 1) % capacity;
  counts[i] = table[slot].key ? table[slot].count : 0;
}
__global__ void list_insert(int* heads, int* next, const unsigned* keys, int buckets, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) next[i] = atomicExch(&heads[keys[i] % buckets], i);
}
__global__ void list_sum(const int* heads, const int* next, long long* sums, int buckets) {
  const int b = blockIdx.x * blockDim.x + threadIdx.x;
  if (b >= buckets) return;
  long long s = 0;
  for (int i = heads[b]; i >= 0; i = next[i]) s += (long long)i * i + 1;
  sums[b] = s;
}
__global__ void atomics(const int* in, int* cells, unsigned* ucells, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  const int c = i % 5;
  atomicMax(&cells[c], in[i]), atomicMin(&cells[5 + c], in[i]), atomicSub(&cells[10 + c], in[i]);
  atomicAnd(&ucells[c], unsigned(in[i]) | 0xffu << (in[i] & 15)), atomicOr(&ucells[5 + c], 1u << (in[i] & 31)), atomicXor(&ucells[10 + c], unsigned(in[i]));
  atomicInc(&ucells[15 + c], 6u);
}

__constant__ unsigned char kRotate[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                                         4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
__global__ void md5(unsigned* digests, const unsigned* sines, int n) {  // of the decimal digits of the thread's number
  const int id = blockIdx.x * blockDim.x + threadIdx.x;
  if (id >= n) return;
  unsigned char message[64] = {};
  int length = 0;
  for (int v = id * 7919; v || !length; v /= 10) message[length++] = '0' + v % 10;
  message[length] = 0x80;
  message[56] = length * 8;
  unsigned w[16];
  for (int i = 0; i < 16; i++) w[i] = message[4 * i] | message[4 * i + 1] << 8 | message[4 * i + 2] << 16 | unsigned(message[4 * i + 3]) << 24;
  unsigned a = 0x67452301, b = 0xefcdab89, c = 0x98badcfe, d = 0x10325476;
  for (int i = 0; i < 64; i++) {
    unsigned f, g;
    switch (i / 16) {
      case 0: f = (b & c) | (~b & d), g = i; break;
      case 1: f = (d & b) | (~d & c), g = (5 * i + 1) % 16; break;
      case 2: f = b ^ c ^ d, g = (3 * i + 5) % 16; break;
      default: f = c ^ (b | ~d), g = (7 * i) % 16;
    }
    f += a + sines[i] + w[g];
    a = d, d = c, c = b;
    b += f << kRotate[i] | f >> (32 - kRotate[i]);
  }
  digests[4 * id] = a + 0x67452301, digests[4 * id + 1] = b + 0xefcdab89, digests[4 * id + 2] = c + 0x98badcfe, digests[4 * id + 3] = d + 0x10325476;
}

int main() {
  for (int n : {1, 2, 5, 33, 128, 1000, 4096}) {
    Random r(n);
    const int blocks = blocks_for(n, 128);
    Buffer<unsigned> a(make<unsigned>(n, [&](size_t) { return r.next(); })), b(n), counts(16 * blocks);
    for (int shift = 0; shift < 32; shift += 8) {
      LAUNCH(radix_histogram, blocks, 128, a, counts, n, shift, blocks);
      LAUNCH(prefix_sum, 1, 512, counts, 16 * blocks);
      LAUNCH(radix_scatter, blocks, 128, a, b, counts, n, shift, blocks);
      LAUNCH(radix_histogram, blocks, 128, b, counts, n, shift + 4, blocks);
      LAUNCH(prefix_sum, 1, 512, counts, 16 * blocks);
      LAUNCH(radix_scatter, blocks, 128, b, a, counts, n, shift + 4, blocks);
    }
    save(at("radix_sort", n), a.get());
  }
  for (int n : {1, 2, 3, 31, 32, 100, 1025, 30000}) {
    Random r(n);
    const std::vector<int> input = make<int>(n, [&](size_t) { return r.below(2 * n + 5) - n; });
    Buffer<int> a(input), b(n);
    int *from = a, *to = b;
    for (int width = 1; width < n; width *= 2) {
      LAUNCH(merge_pass, blocks_for(n, 256), 256, from, to, n, width);
      std::swap(from, to);
    }
    std::vector<int> sorted(n);
    CUDA(cudaMemcpy(sorted.data(), from, n * sizeof(int), cudaMemcpyDeviceToHost));
    save(at("merge_sort", n), sorted);
    if (n <= 1025) {
      Buffer<short> s(make<short>(n, [&](size_t) { return short(r.next()); }));
      for (int i = 0; i < n; i++) LAUNCH(odd_even, blocks_for(n, 64), 32, s, n, i % 2);
      const std::vector<short> v = s.get();
      save(at("odd_even", n), std::vector<int>(v.begin(), v.end()));
    }
    Buffer<int> in(input), out(n), count(1), sum(n), scan(n);
    Buffer<unsigned> votes(n);
    Buffer<float> neighbours(n);
    for (int i = 0; i < 6; i++) {
      count.zero(), out.zero();
      LAUNCH(compact, blocks_for(n, 96), 96, in, out, count, n);
      LAUNCH(warp_operations, blocks_for(n, 64), 64, in, sum, scan, votes, neighbours, n);
    }
    std::vector<int> kept = out.get();
    std::sort(kept.begin(), kept.end());
    save(at("compact", n), kept);
    save(at("compact_count", n), count.get());
    save(at("warp_sum", n), sum.get());
    save(at("warp_scan", n), scan.get());
    save(at("warp_votes", n), votes.get());
    save(at("warp_neighbours", n), neighbours.get());
    const int capacity = 2 * n + 1, buckets = n / 4 + 1;
    Buffer<unsigned> keys(make<unsigned>(n, [&](size_t) { return 1 + r.below(n); })), found(n);
    Buffer<Entry> table(capacity);
    Buffer<int> heads(buckets), next(n), cells(15);
    Buffer<long long> sums(buckets);
    Buffer<unsigned> ucells(20);
    for (int i = 0; i < 3; i++) {
      table.zero(), cells.zero(), ucells.zero();
      CUDA(cudaMemset(heads, 0xff, buckets * sizeof(int)));
      LAUNCH(hash_insert, blocks_for(n, 128), 128, keys, table, capacity, n);
      LAUNCH(hash_lookup, blocks_for(n, 128), 128, keys, table, found, capacity, n);
      LAUNCH(list_insert, blocks_for(n, 64), 64, heads, next, keys, buckets, n);
      LAUNCH(list_sum, blocks_for(buckets, 64), 64, heads, next, sums, buckets);
      LAUNCH(atomics, blocks_for(n, 200), 200, in, cells, ucells, n);
    }
    save(at("hash_counts", n), found.get());
    save(at("list_sums", n), sums.get());
    save(at("atomics", n), cells.get());
    save(at("atomics_unsigned", n), ucells.get());
    static const std::vector<unsigned> sines = [] {
      std::vector<unsigned> k;
      for (int i = 0; i < 64; i++) k.push_back(unsigned((long long)(std::fabs(std::sin(double(i + 1))) * 4294967296.0)));
      return k;
    }();
    Buffer<unsigned> dsines(sines), digests(4 * n);
    LAUNCH(md5, blocks_for(n, 256), 256, digests, dsines, n);
    save(at("md5", n), digests.get());
  }
  return finish();
}
