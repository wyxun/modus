"""Exercise the production RTT transport without a debugger or target."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def main():
    compiler = shutil.which(sys.argv[1] if len(sys.argv) > 1
                            else os.environ.get("HOST_CC", "gcc"))
    if not compiler:
        raise SystemExit("Pass a host C compiler as the first argument")
    env = os.environ.copy()
    env["PATH"] = str(Path(compiler).parent) + os.pathsep + env["PATH"]
    with tempfile.TemporaryDirectory(prefix="modus-rtt-") as directory:
        binary = Path(directory) / ("rtt.exe" if os.name == "nt" else "rtt")
        subprocess.run(
            [compiler, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
             "-pedantic-errors", "-Wshadow", "-Wconversion", "-Isrc",
             "src/tests/test_rtt.c",
             "src/mdebug/segger_rtt/SEGGER_RTT.c", "-o", binary],
            cwd=ROOT, env=env, check=True,
        )
        subprocess.run([binary], cwd=directory, env=env, check=True, timeout=10)
    print("PASS RTT terminal, waveform and shell ring boundaries")


if __name__ == "__main__":
    main()
