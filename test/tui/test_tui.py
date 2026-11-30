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
    values_path = Path(directory) / "values.bin"
    values_data = b"\xff" * 8 + struct.pack("<f", 1.5) + bytes(4) + struct.pack("<d", 1.5) + bytes(8)
    values_path.write_bytes(values_data)
    edits_path = Path(directory) / "selection-edits.bin"
    edits_data = bytes(range(16))
    edits_path.write_bytes(edits_data)
    close_paths = [Path(directory) / name for name in ("save-lower.bin", "save-upper.bin", "discard.bin")]
    for close_path in close_paths:
        close_path.write_bytes(b"abcd")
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

    def cycle_columns(columns, panel=False):
        previous_status = screen.line(screen.rows - 4).rstrip()
        output.clear()
        os.write(master, b"\x02")  # Ctrl+B
        wait_screen(lambda: f"{columns} bytes/row" in screen.line(1))
        check_layout(columns, panel)  # Check the immediate frame, without a resize or another command.
        assert screen.line(screen.rows - 4).rstrip() == previous_status
        assert b"Bytes per row (" not in plain_output() and b"Row width updated" not in plain_output()

    def resize(columns, rows=24):
        output.clear()
        screen.resize(rows, columns)
        fcntl.ioctl(master, termios.TIOCSWINSZ, struct.pack("HHHH", rows, columns, 0, 0))
        process.send_signal(signal.SIGWINCH)
        wait_screen(lambda: "myHexEditor" in screen.line(0) and "Offset (" in screen.line(2)
                    and "F10 Quit" in screen.line(rows - 1))

    def check_layout(byte_columns, panel=False):
        table_x = 42 if panel else 0
        width = table_x + 19 + byte_columns * 4
        hints = ["Ctrl+A HEX/DEC | Ctrl+B width | Tab HEX/TXT", "Ctrl+S Interpr | Search: F3 HEX / Ctrl+F ASCII"]
        if width >= len("  ".join(hints)):
            hints = ["  ".join(hints)]
        hint_row = screen.rows - 4 - len(hints)
        wait_screen(lambda: screen.line(screen.rows - 1)[width - 1] == "|"
                    and re.search(rf"\b{byte_columns} bytes/row \| \d+%$", screen.line(1).rstrip())
                    and all(screen.line(row).rstrip() == expected for row, expected in enumerate(hints, hint_row)))
        assert screen.line(1).startswith(("RO ", "RW "))
        assert f"{byte_columns} bytes/row" in screen.line(1)
        position = re.search(r" bytes/row \| (\d+)%$", screen.line(1).rstrip())
        assert position and 0 <= int(position[1]) <= 100, screen.line(1)
        for row, expected in enumerate(hints, hint_row):
            assert screen.line(row).rstrip() == expected, (row, screen.line(row))
        assert screen.line(2)[table_x:].startswith("Offset (")
        for row in (3, hint_row - 1, screen.rows - 3):
            start = table_x if row == 3 else 0
            assert screen.line(row)[start:width] == "─" * (width - start), (row, screen.line(row))
            assert not screen.line(row)[width:].strip()
        first, second = screen.line(screen.rows - 2), screen.line(screen.rows - 1)
        borders = [i for i, value in enumerate(first) if value == "|"]
        assert len(borders) == 6 and borders[0] == 0 and borders[-1] == width - 1
        assert borders == [i for i, value in enumerate(second) if value == "|"]
        assert not first[width:].strip() and not second[width:].strip()
        widths = [b - a for a, b in zip(borders, borders[1:])]
        assert max(widths) - min(widths) <= 1
        for label in ("F1 Help", "F2 Mark", "F3 Find", "F4 RO/RW", "F5 Go"):
            assert label in first
        for label in ("F6 Save", "F7 Fill", "F8 Delete", "F9 Undo", "F10 Quit"):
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

    def go_to(value, size, columns, panel=False):
        os.write(master, b"\x1b[15~")
        wait_screen(lambda: "Address (decimal or 0xHEX):" in screen.line(screen.rows - 4))
        os.write(master, f"0x{value:X}\r".encode())
        wait_screen(lambda: f"address HEX 0x{value:X} |" in screen.line(1))
        check_position(value * 100 // size if size else 0)
        check_layout(columns, panel)

    def open_file(path):
        os.write(master, b"\x0f")
        wait_screen(lambda: "Open file:" in screen.line(screen.rows - 4))
        os.write(master, str(path).encode() + b"\r")
        wait_screen(lambda: str(path) in screen.line(0))

    def export_selection(name, expected):
        target = Path(directory) / name
        os.write(master, b"\x05")
        wait_screen(lambda: "Export selection to:" in screen.line(screen.rows - 4))
        os.write(master, str(target).encode() + b"\r")
        wait_screen(lambda: screen.line(screen.rows - 4).startswith("Export complete"))
        assert target.read_bytes() == expected, (name, target.read_bytes(), expected)

    def mark(expected_count):
        os.write(master, b"\x1bOQ")  # F2
        wait_screen(lambda: f"| Mark {expected_count} " in screen.line(1))

    def select_range(start, count):
        os.write(master, b"\x0c")
        wait_screen(lambda: "Selection start:" in screen.line(screen.rows - 4))
        os.write(master, f"{start}\r".encode())
        wait_screen(lambda: "Selection length:" in screen.line(screen.rows - 4))
        os.write(master, f"{count}\r".encode())
        wait_screen(lambda: f"| Mark {count} " in screen.line(1) if count else "| Mark " not in screen.line(1))

    def unmark():
        os.write(master, b"\x1bOQ")
        wait_screen(lambda: "| Mark " not in screen.line(1))

    def check_green(offset, columns=16, table_x=0):
        def green():
            try:
                top = int(screen.line(4)[table_x:table_x + 16], 16)
            except ValueError:
                return False
            row = 4 + (offset - top) // columns
            column = (offset - top) % columns
            x = table_x + 18 + column * 3
            ascii_x = table_x + 19 + columns * 3 + column
            return (4 <= row < screen.rows - 4
                    and screen.backgrounds[row][x] == 2 and screen.backgrounds[row][ascii_x] == 2)
        wait_screen(green)

    def interpreted(row, expected):
        wait_screen(lambda: screen.line(row + 5)[14:39].rstrip() == expected)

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
        for label in (b"|F1 Help", b"|F2 Mark", b"|F4 RO/RW", b"|F7 Fill", b"|F8 Delete", b"|F10 Quit"):
            assert label in plain_output()
        assert b"RO" in output and b"\x1b[31mRW" not in output
        assert b"\x1b[30m\x1b[48;5;250m00" in output  # Black digits, gray background.
        assert b"\x1b(0" in output and b"qqqq" in output  # Terminal horizontal rule.
        resize(148)
        for columns in (32, 8, 16, 32, 8, 16):
            cycle_columns(columns)  # Two complete cycles, starting from the default 16; no text input or messages.
            check_position(0)
        resize(100)
        go_to(48, 512, 16)
        mark(1)
        check_green(48)
        export_selection("single.bin", initial[48:49])
        os.write(master, b"\x1bOC" * 2)
        wait_screen(lambda: "address HEX 0x32 |" in screen.line(1) and "| Mark 3 " in screen.line(1))
        check_green(48)
        check_green(50)
        export_selection("forward.bin", initial[48:51])
        unmark()
        go_to(50, 512, 16)
        mark(1)
        os.write(master, b"\x1bOD" * 2)
        wait_screen(lambda: "address HEX 0x30 |" in screen.line(1) and "| Mark 3 " in screen.line(1))
        check_green(48)
        check_green(50)
        export_selection("backward.bin", initial[48:51])
        os.write(master, b"\x1bOC" * 3)  # Cross the anchor while Mark remains enabled.
        wait_screen(lambda: "address HEX 0x33 |" in screen.line(1) and "| Mark 2 " in screen.line(1))
        check_green(50)
        check_green(51)
        export_selection("reversed.bin", initial[50:52])
        unmark()
        go_to(511, 512, 16)
        mark(1)
        os.write(master, b"\x1bOC")
        wait_screen(lambda: "address HEX 0x200 |" in screen.line(1))
        export_selection("forward-eof.bin", initial[511:])
        unmark()
        mark(0)  # EOF itself is not a byte.
        os.write(master, b"\x1bOD")
        wait_screen(lambda: "address HEX 0x1FF |" in screen.line(1) and "| Mark 1 " in screen.line(1))
        check_green(511)
        export_selection("backward-eof.bin", initial[511:])
        unmark()
        select_range(48, 4)  # Ctrl+L keeps its exact start/count semantics.
        export_selection("explicit-range.bin", initial[48:52])
        unmark()
        select_range(0, 0)
        go_to(0, 512, 16)
        os.write(master, b"\x1b[6~")  # PgDn follows the 13 data rows, excluding all footer rows.
        wait_screen(lambda: "address HEX 0xD0 |" in screen.line(1))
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
        resize(100, rows=12)
        check_layout(16)
        screen.resize(11, 100)
        fcntl.ioctl(master, termios.TIOCSWINSZ, struct.pack("HHHH", 11, 100, 0, 0))
        process.send_signal(signal.SIGWINCH)
        wait_screen(lambda: "Resize terminal" in screen.line(0))
        resize(100)
        wait_screen(lambda: screen.line(screen.rows - 4).rstrip().endswith("END"))
        check_layout(16)
        os.write(master, b"\x1b")
        wait_screen(lambda: screen.line(screen.rows - 4).startswith("Cancelled"))
        check_layout(16)
        output.clear()
        os.write(master, b"FF\x1b[17~")  # RO blocks both editing and F6 saving.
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
        os.write(master, b"\x13")  # Ctrl+S opens analysis even for an unsaved RW document.
        wait_screen(lambda: screen.line(2).startswith("Interpreter LE signed"))
        check_layout(16, panel=True)
        assert path.read_bytes() == initial
        os.write(master, b"\x13")
        wait_screen(lambda: screen.line(2).startswith("Offset ("))
        output.clear()
        os.write(master, b"\x1b[17~")  # F6 Save
        wait_for(b"Saved")
        check_layout(16)
        open_file(values_path)
        resize(100)
        os.write(master, b"\x13")
        wait_screen(lambda: screen.line(2).startswith("Interpreter LE signed"))
        check_layout(8, panel=True)
        for row in (2, 3, 4, 5):
            interpreted(row, "-1")
        interpreted(0, "11111111")
        interpreted(1, "0xFF")
        interpreted(8, "1969-12-31 23:59:59 UTC")
        interpreted(9, "1969-12-31 23:59:59 UTC")
        os.write(master, b"\x15")  # Ctrl+U unsigned.
        wait_screen(lambda: "LE unsigned" in screen.line(2))
        for row, value in ((2, "255"), (3, "65535"), (4, "4294967295"), (5, "18446744073709551615")):
            interpreted(row, value)
        interpreted(8, "2106-02-07 06:28:15 UTC")
        interpreted(9, "Out of range")
        os.write(master, b"\x15")
        wait_screen(lambda: "LE signed" in screen.line(2))
        go_to(8, 32, 8, panel=True)
        interpreted(6, "1.5")
        interpreted(4, "1069547520")
        os.write(master, b"\x14")  # Ctrl+T changes byte order.
        wait_screen(lambda: "BE signed" in screen.line(2))
        interpreted(4, "49215")
        os.write(master, b"\x14")
        interpreted(6, "1.5")
        go_to(16, 32, 8, panel=True)
        interpreted(7, "1.5")
        go_to(0, 32, 8, panel=True)
        mark(1)
        interpreted(2, "-1")
        interpreted(3, "--")
        interpreted(9, "--")
        check_green(0, 8, 42)
        os.write(master, b"\x1bOC" * 7)
        wait_screen(lambda: "address HEX 0x7 |" in screen.line(1))
        interpreted(9, "1969-12-31 23:59:59 UTC")
        check_green(0, 8, 42)
        check_green(7, 8, 42)
        unmark()
        go_to(24, 32, 8, panel=True)
        interpreted(8, "1970-01-01 00:00:00 UTC")
        interpreted(9, "1970-01-01 00:00:00 UTC")
        go_to(31, 32, 8, panel=True)
        interpreted(2, "0")
        interpreted(3, "--")
        go_to(32, 32, 8, panel=True)
        for row in range(10):
            interpreted(row, "--")
        resize(190)
        check_layout(16, panel=True)
        cycle_columns(32, panel=True)
        cycle_columns(8, panel=True)
        cycle_columns(16, panel=True)
        resize(58)
        check_layout(8)
        assert "Interpreter" not in screen.line(2)
        resize(100, rows=12)
        check_layout(16)
        resize(100)
        check_layout(8, panel=True)  # The requested panel returns after widening or increasing height.
        os.write(master, b"\x13")
        wait_screen(lambda: screen.line(2).startswith("Offset ("))
        check_layout(16)
        assert values_path.read_bytes() == values_data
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
        mark(0)
        os.write(master, b"\x13")
        wait_screen(lambda: screen.line(2).startswith("Interpreter LE signed"))
        check_layout(8, panel=True)
        for row in range(10):
            interpreted(row, "--")
        unmark()
        os.write(master, b"\x13")
        wait_screen(lambda: screen.line(2).startswith("Offset ("))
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
        open_file(edits_path)
        os.write(master, b"\x1bOS")  # Enable edits for this independent document.
        wait_screen(lambda: screen.line(1).startswith("RW "))
        go_to(3, 16, 16)
        mark(1)
        os.write(master, b"\x1bOD" * 2)
        wait_screen(lambda: "address HEX 0x1 |" in screen.line(1) and "| Mark 3 " in screen.line(1))
        os.write(master, b"\x1b[19~")  # F8 deletes offsets 1, 2 and 3.
        wait_screen(lambda: "size 13 |" in screen.line(1))
        select_range(0, 13)
        export_selection("deleted-range.bin", edits_data[:1] + edits_data[4:])
        os.write(master, b"\x1b[20~")  # F9 Undo.
        wait_screen(lambda: "size 16 |" in screen.line(1))
        go_to(1, 16, 16)
        mark(1)
        os.write(master, b"\x1bOC" * 2)
        wait_screen(lambda: "address HEX 0x3 |" in screen.line(1) and "| Mark 3 " in screen.line(1))
        os.write(master, b"\x1b[18~")  # F7 Fill includes the current byte.
        wait_screen(lambda: "Fill HEX:" in screen.line(screen.rows - 4))
        os.write(master, b"AA\r")
        wait_screen(lambda: screen.line(4)[21:29] == "AA AA AA")
        assert edits_path.read_bytes() == edits_data
        filled = edits_data[:1] + b"\xaa" * 3 + edits_data[4:]
        os.write(master, b"\x1b[17~")
        wait_screen(lambda: screen.line(screen.rows - 4).startswith("Saved") and edits_path.read_bytes() == filled)
        os.write(master, b"\x1b[20~")
        wait_screen(lambda: screen.line(4)[21:29] == "01 02 03")
        os.write(master, b"\x1b[17~")
        wait_screen(lambda: screen.line(screen.rows - 4).startswith("Saved") and edits_path.read_bytes() == edits_data)
        for close_path in close_paths:
            open_file(close_path)
            os.write(master, b"\x1bOSFF")  # F4: RW, then change one byte without saving.
            wait_screen(lambda: screen.line(1).startswith("RW ") and "*" in screen.line(0))
            assert close_path.read_bytes() == b"abcd"

        question = "Save changes? (Y)es / (N)o / (C)ancel"

        def wait_close_question(path):
            # Narrow terminals clip the filename suffix; the fixture stem remains visible and unique.
            wait_screen(lambda: path.stem in screen.line(0) and screen.line(screen.rows - 4).rstrip() == question)
            check_layout(16 if screen.columns >= 100 else 8)
            assert process.poll() is None

        for cancel_key in (b"\r", b"c", b"C", b"\x1b"):
            os.write(master, b"\x11")  # Ctrl+Q: the first modified document is shown.
            wait_close_question(close_paths[0])
            os.write(master, cancel_key)  # One key, without Enter; Enter itself safely cancels.
            wait_screen(lambda: screen.line(screen.rows - 4).startswith("Cancelled"))
            assert "*" in screen.line(0) and process.poll() is None
            assert all(path.read_bytes() == b"abcd" for path in close_paths)

        os.write(master, b"\x11")
        wait_close_question(close_paths[0])
        os.write(master, b"x\x1bOC")  # Unknown keys and arrows do not choose an answer.
        time.sleep(.1)
        while select.select([master], [], [], 0)[0]:
            read_output()
        assert screen.line(screen.rows - 4).rstrip() == question
        resize(58)
        wait_close_question(close_paths[0])
        resize(100)
        wait_close_question(close_paths[0])
        os.write(master, b"N")  # Uppercase No immediately advances without writing the first document.
        wait_close_question(close_paths[1])
        assert close_paths[0].read_bytes() == b"abcd"
        os.write(master, b"c")
        wait_screen(lambda: screen.line(screen.rows - 4).startswith("Cancelled"))

        os.write(master, b"\x11")
        wait_close_question(close_paths[0])
        os.write(master, b"y")  # Lowercase Yes saves without Enter; cancellation kept the edit in memory.
        wait_close_question(close_paths[1])
        assert close_paths[0].read_bytes() == b"\xffbcd"
        os.write(master, b"Y")
        wait_close_question(close_paths[2])
        assert close_paths[1].read_bytes() == b"\xffbcd"
        os.write(master, b"n")  # Lowercase No discards the remaining edit and exits without Enter.
        assert process.wait(timeout=8) == 0
        expected = bytearray(initial)
        expected[8], expected[16], expected[32] = ord("A"), ord("D"), ord("C")
        assert path.read_bytes() == expected
        assert second.read_bytes() == b"abc" and third.read_bytes() == b"xyz"
        assert large.stat().st_size == 2 * 1024**3
        assert huge.stat().st_size == 1024**4
        assert edits_path.read_bytes() == edits_data
        assert close_paths[2].read_bytes() == b"abcd"
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        os.close(master)
print("TUI checks passed")
