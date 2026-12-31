"""Run the portable V0.7 regression suite with no connected devices.

Pass MPT options such as --armclang PATH --wsl Ubuntu --require-qemu
to exercise the optional Cortex-M4 execution checks. Set MODUS_TEMPLATE_ROOT
to add the real template providers to the standalone MDI test.
"""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def run(*args):
    print("\n>", *args, flush=True)
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    if "-h" in sys.argv or "--help" in sys.argv:
        print(__doc__)
        return
    for script in ("tests/test_mtime.py", "tests/test_mpt.py",
                   "tests/test_message_ring.py", "src/tests/run_mbase_events.py",
                   "tests/test_mstorage.py", "tests/test_mringbuf.py",
                   "tests/test_rtt.py",
                   "src/mdebug/tests/run_tests.py", "src/mdi/tests/run_tests.py",
                   "tests/test_build.py"):
        args = sys.argv[1:] if script == "tests/test_mpt.py" else []
        run(sys.executable, "-B", script, *args)
    run(sys.executable, "-B", "tests/test_build.py", "--lto")
    run("make", "-C", "example/template", "test")
    for chip in ("at32f4", "stm32g4"):
        run("make", "-C", "example/blm", "test", "CHIP=" + chip)
    if sys.platform.startswith("linux"):
        run("make", "-C", "example/posix_uart", "test")
    else:
        print("SKIP POSIX UART: run make -C example/posix_uart test on Linux or WSL")
    print("PASS V0.7 host regression. Review SKIP lines for optional coverage.")


if __name__ == "__main__":
    main()
