# ghostwarp

ghostwarp runs GPU programs on an x86-64 CPU. It takes CUDA C++, PTX and kernels written as Python functions, compiles them for the vector units of the
processor, and runs them behind the usual CUDA calls. No GPU and no NVIDIA software is needed. The headers, the runtime library and the compiler driver are its own.

What to expect, in short:

- It runs the ordinary CUDA programs of its tests correctly. They hold about 100 kernels in the style of tutorials, Rodinia, PolyBench and SHOC. Without fused multiply-add
  they give the same bits as the same source compiled as plain C++, except after functions such as `exp`; with it they stay within stated tolerances.
- On the seven programs measured on both, it is 4 to 64 times faster by default than pocl, a common way to run GPU kernels on a CPU. One of them, the sort (50 times), is
  replaced by a library algorithm.
- Tuned CPU code and good libraries are faster on most of the programs measured, often 2 to 20 times. **A program that waits after every launch gets its kernels as written**, which is
  190 times slower than tuned code for a histogram with global atomics. See [Known problems](#known-problems) for the setting that avoids it.
- A real GPU is faster on most compute-heavy programs. Nothing here was compared with one.

## Build

Needed: Linux on x86-64, CMake 3.25+, Ninja, clang and LLVM 18.1 with development files, lld, GoogleTest, Python 3.11+ with NumPy and development files.
Built and tested on Ubuntu 24.04 with clang 18.1.3, CMake 3.28 and Python 3.13.

```
cmake --preset release
cmake --build --preset release
ctest --preset release
```

The build takes about 17 minutes of processor time, 6 to 7 minutes with the 3 jobs of the preset. The full test run took 4 to 5 minutes. Of 917 tests, 899 passed, none failed, 13 were
skipped (three are about parts that are stubs, nine need two threads and are skipped in a second run with one, one needs perf events), and 5 are timing programs that run by hand only. A part of it: `ctest --preset release -L cuda` (labels: `cuda`, `programs`, `python`, `vec`, `dense`, ...).

## A CUDA program

<!-- example: saxpy.cu -->
```cpp
#include <cuda_runtime.h>

#include <cstdio>
#include <vector>

__global__ void saxpy(float a, const float* x, float* y, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) y[i] = a * x[i] + y[i];
}

int main() {
  const int n = 1000000;
  std::vector<float> x(n), y(n, 1.0f);
  for (int i = 0; i < n; i++) x[i] = float(i % 1000);

  float *dx, *dy;
  cudaMalloc(&dx, n * sizeof(float));
  cudaMalloc(&dy, n * sizeof(float));
  cudaMemcpy(dx, x.data(), n * sizeof(float), cudaMemcpyHostToDevice);
  cudaMemcpy(dy, y.data(), n * sizeof(float), cudaMemcpyHostToDevice);
  saxpy<<<(n + 255) / 256, 256>>>(2.0f, dx, dy, n);
  cudaMemcpy(y.data(), dy, n * sizeof(float), cudaMemcpyDeviceToHost);

  printf("y[0] = %g, y[999] = %g, %s\n", y[0], y[999], cudaGetErrorString(cudaGetLastError()));
}
```

```
build/release/toolkit/bin/gwcc saxpy.cu -o saxpy && ./saxpy
```

prints `y[0] = 1, y[999] = 1999, no error`. `gwcc` accepts nvcc's usual options and is also installed under the names `nvcc`, `ptxas` and `fatbinary`.
`toolkit/examples` has 12 programs that check their own results. CMake projects and installation: [toolkit/README.md](toolkit/README.md).

## A Python program

<!-- example: saxpy.py -->
```python
import numpy as np
import ghostwarp as gw

@gw.kernel
def saxpy(a: gw.f32, x: gw.ptr(gw.f32), y: gw.ptr(gw.f32)):
    i = gw.global_id(0)
    y[i] = a * x[i] + y[i]

x = gw.array(np.arange(8, dtype="f4"))
y = gw.array(np.ones(8, dtype="f4"))
saxpy(2.0, x, y, dim=8)
print(y.numpy())
```

```
PYTHONPATH=build/release/python python3 saxpy.py
```

prints `[ 1.  3.  5.  7.  9. 11. 13. 15.]`. `gw.ptx(source)` and `gw.cuda(source)` load kernels from PTX and CUDA C++. Larger examples: `python/examples`.

## Results

Programs from `toolkit/examples` with larger inputs, and a DFT and tiny kernels written for this table, on 4 cores of a 2.1 GHz Xeon with AVX-512 and AMX (a virtual machine). Medians of five rounds, except where
marked. "Tuned OpenMP" is hand-written AVX-512 code for the same task on 4 threads. "pocl" runs the same kernel as OpenCL, with its faster driver.
Every result was checked. `*` marks programs where ghostwarp replaced the kernel by a library algorithm: that is work avoided, not kernel throughput.

| program | ghostwarp, default | with both settings below | pocl | tuned OpenMP | best library | default against the best of these |
|---|---|---|---|---|---|---|
| bitonic sort, 2^20 integers `*` | **2.16 ms** | | 108 ms | 5.73 ms | NumPy 3.85 ms (1 thread) | **1.8x faster** |
| Jacobi stencil, 4096², 100 launches | **88.7 ms** | | 891 ms | 123 ms (tiled in time by hand) | none tried | **1.4x faster** |
| one empty launch and a sync | **37 ns** | | 593 ns | | | **16x faster** |
| one launch of 256 threads and a sync | **521 ns** | | 833 ns | | | **1.6x faster** |
| 1000 empty launches, one sync, each | 532 ns | | 549 ns | | | equal |
| Mandelbrot, 1920x1080, fp64 | 30.8 ms | | 376 ms | 31.3 ms | | equal, ranges overlap |
| n-body, 16384 bodies | 31.7 ms | 19.2 ms `*` with `GW_CONTRACT=all` | 169 ms | 15.4 ms | | 2.1x slower |
| scan, 2^24 integers | 6.69 ms | 6.73 ms, 43.5 ms in one round | | 1.84 ms | TBB 2.31 ms | 3.6x slower |
| scan, 2^18 integers | 151 us, 487 us in one round | | | 13.9 us | TBB 42.9 us | 11x slower |
| histogram, shared memory, 64 MiB | 29.7 ms | | 130 ms | 5.99 ms | | 5.0x slower |
| matrix product with shared tiles, n=1024 | 18.3 ms | | | 4.45 ms | OpenBLAS 3.67 ms | 5.0x slower |
| reduction, 2^26 integers | 29.2 ms | | | 5.02 ms | TBB 5.77 ms | 5.8x slower |
| matrix product, naive, n=1024 | 62.8 ms (one round) | 4.40 ms `*` | 659 ms | 4.45 ms | OpenBLAS 3.67 ms | 17x slower |
| matrix product, naive, n=512 | 9.00 ms | 0.784 ms `*` | 41.3 ms | 0.533 ms | oneDNN 0.449 ms | 20x slower |
| 1000 launches of 256 threads, one sync, each | 16.7 us | | 799 ns | | | 21x slower |
| histogram, global atomics, 64 MiB | 1.16 s | 6.90 ms `*` | | 5.99 ms | | **190x slower** |
| DFT from the definition, n=8192 | 12.4 ms | 43.0 us `*` with `GW_CONTRACT=spectral` | 788 ms | 7.39 ms | FFTW 49.2 us (1 thread) | **250x slower** |

The settings are `GW_BACKEND=wfv GW_PROFILE=1`, always measured together. An empty cell in their column means that they make no clear difference (for the launch rows:
not measured), elsewhere that there is no such competitor or it was not measured. No stencil compiler was tried for the Jacobi loop. The first run in a new process also pays for
compiling the kernel: 2.22 ms in all for the empty one, 242 ms for Jacobi, 171 ms for the sort, 249 ms for the naive matrix product with n=512.

To reproduce the table (about 9 minutes; needs OpenBLAS, oneDNN, FFTW, TBB and OpenCL with pocl):

```
tools/cpu-lock shared cmake --build --preset release
python3 bench/headline.py -o results.json --rounds 5 --seconds 0.25
python3 bench/headline.py --table results.json
```

The raw numbers are in `bench/results/headline.json`: `python3 bench/headline.py --table bench/results/headline.json`.

### About very large factors

ghostwarp is **not** 1000 times faster than every alternative, and it cannot be. Where a good library already does the minimum work, nothing is left to remove: every
product of a matrix multiplication has to be formed, every key of a sort has to be read and moved, and OpenBLAS, FFTW or a good sort already do that near the
speed of the hardware. With the better of the two columns, the whole programs above run between 1.8x faster and 11x slower than their best competitor.

Very large factors are real in one situation: **against something that runs the same launches one by one as written**, when the program asks for far more work than its
result needs. They come from removed work, never from faster arithmetic, and whoever calls the right library gets the same speed.

| program | factor | against | why |
|---|---|---|---|
| DFT from the definition, n=8192, `GW_CONTRACT=spectral` | about 18,000x | pocl running the kernel | n² sums become an FFT. Against FFTW: about equal |
| naive matrix product, n=1024, with the two settings | 150x | pocl running the kernel | three loops become a blocked product. Against OpenBLAS: 1.2x slower |
| bitonic sort, 2^20 | 50x | pocl running the 210 launches | the network is recognised and replaced by a sort |

[docs/research/thousandx.md](docs/research/thousandx.md) summarises a survey of 55 kinds of programs: where a factor of 1000 exists, against what, and where it cannot.

No GPU was run. Bounds computed from data sheets (printed by `headline.py --table`) let current GPUs run every program of the table except tiny launches faster than
ghostwarp does by default. Only the smallest GPU of the list, a GTX 1650, is held to more time than ghostwarp needs for the Jacobi loop and the sort.

## How it works

1. **Front end.** `gwcc` lets clang split a CUDA program into host code and PTX. When a kernel is first used, its PTX is translated to LLVM IR for one thread.
2. **Vectoriser.** That code is widened so that one AVX-512 register holds the same variable of 16 threads. Mask registers play the role of the execution mask,
   shared memory lives in the L2 cache, and barriers disappear where a whole block fits into one call. Several variants are compiled and raced on parts of real launches.
3. **Planner.** Launches may wait in a log for a moment. The planner computes from addresses which bytes each launch reads and writes, and rewrites the
   waiting launches if it can prove that memory ends up the same. Its passes: `elide` (drop launches whose results nobody can see), `lift` (recognise matrix products,
   histograms, transposes, moving sums, DFTs, n-body sums and sorting networks, and call a library routine), `time-tile` (run a stencil loop tile by tile through many
   launches), `loops`, `fuse` (run dependent launches together, piece by piece in the cache) and `place` (streaming stores).
4. **Runtime.** One thread pool, one memory arena, one log of operations. A tiny launch is a direct call into compiled code on the calling thread.
5. **Fallback.** What the vectoriser refuses runs one thread at a time, and what that refuses runs in an interpreter. The plain path is always there, and `GW_CHECK=1` compares
   every rewrite with it.

The details are in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). Ideas that were tried and measured, most of them not in the engine, are in [docs/research](docs/research/README.md).

