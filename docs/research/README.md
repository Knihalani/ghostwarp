# Research notes

Condensed results of the investigations behind ghostwarp. Most of them ended as prototypes: programs of their own, tested and measured outside the engine. The first line
of every page says what of it the engine contains. For the speed of the engine itself see the table in the main [README](../../README.md).

How to read the numbers: one virtual machine with 4 cores of a Xeon with AVX-512, AMX, 2 MB of L2 per core and a large shared L3; other programs ran on the same host, so ratios
within a row are more reliable than times. **No GPU was run.** GPU figures are bounds computed from data sheets for the program as written, or published by others.
"Skipped work" means that the result came sooner because part of the program did not have to run. That is not throughput.

| page | question | outcome |
|---|---|---|
| [thousandx](thousandx.md) | where can a factor of 1000 exist at all? | only against running the launches as written, never against every alternative |
| [time-tiling](time-tiling.md) | can a loop of stencil launches run many steps per pass over memory? | yes, 8 to 12 times faster in 2-D; the engine has it |
| [lifting](lifting.md) | can kernels be recognised as known algorithms? | yes, with proofs; the engine has it |
| [launch-latency](launch-latency.md) | how cheap can a launch be? | a few nanoseconds; the engine has part of it |
| [fp32-over-peak](fp32-over-peak.md) | fp32-like matrix products faster than the fp32 units? | about twice as fast on AMX; in the library, not reachable from CUDA |
| [amx-integers](amx-integers.md) | what else are AMX tiles good for? | exact integer work, 2 to 5 times faster than other CPU code |
| [warp-reform](warp-reform.md) | can lanes be refilled when threads finish? | yes, 1.2 to 6 times faster on divergent loops |
| [gpu-killers](gpu-killers.md) | where does a CPU beat a GPU's bound? | dependent chains and programs with the host in the loop |
| [llm-overdrive](llm-overdrive.md) | how fast can a small language model run? | 3 times faster than a good CPU engine |
| [ghost-threads](ghost-threads.md) | can interval arithmetic skip iterations without changing bits? | yes, 10 times or more on 2 of 5 programs |
| [narrow-door](narrow-door.md) | can an approximation be exact after rounding to a small type? | yes, but few real programs have the shape |
| [free-order](free-order.md) | what if threads run in the luckiest legal order? | graph loops finish in 2 launches |
| [scout-host](scout-host.md) | can a copy of the host program reveal future launches? | yes, 5 times faster on searches |
| [launch-algebra](launch-algebra.md) | can thousands of launches be tiled as one loop nest? | yes, 3 to 9 times faster |
| [launch-powers](launch-powers.md) | can n launches be replaced by their n-th power? | yes, for a few algebras |
| [hidden-automata](hidden-automata.md) | can serial recurrences be split? | yes, 2 to 20 times faster |
| [thread-telepathy](thread-telepathy.md) | can brute-force launches share work between threads? | yes, never measured completely |
| [entropy-memory](entropy-memory.md) | can data with little information be read faster? | no, not as a general mechanism |
