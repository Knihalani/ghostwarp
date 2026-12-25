# Scout host: a copy of the program runs ahead

> Prototype result, not part of the engine. It reduces memory traffic; no launch is skipped.

A program that reads a result after every launch hides its next launches from the planner. The prototype clones the host process, locks the clone in so that it can change nothing outside, answers its reads with guesses, and records
the launches it would make. These are planned together with the real ones. Every real launch is compared with the prediction before anything is committed; a mismatch rolls back.

| program | launch by launch | with the scout | best OpenMP, one loop per launch |
|---|---|---|---|
| random search for a plane, 48M points | 4.96 Gpoint/s | 30.1 (5.9x) | 5.22 |
| parameter sweep, 64M points | 6.13 G/s | 33.7 (5.3x) | 6.61 |
| Jacobi with a residual read every step, 8192² | 5.42 Gcell/s | 15.1 (2.8x) | 6.66 |

- The goal of 3x for Jacobi was missed. Overhead below 1 % for programs that do not profit could not be shown: the noise was as large as the effect.
- A programmer who merges the loops by hand still wins (42.7 Gpoint/s for the search).
- Useless where scalars computed on the device return as arguments, as in conjugate gradients, and where the data fits the caches.
- A jail that kills the clone at the first system call is too strict: one line of progress output ends it. Output calls have to be answered without being executed.
