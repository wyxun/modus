"""Count QEMU translation block entries for the Cortex-M4 wait fixtures.

Use Arm bare-metal LLVM and qemu-arm or qemu-arm-static (tested with 8.2).
    python3 -B tests/measure_wait_qemu.py --baseline ../modus-0.6
    python -B tests/measure_wait_qemu.py --wsl Ubuntu --baseline ../modus-0.6
The baseline needs the target C headers and compiler runtime. Omit it for MPT
alone. The model uses RAM and manual ticks. It cannot measure hardware cycles.
"""
import argparse
from collections import Counter
from itertools import product
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import tempfile

from measure_time_codegen import CFLAGS, OLD_HOOK, ROOT, TARGET, WAIT_COUNT, WAIT_FIXTURE, run


# QEMU user mode supplies the stack. Use a Linux exit syscall and a known
# return PC to delimit each scan without instrumenting its loop.
ENTRY = """
.syntax unified
.thumb
.global _start
.thumb_func
_start:
    bl main
    movs r7, #1
    svc #0
.global scan
.thumb_func
scan:
    push {r4, lr}
    bl wait_scan
.global after_scan
after_scan:
    pop {r4, pc}
"""

# The system register page at 0xe000e000 is above QEMU's user address limit.
# Give the temporary port a zero-filled RAM page, with no MMIO side effects.
LINKER = """
ENTRY(_start)
PHDRS { code PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6); regs PT_LOAD FLAGS(6); }
SECTIONS {
  . = 0x10000;
  .text : { *(.text .text.*) *(.rodata .rodata.*) } :code
  . = ALIGN(4096);
  .data : { *(.data .data.*) } :data
  .bss (NOLOAD) : { *(.bss .bss.*) } :data
  .regs 0x6000e000 (NOLOAD) : { KEEP(*(.regs)) } :regs
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.init_array*) }
}
"""

PROBE = WAIT_FIXTURE + """
#ifdef BASELINE
uint32_t get_system_core_clock_hz(void) { return CLOCK_HZ; }
#define INIT() perfc_init(true)
#else
#define INIT() mtime_Init(CLOCK_HZ)
#endif
#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)
volatile uint32_t regs[1024] __attribute__((section(".regs")));
extern uint32_t scan(void);
static void advance(unsigned ms) {
    while (ms--) TICK();
}

int main(void) {
    regs[0x10 / 4] = 7;                /* CTRL */
    regs[0x14 / 4] = CLOCK_HZ / 1000 - 1;
    regs[0x18 / 4] = CLOCK_HZ / 2000;  /* Fixed half-period phase */
    CHECK(INIT());
    CHECK(scan() == WAIT_COUNT);
    advance(9);
    CHECK(scan() == WAIT_COUNT);
    advance(1);
    CHECK(scan() == 0);
    CHECK(scan() == WAIT_COUNT);       /* Restart */

#if WAIT_COUNT > 1
    /* Finish the restarted period, then stagger the two halves by 1 ms. */
    advance(10);
    CHECK(wait_scan() == 0);
    const unsigned half = WAIT_COUNT / 2;
    for (unsigned i = 0; i < half; ++i) {
        CHECK(wait_step(&wait_slots[i]) == WAIT_PENDING);
    }
    advance(1);
    CHECK(wait_scan() == WAIT_COUNT);
    advance(9);
    for (unsigned i = 0; i < WAIT_COUNT; ++i) {
        CHECK(wait_step(&wait_slots[i]) == (i < half ? 0 : WAIT_PENDING));
    }
    advance(1);
    for (unsigned i = 0; i < WAIT_COUNT; ++i) {
        CHECK(wait_step(&wait_slots[i]) == (i < half ? WAIT_PENDING : 0));
    }
#endif
    return 0;
}
"""


def emulator(work, distro):
    if distro:
        prefix = ["wsl.exe", "-d", distro, "--cd", "/tmp", "--exec"]
        qemu = run(*prefix, "sh", "-c", "command -v qemu-arm-static || command -v qemu-arm").strip()
        guest = PurePosixPath(run(*prefix, "wslpath", "-a", work).strip())
    else:
        prefix, guest = [], work
        qemu = shutil.which("qemu-arm") or shutil.which("qemu-arm-static")
        if not qemu:
            raise SystemExit("qemu-arm not found. On Windows use --wsl Ubuntu.")
    print(run(*prefix, qemu, "--version").splitlines()[0])
    options = run(*prefix, qemu, "-help")
    step = "-one-insn-per-tb" if "-one-insn-per-tb" in options else "-singlestep"
    return [*prefix, qemu, "-cpu", "cortex-m4", step, "-d", "exec,nochain", guest / "wait.elf"]


