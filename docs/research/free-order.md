# Free order: the luckiest legal schedule

> Prototype result, not part of the engine. All gains are skipped work.

CUDA does not say in which order the threads of a launch run. In a loop such as "relax all edges until nothing changes", the engine may therefore choose the order in which every thread runs after everything it depends on. It
need not even run that order: it is enough to prove that one exists, compute the fixpoint in any way, and present it as the result of one launch. Direction, key and dependences are derived from the kernel.

| program and graph | launches as written | with free order, first loop | hand-written algorithm |
|---|---|---|---|
| shortest paths, US road network | over 37 s, stopped after a third | 610 ms | delta-stepping 627 ms |
| shortest paths, 1024² grid | 1,279 ms | 36.0 ms | 32.2 ms |
| breadth-first search, shuffled grid | 955 ms | 35.8 ms | 22.8 ms |
| connected components, US road network | over 5.1 s, stopped | 2.6 to 2.9 s | 207 to 249 ms |
| shortest paths, random graph of small diameter | 44 to 49 ms | 31.6 ms | 29 to 37 ms |

- The same bits as a serial reference in 47,460 loops; 7,458 claimed schedules were constructed and replayed.
- No real GPU would produce these orders. They are legal by the programming model, and a program that relies on what one GPU happens to do is not protected.
- Programs with two buffers (Jacobi, PageRank) gain nothing. On graphs of small diameter plain order is better, so the first 8 launches run plainly.
- A second part, giving atomic counters the values of thread order, made stream compaction deterministic at no cost, but the expected 3x from fusing such launches was 1.7x to 2.2x.
