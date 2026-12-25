# ghostwarp

ghostwarp runs GPU programs on an x86-64 CPU. It takes CUDA C++, PTX and kernels written as Python functions, compiles them for the vector units of the
processor, and runs them behind the usual CUDA calls. No GPU and no NVIDIA software is needed. The headers, the runtime library and the compiler driver are its own.

What to expect, in short:

- It runs ordinary CUDA programs correctly. The tests hold about 100 kernels in the style of tutorials, Rodinia, PolyBench and SHOC. Without fused multiply-add
  they give the same bits as the same source compiled as plain C++, except after functions such as `exp`; with it they stay within stated tolerances.
- On six of the seven programs measured on both, it is 4 to 49 times faster by default than pocl, a common way to run GPU kernels on a CPU.
- **In this release some kernels are very slow by default**, a naive matrix product among them. See [Known problems](#known-problems) for the two settings that avoid it.
- A real GPU is faster on most compute-heavy programs. Nothing here was compared with one.

## Build

Needed: Linux on x86-64, CMake 3.25+, Ninja, clang and LLVM 18.1 with development files, lld, GoogleTest, Python 3.11+ with NumPy and development files.
Built and tested on Ubuntu 24.04 with clang 18.1.3, CMake 3.28 and Python 3.13.

```
cmake --preset release
cmake --build --preset release
ctest --preset release
```

The build took 4 minutes on 4 cores, and the full test run takes several more. A part of it: `ctest --preset release -L cuda` (labels: `cuda`, `programs`, `python`, `vec`, `dense`, ...).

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
`toolkit/examples` has 13 programs that check their own results. CMake projects and installation: [toolkit/README.md](toolkit/README.md).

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
| Jacobi stencil, 4096², 100 launches | **91.1 ms** | | 872 ms | 122 ms (tiled in time by hand) | | **1.34x faster** |
| bitonic sort, 2^20 integers `*` | **2.23 ms** | | 110 ms | 5.66 ms | NumPy 3.82 ms (1 thread) | **1.7x faster** |
| one empty launch and a sync | **36.5 ns** | | 583 ns | | | **16x faster** |
| one launch of 256 threads and a sync | **507 ns** | | 826 ns | | | **1.6x faster** |
| 1000 empty launches, one sync, each | 530 ns | | 563 ns | | | equal |
| Mandelbrot, 1920x1080, fp64 | 37.3 ms | 29.2 ms | 379 ms | 31.3 ms | | 1.2x slower, ranges overlap |
| n-body, 16384 bodies | 31.5 ms | 19.3 ms `*` with `GW_CONTRACT=all` | 169 ms | 15.3 ms | | 2.1x slower |
| scan, 2^24 integers | 7.18 ms | 44 ms, unstable | | 1.82 ms | TBB 2.44 ms | 3.9x slower |
| scan, 2^18 integers | 169 us | | | 13.3 us | TBB 42.8 us | 13x slower |
| histogram, shared memory, 64 MiB | 30.1 ms | | 129 ms | 6.04 ms | | 5.0x slower |
| matrix product with shared tiles, n=1024 | 18.2 ms | | | 4.48 ms | OpenBLAS 3.57 ms | 5.1x slower |
| 1000 launches of 256 threads, one sync, each | 16.3 us | | 799 ns | | | 20x slower |
| DFT from the definition, n=8192 | 26.0 ms | 12.1 ms; 41.9 us `*` with `GW_CONTRACT=spectral` | 792 ms | 7.30 ms | FFTW 49.3 us | 530x slower |
| reduction, 2^26 integers | 1.02 s | 29.4 ms | | 5.45 ms | TBB 6.61 ms | **187x slower** |
| histogram, global atomics, 64 MiB | 1.18 s | 6.95 ms `*` | | 6.04 ms | | **196x slower** |
| matrix product, naive, n=512 | 918 ms | 0.763 ms `*` | 40.6 ms | 0.536 ms | oneDNN 0.435 ms | **2100x slower** |
| matrix product, naive, n=1024 | 8.84 s (one run) | 4.36 ms `*` | 652 ms | 4.48 ms | OpenBLAS 3.57 ms | **2500x slower** |

The settings are `GW_BACKEND=wfv GW_PROFILE=1`, always measured together. An empty cell in their column means that they make no clear difference (for the launch rows:
not measured), elsewhere that there is no such competitor or it was not measured. The first run in a new process also pays for compiling the kernel: 2.25 ms in all for the empty one, 233 ms for
Jacobi, 171 ms for the sort, 3.24 s for the DFT with default settings.

To reproduce the table (about 12 minutes; needs OpenBLAS, oneDNN, FFTW, TBB and OpenCL with pocl):

```
tools/cpu-lock shared cmake --build --preset release
python3 bench/headline.py -o results.json --rounds 5 --seconds 0.25
python3 bench/headline.py --table results.json
```

The raw numbers are in `bench/results/headline.json`: `python3 bench/headline.py --table bench/results/headline.json`.

### About very large factors

ghostwarp is **not** 1000 times faster than every alternative, and it cannot be. Where a good library already does the minimum work, nothing is left to remove: every
product of a matrix multiplication has to be formed, every key of a sort has to be read and moved, and OpenBLAS, FFTW or a good sort already do that near the
speed of the hardware. With the better of the two settings, the whole programs above run between 1.7x faster and 13x slower than their best competitor.

Very large factors are real in one situation: **against something that runs the same launches one by one as written**, when the program asks for far more work than its
result needs. They come from removed work, never from faster arithmetic, and whoever calls the right library gets the same speed.

| program | factor | against | why |
|---|---|---|---|
| DFT from the definition, n=8192, `GW_CONTRACT=spectral` | about 19,000x | pocl running the kernel | n² sums become an FFT. Against FFTW: about equal |
| naive matrix product, n=1024, with the two settings | 150x | pocl running the kernel | three loops become a blocked product. Against OpenBLAS: 1.2x slower |
| bitonic sort, 2^20 | 49x | pocl running the 210 launches | the network is recognised and replaced by a sort |

[docs/research/thousandx.md](docs/research/thousandx.md) summarises a survey of 55 kinds of programs: where a factor of 1000 exists, against what, and where it cannot.

No GPU was run. Bounds computed from data sheets (printed by `headline.py --table`) put current GPUs well ahead on matrix products, n-body, Mandelbrot and histograms.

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

- **Some kernels with long loops stay in the interpreter**, 35 to 2000 times slower than with the two settings of the table. Seen with the naive matrix product and the
  reduction. Probable cause: the time estimate for the interpreter ignores how often loops run. `GW_BACKEND=wfv` avoids it.
- **A launch that finds the machine idle starts at once and skips the planner.** So a program that waits after every launch does not get the library replacements of
  `lift`. Seen with the global-atomics histogram and the matrix product. `GW_PROFILE=1` avoids it, because reports send every launch through the planner.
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
- Compiled code is cached in `~/.cache/ghostwarp` (`GW_CACHE=off` disables it). All environment variables are listed in `src/base/env.h`.

## License

See [LICENSE](LICENSE).
