# ghostwarp architecture

ghostwarp runs GPU programs (PTX, CUDA C++, Python kernels) on x86-64 CPUs. This document and the frozen headers are the contract between
modules. Where they disagree, the header wins and the disagreement is a bug to report. Numbers marked [P] were measured with prototypes, numbers marked [R] by
reviewers of this design, all on one 4-vCPU Emerald Rapids VM. They explain decisions; they are not claims about this code. Measurements of the engine are in the README.
Section 1a lists what of this design the current release does not contain or does differently.

## 1. The idea

**A launch is a claim to be proved, not work to be done.** The program states what memory must look like afterwards. The engine records the claim,
proves facts about it (which bytes, in what order, how exactly), picks the cheapest plan that yields the same memory, runs it, and commits
or falls back.

```
 submit ──► log ──► graph ──► passes ──► plan ──► run ──► note writes, retire, report
             │       footprints  rewrite    recipe    pool + JIT variants + library kernels
             └── ledger: versions, facts, shadows of every buffer ──┘
```

Four rules follow.

1. **Correct first, by construction.** The plain path (run launches as submitted) is always available and always right. Everything clever replaces
   part of it, needs a proof, can be switched off by name, and is tested against it.
2. **Exact by default.** Every relaxation of floating-point results is a named contract bit the user sets, and the report says which bits were used.
3. **One of each.** One kernel IR, one thread pool, one operation log, one ledger, one plan cache, one contract mask, one environment table.
4. **Skipped work is not throughput.** `threads_skipped` is counted and reported separately, always.

## 1a. State of this release

Not there yet. The interfaces exist and answer "not implemented", or propose nothing:

| part | state |
|---|---|
| `reform`, warp re-formation | stub; kernels with varying trip counts run masked in `wfv` |
| `tier0`, the millisecond tier | stub; a first launch waits for `wfv`, `scalar` or the interpreter |
| `llm.h` | stub |
| `dense.h` beyond single products | `gemm_batch`, `linear_*`, `conv2d`, `attention`, `kv_append` and weight packing return NOT_IMPLEMENTED; activations and norms are slow scalar code; `strassen_levels` is ignored |
| passes `reuse` and `prune` (section 10) | do not exist |
| FFT and matrix powers in `time-tile` | do not exist: the pass is always exact |
| `algebraic` | moving sums and similar in `lift`; no Strassen, no matrix powers |
| `tolerance` | n-body sums with approximate reciprocal square roots; no far field |

Different from the design:

- **The interpreter can win by mistake.** Back ends bid with an expected run time (section 4). The interpreter's bid is 100 ns per static instruction and ignores how often loops run
  (`src/jit/engine/interp_backend.cpp`), while `wfv` counts trips. Probably that is why some kernels with long loops stay in the interpreter and no vector code is
  requested; no fix has been tried. `GW_BACKEND=wfv`
  avoids it.
- **A launch that finds the log empty and has no company is run at once, and no pass sees it** (`Device::Impl::launch` in `src/runtime/device.cpp`, `run_now` in section 9). `lift` would often replace even a
  single launch, but it is not asked. So "launch, sync, launch, sync" runs the kernel as written. With reports or tracing switched on every launch goes through the planner, which means that **reports change what
  runs**: do not conclude from a report what a program does without them. `bench/headline.py` reads the counters of the timed run instead.
- **FP32_FAITHFUL_INT8 does not add outliers in fp64**, although the comment in `dense.h` says so. Blocks with outliers are computed with fp32 multiply-adds, and data with many of them goes to the bf16 route.
- **`lift` asks `dense` only for EXACT products.** The bits `fp32faithful` and `bf16` have no effect on CUDA programs.
- **`aot`, `osbypass` and `fft` stand alone.** gwcc does not embed precompiled images, the runtime does not use the memory routines of `osbypass`, and `prim` has its own FFT. They are built and tested, but no program
  uses them unless it links them itself.
- **The tuner does not rank the variants of very short launches well**; on a small scan it often settled on a slower one. The likely cause, not proved: chunks under about 2 us are not timed.

## 2. Modules and ownership

Sixteen modules. A team edits only its own directories. Each directory has its own `CMakeLists.txt` with an explicit source list.

