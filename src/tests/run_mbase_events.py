"""Build the real MODUS startup, scheduler and event test with GCC and GNU ld.

Run python src/tests/run_mbase_events.py [host-gcc] from the MODUS root.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[2]

# Match the board's init_infos boundaries. The host's pointer width may differ.
SECTIONS = """
SECTIONS {
    .minit ALIGN(4096) : {
        __start_init_infos = .;
        KEEP(*(init_infos))
        __stop_init_infos = .;
    }
} INSERT AFTER .data;
"""


def main():
    compiler = shutil.which(sys.argv[1] if len(sys.argv) > 1 else "gcc")
    if not compiler:
        raise SystemExit("Pass a host GCC path as the first argument")
    compiler = Path(compiler).resolve()
    os.environ["PATH"] = str(compiler.parent) + os.pathsep + os.environ["PATH"]
    common = [
        compiler, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
        "-D__NO_USE_ASSERT", "-D__NO_USE_LOG__", "-DMSHELL_ENABLE=0",
        "-DMWAVEFORM_ENABLE=0", "-D__PERFC_USE_USER_CUSTOM_PORTING__=1",
        '-D__PERFC_CFG_PORTING_INCLUDE__="perfc_port.h"',
        "-D__COMPILER_HAS_GNU_EXTENSIONS__=1",
        "-Isrc", "-Isrc/arch", "-Ilib/plooc", "-Ilib/perf_counter",
    ]
    target = subprocess.check_output([compiler, "-dumpmachine"], text=True)
    if target.startswith(("x86_64", "i686")):
        # Keep adjacent 24-byte descriptors contiguous on x86-64.
        common.append("-malign-data=abi")

    with tempfile.TemporaryDirectory(prefix="modus-events-") as directory:
        work = Path(directory)
        linker = work / "init.ld"
        linker.write_text(SECTIONS, encoding="ascii")
        binary = work / ("events.exe" if os.name == "nt" else "events")

        # MinGW needs the weak coroutine defaults in the caller's unit.
        subprocess.run(
            [*common, "-Wno-deprecated-declarations", "-pthread",
             "src/tests/test_mbase_events.c", "src/mbase.c",
             "src/utilities/mlist.c", "-x", "c", "-", "-Xlinker", "-T",
             "-Xlinker", linker, "-o", binary],
            input=b'#include "mcoroutine.c"\n#include "modus.c"\n',
            cwd=ROOT, check=True,
        )
        subprocess.run([binary], cwd=work, check=True, timeout=60)


if __name__ == "__main__":
    main()
