"""Report Cortex-M4 object and linked time-path code size, never cycle counts."""

import argparse
from collections import Counter
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
TARGET = ["--target=arm-none-eabi", "-mcpu=cortex-m4", "-mthumb", "-Os"]
CFLAGS = ["-std=gnu11", "-fno-lto", "-ffunction-sections", "-fdata-sections",
          "-D__NO_USE_ASSERT", "-D__NO_USE_LOG__", "-DMSHELL_ENABLE=0",
          "-DMWAVEFORM_ENABLE=0"]
OLD_HOOK = "perfc_port_insert_to_system_timer_insert_ovf_handler"

# Link-only entry points. The board owns the running 1 kHz SysTick.
# The size probes are measured in the object, then discarded by --gc-sections.
FIXTURE = """
#include "mbase.h"
unsigned char probe_base[sizeof(modus_base_t)];
unsigned char probe_config[sizeof(modus_base_cfg_t)];
#ifdef BASELINE
#include "perf_counter.h"
uint32_t get_system_core_clock_hz(void) { return CLOCK_HZ; }
void SysTick_Handler(void) { perfc_port_insert_to_system_timer_insert_ovf_handler(); }
uint64_t probe_init(void) {
    if (!perfc_init(true)) return 0;
    uint64_t ticks = get_system_ticks();
    return ticks + (uint32_t)get_system_us();
}
#else
#include "mtime.h"
#include "mpt.h"
unsigned char probe_pt[sizeof(mpt_t)];
void SysTick_Handler(void) { mtime_OnSysTick(); }
uint64_t probe_init(void) {
    if (!mtime_Init(CLOCK_HZ)) return 0;
    uint64_t ticks = mtime_RawNow();
    return ticks + mtime_Now();
}
#endif
"""


def run(tool, *args):
    # On Windows a host compiler beside python.exe can shadow the one in PATH.
    executable = shutil.which(tool)
    if not executable:
        raise SystemExit(f"Missing {tool} in PATH. Use an Arm bare-metal LLVM toolchain.")
    try:
        return subprocess.check_output([executable, *args], text=True,
                                       encoding="utf-8", errors="replace")
    except subprocess.CalledProcessError as exc:
        raise SystemExit(f"{tool} failed (exit {exc.returncode})") from exc


def sections(*files):
    result = Counter()
    for name, size in re.findall(r"^(\.\S+)\s+(\d+)\s+\d+$",
                                 run("llvm-size", "-A", *files), re.M):
        result[name] += int(size)
    if not result:
        raise SystemExit("No section sizes found in llvm-size output")
    return result


def totals(sizes):
    result = []
    for field in (".text", ".rodata", ".ARM.exidx", ".init_array", ".data", ".bss"):
        size = sum(n for k, n in sizes.items() if k == field or k.startswith(field + "."))
        result.append(f"{field}={size}")
    return " ".join(result)


def time_paths(elf, roots):
    """Follow named direct branches only, counting each linked function once."""
    listing = run("llvm-objdump", "-td", "--no-show-raw-insn", elf)
    bounds = re.findall(r"^([0-9a-f]+) .*?\bF\s+\.text\s+([0-9a-f]+)\s+(?:\.hidden )?(\S+)$",
                        listing, re.M)
    instructions = [(int(pc, 16), asm) for pc, asm in re.findall(
        r"^\s*([0-9a-f]+):\s+([a-z].*)$", listing, re.M)]
    sizes, bodies, calls = {}, {}, {}
    for pc, size, name in bounds:
        start = int(pc, 16) & ~1
        sizes[name] = int(size, 16)
        bodies[name] = [asm for addr, asm in instructions
                        if start <= addr < start + sizes[name]]
        calls[name] = re.findall(r"^(?:b\S*|cbnz|cbz)[ \t]+.*?<([\w.$]+)>",
                                 "\n".join(bodies[name]), re.M)

    for name in roots:
        if not bodies.get(name):
            raise SystemExit(f"Missing disassembly for {name}")
        reachable, pending = set(), [name]
        while pending:
            callee = pending.pop()
            if callee not in sizes:
                raise SystemExit(f"Unknown branch target {callee} in {name}")
            if callee not in reachable:
                reachable.add(callee)
                pending.extend(calls[callee])
        ops = Counter(i.split()[0] for i in bodies[name])
        helpers = ", ".join(f"{s}({sizes[s]})" for s in sorted(reachable - {name}))
        print(f"  {name}: {sizes[name]} B, {len(bodies[name])} instructions,"
              f" cpsid={ops['cpsid']} udiv={ops['udiv']} bl={ops['bl']}"
              f" __aeabi_ldivmod={calls[name].count('__aeabi_ldivmod')},"
              f" with direct and transitive targets={sum(sizes[s] for s in reachable)} B")
        if helpers:
            print(f"    {helpers}")


