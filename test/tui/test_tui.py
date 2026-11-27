"""Exercise the actual terminal executable using a pseudo-terminal."""
import fcntl
import os
import re
from pathlib import Path
import pty
import select
import signal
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
    path.write_bytes(bytes(128))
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

    def plain_output():
        return re.sub(rb"\x1b(?:\[[0-?]*[ -/]*[@-~]|[()][0-2A-Za-z]|[=>])", b"", output)

    def choose_columns(value, result=b"Row width updated"):
        output.clear()
        os.write(master, b"\x02")  # Ctrl+B
        wait_for(b"Bytes per row")
        os.write(master, value + b"\r")
        wait_for(result)

    def resize(columns):
        output.clear()
        fcntl.ioctl(master, termios.TIOCSWINSZ, struct.pack("HHHH", 24, columns, 0, 0))
        process.send_signal(signal.SIGWINCH)
        wait_for(b"F10 Quit")  # Full redraw after ncurses processes KEY_RESIZE.

    def edit_row(value):
        os.write(master, b"\x1bOH\x1bOB" + value)  # Home, Down, one HEX byte.
        time.sleep(0.15)

    try:
        wait_for(b"F10 Quit")
        assert b"00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F" in plain_output()
        for label in (b"|F1 Help", b"|F2 Save", b"|F4 RO/RW", b"|F7 Fill", b"|F8 Delete", b"|F10 Quit"):
            assert label in plain_output()
        assert b"\x1b[31mRW" in output  # Explicit red RW indicator.
        assert b"\x1b[30m\x1b[48;5;250m00" in output  # Black digits, gray background.
        assert b"\x1b(0" in output and b"qqqq" in output  # Terminal horizontal rule.
        choose_columns(b"8")
        edit_row(b"41")
        choose_columns(b"32", b"Window too narrow")
        resize(160)
        assert b"1E 1F" in plain_output()
        edit_row(b"42")
        resize(58)
        assert b"00 01 02 03 04 05 06 07" in plain_output()
        assert b"0E 0F" not in plain_output()
        resize(160)
        assert b"1E 1F" in plain_output()  # Requested 32-byte rows survive resizing.
        choose_columns(b"7", b"Choose auto, 8, 16 or 32")
        edit_row(b"43")  # Invalid choice preserves the previous row width.
        choose_columns(b"auto")
        edit_row(b"44")
        output.clear()
        os.write(master, b"\x13")  # Ctrl+S
        wait_for(b"Saved")
        os.write(master, b"\x11")  # Ctrl+Q
        assert process.wait(timeout=8) == 0
        expected = bytearray(128)
        expected[8], expected[16], expected[32] = ord("A"), ord("D"), ord("C")
        assert path.read_bytes() == expected
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        os.close(master)
print("TUI checks passed")
