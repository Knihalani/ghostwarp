# Lifting: from kernel to algorithm

> In the engine as the pass `lift` (matrix products, histograms, reductions, transposes, moving sums, DFTs, n-body sums, and sorting networks, which came later). The numbers below are the
> prototype's, which called its own library kernels; its tree code for gravity is not in the engine, which sums all pairs. By default the engine offers launches to the pass only if they wait in a window; see the known problems in the main README.

A kernel is evaluated once with symbolic thread ids and the real parameters of the launch. What comes out is a list of memory effects: address polynomials, value expressions, iteration domains.
Loops that were unrolled are rolled up again, staging through shared memory is removed, and the result is matched against known algorithms. Each match is either exact (same operations in the
same order) or names the contract bit it needs. A few random threads of the original kernel are run as a check on live launches.

| kernel | lifted | same kernel, ideal vector code | library | bits |
|---|---|---|---|---|
| matrix product, fp32, n=1024 | 3.52 ms | 7.6 ms | OpenBLAS 3.16 ms | identical |
| the same with shared-memory tiles, n=2048 | 25.8 ms | 55 ms | OpenBLAS 23.7 ms | identical |
| matrix product, int32, n=2048 | 16.0 ms | 127 ms | none | identical |
| DFT from the definition, n=65536 | 0.058 to 0.068 ms | 420 to 444 ms (scaled) | FFTW 0.081 ms | rounding differs, smaller error |
| box filter 31x31, 1080p, int32 | 0.48 ms | 14.2 ms | none | identical |
| histogram, one atomic per thread, 2^28 bytes | 24.5 ms | 4465 ms | none | identical |
| all-pairs gravity, 131072 bodies | 41.6 ms | 943 ms | none | median force error 7.8e-4 |

- 128,000 mutated kernels: 38,523 were lifted, none wrongly. Earlier versions had 4 wrong lifts, found after 24,000 to 48,000 mutants, with special values and kernels written by others.
  Small fuzz runs had looked clean.
- Large factors are factors over a kernel that does too much work. Against a GPU that calls a library FFT, nothing is gained.
- Exact order costs 5 to 15 % against OpenBLAS.
- Not recognised by the prototype: histograms through per-block tables, tree reductions, Blelloch scans, sparse kernels, anything with control flow that depends on data.
