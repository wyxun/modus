"""Test the SPSC byte ring, optionally auditing Cortex-M4 store order.

python tests/test_mringbuf.py [host-cc] [--arm-gcc path/to/arm-none-eabi-gcc]
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-Isrc"]
# GCC 8.2 inlines the production writer for a fixed queue and can move the
# byte store past the volatile head store without a compiler barrier.
PROBE = """\
#include "utilities/mringbuf.c"
static uint8_t bytes[1024];
static mringbuf_t queue = {.pchBuffer = bytes, .hwSizeMask = 1023};
uint16_t WriteTest(uint8_t b) { return mringbuf_Write(&queue, b); }
uint16_t ReadTest(void) {
    uint8_t b;
    return mringbuf_Read(&queue, &b) ? b : UINT16_MAX;
}
"""


def order(assembly, wrapper, function, byte):
    for name in (wrapper, function):
        match = re.search(rf"^{name}:.*?^\s*\.size\s+{name}\b",
                          assembly, re.M | re.S)
        if not match:
            raise AssertionError(f"No assembly found for {name}")
        ops = re.findall(rf"^\s*({byte}|strh)\w*(?:\.\w+)?\s",
                         match.group(), re.M)
        if ops == [byte, "strh"]:
            return
        # Smaller inlining budgets leave a call and a stack reload.
        if name == function or "strh" in ops or function not in match.group():
            raise AssertionError(f"Unexpected {wrapper} order\n{match.group()}")


def check_arm(cc):
    for level in ("-O2", "-O3"):
        assembly = subprocess.check_output(
            [cc, "-mcpu=cortex-m4", "-mthumb", *FLAGS, level, "-x", "c",
             "-S", "-o", "-", "-"], input=PROBE, cwd=ROOT, text=True)
        if re.search(r"__atomic_|\b(cpsid|cpsie|dmb|dsb)\b", assembly):
            raise AssertionError("Unexpected hardware synchronization")
        order(assembly, "WriteTest", "mringbuf_Write", "strb")
        order(assembly, "ReadTest", "mringbuf_Read", "ldrb")
        print(f"PASS Cortex-M4 {level} data access before cursor publication")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cc", nargs="?", default=os.environ.get("HOST_CC", "gcc"))
    parser.add_argument("--arm-gcc", help="optional Cortex-M GCC compiler")
    args = parser.parse_args()
    if args.arm_gcc:
        check_arm(args.arm_gcc)
    cc = shutil.which(args.cc)
    if not cc:
        parser.error("Pass a host compiler as the first argument")
    env = os.environ.copy()
    env["PATH"] = str(Path(cc).parent) + os.pathsep + env["PATH"]
    with tempfile.TemporaryDirectory(prefix="modus-byte-ring-") as tmp:
        exe = Path(tmp) / ("test.exe" if os.name == "nt" else "test")
        subprocess.run([cc, *FLAGS, "-O2", "-Wconversion", "-Wshadow",
                        "src/tests/test_mringbuf.c", "src/utilities/mringbuf.c",
                        "-o", exe], cwd=ROOT, env=env, check=True)
        subprocess.run([exe], cwd=tmp, env=env, check=True, timeout=10)
    print("PASS SPSC byte ring: scalar, bulk, wrap, peek and discard")


if __name__ == "__main__":
    main()