## Accuracy: exact by default

By default every PTX instruction is rounded on its own, as written, and programs without data races or order-dependent atomics give the same bits with every thread count,
instruction set and optimisation. Library functions such as `expf` are ghostwarp's own, so their last bits can differ from NVIDIA's.
Anything that changes bits must be allowed by name, with `GW_CONTRACT=name,name` or per launch in the C API (`include/ghostwarp/ghostwarp.h`):

| name | allows |
|---|---|
| `fma` | fusing a multiplication and an addition that the program did not mark. (gwcc fuses in the compiler by default, like nvcc; `-fmad=false` turns that off) |
| `approx` | faster math functions within the error bounds of the CUDA guide |
| `ftz` | treating fp32 denormals as zero. They are slow on a CPU; the engine warns when a kernel meets them |
| `reassoc` | reordering floating-point sums |
| `algebraic` | identities of real arithmetic, such as moving sums |
| `spectral` | FFTs in place of sums |
| `tolerance` | approximations with a known error. Today: fast reciprocal square roots in recognised n-body sums |
| `fp32faithful`, `bf16` | matrix products in narrower number formats. In the C++ library (`include/ghostwarp/dense.h`) only; CUDA programs do not reach them yet |
| `all` | all of the above |

Launch reports (`GW_PROFILE=1`) say which of these a launch really used, and count skipped threads separately.

