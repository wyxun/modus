"""Run the storage startup and scheduler tests with host GCC and GNU ld."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def main():
    compiler = shutil.which(sys.argv[1] if len(sys.argv) > 1 else "gcc")
    if not compiler:
        raise SystemExit("Pass a host GCC path as the first argument")
    compiler = Path(compiler).resolve()
    env = os.environ.copy()
    env["PATH"] = str(compiler.parent) + os.pathsep + env.get("PATH", "")
    with tempfile.TemporaryDirectory(prefix="modus-storage-") as directory:
        binary = Path(directory) / ("storage.exe" if os.name == "nt" else "storage")
        subprocess.run(
            [compiler, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
             "-D__NO_USE_ASSERT", "-D__NO_USE_LOG__", "-DMSTORAGE_ENABLE=1",
             "-DMSHELL_ENABLE=0", "-DMWAVEFORM_ENABLE=0", "-Isrc",
             "src/tests/test_mstorage.c", "src/mstorage.c", "src/modus.c",
             "src/mbase.c", "-Wl,-T,tests/init_infos.ld", "-o", binary],
            cwd=ROOT, env=env, check=True,
        )
        for args in [[], ["read-error"], ["crc-error"], ["shared-device"]]:
            subprocess.run([binary, *args], cwd=directory,
                           env=env, check=True, timeout=15)
    print("MStorage startup, multi-instance and persistence checks passed")


if __name__ == "__main__":
    main()