| module | directories | provides | links |
|---|---|---|---|
| **ptx** | `src/ptx` `src/interp` | PTX parser, linker, lowering to canonical IR; fallback interpreter | base, mathlib, runtime |
| **vec** | `src/vec` | `wfv` whole-function vectoriser (shapes, divergence, tiles, barriers, warp ops, atomics) and `scalar` back end | analysis, mathlib, canonical |
| **reform** | `src/reform` `src/tier0` | warp re-formation back end; asmjit millisecond tier (both stubs) | analysis, mathlib, canonical |
| **jit** | `src/jit` | canonicalisation, programs, kernels, plans, code cache, background compiles, tuner | ptx, interp, analysis, vec, reform, tier0, mathlib, runtime |
| **analysis** | `src/analysis` `src/lift` | footprints, cost, loop facts; the `lift` pass (algorithm recognition) | jit*, planner core*, dense*, prim* (*only `lift`) |
| **runtime** | `src/runtime` `src/api` | pool, arena, ledger, log, streams, events, faults, fast path, reports; C API glue | base (`api` links planner, jit) |
| **planner** | `src/planner` `src/timetile` | graph, pass manager, executor, launch-loop strategies, fusion, placement; the `time-tile` pass | jit, runtime, analysis |
| **dense** | `src/dense` | GEMM tiers and contracts, activations; linear, conv, attention later | runtime, asmkern |
| **asmkern** | `src/asmkern` | kernels in generated assembly, with the generator | base |
| **mathprim** | `src/mathlib` `src/prim` | math functions for generated code; sort, scan, FFT, sparse, RNG ... | runtime |
| **cuda** | `src/cuda` `toolkit` | libcudart, libcuda, libnvrtc, gwcc, CUDA headers | public C API only |
| **python** | `python` `src/llm` | Python package: arrays, `@gw.kernel`, PTX and inline CUDA; LLM engine (stub) | public C API; dense, runtime |
| **verify** | `tests/oracle` `tests/fuzz` `tools/gwrun` `bench` | independent oracle, generators, differential driver, benchmark suite | public C API only |
| **fft** | `src/fft` | FFT with machine code generated at plan time; a library with cuFFT's interface | runtime; public C API |
| **aot** | `src/aot` | kernels compiled ahead of time (`gwaot`), mappable code cache, launch profiles, a compiler as a separate program | jit, ptx, vec, runtime |
| **osbypass** | `src/osbypass` | fills, a large-block heap, dirty-page tracking, file loading; `libgwhost` replaces malloc | none |

`src/base`, `include/ghostwarp/ghostwarp.hpp`, `cmake/`, `CMakeLists.txt`, `CMakePresets.json`, `tests/support`, `tests/integration`, `tests/programs` and `docs` belong to the integrator.
The directories `asmkern`, `aot`, `fft` and `osbypass` are optional: removing one removes the feature. Later planner passes go to `src/passes/<name>` (library `gw_pass_<name>`), one team each.

Link order (no cycles): base → runtime, mathlib, ptx, analysis, canonical → interp, dense, prim, vec, reform, tier0 → jit → plancore → lift, timetile →
planner → api. Two libraries exist only to keep it acyclic: `gw_canonical` (in `src/jit`) and `gw_plancore` (in `src/planner`). The runtime never links
jit or planner. It calls them through `rt::Executor`, and what it must know about a kernel (parameter layout, MXCSR, host-visible effects) is plain data that `jit::LaunchPlan` points
to. `tests/support/fake_plan.h` builds such plans without a JIT.

## 3. Contract headers

| header | owner | who depends on it |
|---|---|---|
| `ghostwarp/ghostwarp.h` | runtime | everybody outside the engine |
| `ghostwarp/fastpath.h` | runtime | cuda toolkit headers, jit |
| `ghostwarp/dense.h`, `prim.h`, `llm.h` | dense, mathprim, python | lift, python, users |
| `base/kernel_ir.h` | integrator | **the hub**: ptx, jit, vec, reform, analysis, lift, timetile |
| `base/abi.h` | integrator | back ends, runtime, planner |
| `base/{types,status,env,cpu,kernel_info}.h` | integrator | everybody |
| `ptx/frontend.h`, `interp/interp.h` | ptx | jit |
| `analysis/{footprint,summary}.h` | analysis | jit, planner, back ends |
| `mathlib/mathlib.h` | mathprim | back ends, interp |
| `jit/{canonical,backend}.h` | jit | back ends |
| `jit/{plan,engine}.h` | jit | runtime (types only), planner, passes |
| `runtime/{pool,arena,ledger,op,device,trace}.h` | runtime | planner, dense, prim, llm |
| `planner/{graph,pass,planner}.h` | planner | lift, timetile, later passes |
| `vec/vec.h` `reform/reform.h` `tier0/tier0.h` `lift/lift.h` `timetile/timetile.h` `cuda/registry.h` | same name | factories |

**Frozen** means: `docs/frozen-headers.sha256` holds their hashes, `ctest -R contract.frozen` fails if one changes, and only the integrator runs
`tools/frozen-headers update`. A team that needs a change says so in its report, with the exact diff, and meanwhile works around it inside its own
directory. Private headers are free.

## 4. From PTX to machine code

1. **Load** (`Program::load`). Fat binary → PTX text → `ptx::Source::parse`: an AST per module, linked. No LLVM yet. Kernels are lowered one by one on
   first use, each into its own module and context, so compiles are independent.
2. **Lower** (`ptx::lower`). AST → scalar LLVM IR for one thread. FMA contraction and `.ftz` are decided here, once, and never again (§8).
3. **Canonicalise** (`jit::canonicalise`). Inline, SROA, simplify, one return; recompute `KernelInfo` and list the kernel's **slots** (below). The result is kept for the life of
   the kernel as immutable bitcode, so nobody needs a lock to read it: it is the input of every later transformation.
