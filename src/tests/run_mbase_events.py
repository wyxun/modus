"""Build the real registry and race event posts against foreground takes."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def main():
    cc = shutil.which(sys.argv[1] if len(sys.argv) > 1 else "gcc")
    if not cc:
        raise SystemExit("Pass a path to host GCC or Clang")
    env = os.environ.copy()
    env["PATH"] = str(Path(cc).parent) + os.pathsep + env["PATH"]
    with tempfile.TemporaryDirectory(prefix="modus-events-") as directory:
        binary = Path(directory) / ("events.exe" if os.name == "nt" else "events")
        for enabled in (1, 0):
            subprocess.run([
                cc, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                "-D__NO_USE_ASSERT", "-D__NO_USE_LOG__", "-DMSHELL_ENABLE=0",
                "-DMWAVEFORM_ENABLE=0", "-DMODUS_EXTERNAL_MDI=1",
                f"-DMODUS_CLASS_CLOCK_ENABLE={enabled}", "-Isrc", "-pthread",
                "src/tests/test_mbase_events.c", "src/mbase.c", "src/modus.c",
                "-Xlinker", "-T", "-Xlinker", "tests/init_infos.ld",
                "-o", binary,
            ], cwd=ROOT, env=env, check=True)
            subprocess.run([binary], cwd=directory, env=env, check=True, timeout=90)


if __name__ == "__main__":
    main()
