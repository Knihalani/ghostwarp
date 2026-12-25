#!/usr/bin/env python3
"""Tables from the results of run.py. Prints no ratio that the data does not support.

    report.py results.jsonl [--subject gw]     markdown on standard output
    report.py --specs                          the GPU figures with their sources
    report.py --self-check                     tests of the arithmetic in this directory

Times are medians. "x faster" is a ratio of medians with a 95 % bootstrap interval; if the interval contains 1, or the difference is below 5 %, the
table says so. THROUGHPUT: every thread has executed. SKIPPED: some results were obtained without running their arithmetic."""
import argparse
import json
import random
import statistics
import sys

import roofline

CONTRACT_BITS = ["fma", "approx_math", "fp32_faithful", "reassoc", "bf16", "spectral", "algebraic", "tolerance", "ftz"]


def median(record):
    return statistics.median(record["samples_s"])


def show_time(seconds):
    for unit, factor in (("ns", 1e9), ("us", 1e6), ("ms", 1e3)):
        if seconds * factor < 1000:
            return f"{seconds * factor:.3g} {unit}"
    return f"{seconds:.3g} s"


def contract_name(bits):
    return "+".join(name for i, name in enumerate(CONTRACT_BITS) if int(bits) >> i & 1) or "exact"


def remarks(record):
    """What a reader has to know before believing the figure."""
    found = []
    samples = sorted(record["samples_s"])
    n = len(samples)
    quartile, upper = samples[n // 4], samples[3 * n // 4]
    if record["samples_undisturbed"] < min(5, record["samples_taken"]):
        found.append("few undisturbed samples")
    if n >= 12 and upper > 1.5 * quartile:
        found.append("two speeds")
    elif upper - quartile > 0.1 * statistics.median(samples):
        found.append("noisy")
    rounds = record.get("round_medians_s", [])
    if len(rounds) > 1 and max(rounds) > 1.15 * min(rounds):
        found.append("rounds differ")
    if record["other_load"] > 0.05:
        found.append("other programs were running")
    if record.get("denormals"):
        found.append("computed with subnormals")
    if record.get("wrong", "") is None:
        found.append("result not verified")
    elif record.get("wrong"):
        found.append("WRONG RESULT: " + record["wrong"])
    return found


def ratio(slow, fast, resamples=1000):
    """median(slow) / median(fast) with a 95 % interval."""
    dice = random.Random(1)
    a, b = slow["samples_s"], fast["samples_s"]
    drawn = sorted(statistics.median(dice.choices(a, k=len(a))) / statistics.median(dice.choices(b, k=len(b))) for _ in range(resamples))
    return median(slow) / median(fast), drawn[int(0.025 * resamples)], drawn[int(0.975 * resamples)]


def say(other, subject):
    """How the subject compares with the other one."""
    middle, low, high = ratio(other, subject)
    if low <= 1 <= high or 0.95 < middle < 1.05:
        return "no measurable difference"
    if middle > 1:
        return f"{middle:.3g}x faster [{low:.3g}, {high:.3g}]"
    return f"{1 / middle:.3g}x slower [{1 / high:.3g}, {1 / low:.3g}]"


def table(header, rows):
    return "\n".join(["| " + " | ".join(header) + " |", "|---" * len(header) + "|"] + ["| " + " | ".join(r) + " |" for r in rows])


def report(conditions, records, subject):
    groups = {}
    for r in records:
        groups.setdefault((r["workload"], r["size_number"]), {})[r["variant"]] = r
    measured, missing, details, gpu_rows = [], [], [], []
    data = roofline.specs()
    for (workload, size), variants in groups.items():
        for name, r in variants.items():
            if "failed" in r:
                missing.append(f"* {workload} {size}, {name}: {'not available' if r['not_available'] else 'FAILED'}: {r['failed']}")
        good = {name: r for name, r in variants.items() if "failed" not in r}
        for name, r in good.items():
            s = sorted(r["samples_s"])
            details.append([r["title"], r["size"], name, show_time(median(r)), show_time(s[0]), f"{show_time(s[len(s) // 4])} to {show_time(s[3 * len(s) // 4])}",
                            f"{r['items'] / median(r) / 1e9:.3g} G {r['item']}/s", f"{r['samples_undisturbed']} of {r['samples_taken']}", show_time(r["cold_s"]), "; ".join(remarks(r))])
        g = good.get(subject)
        if not g or g.get("wrong"):
            continue
        rivals = [r for name, r in good.items() if name.partition("@")[0] not in ("scalar", "gw") and not r.get("wrong") and name != "omp flushing subnormals"]
        best = min(rivals, key=median, default=None)
        measured.append([g["title"], g["size"], show_time(median(g)), g.get("label", ""), g.get("backend", "") + (f" ({g['passes']})" if g.get("passes") else ""), contract_name(g.get("contract", 0)),
                         say(good["scalar"], g) if "scalar" in good else "-", f"{best['variant']}: {say(best, g)}" if best else "-", "; ".join(remarks(g))])
        cells = []
        for gpu in data["gpus"]:
            b = roofline.bound(gpu, g, data["launch_model"])
            cells.append(f"{median(g) / b.stream:.3g}x ({b.limit})")
        gpu_rows.append([g["title"], g["size"], g.get("label", "")] + cells)

    parts = ["## Conditions", "", "\n".join(f"* {k}: {v}" for k, v in conditions.items()), "",
             "## Against the best alternative on this CPU", "",
             table(["workload", "size", subject, "label", "back end", "contract used", "against scalar", "against the best of the others", "remarks"], measured), "",
             "## Against the data sheets of GPUs", "",
             "Measured time here, divided by the least time that the GPU needs according to its data sheet at 100 % of its peak. Computed, not measured on a GPU: a real one",
             "is slower than this bound. 1x: as fast as the bound; larger: slower than the bound.", "",
             table(["workload", "size", "label"] + [g["name"] for g in data["gpus"]], gpu_rows), "",
             "## All measurements", "",
             table(["workload", "size", "variant", "median", "best", "middle half", "rate", "undisturbed samples", "first run", "remarks"], details)]
    if missing:
        parts += ["", "## Not measured", "", "\n".join(missing)]
    parts += ["", "## GPU figures", "", roofline.spec_table()]
    return "\n".join(parts)


def self_check():
    def record(samples, **more):
        return dict(dict(samples_s=samples, samples_taken=len(samples), samples_undisturbed=len(samples), other_load=0.0), **more)

    steady, twice, wide = record([1.0, 1.01, 0.99] * 5), record([2.0, 2.02, 1.98] * 5), record([0.5, 1.0, 1.6] * 5)
    assert say(twice, steady).startswith("2x faster"), say(twice, steady)
    assert say(steady, twice).startswith("2x slower"), say(steady, twice)
    assert say(steady, steady) == "no measurable difference"
    assert say(steady, wide) == "no measurable difference"
    assert remarks(steady) == [] and "two speeds" in remarks(wide)
    assert "few undisturbed samples" in remarks(dict(steady, samples_undisturbed=1))
    assert remarks(dict(steady, round_medians_s=[1.0, 1.5])) == ["rounds differ"]
    assert remarks(dict(steady, wrong="")) == [] and remarks(dict(steady, wrong=None)) == ["result not verified"] and "WRONG" in remarks(dict(steady, wrong="x"))[0]
    assert contract_name(0) == "exact" and contract_name(1 | 256) == "fma+ftz"
    assert show_time(2.5e-7) == "250 ns" and show_time(0.0125) == "12.5 ms" and show_time(3) == "3 s"

    gpu = {"fp32": {"v": 1.0}, "mem_bw": {"v": 100.0}, "l2_mb": {"v": 1.0}}
    model = {"stream_overhead_us": 1.0, "null_kernel_total_us": 9.0}

    def bound(**work):
        return roofline.bound(gpu, dict(dict(launches=1, fp32_operations=0, int32_operations=0, bytes=0), **work), model)

    assert bound(fp32_operations=1e12).stream == 1.0 and bound(fp32_operations=1e12).limit == "compute"
    assert bound(bytes=2**20).limit == "launches"                          # fits into L2
    assert abs(bound(bytes=1e11 + 2**20).stream - 1.0) < 1e-9 and bound(bytes=1e11).limit == "bandwidth"
    assert abs(bound(launches=1000).stream - 1e-3) < 1e-12
    assert abs(bound(fp32_operations=1e12).isolated - 1.000009) < 1e-9

    data = roofline.specs()
    for g in data["gpus"]:
        for key, _ in roofline.FIGURES:
            figure = g.get(key)
            if figure is None:
                assert key in ("bf16", "fp16"), f"{g['id']} has no {key}"
                continue
            assert figure["source"].startswith("https://") and figure["kind"] in roofline.KIND_LABELS and roofline.value(figure) > 0, (g["id"], key)
    assert roofline.spec_table().count("https://") >= 6

    sample = record([1e-3] * 15, workload="triad", title="triad", size="2^24", size_number=1 << 24, item="elements", items=2**24, launches=1, fp32_operations=2**25, int32_operations=0,
                    bytes=12 * 2**24, cold_s=0.1)
    text = report({"cpu": "none"}, [dict(sample, variant="gw", label="SKIPPED", backend="wfv", contract=0), dict(sample, variant="omp", samples_s=[2e-3] * 15),
                                    dict(sample, variant="scalar", samples_s=[1e-2] * 15), {"workload": "triad", "size_number": 1 << 24, "variant": "pocl", "failed": "no", "not_available": True}], "gw")
    assert "SKIPPED" in text and "omp: 2x faster" in text and "10x faster" in text and "pocl: not available" in text
    print("ok")


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("results", nargs="?")
    a.add_argument("--subject", default="gw")
    a.add_argument("--specs", action="store_true")
    a.add_argument("--self-check", action="store_true")
    o = a.parse_args()
    if o.self_check:
        return self_check()
    if o.specs:
        return print(roofline.spec_table())
    if not o.results:
        a.error("no results given")
    with open(o.results) as f:
        lines = [json.loads(line) for line in f]
    print(report(lines[0]["conditions"], lines[1:], o.subject))


if __name__ == "__main__":
    sys.exit(main())
