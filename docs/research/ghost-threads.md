# Ghost threads: run the kernel on intervals first

> Prototype result, not part of the engine. All gains are skipped work.

From a kernel with one hot loop, the compiler derives a twin in which every value is an interval. One run of the twin stands for a box of threads and 16 iterations, and it proves which iterations cannot
change the result: a cutoff is never passed, a term is exactly zero, a distance is worse than one already found, a term is below half a unit in the last place of the sum. Only the rest runs, in the original order.

| program | brute force, tuned by hand | warm launch | iterations left |
|---|---|---|---|
| cutoff force, 64,000 atoms | 158.6 ms | 10.4 ms (15x) | 0.4 % |
| 512x512 rays against 20,000 triangles | 598 ms | 45.9 ms (13x) | 0.7 % |
| volume rendering, 256³ | 89.1 ms | 31.1 ms (2.9x) | 3.3 % |
| k-means in 3-D, 1M points, 1024 centres | 39.1 ms | 15.0 ms (2.6x) | 2.9 % |
| k-means in 16-D | 11.6 ms | 13.4 ms (slower) | not used |

- Bit-identical in every benchmark and in 26,612 fuzzed launches.
- The goal of 10x on 3 of 5 programs was missed: 2 of 5.
- Rounding to nearest is monotone, so intervals computed with the same operations contain every possible result. `expf` is not monotone; a sweep over all inputs showed that it is off by at most one unit.
- A cell list or a search tree written by hand is still faster. When nothing can be skipped, the first launch pays up to 25 %.
