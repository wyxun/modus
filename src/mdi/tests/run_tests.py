"""Run standalone MDI contracts from Modus with python src/mdi/tests/run_tests.py.

HOST_CC, ARM_CC and ARM_OBJDUMP override gcc, clang and llvm-objdump.
MODUS_TEMPLATE_ROOT adds board regressions, also enabled automatically when
Modus lives inside a template checkout. All build products are temporary.
"""
from collections import Counter
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
SRC = ROOT / "src"
CFLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror"]
ARM_FLAGS = ["--target=armv7em-none-eabi", "-mcpu=cortex-m4", "-mthumb",
             "-ffreestanding", "-fno-lto", "-ffunction-sections"]


def tool(variable, name):
    result = shutil.which(os.environ.get(variable) or name)
    if not result:
        raise RuntimeError(f"Set {variable} to the required {name} executable")
    return str(Path(result).resolve())


def template_root():
    configured = os.environ.get("MODUS_TEMPLATE_ROOT")
    root = Path(configured).resolve() if configured else ROOT.parent
    if not configured and not (root / "peripheral/template").is_dir():
        return None
    for path in ("peripheral/template/tests/contract.c",
                 "peripheral/stm32g431/mdi/instance.h"):
        if not (root / path).is_file():
            raise FileNotFoundError(f"Incomplete MODUS_TEMPLATE_ROOT: {root / path}")
    return root


def run(args, success=True):
    result = subprocess.run(list(map(str, args)), capture_output=True,
                            encoding="utf-8", errors="replace")
    if (result.returncode == 0) != success:
        raise AssertionError(f"Command: {args}\n{result.stdout}\n{result.stderr}")
    return result.stdout + result.stderr


def execute(work, command, name, *sources):
    exe = work / (name + (".exe" if os.name == "nt" else ""))
    run([*command, *sources, "-o", exe])
    run([exe])
    print(f"PASS {name}")


def startup(work, host):
    sources = [SRC / "modus.c", SRC / "mbase.c",
               "-Xlinker", "-T", "-Xlinker", ROOT / "tests/init_infos.ld"]
    flags = [*host, "-D__NO_USE_ASSERT", "-DMWAVEFORM_ENABLE=0"]
    # MinGW does not interpose ELF-style weak functions.
    hooks = ["-DMODUS_EXTERNAL_MDI=1"] if os.name == "nt" else []
    for mode, extra in (("log_on", ["-DMODUS_CLASS_CLOCK_ENABLE=1"]),
                        ("log_off", ["-O2", "-DMODUS_CLASS_CLOCK_ENABLE=1",
                                     "-D__NO_USE_LOG__"]),
                        ("board_clock", ["-Os", "-DMODUS_CLASS_CLOCK_ENABLE=0"])):
        execute(work, [*flags, *hooks, *extra, "-DMSHELL_ENABLE=1",
                       "-DMSTORAGE_ENABLE=1"],
                f"startup_{mode}", HERE / "startup.c", *sources)
    for mode, extra in (("null_callback", []),
                        ("null_object", ["-DMDI_NULL_OBJECT=1"])):
        execute(work, [*flags, *extra, "-O2", "-D__NO_USE_LOG__",
                       "-DMSHELL_ENABLE=0", "-DMSTORAGE_ENABLE=0"],
                f"startup_{mode}", HERE / "malformed.c", *sources)


def reject(work, command, name, source, expected):
    path = work / f"{name}.c"
    path.write_text(source + "\n", encoding="utf-8")
    diagnostics = run([*command, "-fsyntax-only", path], False)
    if not re.search(expected, diagnostics, re.IGNORECASE):
        raise AssertionError(f"{name} failed for the wrong reason:\n{diagnostics}")
    print(f"PASS rejects {name}")


