# Where a factor of 1000 exists

> A survey, not a feature. Most of the plans below were written by hand and are not part of the engine.

55 kinds of programs were examined, each against three opponents: **E**, something that runs the same launches one by one (tuned OpenMP, pocl with its better driver); **B**, the best
library for the task; and **B\***, a person who restructures the program around the same insight.

## Result

1. Nothing beats every alternative 1000 times at doing the same work. Where a good library already does the minimum work, the honest factor is 1 to 6.
2. 1000x against **E** is real for whole families of programs. It always comes from removed work, never from faster arithmetic.
3. Against **B**, only one family has a credible factor above 100: the data hardly changed since the last run, and the engine saw which bytes were written while a library
   has to read them all. Against **B\*** the factor is 1 to 3 for every program examined.

## Where it exists, against the launches as written

| program | factor | against the best library | basis |
|---|---|---|---|
| DFT from the definition, 2^20 points | 112,000x | 1.8x | measured, slow side scaled from a part |
| brute-force knapsack, 30 items | 4,502x | at most 1x (textbook dynamic programming) | measured |
| equality join by double loop, 4M x 4M | 1,730x to 2,180x | 1x (radix join) | plan measured, slow side computed |
| shortest paths by Floyd-Warshall on a sparse graph, n=16384 | 1,413x | 7.9x (one bucket search per source) | plan measured, slow side scaled |
| regression by gradient descent, 10^7 x 32, 10,000 epochs | 4,767x against fused launches | 1x (normal equations) | epochs multiplied up |
| heat equation with constant coefficients, 8,000 steps | 890x to 1,135x | 1x (one FFT) | partly computed; needs a relaxed contract |
| histogram of a 1 GiB table after 10 changed rows | 1,570x | 225x | computed from measured parts |

## Where it cannot exist

| program | best factor found | reason |
|---|---|---|
| matrix product | 1.1x over OpenBLAS exact, 2.0x to 2.3x with AMX digits | all n³ products must be formed |
| LU and other factorisations | at most 2x over a library (estimate) | same |
| one sort or one histogram | 28x over bitonic launches; library 1.5x to 5x (estimates) | every key must be read |
| all-pairs gravity, exact bits | 1.8x | no pair may be dropped |
| wave equation, lattice Boltzmann, fluid flow | 7x to 10x over the launches | every step changes every cell |
| conjugate gradients | 10x per iteration over the launches, 2x over a library | each step needs a product with new data |
| language model with a cache | 3.3x over a CPU engine, 9x when editing text | every token reads all weights |
| serial recurrences with input | 22x | one dependent chain |

## Corrections worth remembering

- An early claim that launches are 12,000 times cheaper than in pocl used pocl's thread-pool driver. Against its single-thread driver the factor is about 87.
- A cutoff force was expected to reach 1000x at 2^20 bodies. A tuned plan measured 180x to 198x, and 373x at 2^21.
- Factors against slow opponents are cheap. Each one needs the best opponent next to it.