def timer(work, baseline):
    """Relocate only the register addresses in a temporary copy of each port."""
    src = (baseline or ROOT) / "src"
    flags = [*TARGET, *CFLAGS, "-I", src, "-I", src / "arch"]
    if baseline:
        perf = baseline / "lib/perf_counter"
        flags += ["-DBASELINE", f"-DTICK={OLD_HOOK}", "-I", perf,
                  '-D__PERFC_CFG_PORTING_INCLUDE__="perfc_port.h"',
                  "-D__COMPILER_HAS_GNU_EXTENSIONS__=1", "-Wno-unused-value"]
        port = Path("arch/perfc_port.c")
        sources = [perf / "perf_counter.c", work / port]
    else:
        flags += ["-DTICK=mtime_OnSysTick"]
        port = Path("arch/mtime_port.h")
        sources = [work / "mtime.c"]
        shutil.copyfile(src / "mtime.c", work / "mtime.c")
    original = (src / port).read_text(encoding="utf-8")
    if "0xE000E" not in original:
        raise SystemExit(f"Review changed register addresses in {src / port}")
    (work / port).write_text(original.replace("0xE000E", "0x6000E"), encoding="utf-8")
    return flags, sources


def trace(command, image, count, old):
    table = run("llvm-objdump", "-t", image)
    symbols = {name: int(addr, 16) & ~1 for addr, name in
               re.findall(r"^([0-9a-f]{8})[ \t].*[ \t](\w+)$", table, re.M)}
    if not {"wait_scan", "after_scan", "wait_step"} <= symbols.keys():
        raise SystemExit("Missing wait loop symbols. Check the ELF symbol table.")
    try:
        result = subprocess.run(command, capture_output=True, timeout=45)
    except subprocess.TimeoutExpired as exc:
        raise SystemExit("QEMU did not finish the wait probe in 45 seconds") from exc
    if result.returncode:
        lines = PROBE.splitlines()
        code = result.returncode
        if 0 < code <= len(lines) and "CHECK(" in lines[code - 1]:
            raise SystemExit(f"Guest check failed at line {code}: {lines[code - 1].strip()}")
        raise SystemExit(f"QEMU exited {code}: {result.stderr[-500:].decode(errors='replace')}")

    # QEMU traces show [cs_base/guest_pc/flags/...]. Ignore setup, timing
    # interrupts and staggered checks outside the four measured intervals.
    scans, entries = [], None
    for pc in re.findall(rb"Trace \d+: \S+ \[[0-9a-f]+/([0-9a-f]+)/", result.stderr):
        addr = int(pc, 16)
        if addr == symbols["wait_scan"]:
            entries = Counter()
        if entries is None:
            continue
        if addr == symbols["after_scan"]:
            scans.append(entries)
            entries = None
            if len(scans) == 4:
                break
        else:
            entries[addr] += 1
    if len(scans) != 4 or any(s[symbols["wait_step"]] != count for s in scans):
        raise SystemExit("Incomplete wait trace. Check QEMU trace format and step option.")
    print("  TB entries", [sum(s.values()) for s in scans])
    calls = ("get_system_ms", "__aeabi_ldivmod") if old else ("mtime_Now", "mtime_IsExpired")
    for name in calls:
        if name in symbols:
            print(f"  {name}", [s[symbols[name]] for s in scans])


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--baseline", type=Path, help="V0.6 root with lib/perf_counter")
    parser.add_argument("--wsl", metavar="DISTRO", help="run QEMU in this WSL distribution")
    args = parser.parse_args()
    variants = [None]
    if args.baseline:
        for path in ("src/arch/perfc_port.c", "lib/perf_counter/perf_counter.c",
                     "lib/perf_counter/perfc_task_pt.h"):
            if not (args.baseline / path).is_file():
                parser.error(f"Missing baseline file: {args.baseline / path}")
        variants.insert(0, args.baseline.resolve())
    runtime = Path(run("clang", *TARGET, "--print-libgcc-file-name").strip())
    if args.baseline and not runtime.is_file():
        parser.error(f"Missing Arm target builtins: {runtime}")
    print(run("clang", "--version").splitlines()[0])
    libraries = [runtime] if runtime.is_file() else []
    print("Simulated TB entries and calls [first, +9 ms, +10 ms, restart].")
    print("Fixed phase and manual ticks. Hardware cycles are unmeasured.")
    with tempfile.TemporaryDirectory(prefix="modus-wait-") as folder:
        work = Path(folder)
        (work / "arch").mkdir()
        (work / "entry.S").write_text(ENTRY, encoding="ascii")
        (work / "wait.ld").write_text(LINKER, encoding="ascii")
        (work / "wait.c").write_text(PROBE, encoding="ascii")
        command = emulator(work, args.wsl)
        image = work / "wait.elf"
        for baseline in variants:
            flags, sources = timer(work, baseline)
            for mhz, count in product((170, 200), (1, WAIT_COUNT)):
                print(f"{'PT' if baseline else 'MPT'} {mhz} MHz, {count} slot(s)", flush=True)
                run("clang", *flags, f"-DWAIT_COUNT={count}", f"-DCLOCK_HZ={mhz * 1_000_000}U",
                    "-nostdlib", "-fuse-ld=lld", "-Wl,--gc-sections", "-T", work / "wait.ld",
                    *sources, work / "wait.c", work / "entry.S", *libraries, "-o", image)
                trace(command, image, count, bool(baseline))
        print("PASS timed waits, restart and staggered groups")


if __name__ == "__main__":
    main()
