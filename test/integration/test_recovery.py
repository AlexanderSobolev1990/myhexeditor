"""Recover a real TUI crash checkpoint through TUI and CLI without changing the source."""
import fcntl
import os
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

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tui"))
from terminal_screen import TerminalScreen

cli, tui = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix="myhex-recovery-") as directory:
    root = Path(directory)
    env = dict(os.environ, TERM="xterm-256color", XDG_STATE_HOME=str(root / "state"))
    source = root / "source.bin"
    original = b"0123456789"
    source.write_bytes(original)

    class Session:
        def __init__(self, *arguments):
            self.master, slave = pty.openpty()
            try:
                fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 100, 0, 0))
                self.process = subprocess.Popen([tui, *map(str, arguments)], stdin=slave, stdout=slave,
                                                stderr=slave, env=env)
            except BaseException:
                os.close(self.master)
                raise
            finally:
                os.close(slave)
            self.screen = TerminalScreen(24, 100)

        def __enter__(self):
            return self

        def __exit__(self, *_):
            if self.process.poll() is None:
                self.process.kill()
                self.process.wait(timeout=5)
            os.close(self.master)

        def wait(self, predicate):
            deadline = time.monotonic() + 8
            while not predicate(self.screen):
                assert time.monotonic() < deadline, "\n".join(self.screen.line(row) for row in range(24))
                assert self.process.poll() is None, self.process.returncode
                if select.select([self.master], [], [], 0.1)[0]:
                    self.screen.feed(os.read(self.master, 65536))

    with Session(source) as session:
        session.wait(lambda screen: screen.line(1).startswith("RO "))
        os.write(session.master, b"\x1bOS")  # F4 enables editing.
        session.wait(lambda screen: screen.line(1).startswith("RW "))
        os.write(session.master, b"FF")
        session.wait(lambda screen: screen.line(4)[18:20] == "FF")
        session.process.kill()  # SIGKILL cannot run the graceful shutdown handler.
        assert session.process.wait(timeout=5) == -signal.SIGKILL
    assert source.read_bytes() == original
    sessions = subprocess.check_output([cli, "sessions"], env=env, text=True, timeout=5).splitlines()
    assert len(sessions) == 1, sessions
    with Session("--recover", sessions[0]) as session:
        session.wait(lambda screen: screen.line(1).startswith("RO ") and screen.line(4)[18:20] == "FF")
        session.process.send_signal(signal.SIGTERM)
        assert session.process.wait(timeout=5) == 130
    output = root / "recovered.bin"
    subprocess.run([cli, "recover", sessions[0], "--output", str(output)], env=env, check=True, timeout=5)
    assert output.read_bytes() == b"\xff123456789"
    assert source.read_bytes() == original
    assert subprocess.check_output([cli, "sessions"], env=env, text=True, timeout=5) == ""

    # Undo must invalidate the old checkpoint before an actual process crash.
    with Session(source) as session:
        session.wait(lambda screen: screen.line(1).startswith("RO "))
        os.write(session.master, b"\x1bOS")
        session.wait(lambda screen: screen.line(1).startswith("RW "))
        os.write(session.master, b"FF")
        session.wait(lambda screen: screen.line(4)[18:20] == "FF")
        os.write(session.master, b"\x1a")  # Ctrl+Z.
        session.wait(lambda screen: screen.line(4)[18:20] == "30" and not screen.line(0).rstrip().endswith(" *"))
        assert subprocess.check_output([cli, "sessions"], env=env, text=True, timeout=5) == ""
        session.process.kill()
        assert session.process.wait(timeout=5) == -signal.SIGKILL
    assert source.read_bytes() == original
    assert subprocess.check_output([cli, "sessions"], env=env, text=True, timeout=5) == ""

    # Replacing a byte with itself must stay clean in the real TUI as well.
    with Session(source) as session:
        session.wait(lambda screen: screen.line(1).startswith("RO "))
        os.write(session.master, b"\x1bOS")
        session.wait(lambda screen: screen.line(1).startswith("RW "))
        os.write(session.master, b"30")
        session.wait(lambda screen: "address HEX 0x1 |" in screen.line(1))
        assert not session.screen.line(0).rstrip().endswith(" *")
        os.write(session.master, b"\x1b[21~")  # F10 exits a clean document without a save prompt.
        assert session.process.wait(timeout=5) == 0
    assert source.read_bytes() == original

    large = root / "cancel-hash.bin"
    with large.open("wb") as stream:
        stream.truncate(1024**4)
    previous_sessions = set((root / "state" / "myhexeditor").glob("session-*"))
    process = subprocess.Popen([cli, "hash", str(large)], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    try:
        deadline = time.monotonic() + 5
        while not set((root / "state" / "myhexeditor").glob("session-*")).difference(previous_sessions):
            assert time.monotonic() < deadline, "CLI did not open the document"
            assert process.poll() is None, process.returncode
            time.sleep(0.01)
        process.send_signal(signal.SIGINT)
        assert process.wait(timeout=5) == 130, process.stderr.read()
        assert large.stat().st_size == 1024**4
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        process.stderr.close()
print("TUI crash recovery, clean-state Undo, identical edits, SIGTERM, CLI export and hash cancellation passed")
