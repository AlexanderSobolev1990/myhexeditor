"""Exercise the actual terminal executable using a pseudo-terminal."""
import fcntl
import os
import re
from pathlib import Path
import pty
import select
import struct
import subprocess
import sys
import tempfile
import termios
import time

exe = sys.argv[1]
assert re.search(r"\b\d+\.\d+\.\d+\b", subprocess.check_output([exe, "--version"], text=True))
assert "libQt" not in subprocess.check_output(["ldd", exe], text=True)
with tempfile.TemporaryDirectory(prefix="myhex-tui-") as directory:
    path = Path(directory) / "data.bin"
    path.write_bytes(b"\x00\x00\x00")
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 100, 0, 0))
    env = dict(os.environ, TERM="xterm-256color", XDG_STATE_HOME=directory)
    process = subprocess.Popen([exe, str(path)], stdin=slave, stdout=slave, stderr=slave, env=env)
    os.close(slave)
    output = bytearray()

    def wait_for(fragment, timeout=8):
        end = time.monotonic() + timeout
        while fragment not in output:
            assert time.monotonic() < end, (fragment, bytes(output)[-2000:])
            if select.select([master], [], [], 0.1)[0]:
                output.extend(os.read(master, 65536))

    try:
        wait_for(b"myHexEditor")
        os.write(master, b"4142")
        time.sleep(0.3)
        os.write(master, b"\x13")  # Ctrl+S
        wait_for(b"Saved")
        os.write(master, b"\x11")  # Ctrl+Q
        assert process.wait(timeout=8) == 0
        assert path.read_bytes() == b"AB\x00"
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        os.close(master)
print("TUI checks passed")
