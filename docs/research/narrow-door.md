# Narrow door: exact bits from approximate arithmetic

> Prototype result, not part of the engine. All gains are skipped work.

Many kernels compute a long fp32 sum and then store something small: a pixel of 8 bits, a yes or no, the index of a minimum. The prototype computes the sum by a cheap route with a proven error radius. If both ends of the
interval give the same small output, that is the output. The few elements in doubt are computed again with the original operations.

| program | tuned baseline | with the door | computed again |
|---|---|---|---|
| Gaussian blur 31x31, 4K image | 36.7 ms | 8.27 ms (4.4x) | 0.7 % |
| density map of 2,048 points | 184 ms | 27.3 ms (6.7x) | 0.35 % |
| nearest neighbour, 1,024 x 131,072 x 128 | 100.8 ms | 8.31 ms (12x) | 0.03 % |
| k-means, 1M x 256 x 32, from the second step on | 73.7 ms | 19.7 ms (3.7x) | 0.16 % |

- 52.6 MB of fuzzed output without a wrong byte. With the radius forced to zero, the same test finds thousands.
- The goal of 5x on 4 of 6 programs was **missed**.
- **Few programs have the shape.** Of 218 kernels in the project's own test collections, none does. All programs above were written for this test.
- Neural networks are out of reach: the proven error grows 5 to 16 times per layer.
