#!/usr/bin/env python3
"""The headline table: programs from toolkit/examples, compiled with gwcc and run through the whole engine, against tuned CPU code, pocl and the best libraries.

    headline.py -o results/headline.json     builds everything, checks every result, measures and writes the raw numbers; about 9 minutes
    headline.py --table results/headline.json   prints the table of an earlier run
    headline.py -o r.json --only matmul,sort --rounds 3

Every program compares its result with a reference (headline/reference.cpp) after its first run, before anything is timed, and again after the last one; a wrong
result is an error, not a number. One process per variant and round, rounds interleaved, all variants of one workload within one hold of tools/cpu-lock exclusive.
`first` is the first run in a new process with GW_CACHE=off, so it includes the compiler. GPU figures are bounds from data sheets (roofline.py): no GPU was run."""
import argparse
import glob
import json
import os
import statistics
import subprocess
import sys
import time

import roofline
from run import conditions

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SOURCES = os.path.join(HERE, "headline")

# Two settings that a user can make. By default a kernel may run on any back end, and a launch that finds the machine idle starts at once, without any planner
# pass (library calls instead of loops, for example). GW_BACKEND=wfv allows vector code only, GW_PROFILE=1 sends every launch through the planner.
SETTINGS = "GW_BACKEND=wfv;GW_PROFILE=1"


def engine(argument="", contract=""):
    """The engine as it comes, with SETTINGS, and with SETTINGS and a relaxed contract."""
    names = ["gw", "gw@" + SETTINGS] + (["gw@" + SETTINGS + ";GW_CONTRACT=" + contract] if contract else [])
    return [n + (" " + argument if argument else "") for n in names]


# (workload, size, variants). A variant is PROGRAM[@SETTING;...] [ARGUMENT].
SUITE = [
    ("launch", 1, ["gw empty", "gw small", "pocl basic empty", "pocl pthread empty", "pocl basic small", "pocl pthread small", "omp empty region"]),
    ("launch", 1000, ["gw empty", "gw small", "pocl basic empty", "pocl pthread empty", "pocl basic small", "pocl pthread small"]),
    ("matmul", 512, [*engine(contract="all"), *engine("tiled"), "omp", "OpenBLAS", "oneDNN", "pocl pthread"]),
    ("matmul", 1024, ["gw@" + SETTINGS, "gw@" + SETTINGS + ";GW_CONTRACT=all", *engine("tiled"), "omp", "OpenBLAS", "oneDNN", "pocl pthread"]),
    ("jacobi", 4096, [*engine(), "omp", "omp streaming", "omp time-tiled", "pocl pthread"]),
    ("dft", 8192, [*engine(contract="spectral"), "omp", "omp table", "FFTW", "pocl pthread"]),
    ("nbody", 16384, [*engine(contract="all"), "omp", "pocl pthread"]),
    ("mandelbrot", 1920, [*engine(), "omp", "pocl pthread"]),
    ("histogram", 1 << 26, [*engine(), *engine("shared"), "omp", "pocl pthread shared"]),
    ("scan", 1 << 18, [*engine(), "omp", "TBB"]),
    ("scan", 1 << 24, [*engine(), "omp", "TBB"]),
    ("sort", 1 << 20, [*engine(), "omp", "omp radix", "std::sort", "TBB", "numpy", "pocl pthread"]),
    ("reduction", 1 << 26, [*engine(), "omp", "TBB"]),
]
# Seconds per launch, or nobody's rival: one round. The basic device of pocl has one thread and loses to pthread wherever a launch takes longer than waking threads.
ONCE = [("matmul", 1024, ["gw", "pocl basic"]), ("jacobi", 4096, ["pocl basic"]), ("dft", 8192, ["pocl basic"]), ("nbody", 16384, ["pocl basic"]),
        ("mandelbrot", 1920, ["pocl basic"]), ("histogram", 1 << 26, ["pocl basic shared"]), ("sort", 1 << 20, ["pocl basic"])]