## Known problems

- **A launch that finds the machine idle starts at once and skips the planner.** So a program that waits after every launch does not get the library replacements of
  `lift`. Seen with the global-atomics histogram (170 times slower than with them) and the naive matrix product (11 to 14 times). `GW_PROFILE=1` avoids it, because reports send every
  launch through the planner.
- Many small dependent launches in a row cost more than the same launches with a sync after each.
- `dlclose` of a library with CUDA code can stall for about 50 seconds if its launches are pending and not compiled yet. Call `cudaDeviceSynchronize` first.
- `GW_CHECK=1` stops a correct program that copies structs with padding, because it compares the padding bytes too.
- CMake accepts `nvcc`/`gwcc` as `CMAKE_CUDA_COMPILER` only with extra options; clang works (see toolkit/README.md).

## Not supported

Missing runtime calls return `cudaErrorNotSupported` and name themselves on stderr.

- Textures, surfaces, CUDA arrays, cooperative launches, launching kernels from kernels, memory pools, events between processes.
- cuBLAS and cuRAND, Thrust and CUB (not tried), and the headers `cuComplex.h`, `cuda_fp16.h`, `cuda_bf16.h`, `math_constants.h`, `cooperative_groups.h`, `nvToolsExt.h`. An FFT library with
  cuFFT's interface is built (`src/fft`) but is not part of the toolkit directory's headers or of the installation.
