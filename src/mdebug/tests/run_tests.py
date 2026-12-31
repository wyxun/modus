"""Test MShell, trace and waveform polling without hardware."""

from pathlib import Path
import ctypes
import os
import shutil
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
FALLBACK_CC = Path("D:/0_software/msys64/mingw64/bin/gcc.exe")
FALLBACK_ARM_CC = Path("D:/0_software/llvm_for_arm/bin/clang.exe")
RUN_ENV = None


def run(args, success=True):
    result = subprocess.run(list(map(str, args)), capture_output=True,
                            env=RUN_ENV)
    output = (result.stdout + result.stderr).decode("utf-8", "replace")
    if (result.returncode == 0) != success:
        raise AssertionError(f"Command: {args}\n{output}")
    # Windows text-mode stdout applies CRLF translation to explicit CRLF.
    return output.replace("\r\r\n", "\r\n")


def check_trace(compiler, cxx, work):
    flags = ["-Wall", "-Wextra", "-Werror", "-pedantic-errors",
             f"-I{ROOT / 'src'}"]
    test = HERE / "test_trace.c"
    sources = [HERE.parent / name for name in
               ("trace.c", "trace_fmt.c", "util_debug.c")]
    exe = work / "trace.exe"
    long_bits = 8 * ctypes.sizeof(ctypes.c_long)
    ptr_digits = 2 * ctypes.sizeof(ctypes.c_void_p)
    common = ("[I] readyXY-42[W] -7/str/Z/%[I] 4294967295/"
              f"{-(1 << (long_bits - 1))}/{(1 << long_bits) - 1}/"
              "-9223372036854775808/18446744073709551615/27[W] ")
    hex_values = f"{'f' * (long_bits // 4)}/{'f' * 16}/{'f' * ptr_digits}"

    def check(expected):
        actual = run([exe])
        if actual != expected:
            raise AssertionError(f"Trace output {actual!r} != {expected!r}")

    run([compiler, "-std=c11", *flags, "-D__NO_USE_LOG__", test, "-o", exe])
    check("")
    print("PASS disabled logs need no trace symbols or argument evaluation")

    objects = []
    for source in sources:
        obj = work / source.with_suffix(".o").name
        run([compiler, "-std=c99", *flags, "-c", source, "-o", obj])
        objects.append(obj)
    run([compiler, "-std=c99", *flags, test, *objects, "-o", exe])
    check(common + hex_values)
    cpp = work / "trace.cpp"
    shutil.copyfile(test, cpp)
    run([cxx, "-std=c++11", *flags, cpp, *objects, "-o", exe])
    check(common + hex_values)
    print("PASS explicit trace and formatted logs in C99 and C++")

    run([compiler, "-std=c11", *flags, test, *objects, "-o", exe])
    check(common + hex_values +
          "[E] ok[I] -8[W] ab[T] -16[I] 12cd[E] -2147483648"
          "[W] abcdef01[I] -32[I] 00000001|0.250000|-1.500000|"
          f"[I] {'FF 41 ':48}\t.A\r\n{'4141 ':40}\tAA\r\n"
          "FFFFFFFF 00000000 41414141 42424242 \t........AAAABBBB\r\n"
          f"{'7F7F7F7F ':36}\t....\r\n[I] {'FF ':48}\t.\r\n[T] done")

    buffer_write = "-DTRACE_MCU_WRITE_BUFFER(p,n)=fwrite(p,1,n,stdout)"
    for extra in ([], [buffer_write]):
        run([compiler, "-std=c11", *flags, "-DTRACE_USE_LIBC_PRINTF=0",
             "-include", "stdio.h",
             "-DTRACE_MCU_WRITE_STRING(s)=fputs(s,stdout)",
             *extra, test, *sources, "-o", exe])
        check(common + hex_values.upper() +
              "[E] ok[I] -8[W] AB[T] -16[I] 12CD[E] -2147483648"
              "[W] ABCDEF01[I] -32[I] 00000001|0.2500|-1.5000|"
              "[I] FF 41 \r\n4141 \r\n"
              "FFFFFFFF 00000000 41414141 42424242 7F7F7F7F \r\n"
              "[I] FF \r\n[T] done")
    print("PASS host and MCU scalar, stream, mask and argument semantics")

    run([compiler, "-std=c11", *flags, "-DTRACE_USE_LIBC_PRINTF=0",
         "-DMSHELL_ENABLE=0", HERE / "test_trace_rtt.c", *sources,
         HERE.parent / "segger_rtt/SEGGER_RTT.c", "-o", exe])
    check("")
    print("PASS MCU logging without a shell uses RTT channel zero")

    bad = work / "unsupported_trace.c"
    for call in ("TRACE_TOSTR(1LL)", "LOG_OUT((float *)0, 1U)",
                 'MLOG(I, "value", 42)'):
        bad.write_text('#include "mdebug/util_debug.h"\n'
                       f"void bad(void) {{ {call}; }}\n", encoding="utf-8")
        run([compiler, "-std=c11", *flags, "-fsyntax-only", bad], False)
    print("PASS trace rejects unsupported scalar and stream types")


