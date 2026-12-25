# Launches in nanoseconds

> The engine has the direct call into compiled code and the prediction of repeated launches. The compiler pass that turns a host loop of launches into one call and the
> tuner's search over prefetching and streaming stores as described here are prototypes and not part of the engine. The numbers are the prototype's.

A tiny launch is a function call: compare the key with the plan of the last launch, then jump into compiled code that reads the arguments itself. No lock, no allocation, no wake-up. If nobody
waits for the result, the runtime predicts the next launch, and a correct prediction only advances a counter. The recorded loop then runs as one loop, vectorised across launches where they are independent.

| program, per launch, kernel included | through the normal interface | calls inlined into the program | host loop compiled into one call | plain C++ call |
|---|---|---|---|---|
| empty kernel and a sync | 7.5 ns | 4.2 ns | | |
| 16-thread axpy and a sync | 13.4 ns | 9.4 ns | | 8.0 ns |
| 1M launches, 16 threads, each depends on the last | 14.1 ns | 9.2 ns | 4.0 ns | 6.0 ns |

- Published launch cost of an empty kernel on P100 and V100: 1.08 us in a stream, 8.89 us alone.
- Correctness: 3,400 random programs with 475,076 launches, all bit-identical. An earlier version had 4 wrong programs in 100, because the compiler fused a multiplication of one kernel with
  an addition of the next. Fusion must be settled inside each kernel before launches are merged.
- Work should go to other cores only above about 500 ns. Words that threads signal through must not share a cache line with anything the leader writes: one misplaced time stamp doubled the cost of a region.
- Later measurements disagreed by a factor of 10 to 25 about the fastest case, an independent loop compiled into one call, so no figure is given for it.

Did not work: tree barriers, user-mode wait instructions (not available in the virtual machine), cache-line demotion.