- Programs without PTX: ELF cubins and zstd-compressed fat binaries cannot be read. Binaries made by NVIDIA's tools were not tested.
- Python: arithmetic on device arrays (`x + y`), DLPack, streams and events, packaging for pip; inside kernels, calls to other functions, printf and warp operations.
- Two answers differ from a real driver: `cudaStreamPerThread` is the default stream, and `cuPointerGetAttribute` calls pinned or managed memory that came from the
  runtime API device memory.
- Batched products, convolution, attention and the language model interface (`include/ghostwarp/llm.h`) are declared but return "not implemented".

## Limits

- **Processor:** x86-64 with AVX2 at least. AVX-512 is what it is made for; time tiling with vector tiles needs it. AMX is used for integer and narrow-format matrix products if present.
  Lower instruction sets were tested only by restricting them (`GW_ISA=avx2`) on the machine above. No AMD processor and no larger machine was tried.
- **System:** Linux only. All devices reported with `GW_DEVICES` share one pool and one memory.
- **Memory:** device memory is ordinary RAM, at most 75 % of it (`GW_MEM_LIMIT`).
- Compiled code is cached in `~/.cache/ghostwarp` (`GW_CACHE=off` disables it). The environment variables are listed in `src/base/env.h`; three more, for
  debugging, are read elsewhere (`GW_GWCC`, `GW_VEC_DUMP`, `GW_VEC_GUARD_COST`).

## License

See [LICENSE](LICENSE).
