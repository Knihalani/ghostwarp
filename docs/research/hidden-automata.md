# Hidden automata: recurrences with a small state

> Prototype result, not part of the engine.

A loop `s = f(s, x[t])` looks serial. In three families it is not, and the stored bits stay the same:

1. **Integer dynamic programming** (edit distance, sequence alignment). Neighbouring cells differ by few values. The difference rule is turned into a logic circuit that computes 512 cells per vector.
2. **Filters and other loops that forget.** Pieces start early from a guessed state. If the state at the end of one piece equals, bit for bit, the start of the next, the guess was right; otherwise that
   piece is repeated.
3. **Running fp32 sums.** Inside one power of two, rounding remembers only whether the sum is odd.

| kernel, 4 cores | prototype | 16 or 32 lanes, tuned |
|---|---|---|
| edit distance, 16,384 pairs of 1,024 letters | 903 G cells/s | 43.8 |
| alignment, linear gaps, 256 letters | 380 to 597 | 35.5 to 49.6 |
| alignment of proteins, linear gaps | 245 | 37.5 |
| alignment of proteins, affine gaps | 90 | 44.5 |

- Running fp32 sums gain 2.3x and plain sums 3.5x on one thread for uniform data, less for others.
- 1,933 random launches of the first family and 10,800 cases of the third without a wrong result.
- Two goals were missed: affine gaps with a protein score table need a circuit of about 100 gates instead of 45, and protein scoring stays below 300 G cells/s.
- Not covered: local alignment (its maximum with zero depends on the absolute score), kernels that store the whole matrix (bound by memory), filters that forget slowly.