def build(directory):
    release = os.path.join(ROOT, "build/release")
    gwcc = os.path.join(release, "toolkit/bin/gwcc")
    if not os.path.exists(gwcc):
        sys.exit("build the release preset first")
    os.makedirs(os.path.join(directory, "references"), exist_ok=True)
    clang = os.environ.get("GW_CLANG", "clang++-18")
    commands = [[gwcc, "-O3", "-std=c++20", "-I" + os.path.join(ROOT, "include"), f, "-o", os.path.join(directory, os.path.basename(f)[:-3]), "-lghostwarp"]
                for f in sorted(glob.glob(os.path.join(SOURCES, "*.cu")))]
    commands.append([clang, "-std=c++20", "-O3", "-march=native", "-mprefer-vector-width=512", "-ffast-math", "-fveclib=libmvec", "-fopenmp", "cpu.cpp",
                     "../baselines_tuned.cpp", "-o", directory + "/cpu", "-lopenblas", "-ldnnl", "-lfftw3f", "-ltbb", "-lmvec", "-lm"])
    commands.append([clang, "-std=c++20", "-O2", f'-DHEADLINE_SOURCE_DIR="{SOURCES}"', "pocl.cpp", "-o", directory + "/pocl", "-lOpenCL"])
    commands.append([clang, "-std=c++20", "-O2", "-ffp-contract=off", "reference.cpp", "-o", directory + "/reference"])
    running = []
    for c in commands:
        if len(running) == 4:
            finish(running.pop(0))
        running.append((c, subprocess.Popen(c, cwd=SOURCES, env=os.environ | {"GW_CLANG": clang}, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)))
    for r in running:
        finish(r)
    for workload, size, _ in SUITE:
        if workload != "launch":
            subprocess.run([directory + "/reference", "--variant", workload, "--size", str(size), "--references", directory + "/references"], check=True)


def finish(job):
    command, process = job
    output, _ = process.communicate()
    if process.returncode:
        sys.exit(" ".join(command) + "\n" + output)


def command_of(directory, workload, size, variant):
    program, _, argument = variant.partition(" ")
    program, _, settings = program.partition("@")
    env = {k: v for k, v in os.environ.items() if not k.startswith("GW_")} | {"KMP_BLOCKTIME": "0", "OMP_NUM_THREADS": "4", "OPENBLAS_NUM_THREADS": "4"}
    options = ["--size", str(size), "--references", directory + "/references"]
    if program == "gw":
        env |= {"GW_CACHE": "off", "GW_LOG": "2"} | dict(s.split("=", 1) for s in settings.split(";") if s)
        return [f"{directory}/{workload}", *options, *(["--variant", argument] if argument else [])], env
    if program == "pocl":
        device, _, kernel = argument.partition(" ")
        env |= {"POCL_DEVICES": device, "POCL_AFFINITY": "1"}
        return [directory + "/pocl", *options, "--variant", workload + (":" + kernel if kernel else "")], env
    if program == "numpy":
        return [sys.executable, os.path.abspath(__file__), "--numpy-sort", f"{directory}/references/sort-{size}"], env
    if program == "omp":
        # Its best settings. Not OMP_PROC_BIND: libgomp, which comes with oneDNN, obeys it too and leaves one core for all threads of libomp.
        env |= {"KMP_AFFINITY": "granularity=fine,compact", "KMP_BLOCKTIME": "infinite"}
    return [directory + "/cpu", *options, "--variant", f"{workload}:{variant}"], env


def run_inside_lock(directory, workload, size, variants, seconds):
    for variant in variants:
        command, env = command_of(directory, workload, size, variant)
        if "--size" in command:
            command += ["--seconds", str(seconds)]
        p = subprocess.run(command, env=env, capture_output=True, text=True)
        record = json.loads(p.stdout) if p.returncode == 0 else {"failed": p.stderr.strip()[-600:] or f"exit code {p.returncode}"}
        words = (": compiled ", " wins with ", "lift: ")
        record["log"] = [line.removeprefix("ghostwarp: ")[:200] for line in p.stderr.splitlines() if any(w in line for w in words)][-8:]
        print(json.dumps(record | {"variant": variant}), flush=True)


