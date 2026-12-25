# Thread telepathy: equal work done once

> Prototype result, not part of the engine. All gains are skipped work. Its table of timings was never completed, so only two factors are quoted here, from the
> survey in [thousandx](thousandx.md).

Brute-force launches decode a candidate from the thread number: bits for a subset, digits for a tour. Threads whose numbers share leading digits repeat the same first steps. The prototype finds the digits in the compiled kernel, turns the
flat grid into a tree in which each level is computed once, cuts branches whose threads cannot have an effect, and optionally merges equal states. Brute force becomes backtracking or dynamic programming.

- 5 of 5 brute-force kernels had the property (subset sum, knapsack, travelling salesman, binary quadratic optimisation, n queens): 3 to 25 % of the work of a thread remains per leaf. Two controls without it
  were refused.
- Against the best brute force: 4,502x for knapsack with 30 items and 47x for subset sum. Against textbook dynamic programming it is at most as fast, and 1000 times slower for subset sum.
- Results are bit-identical, because fp32 sums are shared only where the program's own order already nests them.
- Compiling takes 0.1 to 1 s per launch. Hash searches that mix all digits first gain nothing.
- One assumption is not proven: that a guarded load stays inside the buffer from which its pointer was derived.