def negatives(work, host):
    wrong_type = {
        "wrong_sample_type": "MDI_PWM_Frame(bridge) x = {0}; "
                             "MDI_Sample_Read(current, &x);",
        "wrong_pwm_type": "MDI_PWM_Frame(buzzer) x = {0}; "
                          "(void)MDI_PWM_Stage(bridge, &x);",
        "wrong_duty_units": "MDI_PWM_Frame(variable) x = {0}; "
                            "(void)MDI_PWM_SetDuty(variable, &x);",
    }
    unsupported = {
        "unsupported_capability": "(void)MDI_PWM_SetFrequency(led, 100U);",
        "unsupported_mean_frequency":
            "(void)MDI_ADC_SetSampleFrequency(test_adc_race_mean, 100U);",
        "input_only_write": "(void)MDI_IO_Write(input_only, 1U);",
        "output_only_read": "(void)MDI_IO_Read(output_only);",
    }
    for cases, expected in ((wrong_type, r"incompatible[ -]pointer"),
                            (unsupported, r"implicit.function.declaration|"
                                          r"implicit declaration|undeclared function")):
        for name, body in cases.items():
            reject(work, host, name,
                   '#include "fixtures.h"\nvoid misuse(void) {' + body + "}",
                   expected)

    constraints = {
        "invalid_adc_mask": ('MDI_ADC_CHANNEL_BIND(bad, test_adc[0], 0xFFU, 25)',
                             "ADC mask out of range"),
        "invalid_sample_shift": ('#define BAD(X) X(v, test_adc[0], 0U, 32)\n'
                                 'MDI_SAMPLE_REG_BIND(bad, BAD)',
                                 "sample shift out of range"),
        "single_dma_slot": ('MDI_ADC_DMA_FLAG_BIND(bad, test_adc_published, '
                            'test_adc_consumed, 1U)',
                            "ADC DMA needs two buffer slots"),
    }
    for name, (body, expected) in constraints.items():
        reject(work, host, name, '#include "fixtures.h"\n' + body, expected)


def board_negatives(work, host):
    reject(work, host, "g431_commit", '#include "mdi/instance.h"\n'
           'void misuse(void) {(void)MDI_PWM_Commit(bridge);}',
           r"implicit.function.declaration|implicit declaration|undeclared function")
    maps = {
        "duplicate_logical": "X(V,0,1,0) X(V,0,2,0)",
        "duplicate_physical": "X(V,0,1,0) X(V,1,1,0)",
        "invalid_logical": "X(V,0,1,0) X(V,2,2,0)",
        "invalid_physical": "X(V,0,1,0) X(V,1,16,0)",
    }
    for name, pins in maps.items():
        reject(work, host, name,
               '#include "fixtures.h"\n#define BAD_PINS(X,V) ' + pins
               + '\n#define BAD_PORTS(X,V) '
               'X(V,test_a_in,test_a_out,BAD_PINS)\n'
               'MDI_STM32_IO_BIND(bad,2,BAD_PORTS)', "static assertion failed")
    for direction, cap in (("INPUT", "OUTPUT"), ("OUTPUT", "INPUT")):
        reject(work, host, f"{direction}_caps_{cap}".lower(),
               '#include "fixtures.h"\n#define P(X,V,...) X(V,0,4,0)\n'
               '#define Q(X,V) X(V,test_a_in,test_a_out,P)\n'
               f'MDI_STM32_IO_BIND_{direction}_CAPS(bad,1,Q,MDI_IO_CAP_{cap})',
               "static assertion failed")


def instructions(disassembly):
    bodies = {}
    current = None
    for line in disassembly.splitlines():
        label = re.match(r"^[0-9a-f]+ <(\w+)>:", line)
        if label:
            current = []
            bodies[label.group(1)] = current
            continue
        match = re.match(r"\s*[0-9a-f]+:\s+(.+)", line)
        if match and current is not None:
            instruction = " ".join(match.group(1).split())
            if instruction.startswith("R_ARM_"):
                # Symbol relocations distinguish otherwise identical loads.
                current[-1] += " " + instruction
            else:
                current.append(re.sub(r"<\w+([+-][^>]*)?>", r"<local\1>",
                                      instruction))
    return bodies


def check_inline(body, label):
    call = r"^blx?(\.\w+)?\s|^bx\s+(?!lr\b)|R_ARM_(THM_)?(CALL|JUMP)"
    if not body or any(re.search(call, line) for line in body):
        raise AssertionError(f"{label}: missing body or forwarding call: {body}")


def compare(bodies, name, label):
    direct, abstract = bodies[f"raw_{name}"], bodies[f"mdi_{name}"]
    check_inline(abstract, label)
    if name == "bus":
        # Independent port operations may be scheduled differently.
        if Counter(x.split()[0] for x in direct) != Counter(
                x.split()[0] for x in abstract):
            raise AssertionError(f"{label}: instruction mix differs")
    elif name == "bus_masked":
        for body in (direct, abstract):
            if sum(x.startswith("str") for x in body) != 2:
                raise AssertionError(f"{label}: expected one store per port")
    elif direct != abstract:
        raise AssertionError(f"{label} differs:\n{direct}\n{abstract}")
    print(f"PASS {label} ({len(abstract)} instructions)")


