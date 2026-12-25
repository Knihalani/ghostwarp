#!/usr/bin/env python3
"""Differential fuzzing: random programs, judged by the oracle and by the host compiler, run by the engine under the configuration matrix.

    run_fuzz.py --self-check                   the generators, the oracle and the host leg agree with each other; no engine needed
    run_fuzz.py --smoke                        a few seconds of everything, for ctest
    run_fuzz.py --gen program --start 0 --count 200 --configs all --reduce
    run_fuzz.py --minutes 30 --configs smoke:6 nightly: all generators in turn, seeds from the clock, printed
    run_fuzz.py --replay sequence:123 --configs default --keep DIR

Exit code: 0 no failure, 1 failures, 77 the engine is not implemented yet.
"""
import argparse
import os
import sys
import tempfile
import time
from collections import Counter

import configs
import corpus
import differential
import gen_liftable
import gen_program
import gen_sequence
import gen_special
import gen_tiled
import toolchain as tc
from reduce import Reducer, blame

GENERATORS = {"program": gen_program.generate, "sequence": gen_sequence.generate, "liftable": gen_liftable.generate, "special": gen_special.generate, "tiled": gen_tiled.generate}


class Session:
    def __init__(self, options):
        self.options = options
        self.directory = None if options.keep else tempfile.TemporaryDirectory(prefix="gwfuzz-")
        self.work = tc.Workspace(options.keep or self.directory.name, options.jobs)
        self.engine = None if options.engine is None else options.engine.split()
        self.features, self.counts, self.failures = Counter(), Counter(), []

    def run(self, programs, chosen_configs, opt="-O3", share=1):
        """share: the first two configurations get all programs, the others every share-th one, each another part."""
        cases = differential.prepare(programs, self.work, opt, host=not self.options.no_host)
        if self.options.big:
            cases = differential.enlarge(cases, [GENERATORS[self.options.gen](c.program.seed, big=True) for c in cases], self.work, opt)
        for c in cases:
            self.counts[c.verdict] += 1
            if c.verdict == "valid":
                self.features.update(c.program.features)
            elif c.verdict == "broken":
                self.fail(c.program, "references", "broken", c.why)
        for i, config in enumerate(chosen_configs):
            summary = differential.check(cases if i < 2 else cases[i % share::share], config, self.work, self.engine)
            self.counts["runs"] += summary.ran
            self.counts["not implemented"] += summary.not_implemented
            for f in summary.failures:
                self.fail(f.program, f.config.name, f.kind, f.detail)
                if self.options.reduce and f.kind != "refused":
                    self.reduce(f)

    def fail(self, program, config, kind, detail):
        self.counts[kind] += 1
        if kind == "refused" and not self.options.strict:
            print(f"REFUSED {program.name} [{config}]: {detail[:300]}", flush=True)
            return
        self.failures.append((program.name, config, kind))
        print(f"FAIL {program.name} [{config}] {kind}: {detail[:600]}", flush=True)

    def reduce(self, failure):
        reducer = Reducer(failure.program, failure.config, failure.kind, self.work, self.engine, self.options.budget)
        small = reducer.run()
        print(f"--- {small.name} after {reducer.tries} tries, {len(small.source or small.ptx)} characters\n{small.source or small.ptx}\n--- specification\n{small.spec}")
        for line in blame(small, failure.config, failure.kind, self.work, self.engine):
            print("---", line)
        if self.options.save:
            path = corpus.save(small, self.options.save, f"{failure.config.name}: {failure.kind}: {failure.detail}")
            print("--- saved as", path)
        sys.stdout.flush()

    def finish(self):
        valid = self.counts["valid"]
        print(f"{valid} programs, {self.counts['invalid']} dropped as invalid, {self.counts['runs']} engine runs ({self.counts['not implemented']} not implemented, "
              f"{self.counts['refused']} refused), {len(self.failures)} failures")
        print("features: " + ", ".join(f"{k} {v}" for k, v in sorted(self.features.items())))
        if self.failures:
            return 1
        if self.counts["runs"] and self.counts["runs"] == self.counts["not implemented"]:
            return 77
        return 0


def seeds(name, start, count):
    return [GENERATORS[name](s) for s in range(start, start + count)]


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--self-check", action="store_true")
    p.add_argument("--smoke", action="store_true")
    p.add_argument("--corpus", action="store_true", help="run the programs in corpus/")
    p.add_argument("--replay", metavar="GENERATOR:SEED")
    p.add_argument("--gen", choices=GENERATORS, default="program")
    p.add_argument("--start", type=int, default=0)
    p.add_argument("--count", type=int, default=0)
    p.add_argument("--minutes", type=float, default=0)
    p.add_argument("--configs", help="default; all, smoke[:N], or names from configs.py separated by commas; '*' at the end of a name")
    p.add_argument("--big", action="store_true", help="for the generators sequence, liftable and tiled: larger grids, compared with the engine's own scalar code without passes")
    p.add_argument("--opt", default="-O3", help="optimisation level of clang for the PTX")
    p.add_argument("--engine", help="command that plays the engine (default: gwrun)")
    p.add_argument("--no-host", action="store_true")
    p.add_argument("--strict", action="store_true", help="a clean refusal is a failure, too")
    p.add_argument("--reduce", action="store_true")
    p.add_argument("--budget", type=int, default=300, help="candidates that the reducer may try")
    p.add_argument("--save", metavar="DIR", help="store reduced programs there, in the format of the corpus")
    p.add_argument("--keep", metavar="DIR", help="work there and leave the files")
    p.add_argument("--jobs", type=int, default=2)
    options = p.parse_args()
    session = Session(options)
    start = time.time()

    if options.self_check:
        session.run(seeds("program", 0, 14) + seeds("sequence", 0, 8) + seeds("liftable", 0, 10) + seeds("tiled", 0, 6) + seeds("special", 0, len(gen_special.TEMPLATES)) + corpus.load(), [])
    elif options.smoke:
        chosen = configs.select(options.configs or "smoke:5", seed=1)
        session.run(seeds("program", 0, 14) + seeds("sequence", 0, 8) + seeds("liftable", 0, 10) + seeds("tiled", 0, 6) + seeds("special", 0, len(gen_special.TEMPLATES)) + corpus.load(), chosen, share=4)
    elif options.corpus:
        session.run(corpus.load(), configs.select(options.configs or "default"))
    elif options.replay:
        name, _, seed = options.replay.partition(":")
        session.run(seeds(name, int(seed), 1), configs.select(options.configs or "default"), options.opt)
    elif options.minutes:
        seed = int(start) % 1_000_000_000
        while time.time() - start < options.minutes * 60:
            print(f"seed {seed}", flush=True)
            for name in GENERATORS:
                session.run(seeds(name, seed, 12), configs.select(options.configs or "default", seed), ["-O3", "-O1", "-O2"][seed % 3])
            seed += 12
    else:
        for first in range(options.start, options.start + options.count, 24):
            session.run(seeds(options.gen, first, min(24, options.start + options.count - first)), configs.select(options.configs or "default", first), options.opt)
    code = session.finish()
    print(f"{time.time() - start:.1f} s")
    sys.stdout.flush()
    return code


if __name__ == "__main__":
    os.environ.setdefault("PYTHONDONTWRITEBYTECODE", "1")
    sys.exit(main())
