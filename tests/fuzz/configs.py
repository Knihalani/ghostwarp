"""The configuration matrix: every way to run the engine that must not change the result (docs/ARCHITECTURE.md section 14)."""
import os
import random
from dataclasses import dataclass, field

PASSES = ["elide", "lift", "time-tile", "loops", "fuse", "place"]          # built in, on by default
OPTIONAL_PASSES = ["elide-repeats", "reuse", "prune"]                      # off by default, or later teams
BACKENDS = ["wfv", "reform", "tier0", "scalar", "interp"]
ISAS = ["generic", "avx2", "avx512base", "avx512", "amx"]


@dataclass
class Config:
    name: str
    env: dict = field(default_factory=dict)
    args: list = field(default_factory=list)   # options of the tool
    repeat: int = 1
    ordered_ok: bool = True                    # may run programs whose threads wait for each other
    oracle_args: tuple = ()                    # options of gwref that give the result this configuration has to match
    flush: bool = False                        # compare subnormal numbers as zero
    integers_only: bool = False                # only programs without floating point
    tool: str = "gwrun"                        # or "cuda": a CUDA program of its own, see cuda_program.py; or "frontend": ptx_leg.cpp


def matrix():
    """All configurations, the most telling ones first."""
    c = [Config("default"),
         Config("repeat", args=["--repeat", "4"], repeat=4),
         Config("repeat-sync-compile", {"GW_BACKGROUND": "0"}, ["--repeat", "3"], repeat=3)]
    c += [Config(f"backend={b}", {"GW_BACKEND": b}) for b in BACKENDS]
    c += [Config(f"isa={i}", {"GW_ISA": i}) for i in ISAS]
    c += [Config(f"width={w}", {"GW_WIDTH": str(w)}) for w in (128, 256, 512)]
    c += [Config(f"jam={j}", {"GW_JAM": str(j)}) for j in (1, 3, 8)]
    c += [Config(f"variant={v}", {"GW_VARIANT": str(v), "GW_BACKGROUND": "0"}) for v in range(8)]
    c += [Config("threads=1", {"GW_THREADS": "1"}),
          Config("threads=2", {"GW_THREADS": "2"}),
          Config("threads=4,random", {"GW_THREADS": "4", "GW_SCHED_SEED": "1", "GW_CHUNK": "1"}),
          Config("threads=4,random2", {"GW_THREADS": "4", "GW_SCHED_SEED": "77", "GW_CHUNK": "3"})]
    c += [Config("eager", {"GW_EAGER": "1"}),
          Config("lazy-sync", {"GW_LAZY_SYNC": "1"}),
          Config("sync-each", args=["--sync"]),
          Config("launch-args", args=["--launch-args"]),
          Config("check", {"GW_CHECK": "1"}),
          Config("guard", {"GW_GUARD": "1"}),
          Config("no-amx", {"GW_AMX": "0"}),
          Config("no-tune", {"GW_TUNE": "0"}),
          Config("pad=64", args=["--pad", "64"]),
          Config("pad=8", args=["--pad", "8"])]
    # Users have the cache of compiled code on: the first run fills it, the second one, another process, runs what it finds there.
    c += [Config("cache=cold", {"GW_CACHE": "@", "GW_BACKGROUND": "0"}, ["--repeat", "2"], repeat=2),
          Config("cache=warm", {"GW_CACHE": "@"}, ["--repeat", "2"], repeat=2)]
    c += [Config("passes=none", {"GW_PASSES": "none"})]
    c += [Config(f"passes=-{p}", {"GW_PASSES": f"-{p}"}) for p in PASSES]
    c += [Config(f"passes=only:{p}", {"GW_PASSES": f"only:{p}"}) for p in PASSES]
    c += [Config("passes=+elide-repeats", {"GW_PASSES": "+elide-repeats"})]
    c += [Config("cuda", tool="cuda"),
          Config("frontend=interp", args=["--interp"], tool="frontend"),
          Config("frontend=lower", args=["--lower"], tool="frontend", ordered_ok=False)]
    c += [Config("contract=ftz", {"GW_CONTRACT": "ftz"}, oracle_args=("--ftz",), flush=True),
          Config("contract=all", {"GW_CONTRACT": "all"}, integers_only=True)]  # permits other floating-point results, never other integers
    return c


def select(text, seed=0):
    """'all', 'smoke' (default, repeat, and a few others that depend on the seed, all of them through gwrun), or a comma list of names; a name may end in '*'."""
    every = matrix()
    if text == "all":
        return every
    if text.startswith("smoke"):
        count = int(text.partition(":")[2] or 4)
        return every[:2] + random.Random(seed).sample([c for c in every[2:] if c.tool == "gwrun"], count)
    chosen = []
    # A name may contain commas itself: match longest first.
    names = {c.name: c for c in every}
    rest = text
    while rest:
        name = max((n for n in names if rest == n or rest.startswith(n + ",")), key=len, default=None)
        if name:
            chosen.append(names[name])
            rest = rest[len(name) + 1:]
            continue
        word, _, rest = rest.partition(",")
        found = [c for c in every if word.endswith("*") and c.name.startswith(word[:-1])]
        if not found:
            raise SystemExit(f"unknown configuration '{word}'. Known: {', '.join(names)}")
        chosen += found
    return chosen


def environment(config, cache="off"):
    """The environment of gwrun: the caller's, without its GW_ settings, plus those of the configuration. cache: the directory for configurations that want one."""
    env = {k: v for k, v in os.environ.items() if not k.startswith("GW_")}
    env.setdefault("GW_CACHE", "off")     # what is under test is the compiler, not its cache
    env.update({k: str(cache) if v == "@" else v for k, v in config.env.items()})
    return env