def codegen(work, arm, dump, board=False):
    for opt in ("-O2", "-Os"):
        command = [*arm, *ARM_FLAGS, opt]
        mode = "G431" if board else "core"
        probes = ["input", "edge", "led", "sample", "pwm"]
        builds = [("fixtures", [])]
        if board:
            probes.extend(["bus", "bus_masked"])
            builds.append(("instance", ["-DMDI_G431_INSTANCE=1"]))
        else:
            probes.extend(["adc", "tick"])
        bodies = {}
        for name, flags in builds:
            obj = work / f"{mode}_{name}{opt}.o"
            run([*command, *flags, "-c", HERE / "codegen.c", "-o", obj])
            asm = run([dump, "-dr", "--no-show-raw-insn", obj])
            bodies.update(instructions(asm))
        for name in probes:
            compare(bodies, name, f"{mode} {opt} {name}")
        if board:
            for name in ("adc_start", "safe_stop", "fault_active", "fault_clear"):
                check_inline(bodies[f"mdi_{name}"], f"{mode} {opt} {name}")
            run([*command, "-fsyntax-only", SRC / "mdi/examples/application.c"])
            print(f"PASS {mode} {opt} ADC, PWM, faults and application example")


def board_suite(root, work, host, arm, dump):
    template = root / "peripheral/template"
    chip = root / "peripheral/stm32g431"
    ring = SRC / "utilities/mringbuf.c"
    board_flags = [f"-I{SRC / 'mdi'}", f"-I{chip}",
                   f"-I{root / 'vendor/cortex-m/cmsis_core'}",
                   f"-I{root / 'vendor/cortex-m/cmsis_device_g4/Include'}"]
    board_host = [*host, "-Wno-int-to-pointer-cast", *board_flags]
    fixtures = [*board_host, "-DMDI_TEST_STM32=1"]
    execute(work, fixtures, "stm32_contract", HERE / "contract.c")
    execute(work, board_host, "g431_pwm", chip / "mdi/tests/pwm_runtime.c")
    execute(work, board_host, "g431_adc", chip / "mdi/tests/adc_runtime.c", ring)
    template_host = [*host, f"-I{template}"]
    run([*template_host, "-fsyntax-only", template / "tests/contract.c"])
    for name in ("runtime", "service_runtime"):
        execute(work, template_host, f"template_{name}",
                template / f"tests/{name}.c", ring)
    negatives(work, fixtures)
    board_negatives(work, fixtures)
    codegen(work, [*arm, *board_flags, "-DMDI_TEST_STM32=1"], dump, board=True)


def main():
    host = tool("HOST_CC", "gcc")
    arm = tool("ARM_CC", "clang")
    dump = tool("ARM_OBJDUMP", "llvm-objdump")
    os.environ["LC_ALL"] = "C"
    os.environ["PATH"] = os.pathsep.join(
        [str(Path(exe).parent) for exe in (host, arm, dump)]
        + [os.environ.get("PATH", "")])
    template = template_root()
    with tempfile.TemporaryDirectory(prefix="mdi_") as temp:
        work = Path(temp)
        public = work / "public_header.c"
        public.write_text('#include "mdi/mdi.h"\n', encoding="utf-8")
        public_flags = [*CFLAGS, f"-I{SRC}"]
        run([host, *public_flags, "-fsyntax-only", public])
        deps = run([host, *public_flags, "-M", public]).replace("\\", "/")
        if "mdi/feature/" in deps or "mdi/legacy/" in deps:
            raise AssertionError(f"Unexpected public header dependency:\n{deps}")
        print("PASS standalone public header: core only")

        common = [*public_flags, f"-I{HERE}", f"-I{SRC / 'utilities'}"]
        host_cmd, arm_cmd = [host, *common], [arm, *common]
        execute(work, host_cmd, "uart_stream", HERE / "uart_stream.c",
                SRC / "utilities/mringbuf.c")
        execute(work, host_cmd, "core_contract", HERE / "contract.c")
        negatives(work, host_cmd)
        codegen(work, arm_cmd, dump)
        startup(work, host_cmd)
        if template:
            print(f"Testing board providers from {template}")
            board_suite(template, work, host_cmd, arm_cmd, dump)
        else:
            print("SKIP board suite: set MODUS_TEMPLATE_ROOT to the template checkout")


if __name__ == "__main__":
    main()
