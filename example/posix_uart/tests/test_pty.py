"""Exercise the real demo on a private pseudo-terminal, without UART hardware."""

import os
import select
import signal
import subprocess
import sys
import termios
import time


def read_until(fd, marker):
    output = bytearray()
    deadline = time.monotonic() + 5
    while marker not in output:
        timeout = deadline - time.monotonic()
        if timeout <= 0 or not select.select([fd], [], [], timeout)[0]:
            raise TimeoutError(f"waiting for {marker!r}, got {output!r}")
        chunk = os.read(fd, 4096)
        if not chunk:
            raise AssertionError(f"demo exited early, got {output!r}")
        output.extend(chunk)
    return output


def exchange(fd, payload):
    """Keep writing and reading concurrently, even past the PTY queue size."""
    os.set_blocking(fd, False)
    sent = 0
    reply = bytearray()
    deadline = time.monotonic() + 5
    while len(reply) < len(payload):
        timeout = deadline - time.monotonic()
        if timeout <= 0:
            raise TimeoutError(f"sent {sent}, received {len(reply)} bytes")
        write_fds = [fd] if sent < len(payload) else []
        ready, writable, _ = select.select([fd], write_fds, [], timeout)
        if writable:
            sent += os.write(fd, payload[sent:sent + 4096])
        if ready:
            reply.extend(os.read(fd, 4096))
    assert sent == len(payload) and reply == payload


def shell(demo, command):
    demo.stdin.write(command + b"\n")
    demo.stdin.flush()
    return read_until(demo.stdout.fileno(), b"> ")


def run_demo(executable, stop_by_signal):
    master, slave = os.openpty()
    try:
        original = termios.tcgetattr(slave)
        command = [executable, os.ttyname(slave)]
        if not stop_by_signal:
            alias = subprocess.run(command, stdin=slave, capture_output=True,
                                   timeout=5)
            assert alias.returncode != 0 and b"separate" in alias.stderr
            assert termios.tcgetattr(slave) == original
        with subprocess.Popen(command,
                              stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE) as demo:
            try:
                output = demo.stdout.fileno()
                read_until(output, b"> ")
                active = termios.tcgetattr(slave)
                assert active[4:6] == [termios.B9600, termios.B9600]
                assert active[2] & termios.CSIZE == termios.CS8
                assert not active[2] & (termios.PARENB | termios.CSTOPB)
                assert not active[3] & (termios.ECHO | termios.ICANON)
                if stop_by_signal:
                    demo.stdin.close()
                    exchange(master, b"console closed")
                    demo.send_signal(signal.SIGTERM)
                else:
                    version = shell(demo, b"ver")
                    assert b"MODUS v" in version, version
                    listing = shell(demo, b"list")
                    assert b"id=0x00000101" in listing, listing
                    # Pause the UART transmitter while MShell remains usable.
                    termios.tcflow(slave, termios.TCOOFF)
                    try:
                        os.write(master, b"paused")
                        paused = shell(demo, b"stats")
                        assert b"tx=0 " in paused, paused
                    finally:
                        termios.tcflow(slave, termios.TCOON)
                    resumed = read_until(master, b"paused")
                    assert resumed == b"paused", resumed

                    payload = bytes(range(256)) * 256 + b"\0\r\n"
                    exchange(master, payload)
                    stats = shell(demo, b"stats")
                    count = len(b"paused") + len(payload)
                    assert f"tx={count} ".encode() in stats, stats
                    demo.stdin.write(b"quit\n")
                    demo.stdin.flush()
                result = demo.wait(timeout=5)
                assert result == 0, result
            finally:
                if demo.poll() is None:
                    demo.kill()
        assert termios.tcgetattr(slave) == original
    finally:
        os.close(master)
        os.close(slave)


if __name__ == "__main__":
    binary = sys.argv[1]
    usage = subprocess.run([binary], capture_output=True, timeout=5)
    assert usage.returncode != 0 and b"Usage" in usage.stderr
    run_demo(binary, stop_by_signal=False)
    run_demo(binary, stop_by_signal=True)
    print("PASS raw UART echo, local shell, shutdown and tty restoration")
