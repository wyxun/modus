"""Run host checks for the production object registry and message ring.

Usage: python tests/test_message_ring.py [host C compiler]
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def main():
    compiler = shutil.which(sys.argv[1] if len(sys.argv) > 1 else "gcc")
    if not compiler:
        raise SystemExit("Pass a host C compiler path as the first argument")
    compiler = Path(compiler).resolve()
    env = os.environ.copy()
    env["PATH"] = str(compiler.parent) + os.pathsep + env.get("PATH", "")
    with tempfile.TemporaryDirectory(prefix="modus-message-ring-") as tmp:
        binary = Path(tmp) / ("test.exe" if os.name == "nt" else "test")
        subprocess.run(
            [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
             "-D__NO_USE_ASSERT", "-D__NO_USE_LOG__", "-Isrc",
             "src/tests/test_mbase.c", "src/mbase.c", "-o", binary],
            cwd=ROOT, check=True, env=env,
        )
        subprocess.run([binary], cwd=tmp, check=True, env=env, timeout=30)
    print("Object registration and message ring checks passed")


if __name__ == "__main__":
    main()
