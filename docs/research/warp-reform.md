# Refilling lanes

> Prototype result, not part of the engine. The back end `reform` exists only as an interface that proposes nothing.

When threads of a warp run different numbers of iterations, finished lanes wait. Here a kernel is cut at its loop headers, a waiting thread is a row of live values in a queue, and a lane that finishes takes
the next row. The idea is published for hand-written code; the prototype compiler does it for scalar kernels without barriers. All results are bit-identical to scalar code.

| kernel | scalar, 4 cores | best masked vector code | refilled |
|---|---|---|---|
| Mandelbrot, fp64, 1024x768, limit 4096 | 481 ms | 42 ms | 18.1 ms |
| SHA-256 of messages of mixed length | 86.6 ms | 48.5 ms | 12.7 ms |
| text automaton over lines | 34.0 ms | 37.3 ms | 6.1 ms |
| Collatz lengths | 356 ms | 82.0 ms | 55.0 ms |
| path tracer | 911 ms | 910 ms | 492 ms |

- A second trick skips work: if the state of a loop repeats bit for bit, the remaining whole cycles are added to the counters. The Mandelbrot image with limit 50,000 then takes 7.7 to 8.0 ms instead of
  178 to 186. That is skipped work, not throughput.
- For solvers whose threads all stop at about the same time, refilling gains nothing.
- Embree is 2.4 times faster than the path tracer, and an early exit written into the source beats the cycle detection by 1.4 to 1.8 times.

Did not work: moving threads between cores at the end of a launch, splitting the traversal of a tree into stages, reordering SHA-256 to shorten its chain.