4. **Summarise** (`analysis::summarise`). Footprint expressions, cost expression, thread-order class, loop facts. Cached on disk with the code.
5. **Plan** (`Kernel::plan`). One thin `LaunchPlan` per (contract, grid, block, dynamic shared), many of which share one `PlanClass` (below).
6. **Propose and emit.** Each back end proposes up to 8 `CompileSpec`s with an expected run time and an expected compile time. If there is no code at all, the launch waits for the
   proposal with the least `compile time + run time`, and the one with the least run time is queued at once. `Backend::emit` returns host IR or native code.
7. **Finish.** `mathlib::link`, LLVM pipeline, ORC. Object code goes to the disk cache under
   `hash(canonical IR, spec, GW_CODE_ABI, CPU, LLVM version, mathlib version)`. Native code of
   tier 0 is not stored, because it may contain addresses.
8. **Race.** The tuner gives chunks of live launches to different variants until one wins, then stores the winner.

`Kernel::derive` re-enters at step 3 with transformed IR: launch-time specialisation, time-lifted stencil bodies, interval or abstract twins, backward slices.
`Engine::derive_joint` does the same for the bodies of several kernels, also from different programs, which is the normal case: every lazy Python expression and every CUDA
translation unit is a program of its own. It imports one body at a time and keeps equally named module variables of different programs apart.

### Slots

A **slot** is a scalar that is constant during a launch and loaded from a fixed place: an ordinary parameter, a field of a struct or lambda passed by value, or a field of a
`__constant__` variable. Canonicalisation lists them in `KernelInfo::slots`. Footprints, guards, specialisation, signatures and lifting speak only of slots, never of
parameters, so `kernel(Params p)` is optimised exactly like `kernel(float* a, int n)`. Slots of `__constant__` variables count as reads of the launch, so a copy to the variable conflicts
with it; `planner/graph.h` says what the planner does when such a copy is still pending.

### Plan classes

Code, tuning state and learned cost belong to a `PlanClass`: kernel, contract, block, and for each grid axis its power of two. A program whose grid changes with every launch (graph
frontiers, shrinking matrices, dynamic batches) compiles once. A class holds one variant without conditions (`best`) and a list of special ones, fastest first, that rely
on constants, no-alias facts or a fixed grid. Per launch `Tuner::choose` takes the first special variant whose guards hold, else `best`; per chunk `Tuner::pick` selects
within that choice. Folding constants is the largest single factor of the code generator (matmul 512, one thread: 175 GFLOP/s with constants, 65 with ranges, 45 with neither [P]), so
guarded code must stay in use after tuning has settled.

The contract bits that change code (`reassoc`, `approx`, `ftz`) are part of the class and of `CompileSpec`. A variant records which of them it really used.

### Dispatch tiers

| tier | latency to first run | used when |
|---|---|---|
| inline entry (`fastpath.h`) | nanoseconds, compiled already | tiny launches of a known plan |
| disk cache hit | object load | kernel seen by an earlier process |
| `tier0` (asmjit), not in this release | ~1 ms [P: 0.2-3 ms per kernel] | first launch, supported constructs |
| `wfv` effort 0-1, then 2-3 | tens of ms | first launch if tier 0 refuses; then background |
| `reform`, not in this release | tens of ms | kernels with varying-trip loops; raced against masking |
| guarded specialisations | tens of ms, background | the same constants, shapes or no-alias facts seen in 8 launches or 20 ms of run time |
| `scalar`, `interp` | ms, none | every back end above refused |

A launch never waits for a better variant than the one it has. A back end that fails, hangs (5 s budget) or hits an LLVM fatal error produces a log line and
the next tier, never a dead process.

### The vectoriser

`wfv` works on whole functions over a tile of `rows x parts x lanes` threads (`jit::Tile`). Required properties, collected from three prototypes:

- Two-dimensional shapes per value: uniform, strided, varying along the vector axis; uniform or strided along the row axis. Widening of 32-bit index arithmetic uses the
  address-only no-wrap rule: a value used only to form an address may be assumed not to wrap within an allocation, because otherwise the original
  access would be out of bounds.
- Divergence by structured linearisation with an "all lanes agree" fast copy of loops under a size budget; irreducible CFGs are made reducible, not refused.
- Barriers: whole-block tiles when the block fits (thread ids become constants, barriers vanish); otherwise suspension points with live state in
  `WorkerCtx::frame`. Any number of barriers, barriers in divergent-but-synchronised loops, `alive` flags for early exits.
- Warp operations on 32-lane warps with member masks, clamp and full divergence semantics. A vote is uniform only if its mask is.
- Shared memory gathers with 32-bit offsets; private memory in lane-interleaved layout unless its address escapes (a `printf` buffer is contiguous); block-scope atomics
  without lock prefix; device-scope atomics with conflict detection, privatisation and combining buffers for commutative updates.
