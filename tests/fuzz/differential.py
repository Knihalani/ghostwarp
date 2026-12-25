"""Judges programs: is a program valid, and does the engine do what the oracle says?"""
import re
from collections import Counter
from dataclasses import dataclass, field

import configs
import cuda_program
import toolchain as tc
from toolchain import CompileError, Outcome, Program

GARBAGE = "0x5a3c96f00ff0c33c"     # differs from the oracle's default in every byte


@dataclass
class Case:
    program: Program
    ptx: object = None
    spec: object = None
    dump: bytes = b""              # what the oracle says
    printed: str = ""
    verdict: str = "valid"         # or invalid (dropped), broken (the generator, clang, the oracle and the host disagree)
    why: str = ""


@dataclass
class Failure:
    program: Program
    config: configs.Config
    kind: str                      # wrong, crash, fault, refused, wrong-report, timeout
    detail: str


@dataclass
class Summary:
    ran: int = 0
    not_implemented: int = 0
    failures: list = field(default_factory=list)
    kinds: Counter = field(default_factory=Counter)


def prepare(programs, work, opt="-O3", oracle=None, host=True):
    """Compiles the programs and lets the oracle judge them: once in order, watching for races, and once with another schedule and other garbage in
    registers and memory that nobody has written. A program that notices the difference is no test."""
    oracle = oracle or [tc.GWREF]
    cases = [Case(p) for p in programs]

    def compile_one(c):
        try:
            c.ptx, c.spec = work.ptx(c.program, opt), work.spec(c.program)
        except CompileError as e:
            c.verdict, c.why = "broken", f"clang: {e}"
    work.map(compile_one, cases)

    def judge(ordered):
        group = [c for c in cases if c.verdict == "valid" and c.program.ordered == ordered]
        if not group:
            return
        items = [(c.ptx, c.spec) for c in group]
        # Threads that wait for each other need blocks in ascending order, and look like races.
        first = ["--quantum", "50"] if ordered else ["--races"]
        second = ["--quantum", "7", "--resident", "3"] if ordered else ["--order", "rand", "--seed", "5", "--quantum", "9", "--resident", "2"]
        tag = "ordered" if ordered else "free"
        steps = ["--max-steps", "60000000"]
        for c, a in zip(group, tc.run_batch([*oracle, *first, *steps], items, work.path, f"ref-{tag}")):
            if a.code != tc.OK:
                c.verdict = "invalid" if c.program.maybe_invalid else "broken"
                c.why = f"oracle: {tc.CODE_NAMES.get(a.code, a.code)}: {a.message}"
            else:
                c.dump, c.printed = a.dumps[0], a.printed
        group = [c for c in group if c.verdict == "valid"]
        items = [(c.ptx, c.spec) for c in group]
        for c, b in zip(group, tc.run_batch([*oracle, *second, *steps, "--garbage", GARBAGE], items, work.path, f"ref2-{tag}") if items else []):
            d = b.message if b.code != tc.OK else tc.difference(c.program.layout, c.dump, b.dumps[0])
            if not d and c.program.prints:
                d = tc.printed_difference(c.printed, b.printed)
            if d:
                c.verdict = "invalid" if c.program.maybe_invalid else "broken"
                c.why = f"the result depends on the schedule or on undefined values: {d}"

    judge(False)
    judge(True)
    if host:
        work.map(lambda c: check_host(c, work), [c for c in cases if c.verdict == "valid" and c.program.host and c.program.source and not c.program.flush])
    return cases


def enlarge(cases, programs, work, opt):
    """The same programs with larger grids, which would take the oracle minutes. It has approved the small ones; here the scalar back end without passes
    says what is right. That is no independent opinion: it finds what passes and vector code do wrong at sizes where they act, and nothing else."""
    plain = configs.Config("plain", {"GW_PASSES": "none", "GW_BACKEND": "scalar", "GW_BACKGROUND": "0"})
    large = [Case(p, verdict=c.verdict, why=c.why) for c, p in zip(cases, programs)]
    valid = [c for c in large if c.verdict == "valid"]

    def compile_one(c):
        c.ptx, c.spec = work.ptx(c.program, opt), work.spec(c.program)
    work.map(compile_one, valid)
    for c, o in zip(valid, tc.run_batch(engine_command(plain), [(c.ptx, c.spec) for c in valid], work.path, "plain", configs.environment(plain)) if valid else []):
        if o.code != tc.OK:
            c.verdict, c.why = "invalid", f"large grid: {o.message}"
        else:
            c.dump, c.printed = o.dumps[0], o.printed
    return large


