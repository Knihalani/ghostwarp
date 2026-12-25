# Exact integer work on AMX tiles

> Prototype result, not part of the engine, except for exact 8-bit and 32-bit integer matrix products, which the library `dense.h` has in an implementation of its own.

AMX multiplies 8-bit integers and adds exactly in 32 bits. Larger integers are split into 8-bit limbs. Everything below is exact and was compared with other exact code.

| workload | AMX | best other CPU code | gain |
|---|---|---|---|
| 61x61 convolution, int8, 2048x4096 | 5.60 ms | fp64 FFT 18.1 ms | 3.2x |
| the same on fp32 data that holds integers | 9.14 ms | OpenCV 25.2 ms | 2.8x |
| uint32 matrix product, n=2048 | 22.3 ms | AVX-512 48.8 ms | 2.2x |
| product modulo a 31-bit prime, n=2048 | 35.2 ms | AVX-512 110 ms | 3.1x |
| nearest neighbours, int8, 1M x 128, 1024 queries | 37.8 ms | AVX-512 107.5 ms | 2.8x |
| the same with an exact pruning index, clustered data | 7.83 ms | AMX without pruning 46.5 ms | 5.9x, after 2.7 s to build |

The fp32 convolution is safe only if every partial sum is an integer below 2^24, which can be checked from the weights once.

It does **not** reach a T4 on any of these rows once its integer units or an FFT are counted. Did not work: FFTs in bf16 tiles, dense triangle counting, pruning on data without clusters.
