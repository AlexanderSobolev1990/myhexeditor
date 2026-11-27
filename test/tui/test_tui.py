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
    initial = bytearray(128)
    initial[48:52] = initial[64:68] = b"4142"
    initial[90:92] = b"AB"
    path.write_bytes(initial)
    second = Path(directory) / "second.bin"
    second.write_bytes(b"abc")
    third = Path(directory) / "third.bin"
    third.write_bytes(b"xyz")
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 100, 0, 0))
    env = dict(os.environ, TERM="xterm-256color", XDG_STATE_HOME=directory)
    process = subprocess.Popen([exe, str(path), str(second)], stdin=slave, stdout=slave, stderr=slave, env=env)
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

    def check_address(value, decimal=False):
        # Toggle the width to request a complete screen, independent of curses' incremental output.
        current_columns = struct.unpack("HHHH", fcntl.ioctl(master, termios.TIOCGWINSZ, bytes(8)))[1]
        resize(101 if current_columns == 100 else 100)
        expected = f"address DEC {value}" if decimal else f"address HEX 0x{value:X}"
        assert expected.encode() in plain_output(), (expected, plain_output())

    def find(value, ascii=True):
        output.clear()
        os.write(master, b"\x06" if ascii else b"\x1bOR")  # Ctrl+F / F3
        wait_for(b"Find ASCII" if ascii else b"Find HEX")
        os.write(master, value + b"\r")
        time.sleep(.1)

    def edit_row(value):
        os.write(master, b"\x1bOH\x1bOB" + value)  # Home, Down, one HEX byte.
        time.sleep(0.15)

    try:
        wait_for(b"F10 Quit")
        assert b"00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F" in plain_output()
        for label in (b"|F1 Help", b"|F2 Save", b"|F4 RO/RW", b"|F7 Fill", b"|F8 Delete", b"|F10 Quit"):
            assert label in plain_output()
        assert b"RO" in output and b"\x1b[31mRW" not in output
        assert b"\x1b[30m\x1b[48;5;250m00" in output  # Black digits, gray background.
        assert b"\x1b(0" in output and b"qqqq" in output  # Terminal horizontal rule.
        output.clear()
        os.write(master, b"FF\x13")  # RO blocks both editing and saving.
        wait_for(b"Read-only mode; F4 enables editing")
        assert path.read_bytes() == initial
        output.clear()
        os.write(master, b"\x1bOS")  # F4 explicitly enables editing for the first document.
        wait_for(b"\x1b[31mRW")
        os.write(master, b"\x1b[23~FF")  # F11: the second startup file remains RO.
        time.sleep(.1)
        check_address(0)
        assert b"RO OVR" in plain_output() and b"Read-only mode; F4 enables editing" in plain_output()
        os.write(master, b"\x1b[24~")  # F12: first document retains its explicit RW mode.
        time.sleep(.1)
        output.clear()
        os.write(master, b"\x0f")  # Ctrl+O: newly opened file must start RO, even from an RW document.
        wait_for(b"Open file:")
        os.write(master, str(third).encode() + b"\rFF")
        time.sleep(.1)
        check_address(0)
        assert b"RO OVR" in plain_output() and b"Read-only mode; F4 enables editing" in plain_output()
        assert third.read_bytes() == b"xyz"
        os.write(master, b"\x1b[23~")  # F11 wraps from the third document to the first.
        time.sleep(.1)
        find(b"4142")  # ASCII digits are searched literally, rather than parsed as HEX bytes.
        check_address(48)
        output.clear()
        os.write(master, b"\x0e")  # Ctrl+N reuses the ASCII pattern.
        time.sleep(.1)
        check_address(64)
        os.write(master, b"\x0e")  # Forward wraparound from the final ASCII match.
        time.sleep(.1)
        check_address(48)
        output.clear()
        os.write(master, b"\x1b[1;2R")  # Shift+F3 searches backwards with the same pattern.
        time.sleep(.1)
        check_address(64)
        os.write(master, b"\x1b[1;2R")
        time.sleep(.1)
        check_address(48)
        os.write(master, b"\x01")  # Ctrl+A changes address display, preserving the cursor.
        time.sleep(.1)
        check_address(48, decimal=True)
        assert b"Offset (DEC)" in plain_output()
        assert b"0000000000000048" in plain_output()  # Row offsets use decimal too.
        output.clear()
        os.write(master, b"\x1b[15~")  # F5 still accepts 0x-prefixed addresses in DEC display mode.
        wait_for(b"Address (decimal or 0xHEX):")
        os.write(master, b"0x20\r")
        time.sleep(.1)
        check_address(32, decimal=True)
        os.write(master, b"\x01")
        time.sleep(.1)
        find(b"41 42", ascii=False)
        check_address(90)
        find(b"ab")  # ASCII search is case-sensitive; only uppercase AB exists.
        check_address(90)
        assert b"No match" in plain_output()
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
        expected = bytearray(initial)
        expected[8], expected[16], expected[32] = ord("A"), ord("D"), ord("C")
        assert path.read_bytes() == expected
        assert second.read_bytes() == b"abc" and third.read_bytes() == b"xyz"
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        os.close(master)
print("TUI checks passed")
