# Launch algebra: the launch index is a loop variable

> Prototype result, not part of the engine. The analysis is automatic; the three programs that execute the plans are templates written by hand.

Thousands of launches whose arguments follow a pattern form one loop nest. If the addresses prove that the nest can be tiled, it can run in blocks like a library routine, although nobody wrote it that way.

| program | launches as written, tuned OpenMP | as one nest | bits |
|---|---|---|---|
| Gaussian elimination, n=4096, 8,190 launches | 1,032 ms | 126.5 ms (8.2x) | identical |
| Floyd-Warshall, n=4096, 4,096 launches | 2,505 ms | 286 ms (8.75x), 520 ms without 16-bit distances | identical |
| quantum circuit, 2^26 amplitudes, 208 launches | 2,749 ms | 897 ms (3.1x) | identical |
| quantum Fourier transform, 403 launches | 3,148 ms | 796 ms (4.0x) | identical |

- The goal for Floyd-Warshall was 20x and was not met. An encoding of distances as exponents of bf16 numbers on AMX needed too many repairs on 3 of 5 real graphs and was dropped.
- 16-bit distances are used only when one pass over the result proves that no distance was cut off.
- It ends where the host reads a value every step (pivoting, residual checks). See [scout-host](scout-host.md).
- For quantum circuits the proof works on single bits of the thread index: which bits a gate mixes decides which gates fit into one block.
