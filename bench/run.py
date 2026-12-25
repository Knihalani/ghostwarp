#!/usr/bin/env python3
"""Runs gwbench: one process per variant, rounds interleaved so that slow drifts of the machine hit all variants alike.

    run.py -o results.jsonl                        every workload and variant
    run.py -o r.jsonl --only triad,matmul:512      some workloads, all sizes or one
    run.py -o r.jsonl --variants gw,gw@GW_CONTRACT=fma,omp
                                                   gw@NAME=VALUE[,...]: the engine with environment variables, written with ';' between several

All variants of a workload run in one hold of tools/cpu-lock exclusive, so that everything that is compared ran under the same conditions."""
import argparse
import json
import os
import platform
import shlex
import statistics
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
NOT_AVAILABLE = 77


def environment(variant):
    """The best known settings for each runtime. Other runtimes must not leave spinning threads behind."""
    env = {k: v for k, v in os.environ.items() if not k.startswith("GW_LOCK_")}
    base, _, settings = variant.partition("@")
    if base.startswith("omp"):
        # Not OMP_PROC_BIND: libgomp, which comes with oneDNN, obeys it too, before libomp starts, and then all threads of libomp share one core.
        env.update(KMP_AFFINITY="granularity=fine,compact", KMP_BLOCKTIME="infinite")
    else:
        env.update(KMP_BLOCKTIME="0")
    if base == "pocl":
        env.update(POCL_AFFINITY="1")
    for setting in filter(None, settings.split(";")):
        name, _, value = setting.partition("=")
        env[name] = value
    return base, env


def program(gwbench, variant):
    return gwbench + "_pocl" if variant == "pocl" else gwbench


def run_groups(gwbench, budget):
    """Runs in the process that holds the lock. Reads groups [workload, size, variants, options] from standard input, runs as many as fit into the budget, at
    least one, and prints one JSON line per variant. The variants of one group are what will be compared, so they are never torn apart."""
    start = time.monotonic()
    for name, size, variants, options in json.load(sys.stdin):
        for variant in variants:
            base, env = environment(variant)
            p = subprocess.run([program(gwbench, base), name, str(size), base, *options], env=env, capture_output=True, text=True)
            if p.stdout.strip():
                record = json.loads(p.stdout)
            else:
                record = {"failed": p.stderr.strip()[-500:] or f"exit code {p.returncode}", "not_available": p.returncode == NOT_AVAILABLE}
            record.update(workload=name, size_number=size, variant=variant)
            print(json.dumps(record))
        if time.monotonic() - start > budget:
            break


def run_all(groups, mode, options):
    """Yields the records of all groups. Takes the CPU lock (mode: exclusive, shared or None) for short holds, as often as needed."""
    lock = [os.path.join(ROOT, "tools/cpu-lock"), mode] if mode else []
    hold = 900 if mode == "shared" else options.hold  # one wait in the queue is enough
    command = lock + [sys.executable, os.path.abspath(__file__), "--gwbench", options.gwbench, "--hold", str(hold), "--inside-lock"]
    while groups:
        p = subprocess.run(command, input=json.dumps(groups), capture_output=True, text=True)
        records = [json.loads(line) for line in p.stdout.splitlines()]
        done = {(r["workload"], r["size_number"]) for r in records}
        if p.returncode or not done:
            raise SystemExit(f"{shlex.join(command)}\nexit code {p.returncode}\n{p.stderr}")
        yield from records
        groups = [g for g in groups if (g[0], g[1]) not in done]


def merge(rounds):
    """One record out of the records of all rounds of a variant."""
    record = dict(rounds[0])
    for key in ("samples_taken", "samples_undisturbed"):
        record[key] = sum(r[key] for r in rounds)
    record["other_load"] = max(r["other_load"] for r in rounds)
    record["cold_s"] = statistics.median(r["cold_s"] for r in rounds)
    record["round_medians_s"] = [statistics.median(r["samples_s"]) for r in rounds]
    record["samples_s"] = [s for r in rounds for s in r["samples_s"]]
    if any(r.get("label") == "SKIPPED" for r in rounds):
        record["label"] = "SKIPPED"
    return record


