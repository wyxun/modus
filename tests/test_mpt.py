"""Run production MPT tests. Use --require-qemu for Cortex-M4 execution.

With Keil's armclang on PATH and QEMU in Ubuntu, run
python tests/test_mpt.py --armclang armclang --wsl Ubuntu --require-qemu
"""
import argparse
import os
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
COMMON = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wshadow",
          "-Wconversion", "-Isrc", "src/tests/test_mpt.c"]

# QEMU user mode supplies the stack. Exit via its Linux ABI after main.
# Zero-initialized fixtures need one compiler helper in a freestanding link.
THUMB_ENTRY = """
.syntax unified
.thumb
.global _start
.thumb_func
_start:
    bl main
    movs r7, #1
    svc #0

.global __aeabi_memclr4
.thumb_func
__aeabi_memclr4:
    movs r2, #0
1:
    cbz r1, 2f
    strb r2, [r0], #1
    subs r1, #1
    b 1b
2:
    bx lr
"""


def host(compiler, work, lto_flags=()):
    env = os.environ.copy()
    env["PATH"] = str(compiler.parent) + os.pathsep + env["PATH"]
    binary = work / ("test.exe" if os.name == "nt" else "test")
    variants = [["-O0"], ["-Os"], ["-O2"], ["-O3"]]
    if lto_flags is not None:
        variants.append(["-O3", "-flto", *lto_flags])
    else:
        print("SKIP native Clang LTO (no adjacent LLVM linker)")
    for index, options in enumerate(variants):
        # Exercise both preprocessor layouts with distinct resume points.
        flags = [*options, f"-DMPT_TEST_EXTRA={index % 2}"]
        print(compiler, *flags, flush=True)
        subprocess.run([compiler, *COMMON, *flags, "-o", binary],
                       cwd=ROOT, env=env, check=True)
        subprocess.run([binary], cwd=work, env=env, check=True, timeout=10)


def arm_runner(work, distro):
    if distro:
        # Keep WSL's working directory outside the temporary Windows tree.
        prefix = ["wsl.exe", "-d", distro, "--cd", "/tmp", "--exec"]
        qemu = subprocess.run(
            [*prefix, "sh", "-c", "command -v qemu-arm-static || "
             "command -v qemu-arm"], text=True, stdout=subprocess.PIPE)
        if qemu.returncode:
            raise SystemExit(f"Unable to find qemu-arm in WSL {distro}")
        qemu = qemu.stdout.strip()
        root = PurePosixPath(subprocess.check_output(
            [*prefix, "wslpath", "-a", work], text=True).strip())
    else:
        prefix = []
        qemu = shutil.which("qemu-arm") or shutil.which("qemu-arm-static")
        root = work
        if not qemu:
            return None

    def run(image):
        cmd = [*prefix, qemu, "-cpu", "cortex-m4", root / image.name]
        print(*cmd, flush=True)
        subprocess.run(cmd, cwd=ROOT if distro else work, check=True,
                       timeout=15)

    return run


def cortex_m4(clang, work, entry, run, required):
    arm = clang and "arm " in subprocess.check_output(
        [clang, "--print-targets"], text=True)
    linker = shutil.which("ld.lld")
    if required and not (arm and linker and run):
        raise SystemExit("--require-qemu needs ARM Clang, LLD and qemu-arm")
    if not arm:
        print("SKIP Cortex-M4 (no ARM Clang found)")
        return

    for lto in (False, True):
        flags = ["--target=arm-none-eabi", "-mcpu=cortex-m4", "-mthumb",
                 "-ffreestanding", "-Os", f"-DMPT_TEST_EXTRA={int(lto)}"]
        if lto:
            flags.append("-flto")
        if linker:
            flags += ["-nostdlib", "-fuse-ld=lld", "-Wl,-e,_start", entry]
            out = work / "mpt.elf"
        else:
            flags.append("-c")
            out = work / ("mpt.bc" if lto else "mpt.o")
        print(clang, *flags, flush=True)
        subprocess.run([clang, *COMMON, *flags, "-o", out], cwd=ROOT,
                       check=True)
        if linker and run:
            run(out)
    if not (linker and run):
        print("SKIP Clang execution (requires ld.lld and qemu-arm)")


def arm_compiler6(compiler, work, entry, run):
    target = ["--target=arm-arm-none-eabi", "-mcpu=cortex-m4", "-mthumb",
              "-mfloat-abi=soft", "-ffreestanding"]
    macros = subprocess.check_output(
        [compiler, *target, "-dM", "-E", "-x", "c", "-"], input="", text=True)
    if "#define __ARMCOMPILER_VERSION 6" not in macros:
        raise SystemExit("--armclang requires Arm Compiler 6")
    subprocess.run([compiler, "--version"], check=True)
    # armlink puts the first segment just after the 0x34-byte ELF32 header.
    # Match the file offset within the page so QEMU can map the AXF directly.
    link = "-Wl,--no_startup,--entry=_start,--ro_base=0x10034"
    variants = [["-O0"], ["-Os"], ["-O2"], ["-O3"],
                ["-Os", "-flto"], ["-O3", "-flto"]]
    out = work / "mpt.axf"
    for index, options in enumerate(variants):
        cmd = [compiler, *target, *COMMON, *options,
               f"-DMPT_TEST_EXTRA={index % 2}", "-nostdlib", link,
               entry, "-o", out]
        print(*cmd, flush=True)
        subprocess.run(cmd, cwd=ROOT, check=True)
        if run:
            run(out)
    if not run:
        print("SKIP AC6 execution (requires qemu-arm or --wsl)")


def architecture(compiler):
    target = subprocess.check_output([compiler, "-dumpmachine"], text=True)
    return target.strip().split("-")[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("gcc", nargs="?", default="gcc")
    parser.add_argument("--require-qemu", action="store_true",
                        help="fail if Cortex-M4 execution is unavailable")
    parser.add_argument("--armclang", metavar="PATH",
                        help="also build with armclang and armlink")
    parser.add_argument("--wsl", metavar="DISTRO",
                        help="execute Cortex-M4 binaries via QEMU in WSL")
    args = parser.parse_args()
    gcc = shutil.which(args.gcc)
    if not gcc:
        parser.error("Pass a host GCC path as the first argument")
    gcc = Path(gcc).resolve()
    if args.armclang:
        compiler = shutil.which(args.armclang)
        if not compiler:
            parser.error("--armclang needs a path to Arm Compiler 6")
        args.armclang = Path(compiler).resolve()
    with tempfile.TemporaryDirectory(prefix="modus-mpt-") as directory:
        work = Path(directory)
        run = arm_runner(work, args.wsl)
        if args.require_qemu and not run:
            parser.error("--require-qemu needs qemu-arm or --wsl DISTRO")
        entry = work / "entry.S"
        entry.write_text(THUMB_ENTRY, encoding="ascii")
        host(gcc, work)
        # A cross Clang may precede native MinGW Clang on PATH.
        clang = shutil.which("clang")
        native = shutil.which("clang", path=str(gcc.parent)) or clang
        if native and architecture(native) == architecture(gcc):
            native = Path(native)
            # Use a matching LLVM linker for native Clang LTO.
            lld = shutil.which("ld.lld", path=str(native.parent))
            host(native, work, ["-fuse-ld=lld"] if lld else None)
        else:
            print("SKIP native Clang (none found)")
        cortex_m4(clang, work, entry, run,
                  args.require_qemu and not args.armclang)
        if args.armclang:
            arm_compiler6(args.armclang, work, entry, run)
    print("MPT tests passed")


if __name__ == "__main__":
    main()
