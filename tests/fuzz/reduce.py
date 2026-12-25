"""Shrinks a failing program: first its launches, then statements and blocks, then expressions; afterwards finds the passes and options that matter.

It works on text, so it serves all generators and hand-written programs. A candidate counts only if the oracle still finds it valid at two optimisation
levels: a reduction must not replace the bug by undefined behaviour.
"""
import re
import sys
import tempfile
from dataclasses import replace

import configs
import differential
import toolchain as tc


class Reducer:
    def __init__(self, program, config, kind, work, engine=None, budget=300):
        self.best = program
        self.config, self.kind, self.work, self.engine = config, kind, work, engine
        self.budget = budget
        self.tries = 0

    def fails(self, source, spec):
        """Whether the candidate is valid and still fails in the same way."""
        if self.tries >= self.budget:
            return False
        self.tries += 1
        layout = self.layout(spec)
        if layout is None:
            return False
        candidate = replace(self.best, name=f"{self.best.name}-r", source=source if not self.best.ptx else "", ptx=source if self.best.ptx else "", spec=spec, layout=layout, maybe_invalid=True)
        case = differential.prepare([candidate], self.work, host=False)[0]
        if case.verdict != "valid":
            return False
        if not candidate.ptx:
            plain = differential.prepare([candidate], self.work, opt="-O1", host=False)[0]
            if plain.verdict != "valid" or tc.difference(layout, case.dump, plain.dump):
                return False
        failures = differential.check([case], self.config, self.work, self.engine, verify=False).failures
        if not failures or failures[0].kind != self.kind:
            return False
        self.best = replace(candidate, name=self.best.name, maybe_invalid=self.best.maybe_invalid)
        return True

    def layout(self, spec):
        """The layout for the buffers that the specification still has, in its order; None if it has none."""
        kinds = {name: (size, kind) for name, size, kind in self.best.layout}
        freed = set(re.findall(r"^free (\S+)", spec, re.M))
        names = [n for n in re.findall(r"^buf(?:hex)? (\S+)", spec, re.M) if n not in freed]
        rows = [(n, *kinds[n]) for n in names if n in kinds]
        return rows if rows and len(rows) == len(names) else None

    @property
    def text(self):
        return self.best.ptx or self.best.source

    def run(self):
        while self.tries < self.budget:
            before = self.best
            self.shrink_items()
            self.shrink_lines()
            if not self.best.ptx:
                self.shrink_expressions()
            if self.best is before:
                break
        return self.best

    # ---- the specification: a launch goes with its arguments ----
    @staticmethod
    def items(spec):
        groups, pending = [], []
        for line in spec.splitlines():
            pending.append(line)
            if not line.startswith(("arg ", "shared ")):
                groups.append(pending)
                pending = []
        return groups

    def shrink_items(self):
        def accept(groups):
            return self.fails(self.text, "".join(line + "\n" for g in groups for line in g))
        self.shrink_list(self.items(self.best.spec), accept, lambda g: not g[0].startswith("buf"))
        for name in re.findall(r"^buf(?:hex)? (\S+)", self.best.spec, re.M):
            if len(re.findall(rf"\b{name}\b", self.best.spec)) == 1:
                accept([g for g in self.items(self.best.spec) if g[0].split()[1:2] != [name] or not g[0].startswith("buf")])

    @staticmethod
    def shrink_list(entries, accept, removable=lambda e: True):
        """Removes runs of entries, long runs first."""
        size = max(1, len(entries) // 2)
        while size:
            i = 0
            while i < len(entries):
                rest = entries[:i] + entries[i + size:]
                if all(removable(e) for e in entries[i:i + size]) and rest and accept(rest):
                    entries = rest
                else:
                    i += size
            size //= 2
        return entries

    # ---- the program: lines and blocks ----
    @staticmethod
    def candidates(lines):
        """All ways to drop one line, or one block, or the braces around a block; large pieces first."""
        stack, spans = [], []
        for i, line in enumerate(lines):
            text = line.strip()
            if text.startswith("}") and stack:
                spans.append((stack.pop(), i))
            if text.endswith("{"):
                stack.append(i)
        result = []
        for a, b in spans:
            result.append((b - a + 1, lines[:a] + lines[b + 1:]))
            result.append((2, lines[:a] + lines[a + 1:b] + lines[b + 1:]))
        in_span_edge = {x for s in spans for x in s}
        for i, line in enumerate(lines):
            if i not in in_span_edge and line.strip() and not line.startswith(("#include", ".version", ".target", ".address_size")):
                result.append((1, lines[:i] + lines[i + 1:]))
        return [c for _, c in sorted(result, key=lambda x: -x[0])]

    def shrink_lines(self):
        progress = True
        while progress and self.tries < self.budget:
            progress = False
            for c in self.candidates(self.text.split("\n")):
                if self.fails("\n".join(c), self.best.spec):
                    progress = True
                    break
                if self.tries >= self.budget:
                    return

    # ---- expressions: replace something in parentheses by one of its parts, or by 0 or 1 ----
    def shrink_expressions(self):
        progress = True
        while progress and self.tries < self.budget:
            progress = False
            text = self.text
            for a, b in sorted(self.parentheses(text), key=lambda s: s[0] - s[1]):
                parts = [text[a + 1 + x:a + 1 + y] for x, y in self.parentheses(text[a + 1:b - 1])]
                if any(self.fails(text[:a] + p + text[b:], self.best.spec) for p in [*parts[:3], "(0)", "(1)"] if p != text[a:b]):
                    progress = True
                    break
                if self.tries >= self.budget:
                    return

    @staticmethod
    def parentheses(text):
        """Spans of parenthesised operands: not of calls, casts and the heads of statements."""
        stack, spans = [], []
        for i, c in enumerate(text):
            if c == "(":
                stack.append(i)
            elif c == ")" and stack:
                a = stack.pop()
                called = a and (text[a - 1].isalnum() or text[a - 1] in "_> ") and not re.search(r"(return|[=+\-*/%&|^<>?:,]) $", text[max(0, a - 8):a])
                if not called and i - a > 3 and not re.fullmatch(r"\(\w+\)", text[a:i + 1]):
                    spans.append((a, i + 1))
        return spans


def blame(program, config, kind, work, engine=None):
    """Which switches make the failure go away? Says where to look for the bug."""
    case = differential.prepare([program], work, host=False)[0]

    def fails(c):
        found = differential.check([case], c, work, engine, verify=False).failures
        return bool(found) and found[0].kind == kind

    def with_setting(name, value):
        return replace(config, env={**config.env, name: value})

    if not fails(config):
        return ["not reproducible"]
    if config.tool != "gwrun":
        return [f"{config.name} runs without the engine's back ends, passes and settings"]
    findings = []
    if engine is None and tc.PTX_LEG.exists() and not config.oracle_args:
        for front in configs.select("frontend=*"):
            alone = differential.check([case], front, work, verify=False)
            if alone.ran:
                findings.append(f"front end alone, {front.args[0]}: {alone.failures[0].kind if alone.failures else 'correct'}")
    if config.args and fails(replace(config, args=[], repeat=1)):
        findings.append("happens without options of gwrun")
    probes = [("passes", "GW_PASSES", ["none"] + ["-" + p for p in configs.PASSES]), ("back end", "GW_BACKEND", configs.BACKENDS), ("instruction set", "GW_ISA", configs.ISAS),
              ("vector width", "GW_WIDTH", ["128", "256", "512"]), ("interleaving", "GW_JAM", ["1", "2", "4"]), ("host threads", "GW_THREADS", ["1"]), ("eager launches", "GW_EAGER", ["1"])]
    everywhere = True
    for what, variable, values in probes:
        good = [v for v in values if variable not in config.env and not fails(with_setting(variable, v))]
        if good:
            everywhere = False
            findings.append(f"{what}: correct with " + (f"{variable}={' or '.join(good)}" if len(good) < len(values) else f"every explicit {variable}"))
    if everywhere:
        findings.append("fails under every pass, back end and width")
    return findings


def self_check():
    """A program with much that does not matter, and an engine that keeps the grid of the first launch (see tests/oracle/planted_bugs.h)."""
    source = """#include "cuda_shim.h"
KERNEL fill(u32* a, u32 k) {
  a[CTX() * NTX() + TIDX()] = (TIDX() * 3u) ^ k;
}
KERNEL count(const u32* a, u32* out) {
  u32 i = CTX() * NTX() + TIDX();
  u32 s = 0;
  for (u32 k = 0; k < (a[i] & 3u); k++) {
    s += a[i] >> k;
  }
  if (s > 5u) {
    s = (s * 7u) ^ i;
  }
  out[i] = (s + (NCX() * 2u));
}
"""
    fill = "arg buf a\narg u32 {}\nlaunch fill 4 1 1 16 1 1\n"
    count = "arg buf a\narg buf out\nlaunch count {} 1 1 16 1 1\n"
    spec = "buf a 256 zero 0\nbuf other 64 iota 0\nbuf out 256 zero 0\n" + fill.format(1) + count.format(1) + fill.format(2) + "copy other 0 a 0 64\n" + count.format(4) + fill.format(3)
    program = tc.Program("reducer", source, spec, [("a", 256, "u32"), ("other", 64, "u32"), ("out", 256, "u32")])
    engine, config = [tc.GWREF_BUGGED], configs.Config("bugged", {"GWREF_BUG": "stale-grid"})
    with tempfile.TemporaryDirectory(prefix="gwreduce-") as d:
        work = tc.Workspace(d)
        reducer = Reducer(program, config, "wrong", work, engine, budget=90)
        small = reducer.run()
        print(f"{reducer.tries} tries\n{small.source}\n{small.spec}")
        case = differential.prepare([small], work, host=False)[0]
        still_fails = [f.kind for f in differential.check([case], config, work, engine, verify=False).failures] == ["wrong"]
    launches = small.spec.count("launch")
    ok = still_fails and launches == 2 and "fill" not in small.spec and "other" not in small.spec and "for" not in small.source
    print("ok" if ok else f"not small enough: {launches} launches" if still_fails else "the reduced program does not fail any more")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(self_check())