def check_host(case, work):
    """The same source through the x86 back end of clang and fibers: catches bugs that the oracle shares with nobody."""
    p = case.program
    try:
        library = work.shared_object(p)
    except CompileError as e:
        case.verdict, case.why = "broken", f"host compiler: {e}"
        return
    out = work.file(p, ".host")
    r = tc.run([tc.HOST_LEG, library, case.spec, out])
    if r.returncode:
        case.verdict, case.why = "broken", f"host leg: {r.returncode} {r.stderr.strip()[:300]}"
        return
    d = tc.difference(p.layout, case.dump, out.read_bytes())
    out.unlink()
    if d:
        case.verdict, case.why = "broken", f"host and oracle disagree: {d}"


def engine_command(config, engine=None):
    return [*(engine or [tc.PTX_LEG if config.tool == "frontend" else tc.GWRUN]), *config.args]


def judge_outcome(case, expected, printed, config, outcome):
    """None, 'not-implemented' or (kind, detail)."""
    p = case.program
    if outcome.code == tc.OK:
        for k, dump in enumerate(outcome.dumps):
            d = tc.difference(p.layout, expected, dump, config.flush or p.flush)
            if d:
                return "wrong", (f"repetition {k}: " if k else "") + d
        d = tc.printed_difference(printed, outcome.printed, config.repeat) if p.prints else None
        return ("wrong", d) if d else None
    if outcome.code == tc.SKIPPED:
        return "not-implemented"
    if outcome.code == -100:
        return "timeout", outcome.message
    if outcome.code < 0:
        return "crash", outcome.message
    return {tc.ERROR: "refused", tc.FAULT: "fault", tc.WRONG_REPORT: "wrong-report"}.get(outcome.code, "error"), outcome.message


def check(cases, config, work, engine=None, verify=True):
    """Runs all valid programs under one configuration. Failures are run again alone, to tell what depends on the neighbours in the process."""
    summary = Summary()
    cases = [c for c in cases if c.verdict == "valid"]
    if config.oracle_args or not config.ordered_ok:
        cases = [c for c in cases if not c.program.ordered]
    if config.integers_only:
        cases = [c for c in cases if not re.search(r"\.b?f(16|32|64)\b", c.ptx.read_text())]
    if config.tool == "cuda":
        cases = [c for c in cases if cuda_program.possible(c.program)]
    if not cases:
        return summary
    items = [(c.ptx, c.spec) for c in cases]
    expected = [(c.dump, c.printed) for c in cases]
    if config.oracle_args:
        other = tc.run_batch([tc.GWREF, *config.oracle_args], items, work.path, "ref-contract")
        expected = [(o.dumps[0] if o.dumps else None, o.printed) for o in other]
    command, env = engine_command(config, engine), configs.environment(config, work.path / "code-cache")
    if config.tool == "cuda":
        outcomes, verify = cuda_program.run_all(cases, work, env), False
    else:
        outcomes = tc.run_batch(command, items, work.path, "engine", env, repeat=config.repeat)
    for c, item, (dump, printed), outcome in zip(cases, items, expected, outcomes):
        verdict = judge_outcome(c, dump, printed, config, outcome)
        summary.ran += 1
        if verdict == "not-implemented":
            summary.not_implemented += 1
        elif verdict:
            kind, detail = verdict
            if verify and len(items) > 1:
                alone: Outcome = tc.run_batch(command, [item], work.path, "alone", env, repeat=config.repeat)[0]
                again = judge_outcome(c, dump, printed, config, alone)
                if not again:
                    detail += " (passes when it runs alone)"
                elif again != "not-implemented":
                    kind, detail = again
            summary.failures.append(Failure(c.program, config, kind, detail))
            summary.kinds[kind] += 1
    return summary