def numpy_sort(path):
    import numpy as np
    expected = np.fromfile(path, dtype=np.uint32)
    keys = np.random.default_rng(1).permutation(expected)
    times = []
    for _ in range(30):
        work = keys.copy()
        start = time.perf_counter()
        work.sort()
        times.append(time.perf_counter() - start)
        if not np.array_equal(work, expected):
            sys.exit("wrong result")
    print(json.dumps({"first_s": times[0], "samples_s": times[5:], "error": 0, "same_bits": True, "version": np.__version__}))


def measure(options, directory):
    only = set(options.only.split(",")) if options.only else None
    results = {}
    noise = []
    rounds = [(r, s) for r in range(options.rounds) for s in SUITE] + [(0, s) for s in ONCE]
    for number, (workload, size, variants) in rounds:
        if only and workload not in only:
            continue
        ordered = variants[::-1] if number % 2 else variants
        command = [os.path.join(ROOT, "tools/cpu-lock"), "exclusive", sys.executable, os.path.abspath(__file__), "--inside-lock",
                   json.dumps([directory, workload, size, ordered, options.seconds])]
        p = subprocess.run(command, capture_output=True, text=True)
        disturbed = [line for line in p.stderr.splitlines() if "other programs used" in line]
        noise += [f"round {number + 1}, {workload} {size}: {line}" for line in disturbed]
        records = [json.loads(line) for line in p.stdout.splitlines()]
        if len(records) != len(variants):
            print(p.stderr, file=sys.stderr)
        for r in records:
            entry = results.setdefault((workload, size, r["variant"]), {"workload": workload, "size": size, "variant": r["variant"], "rounds": []})
            r["disturbed"] = bool(disturbed)
            entry["rounds"].append(r)
            if "failed" in r:
                print(f"FAILED {workload} {size} {r['variant']}: {r['failed']}", file=sys.stderr)
        print(f"round {number + 1}: {workload} {size}{' DISTURBED' if disturbed else ''}", file=sys.stderr, flush=True)
    return {"conditions": conditions() | {"suite": "headline", "rounds": options.rounds, "seconds_per_sample_run": options.seconds, "noise": noise},
            "results": [summarise(e, directory) for e in results.values()]}


def summarise(entry, directory):
    good = [r for r in entry["rounds"] if "failed" not in r]
    clean = [r for r in good if not r["disturbed"]] or good
    if clean:
        medians = [statistics.median(r["samples_s"]) for r in clean]
        entry.update(median_s=statistics.median(medians), fastest_round_s=min(medians), slowest_round_s=max(medians), rounds_counted=len(clean),
                     first_s=statistics.median(r["first_s"] for r in clean))
    entry["gpu_lower_bounds_s"] = gpu_bounds(entry["workload"], entry["size"], directory)
    return entry


def work_of(workload, n, directory):
    """Operations and bytes of the program as written, counted low where in doubt. (operations, bytes, launches)"""
    if workload == "matmul":
        return 2 * n**3, 12 * n * n, 1
    if workload == "jacobi":
        return 100 * 4 * n * n, 100 * 8 * n * n, 100
    if workload == "dft":
        return 15 * n * n, 16 * n, 1  # sin and cos count as one operation each
    if workload == "nbody":
        return 20 * n * n, 32 * n, 1
    if workload == "mandelbrot":  # double precision, taken at the fp32 rate, which no GPU reaches
        from array import array
        steps = array("i")
        with open(f"{directory}/references/mandelbrot-{n}", "rb") as f:
            steps.frombytes(f.read())
        return 10 * sum(steps), 4 * len(steps), 1
    if workload == "histogram":
        return n, n, 1
    if workload == "scan":
        return 3 * n, 16 * n, 3 if n <= 1 << 18 else 5
    if workload == "sort":
        k = n.bit_length() - 1
        return 2 * n * k * (k + 1) // 2, 6 * n * k * (k + 1) // 2, k * (k + 1) // 2
    return n, 4 * n, 1  # reduction


