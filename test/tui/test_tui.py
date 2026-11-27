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

from terminal_screen import TerminalScreen

exe = sys.argv[1]
assert re.search(r"\b\d+\.\d+\.\d+\b", subprocess.check_output([exe, "--version"], text=True))
assert "libQt" not in subprocess.check_output(["ldd", exe], text=True)
with tempfile.TemporaryDirectory(prefix="myhex-tui-") as directory:
    path = Path(directory) / "data.bin"
    initial = bytearray(512)
    initial[48:52] = initial[64:68] = b"4142"
    initial[90:92] = b"AB"
    path.write_bytes(initial)
    second = Path(directory) / "second.bin"
    second.write_bytes(b"abc")
    third = Path(directory) / "third.bin"
    third.write_bytes(b"xyz")
    long_path = Path(directory) / ("a" * 80) / ("b" * 80) / "long.bin"
    long_path.parent.mkdir(parents=True)
    long_path.write_bytes(b"LONG")
    empty = Path(directory) / "empty.bin"
    empty.write_bytes(b"")
    large = Path(directory) / "large.bin"
    with large.open("wb") as file:
        file.truncate(2 * 1024**3)
    huge = Path(directory) / "huge.bin"
    with huge.open("wb") as file:
        file.truncate(1024**4)
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 100, 0, 0))
    env = dict(os.environ, TERM="xterm-256color", XDG_STATE_HOME=directory)
    process = subprocess.Popen([exe, str(path), str(second)], stdin=slave, stdout=slave, stderr=slave, env=env)
    os.close(slave)
    output = bytearray()
    screen = TerminalScreen(24, 100)

    def read_output():
        data = os.read(master, 65536)
        output.extend(data)
        screen.feed(data)

    def wait_for(fragment, timeout=8):
        end = time.monotonic() + timeout
        while fragment not in output:
            assert time.monotonic() < end, (fragment, bytes(output)[-2000:])
            if select.select([master], [], [], 0.1)[0]:
                read_output()

    def wait_screen(predicate, timeout=8):
        end = time.monotonic() + timeout
        while not predicate():
            assert time.monotonic() < end, "\n".join(screen.line(row) for row in range(screen.rows))
            if select.select([master], [], [], 0.1)[0]:
                read_output()

    def plain_output():
        return re.sub(rb"\x1b(?:\[[0-?]*[ -/]*[@-~]|[()][0-2A-Za-z]|[=>])", b"", output)

    def cycle_columns(columns):
        previous_status = screen.line(screen.rows - 4).rstrip()
        output.clear()
        os.write(master, b"\x02")  # Ctrl+B
        wait_screen(lambda: f"{columns} bytes/row" in screen.line(1))
        check_layout(columns)  # Check the immediate frame, without a resize or another command.
        assert screen.line(screen.rows - 4).rstrip() == previous_status
        assert b"Bytes per row (" not in plain_output() and b"Row width updated" not in plain_output()

    def resize(columns, rows=24):
        output.clear()
        screen.resize(rows, columns)
        fcntl.ioctl(master, termios.TIOCSWINSZ, struct.pack("HHHH", rows, columns, 0, 0))
        process.send_signal(signal.SIGWINCH)
        wait_screen(lambda: "myHexEditor" in screen.line(0) and "Offset (" in screen.line(2)
                    and "F10 Quit" in screen.line(rows - 1))

    def check_layout(byte_columns):
        width = 19 + byte_columns * 4
        hints = ["Ctrl+A HEX/DEC | Ctrl+B row width | Tab HEX/Text", "Search: F3 HEX / Ctrl+F ASCII"]
        if byte_columns != 8:
            hints = ["  ".join(hints)]
        hint_row = screen.rows - 4 - len(hints)
        wait_screen(lambda: screen.line(screen.rows - 1)[width - 1] == "|"
                    and all(screen.line(row).rstrip() == expected for row, expected in enumerate(hints, hint_row)))
        assert screen.line(1).startswith(("RO ", "RW "))
        assert f"{byte_columns} bytes/row" in screen.line(1)
        position = re.search(r" bytes/row \| (\d+)%$", screen.line(1).rstrip())
        assert position and 0 <= int(position[1]) <= 100, screen.line(1)
        for row, expected in enumerate(hints, hint_row):
            assert screen.line(row).rstrip() == expected, (row, screen.line(row))
        for row in (3, hint_row - 1, screen.rows - 3):
            assert screen.line(row)[:width] == "─" * width, (row, screen.line(row))
            assert not screen.line(row)[width:].strip()
        first, second = screen.line(screen.rows - 2), screen.line(screen.rows - 1)
        borders = [i for i, value in enumerate(first) if value == "|"]
        assert len(borders) == 6 and borders[0] == 0 and borders[-1] == width - 1
        assert borders == [i for i, value in enumerate(second) if value == "|"]
        assert not first[width:].strip() and not second[width:].strip()
        widths = [b - a for a, b in zip(borders, borders[1:])]
        assert max(widths) - min(widths) <= 1
        for label in ("F1 Help", "F2 Save", "F3 Find", "F4 RO/RW", "F5 Go"):
            assert label in first
        for label in ("F6 Mark", "F7 Fill", "F8 Delete", "F9 Undo", "F10 Quit"):
            assert label in second

    def check_address(value, decimal=False):
        # Toggle the width to request a complete screen, independent of curses' incremental output.
        current_columns = struct.unpack("HHHH", fcntl.ioctl(master, termios.TIOCGWINSZ, bytes(8)))[1]
        resize(101 if current_columns == 100 else 100)
        expected = f"address DEC {value}" if decimal else f"address HEX 0x{value:X}"
        assert expected.encode() in plain_output(), (expected, plain_output())
        size = int(re.search(r"\| size (\d+)", screen.line(1))[1])
        check_position(value * 100 // size if size else 0)

    def check_position(percent):
        wait_screen(lambda: screen.line(1).rstrip().endswith(f"bytes/row | {percent}%"))

    def go_to(value, size, columns):
        os.write(master, b"\x1b[15~")
        wait_screen(lambda: "Address (decimal or 0xHEX):" in screen.line(screen.rows - 4))
        os.write(master, f"0x{value:X}\r".encode())
        wait_screen(lambda: f"address HEX 0x{value:X} |" in screen.line(1))
        check_position(value * 100 // size if size else 0)
        check_layout(columns)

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
        check_layout(16)
        assert "file 1/2 (Ctrl+F11/12)" in screen.line(1)
        check_position(0)
        assert not screen.line(screen.rows - 4).strip()
        assert screen.line(4)[82] == "."  # The final menu border is directly below the final ASCII byte.
        assert b"00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F" in plain_output()
        for label in (b"|F1 Help", b"|F2 Save", b"|F4 RO/RW", b"|F7 Fill", b"|F8 Delete", b"|F10 Quit"):
            assert label in plain_output()
        assert b"RO" in output and b"\x1b[31mRW" not in output
        assert b"\x1b[30m\x1b[48;5;250m00" in output  # Black digits, gray background.
        assert b"\x1b(0" in output and b"qqqq" in output  # Terminal horizontal rule.
        resize(148)
        for columns in (32, 8, 16, 32, 8, 16):
            cycle_columns(columns)  # Two complete cycles, starting from the default 16; no text input or messages.
            check_position(0)
        resize(100)
        os.write(master, b"\x1b[6~")  # PgDn follows the 14 data rows, excluding all footer rows.
        wait_screen(lambda: "address HEX 0xE0 |" in screen.line(1))
        check_layout(16)
        os.write(master, b"\x1b[5~")
        wait_screen(lambda: "address HEX 0x0 |" in screen.line(1))
        os.write(master, b"\x06")
        wait_screen(lambda: "Find ASCII" in screen.line(screen.rows - 4))
        check_layout(16)
        os.write(master, b"0123456789" * 30 + b"END")
        wait_screen(lambda: screen.line(screen.rows - 4).rstrip().endswith("END") and screen.y == screen.rows - 4)
        assert screen.y == screen.rows - 4 and screen.x < 83
        check_layout(16)
        resize(58)
        wait_screen(lambda: screen.line(screen.rows - 4).rstrip().endswith("END") and screen.y == screen.rows - 4)
        assert screen.y == screen.rows - 4 and screen.x < 51
        check_layout(8)
        resize(58, rows=12)
        check_layout(8)
        screen.resize(11, 58)
        fcntl.ioctl(master, termios.TIOCSWINSZ, struct.pack("HHHH", 11, 58, 0, 0))
        process.send_signal(signal.SIGWINCH)
        wait_screen(lambda: "58 columns and 12 rows" in screen.line(0))
        resize(100, rows=11)
        check_layout(16)
        screen.resize(10, 100)
        fcntl.ioctl(master, termios.TIOCSWINSZ, struct.pack("HHHH", 10, 100, 0, 0))
        process.send_signal(signal.SIGWINCH)
        wait_screen(lambda: "Resize terminal" in screen.line(0))
        resize(100)
        wait_screen(lambda: screen.line(screen.rows - 4).rstrip().endswith("END"))
        check_layout(16)
        os.write(master, b"\x1b")
        wait_screen(lambda: screen.line(screen.rows - 4).startswith("Cancelled"))
        check_layout(16)
        output.clear()
        os.write(master, b"FF\x13")  # RO blocks both editing and saving.
        wait_for(b"Read-only mode; F4 enables editing")
        check_layout(16)
        assert path.read_bytes() == initial
        output.clear()
        os.write(master, b"\x1bOS")  # F4 explicitly enables editing for the first document.
        wait_for(b"\x1b[31mRW")
        for unmodified in (b"\x1b[23~", b"\x1b[24~"):  # F11/F12 alone no longer switch documents.
            os.write(master, unmodified)
            time.sleep(.1)
            check_address(0)
            assert "file 1/2 (Ctrl+F11/12)" in screen.line(1)
            assert screen.line(1).startswith("RW ")
        os.write(master, b"\x1b[23;5~FF")  # Ctrl+F11: the second startup file remains RO.
        time.sleep(.1)
        check_address(0)
        assert "file 2/2 (Ctrl+F11/12)" in screen.line(1)
        assert b"RO OVR" in plain_output() and b"Read-only mode; F4 enables editing" in plain_output()
        os.write(master, b"\x1b[24;5~")  # Ctrl+F12: first document retains its explicit RW mode.
        time.sleep(.1)
        check_address(0)
        assert "file 1/2 (Ctrl+F11/12)" in screen.line(1)
        assert screen.line(1).startswith("RW ")
        output.clear()
        os.write(master, b"\x0f")  # Ctrl+O: newly opened file must start RO, even from an RW document.
        wait_for(b"Open file:")
        os.write(master, str(third).encode() + b"\rFF")
        time.sleep(.1)
        check_address(0)
        assert b"RO OVR" in plain_output() and b"Read-only mode; F4 enables editing" in plain_output()
        assert third.read_bytes() == b"xyz"
        os.write(master, b"\x1b[23;5~")  # Ctrl+F11 wraps from the third document to the first.
        time.sleep(.1)
        check_address(0)
        assert "file 1/3 (Ctrl+F11/12)" in screen.line(1)
        os.write(master, b"\x1b[24;5~")  # Ctrl+F12 wraps back from the first to the third.
        time.sleep(.1)
        check_address(0)
        assert "file 3/3 (Ctrl+F11/12)" in screen.line(1)
        os.write(master, b"\x1b[23;5~")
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
        check_layout(16)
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
        assert screen.line(screen.rows - 4).startswith("Match found")
        check_layout(16)
        find(b"GG", ascii=False)  # Invalid input preserves the accepted search pattern.
        check_address(90)
        assert screen.line(screen.rows - 4).startswith("Invalid hexadecimal search pattern")
        check_layout(16)
        os.write(master, b"\x0e")
        time.sleep(.1)
        check_address(90)
        assert screen.line(screen.rows - 4).startswith("Match found")
        find(b"ab")  # ASCII search is case-sensitive; only uppercase AB exists.
        check_address(90)
        assert screen.line(screen.rows - 4).startswith("No match")
        check_layout(16)
        os.write(master, b"\x06")
        wait_screen(lambda: "Find ASCII" in screen.line(screen.rows - 4))
        check_layout(16)
        os.write(master, b"4142")  # Cancelling an existing alternative must retain the missing 'ab' pattern.
        wait_screen(lambda: screen.line(screen.rows - 4).rstrip().endswith("4142"))
        check_layout(16)
        os.write(master, b"\x1b")
        wait_screen(lambda: screen.line(screen.rows - 4).startswith("Cancelled"))
        check_layout(16)
        os.write(master, b"\x0e")
        wait_screen(lambda: screen.line(screen.rows - 4).startswith("No match"))
        cycle_columns(16)  # Requested 32 is temporarily displayed as 16 in this window.
        cycle_columns(8)
        check_layout(8)  # Explicit 8-byte rows wrap hints even in a wide terminal.
        os.write(master, b"\x1b[6~")  # Narrow rows leave 13 data rows on a 24-row screen.
        wait_screen(lambda: "address HEX 0xC2 |" in screen.line(1))  # 90 + 13 * 8.
        check_layout(8)
        os.write(master, b"\x1b[5~")
        wait_screen(lambda: "address HEX 0x5A |" in screen.line(1))
        edit_row(b"41")
        check_layout(8)
        cycle_columns(16)
        cycle_columns(16)  # Advance from requested 16 to requested 32, preserving the existing status message.
        resize(148)  # Minimum terminal width for the complete 32-byte table.
        check_layout(32)
        assert b"1E 1F" in plain_output()
        for columns in (8, 16, 32):
            cycle_columns(columns)
        for address in (0, 128, 256, 384, 511, 512):
            go_to(address, 512, 32)
        os.write(master, b"\x1bOD")  # Left from EOF: 100% must become 99%.
        wait_screen(lambda: "address HEX 0x1FF |" in screen.line(1))
        check_position(99)
        os.write(master, b"\x1bOC")
        wait_screen(lambda: "address HEX 0x200 |" in screen.line(1))
        check_position(100)
        check_layout(32)
        edit_row(b"42")
        resize(58)
        check_layout(8)
        assert b"00 01 02 03 04 05 06 07" in plain_output()
        assert b"0E 0F" not in plain_output()
        resize(160)
        assert b"1E 1F" in plain_output()  # Requested 32-byte rows survive resizing.
        resize(58)
        cycle_columns(8)  # Requested 32 -> 8 -> 16 while the window can only show 8.
        cycle_columns(8)
        resize(160)
        check_layout(16)
        cycle_columns(32)
        edit_row(b"43")
        cycle_columns(8)
        cycle_columns(16)
        edit_row(b"44")
        output.clear()
        os.write(master, b"\x13")  # Ctrl+S
        wait_for(b"Saved")
        check_layout(16)
        os.write(master, b"\x0f")
        wait_screen(lambda: "Open file:" in screen.line(screen.rows - 4))
        check_layout(16)
        os.write(master, str(long_path).encode())
        wait_screen(lambda: screen.line(screen.rows - 4).rstrip().endswith("long.bin"))
        check_layout(16)
        os.write(master, b"\r")
        wait_screen(lambda: "size 4 |" in screen.line(1) and "LONG" in screen.line(4))
        check_layout(16)
        os.write(master, b"\x0f")
        wait_screen(lambda: "Open file:" in screen.line(screen.rows - 4))
        os.write(master, str(empty).encode() + b"\r")
        wait_screen(lambda: "size 0 |" in screen.line(1))
        check_layout(16)
        check_position(0)
        os.write(master, b"\x0f")
        wait_screen(lambda: "Open file:" in screen.line(screen.rows - 4))
        os.write(master, str(huge).encode() + b"\r")
        wait_screen(lambda: "size 1099511627776 |" in screen.line(1))
        for address in (0, 1024**4 // 2, 1024**4 - 1, 1024**4):
            go_to(address, 1024**4, 16)
        os.write(master, b"\x0f")
        wait_screen(lambda: "Open file:" in screen.line(screen.rows - 4))
        os.write(master, str(large).encode() + b"\r")
        wait_screen(lambda: "size 2147483648 |" in screen.line(1))
        os.write(master, b"\x06")
        wait_screen(lambda: "Find ASCII" in screen.line(screen.rows - 4))
        os.write(master, b"NOT_FOUND\r")
        wait_screen(lambda: screen.line(screen.rows - 4).startswith("Working:"))
        check_layout(16)
        resize(58)  # Long-running search must preserve and wrap the hints while reporting progress.
        wait_screen(lambda: screen.line(screen.rows - 4).startswith("Working:"))
        check_layout(8)
        os.write(master, b"\x1b")
        wait_screen(lambda: screen.line(screen.rows - 4).startswith("Cancelled"))
        check_layout(8)
        resize(100)
        check_layout(16)
        os.write(master, b"\x11")  # Ctrl+Q
        assert process.wait(timeout=8) == 0
        expected = bytearray(initial)
        expected[8], expected[16], expected[32] = ord("A"), ord("D"), ord("C")
        assert path.read_bytes() == expected
        assert second.read_bytes() == b"abc" and third.read_bytes() == b"xyz"
        assert large.stat().st_size == 2 * 1024**3
        assert huge.stat().st_size == 1024**4
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        os.close(master)
print("TUI checks passed")
