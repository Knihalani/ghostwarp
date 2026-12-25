# ghostwarp

ghostwarp runs GPU programs on an x86-64 CPU. It takes CUDA C++, PTX and kernels written as Python functions, compiles them for the vector units of the
processor, and runs them behind the usual CUDA calls. No GPU and no NVIDIA software is needed. The headers, the runtime library and the compiler driver are its own.

What to expect, in short:

- It runs the ordinary CUDA programs of its tests correctly. They hold about 100 kernels in the style of tutorials, Rodinia, PolyBench and SHOC. Without fused multiply-add
  they give the same bits as the same source compiled as plain C++, except after functions such as `exp`; with it they stay within stated tolerances.
- On the seven programs measured on both, it is 4 to 155 times faster than pocl, a common way to run GPU kernels on a CPU. Two of them, the sort (52 times) and the naive matrix product
  (53 and 155 times), are replaced by library algorithms; the kernels that really run are 4 to 64 times faster.
- Tuned CPU code and good libraries are still faster on most of the programs measured: 1.1 to 7.5 times, and 262 times for a Fourier sum written as a double loop,
  unless ghostwarp is allowed to use an FFT for it.
- A real GPU is faster on most compute-heavy programs. Nothing here was compared with one.

## Build

Needed: Linux on x86-64, CMake 3.25+, Ninja, clang and LLVM 18.1 with development files, lld, GoogleTest, Python 3.11+ with NumPy and development files.
Built and tested on Ubuntu 24.04 with clang 18.1.3, CMake 3.28 and Python 3.13.

```
cmake --preset release
cmake --build --preset release
ctest --preset release
```

The build takes about 17 minutes of processor time, 6 to 7 minutes with the 3 jobs of the preset. The full test run took 4 to 5 minutes. Of 934 tests, 916 passed, none failed, 13 were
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

| program | ghostwarp | pocl | tuned OpenMP | best library | against the best of these |
|---|---|---|---|---|---|
| 1000 launches of 256 threads, one sync, each | **45 ns** | 724 ns | | | **16x faster** |
| one empty launch and a sync | **34 ns** | 526 ns | | | **16x faster** |
| bitonic sort, 2^20 integers `*` | **1.91 ms** | 99.9 ms | 5.00 ms | NumPy 3.42 ms (1 thread) | **1.8x faster** |
| one launch of 256 threads and a sync | **457 ns** | 751 ns | | | **1.6x faster** |
| Jacobi stencil, 4096², 100 launches | **82.0 ms** | 803 ms | 100 ms (tiled in time by hand) | none tried | **1.2x faster** |
| 1000 empty launches, one sync, each | 461 ns | 502 ns | | | 1.1x faster |
| Mandelbrot, 1920x1080, fp64 | 27.1 ms, 32.9 ms in one round | 334 ms | 27.7 ms | | equal, ranges overlap |
| histogram, global atomics, 64 MiB `*` | 6.03 ms | | 5.32 ms | | 1.1x slower |
| matrix product, naive, n=1024 `*` | 3.95 ms | 612 ms | 3.99 ms | OpenBLAS 3.21 ms | 1.2x slower |
| matrix product, naive, n=512 `*` | 697 us; 532 us with `GW_CONTRACT=all` | 36.8 ms | 468 us | oneDNN 396 us | 1.8x slower |
| n-body, 16384 bodies | 28.2 ms; 16.9 ms `*` with `GW_CONTRACT=all` | 149 ms | 13.7 ms | | 2.1x slower |
| scan, 2^24 integers | 5.91 ms | | 1.70 ms | TBB 2.07 ms | 3.5x slower |
| histogram, shared memory, 64 MiB | 26.5 ms | 115 ms | 5.32 ms | | 5.0x slower |
| matrix product with shared tiles, n=1024 | 17.3 ms | | 3.99 ms | OpenBLAS 3.21 ms | 5.4x slower |
| reduction, 2^26 integers | 26.3 ms | | 3.76 ms | TBB 4.40 ms | 7.0x slower |
| scan, 2^18 integers | 90.8 us | | 12.1 us | TBB 39.2 us | 7.5x slower |
| DFT from the definition, n=8192 | 11.0 ms; 37.7 us `*` with `GW_CONTRACT=spectral` | 700 ms | 6.48 ms | FFTW 42.0 us (1 thread) | **262x slower**; about equal with the setting |

`GW_CONTRACT` allows results that differ in the last bits, see [Accuracy](#accuracy-exact-by-default); everything else in the table is the default. An empty cell means that there is no such
competitor or that it was not measured. No stencil compiler was tried for the Jacobi loop. The first run in a new process also pays for compiling the kernel, and runs it as written
until its replacement is known: 2.1 ms in all for the empty one, 219 ms for Jacobi, 153 ms for the sort, 221 ms for the naive matrix products, 1.12 s for the histogram with global atomics.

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
speed of the hardware. By default the whole programs above, except the DFT, run between 1.8x faster and 7.5x slower than their best competitor.

Very large factors are real in one situation: **against something that runs the same launches one by one as written**, when the program asks for far more work than its
result needs. They come from removed work, never from faster arithmetic, and whoever calls the right library gets the same speed.

| program | factor | against | why |
|---|---|---|---|
| DFT from the definition, n=8192, `GW_CONTRACT=spectral` | about 18,500x | pocl running the kernel | n² sums become an FFT. Against FFTW: about equal |
| naive matrix product, n=1024 | 155x | pocl running the kernel | three loops become a blocked product. Against OpenBLAS: 1.2x slower |
| bitonic sort, 2^20 | 52x | pocl running the 210 launches | the network is recognised and replaced by a sort |

[docs/research/thousandx.md](docs/research/thousandx.md) summarises a survey of 55 kinds of programs: where a factor of 1000 exists, against what, and where it cannot.

No GPU was run. Bounds computed from data sheets (printed by `headline.py --table`) let current GPUs run every program of the table except tiny launches faster than
ghostwarp does. Only the smallest GPU of the list, a GTX 1650, is held to more time than ghostwarp needs for the Jacobi loop and the sort.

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

- The first launch of a kernel usually runs as written, while its analysis goes on beside it. The engine waits for the analysis only if it knows that the launch takes more than a tenth of a
  second; for a large unrolled kernel that wait was 0.4 seconds, once. So a program that launches a replaceable kernel once often gains nothing from it.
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
