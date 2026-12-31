"""Link each modus.mk firmware profile with and without LTO. Never flash these ELFs.

Use GNU Make, llvm-nm and a bare-metal toolchain with its runtime libraries.
Pass --cc for a compiler outside PATH or another GCC prefix.
    python tests/test_cross_build.py arm-clang
    python tests/test_cross_build.py arm-gcc
    python tests/test_cross_build.py rv32 --cc riscv32-wch-elf-gcc
    python tests/test_cross_build.py rv32 --cc riscv32-wch-elf-gcc --march rv32imc_zicsr
    python tests/test_cross_build.py ac6
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

from test_build import MATRIX, exported

HERE = Path(__file__).resolve().parent / "cross_build"
M4 = ["-mcpu=cortex-m4", "-mthumb", "-mfpu=fpv4-sp-d16", "-mfloat-abi=hard"]
TARGETS = {
    "arm-clang": ("clang", ["--target=arm-none-eabi", *M4]),
    "arm-gcc": ("arm-none-eabi-gcc", M4),
    "rv32": ("riscv64-unknown-elf-gcc", ["-mabi=ilp32"]),
    "ac6": ("armclang", ["--target=arm-arm-none-eabi", *M4]),
}
COMMON = ["-std=gnu11", "-Os", "-Wall", "-Wextra", "-Werror",
          "-ffunction-sections", "-fdata-sections"]


def link_ac6(cc, flags, sources, roots, elf, lto):
    objects = []
    for source in sources:
        obj = elf.parent / (Path(source).stem + ".o")
        subprocess.run([*cc, *flags, "-c", source, "-o", obj], check=True)
        objects.append(obj)
    # armlink cannot select sections of bitcode objects via --keep=*(section).
    # Keep registration symbols and interrupt roots by name instead.
    linker = Path(cc[0]).with_name("armlink" + Path(cc[0]).suffix)
    args = ["--cpu=Cortex-M4.fp.sp", "--scatter", HERE / "firmware.sct",
            "--entry=firmware", "--remove", "--keep=init_info_*"]
    if "-DMSHELL_ENABLE=1" in flags:
        args.append("--keep=shell_init_*")
    if lto:
        args.append("--lto")
    args.extend("--keep=" + name for name in roots)
    subprocess.run([linker, *args, *objects, "-o", elf], check=True)


def link_gnu(cc, flags, sources, roots, elf):
    runtime = subprocess.check_output([*cc, "-print-libgcc-file-name"], text=True).strip()
    args = ["-nostdlib", "-T", HERE / "firmware.ld", "-Wl,--gc-sections"]
    args.extend("-Wl,-u," + name for name in roots)
    subprocess.run([*cc, *flags, *args, *sources, "-Wl,--start-group", "-lc",
                    runtime, "-Wl,--end-group", "-o", elf], check=True)


def verify(elf, target, options, roots):
    symbols = {}
    for line in subprocess.check_output(["llvm-nm", elf], text=True).splitlines():
        fields = line.split()
        if len(fields) == 2 and fields[0] == "U":
            raise AssertionError(f"Unresolved symbol {fields[1]}")
        if len(fields) == 3:
            address, kind, name = fields
            symbols[name] = (int(address, 16), kind)
    for name in ["firmware", *roots]:
        if name not in symbols:
            raise AssertionError(f"Missing entry point {name}")
    for name in symbols:
        if name.startswith(("__atomic_", "__sync_", "perfc_", "mcoroutine_", "mblinfo_")):
            raise AssertionError(f"Unexpected helper {name}")
        if not options and name in ("__aeabi_ldivmod", "__aeabi_uldivmod", "__divdi3",
                                    "__udivdi3", "__moddi3", "__umoddi3"):
            raise AssertionError(f"64-bit division in the minimal build: {name}")

    if target == "ac6":
        bounds = ("Image$$init_infos$$Base", "Image$$init_infos$$Limit")
    else:
        bounds = ("__start_init_infos", "__stop_init_infos")
    start, stop = (symbols[name][0] for name in bounds)
    records = ["init_info_First", "init_info_Second"]
    if "MSTORAGE_ENABLE" in options:
        records.append("init_info_Settings")
    if "MSHELL_ENABLE" in options:
        records.append("shell_init_echo")
        if "MODUS_USE_LOG" in options:
            arch = "trap" if target == "rv32" else "cfsr"
            records.extend("shell_init_" + n for n in ["regs", "peek", "poke", "stack", arch])
    # The linker may reorder records between builds. Every 12-byte slot
    # must still contain exactly one read-only descriptor inside Flash.
    expected = [(start + 12 * i, "R") for i in range(len(records))]
    actual = sorted(symbols[name] for name in records)
    if (start % 4 or start < 0x08000000 or stop > 0x08020000 or
            stop - start != 12 * len(records) or actual != expected):
        raise AssertionError(f"Invalid startup table {start:#x}..{stop:#x}: {actual}")
    return len(records)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("target", choices=TARGETS, nargs="?", default="arm-clang")
    parser.add_argument("--cc", help="override compiler name or path")
    parser.add_argument("--march", help="RV32 ISA, defaults to rv32imac_zicsr")
    args = parser.parse_args()
    compiler, arch = TARGETS[args.target]
    exe = shutil.which(args.cc or compiler)
    if not exe or not shutil.which("llvm-nm"):
        parser.error(f"Need {args.cc or compiler} and llvm-nm")
    cc = [exe, *arch]
    if args.target == "rv32":
        cc.append("-march=" + (args.march or "rv32imac_zicsr"))
    elif args.march:
        parser.error("--march applies only to rv32")
    print(*cc, flush=True)
    with tempfile.TemporaryDirectory(prefix="modus-cross-") as work:
        elf = Path(work) / "firmware.elf"
        for name, options in MATRIX.items():
            if name == "misaligned":  # host-only negative test
                continue
            flags, sources = exported(options, host=False)
            if any(Path(path).name == "riscv_shim.c" for path in sources):
                raise AssertionError("Use the target runtime for RISC-V arithmetic")
            sources.append(HERE / "firmware.c")
            roots = ["SysTick_Handler"]
            if "MSHELL_ENABLE" in options and "MODUS_USE_LOG" in options:
                roots.append("mdebug_riscv_DumpException" if args.target == "rv32"
                             else "HardFault_Handler")
            for lto in (False, True):
                build = [*COMMON, *flags]
                if lto:
                    build.append("-flto")
                if args.target == "ac6":
                    link_ac6(cc, build, sources, roots, elf, lto)
                else:
                    link_gnu(cc, build, sources, roots, elf)
                count = verify(elf, args.target, options, roots)
                print(f"PASS {name} lto={lto} records={count}", flush=True)


if __name__ == "__main__":
    main()
