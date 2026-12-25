# Launch powers: the n-th launch without the ones before it

> Prototype result, not part of the engine. All gains are skipped work.

A launch is an operator on a buffer. For some operators the n-th power can be computed directly: iterated maxima and minima are one maximum over a larger shape, iterated xor follows from powers of two, and
a symmetric averaging step is a short sum of Chebyshev polynomials.

| kernel, 8192² unless stated | launches | against the same kernel tiled in time | bits |
|---|---|---|---|
| 3x3 dilation | 64 / 1,024 | 5.9x / 25.7x | identical |
| dilation by a disc | 64 / 256 | 14.9x / 36.5x | identical |
| xor of 5 neighbours | 64 / 1,024 | 5.7x / 18.0x | identical |
| heat with varying conductance, 4096² | 1,000 / 4,000 | 3.5x to 4.5x / 8.0x | differ |

- Exact powers: 4,522 random kernels, no mismatch in either buffer. A certificate for the borders is needed for every shape; forcing the refused cases gives wrong results in 235 of 1,542.
- Relaxed powers need permission, because the bits differ. For the heat kernel they were closer to fp64 than the launches; for a Markov chain they were 270 to 610 times less accurate.
- An iterate-until-converged loop can start from the solution of a better solver, and the user's own test then accepts it after one launch: 146x on a 257² Laplace problem. The error bound that goes with
  it is loose and becomes useless above 1000².
- Data-dependent rules (Game of Life, flood fill) and transport in one direction are refused.
