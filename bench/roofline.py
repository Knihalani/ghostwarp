"""How fast a GPU could be at best, from its data sheet. No GPU is available here: nothing in this file is a measurement of one.

    compute  = operations / peak rate                                int32 at the fp32 rate
    memory   = launches x max(0, bytes per launch - L2) / bandwidth  L2 still warm from the launch before
    stream   = max(compute, memory, launches x launch overhead)      a saturated stream of launches
    isolated = max(compute, memory) + latency of an empty kernel     one launch, then the host waits

Everything on the GPU's side is taken at 100 % of its peak, so the times are lower bounds: a real GPU needs longer. The launch figures were published for
other GPUs (gpu_specs.json says where) and are an assumption for these.
"""
import json
import os
from dataclasses import dataclass

SPECS_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "gpu_specs.json")
KIND_LABELS = {"spec": "published", "derived": "derived", "third_party": "third party", "measured_other_gpu": "published for another GPU"}
FIGURES = [("fp32", "fp32 TFLOPS"), ("fp16", "fp16 TFLOPS"), ("bf16", "bf16 TFLOPS"), ("int8", "int8 TOPS"), ("mem_bw", "memory GB/s"), ("l2_mb", "L2 MiB"),
           ("pcie", "PCIe GB/s per direction"), ("tdp", "TDP W")]


def specs():
    with open(SPECS_FILE) as f:
        return json.load(f)


@dataclass
class Bound:
    stream: float    # seconds
    isolated: float
    limit: str       # compute, bandwidth or launches


def bound(gpu, work, launch_model):
    """work: a record of gwbench."""
    launches = max(1, work["launches"])
    operations = work["fp32_operations"] + work["int32_operations"]
    compute = operations / (gpu["fp32"]["v"] * 1e12)
    memory = launches * max(0.0, work["bytes"] / launches - gpu["l2_mb"]["v"] * 2**20) / (gpu["mem_bw"]["v"] * 1e9)
    overhead = launches * launch_model["stream_overhead_us"] * 1e-6
    stream = max(compute, memory, overhead)
    limit = "launches" if stream == overhead else "compute" if stream == compute else "bandwidth"
    return Bound(stream, max(compute, memory) + launch_model["null_kernel_total_us"] * 1e-6, limit)


def value(figure):
    return figure.get("v", figure.get("bw"))


def spec_table():
    """Markdown: every figure with its label and the number of its source, then the sources."""
    data = specs()
    sources = []

    def cite(url):
        if url not in sources:
            sources.append(url)
        return f"[{sources.index(url) + 1}]"

    lines = ["| GPU | year | " + " | ".join(title for _, title in FIGURES) + " |", "|---" * (len(FIGURES) + 2) + "|"]
    for gpu in data["gpus"]:
        cells = [gpu["name"], str(gpu["year"])]
        for key, _ in FIGURES:
            figure = gpu.get(key)
            cells.append(f"{value(figure):g} {KIND_LABELS[figure['kind']]} {cite(figure['source'])}" if figure else "-")
        lines.append("| " + " | ".join(cells) + " |")
    model = data["launch_model"]
    lines += ["", f"Launch overhead {model['stream_overhead_us']} us in a stream, {model['null_kernel_total_us']} us for an empty kernel with synchronisation: "
              f"{KIND_LABELS[model['kind']]} {cite(model['source'])}.", ""]
    lines += [f"[{i + 1}]: {url}" + "  " for i, url in enumerate(sources)]
    return "\n".join(lines)


if __name__ == "__main__":
    print(spec_table())
