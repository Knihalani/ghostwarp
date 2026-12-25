# Where a CPU beats the bound of a GPU

> Prototype result, not part of the engine. These are engines written by hand for kernels of these kinds.

A GPU needs thousands of independent threads. Where a program is one dependent chain, or asks the host after every step, a CPU core wins. GPU columns are bounds from data sheets or published launch costs;
no GPU was run.

| program | CPU, median | bound for a T4 or published GPU figure | remark |
|---|---|---|---|
| one chain of SHA-256 hashes, 1 core | 21.5 MH/s | at most 2.07 MH/s | thousands of chains belong on a GPU |
| one scrypt hash, N=2^14, 1 core | 18.5 ms | at least 129 ms | the same |
| small policy network and simulator step | 270 ns | 3.70 us for an empty launch on A100 | a GPU wins if the simulator moves to it |
| fp64 matrix product through AMX integers, n=8192 | 556 GFLOPS | 254 GFLOPS from fp64 units | the same trick on an RTX 4090 reaches 9.81 TFLOPS (published) |
| conjugate gradients, 256 unknowns | 0.137 us per step | 7.5 us, two launches on A100 | an expert's GPU kernel is estimated at 0.80 us |
| conjugate gradients, 1M unknowns | 672 us per step | 427 to 437 us | the CPU loses |
| breadth-first search on the US road network | 65 ms | V100 74 ms, H200 41 ms, both published | parity at best |

The fp64 product is more accurate than MKL with 15 moduli and 1.7 times as fast, but it does not give the bits of any other library.

Did not work: merging several steps of conjugate gradients (1.1 to 1.4 times faster at best, and rounding costs iterations).