def gpu_bounds(workload, size, directory):
    specs = roofline.specs()
    model = specs["launch_model"]
    if workload == "launch":  # not a bound: published measurements on Pascal and Volta
        return {"published, other GPUs": (model["null_kernel_total_us"] if size == 1 else model["stream_overhead_us"]) * 1e-6}
    operations, traffic, launches = work_of(workload, size, directory)
    work = {"launches": launches, "fp32_operations": operations, "int32_operations": 0, "bytes": traffic}
    bounds = {}
    for gpu in specs["gpus"]:
        b = roofline.bound(gpu, work, model)
        bounds[gpu["name"]] = b.isolated if launches == 1 else b.stream
    return bounds


def show(seconds):
    for unit, scale in (("s", 1), ("ms", 1e3), ("us", 1e6)):
        if seconds * scale >= 1:
            return f"{seconds * scale:.3g} {unit}"
    return f"{seconds * 1e9:.3g} ns"


def table(data):
    print("| workload | size | variant | warm median | rounds from .. to | first run | what ran |\n|---|---|---|---|---|---|---|")
    for e in data["results"]:
        if "median_s" not in e:
            print(f"| {e['workload']} | {e['size']} | {e['variant']} | FAILED | | | {e['rounds'][0].get('failed', '')[:100]} |")
            continue
        r = e["rounds"][-1]
        counters = r.get("counters", {})
        ran = ""
        if e["variant"].startswith("gw"):
            if counters.get("threads.skipped"):
                ran = "REPLACED by a library algorithm (threads skipped)"
            elif counters.get("timetile.launches"):
                ran = "time-tiled"
            else:
                ran = "the kernel as written"
        print(f"| {e['workload']} | {e['size']} | {e['variant']} | {show(e['median_s'])} | {show(e['fastest_round_s'])} .. {show(e['slowest_round_s'])} | {show(e['first_s'])} | {ran} |")
    print("\nGPU, lower bounds from data sheets for the program as written, no GPU was run:\n")
    seen = set()
    for e in data["results"]:
        if (e["workload"], e["size"]) not in seen:
            seen.add((e["workload"], e["size"]))
            print(f"- {e['workload']} {e['size']}: " + ", ".join(f"{k} {show(v)}" for k, v in e["gpu_lower_bounds_s"].items()))


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("-o", "--output")
    a.add_argument("--table", metavar="FILE")
    a.add_argument("--only", help="workloads, separated by commas")
    a.add_argument("--rounds", type=int, default=5)
    a.add_argument("--seconds", type=float, default=0.3, help="measured time per variant and round")
    a.add_argument("--directory", default=os.path.join(ROOT, "build/release/headline"), help="for the programs and references")
    a.add_argument("--inside-lock", help=argparse.SUPPRESS)
    a.add_argument("--numpy-sort", help=argparse.SUPPRESS)
    o = a.parse_args()
    if o.numpy_sort:
        return numpy_sort(o.numpy_sort)
    if o.inside_lock:
        return run_inside_lock(*json.loads(o.inside_lock))
    if o.table:
        with open(o.table) as f:
            return table(json.load(f))
    if not o.output:
        a.error("-o or --table is missing")
    build(o.directory)
    data = measure(o, o.directory)
    with open(o.output, "w") as f:
        json.dump(data, f, indent=1)
    table(data)
    return 1 if any("failed" in r for e in data["results"] for r in e["rounds"]) else 0


if __name__ == "__main__":
    sys.exit(main())