def core_body(obj, name, label=""):
    size = sections(obj)[".text." + name]
    listing = run("llvm-objdump", "-d", "--no-show-raw-insn",
                  "--section=.text." + name, obj)
    ops = re.findall(r"^\s*[0-9a-f]+:\s+([a-z]\S*)", listing, re.M)
    if not size or not ops:
        raise SystemExit(f"Missing function section for {name}")
    print(f"  {name}{label}: {size} B, {len(ops)} instructions (body only),"
          f" ldrex={ops.count('ldrex')} strex={ops.count('strex')} blx={ops.count('blx')}")


def measure(root, old):
    src = root / "src"
    flags = [*CFLAGS, "-I", src, "-I", src / "arch"]
    if old:
        perf = root / "lib/perf_counter"
        flags.extend(["-DBASELINE", '-D__PERFC_CFG_PORTING_INCLUDE__="perfc_port.h"',
                      "-D__COMPILER_HAS_GNU_EXTENSIONS__=1",
                      "-I", perf, "-I", root / "lib/plooc"])
        sources = [perf / "perf_counter.c", src / "arch/perfc_port.c"]
        roots = [OLD_HOOK, "get_system_ticks", "get_system_us"]
    else:
        sources = [src / "mtime.c"]
        roots = ["mtime_OnSysTick", "mtime_RawNow", "mtime_Now"]
    print(f"\n{'baseline' if old else 'current'}  {root}")
    with tempfile.TemporaryDirectory(prefix="modus-codegen-") as directory:
        work = Path(directory)

        def compile_object(source, *extra):
            obj = work / (source.stem + ".o")
            run("clang", *TARGET, *flags, *extra, "-c", source, "-o", obj)
            return obj

        objects = [compile_object(source) for source in sources]
        print("time objects (bytes):", totals(sections(*objects)))
        fixture = work / "probe.c"
        fixture.write_text(FIXTURE, encoding="utf-8")
        runtime = Path(run("clang", *TARGET, "--print-libgcc-file-name").strip())
        if old and not runtime.is_file():
            raise SystemExit(f"Missing Arm target builtins: {runtime}")
        libraries = [runtime] if runtime.is_file() else []
        print("target builtins:", runtime.name if libraries else "none")
        for mhz in (170, 200):
            probe = compile_object(fixture, f"-DCLOCK_HZ={mhz * 1_000_000}U")
            elf = work / "time.elf"
            run("clang", *TARGET, "-nostdlib", "-fuse-ld=lld",
                "-Wl,--gc-sections,-z,norelro,-e,probe_init,-u,SysTick_Handler",
                *objects, probe, *libraries, "-o", elf)
            print(f"{mhz} MHz, 1 kHz, expected LOAD={mhz * 1000 - 1} (bytes):",
                  totals(sections(elf)))
            time_paths(elf, roots)

        layout = sections(probe)
        types = {"base": "modus_base_t", "config": "modus_base_cfg_t"}
        if not old:
            types["pt"] = "mpt_t"
        for key, name in types.items():
            size = layout[".bss.probe_" + key]
            if not size:
                raise SystemExit(f"Missing layout probe for {name}")
            print(f"  sizeof({name}): {size} B")

        base = compile_object(src / "mbase.c")
        core_body(base, "mbase_EventPost")
        core_body(base, "mbase_EventPend")
        core_body(compile_object(src / "modus.c"), "modus_Clock")
        if not old:
            reduced = compile_object(src / "modus.c", "-DMODUS_CLASS_CLOCK_ENABLE=0")
            core_body(reduced, "modus_Clock", " (class clock off)")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", type=Path, help="old Modus root with both submodules")
    args = parser.parse_args()
    if args.baseline:
        for f in ("src/arch/perfc_port.c", "lib/perf_counter/perf_counter.c", "lib/plooc/plooc.h"):
            if not (args.baseline / f).is_file():
                parser.error(f"missing baseline file: {args.baseline / f}")
    print(run("clang", "--version").splitlines()[0], *TARGET, *CFLAGS)
    if args.baseline:
        measure(args.baseline.resolve(), True)
    measure(ROOT, False)


if __name__ == "__main__":
    main()