- Strip-mining (`spec.strip`) and panel packing for reductions over long uniform loops; store sinking under proven no-alias. A strip covers all threads of the call, not just a block:
  the variant names the box it wants (`CodeTraits::chunk`) and the executor cuts the launch accordingly. Blocking took naive matmul 1024 from 83 to 149 GFLOP/s on one thread [P].
- Tails use masked or shorter loads. No byte that the program does not access may be read: it may lie on an unmapped page, and `GW_GUARD=1` makes sure of that.
- Kernels whose threads wait for each other (`KernelInfo::may_spin`: spin locks, look-back scans) hang if lanes run in lockstep. `scalar` switches between the threads of a block;
  others refuse, or prove that every lane makes progress alone. Their blocks start in ascending order.
- Never a non-power-of-two vector across basic blocks (use K x `<16 x T>`), masks stay `i1`, every function carries
  `prefer-vector-width` and `min-legal-vector-width` = 512 on AVX-512; without them LLVM splits `<16 x float>` arguments and masks.

## 5. Execution interfaces

`base/abi.h` defines what generated code looks like from outside. `blocks` is mandatory. `box` runs any rectangle of global ids, which makes tile-by-tile fusion and time tiling possible
without a compile: it is legal for every free iteration space (`ntid` and `nctaid` are constants of the launch, whatever the box), the engine always asks for it, and back ends must
provide it if tid and ctaid occur only as the global id. `threads` runs an arbitrary list; `log_blocks` diverts stores for checking a rewrite. These entries hold no locks, never
touch MXCSR (the pool sets it) and never issue `sfence`; the engine has checked their guards.

`inline` is different: it is called straight from the host program with `void**` arguments. It sets and restores MXCSR itself, checks its own guards and its own cost, and may decline, which sends
the launch down the ordinary path. So kernels whose cost depends on a parameter can have one too. It has no worker context and hence no shared or frame memory, traps or printf.

## 6. Threads

- One pool. `num_slots()` is one per usable **physical** core, no more than the cgroup quota (v1 or v2) allows; `GW_THREADS` overrides it. Two hyperthreads share one L2, one set of FMA
  ports and one AMX unit, so a second slot per core would halve what "fits in L2" means. Slots 1.. are pool threads, slot 0 is a host thread. dense, prim, llm, the planner and
  `gwParallelFor` all use `rt::parallel_for`. Nobody else creates compute threads. Threads are not pinned by default: it gained nothing on a quiet machine [P], and several
  processes would pin to the same cores.
- **`rt::Lead`** is the exclusive right to open regions and to use worker memory between them, held by one thread at a time, recursive. It is the device's executor lock. Library entry points hold it
  for the whole call, so host threads can call them, launch and wait in any combination, and take turns. `current_slot()` is the slot whose worker memory the calling thread
  owns, also in serial code and also when a pool thread leads.
- Regions: static partition, then steal-half. Completion counts chunks, not workers, so a descheduled worker delays nobody unless it holds a chunk. Nested regions run
  inline. Chunks of about 5 us. Work below `parallel_threshold_ns()` runs inline if its cost is known; a guess never runs inline.
- Teams (`run_team`) keep the same threads through a sequence of short dependent steps: a barrier, or `post`/`await` on a single neighbour, instead of a fork and join per
  launch (0.3-0.6 us [P]). They may run guest code: a fault poisons the team.
- Idle workers spin with `pause`, add `sched_yield` after `GW_SPIN_US`, sleep on a futex after 50 times that, and much sooner under a CPU quota.
- All words that threads signal through are 128 bytes apart; leader-written fields are never on a line workers poll.
- Any slot can lead: deferred work is started by an idle worker while the host is busy elsewhere.
- One background thread compiles, at nice 10, and the pool leaves a CPU to it while it is busy. `SCHED_IDLE` starves it exactly when the program is busy: a 30 ms job took 1653 ms, against 227 ms at
  nice 10 [R]. Only speculative tuner alternatives run at `SCHED_IDLE`. It holds no lock that a launch needs and opens no region.
- Locks, outermost first: API handle tables → Lead → log submission lock → arena, ledger, cache and kernel-table leaf locks. Never call into a higher level while holding a lower one. No lock
  is held while a region runs, except Lead, and none at all while a host function runs.
- Code that the engine runs (region bodies, native operations, host functions) cannot call back into launch, copy or sync: `GW_ERROR_NOT_PERMITTED`.
- `fork`: a child of a process that used the engine gets `GW_ERROR_NOT_INITIALIZED`.

## 7. Memory

- **Arena.** One reserved address window with 2 MB granules and transparent huge pages. O(1) classification and lookup. Bases are coloured so that arrays
  do not alias modulo 4 KB [P: a 3-point stencil on aliased arrays is 6-9x slower in L1/L2, 2.4x at 16 MB]. Freed granules are cached and trimmed under pressure. `GW_MEM_LIMIT` caps live + scratch.
  A gap of at least 256 bytes after every allocation keeps neighbours off each other's cache lines and end pointers unambiguous; nobody reads it.
