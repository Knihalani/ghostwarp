# Matrix products above the fp32 peak

> The library (`dense.h`, `FP32_FAITHFUL_INT8` and `FP32_FAITHFUL_BF16X3`) has its own implementation of the idea. CUDA programs cannot reach it yet, and it treats outliers differently from the
> prototype described here: it falls back to fp32 or bf16 where the prototype corrects them in fp64. The numbers are the prototype's.

An fp32 number is split into three signed 8-bit digits per row and column scale. The AMX units multiply the digits exactly, and the sums are combined in fp64 and rounded once. The error is that of an fp32
product or better, but the bits differ.

| 4096³, 4 cores, fp32 in and out, best / median | TFLOPS |
|---|---|
| int8 digits, uniform data | 1.44 / 1.31 |
| int8 digits, normal data | 1.42 / 1.35 |
| three bf16 parts | 0.98 / 0.92 |
| OpenBLAS sgemm | 0.67 / 0.64 |
| fp32 peak of the processor | 0.72 |

- The goal of 2.5 TFLOPS was **not met**. The gain is about 2x.
- Fixed point is relative to the largest value of a row, so outliers ruin it: without a guard the error was worse than sgemm's on 7 of 12 distributions. With the guard it was below sgemm's
  on all 12. Data with heavy tails goes to the bf16 route.
- A T4 is bounded at 17 ms for this product, the prototype needs about 93 ms.

Did not work: Strassen on digits (no bits left), a five-product Karatsuba scheme (twice the error), exact correction of more than about 0.4 % outliers.