def main():
    global RUN_ENV
    compiler = os.environ.get("HOST_CC") or shutil.which("gcc")
    if compiler is None and FALLBACK_CC.is_file():
        compiler = str(FALLBACK_CC)
    if compiler is None:
        raise RuntimeError("Set HOST_CC to a C11 host compiler")
    arm = os.environ.get("ARM_CC") or shutil.which("clang")
    if arm is None and FALLBACK_ARM_CC.is_file():
        arm = str(FALLBACK_ARM_CC)
    if arm is None:
        raise RuntimeError("Set ARM_CC to the clang cross-compiler")
    cxx = os.environ.get("HOST_CXX") or shutil.which("g++")
    fallback_cxx = Path(compiler).with_name("g++.exe")
    if cxx is None and fallback_cxx.is_file():
        cxx = str(fallback_cxx)
    if cxx is None:
        raise RuntimeError("Set HOST_CXX to a C++ compiler")
    RUN_ENV = os.environ.copy()
    RUN_ENV["PATH"] = os.pathsep.join(
        [str(Path(compiler).resolve().parent),
         str(Path(arm).resolve().parent),
         str(Path(cxx).resolve().parent), RUN_ENV.get("PATH", "")])

    flags = ["-std=c11", "-Wall", "-Wextra", "-Werror",
             f"-I{ROOT / 'src'}",
             f"-I{ROOT / 'src/mdebug'}"]
    with tempfile.TemporaryDirectory(prefix="mdebug_") as temp:
        work = Path(temp)
        parser = work / "test_mshell_parse.exe"
        run([compiler, *flags, HERE / "test_mshell_parse.c",
             ROOT / "src/mdebug/mshell_parse.c", "-o", parser])
        run([parser])
        print("PASS parser token, integer, float, bool, hex and generic API")

        io = work / "test_mshell_io.exe"
        shell_sources = [HERE.parent / name for name in
                         ("mshell.c", "mshell_parse.c", "trace_fmt.c",
                          "trace.c", "util_debug.c")]
        for extra in ([], ["-DMSHELL_LINE_SIZE=320", "-funsigned-char"],
                      ["-D__NO_USE_LOG__"]):
            run([compiler, *flags, *extra, "-DMSHELL_USE_RTT_DEFAULT=0",
                 HERE / "test_mshell_io.c", *shell_sources, "-o", io])
            run([io])
        print("PASS console replies with and without logs, editing and RX loss")

        check_trace(compiler, cxx, work)
        wave = work / "waveform.exe"
        # Cross 8-bit queue indices and limit one batch to five full samples.
        for batch, options in (
            (0, []), (1, []),
            (0, ["FIFO_DEPTH=257"]),
            (1, ["BATCH_DEPTH=257", "BATCH_SIZE=6", "MAX_CHANNELS=16",
                 "RTT_BUFFER_SIZE=221"]),
            (1, ["BATCH_DEPTH=1", "BATCH_SIZE=1", "BATCH_FLUSH_MS=0"]),
        ):
            run([compiler, *flags, "-DMWAVEFORM_ENABLE=1",
                 f"-DMWAVEFORM_BATCH_ENABLE={batch}",
                 *(f"-DMWAVEFORM_{item}" for item in options),
                 HERE / "test_mwaveform_time.c", HERE.parent / "mwaveform.c",
                 HERE.parent / "mwaveform_protocol.c", "-o", wave])
            run([wave])
        for invalid in ("BATCH_DEPTH=0", "BATCH_SIZE=0", "RTT_BUFFER_SIZE=20"):
            run([compiler, *flags, "-DMWAVEFORM_ENABLE=1",
                 "-DMWAVEFORM_BATCH_ENABLE=1", f"-DMWAVEFORM_{invalid}",
                 "-fsyntax-only", HERE.parent / "mwaveform.c"], False)
        print("PASS waveform timing, backpressure and transport limits")

        for target, source, include in (
            ("--target=armv7em-none-eabi", "src/arch/cortex-m/mdebug_cm.c",
             "src/arch/cortex-m"),
            ("--target=riscv32-unknown-elf", "src/arch/riscv/mdebug_riscv.c",
             "src/arch/riscv"),
        ):
            command = [arm, target, "-std=c11", "-Wall", "-Wextra",
                       "-Werror", "-fsyntax-only",
                       f"-I{ROOT / 'src'}", f"-I{ROOT / include}"]
            if "armv7em" in target:
                command.extend(["-mcpu=cortex-m4", "-mthumb"])
            else:
                command.extend(["-march=rv32imac", "-mabi=ilp32"])
            run([*command, ROOT / source])
            run([*command, "-DMSHELL_ENABLE=0",
                 HERE / "test_trace.c", HERE.parent / "trace.c",
                 HERE.parent / "trace_fmt.c", HERE.parent / "util_debug.c"])
            print(f"PASS syntax check {source} and MCU trace")

        unsupported = work / "unsupported.c"
        unsupported.write_text(
            '#include "mdebug/mshell_parse.h"\n'
            'void bad(void) { const char *p = "1"; double x = 0.0; '
            '(void)mshell_Parse(&p, &x); }\n', encoding="utf-8")
        output = run([compiler, *flags, "-fsyntax-only", unsupported], False)
        assert "mshell_Parse" in output
        print("PASS rejects unsupported generic destination type")

        explicit = work / "explicit.c"
        explicit.write_text(
            '#include "mdebug/mshell_parse.h"\n'
            'int f(void) { const char *p = "0.05"; float v = 0.0f; '
            'return (int)mshell_ParseFloat(&p, &v); }\n',
            encoding="utf-8")
        run([compiler, "-std=c99", "-Wall", "-Wextra", "-Werror",
             *flags[3:], "-fsyntax-only", explicit])
        print("PASS explicit typed API remains available in C99")

        parser_object = work / "mshell_parse.o"
        run([compiler, *flags, "-c", ROOT / "src/mdebug/mshell_parse.c",
             "-o", parser_object])
        cpp = work / "cpp_api.cpp"
        cpp.write_text(
            '#include "mdebug/mshell_parse.h"\n'
            'int main() { const char *p = "0.05"; float v = 0.0f; '
            'return mshell_ParseFloat(&p, &v) == MSHELL_PARSE_OK '
            '&& v == 0.05f ? 0 : 1; }\n',
            encoding="utf-8")
        cpp_exe = work / "cpp_api.exe"
        run([cxx, "-std=c++11", "-Wall", "-Wextra", "-Werror",
             f"-I{ROOT / 'src'}", cpp, parser_object, "-o", cpp_exe])
        run([cpp_exe])
        print("PASS explicit typed API C++ linkage")


if __name__ == "__main__":
    main()
