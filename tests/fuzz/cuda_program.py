"""The generated kernels as complete CUDA programs: compiled by gwcc like any user's program, run through libcudart. This is what tests the driver, the fat
binary, the registration of kernels and variables, <<<...>>>, and the CUDA runtime API, all of which gwrun does not touch."""
import os
import re
from pathlib import Path

import toolchain as tc
from toolchain import CompileError, Outcome

GWCC = Path(os.environ.get("GWCC", tc.BUILD / "toolkit" / "bin" / "gwcc"))
SPEC_LIBRARY = Path(os.environ.get("GW_SPEC_LIBRARY", tc.BUILD / "tests" / "oracle" / "libgw_spec.a"))
FLAGS = ["-O2", "-std=c++17", "-fmad=false", "-DFUZZ_WHOLE_PROGRAM", f"-I{tc.HERE}", f"-I{tc.HERE.parent}"]


class NotImplementedYet(Exception):
    pass


def possible(program):
    return bool(program.source)


def render(program):
    """The kernels and a table of the module variables that the specification mentions."""
    names = sorted(set(re.findall(r"^(?:global|globalbuf|dumpglobal) (\w+)", program.spec, re.M)))
    return program.source_with_entries() + "".join(f"VARIABLE({n})\n" for n in names)


def gwcc(arguments, env):
    r = tc.run([GWCC, *arguments], timeout=120, env=env)
    if r.returncode == tc.SKIPPED:
        raise NotImplementedYet
    if r.returncode:
        raise CompileError((r.stderr or r.stdout)[:2000])


def run_all(cases, work, env):
    """One outcome for each case, like toolchain.run_batch."""
    driver = work.path / "cuda_driver.o"
    try:
        if not GWCC.exists():
            raise NotImplementedYet
        if not driver.exists():
            gwcc([*FLAGS, "-c", tc.HERE / "cuda_driver.cpp", "-o", driver], env)
    except NotImplementedYet:
        return [Outcome(tc.SKIPPED, "gwcc is not implemented") for _ in cases]

    def one(case):
        program = work.file(case.program, ".cuda")
        source, dump = program.with_suffix(".cu"), program.with_suffix(".dump")
        source.write_text(render(case.program))
        flush = ["-ftz=true"] if case.program.flush else []
        try:
            gwcc([*FLAGS, *flush, source, driver, SPEC_LIBRARY, "-o", program], env)
            r = tc.run([program, case.spec, dump], env=env)
            if r.returncode:
                return Outcome(r.returncode, r.stderr.strip()[-600:])
            return Outcome(tc.OK, "", [dump.read_bytes()], r.stdout)
        except NotImplementedYet:
            return Outcome(tc.SKIPPED, "gwcc is not implemented")
        except CompileError as e:
            return Outcome(tc.ERROR, f"gwcc: {e}")
        finally:
            for f in (program, dump):
                f.unlink(missing_ok=True)

    return work.map(one, cases)