- **Kinds.** Device memory may hold stale bytes while work is pending. Host-visible memory (`GW_MEM_HOST`, registered) may be polled, so an operation that **writes** it starts
  at once; one that only reads it may wait. Managed memory is coherent at synchronising calls. Host memory the engine does not know is never touched after a copy call returns: small sources are
  staged in the log, the rest waits. `cudaMemcpy` host to device therefore neither drains the log nor ends a fusion window.
- **Registration** is counted, and overlapping registrations (two NumPy views of one array) are one allocation. Module variables in host storage are registered as device or managed memory.
- **Worker memory** (`WorkerCtx`): shared, frame and scratch per slot, never zeroed between uses. Generated code owns shared and frame; planner and library kernels own scratch.
- **Ledger.** Versions per block of at most 64 KB; facts (immutable knowledge valid for one version); shadows (truth is elsewhere, `materialise()` on demand, including launches that
  have not run); watches (copy-on-write). The executor calls `note_write` for every operation before it runs. A wrong version is a wrong result, so the ledger is
  conservative: writes through unknown pointers bump everything, and memory that the host can change unseen (host-visible, managed, or handed out for good with `GW_HOST_KEEP`)
  has version 0, "unknown", and never carries facts or shadows. While nothing is known about any memory (`idle()`), any number of short launches is covered by one O(1) `note_unknown()`: they
  need no footprint.
- **Memory order.** Within a launch: GPU rules, see `kernel_ir.h`. A launch happens after everything it conflicts with that was submitted earlier.

## 8. Floating point and determinism

**EXACT**, the default, promises:

- each PTX instruction is evaluated with its own rounding; `mul` and `add` are not fused unless the PTX says `fma`/`mad`;
- a program without data races, order-dependent atomics or floating-point atomics gets bit-identical memory from every variant, tile, thread count, schedule, pass and ISA tier,
  equal to running its threads one after another;
- other programs get the result of some interleaving that a GPU could have produced;
- math functions are one function each, `f(x)`, on every tier. Their error bounds are in `mathlib::functions()`. They are not NVIDIA's bits;
- NaN payloads are unspecified. Integer corner cases are in `kernel_ir.h`.

`GW_CONTRACT_FMA` marks unmarked `add/sub/mul` as contractible at lowering. No later stage may introduce or remove a fusion: in fused, tiled or cloned code the `contract`
flags of different kernels must not meet, so combine per kernel first, then drop the flag.

Denormals: IEEE unless the PTX says `.ftz`. All `.ftz` and no fp64: MXCSR = 0x9FC0 around the kernel. Mixed: explicit flushes. The pool sets MXCSR per region, inline entries do it themselves.
GPUs compute with fp32 denormals at full speed, this CPU does not: 42.4 ns against 0.41 ns for one zmm multiply [R]. The pool therefore returns the MXCSR exception flags of each
region, which costs nothing. The engine warns once per kernel, marks the launch report (`GW_REPORT_DENORMALS`), and the user decides about the contract bit `ftz`.

"One function on every tier" does not forbid fast seeds. `rcp` and `rsqrt` may start from whatever the ISA offers if the last step makes the result independent of the seed, proven by a sweep over
two binades on every ISA; falling back to `sqrt` + `div` would cost 3.9x [P: 0.34 against 1.31 cycles per element]. Under `approx` that last step may go, and with it the identity across ISAs.

| bit | permits | typical user |
|---|---|---|
| `fma` | fuse unmarked mul+add | matmul as nvcc compiles it |
| `approx` | the CUDA guide's error bounds for math | graphics-style kernels |
| `fp32faithful` | split bf16/int8 products on AMX, fp32-like error | GEMM above the fp32 peak |
| `reassoc` | reorder floating-point sums | reductions, unordered GEMM |
| `bf16` | round fp32 operands to bf16 | inference |
| `spectral` | FFT convolution and time stepping | long stencils |
| `algebraic` | real-arithmetic identities: Strassen, moving sums, separable filters, matrix powers | |
| `tolerance` | approximations with an error estimate | n-body far field |
| `ftz` | treat fp32 denormals as zero, except in kernels with fp64 | diffusion, decays, filters |

A launch carries its allowed bits; a group may use the intersection; `gwLaunchReport::used_contract` has what was used. Faithful int8 GEMM always runs with its outlier guard and falls back per
block. Bit-exact replacements (time tiling, exact GEMM, pruning with proofs) need no bit.

## 9. Launch path

```
 host stub ─ gw_fast_immediate ── hit ──► inline entry ► return            immediate mode
          └─ matches prediction ────────► count++ ► return                 recording mode
          └─ gwLaunchStub ► Kernel::plan ► Device::launch
                 Executor::admit: expected time, writes host memory?, better in company?
                 log empty and short ───► Executor::run_now, inline
                 log empty, nothing to gain ► run_now, parallel
                 otherwise ─────────────► log (parameters copied into the ring)
```

- **Immediate mode** needs an empty log, one submitting thread, no sticky error and an idle ledger. The JIT fills shape and entry of a `gwFastPlan`, the runtime the key: the host stub that launched
  the kernel first. A second launching thread switches the mode off with `membarrier`; after about 1000 submissions from a single thread it comes back.

