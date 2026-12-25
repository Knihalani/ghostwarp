#!/usr/bin/env python3
"""Which planted bug is found by which generator, and after how many programs? A change to a generator must not lower the score.

gwref_bugged plays the engine, with one of the mistakes of tests/oracle/planted_bugs.h switched on at a time.

    score.py [--count N] [--bugs NAME,NAME]     the whole table
    score.py --quick                            for ctest: looks for each bug where FOUND_BY says that it was found, and elsewhere only if it is not there

Exit code 1 if a bug is missed.
"""
import argparse
import os
import sys
import tempfile
import time
from pathlib import Path

import configs
import differential
import opcodes
import toolchain as tc
from run_fuzz import GENERATORS, seeds

FIRST_SEED = 1000
# The cheapest source that finds a bug, from the table. Bugs that the opcode table finds are not listed.
FOUND_BY = {
    "shuffle-edge": "special", "tail-barrier": "program", "strided-cache": "program", "shuffle-clamp": "special", "vote-inactive": "special", "stale-scalar": "sequence",
    "stale-constant": "sequence", "stale-grid": "sequence", "short-struct": "program", "lost-host-write": "sequence", "elide-repeat": "liftable", "early-copy": "special",
    "early-free": "special", "partial-overwrite": "sequence", "printf-align": "special", "end-pointer": "special", "lost-unlock": "special"}

# Threads take turns quickly, as the lanes of a vector do.
PLAYS_ENGINE = [tc.GWREF_BUGGED, "--quantum", "3", "--max-steps", "20000000"]


def bugs():
    lines = tc.run([tc.GWREF_BUGGED, "--list-bugs"]).stdout.splitlines()
    return [line.split("\t") for line in lines]


class Opcodes:
    """The opcode table. Its results are compared with those of gwref, which opcodes.py has compared with exact arithmetic."""

    def __init__(self, sample, work):
        self.groups = opcodes.groups(sample=sample)
        self.work = work.path
        self.items = opcodes.write(self.groups, self.work, "ops")
        self.expected = [o.dumps[0] for o in tc.run_batch([tc.GWREF], self.items, self.work, "ops-ref")]

    def find(self, bug):
        """The number of variants with a wrong result, or None."""
        outcomes = tc.run_batch([tc.GWREF_BUGGED], self.items, self.work, "ops-bug", {**os.environ, "GWREF_BUG": bug})
        wrong = 0
        for g, expected, o in zip(self.groups, self.expected, outcomes):
            if o.code == tc.OK:
                wrong += sum(expected[a:b] != o.dumps[0][a:b] for a, b in g.result_ranges())
            else:
                wrong += len(g.variants)
        return wrong or None


class Programs:
    def __init__(self, name, count, work):
        self.name, self.count, self.work, self.cases = name, count, work, None

    def find(self, bug):
        """The number of programs until the first one that shows the bug, or None."""
        if self.cases is None:
            cases = differential.prepare(seeds(self.name, FIRST_SEED, self.count), self.work, host=False)
            self.cases = [c for c in cases if c.verdict == "valid"]
        config = configs.Config("bugged", {"GWREF_BUG": bug})
        summary = differential.check(self.cases, config, self.work, engine=PLAYS_ENGINE, verify=False)
        failed = {f.program.name for f in summary.failures}
        return next((i + 1 for i, c in enumerate(self.cases) if c.program.name in failed), None)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--count", type=int, default=48, help="programs per generator, twice as many for the many templates of special")
    p.add_argument("--bugs", help="only these")
    p.add_argument("--quick", action="store_true")
    options = p.parse_args()
    count = 24 if options.quick else options.count
    start = time.time()
    missed = []
    with tempfile.TemporaryDirectory(prefix="gwscore-") as d:
        work = tc.Workspace(Path(d))
        sources = {"opcodes": Opcodes(.3 if options.quick else 1.0, work), **{name: Programs(name, count * 2 if name == "special" else count, work) for name in GENERATORS}}
        print(f"{'planted bug':18} " + " ".join(f"{name:>9}" for name in sources) + "   what goes wrong")
        for bug, what in bugs():
            if options.bugs and bug not in options.bugs.split(","):
                continue
            order = sorted(sources, key=lambda name: name != FOUND_BY.get(bug, "opcodes"))
            found = {}
            for name in order:
                found[name] = sources[name].find(bug)
                if found[name] and options.quick:
                    break
            print(f"{bug:18} " + " ".join(f"{(found[name] or '-') if name in found else '':>9}" for name in sources) + f"   {what}", flush=True)
            if not any(found.values()):
                missed.append(bug)
    print("opcodes: number of instruction variants with a wrong result; others: programs until the first failure")
    print(f"missed: {', '.join(missed) or 'none'}; {time.time() - start:.1f} s")
    return 1 if missed else 0


if __name__ == "__main__":
    sys.exit(main())
