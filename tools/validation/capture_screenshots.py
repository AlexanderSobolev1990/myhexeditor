"""Capture real GUI/TUI windows under Xvfb; requires xterm, xdotool and ImageMagick.

Run from the project root:
xvfb-run -a -s '-screen 0 1600x1000x24' python3 tools/validation/capture_screenshots.py
"""
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import tempfile
import time


project = Path(__file__).resolve().parents[2]
destination = project / "doc" / "screenshots"
for command in ("xterm", "xdotool", "import"):
    if not shutil.which(command):
        raise SystemExit(f"Missing screenshot tool: {command}")
if not os.environ.get("DISPLAY"):
    raise SystemExit("Run this script under xvfb-run or in an X11 session")
destination.mkdir(parents=True, exist_ok=True)


def run(*arguments):
    return subprocess.run(arguments, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)


def window(process, title):
    for _ in range(100):
        if process.poll() is not None:
            raise RuntimeError(f"Application exited with status {process.returncode}")
        result = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", title],
                                capture_output=True, text=True)
        if result.returncode == 0:
            identifier = result.stdout.splitlines()[-1]
            run("xdotool", "windowfocus", "--sync", identifier)
            time.sleep(0.3)
            return identifier
        time.sleep(0.05)
    raise RuntimeError(f"Window did not appear: {title}")


def keys(*sequence):
    run("xdotool", "key", "--clearmodifiers", "--delay", "80", *sequence)
    time.sleep(0.15)


def stop(process):
    if process.poll() is None:
        os.killpg(process.pid, signal.SIGTERM)
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait(timeout=5)


with tempfile.TemporaryDirectory(prefix="myhexeditor-demo-") as directory:
    root = Path(directory)
    sample = root / "firmware.bin"
    original = bytearray(bytes(range(256)) * 2)
    original[:8] = struct.pack("<Q", 1767225600)  # 2026-01-01 00:00:00 UTC.
    original[8:16] = b"HEXDEMO\0"
    for offset, caption in ((16, b"myhexeditor sample firmware"),
                            (48, b"64-bit offsets | atomic saves"),
                            (80, b"HEX / ASCII / UnixTime UTC")):
        original[offset:offset + 32] = caption.ljust(32, b" ")
    original[112:128] = struct.pack("<fdI", 1.5, 1.5, 0xDEADBEEF)
    sample.write_bytes(original)
    settings = root / "config" / "myhexeditor"
    settings.mkdir(parents=True)
    (settings / "myhexeditor.conf").write_text("[General]\nlanguage=en\n", encoding="utf-8")
    env = dict(os.environ, XDG_CONFIG_HOME=str(root / "config"), XDG_STATE_HOME=str(root / "state"),
               XDG_CACHE_HOME=str(root / "cache"), QT_QPA_PLATFORM="xcb", LC_ALL="C.UTF-8")
    with (root / "gui.log").open("wb") as log:
        gui = subprocess.Popen([str(project / "bin/Release/myhexeditor"), str(sample)],
                               env=env, stdout=log, stderr=log, start_new_session=True)
        try:
            identifier = window(gui, "firmware.bin.*myhexeditor")
            run("xdotool", "windowsize", "--sync", identifier, "1280", "800")
            keys("ctrl+f")
            run("xdotool", "type", "--clearmodifiers", "00 B9 55 69")
            keys("Return")
            time.sleep(0.3)
            keys("ctrl+l", "ctrl+a", "0", "Return", "ctrl+a", "8", "Return")
            run("xdotool", "windowfocus", "--sync", identifier)
            time.sleep(10.1)  # Let the transient search notification reveal the document status.
            run("xdotool", "mousemove", "1590", "990")
            time.sleep(0.2)
            run("import", "-window", identifier, str(destination / "gui.png"))
            run("xdotool", "windowfocus", "--sync", identifier)
            keys("ctrl+q")
            assert gui.wait(timeout=5) == 0
        finally:
            stop(gui)
    with (root / "tui.log").open("wb") as log:
        tui = subprocess.Popen(["xterm", "-T", "myhexeditor TUI", "-geometry", "128x30", "+sb", "-b", "10",
                                "-fa", "DejaVu Sans Mono", "-fs", "11", "-bg", "#101512", "-fg", "#d4ddd7",
                                "-xrm", "XTerm*color2: #18b218", "-xrm", "XTerm*color10: #18b218",
                                "-e", str(project / "bin/Release/myhexeditor-tui"), str(sample)],
                               env=env, stdout=log, stderr=log, start_new_session=True)
        try:
            identifier = window(tui, "^myhexeditor TUI$")
            keys("ctrl+s", "F2", *("Right" for _ in range(7)))
            run("xdotool", "mousemove", "1590", "990")
            time.sleep(0.2)
            run("import", "-window", identifier, str(destination / "tui.png"))
            keys("F10")
            assert tui.wait(timeout=5) == 0
        finally:
            stop(tui)
    assert sample.read_bytes() == original, "Screenshot capture modified the sample file"
print(f"Captured {destination / 'gui.png'} and {destination / 'tui.png'}; source unchanged")
