"""Programs worth keeping: corpus/*.cu and *.ptx. Each file is complete; its head comment says how to run it:

    // why: what it found, and where
    // layout: in 1024 u32, out 1024 f32
    // flags: ordered prints flush invalid host
    // spec: buf in 1024 i32 1
    // spec: launch k 1 1 1 256 1 1

A file with several kernels may have several such programs, each introduced by `// run: NAME`. `// kernels: judge` instead of layout and spec: the file has many kernels name_BX_BY_BZ_GX_GY with one common signature, see judge_spec().
`// ordered: NAME ...` lists those among them whose threads wait for each other, `// undefined: NAME ...` those that a conforming GPU need not run correctly.
"""
import re
from pathlib import Path

from toolchain import Program

DIRECTORY = Path(__file__).resolve().parent / "corpus"
JUDGE_WORDS, JUDGE_OUT = 5120, 1 << 16    # four words per thread and room for lists behind them


def load(directory=DIRECTORY):
    programs = []
    for path in sorted(Path(directory).glob("*")):
        if path.suffix in (".cu", ".ptx"):
            programs += read(path)
    return programs


def read(path):
    text = path.read_text()
    runs = [("", {})]
    for key, value in re.findall(r"^// (why|run|layout|flags|spec|kernels|ordered|undefined): ?(.*)$", text, re.M):
        if key == "run":
            runs.append((f".{value}", {}))
        else:
            runs[-1][1].setdefault(key, []).append(value)
    programs = []
    for suffix, head in runs:
        flags = set(" ".join(head.get("flags", [])).split())
        common = dict(ptx=text if path.suffix == ".ptx" else "", source=text if path.suffix == ".cu" else "", features={"corpus"}, ordered="ordered" in flags,
                      prints="prints" in flags, flush="flush" in flags, host="host" in flags, maybe_invalid="invalid" in flags)
        if head.get("kernels") == ["judge"]:
            waiting, undefined = (" ".join(head.get(key, [])).split() for key in ("ordered", "undefined"))
            for k in kernels(text, path.suffix):
                if re.search(r"(_\d+){5}$", k) and k.split("_")[0] not in undefined:
                    programs.append(Program(name=f"{path.stem}.{k}", spec=judge_spec(k), layout=judge_layout(), **dict(common, ordered=k.split("_")[0] in waiting)))
        elif "spec" in head:
            layout = [(n, int(size), kind) for n, size, kind in (row.split() for row in ", ".join(head["layout"]).split(", "))]
            programs.append(Program(name=path.stem + suffix, spec="\n".join(head["spec"]) + "\n", layout=layout, **common))
    return programs


def kernels(text, suffix):
    return re.findall(r"\.entry\s+(\w+)" if suffix == ".ptx" else r"^KERNEL (\w+)", text, re.M)


def save(program, directory, why):
    path = Path(directory) / f"{program.name}{'.ptx' if program.ptx else '.cu'}"
    path.parent.mkdir(parents=True, exist_ok=True)
    flags = [f for f, on in (("ordered", program.ordered), ("prints", program.prints), ("flush", program.flush), ("host", program.host)) if on]
    head = [f"// why: {' '.join(why.split())[:400]}", "// layout: " + ", ".join(f"{n} {size} {kind}" for n, size, kind in program.layout), "// flags: " + " ".join(flags)]
    head += [f"// spec: {line}" for line in program.spec.splitlines()]
    path.write_text("\n".join(head) + "\n" + (program.ptx or program.source))
    return path


# ---- the programs of the judges ----------------------------------------------------------------------------------------------------------------------
# Kernels (const int* in, const float* fin, int* out, float* fout, int* cnt, int n, int u, float uf), whose names end in the block size and the grid.

def judge_inputs():
    """Integers in [-300, 700) and floats with few bits, so that sums are exact in every order."""
    state, ints, floats = 12345, [], []
    for _ in range(JUDGE_WORDS):
        state = (state * 1103515245 + 12345) & 0xFFFFFFFF
        ints.append((state >> 8) % 1000 - 300)
        state = (state * 1103515245 + 12345) & 0xFFFFFFFF
        floats.append(((state >> 10) % 2000 - 1000) / 64.0)
    return ints, floats


def judge_spec(kernel):
    import struct
    bx, by, bz, gx, gy = map(int, re.search(r"_(\d+)_(\d+)_(\d+)_(\d+)_(\d+)$", kernel).groups())
    number = int(re.match(r"[a-z]+(\d*)", kernel)[1] or 0)
    ints, floats = judge_inputs()
    return "\n".join([
        "bufhex in " + struct.pack(f"<{JUDGE_WORDS}i", *ints).hex(), "bufhex fin " + struct.pack(f"<{JUDGE_WORDS}f", *floats).hex(),
        f"buf out {JUDGE_OUT * 4} zero 0", f"buf fout {JUDGE_OUT * 4} zero 0", "buf cnt 4096 zero 0",
        "arg buf in", "arg buf fin", "arg buf out", "arg buf fout", "arg buf cnt", f"arg s32 {bx * gx}", f"arg s32 {7 + number % 5}", "arg f32 0x3fa00000",
        f"launch {kernel} {gx} {gy} 1 {bx} {by} {bz}", ""])


def judge_layout():
    return [("in", JUDGE_WORDS * 4, "u32"), ("fin", JUDGE_WORDS * 4, "f32"), ("out", JUDGE_OUT * 4, "u32"), ("fout", JUDGE_OUT * 4, "f32"), ("cnt", 4096, "u32")]
