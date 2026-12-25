# Entropy memory: data with little information

> Prototype result, not part of the engine. **It does not work as a general mechanism.**

The idea: if a buffer holds only a few distinct values or patterns, compile them into the code and do not read the buffer. A test with a limit fixed in advance decided: at least 20 % of 38 memory-bound programs should profit. **3 of 38 did (8 %)**, and
5 of 38 after one redesign. On average only 26 % of the traffic of these programs is data that never changes, and for half of them it is none.

Four kinds of kernel remain where it helps:

| program | prototype | best other CPU code | gain |
|---|---|---|---|
| sparse product, 5-point matrix with constant coefficients | 0.72 ms | MKL 6.18 ms | 8.6x |
| sparse product, 27-point matrix | 1.04 ms | MKL 5.79 ms | 3.8x to 5.6x |
| colour pipeline of 8 launches on 8-bit images | 1.30 ms | hand-written table 7.54 ms | 5.8x |
| interpreter kernel with 16 fixed programs | 6.25 ms | batch interpreter 29.4 ms | 4.7x |

- The target of 10x was reached by none. All gains are skipped reads, not throughput.
- 7,501 launches agreed with a reference interpreter. The plan is only as safe as the tracking of writes to the buffers it was specialised on.
- Random sparse matrices, measured fp32 data and stencils gain nothing, and scanning data that changes costs as much as reading it.