def conditions():
    model = next((l.split(":")[1].strip() for l in open("/proc/cpuinfo") if l.startswith("model name")), platform.processor())
    revision = subprocess.run(["git", "-C", ROOT, "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    return {"cpu": model, "cpus": os.cpu_count(), "system": platform.platform(), "revision": revision, "time": time.strftime("%Y-%m-%d %H:%M UTC", time.gmtime()),
            "settings": {k: v for k, v in os.environ.items() if k.startswith(("GW_", "OMP_", "KMP_")) and not k.startswith(("GW_LOCK_", "GW_BUILD_"))}}


def save(path, rounds, verdicts):
    """Writes what is known so far. Returns the records. `wrong` says what is wrong with the result, None: not verified yet."""
    results = []
    for key, records in rounds.items():
        bad = next((r for r in records if "failed" in r), None)
        record = dict(bad) if bad else merge(records)
        if not bad:
            verdict = verdicts.get(key, {"wrong": None})
            record.update(error=verdict.get("error"), wrong=verdict.get("wrong", verdict.get("failed")))
        results.append(record)
    with open(path, "w") as out:
        out.writelines(json.dumps(r) + "\n" for r in [{"conditions": conditions()}, *results])
    return results


def choose(options):
    """[(workload, size, variants)] as the options want them."""
    wanted = [w.partition(":") for w in options.only.split(",")] if options.only else None
    chosen = []
    for line in subprocess.run([options.gwbench, "--list"], capture_output=True, text=True, check=True).stdout.splitlines():
        name, sizes, variants = line.split("\t")
        available = variants.split(",") + ["pocl"]
        if options.variants:
            available = [v for v in options.variants.split(",") if v.partition("@")[0] in available]
        for i, size in enumerate(map(int, sizes.split(","))):
            if wanted is not None:
                keep = any(w == name and (int(s) == size if s else i or options.small or name == "null") for w, _, s in wanted)
            else:
                keep = i or options.small or name == "null"
            if keep and available:
                chosen.append((name, size, available))
    return chosen


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("-o", "--output", help="JSON lines, one per variant; an existing file is replaced")
    a.add_argument("--only", help="workloads, separated by commas: name or name:size")
    a.add_argument("--variants", help="separated by commas; default: all")
    a.add_argument("--rounds", type=int, default=3)
    a.add_argument("--seconds", type=float, default=0.4, help="per variant and round")
    a.add_argument("--small", action="store_true", help="the smallest size of each workload too: they are meant for tests")
    a.add_argument("--unlocked", action="store_true", help="do not take the CPU lock: for trying things out")
    a.add_argument("--gwbench", default=os.environ.get("GWBENCH", os.path.join(ROOT, "build/release/bin/gwbench")))
    a.add_argument("--hold", type=float, default=12, help="seconds after which the exclusive lock is given back")
    a.add_argument("--inside-lock", action="store_true", help=argparse.SUPPRESS)
    o = a.parse_args()
    if o.inside_lock:
        run_groups(o.gwbench, o.hold)
        return 0
    if not o.output:
        a.error("-o is missing")

    chosen = choose(o)
    rounds, verdicts = {}, {}
    for r in range(o.rounds):
        # Drifts of the machine hit all variants alike. The scalar reference is slow and nobody's rival: once is enough.
        groups = [[name, size, [v for v in variants[::-1 if r % 2 else 1] if r == 0 or v != "scalar"], ["--seconds", str(o.seconds)]] for name, size, variants in chosen]
        for record in run_all([g for g in groups if g[2]], None if o.unlocked else "exclusive", o):
            rounds.setdefault((record["workload"], record["size_number"], record["variant"]), []).append(record)
        print(f"round {r + 1} of {o.rounds} done", file=sys.stderr, flush=True)
        save(o.output, rounds, verdicts)  # the lock may keep us waiting for long: what is there is there
    for record in run_all([[name, size, variants, ["--verify"]] for name, size, variants in chosen], None if o.unlocked else "shared", o):
        verdicts[record["workload"], record["size_number"], record["variant"]] = record
    results = save(o.output, rounds, verdicts)
    failed = False
    for r in results:
        if "failed" in r:
            failed = failed or not r["not_available"]
            text = ("not available: " if r["not_available"] else "FAILED: ") + r["failed"]
        else:
            failed = failed or bool(r["wrong"])
            text = f"{statistics.median(r['samples_s']) * 1e6:12.1f} us  {r.get('label', '')} {r.get('backend', '')} {r['wrong']}"
        print(f"{r['workload']:16s} {r['size_number']:<10d} {r['variant']:26s} {text}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
