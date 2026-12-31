"""Check the build output only. No transport or probe is accessed."""

import struct
import subprocess
import sys
from pathlib import Path


def require(condition, message):
    if not condition:
        raise SystemExit(f"BLM check failed: {message}")


def main():
    _, profile, binary, nm = sys.argv
    path = Path(binary)
    image = path.read_bytes()
    require(64 <= len(image) <= 16 * 1024, "outside the 16 KiB size goal")
    output = subprocess.check_output(
        [nm, "--defined-only", "--format=posix", str(path.with_suffix(".elf"))],
        text=True,
    )
    symbols = {}
    for line in output.splitlines():
        name, _, address, *_ = line.split()
        symbols[name] = int(address, 16)

    base = 0x08000000
    top = {"at32f4": 0x20018000, "stm32g4": 0x20004000}[profile]
    sp, reset = struct.unpack_from("<II", image)
    systick = struct.unpack_from("<I", image, 15 * 4)[0]
    require(sp == top == symbols["_estack"], "initial stack pointer")
    for vector, name in [(reset, "Reset_Handler"), (systick, "SysTick_Handler")]:
        require(vector == (symbols[name] | 1), name)
        require(base <= vector < base + len(image), f"{name} outside image")

    start = symbols["__start_init_infos"]
    stop = symbols["__stop_init_infos"]
    require(stop - start == 12 and start % 4 == 0, "one aligned init record")
    require(base <= start and stop <= base + len(image), "init table outside image")
    init, obj, cfg = struct.unpack_from("<III", image, start - base)
    require(init == (symbols["blm_Init"] | 1), "init callback")
    require(base <= init < base + len(image), "init callback outside image")
    require(0x20000000 <= obj < top, "receiver outside RAM")
    require(base <= cfg < base + len(image), "config outside image")
    print(f"BLM {profile}: {len(image)} bytes, vectors and init record OK")


if __name__ == "__main__":
    main()