- **Recorder.** After a repeated pattern of launches (period up to 64, up to 128 bytes of parameters, their 8-byte words advancing by constant strides) without anybody observing results, the
  runtime predicts the stream. Matching launches only advance a counter; the run enters the log as one `LaunchLoop`. A mismatch ends the recording and takes the slow path.
- **Start of deferred work.** Somebody waits, queries or flushes; more than ~50 us queued and the host quiet for ~20 us; 2 ms after submission; or the operation writes host-visible memory.
- **Drain points.** Sync, blocking copy, copy to unknown host memory, host access, `gwMemUnregister`, module unload, error reset. `gwMemFree`, `gwMemUnregisterAsync` and `gwMemcpyFromHost` are operations
  in the log, not drain points: a buffer that dies in the window is a dead temporary the planner can delete.
- **Order.** Submission order is a valid order for all streams, so events are positions in the log and waiting on one is a no-op. Host functions are full barriers; they run without
  any engine lock, so they may take the lock of a thread that is launching (Python's GIL).

## 10. Planner

`drain` takes a window, concretises footprints, computes conflicts from addresses (never from names or assumptions), offers the graph to each enabled pass, then
runs what results.

A footprint has three stages: symbolic per kernel, bound per plan (everything that depends on the shape is folded, no trees are left), concrete per launch. The targets are 100 ns for a concrete
footprint, so that windows of a thousand launches are affordable, and 20 ns for the written ranges alone. Pointers into no known allocation keep their computed range, unclipped; what cannot be computed
makes the launch a barrier. A dependence is never lost.

**The plain path** (`run_launch`), per launch without a rewrite: `Tuner::choose`; reserve frames for every variant of the choice; inline or parallel; cut into the box the code asks
for, rounded to cache lines of the output, or into ranges of blocks of about 5 us; streaming stores and prefetch; `Tuner::pick` and `report` per chunk.

**Bids.** `replace()` also accepts nodes that another action already covers, if the new action covers that action completely and is expected to be faster. So the order of passes decides who proposes
first, not who wins. A `LaunchLoop` can be expanded into its launches by passes that work on launches.

| order | pass | module | what it does |
|---|---|---|---|
| 100 | `elide` | planner | drop launches whose output is dead. Dropping *repeated* launches is a separate pass, `elide-repeats` (110), off by default |
| 300 | `reuse` | later | recompute only what changed since the last run |
| 400 | `lift` | analysis | recognise algorithms, bind library kernels; canary check on live launches |
| 500 | `time-tile` | planner | tiles in space x launches: box entries first, compiled vector tiles in the background |
| 550 | `loops` | planner | runs the `LaunchLoop`s that `lift` and `time-tile` left: fused across launches, columns, nested, parallel, serial |
| 600 | `fuse` | planner | launches with aligned conflicts run tile by tile (~8 KB per buffer per step); dead temporaries live in scratch; joint code for hot groups |
| 650 | `prune` | later | interval twins, certified cheap routes, value guards |
| 700 | `place` | planner | streaming stores when outputs exceed twice the aggregate L2 and are not re-read, prefetch distances |

Rules for passes: prove or do nothing; consult `contract(nodes)`; never run longer than 5% of the expected saving or 1 ms on something new (go to the background and store a recipe); recipes are
pointer-independent and re-validated by binding; `feedback` turns off what loses. Fusion legality compares base, strides, offset **and width** of accesses. A dead temporary may live in scratch only if
`KernelSummary::rebasable` says that the kernel uses the pointer for nothing but listed accesses: an 8-kernel chain over 256 MB took 100 ms separately and 11.9 ms with temporaries in 8 KB of scratch [P],
and a kernel that compares or stores the pointer would see the difference.

**The checker.** With `GW_CHECK=n`, one in n replaced node sets is also run through the plain path in shadow memory and compared under the used contract. In tests n = 1.

## 11. Library kernels

`dense.h` and `prim.h` are ordinary parallel functions on the pool, callable from host code, from planner actions and through `gwLaunchNative` in stream order. They take workspace from
the caller, keep per-slot buffers in scratch under `rt::Lead`, dispatch on `gw::isa()` at run time, and have a generic path. They read no byte outside their operands, which may be NumPy arrays or mapped
files; only memory they packed themselves may be over-read. One AMX palette (8 tiles of 16 x 64 bytes) serves all kernels.

**ISA tiers** (`base/cpu.h`): `generic`, `avx2` (x86-64-v3), `avx512base` (F CD BW DQ VL: Skylake-SP and Cascade Lake; enough for the JIT and all floating-point kernels), `avx512` (adds VBMI, VNNI and others, for byte
shuffles and integer dot products), `amx`. FP16 and BF16 are separate flags, because hypervisors mask them separately. `gw_isa_sources` enables exactly the features that detection checks, listed
one by one: `-march=icelake-server` turned a plain popcount loop into `vpopcntd` and `-march=sapphirerapids` used FP16 instructions unasked [R], a SIGILL where a VM masks them. A unit test compares the
compiler's feature macros with the detection table.

## 12. Errors

| event | effect |
|---|---|
| bad argument | returned at once, detail in `gwGetLastErrorDetail`, nothing submitted |
| bad PTX | `GW_ERROR_INVALID_PTX` with the line, at load (eager) or first use |
| construct nobody supports | `GW_ERROR_NOT_SUPPORTED`, naming construct and line |
| back end failure | next tier, log line; an error only with `GW_STRICT=1` |
| memory fault in a kernel | caught on the worker, region poisoned, sticky `ILLEGAL_ADDRESS` with address and kernel; later work is dropped until `gwResetErrors` |
| engine called from code it runs | `GW_ERROR_NOT_PERMITTED`, nothing happens |
| fault on the inline path | the process dies with a diagnosis; `GW_CHECK=1` disables that path |
| assert / trap / stuck barrier | sticky `ASSERT` / `LAUNCH_FAILURE` |
| broken engine invariant | message and abort. The checker finding a wrong result is one of these |

Inside the engine: `Expected<T>` and `gwResult`; no exceptions across modules or on workers; region functions must tolerate `longjmp` out of any guest memory access.

## 13. Environment

All variables are declared, parsed and documented in `src/base/env.h`; nothing else reads `GW_*`.

- Execution: `GW_THREADS GW_SPIN_US GW_PIN GW_EAGER GW_LAZY_SYNC GW_DEVICES`
- Accuracy: `GW_CONTRACT` (denormals: `GW_CONTRACT=ftz`)
- Compilation: `GW_ISA GW_AMX GW_WIDTH GW_JAM GW_VARIANT GW_BACKEND GW_TUNE GW_BACKGROUND GW_CACHE GW_STRICT GW_CLANG`
- Planner: `GW_PASSES GW_CHECK`
- Memory: `GW_MEM_LIMIT GW_GUARD`
- Testing: `GW_CHUNK GW_SCHED_SEED`
- Observation: `GW_LOG GW_PROFILE GW_TRACE GW_DUMP`

## 14. Tests

**Samples.** `tests/support` has small kernels (saxpy, a barrier with shared memory, a struct parameter with a `__constant__` variable, `printf`, a spin lock) as canonical IR, and
`reference.h`, which runs every GPU thread on an OS thread of its own.

**Layers.** (1) Contract tests in each module, `ctest -L <module>`: they skip while a needed module is a stub (today `reform`, `tier0`, `llm`); in a finished module a skip is a failure. (2) Module tests and fuzzers against the module's own
scalar reference. (3) Differential tests of the whole engine through `gwrun`. (4) Sanitizer presets `asan` and `tsan`. (5) `tests/integration`: checks that back ends and passes really run on programs made for
them. (6) `tests/programs`, `ctest -L programs`: whole CUDA programs, compiled by gwcc and compared with the same source compiled as plain C++.

**The oracle** `gwref` (`tests/oracle`) interprets PTX and shares no code with the engine, headers included. Four legs are compared: exact arithmetic in Python for single
instructions, `gwref`, the engine, and the same source compiled for the host.

`gwrun PTX SPEC DUMP` and `gwref PTX SPEC DUMP` run a specification and write all buffers back to back. One item per line:

```
buf NAME BYTES KIND SEED      KIND: zero u8 i32 i32s iota f32 f32x f64 f64x   (x: rich in NaN, Inf, denormals, huge values)
bufhex NAME HEX
arg buf NAME [BYTE_OFFSET] | arg u32 V | arg s32 V | arg u64 V | arg f32 0xHEX | arg f64 0xHEX
launch KERNEL GX GY GZ BX BY BZ
copy DST DOFF SRC SOFF BYTES
free NAME                     a freed buffer is left out of the dump
```

**Configurations** that every generated program runs under: default; each back end alone; each ISA cap; widths 128/256/512; `GW_THREADS` 1 and 4 with random schedules; eager; every pass alone and
every pass removed; `GW_CHECK=1`; `GW_GUARD=1`. A failure is reduced by program size, then by bisecting passes and variants. Every fixed bug leaves a seed or a reduced program in the corpus.
Planted-bug scoring keeps the fuzzer honest: a generator change must not lower the number of planted bugs found.

**Comparison** follows the used contract: bits; or one legal schedule for order-dependent programs (value sets, invariants); or the stated tolerance.

**Portability** is tested with `GW_ISA=avx2` and `generic` on the same machine.

## 15. Benchmarks

`bench/` measures through the public API, under `tools/cpu-lock exclusive`, one process per variant, rounds interleaved. A sample is rejected only if the scheduler says that the
process waited, never because it was slow. Reported: median, best, spread, exact conditions, contract used, and `THROUGHPUT` or `SKIPPED`. Baselines must be the strongest available: tuned
AVX-512/OpenMP code and OpenBLAS, oneDNN, MKL, FFTW, pocl where they apply. GPU figures are never ours: each is a published measurement or a bound derived from a specification, and is labelled as such.

`bench/headline.py` makes the table of the README: programs of `toolkit/examples` through gwcc, with the settings a user would have. `gwbench` (`bench/run.py`) measures single kernels and always
enables reports, so its launches go through the planner even where a program's would not (section 1a).

## 16. Decisions where the design notes disagreed

| question | decision | reason |
|---|---|---|
| kernel IR: own IR, LLVM IR or lane loops | scalar LLVM IR | lifting, warp re-formation, time tiling and launch fusion all consume it already; three of the prototypes start from it |
| JIT core | take over `jit-llvmwfv` with the fixes in `judge2/wfvfix` | readable, handles any CFG, fastest to extend. From `jit-ownir`: lockstep blocks, clipping, store sinking, packing, combining buffers. From `jit-looplower`: no-wrap rule, all-lanes copies, region driver, watchdog |
| first tier | `jit-ownir`'s asmjit idea, re-implemented on canonical IR | 1/8 to 1/17 of LLVM's compile time at equal speed on matmul, n-body, stencil and saxpy; LLVM wins 1.5x on mandelbrot and 2-3x with barriers [P]. Its known miscompiles (phi copies) must become tests first |
| warp re-formation | a second back end, raced against masking | different code shape (stages and queues); wins only on divergent loops |
| advancing N launches at once (iterated min/max, xor, linear operators) | a later pass at order 300-500 through the same hooks; exact families need no bit, certified ones `spectral` or `tolerance` | nothing in the core depends on it |
| two interpreters? | yes: `src/interp` (fallback, shares the parser) and `tests/oracle` (shares nothing) | one cannot check the other if they share code |
| streams | one log per device; events are positions | submission order satisfies every stream order |
| `cudaFree` synchronises? | no, it is a logged operation | makes temporaries deletable; CUDA programs cannot tell |
| defer always or never | run at once unless there is evidence that waiting helps | a tiny launch costs less than recording it for a planner that finds nothing |
| FMA contraction default | off | default results equal the PTX semantics; one bit turns it on |
| fp32-faithful GEMM: bf16 or int8 | both, one contract bit; dense chooses | int8 digits are faster, but fixed point is relative to the largest value of a chunk, so outliers must be split off; bf16 triples take over when there are many |
| who owns threads | the runtime alone; library kernels are ordinary region code | two pools fight |
| FFT | own implementation, always available; MKL through `dlopen` allowed as an extra | the prototype is correct but slower than MKL [P] |
| faults on the inline launch path | fatal, with an opt-out | containment would cost more than the launch |

Review proposals that were changed or turned down:

| proposal | decision | reason |
|---|---|---|
| mark `%shared` as `noalias` | yes, but barriers and `gw.warp.sync` then take `%shared` as an argument | with an argument-less barrier LLVM 18 forwards a thread's own old store across it, over what another thread wrote: checked with `opt -O2` |
| leaves of parameters, slots, and a separate guard for constants | one concept, slots | they differ only in where the value is loaded from |
| ledger version table exported to inline entries, so that they can run while facts exist | not now: immediate mode requires an idle ledger, `note_unknown()` covers it | an entry can decline, so this can be added later without changing the ABI of host programs |
| flat encoding of `Expr` | no: trees stay, `bind()` compiles them away | nothing walks a tree per launch any more |
| evict launch plans with an LRU and pin those in use | no eviction: after 4096 grids a class answers with one plan for any grid | recorders, logs and caches hold raw pointers to plans; a bound without destruction needs no pins |
| a fast plan per (stub, shape) | first stub wins, others use the ordinary path | two stubs for one kernel do not occur in compiled CUDA programs |
| box entries require `gid_only` | legal for every free iteration space, mandatory only with `gid_only` | tid and ctaid follow from the global id and the block; it costs a division, not correctness |
| require FP16 for the AMX tier | separate flags | a VM that masks FP16 should keep AMX |
| `GW_FTZ` as an environment variable | removed; it is a contract bit | per function, per launch, and visible in the report |
| bids, or `loops` after `lift` and `time-tile` | both | bids need estimates, which are poor for a signature seen for the first time |

## 17. Working in this repository

```
tools/cpu-lock shared    cmake --preset release
tools/cpu-lock shared    cmake --build --preset release --target test_vec
tools/cpu-lock shared    ctest --preset release -L vec
tools/cpu-lock exclusive build/release/bin/gwbench ...
```

- `gw_module`, `gw_test`, `gw_isa_sources` and `gw_bitcode` (in `cmake/GhostwarpHelpers.cmake`) are all a module needs.
- The build baseline is x86-64-v3. Code for higher ISAs lives in files marked with `gw_isa_sources`; see the rules in `base/cpu.h`.
- Tests of a module that needs a missing neighbour use `tests/support`: sample kernels as PTX and canonical IR, a mini JIT, a back end driver. The
  activation functions in `dense` are still the scalar stubs.
- Readable code: short lines, names that say what a thing is, a comment where the reason is not visible. No generated or minified sources in the tree, except the
  assembly in `src/asmkern/S` and `src/fft/wisdom.inc`, which come with the programs that write them.
