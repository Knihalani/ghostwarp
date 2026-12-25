# Time tiling

> In the engine as the pass `time-tile`: tiles through unmodified kernels, vector tiles in 2-D, and skipping of regions that do not change. The bit-plane version for cellular automata, the
> 3-D engine and the FFT route were prototypes and are not part of the engine. The numbers below are the prototype's.

A loop `for (k < N) { launch(a -> b); swap(a, b); }` reads and writes the whole grid once per launch, so memory bandwidth limits it. If the launches wait until somebody looks at the
result, the engine can cut space and time into tiles and advance a small region through many launches while it stays in the cache. With *temporal vectors*, the 16 lanes
of a register are different launches of neighbouring rows: one load and one store per column for 32 updates.

| kernel, grid | tiled, Gcell/s | plain launches | bound of a T4 for the loop as written |
|---|---|---|---|
| 5-point Jacobi, 8192², 1024 launches | 39.7 (28.9 to 52.0) | 4.2 to 4.6 | 40 |
| 9-point box, 8192², 1024 launches | 21.6 (17.6 to 24.6) | 4.5 to 4.9 | 40 |
| 7-point heat in 3-D, 512³, 256 launches | 12.6 (10.2 to 13.4) | 2.0 to 3.8 | 40 |
| Game of Life on bytes, as bit planes, 8192² | 442 (215 to 639) | 9 to 46 | 160 |

- Exact: both buffers were compared bit by bit; 5,422 random programs of the final version and 20,744 for the general tiles, no mismatch.
- A GPU program rewritten for time tiling is faster than any of this. The point is that the user does not have to rewrite anything.
- **Denormals** matter. A field that spreads into zeros carries a front of denormals, and each vector operation on them costs about 150 cycles. Scaling the grid
  avoids them without changing a bit for linear kernels.
- The FFT route (`spectral`) computes 1000 steps of a constant-coefficient stencil in 84 ms on 8192², with a smaller error than the launches in most tests, but not the same bits.

Did not work: tiles deeper than 32 launches, two rows per call, temporal vectors in 3-D (the planes do not fit the caches), so 3-D stays 3 to 4 times below the T4 bound.
