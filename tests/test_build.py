"""Compile, link and run the host configurations exported by modus.mk."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
MATRIX = {
    "empty": [],
    "assert": ["MODUS_USE_ASSERT"],
    "log": ["MODUS_USE_LOG", "MODUS_USE_ASSERT"],
    "shell": ["MSHELL_ENABLE"],
    "wave": ["MWAVEFORM_ENABLE"],
    "storage": ["MSTORAGE_ENABLE"],
    "all": ["MODUS_USE_LOG", "MODUS_USE_ASSERT", "MSHELL_ENABLE",
            "MWAVEFORM_ENABLE", "MSTORAGE_ENABLE"],
    "misaligned": [],
}
# Evaluate the public make fragment itself, including the source selection.
PROBE = r"""
include modus.mk
$(info SRCS=$(MODUS_SRCS))
$(info FLAGS=$(MODUS_CFLAGS) $(MODUS_INCLUDES))
probe: ;
"""
MAIN = r"""
#include "modus.h"

#ifdef BAD_TABLE
static int unexpected(uintptr_t addr, uintptr_t cfg)
{
    (void)addr;
    (void)cfg;
    return MODUS_EIO;
}
static int object;
INIT_SECTION const modus_init_info_t record = {unexpected, (uintptr_t)&object, 0U};
#endif

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    int count = 0;
    MODUS_ASSERT(argc > 0);
    GVAL_PRINTF(++count);
    GERR_PRINTF(MODUS_ETIMEDOUT);
    GERR_PRINTF(INT32_MIN);
#ifdef __NO_USE_LOG__
    if (count != 0) return 1;
#else
    if (count != 1) return 2;
#endif
    if (!mtime_Init(1000000U)) return 3;
    modus_t hw = {0};
    int result = modus_Init(&hw);
#ifdef BAD_TABLE
    if (result != MODUS_EINVAL) return 4;
#else
    if (result != MODUS_SUCCESS) return 5;
#endif
    if (modus_Init(&hw) != MODUS_EBUSY) return 6;
    modus_Run();
    modus_Clock();
    return 0;
}
"""


def exported(options, host=True):
    cmd = ["make", "--no-print-directory", "-f", "-", "probe", f"MODUS_HOST={int(host)}"]
    cmd.extend(option + "=1" for option in options)
    result = subprocess.run(cmd, cwd=ROOT, input=PROBE, text=True,
                            stdout=subprocess.PIPE, check=True)
    values = dict(line.split("=", 1) for line in result.stdout.splitlines()
                  if line.startswith(("FLAGS=", "SRCS=")))
    return values["FLAGS"].split(), values["SRCS"].split()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="gcc")
    parser.add_argument("--lto", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="modus-matrix-") as directory:
        work = Path(directory)
        source = work / "smoke.c"
        source.write_text(MAIN, encoding="utf8")
        for name, options in MATRIX.items():
            flags, sources = exported(options)
            script = ROOT / "tests/init_infos.ld"
            if name == "misaligned":
                # Preserve the exact byte count. Only the address is invalid.
                data = script.read_text(encoding="utf8")
                data = data.replace("ALIGN(4096) :", "ALIGN(4096) : SUBALIGN(1)")
                data = data.replace("__start_init_infos =", "BYTE(0)\n        __start_init_infos =")
                script = work / "misaligned.ld"
                script.write_text(data, encoding="utf8")
                flags.append("-DBAD_TABLE")
            if args.lto:
                flags.append("-flto")
            exe = work / (name + (".exe" if os.name == "nt" else ""))
            cmd = [args.cc, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                   "-ffunction-sections", "-fdata-sections", *flags, source, *sources,
                   "-Wl,--gc-sections", "-Xlinker", "-T", "-Xlinker", script, "-o", exe]
            subprocess.run(cmd, cwd=work, check=True)
            subprocess.run([exe], cwd=work, check=True, timeout=10)
            print("PASS ", name, flush=True)


if __name__ == "__main__":
    main()
