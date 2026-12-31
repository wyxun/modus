"""Run host and MMIO simulation tests with python tests/test_mtime.py [cc].

Cross-check freestanding assembly for each supported Clang target on PATH.
"""
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Wconversion", "-Werror", "-Isrc"]
FAKE = "-DMTIME_RAW_SOURCE=test_ClockRaw"
RV32 = ["--target=riscv32-unknown-elf", "-march=rv32imac", "-mabi=ilp32"]
ARM = ["--target=arm-none-eabi", "-mthumb"]
CASES = {
    "host": [],
    "fake": [FAKE],
    "rv32-raw": [FAKE, "-D__riscv", "-D__riscv_xlen=32"],
    "cortex-m": ["-DMTIME_CORTEX_M"],
    "ch592": ["-DMTIME_CH592"],
}


def host_tests(compiler, work):
    for name, defines in CASES.items():
        sources = ["src/tests/test_mtime.c", "src/mtime.c"]
        if name in ("cortex-m", "ch592"):
            sources = ["src/tests/test_mtime_systick.c"]
        exe = work / (name + (".exe" if os.name == "nt" else ""))
        subprocess.run([compiler, *FLAGS, "-O2", *defines, *sources,
                        "-o", exe], cwd=ROOT, check=True)
        subprocess.run([exe], cwd=work, check=True, timeout=15)
        print(f"PASS  {name}")


def cross_checks(work):
    # An Arm-only Clang may precede a second, RISC-V-capable installation.
    targets = {}
    for path in dict.fromkeys(os.get_exec_path()):
        clang = shutil.which("clang", path=path)
        if clang:
            listing = subprocess.check_output([clang, "--print-targets"],
                                              text=True)
            for arch in ("arm", "riscv32"):
                if re.search(rf"^\s*{arch}\s+-", listing, re.MULTILINE):
                    targets.setdefault(arch, clang)
    for arch, name, flags in (
        ("arm", "cortex-m0", [*ARM, "-mcpu=cortex-m0"]),
        ("arm", "cortex-m4", [*ARM, "-mcpu=cortex-m4"]),
        ("riscv32", "rv32imac", RV32),
        ("riscv32", "rv32imac-raw", [*RV32, FAKE]),
    ):
        if arch not in targets:
            print(f"SKIP  {name} (Clang target unavailable)")
            continue
        output = work / f"{name}.s"
        subprocess.run([targets[arch], *flags, *FLAGS, "-ffreestanding",
                        "-O2", "-S", "src/mtime.c", "-o", output],
                       cwd=ROOT, check=True)
        code = output.read_text(encoding="utf-8").lower()
        forbidden = re.search(
            r"\b(cpsid|cpsie|primask|basepri|mstatus)\b|__atomic_|__sync_"
            r"|__aeabi_u?ldivmod|__u?(?:div|mod)di3", code)
        if forbidden:
            raise RuntimeError(f"{name} produced {forbidden.group()}")
        print(f"PASS  {name} freestanding assembly")


def main():
    cc = shutil.which(sys.argv[1] if len(sys.argv) > 1 else "gcc")
    if not cc:
        raise SystemExit("Pass a host compiler path as the first argument")
    cc = Path(cc).resolve()
    os.environ["PATH"] = str(cc.parent) + os.pathsep + os.environ["PATH"]
    with tempfile.TemporaryDirectory(prefix="modus-mtime-") as temp:
        host_tests(cc, Path(temp))
        cross_checks(Path(temp))


if __name__ == "__main__":
    main()
